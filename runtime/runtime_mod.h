// Host-side entry points for Runtime Mods. Include from main.c, dispatch.c, forge.c, device.c and tests.
#ifndef MHGU_RUNTIME_MOD_H
#define MHGU_RUNTIME_MOD_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

struct Cpu;

// RMS1 frame and foreground drawing callbacks run on the game thread.
typedef uint32_t (*GuStyleDraw)(unsigned op, const void *data, unsigned count, uint32_t value, float width);
uint32_t gu_actor_style(struct Cpu *cpu, uint32_t actor);
int gu_styles_have_hud(void);
void gu_styles_update(void *cpu, float dt);
void gu_styles_draw(void *cpu, GuStyleDraw draw, float w, float h);

typedef struct {
    void (*text)(const char *text);
    int (*button)(const char *label);
    int (*checkbox)(const char *label, int value);                         // returns the new value
    double (*slider)(const char *label, double value, double min, double max, double step);  // returns the new value
    int (*input)(const char *label, char *buf, int size);  // edits buf in place; returns 1 when changed
    int (*select)(const char *label, const char *options, int index);  // options "A|B|C"; returns the selected index
    int (*table)(const char *label, const char *data);   // "H1|H2\nC1|C2\n..."; returns the clicked row (0-based) or -1
    int (*tree)(const char *label);                      // returns 1 when the node is open
    void (*tree_end)(void);                              // closes the last tree node (call when tree() returned 1)
    // P4 custom drawing (coordinates relative to the panel content origin; colors 0xRRGGBBAA):
    void (*space)(float h);
    void (*rect)(float x, float y, float w, float h, uint32_t color);
    void (*line)(float x1, float y1, float x2, float y2, float thickness, uint32_t color);
    void (*text_at)(float x, float y, const char *text, uint32_t color);
    void (*image)(int handle, float w, float h);                  // auto-layout like a widget; w/h 0 = natural size
    void (*image_at)(int handle, float x, float y, float w, float h);  // canvas draw at (x,y)
    void (*progress)(float x, float y, float w, float h, float frac, uint32_t fg, uint32_t bg);
    float (*content_w)(void);
    float (*content_h)(void);
} RmUiDrawOps;

// P4 textures (implemented by overlay.cpp; handle 1..RM_TEX_MAX, 0 = none). rgba is RGBA8, w*h*4 bytes.
int rm_ui_texture_create_raw(const void *rgba, int w, int h);
void rm_ui_texture_destroy(int handle);
void rm_ui_textures_reset(void);
void rm_ui_draw_bind(const RmUiDrawOps *ops);  // overlay.cpp binds ImGui text/button while drawing mod panels

// Mod custom UI fonts (loaded by a mod for its panels/pages/HUD; overlay.cpp implements the ops). Handles are 1..16;
// a handle belongs to the mod that loaded it, and 0 selects the host's default font. A handle is valid until restart.
#define RM_UI_FONT_MAX 16
typedef struct RmUiFontOps {
    int (*add)(const void *data, uint32_t len, float size_px);  // font bytes; returns handle 1..16, or 0 (last_error)
    int (*add_builtin)(const char *name, float size_px);        // "jetbrains" | "cjk" | "emoji" (bundled host fonts)
    int (*push)(int handle);                                    // 1 when pushed onto ImGui's font stack
    void (*pop)(void);
    const char *(*last_error)(void);
} RmUiFontOps;
void rm_ui_font_bind(const RmUiFontOps *ops);
int runtime_mods_ui_panel_count(void);
const char *runtime_mods_ui_panel_title(int index);
int runtime_mods_ui_panel_draw(int index);
void runtime_mods_ui_panel_close(int index);
int runtime_mods_ui_panel_input(int index);            // 1: panel captures input (default); 0: HUD/click-through
int runtime_mods_ui_input_any(void);                   // 1 when any active panel wants input capture
int runtime_mods_ui_panel_pos(int index, float *x, float *y);  // 1 when the panel asked for a fixed position (HUD)
int runtime_mods_ui_panel_size(int index, float *w, float *h); // 1 when the panel asked for an explicit size
struct RmHudFrame;
int runtime_mods_ui_draw_hud(int index, const struct RmHudFrame *frame);
int runtime_mods_ui_panel_focus(uint64_t *seq);
int runtime_mods_ui_panel_page(int index);                     // 1 = full-page view (rm.ui_page)
int runtime_mods_ui_panel_font(int index);                     // the panel mod's selected custom font handle, or 0

enum {
    RM_CONFLICT_REPLACE_MULTIPLE = 1,
    RM_CONFLICT_REPLACE_DETOUR = 2,
    RM_CONFLICT_SHORT_CIRCUIT = 3,
    RM_CONFLICT_PATCH_BYTES = 4,  // two patches change the same byte to different non-original values (three-way merge; first writer kept)
    RM_CONFLICT_HOOK_WRITE = 5,  // two mods wrote the same call arg/result; the later write did not read the earlier one (last write wins)
    RM_CONFLICT_CONTENT_CLAIM = 6,  // a mod tried to claim a content id already claimed by another mod (the first claim wins)
    RM_CONFLICT_IDENTITY = 7,  // B1.2b logical-key conflict in content_meta binding (same id<->key mismatch); mapping unchanged
};

void fnhook_rm_update(uint32_t addr);  // in dispatch.c: recompute the g_fnhook bit after RM hooks change
void runtime_mods_make_dir(void);
const char *runtime_mods_dir(void);
// Take one startup snapshot for Forge, the runtime loader and RomFS, before any mod runs.
void runtime_mods_scan(int auto_enable);
float runtime_mods_startup_aspect(void);  // [mod] startup_aspect of enabled mods, before config_load (0: none)
int runtime_mods_romfs_layers(const char **out, int max);
void runtime_mods_init(const char *port_version);
// One startup JSON batch is submitted to the GU adapter through its fixed scratch
// buffer (runtime/gu_content.c), so this is a per-batch transport limit, not a
// per-mod total. A mod may queue as many batches as memory allows.
#define RM_CONTENT_BATCH_MAX (1u << 20)
int runtime_mods_content_pending(void);
// A launcher can require an accepted monster batch before auto-departure.
int runtime_mods_monster_ready(const char *id);
void runtime_mods_content_drain(struct Cpu *cpu, uint32_t (*send)(struct Cpu *, const char *, uint32_t));
// Vulkan process-exit handler only, before parking GPU submissions.
void runtime_mods_prepare_exit(void);
void runtime_mods_shutdown(void);

// ---- v18 capability / lifecycle / readiness helpers (shared by native, Lua and WASM bindings) ----
// Query a capability ID (RM_CAP_*): 0 answered (out_supported 0/1, out_version, out_flags), -1 invalid.
int rm_host_capability_query(uint32_t capability_id, uint32_t *out_supported, uint32_t *out_version, uint32_t *out_flags);
// Current global lifecycle stage (RM_STAGE_*).
int rm_host_stage(void);
// 1 when the mod is active and ready for gameplay; 0 otherwise.
int rm_host_mod_ready(const char *id);
// Fill state (RM_MOD_STATE_*), global stage and failure/rejection reason (NUL-terminated). 0 ok, -1 invalid.
int rm_host_mod_state(const char *id, int *out_state, int *out_stage, char *reason, size_t reason_cap);
// Lua stage hooks: lua_ref is a Lua registry reference; host stores it and calls rm_lua_stage_hook_invoke/release.
int rm_host_stage_hook_add_lua(void *owner, int stage, int lua_ref, int *out_handle);
int rm_host_stage_hook_remove_lua(void *owner, int handle);

// Called on the game thread once per frame (runtime/forge.c frame_update); drains events and emits host.frame.
void runtime_mods_frame(float dt);

// From dispatch.c: does any Runtime Mod hook live at addr? Called only after the g_fnhook bit is set.
// Last 64 KiB of the host-function range. Slots outlive the dispatch cache.
#define RM_CALLBACK_BASE 0x030f0000u
#define RM_CALLBACK_COUNT 4096u
void runtime_mod_guest_callback(struct Cpu *cpu);
int runtime_mod_hook_has(uint32_t addr);
// From dispatch.c: run the Runtime Mod BEFORE/AROUND/AFTER chain at addr (terminal = Forge/port detour or original).
void runtime_mod_hook_enter(struct Cpu *c, uint32_t addr);
// From dispatch.c: recompute the g_fnhook bit at addr after Runtime Mod hooks were added/removed.
void fnhook_rm_update(uint32_t addr);

// Event queue (host.settings_save is queued by the F1 Save; host.frame by runtime_mods_frame).
void runtime_mods_events_emit(const char *name, double dt);
int runtime_mods_events_drain(void);
void runtime_mods_notify(const char *title, const char *text);

// Last NVN draw seen at recording time (M5-4 read-only VB/IB introspection; cmdbuf.c -> runtime_mod.c -> rm.nvn_draw).
// Addresses are guest NVNbufferAddress values; mods can read/write them through rm.guest_read_bytes/guest_write_bytes
// when the address is mapped. RAM-only, not persisted.
typedef struct RmNvnDrawInfo {
    uint32_t generation;      // 0: no draw seen yet
    char what[24];            // arrays / elements / elements-basevertex / ...
    uint32_t lr;              // guest return address of the draw call
    uint32_t count;           // vertex/index count argument
    uint64_t index_buffer;    // NVNbufferAddress passed to an elements draw (0 for arrays)
    uint32_t vb_count;        // number of bound vertex buffers recorded (0..8)
    uint64_t vb_addr[8], vb_size[8];
} RmNvnDrawInfo;
void rm_nvn_draw_note(const char *what, uint32_t lr, uint32_t count, uint64_t index_buffer,
                      const uint64_t *vb_addr, const uint64_t *vb_size, int vb_count);
int rm_nvn_draw_get(RmNvnDrawInfo *out);  // 1 when a draw was seen; out->generation identifies the draw
#define RM_NVN_DRAW_RING 16
int rm_nvn_draws(RmNvnDrawInfo *out, int max);  // newest-first ring copy; returns count (0..min(max,16))
void rm_nvn_draw_clear(void);

// B4-min handshake identity snapshot (host-side, read-only; mapping semantics unchanged): copy the current B1.2b
// mapping version and the first 16 bytes of the mapping digest ("sha256:" + 32 lowercase hex, e.g. the empty
// mapping digest sha256:4f53cda18c2baa0c0354bb5f9a3ecbe5 -> 4f53cda18c2baa0c0354bb5f9a3ecbe5). When the mapping
// layer is unavailable (or the stored digest is malformed): *out_available = false, version 0 and an all-zero
// digest; the values are safe to put on the wire (HELLO advertises version 0 + zero digest for "unavailable").
// Output pointers may be NULL. Safe to call before runtime_mods_init (returns unavailable) and from any thread.
void runtime_mods_identity_snapshot(uint32_t *out_version, uint8_t out_digest[16], bool *out_available);
struct RmHsProvider;
struct RmHsOnline;
// B4-min slice 2b read-only snapshots of active local content/behavior providers and quest `online` declarations.
// Thread-safe (uses report_mu / identity_mu without holding both); returns 0 / false before init or after shutdown.
size_t runtime_mods_handshake_providers(struct RmHsProvider *out, size_t cap);
bool runtime_mods_handshake_quest_online(uint32_t quest_id, struct RmHsOnline *out);

// Introspection for tests/logs.
int runtime_mods_loaded_count(void);
const char *runtime_mods_loaded_id(int index);  // load order; NULL if out of range
int runtime_mods_failed_count(void);
int runtime_mods_hook_count(void);
int runtime_mods_setting_count(void);
int runtime_mods_event_count(void);
int runtime_mods_patch_count(void);
int runtime_mods_conflicts_count(int kind);  // retained rows (HOOK_WRITE groups), kind 0 counts all kinds
int runtime_mods_error_count(const char *mod_id);
const char *runtime_mods_last_init_error(void);
const char *runtime_mods_last_error(void);
void runtime_mods_report(void);
void runtime_mods_visit_loaded(void (*visit)(const char *id, const char *directory));
// Native (B layer) crash attribution: id of the mod whose callback is running, or NULL.
const char *runtime_mods_native_crash(void);
int runtime_mods_insn_count(void);
int runtime_mod_force_interp(uint32_t entry);      // 1: an active instruction hook forces entry to the interpreter
int runtime_mod_insn_active_at(uint32_t pc);       // 1: pc is inside a function with an active instruction hook

#ifdef __cplusplus
}
#endif

#endif
