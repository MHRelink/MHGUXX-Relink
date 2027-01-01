// Optional Windows x64 and Android playback ABI. Resolve the getter on the host that supplied
// RmHostApi. No Vulkan or Effekseer SDK headers are required by plugins.
#pragma once
#include "effects/api.h"

#define RM_NATIVE_EFFECTS_V1_NAME "rm_native_effects_v1"
#define RM_EFFECTS_ABI_V1 1u

#ifdef __cplusplus
extern "C" {
#endif

// The host owns this immutable table. All members are present in v1.
// The provider controls the shared bank and camera. Other clients use
// clients() and staging() with their own owner IDs. See effects/api.h
// for units, limits, ownership and the asynchronous release protocol.
typedef struct RmNativeEffectsV1 {
    uint32_t size, abi;
    int (*bank)(const F8Asset *, uint32_t count);
    int (*status)(void);
    int (*tick)(const F8Frame *);
    uint64_t (*play)(uint32_t key, uint32_t seed, const F8Pose *);
    int (*edit)(uint64_t id, uint32_t op, const F8Pose *);
    int (*poll)(uint64_t id, F8Query *);
    int (*release)(void);
    int (*dependency)(uint32_t key);
    int (*cue)(F19Cue *);
    uint64_t (*play_inputs)(uint32_t key, uint32_t seed, const F8Pose *, const float *);
    int (*inputs)(uint64_t id, const float *);
    int (*trigger)(uint64_t id, uint32_t index);
    int (*clients)(F21Api *);
    int (*staging)(F22Api *);
    uint64_t (*play_tinted)(uint64_t owner, uint32_t port, uint32_t seed, const F8Pose *,
                            const float *, const F25Tint *);
    int (*transform)(uint64_t owner, uint64_t id, const F30Transform *);
    int (*bank_gpu)(const F8Asset *, uint32_t count, uint32_t gpuMask);
} RmNativeEffectsV1;
typedef const RmNativeEffectsV1 *(*RmNativeEffectsV1Fn)(void);
EFK_EXPORT const RmNativeEffectsV1 *rm_native_effects_v1(void);

#ifdef __cplusplus
}
#endif
