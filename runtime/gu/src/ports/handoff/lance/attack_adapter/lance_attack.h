#ifndef FRONTIER_LANCE_ATTACK_H
#define FRONTIER_LANCE_ATTACK_H

#include <stdbool.h>
#include <stdint.h>

/* Call only from style 51003's local update, once per event 12, after motion
 * submission. Suppress the borrowed row's native weapon_event for that phase.
 * True means a hit record was created, not that a monster was struck. */
bool lance_attack_publish(void *player, uintptr_t game, uint16_t attack);

#endif
