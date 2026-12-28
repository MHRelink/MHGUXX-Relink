#ifndef FRONTIER_LANCE_GUARD_EVENTS_H
#define FRONTIER_LANCE_GUARD_EVENTS_H

#include <stdbool.h>
#include <stdint.h>

/* Bind once after style 51003 registered successfully. A failed bind disables
 * charging. The caller owns stock, lifecycle, HUD and release timing. */
bool lance_guard_events_init(uintptr_t game);
extern void lance_style_accepted_guard(void *player);

/* Internal helpers used only by the InPlaceGuardV1 adapter. */
void lance_guard_events_activate(void);
bool lance_style_local_player(const void *player);
bool lance_guard_local_player(const void *player);
void lance_guard_confirm_point(void *player);

#endif
