#include "relink.h"
#include "lance_area_guard.h"

enum { START_HOLD_TICKS = 10, MIN_GUARD_CURSOR = 120 };

bool lance_area_guard_arm(LanceAreaGuard *guard, bool held, bool crossed_start)
{
    if (guard->active || guard->charge < LANCE_AREA_GUARD_READY || !held) {
        guard->arm_polls = 0;
        return false;
    }
    if (guard->arm_polls < START_HOLD_TICKS) {
        ++guard->arm_polls;
    }
    return crossed_start && guard->arm_polls >= START_HOLD_TICKS;
}

bool lance_area_guard_enter(LanceAreaGuard *guard, unsigned guard_skill)
{
    if (guard->active || guard->charge < LANCE_AREA_GUARD_READY || guard_skill > 2) {
        return false;
    }
    guard->charge = 0;
    guard->blocks_left = (uint8_t)(2 + 2 * guard_skill);
    guard->arm_polls = 0;
    guard->active = true;
    guard->blocked = false;
    return true;
}

bool lance_area_guard_accept(LanceAreaGuard *guard)
{
    if (!guard->active || !guard->blocks_left) {
        return false;
    }
    --guard->blocks_left;
    guard->blocked = true;
    return true;
}

LanceAreaExit lance_area_guard_exit(LanceAreaGuard *guard, uint16_t cursor,
                                  bool held, bool can_hold)
{
    if (!guard->active || cursor < MIN_GUARD_CURSOR || (held && can_hold && guard->blocks_left)) {
        return LANCE_AREA_HOLD;
    }
    guard->active = false;
    return guard->blocked ? LANCE_AREA_EXIT_BLOCKED : LANCE_AREA_EXIT_NO_BLOCK;
}

void lance_area_guard_recover(LanceAreaGuard *guard, LanceAreaRecovery recovery,
                             unsigned ticks)
{
    static const unsigned rates[] = {37, 41, 47, 30};
    if (guard->active || guard->charge >= LANCE_AREA_GUARD_READY ||
        (unsigned)recovery >= sizeof(rates) / sizeof(*rates)) {
        return;
    }
    const unsigned missing = LANCE_AREA_GUARD_READY - guard->charge;
    const unsigned rate = rates[recovery];
    if (ticks > missing / rate) {
        guard->charge = LANCE_AREA_GUARD_READY;
    } else {
        guard->charge += ticks * rate;
    }
}
