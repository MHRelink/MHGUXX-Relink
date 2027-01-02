// Internal bridge between the renderer (runtime/nvn/vulkan/exec.c) and Runtime Mods' shader/render interface
// (runtime/mod_native_render.h, implemented in runtime_mod.c). Not a public mod API.
#pragma once
#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// Bound once at startup from runtime/main.c; nvn_args() lives in runtime/nvn/nvn_args.c (not linked in headless tests).
typedef void (*RmRenderNvnArgsFn)(void *cpu, const char *sig, void *out);
void rm_render_bind_nvn_args(RmRenderNvnArgsFn fn);
void rm_render_nvn_args_bridge(void *cpu, const char *sig, void *out);

// Game thread selects the owner after load. Renderer reads a value snapshot.
void rm_render_watch_scene(const char *id);
#define RM_SCENE_PARAMS 46
unsigned rm_scene_bake_revision(void);
void rm_scene_bake_refresh(void);
int rm_scene_bake_status(void);
void rm_scene_bake_report(int status);
int rm_scene_nr_status(void);
void rm_scene_nr_report(int status);
int rm_render_scene_options(float out[RM_SCENE_PARAMS]);
bool rm_render_scene_enabled(void);  // cheap switch check before splitting a Vulkan pass

// HLE route access bound from runtime/main.c (dispatch.c is not linked in headless runtime-mod tests, so no direct
// references to hle_* live in runtime_mod.c). Wrappers use an opaque CPU pointer; HostFn's Cpu* ABI is identical.
typedef void (*RmRenderFn)(void *cpu);
typedef int (*RmRenderRouteHookFn)(const char *name, RmRenderFn wrapper, RmRenderFn *original);
typedef int (*RmRenderRouteRestoreFn)(const char *name, RmRenderFn wrapper, RmRenderFn restore);
typedef RmRenderFn (*RmRenderRouteLookupFn)(const char *name);
typedef uint32_t (*RmRenderRouteRegisterFn)(const char *name, RmRenderFn wrapper);
void rm_render_bind_hooks(RmRenderRouteHookFn hook, RmRenderRouteRestoreFn restore, RmRenderRouteLookupFn lookup,
                          RmRenderRouteRegisterFn reg);

// Apply registered shader transforms to a translated GLSL source. On a change returns 1 and stores a malloc'ed
// NUL-terminated replacement in *out / its length in *out_len (caller frees *out); returns 0 when unchanged and -1 on
// allocation/input error. `source`/`len` are the untouched translated GLSL (len excludes the NUL).
int rm_render_transform_glsl(uint32_t stage, uint32_t code_addr, uint64_t code_hash, const char *source, uint32_t len,
                             char **out, uint32_t *out_len);

#ifdef __cplusplus
}
#endif
