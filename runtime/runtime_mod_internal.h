// Internal definitions shared by runtime_mod.c / runtime_mod_lua.c (not a public header).
#ifndef MHGU_RUNTIME_MOD_INTERNAL_H
#define MHGU_RUNTIME_MOD_INTERNAL_H

#include <limits.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "mod_api.h"
#include "mod_camera.h"
#include "mod_native_resources.h"
#include "mod_ldn_status.h"
#include "net/ldn_mod.h"
#include "mod_quest_party.h"
#include "mod_native_content.h"
#include "mod_native_pcm.h"
#include "mod_native_gameplay.h"
#include "mod_native_guest_raw.h"
#include "mod_native_monster.h"
#include "runtime_mod.h"
#include "runtime_mod_ui.h"
#include "touch_buttons.h"

typedef struct RmHost RmHost;
typedef struct RmCall RmCall;
typedef struct RmMod RmMod;
typedef struct RmSettingGroups RmSettingGroups;

// permission bits
enum {
    RM_PERM_UI_SETTINGS = 1u << 0,
    RM_PERM_EVENT_HOST = 1u << 1,
    RM_PERM_EVENT_GAME = 1u << 2,
    RM_PERM_GUEST_HOOKS = 1u << 3,
    RM_PERM_GUEST_MEM_READ = 1u << 4,
    RM_PERM_GUEST_MEM_WRITE = 1u << 5,
};

struct RmMod {
    RmHost *host;
    char id[64];
    char name[64];
    char version[16];
    char dir[PATH_MAX];
    char lua_path[PATH_MAX];
    char native_path[PATH_MAX];
    char engine[16];  // manifest engine ("" auto, "luajit", "lua54")
    int jit;          // 2 auto, 1 on, 0 off
    uint64_t memory_max;
    uint64_t instruction_limit;
    int timeout_ms;
    uint32_t perms;
    void *lua_priv;
    struct RmScriptFx *effects;  // private playback client (Lua or WASM only)
    // B layer (kind=native): shared library, optional rmod_shutdown, per-mod RmHostApi copy
    int is_native;
    int is_wasm;
    int wasm_aot;
    void *wasm_priv;
    char wasm_path[PATH_MAX];
    void *native_lib;
    void (*native_shutdown)(void);
    RmProviderQueryFn native_query_interface;
    void *native_api;
    uint32_t native_abi_min, native_abi_max;  // manifest/export declared range; 0 = unspecified
    uint32_t native_abi_version;               // view actually passed to rmod_init (13 or 17)
    char *locales[8];  // locales/<code>.ini contents, or NULL
    RmSettingGroups *setting_groups;
    int active, failed;
    bool camera_watch;
    int error_count;
    int hooks_disabled;
    int rollback_done;
    RmControllerV1 controller;
    int controller_panel;
    bool controller_ready, registration_events, style_hooks_ready;
    char **batches;
    unsigned batch_count, batch_cap, style_batch, think_batch;
    void *style_module;
    uint32_t style_size;
    RmMonsterThinkV1 monster_think;
    RmMonsterThinkV2 monster_think2;
    int (*script_think)(RmMod *, const RmMonsterViewV2 *, RmMonsterControlV2 *, uint32_t *, char *, size_t);
    bool monster_ready, controller_busy;
    int ui_font;  // selected custom font handle for this mod's rm.ui_* panels/pages/HUD (0 = host default)
};

int rm_host_guest_arena_stats(RmGuestArenaStats *out);
int rm_host_catalog(RmMod *mod, RmCatalogV1 *row);
int rm_host_pcm(RmMod *mod, const RmPcmV1 *cmd);
struct RmSceneAtlasV1;
struct RmSceneBatchV1;
int rm_host_scene_atlas(RmMod *mod, const struct RmSceneAtlasV1 *atlas);
int rm_host_scene_submit(RmMod *mod, const struct RmSceneBatchV1 *batch);
int rm_host_panel_focus(RmMod *mod, int handle, int focus);
/* Native render/shader interface cleanup (runtime_mod.c, mod_native_render.h): unhook this mod's NVN routes and remove
   its GLSL transforms. Called from remove_mod_bits (rollback/shutdown). */
void rm_render_drop_owner(RmMod *mod);

// Proxy model/resource API (runtime_mod_proxy.c; mod_native_proxy.h). Host wrappers for Lua/WASM/native.
typedef struct RmProxyDepSpec {
    uint32_t type;
    const char *name;
} RmProxyDepSpec;
int rm_host_proxy_create(RmMod *mod, const char *name, uint32_t type, const RmProxyDepSpec *deps, int ndeps);
int rm_host_proxy_ready(RmMod *mod, int handle);
uint32_t rm_host_proxy_model(RmMod *mod, int handle);
int rm_host_proxy_draw(RmMod *mod, int handle, uint32_t ctx, const uint32_t *masks);
int rm_host_proxy_destroy(RmMod *mod, int handle);
void rm_proxy_drop_owner(RmMod *mod);

// Script shader overrides/patches (rm.shader_override / rm.shader_patch / rm.shader_clear; WASM rm_shader_*).
int rm_host_shader_override(RmMod *mod, int stage, uint32_t code_addr, const void *source, int source_len);
int rm_host_shader_patch(RmMod *mod, int stage, uint32_t code_addr, const void *old_text, int old_len,
                         const void *new_text, int new_len, int all);
int rm_host_shader_clear(RmMod *mod, int handle);

// Virtual on-screen buttons (rm.touch_button_* / rm_native_touch_button_v1; runtime/touch_buttons.c).
int rm_host_touch_button_add(RmMod *mod, const char *label, const char *buttons, float x, float y, float size, float opacity,
                             int visible, int hit);
int rm_host_touch_button_set(RmMod *mod, int handle, int have_label, const char *label, int have_buttons, const char *buttons,
                             int have_x, float x, int have_y, float y, int have_size, float size,
                             int have_opacity, float opacity, int have_visible, int visible, int have_hit, int hit);
int rm_host_touch_button_remove(RmMod *mod, int handle);
int rm_host_touch_button_state(RmMod *mod, int handle, RmTouchButtonView *out);
void rm_shader_script_drop_owner(RmMod *mod);
int rm_host_ui_font_load_file(RmMod *mod, const char *asset_path, float size_px);
int rm_host_ui_font_load_mem(RmMod *mod, const void *data, uint32_t len, float size_px);
int rm_host_ui_font_load_builtin(RmMod *mod, const char *name, float size_px);
int rm_host_ui_font_use(RmMod *mod, int handle);
uint32_t rm_monster_batch_owner(void);
struct Cpu;
int gu_town_call(struct Cpu *cpu, uint32_t slot, uint32_t retail, RmTownV1 *out);
int rm_host_town_key(const char *local, uint32_t len, char key[96], bool npc);
typedef struct {
    RmMonsterActionStateV1 slots[RM_ACTION_SLOTS];
    uint32_t count;
    RmMonsterActionV1 commands[RM_ACTION_LIMIT];
    RmMonsterWorldV1 world;
    RmMonsterCombatV1 combat;
    RmMonsterPoseV1 pose;
} RmMonsterActions;
// Host-only bridge. No function pointer is carried in the mod's packet.
typedef struct {
    int (*query)(void *ctx, uint32_t area, const RmMonsterTraceV1 *, RmMonsterTraceResultV1 *);
    void *ctx;
} RmMonsterTerrain;
const RmMonsterWorldV1 *rm_script_monster_world(const RmMod *mod);
uint32_t rm_monster_actions(uint32_t owner, const RmMonsterViewV2 *view, RmMonsterControlV2 *out,
                            const RmMonsterObservationV1 *obs, RmMonsterActions *actions,
                            const RmMonsterTerrain *terrain);
int rm_script_monster_pose(const RmMod *mod, RmMonsterPoseV1 *out);
int rm_script_monster_combat(const RmMod *mod, RmMonsterCombatV1 *out);
int rm_script_monster_trace(const RmMod *mod, const RmMonsterTraceV1 *q, RmMonsterTraceResultV1 *out);
int rm_script_monster_action(const RmMod *mod, const RmMonsterActionV1 *cmd);
int rm_script_monster_action_state(const RmMod *mod, uint32_t slot, RmMonsterActionStateV1 *out);
uint32_t rm_monster_think(uint32_t owner, const RmMonsterViewV2 *view, RmMonsterControlV2 *out);
uint32_t rm_monster_observed(uint32_t owner, const RmMonsterViewV2 *view, RmMonsterControlV2 *out,
                             const RmMonsterObservationV1 *observation);
// Borrowed for this invocation only. Script bindings copy values, never pointers.
const RmMonsterObservationV1 *rm_script_monster_observation(const RmMod *mod, const RmMonsterFrameV1 **frame);

enum { RM_SET_BOOL = 1, RM_SET_INT = 2, RM_SET_CHOICE = 3, RM_SET_TEXT = 4, RM_SET_FLOAT = 5, RM_SET_ACTION = 6 };

typedef struct RmSettingSpec {
    int kind;
    char id[40];
    char page[24];
    char key[64];
    char label[200];
    char help[512];
    char label_key[48];
    char help_key[48];
    int def_bool;
    long def_int;
    double def_float, fmin, fmax, fstep;
    char def_text[128];
    char def_choice[64];
    int nchoices;
    char choices[8][64];
    char choice_keys[8][48];
    int fn_ref;  // RM_SET_ACTION (Lua): registry ref
    void *nfn, *nuser;  // RM_SET_ACTION (native): RmActionFn + user
    int is_native_action;
    int is_wasm_action;
    void *wfn;  // RM_SET_ACTION (wasm): callback export
} RmSettingSpec;

typedef struct RmSetting {
    int active;
    RmMod *mod;
    RmSettingSpec spec;
    int page_index;
    int group;  // settings_groups.ini index plus one, or zero for a top-level row
    int bval, bdef, bsaved;
    long ival, idef, isaved;
    double fval, fdef, fsaved;
    char sval[128], sdef[128], ssaved[128];
    int choice_index, choice_def, choice_saved;
} RmSetting;

// ---- host operations used by runtime_mod_lua.c (all return 0 ok, -1 error; message via rm_host_last_error)
int rm_host_current_phase(RmMod *mod);
int rm_host_hit_context(RmMod *mod, long long call_id, RmHitInfo *out, RmHitDetailV1 *detail);
int rm_host_call_arg(RmMod *mod, long long call_id, int idx, uint32_t *out);
int rm_host_call_set_arg(RmMod *mod, long long call_id, int idx, uint32_t value);
int rm_host_call_result(RmMod *mod, long long call_id, uint32_t *out);
int rm_host_call_result_at(RmMod *mod, long long call_id, int idx, uint32_t *out);
int rm_host_call_set_result(RmMod *mod, long long call_id, uint32_t value);
int rm_host_call_set_result_at(RmMod *mod, long long call_id, int idx, uint32_t value);
int rm_host_call_arg_vfp(RmMod *mod, long long call_id, int idx, uint32_t *out);
int rm_host_call_set_arg_vfp(RmMod *mod, long long call_id, int idx, uint32_t value);
int rm_host_call_result_vfp(RmMod *mod, long long call_id, int idx, uint32_t *out);
int rm_host_call_set_result_vfp(RmMod *mod, long long call_id, int idx, uint32_t value);
int rm_host_call_next(RmMod *mod, long long call_id);
int rm_host_call_skip(RmMod *mod, long long call_id, uint32_t value);
void rm_host_reset_settings(RmMod *mod);
int rm_host_setting_add(RmMod *mod, const RmSettingSpec *spec, int *out_slot);
int rm_host_config_get(RmMod *mod, const char *key, int *kind, int *bval, long *ival, double *fval, char *sval, size_t sval_size);
int rm_host_setting_locale(RmMod *mod, const char *id, const char *label_key, const char *help_key);
int rm_host_hook_add(RmMod *mod, const char *point, int phase, int priority, int fn_ref, int flags, int *out_handle);
int rm_host_insn_add(RmMod *mod, uint32_t addr, int phase, int priority, int fn_ref, int is_native, void *nfn, void *nuser, int is_wasm, void *wfn, int *out_handle);
int rm_host_insn_remove(RmMod *mod, int handle);
int rm_host_insn_skip(RmMod *mod, long long call_id, uint32_t next_pc);
int rm_host_ui_panel_add(RmMod *mod, const char *title, int fn_ref, int is_native, void *nfn, void *nuser, int is_wasm, void *wfn, int *out_handle);
int rm_host_ui_panel_add_ex(RmMod *mod, const char *title, int fn_ref, int is_native, void *nfn, void *nuser, int is_wasm,
                            void *wfn, int input, int has_pos, float px, float py, int has_size, float pw, float ph, int *out_handle);
int rm_host_ui_page_add(RmMod *mod, const char *title, int fn_ref, int is_native, void *nfn, void *nuser, int is_wasm, void *wfn, int *out_handle);
int rm_host_ui_panel_remove(RmMod *mod, int handle);
int rm_host_wasm_hud_add(RmMod *mod, void *wfn);
void rm_host_ui_text(const char *text);
int rm_host_ui_button(const char *label);
int rm_host_ui_checkbox(const char *label, int value);
double rm_host_ui_slider(const char *label, double value, double min, double max, double step);
int rm_host_ui_input(const char *label, char *buf, int size);
int rm_host_ui_select(const char *label, const char *options, int index);
int rm_host_ui_table(const char *label, const char *data);
unsigned char *rm_image_decode_rgba(const unsigned char *data, int len, int *w, int *h);  // malloc'd RGBA8; free() it
void rm_host_set_error(const char *fmt, ...);
// Capture set_error only around a synchronous host operation. Restore the previous sink on return.
typedef struct { char text[400]; } RmErrorCapture;
RmErrorCapture *rm_host_capture_error(RmErrorCapture *dst);
int rm_host_input_code(const char *name);
int rm_host_keybind_get(const char *row, char *out, int outsz);
int rm_host_keybind_mod(const char *row, char *out, int outsz);
int rm_host_keybind_set(const char *row, const char *text);
int rm_host_input_down(int code);
int rm_host_input_pressed(int code);
int rm_host_input_released(int code);
int rm_host_input_key_pressed(char *out, int outsz);
void rm_host_input_mouse(float *x, float *y, uint32_t *buttons, int *inside, float *dx, float *dy);
void rm_host_input_mouse_free(int v);
void rm_host_input_sticks(float *lx, float *ly, float *rx, float *ry);
int rm_host_input_touch(float *x, float *y);
int rm_host_input_mouse_free_state(void);
int rm_host_net_tcp_connect(const char *host, int port, int timeout_ms);
int rm_host_net_tcp_listen(int port, int *out_port);
int rm_host_net_accept(int handle, int timeout_ms);
int rm_host_net_send(int handle, const void *data, int len);
int rm_host_net_recv(int handle, void *buf, int max, int timeout_ms);
int rm_host_net_udp_open(int port, int *out_port);
int rm_host_net_sendto(int handle, const char *host, int port, const void *data, int len);
int rm_host_net_recvfrom(int handle, void *buf, int max, int timeout_ms, char *host, int hostsz, int *port);
void rm_host_net_close(int handle);
int rm_host_net_resolve(const char *host, char *out, int outsz);
// LDN virtual-network UDP sockets (rm.net_ldn_*; runtime_mod_net.c; ops bound from main.c). Returns handle 1..16 or 0;
// send/sendto return bytes or -1; recv returns bytes (0 = empty datagram), -1 = no data, -2 = error.
#define RM_LDN_MAX 16
typedef struct {
    char owner[sizeof(((RmMod *)0)->id)];
    int handle;
    uint16_t port;
    bool shared, have_traffic;
    RmLdnTraffic traffic;
} RmLdnBinding;
int rm_net_ldn_bindings(RmLdnBinding out[RM_LDN_MAX]);
int rm_host_net_ldn_open(RmMod *mod, int port, int *out_port);
int rm_host_net_ldn_send(RmMod *mod, int handle, const void *data, int len);
int rm_host_net_ldn_sendto(RmMod *mod, int handle, const char *ip, int port, const void *data, int len);
int rm_host_net_ldn_recv(RmMod *mod, int handle, void *buf, int max, char *ip_out, int ipsz, int *port_out);
int rm_host_net_ldn_close(RmMod *mod, int handle);
int rm_host_net_ldn_status(RmMod *mod, RmNetLdnStatusV1 *out);
bool rm_ldn_quest_state(unsigned *pending);
int rm_host_quest_party(RmMod *mod, RmQuestPartyV1 *out);
__attribute__((visibility("hidden"))) int rm_host_camera_watch(RmMod *mod);
__attribute__((visibility("hidden"))) int rm_host_camera_read(RmMod *mod, RmCameraV1 *out);
void rm_net_ldn_drop_owner(RmMod *mod);
int rm_host_save_exists(const char *rel);
int rm_host_save_tx_begin(void);
int rm_host_save_tx_write(const char *rel, const void *data, int len);
int rm_host_save_tx_delete(const char *rel);
int rm_host_save_tx_commit(void);
int rm_host_save_tx_discard(void);
int rm_host_save_tx_status(void);
int rm_host_save_tx_recover(void);
int rm_host_save_write(const char *rel, const void *data, int len);
int rm_host_save_delete(const char *rel);
int rm_host_data_exists(RmMod *mod, const char *rel);
int rm_host_data_read(RmMod *mod, const char *rel, void **out, int *out_len, int max);
int rm_host_data_write(RmMod *mod, const char *rel, const void *data, int len);
int rm_host_data_delete(RmMod *mod, const char *rel);
int rm_host_save_read(const char *rel, void **out, int *out_len, int max);
int rm_host_shared_set(RmMod *mod, const char *key, const void *data, int len);
int rm_host_shared_exists(RmMod *mod, const char *key);
int rm_host_shared_get(RmMod *mod, const char *key, void **out, int *out_len);
int rm_host_shared_delete(RmMod *mod, const char *key);
int rm_host_shared_list_count(RmMod *mod);
const char *rm_host_shared_list_at(RmMod *mod, int index);
int rm_host_romfs_list_count(const char *dir);
int rm_host_romfs_list_at(const char *dir, int index, char *out, int outsz);
int rm_host_asset_list_count(RmMod *mod, const char *dir);
int rm_host_asset_list_at(RmMod *mod, const char *dir, int index, char *out, int outsz);
int rm_host_data_list_count(RmMod *mod, const char *dir);
int rm_host_data_list_at(RmMod *mod, const char *dir, int index, char *out, int outsz);
int rm_host_romfs_exists(const char *path);
int rm_host_romfs_read(const char *path, void **out, int *out_len, int max);
int rm_host_asset_read(RmMod *mod, const char *path, void **out, int *out_len);
void rm_host_asset_free(void *p);
int rm_host_ui_texture_raw(const void *rgba, int w, int h);
int rm_host_ui_texture_file(RmMod *mod, const char *path);
void rm_host_ui_texture_destroy(int handle);
void rm_host_ui_space(float h);
void rm_host_ui_rect(float x, float y, float w, float h, uint32_t color);
void rm_host_ui_line(float x1, float y1, float x2, float y2, float thickness, uint32_t color);
void rm_host_ui_text_at(float x, float y, const char *text, uint32_t color);
void rm_host_ui_image(int handle, float w, float h);
void rm_host_ui_image_at(int handle, float x, float y, float w, float h);
void rm_host_ui_progress(float x, float y, float w, float h, float frac, uint32_t fg, uint32_t bg);
float rm_host_ui_content_w(void);
float rm_host_ui_content_h(void);
int rm_host_ui_tree(const char *label);
void rm_host_ui_tree_end(void);
int rm_host_hook_add_addr(RmMod *mod, uint32_t addr, int phase, int priority, int fn_ref, int flags, int *out_handle);
uint32_t rm_host_style_query(uint32_t actor);
int rm_host_style_filter(RmMod *mod, int handle, uint32_t style_id, uint32_t actor_arg);
int rm_host_hook_remove(RmMod *mod, int handle);
uint32_t rm_host_game_base(void);
uint32_t rm_host_point_addr(const char *name);
int rm_host_guest_call(RmMod *mod, uint32_t addr, const uint32_t *args, int nargs, uint32_t *out);
// Raw full-frame guest call (rm_native_guest_call_raw_v1 / rm.guest_call_raw / rm_call_point_raw).
int rm_host_guest_call_raw(RmMod *mod, const RmGuestCallRawV1 *in, RmGuestResultRawV1 *out);
// Call a game function from a game-thread hook/event. original != 0 bypasses all hooks at the entry (replay path).
int rm_host_guest_call_original(RmMod *mod, uint32_t addr, const uint32_t *args, int nargs, uint32_t *out);
int rm_host_call_point(RmMod *mod, const char *name, const uint32_t *args, int nargs, int original, uint32_t *out);
int rm_host_guest_call_fp(RmMod *mod, uint32_t addr, const uint32_t *ints, int nints,
                          const float *floats, int nfloats, const double *doubles, int ndoubles,
                          uint32_t *out_r0, float *out_f0, double *out_d0);
uint32_t rm_host_guest_alloc(RmMod *mod, uint32_t size);
// Cross-mod content ID claims; released on mod rollback/shutdown. U28a: host-side IDs are u32 for the 8 catalog-only
// kinds (item/equipment/trait/monster/quest/map/recipe 0x100..0xffffffff, custom 1..0xffffffff); guest-bound kinds
// (weapon_piece/style_id/model_id/weapon_type) keep their u16 ranges and reject >0xffff. U29: icon_slot is u16
// 128..65535 (capability 0x0004; the GU icon chain is u16; native slots 0..127 and WPN9 register_icon(u8) unchanged).
int rm_host_content_claim(RmMod *mod, const char *kind, uint32_t id);
int rm_host_content_alloc(RmMod *mod, const char *kind, uint32_t first, uint32_t last, uint32_t *out);
void rm_host_claims_release(RmMod *mod);
int rm_host_register_controller(RmMod *mod, const RmControllerV1 *spec);
void rm_controller_error(RmMod *mod, const char *reason);
typedef int (*RmMonsterOpFn)(void *, RmMonsterOpV1 *, const char *, uint32_t);
int rm_monster_hook_scoped(uint32_t owner, RmMonsterHookV1 *event, RmMonsterOpFn call, void *ctx);
int rm_monster_hook(uint32_t owner, RmMonsterHookV1 *event);
int rm_script_monster_op(const RmMod *m, RmMonsterOpV1 *op, const char *json, uint32_t len);
int rm_host_register_think(RmMod *mod, const char *json, size_t len);
int rm_host_register_content(RmMod *mod, const char *json, size_t len);
#define RM_STYLE_MAX (1u << 20)
int rm_host_register_style_module(RmMod *mod, const char *json, size_t len, const void *image, size_t bytes);
const void *rm_style_batch(uint32_t *bytes);
void rm_host_content_error(const char *reason, size_t len);
void rm_host_content_note(uint32_t kind, uint32_t id, const char *bank, size_t len);
int rm_host_content_meta_set(RmMod *mod, const char *kind, uint32_t id, const char *json);
const char *rm_host_content_meta_get(const char *kind, uint32_t id, const char **owner);
int rm_host_content_meta_count(const char *kind);
int rm_host_content_meta_at(const char *kind, int index, uint32_t *id, const char **owner, const char **json);
int rm_host_content_claim_auto(RmMod *mod, const char *kind, uint32_t *out);
int rm_host_instance_create(RmMod *mod, const char *kind, uint32_t content_id, uint32_t level, const char *json, uint32_t *out_id);
int rm_host_instance_get(uint32_t id, const char **kind, uint32_t *content_id, uint32_t *level, const char **owner, const char **json);
int rm_host_instance_count(const char *kind);
int rm_host_instance_at(int index, const char *kind, uint32_t *id, const char **out_kind, uint32_t *content_id, uint32_t *level, const char **owner, const char **json);
int rm_host_instance_update(RmMod *mod, uint32_t id, uint32_t level, const char *json);
int rm_host_instance_delete(RmMod *mod, uint32_t id);
void rm_host_instances_release(RmMod *mod);
int rm_host_guest_free(RmMod *mod, uint32_t addr);
int rm_host_guest_exec(RmMod *mod, uint32_t addr, const uint32_t *args, int nargs, uint32_t *out);
int rm_host_wasm_hook_add(RmMod *mod, const char *point, int phase, int priority, void *wfn, int flags, int *out_handle);
int rm_host_wasm_hook_add_addr(RmMod *mod, uint32_t addr, int phase, int priority, void *wfn, int flags, int *out_handle);
int rm_host_wasm_event_add(RmMod *mod, const char *name, int priority, void *wfn, int *out_handle);
int rm_host_wasm_call_arg(RmMod *mod, long long call_id, int idx, uint32_t *out);
int rm_host_wasm_call_set_arg(RmMod *mod, long long call_id, int idx, uint32_t value);
int rm_host_wasm_call_result(RmMod *mod, long long call_id, uint32_t *out);
int rm_host_wasm_call_set_result(RmMod *mod, long long call_id, uint32_t value);
int rm_host_wasm_call_result_at(RmMod *mod, long long call_id, int idx, uint32_t *out);
int rm_host_wasm_call_set_result_at(RmMod *mod, long long call_id, int idx, uint32_t value);
int rm_host_wasm_call_arg_vfp(RmMod *mod, long long call_id, int idx, uint32_t *out);
int rm_host_wasm_call_set_arg_vfp(RmMod *mod, long long call_id, int idx, uint32_t value);
int rm_host_wasm_call_result_vfp(RmMod *mod, long long call_id, int idx, uint32_t *out);
int rm_host_wasm_call_set_result_vfp(RmMod *mod, long long call_id, int idx, uint32_t value);
int rm_host_wasm_call_next(RmMod *mod, long long call_id);
int rm_host_wasm_call_skip(RmMod *mod, long long call_id, uint32_t value);
int rm_host_guest_scan(RmMod *mod, const void *pat, int plen, uint32_t start, uint32_t size, uint32_t *out, int max);
int rm_host_event_add(RmMod *mod, const char *name, int priority, int fn_ref, int *out_handle);
int rm_host_event_remove(RmMod *mod, int handle);
int rm_host_mod_loaded(RmMod *mod, const char *id);
const char *rm_host_mod_version(RmMod *mod, const char *id);
int rm_host_guest_read32(RmMod *mod, uint32_t addr, uint32_t *out);
int rm_host_guest_write32(RmMod *mod, uint32_t addr, uint32_t value);
int rm_host_guest_read_bytes(RmMod *mod, uint32_t addr, void *out, int len);
int rm_host_guest_write_bytes(RmMod *mod, uint32_t addr, const void *data, int len);
int rm_host_patch_add(RmMod *mod, uint32_t addr, const void *bytes, int len, const char *label, int *out_handle);
int rm_host_patch_remove(RmMod *mod, int handle);
void rm_host_log(RmMod *mod, int level, const char *msg);
void rm_host_notify(RmMod *mod, const char *title, const char *text);
const char *rm_host_last_error(void);

#endif
