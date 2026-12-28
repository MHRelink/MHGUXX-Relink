// Host-side entry points for Runtime Mods. Include from main.c, dispatch.c, forge.c, device.c and tests.
#ifndef MHGU_RUNTIME_MOD_H
#define MHGU_RUNTIME_MOD_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

struct Cpu;

// Private GU damage and weapon overlays. The host copies geometry on the game thread.
typedef uint32_t (*GuHudDraw)(unsigned op, const void *data, unsigned count, uint32_t value, float width);
int gu_hud_enabled(void);
int gu_hud_menu_enabled(void);
void gu_styles_update(void *cpu, float dt);
void gu_hud_frame(void *cpu, GuHudDraw draw, int menu, float w, float h, float dt);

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
    RM_CONFLICT_PATCH_BYTES = 4,
    RM_CONFLICT_HOOK_WRITE = 5,  // two mods wrote the same call arg/result; the later write did not read the earlier one (last write wins)
};

void fnhook_rm_update(uint32_t addr);  // in dispatch.c: recompute the g_fnhook bit after RM hooks change
void runtime_mods_make_dir(void);
const char *runtime_mods_dir(void);
// Take one startup snapshot for Forge, the runtime loader and RomFS, before any mod runs.
void runtime_mods_scan(int auto_enable);
float runtime_mods_startup_aspect(void);  // [mod] startup_aspect of enabled mods, before config_load (0: none)
int runtime_mods_romfs_layers(const char **out, int max);
void runtime_mods_init(const char *port_version);
// Opt-in, process-lifetime content: one borrowed JSON batch per successfully initialized mod.
#define RM_CONTENT_BATCH_MAX 65536u
int runtime_mods_content_pending(void);
// A launcher can require an accepted monster batch before auto-departure.
int runtime_mods_monster_ready(const char *id);
void runtime_mods_content_drain(struct Cpu *cpu, uint32_t (*send)(struct Cpu *, const char *, uint32_t));
void runtime_mods_shutdown(void);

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

// Introspection for tests/logs.
int runtime_mods_loaded_count(void);
const char *runtime_mods_loaded_id(int index);  // load order; NULL if out of range
int runtime_mods_failed_count(void);
int runtime_mods_hook_count(void);
int runtime_mods_setting_count(void);
int runtime_mods_event_count(void);
int runtime_mods_patch_count(void);
int runtime_mods_conflicts_count(int kind);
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
