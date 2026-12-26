// XEngine AI spatial upscale (XEG_neural_upscale) for HarmonyOS: runtime/nvn/vulkan/xeg_ai_upscale.c.
// Used by the Quality preset in xeg_upscale.c, with the same H' stand-in as the GPU spatial upscale.
#pragma once
#include <stdbool.h>

#ifdef MHGU_OHOS
#include "vk.h"

// True when the Quality preset is selected and the GPU advertises XEG_neural_upscale. Decided once, like xeg_sr_mode.
bool xeg_ai_available(void);

// in -> out through HMS_XEG_CmdRenderNeuralUpscale, into the current command buffer (outside any render pass).
// False: AI is unavailable, the images are unusable, or the kit refused them; xeg_upscale.c then falls back to
// the GPU spatial upscale for this frame and every frame after.
bool xeg_ai_sr_run(NvnTexture *in, NvnTexture *out, float sharpness);

#else
static inline bool xeg_ai_available(void) { return false; }
static inline bool xeg_ai_sr_run(void *in, void *out, float sharpness) {
    (void)in, (void)out, (void)sharpness;
    return false;
}
#endif
