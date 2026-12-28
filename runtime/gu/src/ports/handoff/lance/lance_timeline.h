#ifndef FRONTIER_LANCE_TIMELINE_H
#define FRONTIER_LANCE_TIMELINE_H

#include <stdbool.h>
#include <stdint.h>

enum {
    LANCE_EVENT_GUARD = 3,
    LANCE_EVENT_EVADE = 8,
    LANCE_EVENT_STAMINA = 10,
    LANCE_EVENT_ATTACK = 12,
    LANCE_EVENT_RELEASE_STOCK = 16,
};

typedef struct {
    uint8_t action;
    uint8_t next_event;
} LanceTimeline;

typedef void (*LanceEventHandler)(void *context, uint8_t event, uint16_t value);

void lance_timeline_reset(LanceTimeline *timeline, uint8_t action);
void lance_timeline_step(LanceTimeline *timeline, uint8_t phase, uint16_t cursor,
                         bool motion_ready, LanceEventHandler handle, void *context);

#endif
