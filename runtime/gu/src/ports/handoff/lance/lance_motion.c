#include "relink.h"
#include "lance_motion.h"

static const uint8_t thrust_motion[][LANCE_STANDARD_THRUST_LIMIT] = {
    [LANCE_THRUST_MIDDLE] = {32, 32, 32, 38},
    [LANCE_THRUST_HIGH] = {35, 35, 35, 38},
    [LANCE_THRUST_CEILING] = {38, 38, 38, 43},
};

static const uint8_t thrust_delay[] = {10, 8, 8};
static const uint8_t thrust_duration[] = {5, 4, 4};

static const LanceHitProfile special_hits[LANCE_MOVE_COUNT] = {
    [LANCE_THRUST_DRAW_MIDDLE] = {36, 0, 18, 5, LANCE_HIT_THRUST},
    [LANCE_THRUST_DRAW_HIGH] = {36, 0, 8, 4, LANCE_HIT_THRUST},
    [LANCE_THRUST_BRACED] = {50, 0, 0, 4, LANCE_HIT_THRUST},
    [LANCE_THRUST_BRACED_CHARGED] = {78, 0, 0, 4, LANCE_HIT_THRUST},
    [LANCE_THRUST_JUMP] = {50, 0, 0, 4, LANCE_HIT_THRUST},
    [LANCE_THRUST_FINISH] = {91, 0, 0, 6, LANCE_HIT_THRUST},
    [LANCE_THRUST_EVADE] = {30, 0, 0, 4, LANCE_HIT_THRUST},
    [LANCE_SHIELD_CHARGE_TRAVEL] = {3, 5, 0, 30, LANCE_HIT_SHIELD},
    [LANCE_SHIELD_CHARGE_STRIKE] = {25, 10, 0, 6, LANCE_HIT_SHIELD},
    [LANCE_SHIELD_DASH] = {25, 13, 0, 6, LANCE_HIT_SHIELD},
};

LanceHitProfile lance_hit_profile(LanceMove move, unsigned hit_number)
{
    if ((unsigned)move >= LANCE_MOVE_COUNT) {
        return (LanceHitProfile){0};
    }

    if (move <= LANCE_THRUST_CEILING) {
        if (hit_number == 0 || hit_number > LANCE_STANDARD_THRUST_LIMIT) {
            return (LanceHitProfile){0};
        }
        return (LanceHitProfile){thrust_motion[move][hit_number - 1], 0,
                                 thrust_delay[move], thrust_duration[move], LANCE_HIT_THRUST};
    }

    return hit_number == 0 ? special_hits[move] : (LanceHitProfile){0};
}

typedef struct {
    uint16_t attack;
    LanceHitProfile profile;
} IndexedLanceHit;

#include "lance_attack_profiles.inc"

LanceHitProfile lance_hit_profile_for_attack(unsigned attack)
{
    for (unsigned i = 0; i < sizeof(attack_hits) / sizeof(*attack_hits); ++i) {
        if (attack_hits[i].attack == attack) {
            return attack_hits[i].profile;
        }
    }
    return (LanceHitProfile){0};
}
