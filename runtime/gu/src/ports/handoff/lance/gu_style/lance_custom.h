#ifndef FRONTIER_LANCE_CUSTOM_H
#define FRONTIER_LANCE_CUSTOM_H

#include "lance_playback.h"

/* V4 descriptor[7] covers slots 0..31. Index zero belongs to the entry mirror.
 * Include the mask of each additional slot explicitly in the style descriptor.
 */
enum {
    FL_CUSTOM_STOCK_INDEX = 1,
    FL_CUSTOM_STOCK_MASK = 1u << FL_CUSTOM_STOCK_INDEX,
};

typedef struct {
    float previous;
    float current;
    float last;
    int done;
} FlCursor;

/* Only the GU seek routine uses a VFP argument. Recomp plugins otherwise use
 * the soft-float calling convention. The value must arrive in s0.
 */
typedef void (__attribute__((pcs("aapcs-vfp"))) *FlSeekMotion)(void *, float);

static inline int fl_custom_active(const void *player, unsigned index)
{
    return player && index < 32 && fl_native_half(player, 0x2506) == 0x10 &&
           fl_native_half(player, 0x250a) == 0x8000u + index;
}

static inline int fl_custom_owned(const void *player)
{
    if (!player || fl_native_half(player, 0x2506) != 0x10)
        return 0;
    return (unsigned)fl_native_half(player, 0x250a) - 0x8000u < 32u;
}

/* Preconditions for the move (allowed predecessor, stamina, etc.) are
 * checked by the caller. Only use this from the selected local update.
 * Return one only if the SDK accepted the requested action.
 */
static inline int fl_custom_start(void *player, uintptr_t main, unsigned index)
{
    if (!player || index >= 32 || !fl_playback_supported(main) || fl_custom_active(player, index))
        return 0;
    const uint8_t *p = (const uint8_t *)player;
    const uint8_t *equipment = *(const uint8_t *const *)(p + 0x13c4);
    if (!equipment || equipment[0x4d4] != 3 || (p[0x2515] & 4) ||
        ((FlNativeBlocked)(main + 0x2f1900))(player) ||
        ((FlNativeBlocked)(main + 0x2a98ac))(player))
        return 0;
    ((FlNativeChange)(main + 0x2831e0))(player, 0x10, (uint16_t)(0x8000u + index), 0);
    return fl_custom_active(player, index);
}

/* Use an existing, loaded GU Lance motion. Null event pointers request no
 * extra event calls from +2a8d10. Native motion events can still fire.
 */
static inline int fl_custom_submit(void *player, uintptr_t main, const FlMotionRequest *row)
{
    if (!fl_custom_owned(player) || !fl_playback_supported(main) ||
        !row || row->motion >= 0xffffu || row->blend < 0 || row->blend > 0xffff ||
        row->start < 0 || row->start > 0xffff)
        return 0;
    ((FlSubmit)(main + 0x2a8d10))(player, row);
    return 1;
}

static inline float fl_custom_frame_value(const void *player, unsigned offset)
{
    float out;
    __builtin_memcpy(&out, (const uint8_t *)player + offset, sizeof(out));
    return out;
}

static inline FlCursor fl_custom_cursor(const void *player)
{
    if (!player)
        return (FlCursor){0};
    return (FlCursor){
        .previous = fl_custom_frame_value(player, 0x4fc),
        .current = fl_custom_frame_value(player, 0x500),
        .last = fl_custom_frame_value(player, 0x504),
        .done = (((const uint8_t *)player)[0x4b6] & 4) != 0,
    };
}

/* Seek both cursor endpoints together. This is not a persistent rate change.
 * The caller should keep an independent event cursor across deliberate seeks.
 */
static inline int fl_custom_seek(void *player, uintptr_t main, float frame)
{
    if (!fl_custom_owned(player))
        return 0;
    const uint32_t *seek = (const uint32_t *)(main + 0x950ab8);
    if (seek[0] != 0xed800a13 || seek[1] != 0xed800a14 || seek[2] != 0xe12fff1e)
        return 0;
    const float last = fl_custom_frame_value(player, 0x504);
    if (!(frame >= 0 && frame <= last && last > 0 && last <= 65535))
        return 0;
    ((FlSeekMotion)(main + 0x950ab8))((uint8_t *)player + 0x4b0, frame);
    return 1;
}

/* Finish as a drawn Lance. Check fl_custom_active before calling if the
 * caller owns only one slot. Clear the caller's state on exit or cleanup.
 */
static inline int fl_custom_finish(void *player, uintptr_t main)
{
    if (!fl_custom_owned(player) || !fl_playback_supported(main))
        return 0;
    const uint16_t before = fl_native_half(player, 0x250a);
    ((FlRecover)(main + 0x2b6e94))(player, 0, 6, 0, 0);
    if (fl_custom_active(player, before - 0x8000u))
        ((FlNativeChange)(main + 0x2831e0))(player, 1, 0, 0);
    return !fl_custom_active(player, before - 0x8000u);
}

#endif
