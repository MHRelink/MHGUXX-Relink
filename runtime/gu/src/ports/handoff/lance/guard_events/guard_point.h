#ifndef FRONTIER_LANCE_GUARD_POINT_H
#define FRONTIER_LANCE_GUARD_POINT_H

#include <stdbool.h>
#include <stdint.h>

/* After the style and its guard observer, before enabling the running shield. */
bool lance_guard_point_init(uintptr_t game, uint16_t sub);

/* Open at action cursor 0. Close at 30 or on any exit, including interruption.
 * The timeline owns the separate attack event at cursor 10. */
bool lance_guard_point_window(void *player, uint16_t cursor);

/* Separate from the running shield. The style owns the charge and exits. */
void lance_guard_shield_window(void *player, bool enabled);
void lance_guard_strong_window(void *player);

#endif
