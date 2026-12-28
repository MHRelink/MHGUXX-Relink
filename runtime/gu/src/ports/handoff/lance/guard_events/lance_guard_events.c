#include "relink.h"
#include "lance_guard_events.h"

/* PC 0.22.1, main FB08F1D20FD1204FE7070672777F869B. */
enum {
    GUARD_CALL = 0x2ee5a4, GUARD = 0x2f0670,
    QUEST = 0x188ad90, CONTROL = 0x188ca48, PLAYERS = 0x1885b58,
    LOCAL_SLOT = 0x30, FIRST_PLAYER = 0x1c, STATUS = 80, HUNTING = 2,
    EQUIP = 0x13c4, WEAPON = 0x4d4, LANCE = 3,
    FLAGS = 0x13cc, HP = 0x13d6, ACTION_FLAGS = 0x2510,
    PENDING = 0x31e0, MONSTER_ID = 0x321a, SOURCE = 0x3256,
};

typedef uint8_t Byte;
typedef int (*Guard)(void *, unsigned, int *, Byte *);

static uintptr_t main_base;
static uintptr_t guard_return __attribute__((used));
typedef struct { void *player; bool point; } GuardFrame;
static GuardFrame *current;

static const Byte *ptr(const Byte *addr, unsigned offset)
{
    return *(const Byte *const *)(addr + offset);
}

/* The style and HUD can outlive guard effects during the return timer. */
bool lance_style_local_player(const void *player)
{
    const Byte *p = player;
    if (!p ||
        (p[FLAGS] & 5) != 1 || *(const int16_t *)(p + HP) <= 0)
        return false;
    const Byte *game = (const Byte *)main_base;
    const Byte *control = ptr(game, CONTROL);
    const Byte *players = ptr(game, PLAYERS), *equip = ptr(p, EQUIP);
    if (!control || !players ||
        !equip || equip[WEAPON] != LANCE)
        return false;
    const unsigned slot = *(const uint32_t *)(control + LOCAL_SLOT);
    return slot < 4 && ptr(players, FIRST_PLAYER + 4 * slot) == p;
}

bool lance_guard_local_player(const void *player)
{
    const Byte *quest = ptr((const Byte *)main_base, QUEST);
    return quest && quest[STATUS] == HUNTING && lance_style_local_player(player);
}

static bool eligible(const Byte *p)
{
    /* Native record for a direct or indirect monster owner. */
    return p && p[PENDING] && p[SOURCE] == 2 &&
           *(const uint16_t *)(p + MONSTER_ID) != 0xffff &&
           lance_guard_local_player(p);
}

void lance_guard_confirm_point(void *player)
{
    if (current && current->player == player)
        current->point = true;
}

static __attribute__((used, noinline)) int lance_guard_result(
    void *player, unsigned type, int *damage, Byte *perfect)
{
    const bool candidate = eligible(player);
    const bool manual = candidate && (((const Byte *)player)[ACTION_FLAGS] & 0x10);
    GuardFrame frame = {player, false};
    GuardFrame *previous = current;
    const bool tracked = candidate || (previous && previous->player == player);
    if (tracked)
        current = &frame;
    /* Enter the existing GU / Estrellian / Chifu chain exactly once.
     * The native reaction can clear ACTION_FLAGS before returning. */
    const int result = ((Guard)(main_base + GUARD))(player, type, damage, perfect);
    if (tracked)
        current = previous;
    if (result == 1 && candidate && (manual || frame.point)) {
        if (relink_lance_selected(player))
            lance_style_accepted_guard(player);
    }
    return result;
}

/* Reproduce the two displaced instructions, then route the following BL
 * through the observer. Return to GU's own cmp r0, #1 with SP unchanged. */
static __attribute__((naked)) void guard_call(void)
{
    __asm__ volatile(
        "mov r0, r9\n"
        "strb r6, [sp, #0x1b]\n"
        "bl lance_guard_result\n"
        "ldr ip, 1f\n"
        "2: ldr pc, [pc, ip]\n"
        "1: .word guard_return - (2b + 8)\n");
}

bool lance_guard_events_init(uintptr_t game)
{
    const uint32_t *site = (const uint32_t *)(game + GUARD_CALL);
    const uint32_t *manual = (const uint32_t *)(game + 0x2f2e7c);
    const uint32_t *monster = (const uint32_t *)(game + 0x2f643c);
    if (site[-2] != 0xe3030217 || site[-1] != 0xe7d9a000 ||
        site[0] != 0xe1a00009 || site[1] != 0xe5cd601b || site[2] != 0xeb00082f ||
        site[3] != 0xe3500001 || site[4] != 0x1a00004b ||
        manual[1] != 0xe3a02010 || manual[3] != 0xebfe4032 ||
        monster[0] != 0xe303121a || monster[1] != 0xe30f2fff)
        return false;
    main_base = game;
    guard_return = game + GUARD_CALL + 12;
    return true;
}

void lance_guard_events_activate(void)
{
    relink_attach((const void *)(main_base + GUARD_CALL), guard_call, NULL);
}
