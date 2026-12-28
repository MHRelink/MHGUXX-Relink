#ifndef FRONTIER_LANCE_RUN_H
#define FRONTIER_LANCE_RUN_H

#include "lance_custom.h"

enum {
    FL_RUN_INDEX = 2,
    FL_RUN_MASK = 1u << FL_RUN_INDEX,
    FL_RUN_GU_MOTION = 0x138c,
};

typedef void (*FlMoveUpdate)(void *, uint32_t);
typedef void (*FlFaceStick)(void *);

static inline int fl_run_supported(uintptr_t main)
{
    if (!fl_playback_supported(main))
        return 0;
    const uint32_t *walk = (const uint32_t *)(main + 0x2e59dc);
    const uint32_t *turn = (const uint32_t *)(main + 0x27f678);
    const uint32_t *scale = (const uint32_t *)(main + 0x2e62f0);
    return walk[0] == 0xe92d4070 && walk[1] == 0xed2d8b02 &&
           turn[0] == 0xe92d4010 && turn[3] == 0xe590128c &&
           scale[0] == 0xe3439fa0 && scale[1] == 0xe7a89000 &&
           scale[3] == 0xe7a79000;
}

static inline void fl_run_rate(void *player, float rate)
{
    /* Same pair of per-action layer rates used by GU group 2/2. These
     * are not world coordinates. GU resets both during action changes.
     */
    __builtin_memcpy((uint8_t *)player + 0x14b0, &rate, sizeof(rate));
    __builtin_memcpy((uint8_t *)player + 0x14b4, &rate, sizeof(rate));
}

/* Local hunter only. The caller decides gesture, stamina and subsequent
 * branches. Call any requested follow-up before this function. An accepted
 * branch owns that update. Keep must stay true while the gesture is active.
 */
static inline int fl_run_update(void *player, uintptr_t main, int request, int keep)
{
    if (!player)
        return -1;
    const int running = fl_custom_active(player, FL_RUN_INDEX);
    if (!running && !request)
        return -1;
    if (!fl_run_supported(main))
        return -1;
    const uint8_t *p = player;
    const int drawn = (p[0x2749] & 1) != 0;
    const int magnitude = (int16_t)fl_native_half(p, 0x1410);
    if (!running) {
        const uint16_t group = fl_native_half(p, 0x2506);
        if (!drawn || magnitude < 50 || (group != 1 && group != 2) ||
            fl_native_half(p, 0x250a) != 0)
            return -1;
        return fl_custom_start(player, main, FL_RUN_INDEX) ? 0 : -1;
    }

    if (!drawn || !keep || magnitude < 50) {
        fl_run_rate(player, 1.0f);
        fl_custom_finish(player, main);
        return 0;
    }

    /* The first native walk frame only sets up the motion. Orient once
     * here. Later frames already follow the stick in main+2e5b6c.
     */
    if (p[5] == 0)
        ((FlFaceStick)(main + 0x27f678))(player);
    ((FlMoveUpdate)(main + 0x2e59dc))(player, 0);
    if (fl_custom_active(player, FL_RUN_INDEX))
        fl_run_rate(player, 1.25f);
    return 0;
}

#endif
