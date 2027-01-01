// Guest-side ABI for Runtime Mods WASM modules (Phase 2 MVP; clang --target=wasm32 freestanding).
// Import module "rm"; callback exports are looked up by name:
//   rmod_init() -> i32 (0 ok; non-zero = load error)
//   hook callbacks: fn(i32 call_id)   (use rm_call_* inside)
//   event callbacks: fn(i32 kind)     (1 = host.frame, 2 = host.settings_save, 3 = game.update, 4 = game.hit,
//                                     5 = game.monster.apply, 6 = game.monster.aggro, 7 = game.reaction.rank,
//                                     8 = game.net.action, 9 = game.equip.lookup, 10 = game.hit.damage,
//                                     11 = game.equip.icon_rect, 12 = game.equip.icon_set,
//                                     13 = game.hit.settle, 14 = game.model.draw)
// Strings are (ptr, len) pairs into the module's linear memory (read-only, copied by the host).
// Optional Effekseer playback uses guest exports only; see rmod_wasm_effects.h.
#ifndef RMOD_WASM_H
#define RMOD_WASM_H
#define RM_IMPORT(name) __attribute__((import_module("rm"), import_name(name)))
#define RM_EXPORT(name) __attribute__((export_name(name)))
// Freestanding libc bits Clang may emit for large zeroing/copies in -nostdlib WASM mods (e.g. memset on Ubuntu's
// Clang 18; weak so a module or vendor libc may provide its own). Volatile loops keep Clang from turning them back
// into calls to themselves.
#if defined(__wasm__) && !defined(RMOD_WASM_NO_LIBC)
__attribute__((weak)) void *memset(void *d, int c, unsigned long n) {
    volatile unsigned char *p = (volatile unsigned char *)d;
    while (n--) *p++ = (unsigned char)c;
    return d;
}
__attribute__((weak)) void *memcpy(void *d, const void *s, unsigned long n) {
    volatile unsigned char *p = (volatile unsigned char *)d;
    const volatile unsigned char *q = (const volatile unsigned char *)s;
    while (n--) *p++ = *q++;
    return d;
}
__attribute__((weak)) void *memmove(void *d, const void *s, unsigned long n) {
    volatile unsigned char *p = (volatile unsigned char *)d;
    const volatile unsigned char *q = (const volatile unsigned char *)s;
    if (p < q) while (n--) *p++ = *q++;
    else { p += n; q += n; while (n--) *--p = *--q; }
    return d;
}
#endif

RM_IMPORT("rm_log") extern void rm_log(int level, const char *msg, int len);
// Last synchronous registration in this callback/init. Returns bytes excluding NUL
// (0 if clear). Use (0, 0) to query. Invalid/short buffer: -1, no partial copy.
RM_IMPORT("rm_registration_error_v1") extern int rm_registration_error_v1(char *out, int capacity);
RM_IMPORT("rm_notify") extern void rm_notify(const char *title, int tlen, const char *text, int xlen);
RM_IMPORT("rm_setting_bool") extern int rm_setting_bool(const char *id, int il, const char *page, int pl, const char *key, int kl,
                                                        const char *label, int ll, const char *help, int hl, int def);
RM_IMPORT("rm_setting_int") extern int rm_setting_int(const char *id, int il, const char *page, int pl, const char *key, int kl,
                                                      const char *label, int ll, const char *help, int hl, int def);
RM_IMPORT("rm_setting_text") extern int rm_setting_text(const char *id, int il, const char *page, int pl, const char *key, int kl,
                                                         const char *label, int ll, const char *help, int hl, const char *def, int dl);
RM_IMPORT("rm_setting_float") extern int rm_setting_float(const char *id, int il, const char *page, int pl, const char *key, int kl,
                                                          const char *label, int ll, const char *help, int hl,
                                                          double def, double min, double max, double step);
RM_IMPORT("rm_setting_choice") extern int rm_setting_choice(const char *id, int il, const char *page, int pl, const char *key, int kl,
                                                            const char *label, int ll, const char *help, int hl,
                                                            const char *choices, int cl, int def_index);
RM_IMPORT("rm_setting_action") extern int rm_setting_action(const char *id, int il, const char *page, int pl,
                                                             const char *label, int ll, const char *help, int hl,
                                                             const char *fn, int fl);
RM_IMPORT("rm_setting_locale") extern int rm_setting_locale(const char *id, int il, const char *label_key, int lk,
                                                             const char *help_key, int hk);
RM_IMPORT("rm_config_get_bool") extern int rm_config_get_bool(const char *key, int kl);
RM_IMPORT("rm_config_get_int") extern int rm_config_get_int(const char *key, int kl);
RM_IMPORT("rm_config_get_text") extern int rm_config_get_text(const char *key, int kl, char *out, int out_len);
RM_IMPORT("rm_config_get_float") extern double rm_config_get_float(const char *key, int kl);
RM_IMPORT("rm_hook_add") extern int rm_hook_add(const char *point, int pl, int phase, int priority, const char *fn, int fl, int flags);
RM_IMPORT("rm_hook_add_addr") extern int rm_hook_add_addr(int addr, int phase, int priority, const char *fn, int fl, int flags);
// Guest hunter actor -> controlled custom style id, or 0. Filter once during init using entry register 0..3 (0 = success, -1 = error).
RM_IMPORT("rm_style_query_v1") extern int rm_style_query_v1(unsigned actor);
RM_IMPORT("rm_style_filter_v1") extern int rm_style_filter_v1(int handle, unsigned style_id, unsigned actor_arg);
RM_IMPORT("rm_hook_remove") extern int rm_hook_remove(int handle);
RM_IMPORT("rm_insn_add") extern int rm_insn_add(int addr, int phase, int priority, const char *fn, int fl);
RM_IMPORT("rm_insn_remove") extern int rm_insn_remove(int handle);
RM_IMPORT("rm_insn_skip") extern int rm_insn_skip(int call, int next_pc);
RM_IMPORT("rm_ui_panel") extern int rm_ui_panel(const char *title, int tl, const char *fn, int fl);
RM_IMPORT("rm_ui_page") extern int rm_ui_page(const char *title, int tl, const char *fn, int fl);
// One optional init-time controller per mod. 0 = queued, -1 = rejected.
// Flags 1: void rmod_update_v1(float), 2: void rmod_hud_v1(float,float,int),
// 4: int rmod_monster_hook_v1(RmMonsterHookV1 *). Supply a static exchange for flag 4 only.
struct RmMonsterHookV1;
struct RmMonsterOpV1;
RM_IMPORT("rm_monster_op_v1") extern int rm_monster_op_v1(struct RmMonsterOpV1 *op, const char *json, unsigned len);
RM_IMPORT("rm_register_controller_v1") extern int rm_register_controller_v1(unsigned flags, struct RmMonsterHookV1 *exchange);
// Startup only, copied UTF-8 JSON (1..1048576 bytes total, no NUL). One batch, eight with a controller.
RM_IMPORT("rm_register_content") extern int rm_register_content(const char *json, int len);
// Trusted RMS1 controller, supplied as bytes alongside a style manifest during init only.
RM_IMPORT("rm_register_style_module_v1") extern int rm_register_style_module_v1(const char *json, int len, const void *image, int bytes);
RM_IMPORT("rm_forge_content") extern int rm_forge_content(const char *json, int len);
// Optional value APIs. Add -Iruntime and include mod_native_content.h (monster/catalog),
// mod_native_pcm.h (audio) and mod_native.h (scene). No native library or SDK service required.
struct RmMonsterExchangeV2;
struct RmMonsterObservationV1;
struct RmMonsterWorldV1;
struct RmMonsterActionV1;
struct RmMonsterActionStateV1;
struct RmMonsterPoseV1;
struct RmMonsterCombatV1;
struct RmMonsterTraceV1;
struct RmMonsterTraceResultV1;
struct RmMonsterSpatialV1;
struct RmGuestArenaStats; // mod_native_resources.h
struct RmCatalogV1;
struct RmPcmV1;
struct RmSceneVertexV1;
// Use a static exchange buffer, and export uint32_t rmod_monster_think_v2(RmMonsterExchangeV2 *).
RM_IMPORT("rm_register_monsters_v2") extern int rm_register_monsters_v2(const char *json, int len, struct RmMonsterExchangeV2 *exchange);
// Optional during rmod_monster_think_v2, with controller.observations. Include mod_native_monster.h.
// Initialize out->size/version for the snapshot. Both copy operations return 0 on success, -1 without
// writing on failure. The helpers use the original frame, even if the module edits its own copy.
RM_IMPORT("rm_monster_observation_v1") extern int rm_monster_observation_v1(struct RmMonsterObservationV1 *out);
// Optional during V2 think with controller.actions. See mod_native_monster.h.
// World output is a separate size/version=1 buffer, not an extension of the exchange.
RM_IMPORT("rm_monster_world_v1") extern int rm_monster_world_v1(struct RmMonsterWorldV1 *out);
RM_IMPORT("rm_monster_action_v1") extern int rm_monster_action_v1(const struct RmMonsterActionV1 *cmd);
RM_IMPORT("rm_monster_action_state_v1") extern int rm_monster_action_state_v1(unsigned slot, struct RmMonsterActionStateV1 *out);
RM_IMPORT("rm_monster_pose_v1") extern int rm_monster_pose_v1(struct RmMonsterPoseV1 *out);
RM_IMPORT("rm_monster_combat_v1") extern int rm_monster_combat_v1(struct RmMonsterCombatV1 *out);
RM_IMPORT("rm_monster_trace_v1") extern int rm_monster_trace_v1(const struct RmMonsterTraceV1 *query,
                                                              struct RmMonsterTraceResultV1 *out);
RM_IMPORT("rm_monster_cue_v1") extern int rm_monster_cue_v1(float at, float tail);
RM_IMPORT("rm_monster_spatial_v1") extern int rm_monster_spatial_v1(const float source[3], float ear_height,
                                                                   struct RmMonsterSpatialV1 *out);
RM_IMPORT("rm_guest_arena_stats") extern int rm_guest_arena_stats(struct RmGuestArenaStats *out);
RM_IMPORT("rm_catalog_v1") extern int rm_catalog_v1(struct RmCatalogV1 *row);
RM_IMPORT("rm_pcm_v1") extern int rm_pcm_v1(const struct RmPcmV1 *cmd);
RM_IMPORT("rm_scene_atlas_v1") extern int rm_scene_atlas_v1(int width, int height, const void *rgba, int bytes);
RM_IMPORT("rm_scene_submit_v1") extern int rm_scene_submit_v1(int flags, const struct RmSceneVertexV1 *vertices, int count, float depth_span);
// Triangle list, zero-based u16 indices. INDEXED is implicit. The host copies both buffers
// on success (0). On error (-1) no draw is published. Requires a host providing this import.
RM_IMPORT("rm_scene_submit_indexed_v1") extern int rm_scene_submit_indexed_v1(
    int flags, const struct RmSceneVertexV1 *vertices, int count, const unsigned short *indices, int index_count, float depth_span);
RM_IMPORT("rm_ui_panel_focus") extern int rm_ui_panel_focus(int handle, int focus);
RM_IMPORT("rm_config_get_choice") extern int rm_config_get_choice(const char *key, int kl, char *out, int out_len);
RM_IMPORT("rm_api_version") extern int rm_api_version(void);
RM_IMPORT("rm_shared_list_count") extern int rm_shared_list_count(void);
RM_IMPORT("rm_shared_list_at") extern int rm_shared_list_at(int index, char *out, int cap);
// P5 M3: host-mediated shared state (runtime_mods/shared/<key>; same as Lua rm.shared_*).
// rm_shared_get copies the value into out (max bytes) and returns its length, or -1 if missing/too large.
RM_IMPORT("rm_shared_set") extern int rm_shared_set(const char *key, int kl, const void *data, int dl);
RM_IMPORT("rm_shared_get") extern int rm_shared_get(const char *key, int kl, void *out, int max);
RM_IMPORT("rm_shared_delete") extern int rm_shared_delete(const char *key, int kl);
RM_IMPORT("rm_shared_exists") extern int rm_shared_exists(const char *key, int kl);
RM_IMPORT("rm_save_tx_begin") extern int rm_save_tx_begin(void);
RM_IMPORT("rm_save_tx_write") extern int rm_save_tx_write(const char *path, int pl, const void *data, int len);
RM_IMPORT("rm_save_tx_delete") extern int rm_save_tx_delete(const char *path, int pl);
RM_IMPORT("rm_save_tx_commit") extern int rm_save_tx_commit(void);
RM_IMPORT("rm_save_tx_discard") extern int rm_save_tx_discard(void);
RM_IMPORT("rm_save_tx_status") extern int rm_save_tx_status(void);
RM_IMPORT("rm_save_tx_recover") extern int rm_save_tx_recover(void);
RM_IMPORT("rm_ui_panel_ex") extern int rm_ui_panel_ex(const char *title, int tl, const char *fn, int fl, int input, int has_pos,
                                                       double x, double y, int has_size, double w, double h);
RM_IMPORT("rm_input_down") extern int rm_input_down(int code);
RM_IMPORT("rm_input_pressed") extern int rm_input_pressed(int code);
RM_IMPORT("rm_input_released") extern int rm_input_released(int code);
RM_IMPORT("rm_input_key_pressed") extern int rm_input_key_pressed(char *out, int outsz);
RM_IMPORT("rm_input_mouse") extern void rm_input_mouse(double *x, double *y, unsigned int *buttons, int *inside, double *dx, double *dy);
RM_IMPORT("rm_input_mouse_free") extern void rm_input_mouse_free(int free_mouse);
RM_IMPORT("rm_input_sticks") extern void rm_input_sticks(double *lx, double *ly, double *rx, double *ry);
RM_IMPORT("rm_input_touch") extern int rm_input_touch(double *x, double *y);
RM_IMPORT("rm_keybind_rows_count") extern int rm_keybind_rows_count(void);
RM_IMPORT("rm_keybind_row") extern int rm_keybind_row(int index, char *out, int outsz);
RM_IMPORT("rm_keybind_get") extern int rm_keybind_get(const char *row, int rl, char *out, int outsz);
RM_IMPORT("rm_keybind_mod") extern int rm_keybind_mod(const char *row, int rl, char *out, int outsz);
RM_IMPORT("rm_keybind_set") extern int rm_keybind_set(const char *row, int rl, const char *keys, int kl);
RM_IMPORT("rm_net_tcp_connect") extern int rm_net_tcp_connect(const char *host, int hl, int port, int timeout_ms);
RM_IMPORT("rm_net_tcp_listen") extern int rm_net_tcp_listen(int port, int *out_port);
RM_IMPORT("rm_net_accept") extern int rm_net_accept(int handle, int timeout_ms);
RM_IMPORT("rm_net_send") extern int rm_net_send(int handle, const void *data, int len);
RM_IMPORT("rm_net_recv") extern int rm_net_recv(int handle, void *buf, int max, int timeout_ms);
RM_IMPORT("rm_net_udp_open") extern int rm_net_udp_open(int port, int *out_port);
RM_IMPORT("rm_net_sendto") extern int rm_net_sendto(int handle, const char *host, int hl, int port, const void *data, int len);
RM_IMPORT("rm_net_recvfrom") extern int rm_net_recvfrom(int handle, void *buf, int max, int timeout_ms, char *host, int hostsz, int *port);
RM_IMPORT("rm_net_close") extern void rm_net_close(int handle);
RM_IMPORT("rm_net_resolve") extern int rm_net_resolve(const char *host, int hl, char *out, int outsz);
// LDN virtual-network UDP sockets (rm.net_ldn_*; vsock/LDN, not host OS sockets). open returns handle 1..16 or -1;
// send/sendto return bytes or negative; recv returns bytes (0 = empty datagram), -1 = none queued, -2 = error.
RM_IMPORT("rm_net_ldn_open") extern int rm_net_ldn_open(int port);
// As above, writing the bound port on success. Pass port 0 for an ephemeral port.
RM_IMPORT("rm_net_ldn_open_bound") extern int rm_net_ldn_open_bound(int port, int *out_port);
RM_IMPORT("rm_net_ldn_send") extern int rm_net_ldn_send(int handle, const void *data, int len);
RM_IMPORT("rm_net_ldn_sendto") extern int rm_net_ldn_sendto(int handle, const char *ip, int iplen, int port, const void *data, int len);
RM_IMPORT("rm_net_ldn_recv") extern int rm_net_ldn_recv(int handle, void *buf, int max);
// Same results as recv. For n >= 0 also writes the virtual IPv4 string (including NUL) and source port.
// Pass three separate writable buffers: max = 1..65535, ipsz >= 16, and an int. Bad outputs do not consume a packet.
RM_IMPORT("rm_net_ldn_recvfrom") extern int rm_net_ldn_recvfrom(int handle, void *buf, int max, char *from_ip, int ipsz, int *from_port);
RM_IMPORT("rm_net_ldn_close") extern int rm_net_ldn_close(int handle);
// Include mod_ldn_status.h. Set out->size = sizeof *out. No socket required.
// 0 on success (including offline), -1 on error (unchanged output).
struct RmNetLdnStatusV1;
RM_IMPORT("rm_net_ldn_status_v1") extern int rm_net_ldn_status_v1(struct RmNetLdnStatusV1 *out);
// Include mod_quest_party.h. On the game thread: 0 snapshot, 1 unavailable,
// -1 invalid caller/buffer. Only success writes the aligned, size-tagged output.
struct RmQuestPartyV1;
RM_IMPORT("rm_quest_party_v1") extern int rm_quest_party_v1(struct RmQuestPartyV1 *out);
// Proxy model/resource API (rm.proxy_* in Lua / rm_native_proxy_v1 in native). create takes a resource name and an
// optional packed dependency blob: repeated <u32 LE type><u8 name_len><name bytes> (up to 4 entries). Returns handle
// 1..8 or -1; ready: 1 ready / 0 pending / -1 failed; model: guest model address (0 if bad); draw uses the ctx from a
// game.actor.draw / game.model.draw_model hook and optional 3-word masks; destroy: 0 or -1 (best effort).
RM_IMPORT("rm_proxy_create") extern int rm_proxy_create(const char *name, int name_len, unsigned type, const unsigned char *deps, int deps_len);
RM_IMPORT("rm_proxy_ready") extern int rm_proxy_ready(int handle);
RM_IMPORT("rm_proxy_model") extern unsigned rm_proxy_model(int handle);
RM_IMPORT("rm_proxy_draw") extern int rm_proxy_draw(int handle, unsigned ctx, const unsigned *masks);
RM_IMPORT("rm_proxy_destroy") extern int rm_proxy_destroy(int handle);
// Call a game function/named point from a hook/host.frame (game thread). `original` != 0 bypasses hooks at the entry
// (replay path; no re-entry into the mod's own AROUND hook). args: up to 8 u32 (NULL if none); out: optional r0.
// Returns 0 on success, -1 on error (unknown point, no game-thread CPU, >8 args).
RM_IMPORT("rm_call_point") extern int rm_call_point(const char *name, int name_len, const unsigned *args, int argc, int original, unsigned *out);
// Script shader overrides/patches (see Lua rm.shader_override / rm.shader_patch / rm.shader_clear). stage 0/1/5
// (vertex/fragment/compute); code = guest shader code address (from MHGU_SAVE_GLSL dumps: build/glsl/<code>_fs.glsl etc);
// code 0 = every shader of that stage. override: full Vulkan GLSL replacement (must keep bindings/varyings). patch:
// replace old_text (1..65536 bytes) with new_text (0..65536; all != 0 replaces every occurrence). Returns handle >= 1 or -1.
RM_IMPORT("rm_shader_override") extern int rm_shader_override(int stage, unsigned code, const char *source, int source_len);
RM_IMPORT("rm_shader_patch") extern int rm_shader_patch(int stage, unsigned code, const char *old_text, int old_len, const char *new_text, int new_len, int all);
RM_IMPORT("rm_shader_clear") extern int rm_shader_clear(int handle);
// Virtual on-screen buttons (touch/mouse; see Lua rm.touch_button_* and native v2). x,y window fractions; size is
// diameter/height; visible = host draws; hit = takes touches (independent: visible=0,hit=1 = invisible hit area);
// buttons = "A", "X+A", ... ("" = none). add returns handle >=1 or -1; set replaces all fields (label required).
// state returns -1 or flags: bit0 down, bit1 pressed, bit2 released, bit3 canceled, bit4 visible, bit5 hit, bit6 inside
// (edges cleared by the call). state2(handle, geo, pointers): geo[0..5]=x,y,start_x,start_y,dx,dy (double, window fractions
// / height units); pointers = unsigned captured-pointer count; returns flags or -1 (clears edges; use state or state2).
// Raw touch stream: rm_touch_points(out,max) rows of 8 doubles (id,source,x,y,start_x,start_y,dx,dy; source 0 touch /
// 1 mouse); rm_touch_events(out,max) rows of 9 doubles (id,source,phase,x,y,start_x,start_y,dx,dy; phase 0..3). Return count/-1.
RM_IMPORT("rm_touch_button_add") extern int rm_touch_button_add(const char *label, int label_len, const char *buttons, int buttons_len, double x, double y, double size, double opacity, int visible, int hit);
RM_IMPORT("rm_touch_button_set") extern int rm_touch_button_set(int handle, const char *label, int label_len, const char *buttons, int buttons_len, double x, double y, double size, double opacity, int visible, int hit);
RM_IMPORT("rm_touch_button_remove") extern int rm_touch_button_remove(int handle);
RM_IMPORT("rm_touch_button_state") extern int rm_touch_button_state(int handle);
RM_IMPORT("rm_touch_button_state2") extern int rm_touch_button_state2(int handle, double *geo, unsigned *pointers);
RM_IMPORT("rm_touch_points") extern int rm_touch_points(double *out, int max);
RM_IMPORT("rm_touch_events") extern int rm_touch_events(double *out, int max);
RM_IMPORT("rm_ui_panel_remove") extern int rm_ui_panel_remove(int handle);
// Transparent, non-interactive foreground. Export void draw(float width, float height, int menu_open).
// rm_hud_add returns a positive panel handle (remove with rm_ui_panel_remove) or -1.
// Within draw only: screen pixels, corner coordinates, normalized atlas UVs, 0xRRGGBBAA.
// Draw/measure return 0 on submission or -1 on invalid input / unavailable operation.
// Text is 1..400 UTF-8 bytes without NUL. Font size is in pixels, > 0 and <= 512.
RM_IMPORT("rm_hud_add") extern int rm_hud_add(const char *fn, int fl);
RM_IMPORT("rm_hud_image") extern int rm_hud_image(int texture, float x, float y, float x2, float y2,
                                                   float u, float v, float u2, float v2, unsigned int color);
RM_IMPORT("rm_hud_rect") extern int rm_hud_rect(float x, float y, float x2, float y2, unsigned int color, float rounding);
RM_IMPORT("rm_hud_circle") extern int rm_hud_circle(float x, float y, float radius, unsigned int color);
RM_IMPORT("rm_hud_triangle") extern int rm_hud_triangle(float x, float y, float x2, float y2, float x3, float y3, unsigned int color);
RM_IMPORT("rm_hud_text") extern int rm_hud_text(float x, float y, float pixels, unsigned int color, const char *text, int tl);
RM_IMPORT("rm_hud_measure") extern int rm_hud_measure(float pixels, const char *text, int tl, float *width, float *height);
RM_IMPORT("rm_ui_text") extern void rm_ui_text(const char *text, int tl);
RM_IMPORT("rm_ui_button") extern int rm_ui_button(const char *label, int ll);
RM_IMPORT("rm_ui_checkbox") extern int rm_ui_checkbox(const char *label, int ll, int value);
RM_IMPORT("rm_ui_slider") extern double rm_ui_slider(const char *label, int ll, double value, double min, double max, double step);
RM_IMPORT("rm_ui_input") extern int rm_ui_input(const char *label, int ll, char *buf, int bl);
RM_IMPORT("rm_ui_select") extern int rm_ui_select(const char *label, int ll, const char *options, int ol, int index);
RM_IMPORT("rm_ui_table") extern int rm_ui_table(const char *label, int ll, const char *data, int dl);  // "H1|H2\nC1|C2"; clicked row or -1
RM_IMPORT("rm_ui_tree") extern int rm_ui_tree(const char *label, int ll);
RM_IMPORT("rm_ui_tree_end") extern void rm_ui_tree_end(void);
RM_IMPORT("rm_romfs_list_count") extern int rm_romfs_list_count(const char *dir, int dl);
RM_IMPORT("rm_romfs_list_at") extern int rm_romfs_list_at(const char *dir, int dl, int index, char *out, int outsz);
RM_IMPORT("rm_asset_list_count") extern int rm_asset_list_count(const char *dir, int dl);
RM_IMPORT("rm_asset_list_at") extern int rm_asset_list_at(const char *dir, int dl, int index, char *out, int outsz);
RM_IMPORT("rm_data_list_count") extern int rm_data_list_count(const char *dir, int dl);
RM_IMPORT("rm_data_list_at") extern int rm_data_list_at(const char *dir, int dl, int index, char *out, int outsz);
RM_IMPORT("rm_save_exists") extern int rm_save_exists(const char *path, int pl);
RM_IMPORT("rm_save_read") extern int rm_save_read(const char *path, int pl, void *buf, int max);
RM_IMPORT("rm_save_write") extern int rm_save_write(const char *path, int pl, const void *data, int len);
RM_IMPORT("rm_save_delete") extern int rm_save_delete(const char *path, int pl);
RM_IMPORT("rm_data_exists") extern int rm_data_exists(const char *path, int pl);
RM_IMPORT("rm_data_read") extern int rm_data_read(const char *path, int pl, void *buf, int max);
RM_IMPORT("rm_data_write") extern int rm_data_write(const char *path, int pl, const void *data, int len);
RM_IMPORT("rm_data_delete") extern int rm_data_delete(const char *path, int pl);
RM_IMPORT("rm_romfs_exists") extern int rm_romfs_exists(const char *path, int pl);
RM_IMPORT("rm_romfs_size") extern int rm_romfs_size(const char *path, int pl);
RM_IMPORT("rm_romfs_read") extern int rm_romfs_read(const char *path, int pl, void *buf, int max);
RM_IMPORT("rm_asset_size") extern int rm_asset_size(const char *path, int pl);
RM_IMPORT("rm_asset_read") extern int rm_asset_read(const char *path, int pl, void *buf, int max);
RM_IMPORT("rm_ui_texture_file") extern int rm_ui_texture_file(const char *path, int pl);
RM_IMPORT("rm_ui_texture_raw") extern int rm_ui_texture_raw(const void *rgba, int len, int w, int h);
RM_IMPORT("rm_ui_texture_destroy") extern void rm_ui_texture_destroy(int handle);
// Custom fonts for this mod's rm_ui_* custom UI (panels/pages/HUD): load a font asset from assets/, the bundled host
// fonts ("jetbrains" | "cjk" | "emoji"), or raw font bytes; use(handle) selects it for this mod's UI (0 = host font).
RM_IMPORT("rm_ui_font") extern int rm_ui_font(const char *path, int pl, double size);
RM_IMPORT("rm_ui_font_builtin") extern int rm_ui_font_builtin(const char *name, int nl, double size);
RM_IMPORT("rm_ui_font_memory") extern int rm_ui_font_memory(const void *data, int len, double size);
RM_IMPORT("rm_ui_font_use") extern int rm_ui_font_use(int handle);
RM_IMPORT("rm_ui_space") extern void rm_ui_space(double h);
RM_IMPORT("rm_ui_rect") extern void rm_ui_rect(double x, double y, double w, double h, unsigned int color);
RM_IMPORT("rm_ui_line") extern void rm_ui_line(double x1, double y1, double x2, double y2, double thickness, unsigned int color);
RM_IMPORT("rm_ui_text_at") extern void rm_ui_text_at(double x, double y, const char *text, int tl, unsigned int color);
RM_IMPORT("rm_ui_image") extern void rm_ui_image(int handle, double w, double h);
RM_IMPORT("rm_ui_image_at") extern void rm_ui_image_at(int handle, double x, double y, double w, double h);
RM_IMPORT("rm_ui_progress") extern void rm_ui_progress(double x, double y, double w, double h, double frac, unsigned int fg, unsigned int bg);
RM_IMPORT("rm_ui_content_w") extern double rm_ui_content_w(void);
RM_IMPORT("rm_ui_content_h") extern double rm_ui_content_h(void);
RM_IMPORT("rm_event_add") extern int rm_event_add(const char *name, int nl, int priority, const char *fn, int fl);
RM_IMPORT("rm_event_remove") extern int rm_event_remove(int handle);
RM_IMPORT("rm_guest_read_bytes") extern int rm_guest_read_bytes(int addr, void *out, int len);
RM_IMPORT("rm_guest_write_bytes") extern int rm_guest_write_bytes(int addr, const void *data, int len);
RM_IMPORT("rm_patch_add") extern int rm_patch_add(int addr, const void *bytes, int len, const char *label, int ll);
RM_IMPORT("rm_patch_remove") extern int rm_patch_remove(int handle);
RM_IMPORT("rm_call_arg") extern int rm_call_arg(int call_id, int index);
RM_IMPORT("rm_call_set_arg") extern int rm_call_set_arg(int call_id, int index, int value);
RM_IMPORT("rm_call_result") extern int rm_call_result(int call_id);
RM_IMPORT("rm_call_set_result") extern int rm_call_set_result(int call_id, int value);
// Extended hook call frame (optional host capability; all return -1 on error / invalid index):
// index 0..3 = r0-r3; call_arg/call_set_arg also accept entry stack words 4..4099 (mapped-checked).
// result r0..r3 (call_result_r / call_set_result_r; index 0..3). VFP/SIMD raw words 0..63 (s0-s63 / d0-d31 / q0-q15;
// little-endian words): call_arg_vfp/call_set_arg_vfp (BEFORE/AROUND before call_next/REPLACE) and
// call_result_vfp/call_set_result_vfp (AFTER/AROUND after call_next/REPLACE; write before next to supply a result).
// A host without these imports makes the module fail to load.
RM_IMPORT("rm_call_result_r") extern int rm_call_result_r(int call_id, int index);
RM_IMPORT("rm_call_set_result_r") extern int rm_call_set_result_r(int call_id, int index, int value);
RM_IMPORT("rm_call_arg_vfp") extern int rm_call_arg_vfp(int call_id, int index);
RM_IMPORT("rm_call_set_arg_vfp") extern int rm_call_set_arg_vfp(int call_id, int index, int value);
RM_IMPORT("rm_call_result_vfp") extern int rm_call_result_vfp(int call_id, int index);
RM_IMPORT("rm_call_set_result_vfp") extern int rm_call_set_result_vfp(int call_id, int index, int value);
RM_IMPORT("rm_call_next") extern int rm_call_next(int call_id);
RM_IMPORT("rm_call_skip") extern int rm_call_skip(int call_id, int value);
RM_IMPORT("rm_guest_call") extern int rm_guest_call(int addr, int a0, int a1, int a2, int a3);
RM_IMPORT("rm_guest_call8") extern int rm_guest_call8(int addr, int a0, int a1, int a2, int a3, int a4, int a5, int a6, int a7);
// Raw full-frame guest call: arbitrary stack words + full 256-byte VFP/SIMD file. r: 4 words r0-r3 (NULL = zeros);
// stack: stack_words words at SP+0.. (NULL iff stack_words == 0; max 1,048,576 words / 4 MiB); v: 64 raw VFP words
// (NULL = zeros); flags: bit0 RM_GUEST_RAW_ORIGINAL bypasses all entry hooks (Forge original/replay semantics), other
// bits 0; out: 70 words = r0-r3 (0..3), r12 (4), fpscr (5), VFP words s0-s63 (6..69); all pointers are WASM memory
// addresses, bounds-checked before use. rm_call_point_raw resolves a named point and defaults nothing: pass flags=1
// for replay/original. Both return 0 on success, -1 on error (host last_error has the reason).
// Unlike Lua frame tables (f/d convenience), WASM passes raw 32-bit words; encode floats/doubles in the module
// (e.g. by writing float bits into the v array). Maximum stack / VFP limits are the host's.
#ifndef RM_GUEST_RAW_ORIGINAL
#define RM_GUEST_RAW_ORIGINAL 1u
#endif
#ifndef RM_GUEST_RAW_MAX_STACK_WORDS
#define RM_GUEST_RAW_MAX_STACK_WORDS 1048576u
#endif
RM_IMPORT("rm_guest_call_raw") extern int rm_guest_call_raw(int addr, const unsigned *r, const unsigned *stack,
                                                            int stack_words, const unsigned *v, int flags, unsigned *out);
RM_IMPORT("rm_call_point_raw") extern int rm_call_point_raw(const char *name, int name_len, const unsigned *r,
                                                            const unsigned *stack, int stack_words, const unsigned *v,
                                                            int flags, unsigned *out);
// P5: structured hit context for the current game.hit.damage / game.hit.settle / game.monster.apply hook call.
// `out` points to >=31 x u32 (layout below; 124 bytes; host fills all used words):
//  0 attacker, 1 attacker_is_player, 2 is_local, 3 target, 4 target_id, 5 part, 6 damage, 7 kind,
//  8 hp_before, 9 hp_after, 10 hp_loss, 11 hp_known, 12 attack, 13 attack_number, 14 attack_kind, 15 attack_type,
//  16 attack_shooter, 17 settle_id, 18 attack_instance_id, 19 hit_index, 20 contact_tick, 21 settle_tick,
//  22 attacker_slot (i32), 23 motion_value (i32), 24 attribution (0 unknown/1 matched/2 ambiguous),
//  25 hp_confirmed, 26 settled, 27 positive, 28 aggregate, 29 pending_count, 30 pending (damage-stage flag).
// game.hit.damage (0x29d6f8): pending per-hit context (hp_known/hp_confirmed=0, hp_* = 0, pending=1).
// game.hit.settle (0x297ddc, alias of game.monster.apply; hooks only run when pending hits exist): confirmed HP.
// Returns 1 on success, -1 on error.
RM_IMPORT("rm_hit_context") extern int rm_hit_context(int call_id, unsigned int *out);
// Optional contact fields: include mod_native_gameplay.h, set size and version=1.
// Returns 0 on success (inspect flags for individual fields), -1 on error.
struct RmHitDetailV1;
RM_IMPORT("rm_hit_detail_v1") extern int rm_hit_detail_v1(int call_id, struct RmHitDetailV1 *out);
// Event 15 only; include mod_native_gameplay.h, set size and version=1.
RM_IMPORT("rm_guest_call_fp") extern int rm_guest_call_fp(int addr, const unsigned int *ints, int nints,
                                                           const float *floats, int nfloats,
                                                           const double *doubles, int ndoubles,
                                                           unsigned int *out_r0, float *out_f0, double *out_d0);
RM_IMPORT("rm_guest_alloc") extern int rm_guest_alloc(int size);
RM_IMPORT("rm_guest_free") extern int rm_guest_free(int addr);
RM_IMPORT("rm_guest_exec") extern int rm_guest_exec(int addr, int a0, int a1, int a2, int a3, int a4, int a5, int a6, int a7);
RM_IMPORT("rm_guest_scan") extern int rm_guest_scan(const void *pattern, int plen, int start, int size, void *out, int max);
RM_IMPORT("rm_game_base") extern int rm_game_base(void);
RM_IMPORT("rm_mod_version") extern int rm_mod_version(const char *id, int il, char *out, int out_len);
RM_IMPORT("rm_mod_loaded") extern int rm_mod_loaded(const char *id, int il);
// v18 queries (optional host imports; modules that import them require a v18+ host):
// Capability IDs: 0x0001 lifecycle (v1), 0x0002 environment (v1), 0x0003 content32 (reserved, unsupported),
// 0x0004 icon16 (reserved, unsupported), 0x0005 render.effects (v1, experimental; only on hosts exporting
// rm_native_effects_v1), 0x0006 content32.catalog (v1: U28a host-side u32 catalog IDs for the 8 catalog-only
// content kinds; guest-bound kinds keep u16/u8 ranges).
// Unknown/unavailable ids return 0. Flags: bit0 = experimental (RM_CAP_FLAG_EXPERIMENTAL).
RM_IMPORT("rm_capability_version") extern int rm_capability_version(int capability_id);
RM_IMPORT("rm_capability_flags") extern int rm_capability_flags(int capability_id);
// Global lifecycle stage: 0 pre_register, 1 register, 2 setup, 3 ready, 4 shutdown (RM_STAGE_* in mod_native.h).
RM_IMPORT("rm_stage") extern int rm_stage(void);
// Readiness/state by mod id (ptr,len; unknown/bad id: ready=0, state=0). rm_mod_ready: 1 only when the mod is
// active and ready for gameplay (stage READY, not failed/rolled back, style hooks and controller ready).
// rm_mod_state: 0 absent, 1 registering, 2 setup, 3 ready, 4 failed, 5 disabled (RM_MOD_STATE_* in mod_native.h);
// no failure reason is returned to WASM (use native rm_mod_state_v1 for reason text).
RM_IMPORT("rm_mod_ready") extern int rm_mod_ready(const char *id, int il);
RM_IMPORT("rm_mod_state") extern int rm_mod_state(const char *id, int il);
RM_IMPORT("rm_point_addr") extern int rm_point_addr(const char *name, int nl);
#define RM_BEFORE 1
#define RM_AROUND 2
#define RM_AFTER 3
#define RM_REPLACE 4
#define RM_HOOK_OVERRIDE 1u
#define RM_STR(s) s, (int)(sizeof(s) - 1)
#endif
