// Mouse look on the hunt camera's own angles (runtime/hle/mousecam.c)
#pragma once
#include <stdbool.h>
#include <stdint.h>

void mousecam_init(void);              // hooks the quest camera's stick handler
bool mousecam_active(void);            // the hunt camera takes the mouse now (its stick handler ran just now)
void mousecam_status(void);            // log where the hunt camera looks (control command "camstat")
void mousecam_add(float dx, float dy);  // counts the mouse moved (x right, y down; any thread)
// The lock-on's next large monster (runtime/lock_on.c target cycle): the hunt camera takes it on its next update.
void mousecam_target_cycle(void);       // any thread
// The button(s) (BTN_* bitmask) that toggle/cycle GU's native Target Camera right now per the player's
// Control Type & Options (or R3 when gu_content's shortcuts::target_camera remaps all layouts to R3).
uint64_t mousecam_target_buttons(void); // any thread
// The native aiming action query (FN_AIMING) last saw this hunter aiming (used by weapon_aiming)
bool mousecam_hunter_aiming(uint32_t hunter);
