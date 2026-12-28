#ifndef FRONTIER_LANCE_NATIVE_ADAPTER_H
#define FRONTIER_LANCE_NATIVE_ADAPTER_H

#include <stdint.h>

/* PC, Build ID FB08F1D20FD1204FE7070672777F869B.
 * The caller arbitrates inputs. Supply a request for one local update only.
 * Do not return -1 after a consumed update. Call on custom frames as well.
 */
enum {
    FL_NATIVE_ACTION_MASK = 1u,
    FL_NATIVE_NO_REQUEST = 0,
    FL_NATIVE_REQUEST_ENTRY = 1,
    FL_NATIVE_ENTRY_SLOT = 0x8000,
    FL_NATIVE_ENTRY_ACTION = 0x000b,
};

typedef void (*FlNativeChange)(void *, uint16_t, uint16_t, uint16_t);
typedef int (*FlNativeBlocked)(void *);

/* The SDK checks a direct 0x8000 request against the bitset on its own.
 * Keep regular six-byte rows and group 0x10 actions available to the game.
 * A null mapping function can veto regular weapon actions on this SDK.
 */
static inline int fl_action_map(void *player, const void *request)
{
    (void)player;
    if (!request || ((const uint8_t *)request)[6] != 0)
        return -1;
    return -2;
}

static inline uint16_t fl_native_half(const void *p, unsigned offset)
{
    const uint8_t *b = (const uint8_t *)p + offset;
    return (uint16_t)(b[0] | ((uint16_t)b[1] << 8));
}

static inline int fl_native_supported(uintptr_t main)
{
    const uint32_t *change = (const uint32_t *)(main + 0x2831e0);
    const uint32_t *check1 = (const uint32_t *)(main + 0x2f1900);
    const uint32_t *check2 = (const uint32_t *)(main + 0x2a98ac);
    return change[0] == 0xe92d4800 && change[1] == 0xe3a0cc25 &&
           change[7] == 0xe59cc2f8 && change[9] == 0xe12fff1c &&
           check1[0] == 0xe3021898 && check1[1] == 0xe7901001 &&
           check2[0] == 0xe92d4800 && check2[1] == 0xe3021924;
}

/* Both the input gate and the native adapter must accept the same ground
 * states. Limit the additional sprint transitions to observed locomotion
 * clips so an unrelated 02 state cannot cancel a ledge or item use. */
static inline int fl_sheathed_gait(const void *player, uint16_t group, uint16_t sub)
{
    if (group != 2 || (((const uint8_t *)player)[0x2749] & 1))
        return 0;
    if (sub >= 1 && sub <= 3)
        return 1;
    const uint16_t motion = fl_native_half(player, 0x4b4);
    if (sub == 0x0b || sub == 0x0d || sub == 0x0e || sub == 0x0f)
        return motion == 3 || motion == 4 || motion == 0x26 || motion == 0x27;
    return 0;
}

/* Initial mirror of GU Lance entry (weapon group 0x10, row 0/1).
 * A dedicated SDK slot owns the first update. On its next update, hand
 * playback, hits, collision and recovery back to the original GU action.
 * It does not modify damage or borrow an animation from another plugin.
 */
static inline int fl_native_update(void *player, uintptr_t main, int request)
{
    if (!player)
        return -1;
    const uint8_t *p = (const uint8_t *)player;
    const uint16_t group = fl_native_half(p, 0x2506);
    const uint16_t sub = fl_native_half(p, 0x250a);
    const int entering = group == 0x10 && sub == FL_NATIVE_ENTRY_SLOT;
    const int walking_draw = fl_sheathed_gait(player, group, sub);
    if (!entering && (request != FL_NATIVE_REQUEST_ENTRY ||
                     (!(group==1 && sub<=1) && !walking_draw)))
        return -1;
    if (!fl_native_supported(main))
        return -1;
    FlNativeChange change = (FlNativeChange)(main + 0x2831e0);
    const uint8_t *equipment = *(const uint8_t *const *)(p + 0x13c4);
    if (!equipment || equipment[0x4d4] != 3)
        return -1;
    const int blocked = (p[0x2515] & 4) || (p[0x2749] & 1) ||
        ((FlNativeBlocked)(main + 0x2f1900))(player) ||
        ((FlNativeBlocked)(main + 0x2a98ac))(player);
    if (entering) {
        if (!blocked)
            change(player, 0x10, FL_NATIVE_ENTRY_ACTION, 0);
        /* If the requested native action was rejected, leave our slot. */
        if (fl_native_half(player, 0x2506) == 0x10 &&
            fl_native_half(player, 0x250a) == FL_NATIVE_ENTRY_SLOT)
            change(player, 1, 0, 0);
        return 0;
    }
    if (blocked)
        return -1;
    change(player, 0x10, FL_NATIVE_ENTRY_SLOT, 0);
    if (fl_native_half(player, 0x2506) == group && fl_native_half(player, 0x250a) == sub)
        return -1;
    return 0;
}

#endif
