#pragma once
#include "mod_native_pcm.h"

// The caller validates the active mod. No owner pointers are dereferenced by the renderer.
int rm_pcm_command(const void *owner, const RmPcmV1 *cmd);
void rm_pcm_drop_owner(const void *owner);

// Add to interleaved FL, FR, FC, LFE, BL, BR. Pass a running peak only when tracing.
void rm_pcm_mix(float *sink, uint32_t frames, uint32_t rate, float *trace_peak);
