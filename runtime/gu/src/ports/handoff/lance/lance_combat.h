#ifndef FRONTIER_LANCE_COMBAT_H
#define FRONTIER_LANCE_COMBAT_H

#include "guard_stock.h"
#include "lance_timeline.h"
#include "lance_transition.h"

enum { LANCE_STOCK_ACTION = 50 };

typedef struct {
    LanceGuardStock stock;
    LanceTimeline timeline;
    LanceTransition transitions;
    uint8_t saved_bars;
} LanceCombat;

typedef struct {
    uint8_t phase;
    uint16_t cursor;
    bool motion_ready;
    uint32_t requests;
    uint16_t eligible_edges;
} LanceCombatFrame;

typedef void (*LanceStockHandler)(void *, LanceGuardStock *, uint8_t);
typedef struct {
    LanceEventHandler event;
    LanceStockHandler release;
} LanceCombatEffects;

void lance_combat_reset(LanceCombat *combat);
void lance_combat_enter(LanceCombat *combat, uint8_t action);

/* Deliver frame events before reading the transition windows. A successful
 * logical transition initializes the next action. If the motor rejects it,
 * enter the observed fallback action before the next frame.
 */
uint8_t lance_combat_step(LanceCombat *combat, LanceCombatFrame frame,
                         const LanceCombatEffects *effects, void *context);

#endif
