#ifndef FRONTIER_LANCE_JUMP_MOTION_H
#define FRONTIER_LANCE_JUMP_MOTION_H

#include "lance_custom.h"

enum {
    FL_JUMP_INDEX = 7,
    FL_JUMP_MASK = 1u << FL_JUMP_INDEX,
    FL_JUMP_INVALID = -1,
    FL_JUMP_AIR = 1,
    FL_JUMP_LANDED = 2,
    FL_JUMP_RECOVERY = 3,
    FL_JUMP_DONE = 4,
};

typedef void (*FlJumpStep)(void *);
typedef int (__attribute__((pcs("aapcs-vfp"))) *FlJumpGravity)(void *, float);
typedef int (__attribute__((pcs("aapcs-vfp"))) *FlJumpGround)(void *, float *, float);

static inline int fl_jump_supported(const void *player, uintptr_t main)
{
    if (!player || !fl_playback_supported(main))
        return 0;
    const uintptr_t *vt = *(const uintptr_t *const *)player;
    const uint32_t *step = (const uint32_t *)(main + 0x539f4c);
    const uint32_t *gravity = (const uint32_t *)(main + 0x2a8170);
    const uint32_t *flags = (const uint32_t *)(main + 0x283238);
    return vt && vt[0x8c/4] == main + 0x27c6f4 &&
           step[0] == 0xe92d4010 && step[1] == 0xed2d8b02 &&
           gravity[0] == 0xe3011014 && gravity[2] == 0xeeb75a00 &&
           flags[0] == 0xe3021510 && flags[3] == 0xe1812002;
}

/* GU uses 65536 turns per revolution, zero facing +Z. Fold to [0, pi/2]
 * to avoid introducing a plugin import for sinf or calling a PLT shim.
 */
static inline float fl_jump_sine(uint16_t yaw)
{
    unsigned a = yaw & 0x7fffu;
    if (a > 0x4000u)
        a = 0x8000u - a;
    const float x = (float)a * 0.0000958738019107841f;
    const float s = x*x;
    const float result = x * (1 + s * (-1.0f/6 + s * (1.0f/120 +
        s * (-1.0f/5040 + s * (1.0f/362880 - s/39916800.0f)))));
    return (yaw & 0x8000u) ? -result : result;
}

/* Caller owns the input, predecessor, stamina and timing policy.
 * This local-only function reserves the style slot and no other action.
 */
static inline int fl_jump_motion_start(void *player, uintptr_t main)
{
    if (!fl_jump_supported(player, main) || !(((const uint8_t *)player)[0x2749] & 1) ||
        !fl_custom_start(player, main, FL_JUMP_INDEX))
        return 0;
    ((uint8_t *)player)[5] = 0;
    return 1;
}

/* One update per active style callback. The caller owns hit 230 and must
 * finish the slot after FL_JUMP_DONE or an explicit grounded cancel.
 * GU's motion engine and floor collision remain in charge of world position.
 */
static inline int fl_jump_motion_update_with_rise(void *player, uintptr_t main, float rise)
{
    if (!fl_custom_active(player, FL_JUMP_INDEX) || !fl_jump_supported(player, main))
        return FL_JUMP_INVALID;
    uint8_t *p = player;
    if (p[5] == 2)
        return fl_custom_cursor(player).done ? FL_JUMP_DONE : FL_JUMP_RECOVERY;
    /* 1438 already animates the rise on the hips. Keep its root grounded,
       without stacking GU's launch velocity or gravity on top. */
    (void)rise;
    if (p[5] != 0)
        return FL_JUMP_INVALID;
    const FlMotionRequest air = { .motion = S4_MOT_1438, .blend = 4, .start = 2 };
    if (!fl_custom_submit(player, main, &air) || !fl_custom_active(player, FL_JUMP_INDEX))
        return FL_JUMP_INVALID;
    p[5] = 2;
    return FL_JUMP_RECOVERY;
}

static inline int fl_jump_motion_update(void *player, uintptr_t main)
{
    return fl_jump_motion_update_with_rise(player, main, 18.0f);
}

#endif
