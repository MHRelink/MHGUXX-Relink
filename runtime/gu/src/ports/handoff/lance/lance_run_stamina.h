#ifndef FRONTIER_LANCE_RUN_STAMINA_H
#define FRONTIER_LANCE_RUN_STAMINA_H

#include <stdbool.h>
#include <stdint.h>

void lance_run_stamina_activate(void);
bool lance_run_stamina_bind(uintptr_t game, uint16_t run_slot, uint16_t shield_slot, uint16_t brace_slot);
void lance_run_stamina_drain(void *player, float amount);
void lance_run_stamina_sprint(void *player);
void lance_run_stamina_tick(void *player);

#endif
