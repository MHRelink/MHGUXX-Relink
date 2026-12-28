#ifndef FRONTIER_LANCE_INPUT_H
#define FRONTIER_LANCE_INPUT_H

#include <stdbool.h>
#include <stdint.h>

enum {
    GU_LANCE_BUTTON_X = 0x20,
    GU_LANCE_BUTTON_R = 0x40,
    GU_LANCE_BUTTON_B = 0x80,
    GU_LANCE_BUTTON_A = 0x100,
};

typedef struct {
    uint32_t pressed;
    uint32_t held;
    bool direction;
    bool can_evade;
    bool run_pulse;
    bool stock_pulse;
    bool draw_high_pulse;
    bool ceiling_pulse;
    bool brace_released;
    bool auxiliary_held;
    bool combination_pulse;
} LanceControls;

/* Command candidates are ordered against the current action's windows by
 * lance_transition_drive. Gestures and alternate layouts are decoded by the caller.
 */
uint32_t lance_input_candidates(LanceControls controls);

#endif
