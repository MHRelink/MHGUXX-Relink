#ifndef FRONTIER_LANCE_RUN_GESTURE_H
#define FRONTIER_LANCE_RUN_GESTURE_H

#include <stdbool.h>
#include <stdint.h>

typedef struct {
    uint8_t phase;
    uint8_t peak;
    uint16_t angle;
    float remaining;
} LanceRunTap;

typedef struct {
    LanceRunTap taps[3];
} LanceRunGesture;

bool lance_run_gesture_step(LanceRunGesture *gesture, uint8_t magnitude, uint16_t angle);
bool lance_run_gesture_poll(LanceRunGesture *gesture, uint8_t magnitude, uint16_t angle, float delta);

#endif
