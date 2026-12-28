#ifndef FRONTIER_LANCE_AREA_GUARD_H
#define FRONTIER_LANCE_AREA_GUARD_H

#include <stdbool.h>
#include <stdint.h>

enum { LANCE_AREA_GUARD_READY = 100000 };

typedef enum {
    LANCE_GUARD_RECOVERY_NORMAL,
    LANCE_GUARD_RECOVERY_FOCUS_1,
    LANCE_GUARD_RECOVERY_FOCUS_2,
    LANCE_GUARD_RECOVERY_SLOW,
} LanceAreaRecovery;

typedef enum {
    LANCE_AREA_HOLD,
    LANCE_AREA_EXIT_NO_BLOCK,
    LANCE_AREA_EXIT_BLOCKED,
} LanceAreaExit;

typedef struct {
    uint32_t charge;
    uint8_t blocks_left;
    uint8_t arm_polls;
    bool active;
    bool blocked;
} LanceAreaGuard;

bool lance_area_guard_arm(LanceAreaGuard *guard, bool held, bool crossed_start);
bool lance_area_guard_enter(LanceAreaGuard *guard, unsigned guard_skill);
bool lance_area_guard_accept(LanceAreaGuard *guard);
LanceAreaExit lance_area_guard_exit(LanceAreaGuard *guard, uint16_t cursor,
                                  bool held, bool can_hold);
void lance_area_guard_recover(LanceAreaGuard *guard, LanceAreaRecovery recovery,
                             unsigned ticks);

#endif
