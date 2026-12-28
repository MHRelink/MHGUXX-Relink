#include "relink.h"
#include "lance_attack.h"
#include "../lance_motion.h"

/* GU 1.4.0 PC, FB08F1D20FD1204FE7070672777F869B. Use the native helpers
 * inside main+2b72d4. No code hooks, table edits or shared template writes. */
enum {
    CONTROL = 0x188ca48, PLAYERS = 0x1885b58, QUEST = 0x188ad90,
    HIT_MANAGER = 0x1857830, LANCE_VTABLE = 0x174b4f0,
    ATTACK_OPTIONS = 0x162891c, DRAWN = 0x2a263c, MOTION = 0x53a058,
    LOOKUP = 0x2a8a88, CREATE = 0x168960, BIND_MOTION = 0x1696c4,
    APPLY_OPTIONS = 0x2b76cc,
    HIT_SLOT = 0x3020, HIT_DATA = 0x3198, HIT_SIZE = 0x319c, PUBLISHED = 0x31b4,
    ACTIVE = 5, FLAGS = 48, POWER = 56, STUN = 86, DELAY = 92, DURATION = 96,
    GU_PER_FRONTIER_TICK = 2,
};

typedef uint8_t Byte;
typedef const Byte *(*GetRow)(Byte *, int);
typedef unsigned (*GetValue)(Byte *);
typedef void (*Create)(Byte *, int, Byte *, const Byte *, const Byte *, int, int, int);
typedef void (*BindMotion)(Byte *, unsigned, int, int, int);
typedef void (*ApplyOptions)(Byte *, Byte *, const Byte *, uint32_t);

static const Byte *ptr(const Byte *base, unsigned offset)
{
    return *(const Byte *const *)(base + offset);
}

static uint32_t word(const Byte *base, unsigned offset)
{
    return *(const uint32_t *)(base + offset);
}

static uint16_t half(const Byte *base, unsigned offset)
{
    return *(const uint16_t *)(base + offset);
}

/* Relink dispatches the HDP lookup without rewriting the retail code words. */
static bool lookup_supported(const Byte *game)
{
    return word(game, LOOKUP) == 0xe3032198 && word(game, LOOKUP + 4) == 0xe7900002;
}

/* WaterRuntimeV1 wraps GU's motion getter globally, including on land.
 * Accept only the verified af2f71e6 or f6bd7ec3 service, dispatch slot and GU tail.
 * Always call through +53a058 so the water owner sees the request. */
static bool motion_getter_supported(const Byte *game)
{
    const uint32_t *site = (const uint32_t *)(game + MOTION);
    if (site[0] == 0xe1a01000)
        return true;
    if (site[0] != 0xe51ff004 || site[2] != 0xe1d110b0 ||
        site[3] != 0xe59220c0 || site[4] != 0xe12fff12 ||
        word(game,0x7aef68) != 0xe1a01000 || word(game,0x7aef6c) != 0xe59f0030)
        return false;
    typedef const uint32_t *(*DtiLookup)(uint32_t);
    const uint32_t *dti = ((DtiLookup)(game+0x7aef68))(0x0b1d26c0); /* mhgu::WaterRuntimeV1 */
    if (!dti || dti[8] != 0x31545257 || !dti[9] || (dti[9] & 3u))
        return false;
    const uint32_t *api = (const uint32_t *)dti[9];
    const bool revised = (dti[9] & 0xffffu) == 0xe028;
    const uintptr_t owner = dti[9] - (revised ? 0x22e028u : 0x22d028u);
    if (revised && (!owner || word((const Byte *)owner,0x40) != 0xd4fc60d4 ||
                    word((const Byte *)owner,0x44) != 0xec53da4a))
        return false;
    if (!owner || (owner & 0xffffu) || api[0] != dti[8] || api[1] != 1 || api[2] != 0x58 ||
        api[6] != owner+0x10f0 || api[11] != owner+0x141c || api[12] != owner+0x23e4 ||
        site[1] != owner+(revised ? 0xaba3c : 0xab6b0))
        return false;
    const uint32_t *entry = (const uint32_t *)site[1];
    const uint32_t *dispatch = (const uint32_t *)(owner+(revised ? 0xab4e8 : 0xab15c));
    return entry[0]==0xe92d5000 && entry[1]==0xe300c043 &&
           entry[2]==0xeafffea7 && entry[3]==0xe320f000 &&
           dispatch[0]==0xe24ddb02 && dispatch[1]==0xe24ddc02 &&
           dispatch[2]==0xe88d0fff && dispatch[3]==0xe1a0000c && dispatch[19]==(revised ? 0xebfffab9u : 0xebfffad1u);
}

static bool supported(const Byte *game)
{
    return word(game, CREATE) == 0xe92d48f0 && word(game, CREATE + 4) == 0xe1a04000 &&
           lookup_supported(game) &&
           word(game, BIND_MOTION) == 0xe590c030 && word(game, BIND_MOTION + 4) == 0xe38ccc01 &&
           word(game, APPLY_OPTIONS) == 0xe92d4ff0 && word(game, APPLY_OPTIONS + 4) == 0xe24dd01c &&
           motion_getter_supported(game) && word(game, DRAWN) == 0xe3021749 &&
           word(game, 0x2b737c) == 0xebfac577 && word(game, 0x2b74f8) == 0xeb000073 &&
           word(game, ATTACK_OPTIONS) == 7 && word(game, 0x2b7ed4) == 0xe12fff1e;
}

static bool local_slot(const Byte *p, const Byte *game)
{
    const Byte *players = ptr(game, PLAYERS), *control = ptr(game, CONTROL);
    const Byte *quest = ptr(game, QUEST);
    if (!players || !control || !quest || quest[80] != 2 || !ptr(game, HIT_MANAGER))
        return false;
    const unsigned slot = word(control, 0x30);
    if (slot >= 4 || ptr(players, 0x1c + 4 * slot) != p ||
        (p[0x13cc] & 5) != 1 || (int16_t)half(p, 0x13d6) <= 0 ||
        half(p, 0x2506) != 0x10 || (unsigned)(half(p, 0x250a) - 0x8000) >= 256 ||
        half(p, 0x4b4) == 0xffff || p[HIT_SLOT + ACTIVE])
        return false;
    const Byte *equip = ptr(p, 0x13c4), *vt = ptr(p, 0);
    return equip && equip[0x4d4] == 3 && vt == game + LANCE_VTABLE &&
           ptr(vt, 0x7c4) == game + 0x117e368 && ptr(vt, 0x7c8) == game + 0x2b7ed4;
}

/* Map only to rows verified against GU's player/quest/w03.arc.
 * Hit size index 0 is the lance, 1 the shield. Keep the original hit class,
 * shape, element, sharpness, skill processing and motion cancellation. */
static unsigned template_id(uint16_t attack, LanceHitProfile profile)
{
    if (profile.hit_kind == LANCE_HIT_SHIELD)
        return 14;
    if (attack == 20)
        return 2;
    if (!profile.hit_delay_ticks)
        return 17;
    return profile.hit_delay_ticks == 8 ? 4 : 1;
}

static bool valid_template(const Byte *row, unsigned id)
{
    if (!row || row[8] != 1 || word(row, 12) != (id == 14 ? 1u : 2u) ||
        row[32] != (id == 14) || row[33] != (id == 14 ? 2 : 0))
        return false;
    switch (id) {
    case 1:  return word(row, 0) == 0x000a0014 && half(row, 4) == 20 && row[34] == 226;
    case 2:  return word(row, 0) == 0x000a0024 && half(row, 4) == 27 && row[34] == 226;
    case 4:  return word(row, 0) == 0x00080010 && half(row, 4) == 22 && !row[34];
    case 14: return word(row, 0) == 0x0008000a && half(row, 4) == 14 && row[34] == 27;
    case 17: return word(row, 0) == 0x00050000 && half(row, 4) == 16 && !row[34];
    default: return false;
    }
}

bool lance_attack_publish(void *player, uintptr_t game, uint16_t attack)
{
    const LanceHitProfile profile = lance_hit_profile_for_attack(attack);
    const Byte *base = (const Byte *)game;
    Byte *p = player;
    if (!profile.motion_value || !profile.hit_active_ticks || !p)
        return false;
    if (!supported(base)) {
        relink_warning("[Frontier Lance] unsupported attack ABI");
        return false;
    }
    if (!local_slot(p, base)) {
        relink_warning("[Frontier Lance] invalid local attack slot");
        return false;
    }
    const Byte *data = ptr(p, HIT_DATA), *size = ptr(p, HIT_SIZE);
    if (!data || !size || !ptr(data, 0) || !ptr(data, 0x64) || !ptr(data, 0x68) ||
        ptr(ptr(data, 0), 0x40) != base + 0x270d8c ||
        ptr(ptr(data, 0), 0x44) != base + 0x270d98) {
        relink_warning("[Frontier Lance] invalid attack HDP");
        return false;
    }
    const unsigned id = template_id(attack, profile);
    const Byte *row = ((GetRow)(game + LOOKUP))(p, id);
    if (!valid_template(row, id)) {
        relink_warning("[Frontier Lance] invalid attack row");
        return false;
    }

    Byte *hit = p + HIT_SLOT;
    const uint32_t opts = word(base, ATTACK_OPTIONS) | (((GetValue)(game + DRAWN))(p) ? 0x10 : 0);
    ((Create)(game + CREATE))(hit, 0, p, row, size, row[32], 15, 1);
    /* Option set zero has bit 0 enabled. GU adds 0x20 at +2b73a0. */
    *(uint32_t *)(hit + FLAGS) = 0x02000628;
    ((BindMotion)(game + BIND_MOTION))(hit, ((GetValue)(game + MOTION))(p), 0, 0, 0);
    /* Delays start at the Frontier event. Subtracting the GU animation
     * cursor a second time would expire hits triggered later in the motion. */
    *(uint16_t *)(hit + POWER) = profile.motion_value;
    hit[STUN] = profile.stun;
    *(float *)(hit + DELAY) = (float)(profile.hit_delay_ticks * GU_PER_FRONTIER_TICK);
    *(float *)(hit + DURATION) = (float)(profile.hit_active_ticks * GU_PER_FRONTIER_TICK);
    ((ApplyOptions)(game + APPLY_OPTIONS))(p, hit, row, opts);
    *(uint32_t *)(p + PUBLISHED) = 1;
    /* The native post-callback +7c8 is a verified bx lr for this weapon. */
    return true;
}
