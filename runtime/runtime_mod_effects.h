// Internal bridge for script playback. No native API entry or guest pointer.
#pragma once
#include "../sdk/runtime-mod/wasm/rmod_wasm_effects.h"
typedef struct RmMod RmMod;

#define RM_SCRIPT_FX_INTERNAL __attribute__((visibility("hidden")))
RM_SCRIPT_FX_INTERNAL int rm_script_fx_available(void);
RM_SCRIPT_FX_INTERNAL int rm_script_fx_load(RmMod *mod, const RmFxFileV1 *files, uint32_t count,
                                            const char *dir, RmFxReplyV1 *reply);
RM_SCRIPT_FX_INTERNAL void rm_script_fx_disable(RmMod *mod);
RM_SCRIPT_FX_INTERNAL void rm_script_fx_close(RmMod *mod);
RM_SCRIPT_FX_INTERNAL uint32_t rm_script_fx_batch(RmMod *mod, RmFxPortV1 *port);
RM_SCRIPT_FX_INTERNAL int rm_script_fx_ready(RmMod *mod, uint32_t effect);
RM_SCRIPT_FX_INTERNAL int rm_script_fx_op(RmMod *mod, uint32_t handle, RmFxCommandV1 *command);
#undef RM_SCRIPT_FX_INTERNAL
