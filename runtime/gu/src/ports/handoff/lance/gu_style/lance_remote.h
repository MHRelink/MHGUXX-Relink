#ifndef FRONTIER_LANCE_REMOTE_H
#define FRONTIER_LANCE_REMOTE_H

#include "lance_custom.h"

/* Only the explicit running roll uses GU's shared hunter motion bank. */
enum { FL_ROLL_INDEX = 24, FL_ROLL_MOTION = 28 };

/* Only slot numbers survive the style callback boundary. Give visually
 * different moves their own slots in the shared 51003 descriptor. Omitted
 * rows are ignored. Fill the table with GU Lance motions from the host bank.
 */
typedef struct {
    uint16_t motion, blend, start;
    uint16_t next_motion, next_blend, next_start;
} FlRemoteMotion;

static const FlRemoteMotion *fl_remote_rows;
static uintptr_t fl_remote_main;

/* Result is internal only. -1 ignored, 0 unchanged, 1/2 submitted phase.
 * GU resets p[5] to zero at +2830dc on every committed action, including
 * reuse of the same slot. Do not share a cursor with local input or other
 * hunters. No hit, recovery, stamina, steering or velocity calls here.
 */
static inline int fl_remote_motion_update(void *player, uint32_t index)
{
    if (!fl_remote_rows || !fl_custom_active(player, index))
        return -1;
    uint8_t *p = player;
    const uint8_t *equipment = *(const uint8_t *const *)(p + 0x13c4);
    if ((p[0x13cc] & 1) || !equipment || equipment[0x4d4] != 3)
        return -1;
    const FlRemoteMotion *r = fl_remote_rows + index;
    if (!r->motion)
        return -1;
    const unsigned phase = p[5];
    if (phase && (phase != 1 || !r->next_motion || !(p[0x4b6] & 4)))
        return 0;
    const FlMotionRequest request = {
        .motion = phase ? r->next_motion : r->motion,
        .blend = phase ? r->next_blend : r->blend,
        .start = phase ? r->next_start : r->start,
    };
    if ((request.motion < 5000 || request.motion > 5255) &&
        !(index == FL_ROLL_INDEX && request.motion == FL_ROLL_MOTION))
        return -1;
    p[5] = (uint8_t)(phase + 1);
    if (!fl_custom_submit(player, fl_remote_main, &request)) {
        p[5] = (uint8_t)phase;
        return -1;
    }
    return (int)phase + 1;
}

void lance_remote_play(void *player, uint8_t index)
{
    (void)fl_remote_motion_update(player, index);
}

#endif
