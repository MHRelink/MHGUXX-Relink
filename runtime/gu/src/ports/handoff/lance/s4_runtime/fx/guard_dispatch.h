#ifndef LANCE_S4_GUARD_DISPATCH_H
#define LANCE_S4_GUARD_DISPATCH_H
/* Source event scheduler only. The caller owns the player, animation clock
 * and the renderer. No global hunter state is kept here. */
#include <stdbool.h>
#include <stdint.h>

typedef struct {
    uint8_t row, event, delay, repeat;
    uint16_t mesh;
    uint8_t life, bank, slot;
} S4GuardLayer;

typedef void (*S4GuardEmit)(void *player, unsigned event, unsigned cursor,
                            const S4GuardLayer *rows, unsigned count);

typedef struct {
    float age;
    uint32_t tick;
    uint8_t counter;
    bool active;
} S4GuardFx;

static inline void s4_guard_begin(S4GuardFx *fx)
{
    *fx = (S4GuardFx){.active=true};
}

static inline void s4_guard_counter(S4GuardFx *fx, unsigned counter)
{
    if (fx->active && counter <= 127)
        fx->counter = (uint8_t)counter;
}

static inline void s4_guard_block(S4GuardFx *fx)
{
    /* 0x8180cc9e..0x8180ccbe. Preserve phase, request two blue pulses. */
    s4_guard_counter(fx, (fx->counter % 3u) + 6u);
}

static inline void s4_guard_dispatch(void *player, unsigned event, unsigned cursor,
                                     S4GuardEmit emit)
{
    static const S4GuardLayer layers[] = {
#include "guard_layers.inc"
    };
    static const uint8_t offsets[] = {0, 5, 9, 13, 17, 33, 49};
    if (!emit || event < 7u || event > 12u)
        return;
    const unsigned key = event - 7u, first = offsets[key];
    emit(player, event, cursor, layers + first, offsets[key+1] - first);
}

static inline void s4_guard_update(S4GuardFx *fx, float delta, unsigned remaining,
                                   void *player, S4GuardEmit emit)
{
    if (!fx->active || !(delta > 0.0f && delta <= 8.0f))
        return;
    fx->age += delta;
    /* 50 is the 1431 animation cursor, two GU timeline units per native
     * logic tick. Decrement the signed counter once per tick, not render. */
    while (fx->active && fx->age >= (float)(50u + 2u * fx->tick)) {
        const unsigned cursor = 50u + 2u * fx->tick;
        if (!fx->tick)
            s4_guard_dispatch(player, 7, cursor, emit);
        ++fx->tick;
        if (!(fx->counter % 3u)) {
            const unsigned event = fx->counter >= 3u ? 9u : remaining <= 1u ? 10u : 8u;
            s4_guard_dispatch(player, event, cursor, emit);
            if (!fx->counter)
                fx->counter = 3;
        }
        --fx->counter;
    }
}

static inline void s4_guard_end(S4GuardFx *fx, unsigned remaining,
                                void *player, S4GuardEmit emit)
{
    if (!fx->active)
        return;
    fx->active = false;
    s4_guard_dispatch(player, remaining <= 1u ? 12u : 11u, (unsigned)fx->age, emit);
}

#endif
