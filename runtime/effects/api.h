// Experimental native playback surface. Resolve functions at runtime and handle missing symbols.
// Only use trusted, prevalidated effect banks. These calls copy caller data before returning.
#pragma once
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#if !defined(_WIN32) && defined(__GNUC__)
#define EFK_EXPORT __attribute__((visibility("default")))
#else
#define EFK_EXPORT
#endif

enum {
    F8_FAIL = -1,
    F8_EMPTY = 0,
    F8_LOADING = 1,
    F8_PRIME = 2,
    F8_READY = 3,
    F8_DRAIN = 4,
    F8_MAX_ASSETS = 256,
    F8_MAX_EFFECTS = 8,
    F8_CAP = 8
};
enum { F8_MOVE = 1, F8_PAUSE = 2, F8_RESUME = 3, F8_TAIL = 4, F8_STOP = 5 };
typedef struct F8Asset {
    uint32_t group, root;
    const char *name;
    const uint8_t *data;
    uint32_t bytes;
} F8Asset;
typedef struct F8Frame {
    uint32_t bytes;
    float age;
    float eye[3], forward[3], up[3], nearZ, farZ, sx, sy;
} F8Frame;
typedef struct F8Pose {
    float x, y, z, yaw, scale, gain, speed;
} F8Pose;
typedef struct F8Query {
    uint64_t id;
    uint32_t key, started, paused, tail, stopping;
    float age;
} F8Query;
// One bank at a time. Files may have the same original path in different effects.
// Status 2 requires a camera for a zero-area warm draw. Begin playing only at 3.
// Offsets are in authoring units. Yaw is in radians. The speed multiplier is per instance.
EFK_EXPORT int fxlab8_bank(const F8Asset *items, uint32_t count);
EFK_EXPORT int fxlab8_status(void);
EFK_EXPORT int fxlab8_tick(const F8Frame *camera);
EFK_EXPORT uint64_t fxlab8_play(uint32_t key, uint32_t seed, const F8Pose *pose);
EFK_EXPORT int fxlab8_edit(uint64_t id, uint32_t op, const F8Pose *pose);
EFK_EXPORT int fxlab8_poll(uint64_t id, F8Query *result);
EFK_EXPORT int fxlab8_release(void);
// Ready bank only. 0 available, 1 invalid sound, 2 invalid curve, negative unavailable.
EFK_EXPORT int fxlab19_dependency(uint32_t key);
typedef struct F19Cue {
    uint32_t bytes, key;
    uint64_t id;
    uint32_t frames, rate, channels, spatial;
    float volume, pitch, pan, distance, x, y, z;
    char resource[96]; // bank-relative PCM file. Valid for this bank only.
} F19Cue;
// No audio device is touched. The consumer can resolve resource against its own package.
// 1 popped, 0 empty, -1 invalid size, -2 inactive bank.
EFK_EXPORT int fxlab19_cue(F19Cue *out);
// Optional inputs must be four finite floats. One trigger of each kind per active update.
// Trigger requests are retained across pause. A tail, stop, or stale id rejects new requests.
EFK_EXPORT uint64_t fxlab20_play(uint32_t key, uint32_t seed, const F8Pose *pose, const float *inputs);
EFK_EXPORT int fxlab20_inputs(uint64_t id, const float *inputs);
EFK_EXPORT int fxlab20_trigger(uint64_t id, uint32_t index);

// All requests copy data synchronously. The bank provider retains camera and bank control.
// Owner tokens prevent accidental cross-talk among cooperating clients. Not a security boundary.
typedef struct F21Api {
    uint32_t bytes, abi;
    uint64_t (*open)(void);
    int (*close)(uint64_t);
    // Rebind a local port. Existing plays keep the resource selected at creation.
    int (*bind)(uint64_t owner, uint32_t port, uint32_t bankKey);
    uint64_t (*play)(uint64_t owner, uint32_t port, uint32_t seed, const F8Pose *, const float *inputs);
    int (*edit)(uint64_t owner, uint64_t id, uint32_t op, const F8Pose *);
    int (*poll)(uint64_t owner, uint64_t id, F8Query *);
    int (*inputs)(uint64_t owner, uint64_t id, const float *);
    int (*trigger)(uint64_t owner, uint64_t id, uint32_t index);
    int (*cue)(uint64_t owner, F19Cue *);
} F21Api;
EFK_EXPORT int fxlab21_get(F21Api *table);

// Stage one trusted importer-produced group (group=0), synchronously copying all file bytes.
// At most one submission in flight per bank. Poll only the last ticket for this owner.
// A result of +1 commits atomically. 0 pending. Negative: failed, prior route retained.
// Unbinding frees the route, never the in-flight plays that used it.
typedef struct F22Api {
    uint32_t bytes, abi;
    int (*stage)(uint64_t owner, uint32_t port, const F8Asset *files, uint32_t count, uint64_t *ticket);
    int (*result)(uint64_t owner, uint64_t ticket, uint32_t *key);
    int (*unbind)(uint64_t owner, uint32_t port);
    int (*resident)(uint64_t owner);
} F22Api;
EFK_EXPORT int fxlab22_get(F22Api *table);

// Optional linear per-instance RGB multiplier (0..1); pose.gain remains independent alpha.
// owner=0 uses a bank key, owner != 0 a local port. Null color retains the legacy path.
// Explicit tint for tested visual nodes only. No automatic scene calibration or tone mapping.
typedef struct F25Tint {
    uint32_t bytes;
    float r, g, b;
} F25Tint;
EFK_EXPORT uint64_t fxlab25_play(uint64_t owner, uint32_t port, uint32_t seed, const F8Pose *pose, const float *inputs,
                                 const F25Tint *tint);

// Row vectors in Effekseer space. Scale is uniform, specified once in pose.scale.
// pose.yaw must be zero when a full basis is supplied. A legacy MOVE clears this basis.
typedef struct F30Transform {
    uint32_t bytes;
    F8Pose pose;
    float axes[3][3];
} F30Transform;
EFK_EXPORT int fxlab30_transform(uint64_t owner, uint64_t id, const F30Transform *transform);

// Optional bank initialization hint. Bit k requests GPU resource preparation
// during loading of group k. No instance or GPU dispatch is created.
// 0 preserves fxlab8_bank semantics. CPU-only, isolated and unsupported
// groups are skipped. An out-of-range bit fails before the bank is enqueued.
// Load and prime still run on the render thread. Use before interactive play.
EFK_EXPORT int fxlab67_bank(const F8Asset *items, uint32_t count, uint32_t gpuMask);

#ifdef __cplusplus
}
#endif
