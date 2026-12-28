// Relink Runtime Mods — B layer native ABI (desktop .so/.dll; Phase 1.5 MVP).
//
// A native mod is a shared library listed under runtime_mods/<id>/ with:
//
//   [mod]
//   id = my-native-mod
//   kind = native
//   native = libmy-native-mod.so        ; Linux (.so) / Windows (.dll) in the mod folder
//   version = 1.0.0
//   api = 1
//   game = 1.4.0
//   [dependencies] ...                  ; same dependency/version/load-order system as kind=lua
//
// Trust model (same as Lua): you enable a mod because you trust it. Native code is not sandboxed; a bug or crash in
// it crashes the game, as with Minecraft Java mods. There is no permission gating and no default limits.
//
// Exports (C ABI, hidden visibility by default):
//   RM_NATIVE_EXPORT int rmod_init(const RmHostApi *api);
//       Required. Return 0 on success; on failure return non-zero and optionally export rmod_last_error().
//       The host fills api->size/version/ctx and the function pointers; keep the pointer for callbacks.
//   RM_NATIVE_EXPORT void rmod_shutdown(void);
//       Optional. Called before the library is unloaded (hooks/settings/events are removed by the host).
//   RM_NATIVE_EXPORT const char *rmod_last_error(void);
//       Optional. Return a static error string when rmod_init fails.
//   RM_NATIVE_EXPORT uint32_t rmod_abi_min(void) / rmod_abi_max(void);
//       Optional (new). Declare the native ABI range this mod was built for. Unspecified: host supplies v17 (fallback
//       v13 if init fails). A failed rmod_init during fallback must have no side effects.
//
// A native callback crash is reported with exit code 25 and attributed to the mod (runtime/exitcode.h).
// v3 adds text/float/action settings, config_get_text/float, guest bytes/call/scan, patches and point_addr.
// v4 adds setting_locale (label_key/help_key for the mod locales/*.ini F1 localization).
// v5 adds insn_add/insn_remove (Phase 2 instruction-level hooks: BEFORE handlers on a PC inside an interpreted function).
// Callbacks run on the game thread. A hook callback receives the opaque call handle plus the API pointer; use
// api->call_* (and api->call_next in AROUND) inside it. Event callbacks receive the event name and dt.
// All host functions are thread-safe only on the game thread (the thread that runs game.update); F1 reads happen on
// the game thread.
#ifndef MHGU_RUNTIME_MOD_NATIVE_H
#define MHGU_RUNTIME_MOD_NATIVE_H

#include <stddef.h>
#include <stdint.h>

#include "mod_api.h"

#ifdef __cplusplus
extern "C" {
#endif

#define RM_NATIVE_API_VERSION 17
// ABI compatibility policy (docs/RUNTIME-MODS-NATIVE-ABI-POLICY.md): v17 layout is FROZEN; future APIs are added at
// the END of RmHostApi (version bump) or as separate exports. Native mods may declare a supported range via mod.ini
// `native_abi_min`/`native_abi_max` or exports `uint32_t rmod_abi_min(void)`/`rmod_abi_max(void)`; undeclared mods get
// v17 (with v13 fallback). Check fields before use: (api->version >= 18 && api->size >= ...) or RM_HOST_HAS_FIELD.
#define RM_NATIVE_ABI_MIN 13
#define RM_NATIVE_ABI_MAX RM_NATIVE_API_VERSION
#define RM_HOST_HAS_FIELD(api, field) \
    ((api)->version >= 17 && (api)->size >= offsetof(RmHostApi, field) + sizeof(((const RmHostApi *)0)->field))

#ifdef _WIN32
#define RM_NATIVE_EXPORT __declspec(dllexport)
#else
#define RM_NATIVE_EXPORT __attribute__((visibility("default")))
#endif

typedef struct RmCallHandle RmCallHandle;
typedef struct RmHostApi RmHostApi;

// rm_native_shared_key_v1: index -1 refreshes the list and returns its count (<=256).
// Otherwise copy a zero-based key including NUL, returning length or -1.
typedef int (*RmNativeSharedKeyV1)(const RmHostApi *, int index, char *out, uint32_t cap);

// Optional rm_native_call_arm: synchronous ARM entry in an AROUND hook.
#define RM_ARM_ENTRY_VERSION 1u
typedef struct { uint32_t size, version, entry; } RmArmEntry;
typedef int (*RmCallArmFn)(const RmHostApi *, RmCallHandle *, const RmArmEntry *);

// Optional host export. Resolve "rm_native_call_origin" dynamically.
// Initialize size and version before calling. Only valid for the current
// native hook. entry_lr is raw guest r14 (not necessarily a call site).
#define RM_CALL_ORIGIN_VERSION 1u
#define RM_ORIGIN_IN_CALL_NEXT 1u
typedef struct {
    uint32_t size, version;
    uint32_t entry_lr, entry_pc; // function entry or instruction hook PC
    uint32_t depth, flags;       // outermost hook = 0, flags sampled at entry
} RmCallOrigin;
typedef int (*RmCallOriginFn)(const RmHostApi *, RmCallHandle *, RmCallOrigin *);

// L1 gameplay structs (RmHitInfo etc.) live in mod_native_gameplay.h; include kept for existing mods/code.
#include "mod_native_gameplay.h"
typedef int (*RmNativeHitDetailV1)(const RmHostApi *, RmCallHandle *, RmHitDetailV1 *);

// Hook callback. `call` is only valid during this callback (and nested call_next/terminal handling).
// AROUND handlers must call api->call_next(api, call) to continue (cached on later calls); omitting it short-circuits.
typedef void (*RmHookFn)(RmCallHandle *call, const RmHostApi *api, void *user);

// Optional host exports rm_native_call_f32_get/set and rm_native_call_f64_get/set.
// Physical hard-float slots, not positions in a mixed C parameter list.
// Initialize size, version=1, target and index. Results use index 0 only.
enum { RM_FP_ARGUMENT = 0, RM_FP_RESULT = 1 };
typedef struct { uint32_t size, version, target, index; float value; } RmF32;
typedef struct { uint32_t size, version, target, index; double value; } RmF64;
typedef int (*RmF32GetFn)(const RmHostApi *, RmCallHandle *, RmF32 *);
typedef int (*RmF32SetFn)(const RmHostApi *, RmCallHandle *, const RmF32 *);
typedef int (*RmF64GetFn)(const RmHostApi *, RmCallHandle *, RmF64 *);
typedef int (*RmF64SetFn)(const RmHostApi *, RmCallHandle *, const RmF64 *);

// Event callback (host.frame / host.settings_save).
typedef void (*RmEventFn)(const RmHostApi *api, void *user, const char *name, double dt);
// Optional host export rm_native_guest_call_ex. Non-variadic AAPCS-VFP
// scalars in declaration order. Guest pointers are 32-bit guest addresses.
// Optional rm_native_guest_callback_add. Register on the game thread.
// Returning RM_GUEST_ORIGINAL delegates with the unmodified guest CPU.
#define RM_GUEST_CALLBACK_VERSION 1u
enum { RM_GUEST_RETURN = 0, RM_GUEST_ORIGINAL = 1 };
typedef struct {
    uint32_t size, version, entry, sp, lr, r[4];
} RmGuestFrame;
typedef int (*RmGuestCallbackFn)(const RmHostApi *, void *, RmGuestFrame *);
typedef struct {
    uint32_t size, version, original;
    RmGuestCallbackFn fn;
    void *user;
} RmGuestCallback;
typedef int (*RmGuestCallbackAddFn)(const RmHostApi *, const RmGuestCallback *, uint32_t *entry);

enum { RM_GUEST_U32 = 1, RM_GUEST_F32 = 2, RM_GUEST_F64 = 3 };
#define RM_GUEST_ARG_MAX 32u
typedef struct {
    uint32_t kind, reserved;
    union { uint32_t u32; float f32; double f64; } value;
} RmGuestArg;
typedef struct {
    uint32_t size, version, addr, argc;
    const RmGuestArg *args;
    uint32_t r0, reserved;
} RmGuestCall;
typedef int (*RmGuestCallExFn)(const RmHostApi *, RmGuestCall *);

// Optional rm_native_guest_call_fp_ex. Describe the actual hard-float
// return type (one scalar or a homogeneous aggregate of up to four).
typedef struct {
    uint32_t size, version, kind, count;
    union { float f32[4]; double f64[4]; } values;
} RmGuestFpResult;
typedef int (*RmGuestCallFpExFn)(const RmHostApi *, RmGuestCall *, RmGuestFpResult *);

// Optional rm_native_scene_submit_v1. Resolve dynamically, not a new RmHostApi slot.
// Triangle list in homogeneous clip space (+Y up, 0 <= Z <= W). Straight-alpha
// 0xRRGGBBAA. Radial coverage goes from 1 at UV (0,0) to 0 at radius 1.
#define RM_SCENE_VERSION_V1 1u
#define RM_SCENE_ADDITIVE_V1 1u
#define RM_SCENE_RADIAL_V1 2u
// Optional rm_native_scene_atlas_v1: one immutable, tightly packed RGBA8
// image per mod, copied by the host. Resolve before using TEXTURED. Use UV
// (0,0) at the top left, (1,1) at the bottom right, linear edge clamp.
#define RM_SCENE_TEXTURED_V1 4u
#define RM_SCENE_MAX_SIDE_V1 2048u
typedef struct RmSceneAtlasV1 {
    uint32_t size, version, width, height, bytes;
    const uint8_t *rgba;
} RmSceneAtlasV1;
typedef int (*RmSceneAtlasFnV1)(const RmHostApi *api, const RmSceneAtlasV1 *atlas);
#define RM_SCENE_MAX_VERTICES_V1 6144u
typedef struct RmSceneVertexV1 {
    float clip[4], uv[2];
    uint32_t rgba;
} RmSceneVertexV1;
typedef struct RmSceneBatchV1 {
    uint32_t size, version, flags, count;
    const RmSceneVertexV1 *vertices;
} RmSceneBatchV1;
// Optional additive depth fade. Set batch.size to sizeof(RmSceneDepthFadeV1)
// and pass &batch. depth_span is a positive distance in z/w (maximum 1).
// Older hosts reject the flag. Retry an ordinary batch without the extension.
#define RM_SCENE_DEPTH_FADE_V1 8u
// Optional extra flag on a textured additive depth fade. Request one-sided
// softening at opaque silhouettes. May render as an ordinary depth fade.
// Older hosts reject the flag. Retry the same fade with this bit cleared.
#define RM_SCENE_SOFT_EDGE_V1 16u
typedef struct RmSceneDepthFadeV1 {
    RmSceneBatchV1 batch;
    float depth_span;
} RmSceneDepthFadeV1;
// Optional indexed triangle list for native submissions. Use sizeof(RmSceneIndexedV1)
// for batch.size. batch.count counts source vertices. Indices are zero-based and
// copied as triangles on submit. depth_span is used only with DEPTH_FADE.
// Older hosts reject the flag. Retry with an ordinary, smaller triangle list.
#define RM_SCENE_INDEXED_V1 32u
#define RM_SCENE_MAX_INDICES_V1 (3u * RM_SCENE_MAX_VERTICES_V1)
typedef struct RmSceneIndexedV1 {
    RmSceneBatchV1 batch;
    float depth_span;
    uint32_t index_count;
    const uint16_t *indices;
} RmSceneIndexedV1;
// Optional additive rim on an indexed, opaque scene surface. Use exactly
// ADDITIVE | INDEXED | RIM, mesh.batch.size = sizeof(RmSceneRimV1), and
// signed octahedral view normals in uv ([-1,1], +X right, +Y up, +Z forward).
// After interpolation and normalization, RGB *= alpha * gain * (1-|N.V|)^power.
// inv_projection holds the reciprocal X/Y perspective scales, or both zero
// for a constant view direction. Supply the same clip positions as the
// opaque surface. No texture, guest pointers, shader hooks or depth writes.
// Hosts without this flag reject the entire batch before copying it.
#define RM_SCENE_RIM_V1 64u
typedef struct RmSceneRimV1 {
    RmSceneIndexedV1 mesh;
    float power, gain;         // (0,128], (0,64]
    float inv_projection[2];   // [0,64] per axis
} RmSceneRimV1;
// 0: copied for this frame (no guarantee of visibility). Negative: unavailable,
// too late, invalid input or exhausted frame budget. Never retains mod pointers.
typedef int (*RmSceneSubmitFnV1)(const RmHostApi *api, const RmSceneBatchV1 *batch);

// Optional rm_native_hud_add. Borrowed only during the callback. Screen pixels,
// normalized UVs, colors packed as 0xRRGGBBAA (the same as ui_rect).
#define RM_HUD_VERSION 1u
typedef struct RmHudFrame {
    uint32_t size, version;
    float width, height;
    int menu_open;
    void (*image)(int texture, float x, float y, float x2, float y2,
                  float u, float v, float u2, float v2, uint32_t color);
    void (*rect)(float x, float y, float x2, float y2, uint32_t color, float rounding);
    void (*circle)(float x, float y, float radius, uint32_t color);
    void (*triangle)(float x, float y, float x2, float y2, float x3, float y3, uint32_t color);
    void (*text)(float x, float y, float pixels, uint32_t color, const char *utf8);
    void (*measure)(float pixels, const char *utf8, float *width, float *height);
} RmHudFrame;
typedef void (*RmHudFn)(const RmHostApi *, void *, const RmHudFrame *);
typedef struct { uint32_t size, version; RmHudFn draw; void *user; } RmHudSpec;
typedef int (*RmHudAddFn)(const RmHostApi *, const RmHudSpec *, int *handle);

// Action row callback, also used by panels and pages.
typedef void (*RmActionFn)(const RmHostApi *api, void *user);

// Optional rm_native_ui_font_v1: load a custom font for this mod's Runtime Mods custom UI (rm.ui_* panels/pages/HUD,
// drawn with ImGui). Resolve with dlsym(RTLD_DEFAULT, ...) / GetProcAddress(GetModuleHandleW(NULL), ...).
// Handles belong to the calling mod; 0 selects the host default font. size_px <= 0 uses the host UI font size.
// Fonts stay resident until process exit; load before drawing (rmod_init or a host.frame callback), not inside a panel.
// A mod can load a font file from its assets (path is relative to the mod's assets/, like ui_texture_file), raw font
// bytes from memory, or one of the bundled host fonts: "jetbrains" (JetBrains Maple Mono), "cjk", "emoji".
typedef struct RmNativeUiFontV1 {
    uint32_t size, abi;
    int (*load_asset)(const struct RmHostApi *api, const char *asset_path, float size_px, int *out_handle);
    int (*load_builtin)(const struct RmHostApi *api, const char *name, float size_px, int *out_handle);
    int (*load_memory)(const struct RmHostApi *api, const void *data, uint32_t len, float size_px, int *out_handle);
    int (*use)(const struct RmHostApi *api, int handle);  // 0 resets this mod to the host font
} RmNativeUiFontV1;
typedef const RmNativeUiFontV1 *(*RmNativeUiFontV1Fn)(void);
RM_NATIVE_EXPORT const RmNativeUiFontV1 *rm_native_ui_font_v1(void);

struct RmHostApi {
    uint32_t size;     // sizeof(RmHostApi) in this host; check it is at least what your build needs
    uint32_t version;  // RM_NATIVE_API_VERSION
    void *ctx;         // opaque handle for this mod, pass back unchanged (host functions use it)

    // ---- F1 declarative rows (same pages/keys/locales as Lua; C strings are copied by the host)
    // Return slot >= 1 on success, -1 on error (api->last_error).
    int (*setting_bool)(const RmHostApi *api, const char *id, const char *page, const char *key,
                        const char *label, const char *help, int def);
    int (*setting_int)(const RmHostApi *api, const char *id, const char *page, const char *key,
                       const char *label, const char *help, long def);
    int (*setting_choice)(const RmHostApi *api, const char *id, const char *page, const char *key,
                          const char *label, const char *help, const char *const *choices, int nchoices,
                          const char *def);
    int (*config_get_bool)(const RmHostApi *api, const char *key, int *out);
    int (*config_get_int)(const RmHostApi *api, const char *key, long *out);
    int (*config_get_choice)(const RmHostApi *api, const char *key, char *out, size_t n);
    int (*config_get_text)(const RmHostApi *api, const char *key, char *out, size_t n);
    int (*config_get_float)(const RmHostApi *api, const char *key, double *out);
    int (*setting_text)(const RmHostApi *api, const char *id, const char *page, const char *key,
                        const char *label, const char *help, const char *def);
    int (*setting_float)(const RmHostApi *api, const char *id, const char *page, const char *key,
                         const char *label, const char *help, double def, double min, double max, double step);
    int (*setting_action)(const RmHostApi *api, const char *id, const char *page, const char *label,
                          const char *help, RmActionFn fn, void *user);
    int (*setting_locale)(const RmHostApi *api, const char *id, const char *label_key, const char *help_key);

    // ---- managed hooks: same points/phases/priority/REPLACE rules as Lua; flags = RM_HOOK_OVERRIDE
    int (*hook_add)(const RmHostApi *api, const char *point, int phase, int priority, RmHookFn fn, void *user,
                    int flags, int *out_handle);
    // Hook any recompiled function entry by guest address (e.g. api->game_base() + main offset); same chain/conflict rules.
    int (*hook_add_addr)(const RmHostApi *api, uint32_t addr, int phase, int priority, RmHookFn fn, void *user,
                         int flags, int *out_handle);
    int (*hook_remove)(const RmHostApi *api, int handle);
    // Call helpers: return 0 on success, -1 on error. `index`: 0..3 registers, 4..7 stack words.
    int (*call_arg)(const RmHostApi *api, RmCallHandle *call, int index, uint32_t *out);
    int (*call_set_arg)(const RmHostApi *api, RmCallHandle *call, int index, uint32_t value);
    int (*call_result)(const RmHostApi *api, RmCallHandle *call, uint32_t *out);
    int (*call_set_result)(const RmHostApi *api, RmCallHandle *call, uint32_t value);
    // v15: structured hit settlement context for the current game.hit.settle call (0 on success, -1 on error)
    int (*hit_context)(const RmHostApi *api, RmCallHandle *call, RmHitInfo *out);
    int (*call_next)(const RmHostApi *api, RmCallHandle *call);       // AROUND only; first call runs the rest
    int (*call_skip)(const RmHostApi *api, RmCallHandle *call, uint32_t value);  // AROUND only

    // ---- host events (host.frame, host.settings_save); Phase 1.5 refuses other names
    int (*event_add)(const RmHostApi *api, const char *name, int priority, RmEventFn fn, void *user,
                     int *out_handle);
    int (*event_remove)(const RmHostApi *api, int handle);
    int (*insn_add)(const RmHostApi *api, uint32_t addr, int phase, int priority, RmHookFn fn, void *user, int *out_handle);
    int (*insn_remove)(const RmHostApi *api, int handle);
    int (*insn_skip)(const RmHostApi *api, RmCallHandle *call, uint32_t next_pc);
    int (*ui_panel_add)(const RmHostApi *api, const char *title, RmActionFn fn, void *user, int *out_handle);
    int (*ui_panel_remove)(const RmHostApi *api, int handle);
    void (*ui_text)(const RmHostApi *api, const char *text);
    int (*ui_button)(const RmHostApi *api, const char *label);
    int (*ui_checkbox)(const RmHostApi *api, const char *label, int value);
    double (*ui_slider)(const RmHostApi *api, const char *label, double value, double min, double max, double step);
    int (*ui_input)(const RmHostApi *api, const char *label, char *buf, int size);
    int (*ui_select)(const RmHostApi *api, const char *label, const char *options, int index);
    int (*ui_table)(const RmHostApi *api, const char *label, const char *data);  // "H1|H2\nC1|C2"; clicked row or -1
    int (*ui_tree)(const RmHostApi *api, const char *label);                    // 1 when open
    void (*ui_tree_end)(const RmHostApi *api);
    // P4 custom drawing / textures / assets
    int (*asset_read)(const RmHostApi *api, const char *path, void **out, int *len);  // malloc'd; asset_free it
    void (*asset_free)(void *p);
    int (*romfs_read)(const RmHostApi *api, const char *path, void **out, int *len, int max);  // game RomFS (+ mod overlays); asset_free it
    int (*romfs_exists)(const RmHostApi *api, const char *path);
    // P4.3 (v9): input / keybind rows / sockets / HUD panel options
    int (*input_down)(const RmHostApi *api, int code);
    int (*input_pressed)(const RmHostApi *api, int code);
    int (*input_released)(const RmHostApi *api, int code);
    int (*input_key_pressed)(const RmHostApi *api, char *out, int outsz);
    void (*input_mouse)(const RmHostApi *api, float *x, float *y, uint32_t *buttons, int *inside, float *dx, float *dy);
    void (*input_mouse_free)(const RmHostApi *api, int free_mouse);
    int (*keybind_rows)(const RmHostApi *api, const char **out, int max);  // returns count, fills row-name pointers
    int (*keybind_get)(const RmHostApi *api, const char *row, char *out, int outsz);  // 1 ok, 0 none, -1 unknown
    int (*keybind_mod)(const RmHostApi *api, const char *row, char *out, int outsz);
    int (*keybind_set)(const RmHostApi *api, const char *row, const char *keys);  // NULL: restore player's keys; -1 unknown, 0 invalid
    int (*net_tcp_connect)(const RmHostApi *api, const char *host, int port, int timeout_ms);
    int (*net_tcp_listen)(const RmHostApi *api, int port, int *out_port);
    int (*net_accept)(const RmHostApi *api, int handle, int timeout_ms);
    int (*net_send)(const RmHostApi *api, int handle, const void *data, int len);
    int (*net_recv)(const RmHostApi *api, int handle, void *buf, int max, int timeout_ms);
    int (*net_udp_open)(const RmHostApi *api, int port, int *out_port);
    int (*net_sendto)(const RmHostApi *api, int handle, const char *host, int port, const void *data, int len);
    int (*net_recvfrom)(const RmHostApi *api, int handle, void *buf, int max, int timeout_ms, char *host, int hostsz, int *port);
    void (*net_close)(const RmHostApi *api, int handle);
    int (*net_resolve)(const RmHostApi *api, const char *host, char *out, int outsz);
    int (*ui_panel_add_ex)(const RmHostApi *api, const char *title, RmActionFn fn, void *user, int input, int has_pos, float x,
                           float y, int has_size, float w, float h, int *out_handle);
    // P4.3 (v10): save-data read/write (g_save_dir; direct files, no game save transaction) + mod-private data store
    int (*save_read)(const RmHostApi *api, const char *rel, void **out, int *len, int max);  // asset_free it
    int (*save_write)(const RmHostApi *api, const char *rel, const void *data, int len);
    int (*save_delete)(const RmHostApi *api, const char *rel);
    int (*save_exists)(const RmHostApi *api, const char *rel);
    int (*data_read)(const RmHostApi *api, const char *rel, void **out, int *len, int max);   // asset_free it
    int (*data_write)(const RmHostApi *api, const char *rel, const void *data, int len);
    // v16: host-mediated shared state (runtime_mods/shared/<key>; same as Lua rm.shared_*); shared_get -> asset_free
    int (*shared_set)(const RmHostApi *api, const char *key, const void *data, int len);
    int (*shared_get)(const RmHostApi *api, const char *key, void **out, int *len);
    int (*shared_delete)(const RmHostApi *api, const char *key);
    int (*shared_exists)(const RmHostApi *api, const char *key);
    int (*data_delete)(const RmHostApi *api, const char *rel);
    int (*data_exists)(const RmHostApi *api, const char *rel);
    // P4 (v11): enumeration (romfs/asset/data), Lua parity
    int (*romfs_list_count)(const RmHostApi *api, const char *dir);
    int (*romfs_list_at)(const RmHostApi *api, const char *dir, int index, char *out, int outsz);
    int (*asset_list_count)(const RmHostApi *api, const char *dir);
    int (*asset_list_at)(const RmHostApi *api, const char *dir, int index, char *out, int outsz);
    int (*data_list_count)(const RmHostApi *api, const char *dir);
    int (*data_list_at)(const RmHostApi *api, const char *dir, int index, char *out, int outsz);
    // P4 (v12): input axes: sticks (-1..1: left x,y, right x,y) and touch (screen pixels 1280x720)
    void (*input_sticks)(const RmHostApi *api, float *lx, float *ly, float *rx, float *ry);
    int (*input_touch)(const RmHostApi *api, float *x, float *y);
    // P4 (v13): save transactions + full-page view (Lua parity)
    int (*save_tx_begin)(const RmHostApi *api);
    int (*save_tx_write)(const RmHostApi *api, const char *rel, const void *data, int len);
    int (*save_tx_delete)(const RmHostApi *api, const char *rel);
    int (*save_tx_commit)(const RmHostApi *api);
    int (*save_tx_discard)(const RmHostApi *api);
    int (*save_tx_status)(const RmHostApi *api);
    int (*save_tx_recover)(const RmHostApi *api);
    int (*ui_page_add)(const RmHostApi *api, const char *title, RmActionFn fn, void *user, int *out_handle);
    int (*ui_texture_file)(const RmHostApi *api, const char *path);  // PNG/JPEG/... RGBA texture handle
    int (*ui_texture_raw)(const RmHostApi *api, const void *rgba, int w, int h);
    void (*ui_texture_destroy)(int handle);
    void (*ui_space)(float h);
    void (*ui_rect)(float x, float y, float w, float h, uint32_t color);
    void (*ui_line)(float x1, float y1, float x2, float y2, float thickness, uint32_t color);
    void (*ui_text_at)(float x, float y, const char *text, uint32_t color);
    void (*ui_image)(int handle, float w, float h);
    void (*ui_image_at)(int handle, float x, float y, float w, float h);
    void (*ui_progress)(float x, float y, float w, float h, float frac, uint32_t fg, uint32_t bg);
    float (*ui_content_w)(const RmHostApi *api);
    float (*ui_content_h)(const RmHostApi *api);

    // ---- guest memory / logging / loaded mods (dependency + interop queries)
    int (*guest_read_u32)(const RmHostApi *api, uint32_t addr, uint32_t *out);
    int (*guest_write_u32)(const RmHostApi *api, uint32_t addr, uint32_t value);
    int (*guest_read_bytes)(const RmHostApi *api, uint32_t addr, void *out, int len);
    int (*guest_write_bytes)(const RmHostApi *api, uint32_t addr, const void *data, int len);
    int (*guest_call)(const RmHostApi *api, uint32_t addr, const uint32_t *args, int nargs, uint32_t *out);
    uint32_t (*guest_alloc)(const RmHostApi *api, uint32_t size);   // P4: zeroed guest block in the shared HLE heap
    int (*guest_free)(const RmHostApi *api, uint32_t addr);          // P4: release a guest_alloc block (reused by later allocs)
    int (*guest_exec)(const RmHostApi *api, uint32_t addr, const uint32_t *args, int nargs, uint32_t *out);
    // P5: hard-float call (AAPCS VFP): integer args r0-r3 (+stack), floats s0-s15 OR doubles d0-d7; returns r0/f0/d0
    int (*guest_call_fp)(const RmHostApi *api, uint32_t addr, const uint32_t *ints, int nints,
                         const float *floats, int nfloats, const double *doubles, int ndoubles,
                         uint32_t *out_r0, float *out_f0, double *out_d0);  // P4: run ARM code in a guest_alloc block
    int (*guest_scan)(const RmHostApi *api, const void *pattern, int plen, uint32_t start, uint32_t size,
                      uint32_t *out, int max);
    int (*patch_add)(const RmHostApi *api, uint32_t addr, const void *bytes, int len, const char *label,
                     int *out_handle);
    int (*patch_remove)(const RmHostApi *api, int handle);
    uint32_t (*point_addr)(const RmHostApi *api, const char *name);
    void (*log)(const RmHostApi *api, int level, const char *msg);
    void (*notify)(const RmHostApi *api, const char *title, const char *text);
    int (*mod_loaded)(const RmHostApi *api, const char *id);
    const char *(*mod_version)(const RmHostApi *api, const char *id);
    uint32_t (*game_base)(const RmHostApi *api);  // main module text base (for absolute/offset targets)
    const char *(*last_error)(const RmHostApi *api);
};

#ifdef __cplusplus
}
#endif
#endif
