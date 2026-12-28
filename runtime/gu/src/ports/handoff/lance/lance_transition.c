#include "relink.h"
#include "lance_transition.h"

#include <stdbool.h>

enum { MARK_ENTRY, MARK_CURSOR, MARK_END };

typedef struct {
    uint8_t phase;
    uint8_t mode;
    uint16_t cursor;
} LanceMarker;

typedef struct {
    uint8_t command, target, rank;
    LanceMarker read_from, read_until, execute_from, execute_until;
} LanceEdge;

typedef struct {
    uint16_t offset;
    uint8_t count;
} LanceEdgeRange;

#include "lance_edges.inc"

uint16_t lance_transition_start_cursor(uint8_t action, uint8_t phase)
{
    /* Nonzero motion starts in frontier_reference/lance_reference.json.
     * check_lance_windows.py compares all phases against the reference.
     */
    if (phase == 1) {
        return action == 8 ? 34 : action == 47 ? 30 : 0;
    }
    if (phase != 0) {
        return 0;
    }
    switch (action) {
    case 9: case 10: case 11: case 12: case 13: case 18: case 19: return 10;
    case 14: return 6;
    case 25: case 31: case 36: case 41: return 14;
    case 26: return 46;
    case 48: return 2;
    default: return 0;
    }
}

static bool reached(LanceMarker marker, uint8_t phase, uint16_t cursor)
{
    if (phase != marker.phase) {
        return phase > marker.phase;
    }
    return marker.mode == MARK_ENTRY ||
           (marker.mode == MARK_CURSOR && cursor >= marker.cursor);
}

static void update_window(uint16_t bit, LanceMarker from, LanceMarker until,
                          uint8_t phase, uint16_t cursor, uint16_t *open, uint16_t *closed)
{
    if (*open & bit) {
        if (reached(until, phase, cursor)) {
            *closed |= bit;
        }
    } else if (reached(from, phase, cursor)) {
        *open |= bit;
    }
}

void lance_transition_reset(LanceTransition *state, uint8_t action)
{
    *state = (LanceTransition){.action = action, .buffered_edge = LANCE_NO_ACTION};
}

static uint8_t choose_command(uint32_t readable)
{
    static const uint8_t priority[] = {
        LANCE_EVADE_THRUST, LANCE_STEP, LANCE_DRAWN_RUN, LANCE_FINISH, LANCE_CEILING,
        LANCE_RELEASE_STOCK, LANCE_MIDDLE, LANCE_DRAW_HIGH, LANCE_BRACE_FORWARD,
        LANCE_BRACE, LANCE_HIGH, LANCE_BRACE_RELEASE_FORWARD, LANCE_BRACE_RELEASE,
        LANCE_COMBINATION, LANCE_AUX_HELD, LANCE_DASH_GUARD, LANCE_GUARD,
    };

    for (unsigned i = 0; i < sizeof(priority) / sizeof(*priority); ++i) {
        if (readable & (1u << priority[i])) {
            return priority[i];
        }
    }
    return LANCE_NO_COMMAND;
}

uint8_t lance_transition_drive(LanceTransition *state, uint8_t phase,
                              uint16_t cursor, uint32_t requests, uint16_t eligible_edges)
{
    if (state->action >= sizeof(action_edges) / sizeof(*action_edges)) {
        return LANCE_NO_ACTION;
    }

    const LanceEdgeRange range = action_edges[state->action];
    const LanceEdge *action = &edges[range.offset];
    const unsigned min_rank = state->buffered_edge == LANCE_NO_ACTION
        ? 0 : (unsigned)action[state->buffered_edge].rank + 1;

    uint16_t capture_edges = 0;
    uint32_t readable = 0;
    for (unsigned i = 0; i < range.count; ++i) {
        const uint16_t bit = (uint16_t)(1u << i);
        const LanceEdge *edge = &action[i];
        update_window(bit, edge->read_from, edge->read_until, phase, cursor,
                      &state->read_open, &state->read_closed);
        update_window(bit, edge->execute_from, edge->execute_until, phase, cursor,
                      &state->execute_open, &state->execute_closed);
        if ((eligible_edges & bit & (state->read_open ^ state->read_closed)) &&
            edge->rank >= min_rank) {
            capture_edges |= bit;
            readable |= 1u << edge->command;
        }
    }

    const uint8_t command = choose_command(readable & requests);
    for (unsigned i = 0; i < range.count; ++i) {
        if ((capture_edges & (1u << i)) && action[i].command == command) {
            state->buffered_edge = (uint8_t)i;
        }
    }

    const uint8_t selected = state->buffered_edge;
    if (selected != LANCE_NO_ACTION &&
        (eligible_edges & (state->execute_open ^ state->execute_closed) & (1u << selected))) {
        const uint8_t target = action[selected].target;
        lance_transition_reset(state, target);
        return target;
    }
    return LANCE_NO_ACTION;
}

uint8_t lance_transition_step(LanceTransition *state, uint8_t phase,
                              uint16_t cursor, uint8_t command, uint16_t eligible_edges)
{
    const uint32_t requests = command < 32 ? 1u << command : 0;
    return lance_transition_drive(state, phase, cursor, requests, eligible_edges);
}
