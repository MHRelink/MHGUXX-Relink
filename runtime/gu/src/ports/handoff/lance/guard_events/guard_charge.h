#ifndef FRONTIER_LANCE_GUARD_CHARGE_H
#define FRONTIER_LANCE_GUARD_CHARGE_H

#include <stdbool.h>
#include <stdint.h>

/* Register after lance_guard_events_init. Action 46 uses native Lance guard. */
bool lance_guard_charge_init(uintptr_t game, uint16_t sub);

/* Open at 0, update while active, close with the same live player at 66
 * or before interruption. A native action switch resets its own flags. */
bool lance_guard_charge_window(void *player, uint16_t cursor);

#endif
