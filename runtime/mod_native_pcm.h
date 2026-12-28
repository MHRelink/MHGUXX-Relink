#pragma once
#include <stdint.h>
struct RmHostApi;

// Optional rm_native_pcm_v1 export. Native PCM shares the GU renderer, mute,
// pause, master volume and output device. No mod function runs on the mixer.
// STORE is an init-time copy of mono S16 samples, up to 8 MiB/page. PLAY uses
// sample offsets within that page. Submit STOP with a zero tag for all voices
// of one actor. All commands are scoped to the calling runtime mod.
enum {
    RM_PCM_STORE = 1, RM_PCM_PLAY, RM_PCM_STOP,
    RM_PCM_QUERY_SPATIAL, RM_PCM_PLAY_SPATIAL, RM_PCM_UPDATE_SPATIAL,
    RM_PCM_QUERY_MIX, RM_PCM_SET_MIX, RM_PCM_PLAY_MIX, RM_PCM_UPDATE_MIX,
    RM_PCM_SET_MIX_GUARDED
};
typedef struct RmPcmV1 {
    uint32_t size, op, actor, tag;
    uint32_t page, first, count, rate; // rate in Hz, including pitch
    float left, right, delay; // linear L/R gain and delay in seconds
    uint32_t reserved;
    const int16_t *samples; // STORE only, never retained
} RmPcmV1;
// Optional V1 extension. Probe with a zeroed RmPcmV1, size=sizeof(RmPcmV1),
// op=RM_PCM_QUERY_SPATIAL. A nonzero return means use ordinary PLAY.
// Spatial ops use the larger size below. Supply a unique nonzero tag for
// each live source within its actor. UPDATE changes only level and cutoffs,
// with a short ramp. 0=applied, 1=already ended, -1=invalid.
// Cutoffs in Hz (0 disables the respective filter). All commands are copied.
typedef struct RmPcmSpatialV1 {
    RmPcmV1 base;
    float lowpass_hz, highpass_hz;
} RmPcmSpatialV1;
// Optional isolated actor bus. Probe after activation with a zeroed RmPcmV1
// and QUERY_MIX. SET_MIX reserves one bounded bus until an untagged STOP
// or owner retirement. If unavailable, fall back to the spatial operations.
// PLAY_MIX and UPDATE_MIX use the same nonzero actor/tag rules as SPATIAL.
// All nested commands set base.size to the size of the complete structure.
// Optional SET_MIX_GUARDED takes the same RmPcmMixConfigV1. It attenuates
// only this bus when summing into the front pair or stereo fold would clip.
// Try SET_MIX on failure. No new export or larger structure is required.
#define RM_PCM_MIX_V1 1
#define RM_PCM_MIX_GUARDED_V1 1
typedef struct RmPcmRoomV1 {
    float decay_s, hf_ratio, predelay_s, wet;
    float delay_ms[12];
} RmPcmRoomV1;
typedef struct RmPcmMixConfigV1 {
    RmPcmV1 base;
    float threshold_db, ratio, lookahead_s, release_s, output_db;
    RmPcmRoomV1 room[2]; // decay_s=0 disables an unused room
} RmPcmMixConfigV1;
typedef struct RmPcmMixedV1 {
    RmPcmSpatialV1 sp;
    float send[2]; // independent mono wet sends in the same units as L and R
} RmPcmMixedV1;
typedef int (*RmNativePcmV1)(const struct RmHostApi *api, const RmPcmV1 *cmd);
