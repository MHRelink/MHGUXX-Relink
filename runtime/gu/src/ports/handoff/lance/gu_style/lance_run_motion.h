#ifndef FRONTIER_LANCE_RUN_MOTION_H
#define FRONTIER_LANCE_RUN_MOTION_H
#include "lance_run.h"
#include <stdbool.h>
static bool fl_run_resuming;
static bool fl_back_pending;
/* 1/89 is the drawn traversal used by walking lance. 1/83 would
 * automatically enter a vanilla charge after the step. */
enum { FL_LEDGE_UP=0x89 };
static bool fl_running_last, fl_on_ledge;

static inline bool fl_s4_ground_supported(uintptr_t main)
{
    const uint32_t *turn=(const uint32_t *)(main+0x27f678);
    const uint32_t *dash=(const uint32_t *)(main+0x2a25a8);
    const uint32_t *clear=(const uint32_t *)(main+0x28321c);
    const uint32_t *cost=(const uint32_t *)(main+0x2a5ce4);
    return turn[39]==0xe6ff0070 && turn[40]==0xe7840001 &&
           dash[0]==0xe302274a && dash[7]==0xe181c0a2 &&
           clear[0]==0xe3021510 && clear[3]==0xe1c12002 &&
           cost[0]==0xe92d4830 && cost[1]==0xed2d8b06 && cost[79]==0xebfff80a;
}

/* Frontier drawn running tracks stick yaw directly. During release a single
 * near-opposite stick report may precede neutral. Confirm it on the next poll. */
static inline void fl_s4_face_run(uint8_t *p, uintptr_t main)
{
    typedef uint32_t (*TargetYaw)(void *);
    const uint32_t old=fl_native_half(p,0xfec);
    uint32_t target=((TargetYaw)(main+0x27f678))(p);
    const uint16_t arc=(uint16_t)(target-old);
    const bool reverse=p[5] && arc>=0x6000 && arc<=0xa000;
    if (reverse && !fl_back_pending)
        target=old;
    fl_back_pending=reverse;
    __builtin_memcpy(p+0x14a0,&target,4);
    __builtin_memcpy(p+0xfec,&target,4);
}

/* Select the same ground motion and root movement as drawn walk without
 * entering GU's ordinary action dispatcher. GU applies the 138c loop's
 * forward delta, handles the terrain, and limits turning. No world writes.
 */
static inline int fl_run_motion_update_ex(void *player, uintptr_t main, int request, int keep, bool charge)
{
    if (!player)
        return -1;
    const int running = fl_custom_active(player, FL_RUN_INDEX);
    if ((!running && !request) || !fl_run_supported(main))
        return -1;
    uint8_t *p = player;
    if (!running) {
        const uint16_t group = fl_native_half(p, 0x2506);
        if (!keep || !(p[0x2749] & 1) || (int16_t)fl_native_half(p, 0x1410) < 50 ||
            (group != 1 && group != 2) || fl_native_half(p, 0x250a) != 0)
            return -1;
        return fl_custom_start(player, main, FL_RUN_INDEX) ? 0 : -1;
    }
    const uint32_t *flags = (const uint32_t *)(main + 0x283238);
    const bool steering = (int16_t)fl_native_half(p, 0x1410) >= 50;
    if (p[5] == 2 && charge && fl_custom_cursor(player).done) {
        const FlMotionRequest loop = {.motion=S4_MOT_1402,.blend=2};
        if (!fl_custom_submit(player,main,&loop)) {
            fl_custom_finish(player,main);
            return 0;
        }
        p[5]=1;
    }
    const bool invalid_phase=p[5]>1 && !(charge && p[5]==2);
    if (!keep || !(p[0x2749] & 1) || (!charge && !steering) ||
        flags[0] != 0xe3021510 || flags[3] != 0xe1812002 || invalid_phase) {
        fl_run_rate(player, 1.0f);
        fl_custom_finish(player, main);
        return 0;
    }
    if (!charge && fl_s4_ground_supported(main))
        fl_s4_face_run(p,main);
    else
    if (steering)
        ((FlFaceStick)(main + 0x27f678))(player);
    if (!p[5]) {
        const FlMotionRequest motion = {.motion=charge ? S4_MOT_1401 : S4_MOT_1030,
                                        .blend=2,.start=fl_run_resuming && !charge ? 50 : 0};
        fl_run_resuming=false;
        const uint32_t turn = 14;
        p[5] = 1;
        if (!fl_custom_submit(player, main, &motion) || !fl_custom_active(player, FL_RUN_INDEX))
            return 0;
        ((FlPrepare)(main + 0x282fd8))(player, 0, 0, 0);
        /* main+2e5d54 and main+2e5d64 append two bits to +2510..17.
         * main+2e5da0 requests this turn rate for a drawn weapon.
         */
        if (charge || !fl_s4_ground_supported(main))
        {
            ((FlPrepare)(main + 0x283238))(player, 0, 0x40, 0x200);
            __builtin_memcpy(p + 0x14a4, &turn, sizeof(turn));
        }
        if (charge) p[5]=2;
    }
    if (!charge && fl_s4_ground_supported(main)) {
        ((FlMoveUpdate)(main+0x2a25a8))(player,1);
        const uint32_t *probe=(const uint32_t *)(main+0x2a8384);
        typedef int (__attribute__((pcs("aapcs-vfp"))) *StepAhead)(void *,float *,unsigned,float,float);
        if (probe[0]==0xe92d4070 && probe[10]==0xebffff8a &&
            probe[25]==0x1d850a00 && probe[29]==0xe8bd8070 &&
            ((StepAhead)(main+0x2a8384))(player,0,0,60.0f,120.0f)) {
            ((FlNativeChange)(main+0x2831e0))(player,1,FL_LEDGE_UP,0);
            fl_on_ledge=fl_native_half(p,0x2506)==1 && fl_native_half(p,0x250a)==FL_LEDGE_UP;
            return 0;
        }
    }
    fl_run_rate(player,1.0f);
    return 0;
}

static inline int fl_run_motion_update(void *player, uintptr_t main, int request, int keep)
{
    return fl_run_motion_update_ex(player, main, request, keep, false);
}
#endif
