#ifndef FRONTIER_LANCE_PLAYBACK_H
#define FRONTIER_LANCE_PLAYBACK_H

#include "lance_native_adapter.h"

/* ARM32 only. The local style update owns this state. Keep remote PlaybackV1
 * state separate. One state belongs to one player until exit or cleanup.
 */
typedef struct {
    void *owner;
    uint16_t updates;
    uint8_t phase;
    uint8_t timed_out;
} FlPlayback;

/* Layout read by GU main+2a8d10. Native subrecords are referenced in place.
 * Both pointers may be null when a phase has no corresponding event.
 */
typedef struct {
    uint32_t motion;
    int32_t blend;
    int32_t start;
    int32_t yaw_delta;
    const void *event;
    const void *weapon_event;
} FlMotionRequest;

typedef void (*FlSetState)(void *, uint32_t);
typedef void (*FlPrepare)(void *, uint32_t, uint32_t, uint32_t);
typedef void (*FlSubmit)(void *, const FlMotionRequest *);
typedef void (*FlRecover)(void *, uint32_t, uint32_t, uint32_t, uint32_t);
typedef void (*FlPhaseHook)(void *, const FlPlayback *, FlMotionRequest *);

_Static_assert(sizeof(FlMotionRequest) == 24, "GU motion row ABI");

static inline void fl_playback_clear(FlPlayback *state, void *player)
{
    if (state && (!player || state->owner == player)) {
        state->owner = 0;
        state->updates = 0;
        state->phase = 0;
        state->timed_out = 0;
    }
}

/* GU FB08F1D2, Recomp 0.22.1 runtime/forge.c and runtime/rt.h.
 * Only the public function's first two words belong to a Forge detour.
 * Validate the GU continuation in both cases. Never read another plugin's
 * private code, input hook, data or trampoline. All callers submit through
 * the public GU entry, so installed callbacks still run in normal order. */
static inline int fl_submit_supported(uintptr_t main, const uint32_t *submit)
{
    if ((uintptr_t)submit != main + 0x2a8d10 ||
        submit[2] != 0xe1a04000 || submit[3] != 0xe30f0fff ||
        submit[4] != 0xe5951000 || submit[5] != 0xe1510000)
        return 0;
    if (submit[0] == 0xe92d4830)
        return submit[1] == 0xe1a05001;

    const uint32_t dest = submit[1];
    if (submit[0] != 0xe51ff004 || (dest & 3u))
        return 0;
    return (dest >= 0x03200000u && dest < 0x03e00000u) ||
           (dest >= 0xf0100000u && dest < 0xf8100000u);
}

static inline int fl_playback_supported(uintptr_t main)
{
    if (!fl_native_supported(main))
        return 0;
    const uint32_t *submit = (const uint32_t *)(main + 0x2a8d10);
    const uint32_t *prepare = (const uint32_t *)(main + 0x282fd8);
    const uint32_t *state = (const uint32_t *)(main + 0x2a264c);
    const uint32_t *recover = (const uint32_t *)(main + 0x2b6e94);
    const uint32_t *first = (const uint32_t *)(main + 0x1825670);
    const uint32_t *last = (const uint32_t *)(main + 0x1825808);
    return fl_submit_supported(main, submit) &&
           prepare[0] == 0xe92d48f0 && prepare[1] == 0xe1a05000 &&
           state[0] == 0xe302274a && state[1] == 0xe7f0c002 &&
           recover[0] == 0xe92d4010 && recover[1] == 0xe24dd010 &&
           first[0] == 0x140a && first[1] == 2 && first[2] == 0 &&
           last[0] == 0x13f1 && last[1] == 2 && last[2] == 0x22;
}

/* Keep draw variants distinguishable for remote playback. */
enum { FL_DRAW_HIGH_INDEX = 17 };

static inline int fl_playback_in_slot(const void *player)
{
    if (!player || fl_native_half(player, 0x2506) != 0x10)
        return 0;
    const uint16_t slot = fl_native_half(player, 0x250a);
    return slot == FL_NATIVE_ENTRY_SLOT || slot == 0x8000u + FL_DRAW_HIGH_INDEX;
}

static inline int fl_playback_end(FlPlayback *state, void *player, uintptr_t main)
{
    state->phase = 0;
    state->owner = 0;
    ((FlRecover)(main + 0x2b6e94))(player, 0, 6, 0, 0);
    if (fl_playback_in_slot(player))
        ((FlNativeChange)(main + 0x2831e0))(player, 1, 0, 0);
    return 0;
}

/* Each phase submits just once. A project-owned hook may adjust the local
 * row's start frame, yaw or events. Never edit the game's static tables.
 * +4b6 bit 2 is the native motion end flag tested by main+950bcc(player+4b0).
 */
static inline int fl_playback_update_ex(FlPlayback *state, void *player, uintptr_t main,
                                        int request, FlPhaseHook on_phase)
{
    if (!state || !player)
        return -1;
    if (!fl_playback_in_slot(player)) {
        if (state->owner)
            fl_playback_clear(state, 0);
        if (request != FL_NATIVE_REQUEST_ENTRY || !fl_playback_supported(main))
            return -1;
        return fl_native_update(player, main, request);
    }
    if (!fl_playback_supported(main))
        return fl_native_update(player, main, FL_NATIVE_NO_REQUEST);

    const uint8_t *p = (const uint8_t *)player;
    if (state->owner != player) {
        state->owner = player;
        state->phase = 0;
        state->updates = 0;
        state->timed_out = 0;
    }
    if (++state->updates > 360) {
        state->timed_out = 1;
        return fl_playback_end(state, player, main);
    }
    if (state->phase && !(p[0x4b6] & 4))
        return 0;
    if (state->phase >= 2)
        return fl_playback_end(state, player, main);

    const int first = !state->phase;
    ++state->phase;
    if (first) {
        const uintptr_t *vtable = *(const uintptr_t *const *)player;
        ((FlSetState)vtable[0x46c / 4])(player, 1);
        ((FlPrepare)(main + 0x282fd8))(player, 0, 1, 0);
        ((FlSetState)(main + 0x2a264c))(player, 1);
    }
    FlMotionRequest row = {
        .motion = first ? 0x140a : 0x13f1,
        .blend = 2,
        .start = first ? 0 : 0x22,
        .yaw_delta = 0,
        .event = first ? 0 : (const void *)(main + 0x16acae2),
        .weapon_event = first ? (const void *)(main + 0x16acafc) : 0,
    };
    if (on_phase)
        on_phase(player, state, &row);
    if (fl_playback_in_slot(player))
        ((FlSubmit)(main + 0x2a8d10))(player, &row);
    return 0;
}

static inline int fl_playback_update(FlPlayback *state, void *player, uintptr_t main, int request)
{
    return fl_playback_update_ex(state, player, main, request, (FlPhaseHook)0);
}

#endif
