#include "relink.h"
#include "lance_timeline.h"

typedef struct {
    uint8_t phase;
    bool on_entry;
    uint16_t cursor;
    uint8_t kind;
    uint16_t value;
} LanceEvent;

typedef struct {
    uint16_t offset;
    uint8_t count;
} LanceEventRange;

#include "lance_events.inc"

void lance_timeline_reset(LanceTimeline *timeline, uint8_t action)
{
    *timeline = (LanceTimeline){.action = action};
}

void lance_timeline_step(LanceTimeline *timeline, uint8_t phase, uint16_t cursor,
                         bool motion_ready, LanceEventHandler handle, void *context)
{
    const uint8_t action = timeline->action;
    if (action >= sizeof(action_events) / sizeof(*action_events)) {
        return;
    }

    const LanceEventRange range = action_events[action];
    while (timeline->next_event < range.count) {
        const LanceEvent *event = &events[range.offset + timeline->next_event];
        if (phase < event->phase ||
            (phase == event->phase && !event->on_entry && (!motion_ready || cursor < event->cursor))) {
            return;
        }
        ++timeline->next_event;
        handle(context, event->kind, event->value);
        if (timeline->action != action) {
            return;
        }
    }
}
