#ifndef FRONTIER_LANCE_MOTION_H
#define FRONTIER_LANCE_MOTION_H

#include <stdint.h>

typedef enum {
    LANCE_THRUST_MIDDLE,
    LANCE_THRUST_HIGH,
    LANCE_THRUST_CEILING,
    LANCE_THRUST_DRAW_MIDDLE,
    LANCE_THRUST_DRAW_HIGH,
    LANCE_THRUST_BRACED,
    LANCE_THRUST_BRACED_CHARGED,
    LANCE_THRUST_JUMP,
    LANCE_THRUST_FINISH,
    LANCE_THRUST_EVADE,
    LANCE_SHIELD_CHARGE_TRAVEL,
    LANCE_SHIELD_CHARGE_STRIKE,
    LANCE_SHIELD_DASH,
    LANCE_MOVE_COUNT
} LanceMove;

typedef enum {
    LANCE_HIT_THRUST,
    LANCE_HIT_SHIELD,
} LanceHitKind;

typedef struct {
    uint8_t motion_value;
    uint8_t stun;
    uint8_t hit_delay_ticks;
    uint8_t hit_active_ticks;
    LanceHitKind hit_kind;
} LanceHitProfile;

enum { LANCE_STANDARD_THRUST_LIMIT = 4 };

/* For middle, high and ceiling thrusts, hit_number is 1 through 4.
 * Other moves use 0; multi-hit shield charge phases have separate entries.
 * Hit timings count logic ticks from creation of the attack instance.
 * Zero motion value indicates an unsupported phase or an invalid move.
 */
LanceHitProfile lance_hit_profile(LanceMove move, unsigned hit_number);

/* Lookup the attack requested by an event 12. */
LanceHitProfile lance_hit_profile_for_attack(unsigned attack);

#endif
