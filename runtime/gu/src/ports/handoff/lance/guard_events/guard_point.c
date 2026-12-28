#include "relink.h"
#include "guard_point.h"
#include "lance_guard_events.h"

enum {
    GROUP = 0x2506, SUB = 0x250a, YAW = 0xfec,
    ATTACK = 0x3214, DIRECTION = 0x3218, CHIP = 0x2f4cc8,
    LANCE_HALF_ANGLE = 20025, STRONG_POWER = 50, END = 30,
};
typedef uint8_t Byte;
typedef int (*Chip)(void *, void *, int *, uint16_t);
static uintptr_t main_base;
static uint16_t shield_sub;
static void *owner;
static void *shield_owner;
static bool strong_only;

void lance_guard_shield_window(void *player, bool enabled)
{
    shield_owner = enabled ? player : 0;
    strong_only = false;
}

void lance_guard_strong_window(void *player)
{
    shield_owner = player;
    strong_only = true;
}

static bool running(const Byte *player)
{
    return lance_guard_local_player(player) &&
           *(const uint16_t *)(player + GROUP) == 0x10 &&
           *(const uint16_t *)(player + SUB) == shield_sub;
}

bool lance_guard_point_window(void *player, uint16_t cursor)
{
    if (!shield_sub || cursor >= END || !running(player)) {
        if (!player || player == owner)
            owner = 0;
        return false;
    }
    if (!cursor)
        owner = player;
    return player == owner;
}

static int accepted(void *player, uint16_t abs_angle, unsigned power, int damage)
{
    (void)abs_angle;
    /* The SDK already checked direction, guardability and Guard Up, then
     * computed effective power. Preserve the native Lance's strong chip
     * without running its guard reaction, movement or stamina debit. */
    lance_guard_confirm_point(player);
    if (power >= STRONG_POWER && damage > 0) {
        Byte *p = player;
        uint16_t angle = (uint16_t)(*(const uint32_t *)(p + YAW) + 0x4000u -
                                    *(const uint16_t *)(p + DIRECTION));
        ((Chip)(main_base + CHIP))(player, p + ATTACK, &damage, angle);
    }
    return damage;
}

const GuardPoint *lance_guard_select(void *player)
{
    static const GuardPoint guard = {LANCE_HALF_ANGLE, 0, accepted};
    static const GuardPoint shield = {32768, 0, accepted};
    if (player && player == shield_owner && lance_guard_local_player(player) &&
        *(const uint16_t *)((const Byte *)player + GROUP) == 0x10 &&
        *(const uint16_t *)((const Byte *)player + SUB) == 0x801a)
        return strong_only ? &guard : &shield;
    return player == owner && running(player) ? &guard : 0;
}

bool lance_guard_point_init(uintptr_t game, uint16_t sub)
{
    if (sub < 0x8000 || sub >= 0x8100 ||
        *(const uint32_t *)(game + 0x2f4a2c) != 0xe92d4830 ||
        *(const uint32_t *)(game + 0x2f07ec) != 0xe3500031 ||
        *(const uint32_t *)(game + 0x117dee4) != 0xebc5db77 ||
        *(const uint32_t *)(game + CHIP) != 0xe92d48f0)
        return false;
    shield_sub = sub;
    main_base = game;
    return true;
}
