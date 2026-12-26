// XEngine spatial upscale (XEngine Kit 空域GPU超分) as the port's upscaler on HarmonyOS: runtime/nvn/vulkan/xeg_upscale.c.
// An alternative to FSR 3.1 (fsr.c) chosen with MHGU_UPSCALER=xeg; unset means the existing behaviour, FSR.
//
// It plugs into fsr.c's execution point, not into a parallel path: the upscale is what turns the game's full-screen
// image H into the output-size H' that the HUD is then drawn on top of, and fsr.c owns that step (hud_start). The
// stand-in images, the render-target redirect and the present hook are FSR's and are reused unchanged, so switching
// the algorithm changes what fills H' and nothing else. [Upscaler] FSR = On is therefore still required: with FSR off
// none of that machinery exists and this file is never called.
//
// Everything here is HarmonyOS-only and compiled only when the renderer is (Makefile: runtime/nvn/vulkan/*.c, which
// NULL_GPU=1 filters out). Every other build gets the stubs below, so fsr.c calls it without a guard of its own.
#pragma once
#include <stdbool.h>

#ifdef MHGU_OHOS
#include "vk.h"

// What to upscale with. FSR is the default for every value of MHGU_UPSCALER this file does not own, including the
// kit's own MHGU_UPSCALER=fsr3 / sgsr2 spellings (config.c uses the same variable for [Upscaler] Method).
enum { XEG_SR_FSR = 0, XEG_SR_XEG, XEG_SR_OFF };

// XEG_SR_* from MHGU_UPSCALER, decided once. XEG only when the kit is loaded and the GPU advertises
// XEG_spatial_upscale; the reason it is not is logged once, as "absent (...), falling back to FSR".
int xeg_sr_mode(void);

// in -> out through HMS_XEG_CmdRenderSpatialUpscale, recorded into the current command buffer (outside any render
// pass: hud_start ends one first). Creates the instance on first use and rebuilds it when a size, the format or the
// sharpness changes. False: nothing was recorded - the mode is not XEG, the images are unusable, or the kit refused
// them (in which case the mode drops to FSR for good, so the caller runs FSR this frame and every frame after).
bool xeg_sr_run(NvnTexture *in, NvnTexture *out, float sharpness);

#else  // !MHGU_OHOS: no XEngine, no libxengine.so, the existing FSR path unchanged

enum { XEG_SR_FSR = 0, XEG_SR_XEG, XEG_SR_OFF };
static inline int xeg_sr_mode(void) { return XEG_SR_FSR; }
static inline bool xeg_sr_run(void *in, void *out, float sharpness) {
    (void)in, (void)out, (void)sharpness;
    return false;
}

#endif
