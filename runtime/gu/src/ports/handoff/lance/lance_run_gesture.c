#include "relink.h"
#include "lance_run_gesture.h"

enum {
    RESET = 0, FIRST_TAP, WAIT_RELEASE, SECOND_TAP, CHECK_DIRECTION,
    NEUTRAL = 48, ENGAGED = 80,
};

static bool opposite(uint16_t angle_delta)
{
    return angle_delta >= 0x7000 && angle_delta <= 0x9000;
}

static bool aligned(uint16_t angle_delta)
{
    return angle_delta <= 0x3000 || angle_delta >= 0xd000;
}

static void age(LanceRunTap *tap, uint8_t phase_if_expired, float delta)
{
    if (tap->remaining > 0.0f) {
        tap->remaining -= delta;
    } else {
        tap->phase = phase_if_expired;
    }
}

bool lance_run_gesture_step(LanceRunGesture *gesture, uint8_t magnitude, uint16_t angle)
{
    return lance_run_gesture_poll(gesture, magnitude, angle, 2.0f);
}

/* Read every input sample. Only the timeouts use the original 30 Hz clock.
 * A single 60 Hz release between two pushes must survive either poll phase. */
bool lance_run_gesture_poll(LanceRunGesture *gesture, uint8_t magnitude, uint16_t angle, float frame_delta)
{
    if (!(frame_delta > 0.0f && frame_delta <= 8.0f))
        return false;
    const float elapsed = frame_delta * 0.5f;
    bool slot_available = true;
    for (unsigned i = 0; i < sizeof(gesture->taps) / sizeof(*gesture->taps); ++i) {
        LanceRunTap *tap = &gesture->taps[i];
        if (tap->phase == RESET && magnitude < NEUTRAL) {
            tap->phase = FIRST_TAP;
        }
        if (tap->phase == FIRST_TAP && magnitude >= ENGAGED) {
            if (!slot_available) {
                tap->phase = RESET;
                continue;
            }
            slot_available = false;
            tap->angle = angle;
            tap->peak = magnitude;
            tap->remaining = 12;
            tap->phase = WAIT_RELEASE;
        }

        const uint16_t delta = (uint16_t)(angle - tap->angle);
        if (tap->phase == WAIT_RELEASE) {
            if (magnitude >= NEUTRAL && !opposite(delta)) {
                if (magnitude > tap->peak) {
                    tap->angle = angle;
                    tap->peak = magnitude;
                }
                if (aligned(delta)) {
                    age(tap, RESET, elapsed);
                } else {
                    tap->phase = RESET;
                }
                continue;
            }
            tap->remaining = 12;
            tap->phase = SECOND_TAP;
        }
        if (tap->phase == SECOND_TAP) {
            if (magnitude < ENGAGED || opposite(delta)) {
                age(tap, magnitude < NEUTRAL ? FIRST_TAP : RESET, elapsed);
                continue;
            }
            tap->remaining = 6;
            tap->phase = CHECK_DIRECTION;
        }
        if (tap->phase != CHECK_DIRECTION) {
            continue;
        }

        if (magnitude < NEUTRAL) {
            tap->phase = FIRST_TAP;
        } else if (magnitude < ENGAGED) {
            age(tap, RESET, elapsed);
        } else if (delta <= 0x2000 || delta >= 0xe000) {
            *gesture = (LanceRunGesture){0};
            return true;
        } else if (aligned(delta)) {
            age(tap, RESET, elapsed);
        } else {
            tap->phase = RESET;
        }
    }
    return false;
}
