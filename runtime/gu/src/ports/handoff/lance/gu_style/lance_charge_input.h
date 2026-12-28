#ifndef FRONTIER_LANCE_CHARGE_INPUT_H
#define FRONTIER_LANCE_CHARGE_INPUT_H

#include "../lance_input.h"

/* DualSense mapping requested for this style. Keep this separate from
 * Frontier action 46 (guard advance), and from the stick double tap.
 * The caller owns quest, stamina and player checks. Only a fresh chord in
 * a legal starting posture may override the single-button guard paths. */
static inline bool fl_charge_chord(LanceControls controls, bool drawn,
                                   uint16_t group, uint16_t sub)
{
    const uint32_t chord = GU_LANCE_BUTTON_R | GU_LANCE_BUTTON_X | GU_LANCE_BUTTON_A;
    const bool posture = ((group == 1 || group == 2) && sub == 0) ||
                         (group == 0x20 && (sub <= 2 || sub == 6)); /* 06: walking guard */
    return drawn && posture && (controls.held & chord) == chord &&
           (controls.pressed & chord) != 0 && !(controls.held & GU_LANCE_BUTTON_B);
}

/* Only for an already-running chord dash on a later poll. Releasing R
 * or retaining A must not suppress the next individual X edge. */
static inline bool fl_charge_finish(LanceControls controls)
{
    const uint32_t attacks = GU_LANCE_BUTTON_X | GU_LANCE_BUTTON_A | GU_LANCE_BUTTON_B;
    return (controls.pressed & attacks) == GU_LANCE_BUTTON_X;
}

#endif
