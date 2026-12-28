#include "relink.h"
#include "stock_adapter.h"
#include <stddef.h>

typedef uint8_t Byte;
enum {
    GAME_CONTROL = 0x188ca48, ROSTER = 0x1885b58, QUEST = 0x188ad90,
    LOCAL_SLOT = 0x30, FIRST_HUNTER = 0x1c, SLOTS = 4, HUNTING = 2,
    STATUS = 80, AREA = 0x1054, FLAGS = 0x13cc, HP = 0x13d6, MAX_HP = 0x13d8,
    EQUIP = 0x13c4, WEAPON = 0x4d4, NATIVE_LANCE = 3, GROUP = 0x2506,
    FRAME_DELTA = 0x1c, DASH = 0x2904, EQUIP_RESULT = 4,
    RAW = 0x33a, RAW_COLOR = 0x3b0, NATIVE_RAW_LIMIT = 1600,
    EXTENDED_RAW_LIMIT = 0x7f00,
    V_HEALTH = 0x4f0, V_TYPE = 0x168,
    HEALTH_CHANGE = 0x2a451c, GRANT_DASH = 0x2a70d0,
    EQUIP_CONTEXT = 0x26fca4, TYPE_CONTEXT = 0xe79a0,
    ATTACK_DISPATCH = 0xe1fe4, HUNTER_RAW = 0xe23c8, STATUS_TICK = 0x29def8,
    HEALTH_GAIN = 50, TICKS_PER_SECOND = 60, DASH_SECONDS = 360,
};

typedef int (*RawCalc)(Byte *, Byte *, uintptr_t, int);
typedef int (*AttackCalc)(Byte *, Byte *, uintptr_t, int, uintptr_t);
typedef int (*ChangeHealth)(Byte *, int, int);
typedef int (*GrantDash)(Byte *, int, float) __attribute__((pcs("aapcs-vfp")));
typedef uintptr_t (*GetContext)(const void *);
typedef unsigned (*GetType)(const void *);
typedef uintptr_t (*GetTypeContext)(unsigned);

typedef struct {
    Byte *quest, *roster, *local;
    unsigned slot;
} Hunt;

typedef struct {
    Byte *player;
    uint32_t serial;
} Receipt;

static uintptr_t main_address;
static uintptr_t tick_resume __attribute__((used));
static const void *original_raw;
static bool ready;
static Hunt hunt;
static Receipt receipts[SLOTS];
static unsigned bonus;
static float remaining;

static Byte *ptr(const Byte *base, unsigned offset)
{
    return *(Byte *const *)(base + offset);
}

static int half(const Byte *base, unsigned offset)
{
    return *(const int16_t *)(base + offset);
}

static Byte *member(const Byte *roster, unsigned slot)
{
    return ptr(roster, FIRST_HUNTER + 4 * slot);
}

static bool current(Hunt *result)
{
    const Byte *base = (const Byte *)main_address;
    Byte *quest = ptr(base, QUEST);
    if (!quest || quest[STATUS] != HUNTING)
        return false;
    Byte *roster = ptr(base, ROSTER);
    Byte *control = ptr(base, GAME_CONTROL);
    if (!control || !roster)
        return false;
    unsigned slot = *(const unsigned *)(control + LOCAL_SLOT);
    if (slot >= SLOTS)
        return false;
    Byte *local = member(roster, slot);
    if (!local)
        return false;
    *result = (Hunt){quest, roster, local, slot};
    return true;
}

static bool same_hunt(const Hunt *h)
{
    return hunt.local == h->local && hunt.slot == h->slot &&
           hunt.quest == h->quest && hunt.roster == h->roster;
}

static void forget(void)
{
    remaining = 0;
    bonus = 0;
    hunt = (Hunt){0};
    for (unsigned i = 0; i < SLOTS; ++i)
        receipts[i] = (Receipt){0};
}

static bool alive(const Byte *player)
{
    return (player[FLAGS] & 5) == 1 && half(player, HP) > 0 &&
           half(player, GROUP) != 0x100 && ptr(player, EQUIP) && ptr(player, 0);
}

static bool local_lance(const Byte *player)
{
    return alive(player) && ptr(player, EQUIP)[WEAPON] == NATIVE_LANCE;
}

/* The SDK and several skills wrap ATTACK_DISPATCH. Re-enter their existing
 * path with the native argument order used at main+0x27bc68. */
static void refresh(Byte *player)
{
    Byte *equip = ptr(player, EQUIP);
    const Byte *vtable = ptr(player, 0);
    GetType type = *(GetType const *)(vtable + V_TYPE);
    uintptr_t loadout = ((GetContext)(main_address + EQUIP_CONTEXT))(equip);
    uintptr_t context = ((GetTypeContext)(main_address + TYPE_CONTEXT))(type(player));
    ((AttackCalc)(main_address + ATTACK_DISPATCH))(equip + EQUIP_RESULT, player,
                                                   loadout, 0, context);
}

static int raw_calc(Byte *stats, Byte *player, uintptr_t context, int mode)
{
    int result = ((RawCalc)original_raw)(stats, player, context, mode);
    Hunt live;
    if (ready && bonus && player == hunt.local && current(&live) && same_hunt(&live) &&
        local_lance(player) && stats == ptr(player, EQUIP) + EQUIP_RESULT) {
        int value = half(stats, RAW);
        /* Keep GU's cap for all native results. A preceding modifier may
         * have already supplied a scaled result above that cap. Apply
         * the flat bonus once, respecting its ceiling and never lowering
         * an even higher value supplied by a different modifier. */
        const int limit = value > NATIVE_RAW_LIMIT ? EXTENDED_RAW_LIMIT : NATIVE_RAW_LIMIT;
        if (value > 0 && value < limit) {
            int total = value + (int)bonus;
            if (total > limit)
                total = limit;
            *(int16_t *)(stats + RAW) = (int16_t)total;
            /* Return value of sub_E23C8 is the unmodified attack baseline. */
            *(int *)(stats + RAW_COLOR) = total > result ? 1 : total < result ? 2 : 0;
        }
    }
    return result;
}

static __attribute__((used, noinline)) void stock_clock(Byte *player)
{
    if (!ready || !bonus || player != hunt.local)
        return;
    Hunt live;
    if (!current(&live) || !same_hunt(&live))
        return;
    if (half(player, HP) <= 0) {
        remaining = 0;
        bonus = 0;
        return;
    }
    const float delta = *(const float *)(player + FRAME_DELTA);
    if (!(delta > 0.0f))
        return;
    if (remaining > delta) {
        remaining -= delta;
        return;
    }
    bonus = 0;
    remaining = 0;
    if (alive(player))
        refresh(player);
}

/* At +0x29def8 the dash paths have converged. Preserve the live registers,
 * replay both displaced instructions, then enter native Might Seed handling.
 * r12 is scratch at the continuation, whose first use of it is after a call.
 */
static __attribute__((naked)) void tick_hook(void)
{
    __asm__ volatile(
        "push {r0-r3, ip, lr}\n"
        "vpush {d0-d7}\n"
        "vpush {d16-d31}\n"
        "mov r0, r4\n"
        "bl stock_clock\n"
        "vpop {d16-d31}\n"
        "vpop {d0-d7}\n"
        "pop {r0-r3, ip, lr}\n"
        "movw r0, #0x2808\n"
        "add r1, r4, r0\n"
        "ldr ip, 1f\n"
        "2: ldr pc, [pc, ip]\n"
        "1: .word tick_resume - (2b + 8)\n"
    );
}

void lance_stock_poll(void)
{
    Hunt live;
    if (!ready)
        return;
    if (!current(&live)) {
        Byte *quest = ptr((const Byte *)main_address, QUEST);
        if (!quest || quest[STATUS] != HUNTING || quest != hunt.quest)
            forget();
        return;
    }
    if (!same_hunt(&live)) {
        forget();
        hunt = live;
    }
    if (half(live.local, HP) <= 0) {
        remaining = 0;
        bonus = 0;
    }
}

void lance_stock_reset(void)
{
    Hunt live;
    bool recalc = ready && bonus && current(&live) && same_hunt(&live) && alive(live.local);
    forget();
    if (recalc)
        refresh(live.local);
}

float lance_stock_attack_ticks(void)
{
    return remaining;
}

static bool health_supported(const Byte *player)
{
    return (uintptr_t)ptr(ptr(player, 0), V_HEALTH) == main_address + HEALTH_CHANGE;
}

static bool heal(Byte *player)
{
    int missing = half(player, MAX_HP) - half(player, HP);
    if (missing <= 0 || !health_supported(player))
        return false;
    int amount = missing < HEALTH_GAIN ? missing : HEALTH_GAIN;
    ((ChangeHealth)(main_address + HEALTH_CHANGE))(player, amount, 0);
    return true;
}

unsigned lance_stock_commit(void *owner, LanceGuardStock *stock, uint8_t saved_bars)
{
    Hunt live;
    if (!ready || !owner || !stock || !saved_bars || saved_bars > LANCE_GUARD_MAX_BARS ||
        stock->bars > LANCE_GUARD_MAX_BARS || saved_bars > stock->bars ||
        !current(&live) || live.local != owner || !local_lance(live.local) ||
        !health_supported(live.local))
        return 0;
    Byte *player = live.local;
    if (saved_bars == LANCE_GUARD_MAX_BARS && !ptr(ptr(player, 0), V_TYPE))
        return 0;
    if (!same_hunt(&live)) {
        forget();
        hunt = live;
    }
    LanceGuardRelease effects = lance_guard_stock_release(stock, saved_bars);
    if (!effects.heal_area)
        return 0;
    heal(player);
    if (effects.grant_dash_juice) {
        const float duration = (float)(DASH_SECONDS * TICKS_PER_SECOND);
        if (*(const float *)(player + DASH) < duration)
            ((GrantDash)(main_address + GRANT_DASH))(player, 0, duration);
    }
    if (effects.attack_bonus) {
        bonus = effects.attack_bonus;
        remaining = (float)effects.attack_duration_seconds * TICKS_PER_SECOND;
#ifdef LANCE_STOCK_S4_TIMERS
        remaining = 5430.0f * 2.0f;
#endif
        refresh(player);
    }
    return saved_bars;
}

bool lance_stock_receive(void *sender, uint32_t serial)
{
    Hunt live;
    if (!ready || !sender || !current(&live) || sender == live.local)
        return false;
    unsigned slot = 0;
    while (slot < SLOTS && member(live.roster, slot) != sender)
        ++slot;
    if (slot == SLOTS)
        return false;
    if (!same_hunt(&live)) {
        forget();
        hunt = live;
    }
    Receipt *seen = receipts + slot;
    if (seen->player == sender && (int32_t)(serial - seen->serial) <= 0)
        return false;
    /* Record even a rejected cross-area/dead event, so a replay after a zone
     * change cannot turn it into a fresh heal. Write only to the local actor.
     */
    *seen = (Receipt){sender, serial};
    const Byte *other = sender;
    if (!alive(live.local) || other[AREA] != live.local[AREA] ||
        !ptr(other, EQUIP) || ptr(other, EQUIP)[WEAPON] != NATIVE_LANCE ||
        half(other, GROUP) == 0x100 || half(other, HP) <= 0)
        return false;
    return heal(live.local);
}

bool lance_stock_bind(uintptr_t game)
{
    if ((game & 0xfff) || ready)
        return ready && main_address == game;
    static const struct {
        unsigned offset, word0, word1;
    } pins[] = {
        {HUNTER_RAW, 0xe92d4ff0, 0xe24dd004},
        {0xe21bc, 0xeb000081, 0xe1a00004},
        {STATUS_TICK, 0xe3020808, 0xe0841000},
        {STATUS_TICK + 8, 0xed910a00, 0xeeb50ac0},
        {HEALTH_CHANGE, 0xe92d48f0, 0xe1a05002},
        {GRANT_DASH, 0xe92d4010, 0xe1a04000},
        {0x2a70e8, 0xe3020904, 0xe0840000},
        {EQUIP_CONTEXT, 0xe5900510, 0xe12fff1e},
        {TYPE_CONTEXT, 0xe2000007, 0xe12fff1e},
        {0x27bca0, 0xebf998cf, 0xe28dd008},
    };
    for (unsigned i = 0; i < sizeof(pins) / sizeof(*pins); ++i) {
        const uint32_t *code = (const uint32_t *)(game + pins[i].offset);
        const bool native = code[0] == pins[i].word0 && code[1] == pins[i].word1;
        if (!native) {
            relink_warning("[Frontier Lance] stock ABI");
            return false;
        }
    }
    main_address = game;
    tick_resume = game + STATUS_TICK + 8;
    return true;
}

void lance_stock_activate(void)
{
    relink_attach((const void *)(main_address + HUNTER_RAW), raw_calc, &original_raw);
    relink_attach((const void *)(main_address + STATUS_TICK), tick_hook, NULL);
    ready = true;
}
