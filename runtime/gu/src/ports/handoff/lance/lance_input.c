#include "relink.h"
#include "lance_input.h"
#include "lance_transition.h"

#define COMMAND_BIT(command) (1u << (command))

uint32_t lance_input_candidates(LanceControls controls)
{
    uint32_t result = 0;
    const bool guard = (controls.held & GU_LANCE_BUTTON_R) != 0;
    const bool middle = (controls.pressed & GU_LANCE_BUTTON_X) != 0;
    const bool high = (controls.pressed & GU_LANCE_BUTTON_A) != 0;

    if (controls.can_evade && (controls.pressed & GU_LANCE_BUTTON_B)) {
        result |= COMMAND_BIT(LANCE_STEP);
        if (guard) {
            result |= COMMAND_BIT(LANCE_EVADE_THRUST);
        }
    }
    if (controls.run_pulse) {
        result |= COMMAND_BIT(LANCE_DRAWN_RUN);
    }
    if (middle) {
        result |= COMMAND_BIT(LANCE_MIDDLE);
        if (guard) {
            result |= COMMAND_BIT(LANCE_FINISH);
        }
    }
    if (high) {
        result |= COMMAND_BIT(LANCE_HIGH);
        if (guard) {
            result |= COMMAND_BIT(LANCE_BRACE);
            if (controls.direction) {
                result |= COMMAND_BIT(LANCE_BRACE_FORWARD);
            }
        }
    }
    if (controls.ceiling_pulse) {
        result |= COMMAND_BIT(LANCE_CEILING);
    }
    if (controls.stock_pulse) {
        result |= COMMAND_BIT(LANCE_RELEASE_STOCK);
    }
    if (controls.draw_high_pulse) {
        result |= COMMAND_BIT(LANCE_DRAW_HIGH);
    }
    if (controls.brace_released) {
        result |= COMMAND_BIT(LANCE_BRACE_RELEASE);
        if (controls.direction) {
            result |= COMMAND_BIT(LANCE_BRACE_RELEASE_FORWARD);
        }
    }
    if (controls.auxiliary_held) {
        result |= COMMAND_BIT(LANCE_AUX_HELD);
    }
    if (controls.combination_pulse) {
        result |= COMMAND_BIT(LANCE_COMBINATION);
    }
    if (controls.pressed & GU_LANCE_BUTTON_R) {
        result |= COMMAND_BIT(LANCE_DASH_GUARD);
    }
    if (guard) {
        result |= COMMAND_BIT(LANCE_GUARD);
    }
    return result;
}
