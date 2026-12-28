#include "relink.h"
#include "guard_charge.h"
#include "lance_guard_events.h"

enum {
    GROUP = 0x2506, SUB = 0x250a, FLAGS = 0x2510,
    CHARGE_SUB = 0x8010, CLOSE = 66,
    GUARD_BIT = 0x10, SET = 0x283238, CLEAR = 0x28321c,
};
typedef void (*FlagOp)(void *, uint64_t);
static uintptr_t main_base;
static void *owner;

static bool charge_slot(const uint8_t *p)
{
    return *(const uint16_t *)(p + GROUP) == 0x10 &&
           *(const uint16_t *)(p + SUB) == CHARGE_SUB;
}

bool lance_guard_charge_init(uintptr_t game, uint16_t sub)
{
    if (sub != CHARGE_SUB)
        return false;
    const uint32_t *set = (const uint32_t *)(game + SET);
    const uint32_t *clear = (const uint32_t *)(game + CLEAR);
    /* GU action flags +2510/+2514. The native Lance uses these exact calls
     * with mask 0x10. A normal transition clears both words before entry. */
    if (set[0] != 0xe3021510 || set[3] != 0xe1812002 || set[4] != 0xe18c3003 ||
        set[5] != 0xe1c020f0 || clear[0] != 0xe3021510 ||
        clear[3] != 0xe1c12002 || clear[4] != 0xe1cc3003 || clear[5] != 0xe1c020f0 ||
        *(const uint32_t *)(game + 0x1179ed0) != 0xebc424d8 ||
        *(const uint32_t *)(game + 0x1179f94) != 0xebc424a0 ||
        *(const uint32_t *)(game + 0x2830c8) != 0xe5856000 ||
        *(const uint32_t *)(game + 0x2830cc) != 0xe5836000 ||
        *(const uint32_t *)(game + 0x2f2d5c) != 0xebfecbd6)
        return false;
    main_base = game;
    return true;
}

bool lance_guard_charge_window(void *player, uint16_t cursor)
{
    if (!player) {
        owner = 0;
        return false;
    }
    const uint8_t *p = player;
    const bool active = charge_slot(p);
    if (!active || cursor >= CLOSE || !lance_guard_local_player(p) ||
        !relink_lance_selected(player)) {
        if (owner == player) {
            /* Recoil can already have switched to a GU-owned guard action.
             * Leave the new action's flags alone. */
            if (active)
                ((FlagOp)(main_base + CLEAR))(player, GUARD_BIT);
            owner = 0;
        }
        return false;
    }
    if (!cursor && !(p[FLAGS] & GUARD_BIT)) {
        ((FlagOp)(main_base + SET))(player, GUARD_BIT);
        owner = player;
    }
    return player == owner && (p[FLAGS] & GUARD_BIT);
}
