#include "relink.h"
#include "lance_combat.h"

typedef struct {
    LanceCombat *combat;
    const LanceCombatEffects *effects;
    void *context;
} EffectFrame;

static void event(void *context, uint8_t kind, uint16_t value)
{
    EffectFrame *frame = context;
    if (kind == LANCE_EVENT_RELEASE_STOCK) {
        uint8_t bars = frame->combat->saved_bars;
        frame->combat->saved_bars = 0;
        if (bars && frame->effects->release) {
            frame->effects->release(frame->context, &frame->combat->stock, bars);
        }
    } else if (frame->effects->event) {
        frame->effects->event(frame->context, kind, value);
    }
}

void lance_combat_reset(LanceCombat *combat)
{
    lance_guard_stock_reset(&combat->stock);
    lance_combat_enter(combat, LANCE_NO_ACTION);
}

void lance_combat_enter(LanceCombat *combat, uint8_t action)
{
    combat->saved_bars = action == LANCE_STOCK_ACTION ? lance_guard_stock_bars(&combat->stock) : 0;
    lance_timeline_reset(&combat->timeline, action);
    lance_transition_reset(&combat->transitions, action);
}

uint8_t lance_combat_step(LanceCombat *combat, LanceCombatFrame frame,
                         const LanceCombatEffects *effects, void *context)
{
    const uint8_t active = combat->timeline.action;
    EffectFrame event_context = {combat, effects, context};
    lance_timeline_step(&combat->timeline, frame.phase, frame.cursor, frame.motion_ready,
                        event, &event_context);
    if (combat->timeline.action != active) {
        return LANCE_NO_ACTION;
    }

    const uint8_t target = lance_transition_drive(&combat->transitions, frame.phase, frame.cursor,
                                                 frame.requests, frame.eligible_edges);
    if (target != LANCE_NO_ACTION) {
        lance_combat_enter(combat, target);
    }
    return target;
}
