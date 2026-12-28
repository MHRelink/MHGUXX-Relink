#ifndef FRONTIER_LANCE_TRANSITION_H
#define FRONTIER_LANCE_TRANSITION_H

#include <stdint.h>

enum {
    LANCE_STEP = 0, LANCE_DRAWN_RUN = 1, LANCE_MIDDLE = 2,
    LANCE_BRACE_RELEASE = 3, LANCE_BRACE_RELEASE_FORWARD = 4,
    LANCE_HIGH = 5, LANCE_BRACE = 6, LANCE_BRACE_FORWARD = 7,
    LANCE_DRAW_HIGH = 8, LANCE_CEILING = 9, LANCE_FINISH = 10,
    LANCE_EVADE_THRUST = 11, LANCE_DASH_GUARD = 12, LANCE_GUARD = 13,
    LANCE_AUX_HELD = 14, LANCE_COMBINATION = 15, LANCE_RELEASE_STOCK = 16,
    LANCE_NO_ACTION = 255, LANCE_NO_COMMAND = 255
};

typedef struct {
    uint8_t action;
    uint8_t buffered_edge;
    uint16_t read_open;
    uint16_t read_closed;
    uint16_t execute_open;
    uint16_t execute_closed;
} LanceTransition;

void lance_transition_reset(LanceTransition *state, uint8_t action);

/* Absolute starting cursor in the Frontier phase, independent of the GU clip
 * and elapsed charge time. Non-motion phases and unknown actions return zero.
 */
uint16_t lance_transition_start_cursor(uint8_t action, uint8_t phase);

/* command has already won input arbitration. eligible_edges is a per-row mask
 * for current stamina, state and other runtime restrictions. Invoke after the
 * current action's events, with the current phase and animation cursor.
 */
uint8_t lance_transition_step(LanceTransition *state, uint8_t phase,
                              uint16_t cursor, uint8_t command, uint16_t eligible_edges);

/* When multiple requests are present, arbitrate only commands with a readable
 * and eligible edge. A buffered edge can execute on a later tick with no input.
 */
uint8_t lance_transition_drive(LanceTransition *state, uint8_t phase,
                              uint16_t cursor, uint32_t requests, uint16_t eligible_edges);

#endif
