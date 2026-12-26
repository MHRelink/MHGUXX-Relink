// Graphics Accelerate Kit frame generation (超帧, Vulkan interpolation mode): runtime/nvn/vulkan/framegen.c.
// HarmonyOS only, off by default (MHGU_FRAMEGEN=1). See framegen.c for what is and is not wired.
#pragma once

#ifdef MHGU_OHOS

#ifdef __cplusplus
extern "C" {
#endif

// One shot, from backend_init once the device and the swapchain exist: resolves libframegeneration.so,
// creates a context from the live Vulkan handles, configures and activates it, then destroys it again.
// Nothing is hooked: the present path is untouched. Safe to call unconditionally - it returns at the
// first missing piece and the only trace is one log line (and no line at all while the feature is off,
// so a build without MHGU_FRAMEGEN=1 behaves exactly as before).
void vk_framegen_probe(void);

// From backend_present (device.c) with the frame that would be shown. Returns the texture to show at this
// present - the kit's interpolated frame when generation is running, or t itself otherwise - and owns its
// own pacing and kit dispatches. Inactive (returns t) until the probe succeeded and the frame inputs
// (depth, camera) are available.
NvnTexture *vk_framegen_present(NvnTexture *t);

// From backend_present, right after frame_end has shown the real frame: shows the generated frame as a
// second present (its own acquire, blit and submit, ordered by the main submit's timeline value). No-op
// while frame generation is inactive.
void vk_framegen_second_present(void);

// vi.c's frame-rate write (runtime/hle/vi.c): 1 while the generated frame is being shown - the caller then
// halves the game's render rate (two presents land one per vsync) and keeps the display rate hint at the
// full rate. 0 on any other frame: full render rate, one present.
int vk_framegen_pacing(void);

#ifdef __cplusplus
}
#endif

#endif  // MHGU_OHOS
