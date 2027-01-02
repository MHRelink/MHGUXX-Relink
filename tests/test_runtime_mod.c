// Headless test for Runtime Mods (Phase 1.5): trust model (full Lua, no sandbox/permissions/limits by default),
// MC-style dependencies with semver ranges + load order, F1 rows, events, managed Lua + native hooks.
// Host-only: dispatch/overlay/game symbols are small stubs below; no game files or generated code needed.
#define _GNU_SOURCE
#include "camera_jitter.h"
#include "mod_native_camera.h"
#include <stdint.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <dirent.h>
#if defined(_WIN32)
#include <windows.h>
#include <direct.h>
#include <process.h>
#include <io.h>
#define unlink _unlink
static void *guest_map(uintptr_t a, size_t n) { return VirtualAlloc((void *)a, n, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE); }
static int set_env(const char *k, const char *v) { return _putenv_s(k, v); }
#else
#include <sys/mman.h>
#include <unistd.h>
static void *guest_map(uintptr_t a, size_t n) {
    void *p = mmap((void *)a, n, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0);
    return p == MAP_FAILED ? NULL : p;
}
static int set_env(const char *k, const char *v) { return setenv(k, v, 1); }
#endif

#include "touch_buttons.h"
#include "touch_track.h"
#include "hle/input.h"
#include "rt.h"
#include "mod_native.h"
#include "runtime_mod_scene.h"
#include "nvn/scene_pass.h"
#include "runtime_mod.h"
#include "mod_handshake_host.h"
#include "effects_owner.h"
#include <pthread.h>
#include "runtime_mod_internal.h"
#include "runtime_mod_wasm.h"
#include "runtime_mod_pcm.h"
#include "runtime_mod_ui.h"
#include "mod_native_scoped.h"
#include "mod_native_render.h"
#include "runtime_render_hooks.h"
#include "net/ldn_mod.h"
#include "../updater/updater.h"  // sha256: independent mapping digest / content_hash recomputation in B1.2b tests
extern int rm_native_panel_focus_v1(const struct RmHostApi *, int, int);
extern int rm_native_guest_arena_stats(RmGuestArenaStats *);
extern const RmInterfaceHeader *rm_native_query_interface(const RmInterfaceQuery *);

static int checks, fails;
CamRecord test_camera;
int camera_watch_count, camera_reads;
volatile uint64_t g_present_count;
void camjit_watch_scene(void) { ++camera_watch_count; }
bool camjit_latest(CamRecord *out) { ++camera_reads; *out = test_camera; return out->seq != 0; }
uint64_t camjit_seq(void) { return test_camera.seq; }
#define CHECK(c) do { checks++; if (!(c)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

// Exercise the snapshot without allocating a socket. The address provider deliberately
// retains the last IP when offline so a disconnect cannot leak the old address.
static bool ldn_connected;
static int ldn_compensation;
static bool ldn_leave_on_read;
static uint32_t fake_ldn_own_ip(void);
static bool test_ldn_connected(void) { return ldn_connected; }
static int test_ldn_compensation(void) { return ldn_compensation; }
static const RmNetLdnOps status_ops = {
    .own_ip = fake_ldn_own_ip, .net_up = test_ldn_connected, .lag_compensation = test_ldn_compensation,
};

// ---- test stubs for the real runtime (dispatch/hooks/overlay/game) ----
Module g_modules[MAX_MODULES];
int g_nmodules, g_nexefs;
static int g_original_calls;
static int g_impact_case;
static uint32_t g_force_detour_addr, g_force_detour;
static int g_notify_count;
static char g_notice_title[128], g_notice_text[256];
uint32_t (*g_interp_insn_hook)(Cpu *, uint32_t);  // (stub; the real ones are in runtime/interp.c)
uint32_t (*g_interp_insn_after)(Cpu *, uint32_t, uint32_t);
int (*g_interp_insn_need_interp)(uint32_t entry);
void interp_add_range(uint32_t lo, uint32_t hi) { (void)lo; (void)hi; }
static uint32_t g_fake_weapon_data;
static uint32_t g_fake_weapon_data2;  // base id 2 (slot/object layout probe)
static int g_tex_created, g_tex_destroyed, g_tex_w, g_tex_h;
static int g_tex_next_handle = 1;
int rm_ui_texture_create_raw(const void *rgba, int w, int h) {
    if (!rgba || w < 1 || h < 1) return 0;
    g_tex_created++; g_tex_w = w; g_tex_h = h;
    return g_tex_next_handle++;
}
void rm_ui_texture_destroy(int handle) { (void)handle; g_tex_destroyed++; }
void rm_ui_textures_reset(void) {}
// P4.3 input stubs (the real ones are in runtime/host_input.c)
static int32_t g_in_sticks[4];
static int g_in_touch;
static float g_in_touch_x, g_in_touch_y;
void forge_rm_input_sticks(int32_t out[4]) { for (int i = 0; i < 4; i++) out[i] = g_in_sticks[i]; }
int forge_rm_input_touch(float *x, float *y) { if (!g_in_touch) return 0; if (x) *x = g_in_touch_x; if (y) *y = g_in_touch_y; return 1; }
static int g_in_codes[8], g_in_n;
static int g_in_key;
static HostMouse g_in_mouse;
static int g_in_mouse_free;
static int g_kb_mod_set;
static int kb_known(const char *row) { return row && (!strcmp(row, "A") || !strcmp(row, "B") || !strcmp(row, "MoveUp")); }
int host_input_bind_get(const char *row, char *out, int outsz) { if (!kb_known(row)) return -1; snprintf(out, (size_t)outsz, "%s", !strcmp(row, "B") ? "Space" : "Q"); return 1; }
int host_input_bind_mod(const char *row, char *out, int outsz) { if (!kb_known(row)) return -1; if (!g_kb_mod_set) return 0; snprintf(out, (size_t)outsz, "G"); return 1; }
int host_input_bind_set(const char *row, const char *text) { if (!kb_known(row)) return -1; if (!text) { g_kb_mod_set = 0; return 1; } if (strcmp(text, "G")) return 0; g_kb_mod_set = 1; return 1; }
int host_input_held(int *out, int max) { int n = g_in_n < max ? g_in_n : max; for (int i = 0; i < n; i++) out[i] = g_in_codes[i]; return n; }
static int g_script_n;
static int g_script_codes[8];
int host_input_scripted_held(int *out, int max) { int n = g_script_n < max ? g_script_n : max; for (int i = 0; i < n; i++) out[i] = g_script_codes[i]; return n; }
void host_input_rm_mouse(HostMouse *out) { *out = g_in_mouse; g_in_mouse.dx = g_in_mouse.dy = 0; }
int host_input_rm_key_take(void) { int k = g_in_key; g_in_key = 0; return k; }
void host_input_set_mouse_free(bool free) { g_in_mouse_free = free ? 1 : 0; }
bool host_input_mouse_free(void) { return g_in_mouse_free != 0; }
int host_input_key_code(const char *name) { return name && !strcmp(name, "Space") ? 44 : 0; }
const char *host_input_key_name(int code) { return code == 44 ? "Space" : ""; }
// P4.3 save-dir stub (the real one is runtime/services/fs.c)
const char *g_save_dir = "obj/runtime-mod-test/save";
int romfs_list_count(const char *dir) {
    const char *all[] = {"nativeNX/romfs-test.txt", "nativeNX/sub/a.txt", "other/thing.bin"};
    int n = 0;
    for (int i = 0; i < 3; i++) if (!dir || !*dir || !strncasecmp(all[i], dir, strlen(dir))) n++;
    return n;
}
int romfs_list_at(const char *dir, int index, char *out, int outsz) {
    const char *all[] = {"nativeNX/romfs-test.txt", "nativeNX/sub/a.txt", "other/thing.bin"};
    int n = 0;
    for (int i = 0; i < 3; i++) {
        if (dir && *dir && strncasecmp(all[i], dir, strlen(dir))) continue;
        if (n++ == index) { snprintf(out, (size_t)outsz, "%s", all[i]); return 1; }
    }
    return 0;
}
// P4.3 romfs stub (the real one is runtime/romfs.c)
const char *romfs_host_path(const char *rpath) {
    if (rpath && (!strcmp(rpath, "nativeNX/arc/rtown/forge-content-c/port/v.arc") ||
                  !strcmp(rpath, "nativeNX/arc/rtown/forge-content-c/port/a00.arc"))) return "town-archive";
    if (rpath && !strcmp(rpath, "nativeNX/romfs-test.txt")) return "obj/runtime-mod-test/romfs-test.txt";
    return NULL;
}
static int hud_seen;
static void test_hud_image(int h, float x, float y, float x2, float y2,
                           float u, float v, float u2, float v2, uint32_t color) {
    hud_seen = h == 3 && x == 0 && y == 0 && x2 == 20 && y2 == 40 &&
               u == 0.25f && v == 0 && u2 == 0.75f && v2 == 1 && color == 0x01020304;
}
static uint32_t g_fake_hle_next;
uint32_t hle_try_alloc(uint32_t size) {
    uint32_t a = g_fake_hle_next ? g_fake_hle_next : 0x240000u;
    g_fake_hle_next = a + ((size + 63u) & ~63u);
    memset(G2H(a), 0, g_fake_hle_next - a);
    return a;
}
static void *check_unrelated_thread(void *arg) {
    *(int *)arg = runtime_mods_native_crash() == NULL;
    return NULL;
}
// Full-frame raw-call fixture at game.item.effect (0x4FAFC4, i.e. base 0x200000 + 0x2FAFC4). Inputs: r0-r3, stack
// words 0..11 at SP+0.. (args 4..15), VFP file (s0-s2 floats, d2 double, s32 round-trip, s63 marker), and an optional
// 16-byte guest struct pointer in r2 (read [0],[1]; write output r0/r1 at [2],[3]). Outputs: 64-bit pair sum in
// r0/r1, r2 = struct words + stack[11], r3 = stack[2]^stack[3]^stack[10], r12/fpscr from stack[4]/stack[5], VFP
// results (s0 = sum of s0-s2, s3 = s1+s2, d2 = 2*d2, s32 inverted, s63 = 0xC0DE0000|stack[6]).
static int g_fixture_runs;
static void raw_fixture(Cpu *c) {
    g_fixture_runs++;
    uint32_t sp = c->r[13], st[12];
    for (int i = 0; i < 12; i++)
        st[i] = kernel_mapped(sp + 4u * (uint32_t)i, 4) ? LD32(sp + 4u * (uint32_t)i) : 0;
    uint64_t pair_a = (uint64_t)c->r[0] | ((uint64_t)c->r[1] << 32);
    uint64_t pair_b = (uint64_t)st[0] | ((uint64_t)st[1] << 32);
    uint64_t sum = pair_a + pair_b;
    float fsum = c->v.f[0] + c->v.f[1] + c->v.f[2];
    double d2 = c->v.df[2] * 2.0;
    uint32_t outp = c->r[2], in0 = 0, in1 = 0;
    int have_struct = outp && kernel_mapped(outp, 16);
    if (have_struct) { in0 = LD32(outp); in1 = LD32(outp + 4); }
    uint32_t out_r0 = (uint32_t)sum, out_r1 = (uint32_t)(sum >> 32);
    uint32_t out_r2 = in0 + in1 + st[11];
    uint32_t out_r3 = st[2] ^ st[3] ^ st[10];
    c->r[0] = out_r0;
    c->r[1] = out_r1;
    c->r[2] = out_r2;
    c->r[3] = out_r3;
    c->r[12] = 0x12120000u | (st[4] & 0xffffu);
    c->fpscr = 0x03000000u | (st[5] & 0xffffu);
    c->v.f[0] = fsum;
    c->v.f[3] = c->v.f[1] + c->v.f[2];
    c->v.df[2] = d2;
    c->v.s[32] ^= 0xFFFFFFFFu;
    c->v.s[63] = 0xC0DE0000u | (st[6] & 0xffffu);
    if (have_struct) { ST32(outp + 8, out_r0); ST32(outp + 12, out_r1); }
}
static uint32_t nested_sp;
static int g_interp_exec_runs;
void interp_run(Cpu *c) {
    g_interp_exec_runs++;
    if (c->r[14] == 0xabcdu && runtime_mods_native_crash()) {
        pthread_t worker;
        int isolated = 0;
        if (!pthread_create(&worker, NULL, check_unrelated_thread, &isolated)) pthread_join(worker, NULL);
        CHECK(isolated);
        uint32_t result;
        CHECK(!rm_host_guest_call(NULL, 0x370968u, NULL, 0, &result));
        CHECK(nested_sp == 0x12008000u);
    }
    if (LD32(c->pc) == 0xE3A0002Au) { c->r[0] = 42u; return; }  // mov r0,#42; bx lr
    c->r[0] = c->r[0] + c->r[1] + c->r[2] + c->r[3];
    if (c->r[13] && (c->r[13] & 0xF0000000u) == 0x10000000u)
        c->r[0] += LD32(c->r[13]) + LD32(c->r[13] + 4) + LD32(c->r[13] + 8) + LD32(c->r[13] + 12);
}

static void dummy_fn(Cpu *c) { (void)c; }
GuestFn dispatch_lookup(uint32_t addr) {
    if (addr == 0x5DA8FCu || addr == 0x370968u || addr == 0x297DDCu || addr == 0x29DD40u ||
        addr == 0x267254u || addr == 0x3FF308u || addr == 0x33C208u || addr == 0x220000u ||
        addr == 0x220100u || addr == 0x220104u || addr == 0x220108u || addr == 0x22010cu || addr == 0x220110u || addr == 0x29D6F8u ||
        addr == 0x760918u || addr == 0x76E6A8u || addr == 0x297DDCu || addr == 0xA94FF0u || addr == 0x71BED0u || addr == 0x4778ACu || addr == 0x477848u || addr == 0x4A26C8u ||
        addr == 0x4FAFC4u) return dummy_fn;
    return NULL;
}
uint32_t fnhook_get(uint32_t addr) { return g_force_detour && addr == g_force_detour_addr ? g_force_detour : 0; }
void fnhook_call_original(Cpu *c, uint32_t addr) {
    g_original_calls++;
    if (addr == 0x370968u && g_impact_case && c->r[1] == 0x12008000u) {
        // GU writes the impact inside game.hit, before its nested damage call.
        Cpu nested = *c;
        nested.r[1] = 0;
        runtime_mod_hook_enter(&nested, addr); // even an empty inner scope must restore the outer one
        ST32(c->r[1] + 36, g_impact_case == 2 ? 0x7fc00000u : 0x41480000u); // NaN or 12.5
        if (g_impact_case == 3) ST16(c->r[1] + 0x34, 99);
        nested.r[0] = c->r[2]; nested.r[1] = 3; nested.r[2] = 30; nested.r[3] = 2;
        runtime_mod_hook_enter(&nested, 0x29d6f8u);
    }
    if (addr == 0x370968u && c->r[14] == 0x123401u) {
        Cpu nested = *c;
        nested.r[1] = nested.r[14] = 0x567804u;
        runtime_mod_hook_enter(&nested, addr);
        c->r[14] = 0; // the terminal may clobber LR
    }
    if (addr == 0x370968u) c->v.df[0] *= 2.0;
    if (addr == 0x370968u) c->r[0] = 3u * c->r[0] + 2u * c->r[1] + c->r[2];
    else if (addr == 0x5DA8FCu) c->r[0] += 100u;
    else if (addr == 0x3FF308u) c->r[0] += 100u;
    else if (addr == 0x33C208u) c->r[0] = (c->r[1] == 7u && c->r[2] == 1u) ? g_fake_weapon_data : (c->r[1] == 7u && c->r[2] == 2u) ? g_fake_weapon_data2 : 0u;
    else if (addr == 0x760918u) {  // P5 icon rect original: writes default rect (1,2,3,4) to r3
        if (c->r[3] && kernel_mapped(c->r[3], 16)) {
            ST32(c->r[3], 0x3F800000u); ST32(c->r[3] + 4, 0x40000000u); ST32(c->r[3] + 8, 0x40400000u); ST32(c->r[3] + 12, 0x40800000u);
        }
    } else if (addr == 0x76E6A8u) {
        (void)c;
    } else if (addr == 0x29D6F8u) {  // P5 game.hit.damage original: accumulate damage (does NOT change HP)
        ST32(0x1200D000u, LD32(0x1200D000u) + c->r[2]);
    } else if (addr == 0x297DDCu) {  // P5 game.hit.settle / game.monster.apply original: apply pending damage to HP (+0x370)
        uint32_t en = c->r[0];
        uint32_t st = en && kernel_mapped(en + 0x1428u, 4) ? LD32(en + 0x1428u) : 0;
        uint32_t pend = LD32(0x1200D000u);
        ST32(0x1200D000u, 0);
        if (st && kernel_mapped(st + 0x370u, 4)) { uint32_t hp = LD32(st + 0x370u); ST32(st + 0x370u, hp > pend ? hp - pend : 0); }
    } else if (addr == 0x4FAFC4u) raw_fixture(c);
    else c->r[0] = 0xABCDu;
}
static int test_nested_insn;
void rt_dispatch(Cpu *c) {
    nested_sp = c->r[13];
    if (c->pc == 0x3FF308u) c->r[0] += 100u;
    else if (c->pc == 0x370968u) c->r[0] = 3u * c->r[0] + 2u * c->r[1] + c->r[2];
    else if (c->pc == 0x5DA8FCu) c->r[0] += 100u;
    else if (c->pc == 0x267254u) {
        if (test_nested_insn && g_interp_insn_hook) {
            g_interp_insn_hook(c, c->pc);
            test_nested_insn = c->r[3] == 77 ? 2 : -1;
        }
        c->r[0] = 7u;
    }
    else if (c->pc == 0x220000u) c->r[0] = c->r[0] + c->r[1] + c->r[2] + c->r[3] + LD32(c->r[13]) + LD32(c->r[13] + 4) + LD32(c->r[13] + 8) + LD32(c->r[13] + 12);
    else if (c->pc == 0x220100u) { c->r[0] += 1u; c->v.f[0] += 0.5f; }                                 // (int, float s0) -> r0, s0
    else if (c->pc == 0x220104u) { c->r[0] += 3u; c->v.df[0] *= 2.0; }                                 // (int, double d0) -> r0, d0
    else if (c->pc == 0x220110u) {
        for (unsigned i = 0; i < 4; i++) {
            if (c->r[0] == 1) c->v.f[i] = (float)i - 1.25f;
            else c->v.df[i] = (double)i + 0.125;
        }
        c->r[0] = 123;
    }
    else if (c->pc == 0x22010cu) {
        uint32_t sp = c->r[13];
        int ok = !(sp & 15) && c->r[3] == 4 && LD32(sp) == 5 && LD32(sp+16) == 9;
        if (c->r[0] == 32) ok &= LD32(sp+108) == 32;
        if (c->r[0] == 20) {
            double spill;
            memcpy(&spill, G2H(sp+24), 8);
            ok &= c->v.f[0] == 1.5f && c->v.f[1] == 2.5f && c->v.df[1] == 3.5 && spill == 8.25;
        }
        c->r[0] = ok ? 0x600du : 0xbadu;
    }
    else if (c->pc == 0x220108u) {  // AAPCS-VFP 4 ints r0-r3 + 3 floats s0-s2 -> r0 = 0x600d, s0 = arg1
        c->r[0] = (c->r[0] == 0x1234u && c->r[1] == 0u && c->r[2] == 5001u && c->r[3] == 0x81u &&
                   c->v.f[0] == 6.0f && c->v.f[1] == 0.0f && c->v.f[2] == 1.0f) ? 0x600du : 0xbadu;
        c->v.f[0] = 6.0f;
    }
    else if (c->pc == 0x33C208u) runtime_mod_hook_enter(c, 0x33C208u);
    else if (c->pc == 0x4FAFC4u) {
        // Runtime Mods hooks in front of the original: when a hook/event is eligible runtime_mod_hook_enter runs the
        // chain and its terminal calls fnhook_call_original (-> raw_fixture). With no hook/event here, run the
        // function directly (as FN_ENTER would continue into the recompiled function).
        int before = g_fixture_runs;
        runtime_mod_hook_enter(c, 0x4FAFC4u);
        if (g_fixture_runs == before) raw_fixture(c);
    }
}
static Cpu *g_cur_cpu;
int gu_town_call(Cpu *c, uint32_t slot, uint32_t retail, RmTownV1 *out) { return -1; }
static uint32_t test_style_id, style_lookups;
static int style_reenter;
uint32_t gu_actor_style(Cpu *c, uint32_t actor) {
    ++style_lookups;
    if (style_reenter) {
        style_reenter = 0;
        runtime_mods_events_emit("host.frame", 0.016);
        runtime_mods_events_drain();
    }
    return c && actor == 5 ? test_style_id : 0;
}
Cpu *kernel_current_cpu(void) { return g_cur_cpu; }
static int g_interp_calls;
int dispatch_interpret(uint32_t entry, uint32_t end) { (void)entry; (void)end; g_interp_calls++; return 1; }
uint32_t dispatch_function_at(uint32_t addr, uint32_t *next) {
    if (addr >= 0x370968u && addr < 0x370A00u) { if (next) *next = 0x370A00u; return 0x370968u; }
    if (addr >= 0x267254u && addr < 0x267300u) { if (next) *next = 0x267300u; return 0x267254u; }
    if (next) *next = 0;
    return 0;
}
void fnhook_rm_update(uint32_t addr) { (void)addr; }
bool kernel_mapped(uint64_t addr, uint32_t size) {
    if (addr >= 0x10000000ull && (uint64_t)size <= 0x1000ull && addr + size <= 0x10001000ull) return true;
    if (addr >= 0x1a80000ull && addr + size <= 0x1aa0000ull) return true;  // (fake globals region: sPlayer/game control pointers)
    if (addr >= 0x2320000ull && addr + size <= 0x2330000ull) return true; // sNetwork
    if (addr >= 0x12000000ull && addr + size <= 0x12020000ull) return true; // (fake heap: manager/player/record/GOT slot)
    if (addr >= 0xEFFF0000ull && addr + size <= 0xEFFF1000ull) return true; // (fake stack: replacement-dialog record copy)
    if (addr >= 0x460000ull && addr + size <= 0x470000ull) return true;    // (fake GOT region)
    return addr >= 0x200000ull && addr + size <= 0x380000ull;  // (mapped fake code page for code-patch tests)
}
void overlay_notice(const char *title, const char *text) {
    g_notify_count++;
    snprintf(g_notice_title, sizeof g_notice_title, "%s", title ? title : "");
    snprintf(g_notice_text, sizeof g_notice_text, "%s", text ? text : "");
}
uint64_t plat_now_ns(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
}
void rt_fatal_trace(void) { abort(); }

// ---- helpers ----
static char g_mods[1024];

static void put(const char *rel, const char *text) {
    char path[1400];
    snprintf(path, sizeof path, "%s/%s", g_mods, rel);
    char dir[1400];
    snprintf(dir, sizeof dir, "%s", path);
    for (char *p = dir + strlen(g_mods) + 1; *p; p++)
        if (*p == '/') {
            *p = 0;
            mkdir(dir, 0755);
            *p = '/';
        }
    FILE *f = fopen(path, "wb");
    if (!f) { fprintf(stderr, "cannot write %s\n", path); exit(2); }
    fputs(text, f);
    fclose(f);
}

static void put_bytes(const char *rel, const unsigned char *data, int len) {
    char path[1400];
    snprintf(path, sizeof path, "%s/%s", g_mods, rel);
    char dir[1400];
    snprintf(dir, sizeof dir, "%s", path);
    for (char *p = dir + strlen(g_mods) + 1; *p; p++)
        if (*p == '/') { *p = 0; mkdir(dir, 0755); *p = '/'; }
    FILE *f = fopen(path, "wb");
    if (!f) { fprintf(stderr, "cannot write %s\n", path); exit(2); }
    if (len) fwrite(data, 1, (size_t)len, f);
    fclose(f);
}

static void put_file(const char *rel, const char *srcpath) {
    FILE *f = fopen(srcpath, "rb");
    if (!f) { fprintf(stderr, "cannot read %s\n", srcpath); exit(2); }
    fseek(f, 0, SEEK_END); long n = ftell(f); rewind(f);
    unsigned char *b = malloc((size_t)(n > 0 ? n : 1));
    if (n > 0 && fread(b, 1, (size_t)n, f) != (size_t)n) { fclose(f); free(b); exit(2); }
    fclose(f);
    put_bytes(rel, b, (int)n);
    free(b);
}

static void mod(const char *id, const char *extra, const char *lua) {
    char rel[256], ini[4096];
    snprintf(rel, sizeof rel, "%s/mod.ini", id);
    snprintf(ini, sizeof ini,
             "[mod]\nid = %s\nname = %s\nversion = 1.0.0\nkind = lua\napi = 1\ngame = 1.4.0\nlua = main.lua\n%s\n", id, id, extra);
    put(rel, ini);
    snprintf(rel, sizeof rel, "%s/main.lua", id);
    put(rel, lua);
    char cfg[1400];
    snprintf(cfg, sizeof cfg, "%s/%s/config.ini", g_mods, id);
    remove(cfg);
}

static void locale(const char *id, const char *lang, const char *text) {
    char rel[256];
    snprintf(rel, sizeof rel, "%s/locales/%s.ini", id, lang);
    put(rel, text);
}

static void prepare_selection(const char *const *ids, int n) {
    runtime_mods_shutdown();
    // Drop-in default: runtime_mods/ auto-loads every installed mod. To keep each test's exact selection, list the
    // wanted mods in enabled.txt and opt every other installed folder out with "# off: <id>" (exactly how a player
    // disables a mod without deleting it).
    char body[32768] = "";
    for (int i = 0; i < n; i++) {
        strncat(body, ids[i], sizeof body - strlen(body) - 2);
        strncat(body, "\n", sizeof body - strlen(body) - 2);
    }
    DIR *d = opendir(g_mods);
    if (d) {
        struct dirent *e;
        while ((e = readdir(d))) {
            const char *id = e->d_name;
            if (*id == '.' || !strcmp(id, "shared")) continue;
            char ini[1200];
            snprintf(ini, sizeof ini, "%s/%s/mod.ini", g_mods, id);
            struct stat st;
            if (stat(ini, &st) != 0 || !S_ISREG(st.st_mode)) continue;
            int selected = 0;
            for (int i = 0; i < n; i++) if (!strcmp(ids[i], id)) selected = 1;
            if (selected) continue;
            if (strlen(body) + strlen(id) + 12 < sizeof body) {
                strncat(body, "# off: ", sizeof body - strlen(body) - 2);
                strncat(body, id, sizeof body - strlen(body) - 2);
                strncat(body, "\n", sizeof body - strlen(body) - 2);
            }
        }
        closedir(d);
    }
    put("enabled.txt", body);
}

static void start(const char *const *ids, int n) {
    prepare_selection(ids, n);
    runtime_mods_init("test-version");
}

static void stop(void) { runtime_mods_shutdown(); }

typedef struct {
    RmUiRow rows[1024];
    int n;
} Rows;
static void collect(void *ctx, const RmUiRow *r) {
    Rows *b = (Rows *)ctx;
    if (b->n < 1024) b->rows[b->n++] = *r;
}
static const RmUiRow *row_find(Rows *b, const char *id) {
    for (int i = 0; i < b->n; i++)
        if (!strcmp(b->rows[i].id, id)) return &b->rows[i];
    return NULL;
}
static int row_value_is(const RmUiRow *r, const char *v) { return r && !strcmp(r->value, v); }

static Rows *mod_list(int language) {
    static Rows rows;
    rows.n = 0;
    rm_ui_rows(RM_UI_PAGE_LIST, language, collect, &rows);
    return &rows;
}

static Rows *diagnostic_rows(int language) {
    static Rows rows;
    rows.n = 0;
    rm_ui_rows(RM_UI_PAGE_MANAGE, language, collect, &rows);
    return &rows;
}

// Capture stderr (Runtime Mods logs through rt_log/stderr) to a file under obj/runtime-mod-test, then restore it.
static int g_cap_log_saved = -1;
static int capture_log_begin(const char *path) {
    fflush(stderr);
#if defined(_WIN32)
    g_cap_log_saved = _dup(_fileno(stderr));
    FILE *f = freopen(path, "wb", stderr);
#else
    g_cap_log_saved = dup(fileno(stderr));
    FILE *f = freopen(path, "wb", stderr);
#endif
    return g_cap_log_saved >= 0 && f != NULL;
}
static void capture_log_end(void) {
    fflush(stderr);
    if (g_cap_log_saved < 0) return;
#if defined(_WIN32)
    _dup2(g_cap_log_saved, _fileno(stderr));
    _close(g_cap_log_saved);
#else
    dup2(g_cap_log_saved, fileno(stderr));
    close(g_cap_log_saved);
#endif
    g_cap_log_saved = -1;
}
static int read_log_file(const char *path, char *out, size_t cap) {
    if (cap) out[0] = 0;
    FILE *f = fopen(path, "rb");
    if (!f) return -1;
    size_t n = fread(out, 1, cap - 1, f);
    out[n] = 0;
    fclose(f);
    return (int)n;
}

// ---- fixture Lua ----
static const char *LUA_HIT_INFO =
    "rm.setting_bool{ id='show_damage', page='mods', key='show_damage', label='Show damage numbers', label_key='label.show_damage', "
    "help='Show the damage each hit dealt above the monster.', help_key='help.show_damage', default=true }\n"
    "rm.setting_choice{ id='style', page='mods', key='style', label='Damage style', label_key='label.style', "
    "help='Compact or full damage readout.', choices={'Compact','Full'}, choice_keys={'choice.compact','choice.full'}, default='Compact' }\n"
    "local ev, ee = rm.event('host.settings_save', function(ev) rm.notify('Hit Info', 'settings saved') end)\n"
    "if not ev then error(ee) end\n"
    "local h1, e1 = rm.hook('game.hit', rm.BEFORE, 0, function(call) rm.call_set_arg(call, 2, rm.call_arg(call, 2) + 1) end)\n"
    "if not h1 then error(e1) end\n"
    "local h2, e2 = rm.hook('game.hit', rm.AROUND, 0, function(call)\n"
    "  local def = rm.call_arg(call, 1)\n"
    "  rm.call_next(call)\n"
    "  rm.call_next(call)\n"
    "  if def ~= 0 then rm.call_set_result(call, rm.call_result(call) + 1) end\n"
    "end)\n"
    "if not h2 then error(e2) end\n"
    "local h3, e3 = rm.hook('game.hit', rm.AFTER, 0, function(call) rm.call_set_result(call, rm.call_result(call) + 1) end)\n"
    "if not h3 then error(e3) end\n";

static const char *LUA_BONUS =
    "local h1,e1=rm.hook('game.hit', rm.BEFORE, 10, function(call) rm.call_set_arg(call, 2, rm.call_arg(call, 2) + 2) end)\n"
    "if not h1 then error(e1) end\n"
    "local h2,e2=rm.hook('game.hit', rm.AROUND, 10, function(call)\n"
    "  rm.call_set_arg(call, 0, rm.call_arg(call, 0) + 10)\n"
    "  rm.call_next(call)\n"
    "  rm.call_set_result(call, rm.call_result(call) * 2)\n"
    "end)\n"
    "if not h2 then error(e2) end\n"
    "local h3,e3=rm.hook('game.hit', rm.AFTER, 10, function(call) rm.call_set_result(call, rm.call_result(call) + 5) end)\n"
    "if not h3 then error(e3) end\n";

static const char *LUA_SHORT =
    "local h1,e1=rm.hook('game.hit', rm.AROUND, 100, function(call) rm.call_set_result(call, 999) end)\n"
    "if not h1 then error(e1) end\n"
    "local h2,e2=rm.hook('game.hit', rm.AFTER, 20, function(call) rm.call_set_result(call, rm.call_result(call) + 7) end)\n"
    "if not h2 then error(e2) end\n";

static const char *LUA_REPLACE_A =
    "local h,e=rm.hook('game.hit', rm.REPLACE, 0, function(call)\n"
    "  rm.call_set_result(call, rm.call_arg(call,0)*100 + rm.call_arg(call,1)*10 + rm.call_arg(call,2))\n"
    "end)\n"
    "if not h then error(e) end\n";

static const char *LUA_REPLACE_B =
    "local h,e=rm.hook('game.hit', rm.REPLACE, 0, function(call) rm.call_set_result(call, 1) end)\n"
    "if not h then rm.notify('replace-b', tostring(e)) end\n";

static const char *LUA_ERRORS =
    "local h,e=rm.hook('game.hit', rm.AROUND, 5, function(call) error('deliberate failure') end)\n"
    "if not h then error(e) end\n";

static const char *LUA_EVENTS =
    "local h,e=rm.event('host.frame', function(ev) rm.notify('events', 'frame:'..tostring(ev.name)..':'..tostring(ev.dt)) end)\n"
    "if not h then error(e) end\n"
    "local h2,e2=rm.event('host.settings_save', function(ev) rm.notify('events', 'save:'..tostring(ev.name)) end)\n"
    "if not h2 then error(e2) end\n";

static const char *LUA_TRUST =
    "local function check(c, msg) if not c then error('trust: '..msg) end end\n"
    "for _,n in ipairs({'io','os','package','debug','coroutine','require','load','dofile','loadfile'}) do check(_G[n]~=nil, n..' available') end\n"
    "check(type(rm)=='table', 'rm table')\n"
    "check(rm.api_version()==1, 'api version')\n"
    "local helper = require('helper')\n"
    "check(helper==42, 'require helper: '..tostring(helper))\n"
    "local f = io.open('obj/runtime-mod-test/trust-io.txt','w'); check(f, 'io write'); f:write('hello'); f:close()\n"
    "f = io.open('obj/runtime-mod-test/trust-io.txt','r'); local s = f:read('*a'); f:close(); check(s=='hello', 'io read')\n"
    "check(type(os.time())=='number', 'os.time')\n"
    "local a,e = rm.call_arg(999, 0); check(a==nil and type(e)=='string', 'forged handle')\n"
    "local g,ge = rm.guest_read_u32(0x1000); check(g==nil and type(ge)=='string', 'unmapped guest read')\n"
    "local h,he = rm.hook('game.hit', rm.BEFORE, 0, function(call) rm.call_set_arg(call, 3, 7) end)\n"
    "check(type(h)=='number', 'hook without permissions: '..tostring(he))\n"
    "rm.log('info', 'trust checks passed')\n";

static const char *LUA_TRUST_LEGACY_PERMS =
    "local s,se=rm.setting_bool{ id='legacy', label='Legacy permissions ignored', default=true }\n"
    "if not s then error(se) end\n"
    "local h,he=rm.hook('game.hit', rm.AFTER, 0, function(call) rm.call_set_result(call, rm.call_result(call)+1) end)\n"
    "if not h then error(he) end\n";

static const char *LUA_TYPES =
    "rm.setting_text{ id='label', page='mods', key='label', label='Custom label', help='A text setting', default='Hunter' }\n"
    "rm.setting_float{ id='rate', page='mods', key='rate', label='Rate', help='A float setting', default=1.5, min=0, max=10, step=0.5 }\n"
    "rm.setting_action{ id='ping', page='mods', label='Ping', help='Run an action', fn=function() rm.notify('types', 'ping') end }\n"
    "if rm.config_get_text('label') ~= 'Hunter' then error('config_get_text default') end\n"
    "if rm.config_get_float('rate') ~= 1.5 then error('config_get_float default') end\n";

static const char *LUA_ADDR_HOOK =
    "local base = rm.game_base()\n"
    "if base ~= 0x200000 then error('game_base='..tostring(base)) end\n"
    "local h,e = rm.hook(base + 0x170968, rm.BEFORE, 0, function(call) rm.call_set_arg(call, 2, rm.call_arg(call, 2) + 5) end)\n"
    "if not h then error(e) end\n"
    "rm.log('info', 'addr hook installed')\n";

static const char *LUA_NET_ACTION =
    "local h,e = rm.hook('game.net.action', rm.BEFORE, 0, function(call) rm.call_set_arg(call, 0, rm.call_arg(call, 0) + 7) end)\n"
    "if not h then error(e) end\n";

static const char *LUA_GUEST_CALL =
    "local h,e = rm.hook('game.hit', rm.BEFORE, 10, function(call)\n"
    "  local r, err = rm.guest_call(0x3FF308, 5)\n"
    "  if r ~= 105 then error('guest_call expected 105, got '..tostring(r)..' ('..tostring(err)..')') end\n"
    "  rm.log('info', 'guest_call ok '..tostring(r))\n"
    "end)\n"
    "if not h then error(e) end\n";

static const char *LUA_INSN =
    "local h,e = rm.hook_insn(0x267254, 1, 0, function(call)\n"
    "  local v = rm.call_arg(call, 3)\n"
    "  rm.call_set_arg(call, 3, v + 42)\n"
    "end)\n"
    "if not h then error(e) end\n";
static const char *LUA_INSN_REM =
    "local h,e = rm.hook_insn(0x267254, 1, 0, function(call) rm.call_set_arg(call, 3, 1) end)\n"
    "if not h then error(e) end\n"
    "local ok,e2 = rm.insn_remove(h)\n"
    "if not ok then error(e2) end\n";

static const char *LUA_INSN_SKIP =
    "local h,e = rm.hook_insn(0x267254, 1, 0, function(call) rm.insn_skip(call, 0x267300) end)\n"
    "if not h then error(e) end\n";
static const char *LUA_INSN_AFTER =
    "local h,e = rm.hook_insn(0x267254, 3, 0, function(call) local v = rm.call_arg(call, 3); rm.call_set_arg(call, 3, v + 7) end)\n"
    "if not h then error(e) end\n";

static const char *LUA_UI =
    "local h,e = rm.ui_panel('RM UI Test', function()\n"
    "  rm.ui_text('hello from ui')\n"
    "  local c = rm.ui_checkbox('Check me', true)\n"
    "  local s = rm.ui_slider('Slide me', 1.5, 0, 10, 0.5)\n"
    "  local inp = rm.ui_input('Name', 'abc', 16)\n"
    "  local sel = rm.ui_select('Choice', 'A|B|C', 0)\n"
    "  local tsel = rm.ui_table('Stats', {'Name','Value'}, {{'Hits','12'},{'Kills','3'}})\n"
    "  local opened = rm.ui_tree('Section')\n"
    "  if opened then rm.ui_text('inside tree'); rm.ui_tree_end() end\n"
    "  rm.ui_text('checkbox=' .. tostring(c) .. ' slider=' .. string.format('%.1f', s) .. ' input=' .. inp .. ' select=' .. tostring(sel) .. ' table=' .. tostring(tsel) .. ' tree=' .. tostring(opened))\n"
    "  if rm.ui_button('Click me') then rm.notify('ui', 'clicked') end\n"
    "end)\n"
    "if not h then error(e) end\n";

static const char *LUA_LIMITS =
    "for i=1,5000 do local h,e=rm.hook('game.hit', rm.BEFORE, i % 97, function() end); if not h then error(e) end end\n"
    "for i=1,2000 do local s,e=rm.setting_int{id='s'..i,label='S'..i,default=i}; if not s then error(e) end end\n"
    "for i=1,1000 do local ev,e=rm.event('host.frame', function() end); if not ev then error(e) end end\n"
    "for i=1,1000 do local ih,e=rm.hook_insn(0x267254, 1, 0, function() end); if not ih then error(e) end end\n"
    "for i=1,300 do local ph,e=rm.patch_add(0x10000000 + i, string.char((i % 250) + 1), 'p'..i); if not ph then error(e) end end\n"
    "for i=1,100 do local p,e=rm.ui_panel('P'..i, function() end); if not p then error(e) end end\n";

// Two mods touching the same arg/result: read-modify-write composes automatically, identical absolute writes merge,
// different absolute writes (without reading) record RM_CONFLICT_HOOK_WRITE and last write wins.
static const char *LUA_MERGE_A = "rm.hook('game.hit', rm.BEFORE, 10, function(c) rm.call_set_arg(c, 0, rm.call_arg(c, 0) + 10) end)\n";
static const char *LUA_MERGE_B = "rm.hook('game.hit', rm.BEFORE, 0, function(c) rm.call_set_arg(c, 0, rm.call_arg(c, 0) + 100) end)\n";
static const char *LUA_SAME_A = "rm.hook('game.hit', rm.BEFORE, 10, function(c) rm.call_set_arg(c, 0, 7) end)\n";
static const char *LUA_SAME_B = "rm.hook('game.hit', rm.BEFORE, 0, function(c) rm.call_set_arg(c, 0, 7) end)\n";
static const char *LUA_OVER_A = "rm.hook('game.hit', rm.BEFORE, 10, function(c) rm.call_set_arg(c, 0, 7) end)\n";
static const char *LUA_OVER_B = "rm.hook('game.hit', rm.BEFORE, 0, function(c) rm.call_set_arg(c, 0, 9) end)\n";
static const char *LUA_RES_A = "rm.hook('game.hit', rm.AFTER, 10, function(c) rm.call_set_result(c, rm.call_result(c) + 1) end)\n";
static const char *LUA_RES_B = "rm.hook('game.hit', rm.AFTER, 0, function(c) rm.call_set_result(c, rm.call_result(c) + 2) end)\n";
static const char *LUA_RES_OVER_A = "rm.hook('game.hit', rm.AFTER, 10, function(c) rm.call_set_result(c, 100) end)\n";
static const char *LUA_RES_OVER_B = "rm.hook('game.hit', rm.AFTER, 0, function(c) rm.call_set_result(c, 200) end)\n";

// P4 guest arena + 8-arg ABI + ARM execution (headless: interp_run stub sums args/stack; real game runs actual ARM bytes).
static const char *LUA_GUEST_ALLOC =
    "rm.hook('game.hit', rm.AFTER, 0, function(call)\n"
    "  local a,e = rm.guest_alloc(128); if not a then error(e) end\n"
    "  local b,e2 = rm.guest_alloc(128); if not b then error(e2) end\n"
    "  if not rm.guest_free(a) then error('guest_free failed') end\n"
    "  local c = rm.guest_alloc(64); if c ~= a then error('freed block not reused: '..tostring(a)..' vs '..tostring(c)) end\n"
    "  local r1 = rm.guest_call(0x220000, 1,2,3,4,5,6,7,8)\n"
    "  local r2 = rm.guest_exec(c, 1,2,3,4,5,6,7,8)\n"
    "  rm.guest_free(b); rm.guest_free(c)\n"
    "  rm.call_set_result(call, r1 + r2)\n"
    "end)\n";

static const unsigned char PNG_1X1_RED[70] = {
    137,80,78,71,13,10,26,10,0,0,0,13,73,72,68,82,0,0,0,1,0,0,0,1,8,6,0,0,0,31,21,196,137,0,0,0,13,73,68,65,84,120,218,99,252,207,192,80,15,0,4,133,1,128,132,169,140,33,0,0,0,0,73,69,78,68,174,66,96,130};

static const char *LUA_P4_UI =
    "local h,e = rm.ui_panel('P4 Assets', function()\n"
    "  local asset = rm.asset_read('data/hello.txt') or 'ERR'\n"
    "  local t1 = rm.ui_texture('icon.png')\n"
    "  if not t1 then error('texture file: ' .. tostring(t1)) end\n"
    "  local t2 = rm.ui_texture_raw(string.char(255,0,0,255), 1, 1)\n"
    "  if not t2 then error('texture raw') end\n"
    "  rm.ui_image(t1, 16, 16)\n"
    "  rm.ui_image_at(t2, 2, 3, 8, 8)\n"
    "  rm.ui_space(4)\n"
    "  rm.ui_rect(0,0,10,6,0xFF0000FF)\n"
    "  rm.ui_line(0,0,10,10,1,0x00FF00FF)\n"
    "  rm.ui_text_at(1,2,'canvas',0xFFFFFFFF)\n"
    "  rm.ui_progress(0,0,10,4,0.5,0x00FF00FF,0x333333FF)\n"
    "  local cw, ch = rm.ui_content_w(), rm.ui_content_h()\n"
    "  rm.ui_texture_destroy(t1); rm.ui_texture_destroy(t2)\n"
    "  local al = rm.asset_list('data')\n"
    "  local al2 = rm.asset_list()\n"
    "  rm.ui_text('asset=' .. asset .. ' cw=' .. tostring(math.floor(cw)) .. ' ch=' .. tostring(math.floor(ch)) .. ' al=' .. tostring(#al) .. '/' .. tostring(#al2))\n"
    "end)\n"
    "if not h then error(e) end\n";

static const char *LUA_CONTENT =
    "local content = assert(load(rm.asset_read('lib/content.lua')))()\n"
    "local reg, rerr = content.register_weapon{ id=0x7f01, base_id=1, name='Test Blade', size=0x80, patches={{offset=0x10, u32=0xAABBCCDD}, {offset=0x20, bytes='XY'}} }\n"
    "if not reg then error('register_weapon: ' .. tostring(rerr)) end\n"
    "rm.hook('game.hit', rm.AFTER, 0, function(call)\n"
    "  local p = content.local_player(); if not p then error('no local player') end\n"
    "  local ptr = content.lookup(7, 0x7f01); if not ptr then error('lookup failed') end\n"
    "  local v = rm.guest_read_u32(ptr + 0x10); local b = rm.guest_read_bytes(ptr + 0x20, 2)\n"
    "  local ok, e = content.weapon_equip(reg, {level=2}); if not ok then error('equip: ' .. tostring(e)) end\n"
    "  local p2 = content.local_player()\n"
    "  rm.log('info', 'content-test: ptr=' .. string.format('%x', ptr) .. ' v=' .. string.format('%x', v or 0) .. ' b=' .. tostring(b) .. ' pieceid=' .. tostring(p2.id))\n"
    "  rm.call_set_result(call, v or 0)\n"
    "end)\n";

static const char *LUA_CONTENT_SLOT =
    "local content = assert(load(rm.asset_read('lib/content.lua')))()\n"
    "local reg, rerr = content.register_weapon{ id=0x7f02, base_id=1, name='Slot Blade', size=0x60, patches={{offset=0x10, u32=0xCAFEBABE}, {offset=0x20, bytes='SL'}} }\n"
    "if not reg then error('register_weapon: ' .. tostring(rerr)) end\n"
    "rm.hook('game.hit', rm.AFTER, 0, function(call)\n"
    "  local ptr, e = content.lookup(7, 0x7f02); if not ptr then error('lookup: ' .. tostring(e)) end\n"
    "  local obj = rm.guest_read_u32(ptr)\n"
    "  local v = rm.guest_read_u32(obj + 0x10); local b = rm.guest_read_bytes(obj + 0x20, 2)\n"
    "  rm.log('info', 'content-slot-test: slot=' .. string.format('%x', ptr) .. ' obj=' .. string.format('%x', obj or 0) .. ' v=' .. string.format('%x', v or 0) .. ' b=' .. tostring(b))\n"
    "  rm.call_set_result(call, v or 0)\n"
    "end)\n";

static const char *LUA_NET =
    "local ls, port = rm.net_tcp_listen(0)\n"
    "if not ls then error('listen: ' .. tostring(port)) end\n"
    "local c = rm.net_tcp_connect('127.0.0.1', port, 1000)\n"
    "if not c then error('connect: ' .. tostring(c)) end\n"
    "local s = rm.net_accept(ls, 1000)\n"
    "if not s then error('accept: ' .. tostring(s)) end\n"
    "local n1 = rm.net_send(c, 'hello')\n"
    "local got, why = rm.net_recv(s, 16, 1000)\n"
    "if got ~= 'hello' then error('recv: ' .. tostring(got) .. ' ' .. tostring(why)) end\n"
    "rm.net_send(s, 'world')\n"
    "local got2 = rm.net_recv(c, 16, 1000)\n"
    "local to, tw = rm.net_recv(s, 16, 20)\n"
    "if to ~= nil or tw ~= 'timeout' then error('timeout: ' .. tostring(to) .. ' ' .. tostring(tw)) end\n"
    "rm.net_close(ls); rm.net_close(c); rm.net_close(s)\n"
    "local u, uport = rm.net_udp_open(0)\n"
    "if not u then error('udp: ' .. tostring(uport)) end\n"
    "rm.net_sendto(u, '127.0.0.1', uport, 'ping')\n"
    "local d, h, p = rm.net_recvfrom(u, 16, 1000)\n"
    "if d ~= 'ping' then error('udp recv: ' .. tostring(d)) end\n"
    "rm.net_close(u)\n"
    "local ip = rm.net_resolve('localhost')\n"
    "rm.notify('net-test', 'tcp=' .. got .. '/' .. tostring(got2) .. ' n=' .. tostring(n1) .. ' udp=' .. d .. ' ' .. tostring(h) .. ':' .. tostring(p) .. ' ip=' .. tostring(ip))\n";

static const char *LUA_INPUT =
    "rm.hook('game.hit', rm.AFTER, 0, function(call)\n"
    "  local down_space = rm.input_down('Space')\n"
    "  local down_pad = rm.input_down('Pad A')\n"
    "  local pressed_space = rm.input_pressed('Space')\n"
    "  local pressed_pad = rm.input_pressed('Pad A')\n"
    "  local released_b = rm.input_released('Pad B')\n"
    "  local m = rm.input_mouse()\n"
    "  local key = rm.input_key_pressed()\n"
    "  local s = rm.input_sticks()\n"
    "  local tx, ty = rm.input_touch()\n"
    "  local free_on = rm.input_mouse_free(true)\n"
    "  local free_off = rm.input_mouse_free(false)\n"
    "  local v = 0\n"
    "  if down_space then v = v + 1 end\n"
    "  if down_pad then v = v + 2 end\n"
    "  if pressed_space then v = v + 4 end\n"
    "  if pressed_pad then v = v + 8 end\n"
    "  if released_b then v = v + 16 end\n"
    "  if m.buttons == 1 and m.x == 100.5 and m.y == 20 and m.inside then v = v + 32 end\n"
    "  if key == 'Space' then v = v + 64 end\n"
    "  if free_on == true and free_off == false then v = v + 128 end\n"
    "  if s.lx == -1 and s.ly == 0 and s.rx == 1 and s.ry == 0 then v = v + 256 end\n"
    "  if tx == 320 and ty == 240 then v = v + 512 end\n"
    "  rm.call_set_result(call, v)\n"
    "end)\n";

static const char *LUA_KEYBIND =
    "rm.hook('game.hit', rm.AFTER, 0, function(call)\n"
    "  local rows = rm.keybind_rows()\n"
    "  local r1 = rm.keybind_get('B')\n"
    "  local mod0 = rm.keybind_mod('B')\n"
    "  local set = rm.keybind_set('B', 'G')\n"
    "  local mod1 = rm.keybind_mod('B')\n"
    "  local unset = rm.keybind_set('B', nil)\n"
    "  local mod2 = rm.keybind_mod('B')\n"
    "  local bad, berr = rm.keybind_set('Nope', 'G')\n"
    "  local inv = rm.keybind_set('B', 'Not A Key')\n"
    "  local v = 0\n"
    "  if rows and #rows == 23 then v = v + 1 end\n"
    "  if r1 == 'Space' then v = v + 2 end\n"
    "  if mod0 == nil then v = v + 4 end\n"
    "  if set then v = v + 8 end\n"
    "  if mod1 == 'G' then v = v + 16 end\n"
    "  if unset and mod2 == nil then v = v + 32 end\n"
    "  if bad == nil and berr ~= nil then v = v + 64 end\n"
    "  if inv == nil then v = v + 128 end\n"
    "  rm.call_set_result(call, v)\n"
    "end)\n";

static const char *LUA_HUD =
    "local h,e = rm.ui_panel('HUD Test', function() rm.ui_text('hud text') end, { hud = true, x = 100, y = 50 })\n"
    "if not h then error(e) end\n";

static const char *LUA_ROMFS =
    "local a = rm.romfs_read('app:/nativeNX/romfs-test.txt')\n"
    "local b = rm.romfs_read('nativeNX/romfs-test.txt')\n"
    "local ex = rm.romfs_exists('app:/nativeNX/romfs-test.txt')\n"
    "local no = rm.romfs_exists('app:/nativeNX/nope.txt')\n"
    "local bad = rm.romfs_read('app:/../secret')\n"
    "local l1 = rm.romfs_list('nativeNX')\n"
    "local lall = rm.romfs_list()\n"
    "local lp = rm.romfs_list('nativeNX', 1, 1)\n"
    "local late = rm.romfs_list('nativeNX', 9, 4)\n"
    "rm.notify('romfs-test', 'a=' .. tostring(a) .. ' b=' .. tostring(b) .. ' ex=' .. tostring(ex) .. ' no=' .. tostring(no) .. ' bad=' .. tostring(bad) .. ' list=' .. tostring(#l1) .. '/' .. tostring(#lall) .. ' page=' .. tostring(#lp) .. '/' .. tostring(lp[1]) .. ' end=' .. tostring(#late))\n";

static const char *LUA_SAVE =
    "local a = rm.save_read('save_0/system')\n"
    "local ex = rm.save_exists('save_0/system')\n"
    "local no = rm.save_exists('save_0/nope')\n"
    "local bad = rm.save_read('../escape')\n"
    "local con = rm.save_write('save_0/probe.txt', 'saved!')\n"
    "local wr = rm.save_read('save_0/probe.txt')\n"
    "local del = rm.save_delete('save_0/probe.txt')\n"
    "local gone = rm.save_exists('save_0/probe.txt')\n"
    "rm.notify('save-test', 'a=' .. tostring(a) .. ' ex=' .. tostring(ex) .. ' no=' .. tostring(no) .. ' bad=' .. tostring(bad) .. ' w=' .. tostring(con and wr) .. ' d=' .. tostring(del) .. ' gone=' .. tostring(gone))\n";

static const char *LUA_SAVE_TX =
    "local b = rm.save_tx_begin()\n"
    "local st0 = rm.save_tx_status()\n"
    "local w = rm.save_tx_write('save_0/tx.txt', 'tx-value')\n"
    "local st1 = rm.save_tx_status()\n"
    "local before = rm.save_exists('save_0/tx.txt')\n"
    "local c = rm.save_tx_commit()\n"
    "local after = rm.save_read('save_0/tx.txt')\n"
    "local b2 = rm.save_tx_begin()\n"
    "local w2 = rm.save_tx_write('save_0/tx.txt', 'changed')\n"
    "local d = rm.save_tx_discard()\n"
    "local kept = rm.save_read('save_0/tx.txt')\n"
    "local b3 = rm.save_tx_begin()\n"
    "local del = rm.save_tx_delete('save_0/tx.txt')\n"
    "local c2 = rm.save_tx_commit()\n"
    "local gone = rm.save_exists('save_0/tx.txt')\n"
    "rm.notify('save-tx-test', 'st=' .. tostring(st0) .. '/' .. tostring(st1) .. ' b=' .. tostring(before) .. ' a=' .. tostring(after) .. ' d=' .. tostring(kept) .. ' c=' .. tostring(c) .. '/' .. tostring(c2) .. ' gone=' .. tostring(gone))\n";

static const char *LUA_SAVE_RECOVER =
    "local ok = rm.save_tx_recover()\n"
    "local v = rm.save_read('save_0/rec.txt')\n"
    "rm.notify('save-tx-recover', 'ok=' .. tostring(ok) .. ' v=' .. tostring(v))\n";

static const char *LUA_DATA =
    "rm.notify('data-test', 'exists0=' .. tostring(rm.data_exists('state.txt')))\n"
    "local w = rm.data_write('state/state.txt', 'persisted-value')\n"
    "if not w then error('data_write failed') end\n"
    "local r = rm.data_read('state/state.txt')\n"
    "local dl = rm.data_list('state')\n"
    "local dl2 = rm.data_list()\n"
    "rm.notify('data-test', 'exists0=' .. tostring(rm.data_exists('state.txt')) .. ' wrote=' .. tostring(w) .. ' read=' .. tostring(r) .. ' list=' .. tostring(#dl) .. '/' .. tostring(#dl2))\n";

static const char *LUA_PAGE =
    "local page_h\n"
    "local h, e = rm.ui_page('Page Test', function()\n"
    "  rm.ui_text('page body')\n"
    "  if rm.ui_button('Close Page') then rm.ui_remove(page_h) end\n"
    "end)\n"
    "if not h then error(tostring(e)) end\n"
    "page_h = h\n";

static const char *LUA_FP =
    "rm.hook('game.hit', rm.AFTER, 0, function(call)\n"
    "  local r1, f1, d1 = rm.guest_call_fp(0x220100, {ints={7}, floats={1.5}})\n"
    "  local r2, f2, d2 = rm.guest_call_fp(0x220104, {ints={7}, doubles={2.25}})\n"
    "  local r3, f3 = rm.guest_call_fp(0x220108, {ints={0x1234, 0, 5001, 0x81}, floats={6.0, 0.0, 1.0}})\n"
    "  local v = 0\n"
    "  if r1 == 8 and math.abs(f1 - 2.0) < 1e-6 then v = v + 1 end\n"
    "  if r2 == 10 and math.abs(d2 - 4.5) < 1e-9 then v = v + 2 end\n"
    "  if r3 == 0x600d and f3 == 6.0 then v = v + 8 end\n"
    "  local bad = rm.guest_call_fp(0x220100, {floats={1}, doubles={1}})\n"
    "  if bad == nil then v = v + 4 end\n"
    "  rm.call_set_result(call, v)\n"
    "end)\n";

static const char *LUA_HIT_SETTLE =
    "local before, prep\n"
    "rm.hook('game.hit.damage', rm.BEFORE, 0, function(call)\n"
    "  before = rm.hit_context(call)\n"
    "  rm.call_set_arg(call, 2, 25)\n"
    "end)\n"
    "rm.hook('game.hit.settle', rm.BEFORE, 0, function(call)\n"
    "  prep = rm.hit_context(call)\n"
    "end)\n"
    "rm.hook('game.hit.settle', rm.AFTER, 0, function(call)\n"
    "  local h = rm.hit_context(call)\n"
    "  assert(before.hitzone == 49 and h.hitzone == 49 and h.world_pos[2] == 4 and h.target_kind == 57)\n"
    "  assert(h.motion_id == 123 and h.motion_frame == 16.5)\n"
    "  local p = prep\n"
    "  local v = 0\n"
    "  if before and before.pending and not before.hp_known and before.hp_before == nil and before.hp_after == nil and before.hp_loss == nil and before.damage == 30 and before.attack == 0x12008000 and before.attack_number == 77 and before.motion_value == 45 and before.attack_kind == 1 and before.attack_type == 0x12 and before.attribution == 'matched' and before.hit_index == 0 and before.pending_count == 1 then v = v + 1 end\n"
    "  if p and p.hp_known and not p.hp_confirmed and p.hp_before == 100 and p.hp_after == 100 and p.hp_loss == 0 and not p.positive and not p.settled and p.damage == 25 and p.attack == 0x12008000 and p.hit_index == 1 then v = v + 2 end\n"
    "  if h.hp_known and h.hp_confirmed and h.hp_before == 100 and h.hp_after == 75 and h.hp_loss == 25 and h.positive and h.settled and not h.aggregate and h.pending_count == 1 and not h.pending then v = v + 4 end\n"
    "  if h.attacker == 0x12002000 and h.attacker_is_player and h.attacker_slot == 0 and h.is_local and h.target == 0x12006000 and h.target_id == 1234 and h.part == 3 and h.damage == 25 and h.kind == 2 then v = v + 8 end\n"
    "  if h.attack == 0x12008000 and h.attack_number == 77 and h.motion_value == 45 and h.attack_kind == 1 and h.attack_type == 0x12 and h.attack_shooter == 0 and h.attack_instance_id > 0 and h.hit_index == 1 and h.settle_id > 0 and p.settle_id == h.settle_id and h.contact_tick <= h.settle_tick then v = v + 16 end\n"
    "  if h.attribution == 'matched' and h.hp_loss == 25 then v = v + 32 end\n"
    "  rm.call_set_result(call, v)\n"
    "end)\n";

static const char *LUA_HIT_ATTR =
    "rm.hook('game.hit.settle', rm.AFTER, 0, function(call)\n"
    "  local h = rm.hit_context(call)\n"
    "  rm.notify('hit-attr', h.attribution .. ' atk=' .. tostring(h.attack) .. ' inst=' .. tostring(h.attack_instance_id) .. ' idx=' .. tostring(h.hit_index) .. ' hp=' .. tostring(h.hp_before) .. '/' .. tostring(h.hp_after) .. ' dmg=' .. tostring(h.damage))\n"
    "end)\n";

static const char *LUA_SHARED =
    "local ok = rm.shared_set('snap.v1', '{\"schema_version\":1,\"gauge\":42}')\n"
    "local v = rm.shared_get('snap.v1')\n"
    "local ex = rm.shared_exists('snap.v1')\n"
    "local ks = rm.shared_keys()\n"
    "local del = rm.shared_delete('snap.v1')\n"
    "local gone = rm.shared_exists('snap.v1')\n"
    "local bad = rm.shared_set('../x', 'no')\n"
    "local missing = rm.shared_get('snap.v1')\n"
    "rm.notify('shared-test', 'ok=' .. tostring(ok) .. ' v=' .. tostring(v) .. ' ex=' .. tostring(ex) .. ' n=' .. tostring(#ks) .. ' del=' .. tostring(del) .. ' gone=' .. tostring(gone) .. ' bad=' .. tostring(bad) .. ' missing=' .. tostring(missing))\n";

static const char *LUA_ICON_RECT =
    "rm.hook('game.equip.icon_rect', rm.AFTER, 0, function(call)\n"
    "  local kind, value, p = rm.call_arg(call, 1), rm.call_arg(call, 2), rm.call_arg(call, 3)\n"
    "  if kind == 4 and value == 5 then\n"
    "    rm.guest_write_u32(p, 0x41200000)      -- 10.0f\n"
    "    rm.guest_write_u32(p + 4, 0x41A00000)  -- 20.0f\n"
    "    rm.guest_write_u32(p + 8, 0x41F00000)  -- 30.0f\n"
    "    rm.guest_write_u32(p + 12, 0x42200000) -- 40.0f\n"
    "  end\n"
    "end)\n";

// run182 regression: the equipment detail hook reads the shown record's id; replacement-dialog candidates carry a
// temporary record COPY on the stack (0xEFFFxxxx), so icon_record_id must accept stack addresses (not only heap) and
// reject zero/invalid records (so armor/native candidates keep their stock icons).
static const char *LUA_ICON_RECORD =
    "local content = assert(load(rm.asset_read('lib/content.lua')))()\n"
    "local f = assert(content._icon_record_id, 'missing _icon_record_id')\n"
    "local function rec(a, vtable, kind, id) rm.guest_write_u32(a, vtable); rm.guest_write_u32(a + 4, kind + id * 65536) end\n"
    "rec(0x12000000, 0x01936514, 78, 0x7f31)  -- heap: custom weapon 0x7f31, kind 78\n"
    "rec(0xEFFF0000, 0x01936514, 71, 0x6f)   -- stack candidate: native weapon 0x6f, kind 71\n"
    "rec(0xEFFF0100, 0x01936514, 161, 0x42a) -- stack armor: id 0x42a, kind 161\n"
    "rm.guest_write_u32(0x12000100, 0); rm.guest_write_u32(0x12000104, 0)\n"
    "rm.notify('icon-record', string.format('%s/%s/%s/%s/%s', tostring(f(0x12000000)), tostring(f(0xEFFF0000)), tostring(f(0xEFFF0100)), tostring(f(0x12000100)), tostring(f(2))))\n";

static const char *LUA_SNAPSHOT =
    "local snap = assert(load(rm.asset_read('lib/forge_snapshot.lua')))()\n"
    "local raw = 'schema_version=1\\nquest_instance_id=77\\nseq=5\\ntick=100\\nactor_id=3\\nmove_instance_id=9\\nslot=2\\nlocal_frame=12\\ncharge_tier=3\\namp_active=1\\ngauge=42\\nend_reason=0\\n'\n"
    "local ok_set = rm.shared_set('forge.snapshot.v1', raw)\n"
    "local s, e = snap.read(rm)\n"
    "local cur, why = snap.is_current(s, {quest_instance_id=77, seq=4, tick=101})\n"
    "local other = snap.is_current(s, {quest_instance_id=78, seq=4, tick=101})\n"
    "local stale = snap.is_current(s, {quest_instance_id=77, seq=5, tick=101})\n"
    "local old = snap.is_current(s, {quest_instance_id=77, seq=4, tick=500})\n"
    "local bad = snap.parse('schema_version=2\\nquest_instance_id=1\\nseq=1\\ntick=1\\n')\n"
    "local ended = snap.parse('schema_version=1\\nquest_instance_id=1\\nseq=2\\ntick=2\\nend_reason=2\\n')\n"
    "local ecur = snap.is_current(ended, {})\n"
    "rm.shared_delete('forge.snapshot.v1')\n"
    "local msg = 'set=' .. tostring(ok_set) .. ' read=' .. tostring(s and s.gauge) .. ' cur=' .. tostring(cur) .. ' other=' .. tostring(other)\n"
    "  .. ' stale=' .. tostring(stale) .. ' old=' .. tostring(old) .. ' bad=' .. tostring(bad) .. ' ended=' .. tostring(ecur) .. ' err=' .. tostring(e)\n"
    "rm.notify('snapshot-test', msg)\n";

static const char *LUA_HIT_APPLY =
    "rm.hook('game.hit.settle', rm.AFTER, 0, function(call)\n"
    "  local h = rm.hit_context(call)\n"
    "  rm.notify('hit-apply', h.attribution .. ' agg=' .. tostring(h.aggregate) .. ' pend=' .. tostring(h.pending_count) .. ' atk=' .. tostring(h.attack) .. ' idx=' .. tostring(h.hit_index) .. ' dmg=' .. tostring(h.damage) .. ' hp=' .. tostring(h.hp_before) .. '/' .. tostring(h.hp_after) .. ' loss=' .. tostring(h.hp_loss) .. ' pos=' .. tostring(h.positive) .. ' settled=' .. tostring(h.settled))\n"
    "end)\n";

static const char *LUA_CONTENT_NAME =
    "local content = assert(load(rm.asset_read('lib/content.lua')))()\n"
    "local reg, rerr = content.register_weapon{ id=0x7f03, base_id=1, name='Clone Name', layout='auto', size=0x80, model_id=0x1234, patches={{offset=0x10, u32=0xAABBCCDD}} }\n"
    "if not reg then error('register_weapon: ' .. tostring(rerr)) end\n"
    "rm.hook('game.hit', rm.AFTER, 0, function(call)\n"
    "  local ptr = content.lookup(7, 0x7f03); if not ptr then error('lookup failed') end\n"
    "  rm.guest_write_u32(0x10000300, ptr)\n"
    "  local p = content.local_player(); if not p then error('no player') end\n"
    "  rm.guest_write_u32(0x10000310, p.level or 0); rm.guest_write_u32(0x10000314, p.kind or 0)\n"
    "  rm.guest_write_u32(0x10000318, content.weapon_level(p.piece))\n"
    "  rm.call_set_result(call, 1)\n"
    "end)\n";

static const char *LUA_MHGU_REGISTRY =
    "local mhgu = assert(load(rm.asset_read('lib/mhgu.lua')))()\n"
    "local content = mhgu.content\n"
    "local ok, err = pcall(function() mhgu.weapon('nocolon', {name='x', kind=7}) end)\n"
    "if ok or not tostring(err):find('invalid namespaced id') then error('bad id accepted: '..tostring(err)) end\n"
    "mhgu.style('regtest:valor', { name='Valor Test', base='valor', apply=false, kinds={'gs'}, art_slots=3 })\n"
    "local w = mhgu.weapon('regtest:blade', { name={zh='注册大剑', en='Registry Blade'}, class='gs', data_id=0x7f21, stats={attack=777, defense=88, affinity=25, slots=2, kire_type=135, kire_level=10}, style='regtest:valor', obtain={box=true} })\n"
    "mhgu.setting('regtest:flag', {type='bool', page='mods', label='Flag', default=true})\n"
    "mhgu.audio('regtest:voice', {name='Test voice', target_arc='nativeNX/arc/player/com/f/vo/15.arc', mod_folder='Female15-Test',\n"
    "  slots={{id='00', file='00.wav', target='sound/se/pl/vo/f15/wav/f15_00.mca', gain_factor=8},\n"
    "         {id='01', file='01.wav', target='sound/se/pl/vo/f15/wav/f15_01.mca', gain_factor=8}},\n"
    "  preserve_patterns={'*.sbkr','*.srqr'}, preserve={'sound/se/pl/vo/f15/wav/f15_12.mca'},\n"
    "  audio_spec={sample_rate=48000, channels=1, bit_depth=16}})\n"
    "if mhgu.finalize() ~= mhgu then error('finalize did not return module') end\n"
    "local e = mhgu.get('weapon','regtest:blade')\n"
    "if not e or e.values.piece_id ~= 0x7f21 or not e.reg or e.reg.id ~= 0x7f21 then error('entry/reg mismatch') end\n"
    "local s = mhgu.get('style','regtest:valor')\n"
    "if not s or s.values.base_index ~= 5 then error('style base mismatch: '..tostring(s and s.values.base_index)) end\n"
    "local p = content.local_player(); if p == nil then error('no fake local player') end\n"
    "rm.notify('regtest', string.format('ok w=%d s=%d style=%d id=0x%x audio=%d sid=%d', #mhgu.entries('weapon'), #mhgu.entries('style'), s.values.base_index, e.values.piece_id, #mhgu.entries('audio'), s.values.style_id))\n";

static const char *LUA_MHGU_WEAPON_TYPE =
    "local mhgu = assert(load(rm.asset_read('lib/mhgu.lua')))()\n"
    "local content = mhgu.content\n"
    "mhgu.style('testreg:style', { name='测试', base='valor', kinds={'testreg:type'}, art_slots=2 })\n"
    "mhgu.weapon_type('testreg:type', { name='测试', class='ls', base_id=0x67, icon='icon', icon_slot=200, style='testreg:style',\n"
    "  stats={attack=777, defense=88, affinity=25, slots=2, kire_type=135, kire_level=10} })\n"
    "mhgu.weapon('testreg:weapon', { type='testreg:type', name='测试', data_id=0x7f71 })\n"
    "mhgu.weapon('testreg:weapon2', { type='testreg:type', name='测试二号', data_id=0x7f72 })\n"
    "mhgu.finalize()\n"
    "local te = mhgu.get('weapon_type','testreg:type'); local we = mhgu.get('weapon','testreg:weapon'); local w2 = mhgu.get('weapon','testreg:weapon2'); local se = mhgu.get('style','testreg:style')\n"
    "local ids = content._icon_state_ids('GUI' .. string.char(92) .. 'testreg' .. string.char(92) .. 'icon') or {}\n"
    "rm.notify('wtype', string.format('%s|%s|%s|%d|%d|0x%x|0x%x|%s|%d|%d|%s|%s|%d|%s|%d|%d', te.def.name, we.def.name, we.values.type_ref, te.values.type_id, we.values.kind, we.values.base_id, we.values.piece_id, we.values.icon or '?', we.values.icon_slot or 0, w2.values.icon_slot or 0, we.values.style_ref or '?', w2.values.style_ref or '?', se.values.base_index, tostring(se.values.type_kinds['testreg:type']), #ids, (we.values.icon_from_type and 1 or 0) + (w2.values.icon_from_type and 1 or 0)))\n";

static const char *LUA_UI_FONT =
    "local h, e = rm.ui_font('@jetbrains', 20)\n"
    "if type(h) ~= 'number' then error('ui_font: ' .. tostring(e)) end\n"
    "local h2, e2 = rm.ui_font_raw(string.rep('x', 200), 14)\n"
    "if type(h2) ~= 'number' then error('ui_font_raw: ' .. tostring(e2)) end\n"
    "local h3, e3 = rm.ui_font('@nope', 12)\n"
    "if h3 then error('missing bundled font accepted') end\n"
    "local bad, berr = rm.ui_font_use(99)\n"
    "if bad then error('foreign font handle accepted') end\n"
    "if not rm.ui_font_use(h) then error('ui_font_use failed') end\n"
    "rm.ui_panel('Font Panel', function() rm.ui_text('font') end)\n"
    "rm.notify('ui-font', tostring(h) .. '/' .. tostring(h2) .. '/' .. tostring(e3 ~= nil))\n";

static const char *LUA_NET_LDN =
    "local s = assert(rm.net_ldn_status())\n"
    "assert(s.connected and s.local_ip == '169.254.1.1' and s.lag_compensation)\n"
    "rm.event('host.frame', function()\n"
    "  local status, err = rm.net_ldn_status()\n"
    "  if not status then assert(err) rm.notify('ldn', 'unbound') return end\n"
    "  rm.notify('ldn', tostring(status.connected)..'/'..tostring(status.lag_compensation)..'/'..status.local_ip)\n"
    "end)\n"
    "local h, e = rm.net_ldn_open(47350)\n"
    "if not h then error('net_ldn_open: ' .. tostring(e)) end\n"
    "local n = rm.net_ldn_send(h, 'hello')\n"
    "local data, ip, port = rm.net_ldn_recv(h, 64)\n"
    "local n2 = rm.net_ldn_sendto(h, '127.0.0.1', 1234, 'xy')\n"
    "local bad = rm.net_ldn_close(999)\n"
    "local ok = rm.net_ldn_close(h)\n"
    "rm.notify('net-ldn', table.concat({tostring(h), tostring(n), tostring(data), tostring(ip), tostring(port), tostring(n2), tostring(ok), tostring(bad)}, '/'))\n";

static const char *LUA_PROXY_API =
    "local h, e = rm.proxy_create('dummy-model')\n"
    "if not h then error('proxy_create: ' .. tostring(e)) end\n"
    "local m = rm.proxy_model(h)\n"
    "local r = rm.proxy_ready(h)\n"
    "local d = rm.proxy_draw(h, 0x1234)\n"
    "local bad = rm.proxy_create('')\n"
    "local ok = rm.proxy_destroy(h)\n"
    "local h2 = rm.proxy_create('x', {type=0x2325210, deps={{type=0x2324df0, name='dep'}}})\n"
    "local ok2 = h2 and rm.proxy_destroy(h2)\n"
    "rm.notify('proxy-api', table.concat({tostring(h), tostring(m ~= nil and m ~= 0), tostring(r), tostring(d), tostring(bad), tostring(ok), tostring(h2), tostring(ok2)}, '/'))\n";

static const char *LUA_CALL_POINT =
    "rm.event('host.frame', function()\n"
    "  local r, e = rm.call_point('game.model.draw', {1, 2, 3}, {original=true})\n"
    "  local r2, e2 = rm.call_point('game.model.draw', {7}, {original=false})\n"
    "  local bad, berr = rm.call_point('no.such.point', {})\n"
    "  local many, merr = rm.call_point('game.model.draw', {1,2,3,4,5,6,7,8,9})\n"
    "  rm.notify('call-point', table.concat({tostring(r), tostring(e), tostring(r2), tostring(e2), tostring(bad), tostring(many)}, '/'))\n"
    "end)\n";

// Raw full-frame call fixture: full r/stack/VFP frame against the synthetic game.item.effect raw fixture, plus
// original bypass of the registered BEFORE hook (direct and named call_point_raw).
static const char *LUA_GUEST_RAW =
    "local hook_count = 0\n"
    "local h, e = rm.hook('game.item.effect', rm.BEFORE, 0, function(call)\n"
    "  hook_count = hook_count + 1\n"
    "  rm.call_set_arg(call, 0, rm.call_arg(call, 0) + 0x100)\n"
    "end)\n"
    "if not h then error(e) end\n"
    "local function hex(v) return string.format('%x', v) end\n"
    "local bad = 0\n"
    "local function ck(c) if not c then bad = bad + 1 end end\n"
    "local function check_res(res, hooked)\n"
    "  ck(res.r[1] == (hooked and 0x111 or 0x11))\n"
    "  ck(res.r[2] == 0x22 and res.r[3] == 0x30C and res.r[4] == 0x7B)\n"
    "  ck(res.r12 == 0x12121005 and res.fpscr == 0x03000006)\n"
    "  ck(res.v[1] == 0x40E00000 and res.v[4] == 0x40B00000 and res.v[5] == 0)\n"
    "  ck(res.v[6] == 0x40308000 and res.v[33] == 0xEDCBA987 and res.v[64] == 0xC0DE0007)\n"
    "end\n"
    "rm.event('host.frame', function()\n"
    "  local ptr, pe = rm.guest_alloc(16)\n"
    "  if not ptr then error(pe) end\n"
    "  rm.guest_write_u32(ptr, 0x100)\n"
    "  rm.guest_write_u32(ptr + 4, 0x200)\n"
    "  local f = { r = {1, 2, ptr, 4}, stack = {0x10,0x20,0x30,0x40,0x1005,0x06,0x07,0x08,0x09,0x0A,0x0B,0x0C},\n"
    "    f = {1.5, 2.5, 3.0}, d = {[3] = 8.25}, v = {[33] = 0x12345678} }\n"
    "  local a = rm.guest_call_raw(0x4FAFC4, f)\n"
    "  local b = rm.call_point_raw('game.item.effect', f)\n"
    "  local c = rm.call_point_raw('game.item.effect', f, {original=false})\n"
    "  local d = rm.guest_call_raw(0x4FAFC4, f, {original=true})\n"
    "  check_res(a, true)\n"
    "  check_res(b, false)\n"
    "  check_res(c, true)\n"
    "  check_res(d, false)\n"
    "  local function expect_err(res, err, pat)\n"
    "    if not (res == nil and type(err) == 'string' and err:find(pat, 1, true) ~= nil) then bad = bad + 1; rm.log('error', 'raw err mismatch: '..tostring(err)) end\n"
    "  end\n"
    "  local e1, e1e = rm.guest_call_raw(0xDEADBEEF, f)\n"
    "  expect_err(e1, e1e, 'not a recompiled function entry')\n"
    "  local e2, e2e = rm.call_point_raw('no.such.point', f)\n"
    "  expect_err(e2, e2e, 'unknown named point')\n"
    "  local e3, e3e = rm.guest_call_raw(0x4FAFC4, {r = {1,2,3,4,5}})\n"
    "  expect_err(e3, e3e, 'frame.r keys')\n"
    "  local e4, e4e = rm.guest_call_raw(0x4FAFC4, 'nope')\n"
    "  expect_err(e4, e4e, 'frame must be a table')\n"
    "  local e5, e5e = rm.guest_call_raw(0x4FAFC4, f, 5)\n"
    "  expect_err(e5, e5e, 'opts must be a table')\n"
    "  local s1 = rm.guest_read_u32(ptr + 8)\n"
    "  local s2 = rm.guest_read_u32(ptr + 12)\n"
    "  rm.guest_free(ptr)\n"
    "  ck(s1 == 0x11 and s2 == 0x22)\n"
    "  ck(hook_count == 2)\n"
    "  rm.notify('guest-raw', table.concat({'bad='..bad, hex(a.r[1]), hex(b.r[1]), hex(a.r12), hex(b.fpscr), hex(a.v[1]),\n"
    "    hex(a.v[4]), hex(a.v[6]), hex(a.v[33]), hex(a.v[64]), tostring(s1), tostring(s2), tostring(hook_count)}, '/'))\n"
    "end)\n";

// P1 extended hook call frame: stack argument indexes >= 8 (mapped-checked), VFP raw words, r1-r3 results,
// repeated call_next caching and phase rules, plus original bypass via raw call.
static const char *LUA_FRAME_HOOK =
    "local checks, bad = 0, 0\n"
    "local function ck(c) checks = checks + 1; if not c then bad = bad + 1; rm.log('error', 'frame ck failed #'..checks) end end\n"
    "local function err_has(res, err, pat) return res == nil and type(err) == 'string' and err:find(pat, 1, true) ~= nil end\n"
    "local hh, he = rm.hook('game.hit', rm.BEFORE, 0, function(call)\n"
    "  ck(rm.call_arg(call, 8) == 0xABCD1234)\n"
    "  ck(rm.call_set_arg(call, 9, 0x55) == true)\n"
    "  ck(rm.call_arg(call, 9) == 0x55)\n"
    "  local v, e = rm.call_arg(call, 1028)\n"
    "  ck(err_has(v, e, 'not mapped'))\n"
    "  local s, se = rm.call_set_arg(call, 1028, 1)\n"
    "  ck(err_has(s, se, 'not mapped'))\n"
    "  local o, oe = rm.call_arg(call, 5000)\n"
    "  ck(err_has(o, oe, 'out of range'))\n"
    "  ck(rm.call_arg(call, 7) ~= nil)\n"
    "end)\n"
    "if not hh then error(he) end\n"
    "local h1, e1 = rm.hook('game.item.effect', rm.BEFORE, 10, function(call)\n"
    "  ck(rm.call_arg(call, 4) == 0x10)\n"
    "  ck(rm.call_arg(call, 10) == 0x07)\n"
    "  ck(rm.call_arg(call, 14) == 0x0B)\n"
    "  ck(rm.call_arg(call, 15) == 0x0C)\n"
    "  ck(rm.call_arg_vfp(call, 0) == 0x3FC00000)\n"
    "  ck(rm.call_arg_vfp(call, 1) == 0x40200000)\n"
    "  ck(rm.call_arg_vfp(call, 2) == 0x40400000)\n"
    "  ck(rm.call_arg_vfp(call, 63) == 0)\n"
    "  local rv, rve = rm.call_result_vfp(call, 0)\n"
    "  ck(err_has(rv, rve, 'not accessible'))\n"
    "  ck(rm.call_set_arg(call, 8, 0x2005) == true)\n"
    "  ck(rm.call_set_arg(call, 14, 0x0C) == true)\n"
    "  ck(rm.call_set_arg_vfp(call, 2, 0x40800000) == true)\n"
    "  local iv, ie = rm.call_arg_vfp(call, 64)\n"
    "  ck(err_has(iv, ie, 'range'))\n"
    "  local ov, oe = rm.call_arg(call, 5000)\n"
    "  ck(err_has(ov, oe, 'out of range'))\n"
    "end)\n"
    "if not h1 then error(e1) end\n"
    "local h2, e2 = rm.hook('game.item.effect', rm.AROUND, 10, function(call)\n"
    "  ck(rm.call_arg_vfp(call, 0) == 0x3FC00000)\n"
    "  ck(rm.call_set_result_vfp(call, 0, 0x12345678) == true)\n"
    "  rm.call_next(call)\n"
    "  ck(rm.call_result(call, 0) == 0x11)\n"
    "  ck(rm.call_result(call, 1) == 0x22)\n"
    "  ck(rm.call_result(call, 2) == 0x30C)\n"
    "  ck(rm.call_result(call, 3) == 0x7C)\n"
    "  ck(rm.call_result_vfp(call, 0) == 0x40D00000)\n"
    "  ck(rm.call_result_vfp(call, 3) == 0x40D00000)\n"
    "  ck(rm.call_result_vfp(call, 4) == 0x00000000)\n"
    "  ck(rm.call_result_vfp(call, 5) == 0x40308000)\n"
    "  ck(rm.call_result_vfp(call, 32) == 0xEDCBA987)\n"
    "  ck(rm.call_result_vfp(call, 63) == 0xC0DE0007)\n"
    "  local av, ae = rm.call_arg_vfp(call, 0)\n"
    "  ck(err_has(av, ae, 'not live'))\n"
    "  ck(rm.call_set_result(call, 0x122, 1) == true)\n"
    "  ck(rm.call_set_result(call, 0x130C, 2) == true)\n"
    "  ck(rm.call_set_result(call, 0x1007C, 3) == true)\n"
    "  ck(rm.call_set_result_vfp(call, 0, 0x40900000) == true)\n"
    "  ck(rm.call_set_result_vfp(call, 63, 0xCAFEBABE) == true)\n"
    "  ck(rm.call_next(call) == nil)\n"
    "  ck(rm.call_result(call, 0) == 0x11)\n"
    "  ck(rm.call_result(call, 1) == 0x22)\n"
    "  ck(rm.call_result(call, 2) == 0x30C)\n"
    "  ck(rm.call_result(call, 3) == 0x7C)\n"
    "  ck(rm.call_result_vfp(call, 0) == 0x40D00000)\n"
    "  ck(rm.call_result_vfp(call, 63) == 0xCAFEBABE)\n"
    "  ck(rm.call_set_result(call, 0x122, 1) == true)\n"
    "  ck(rm.call_set_result(call, 0x130C, 2) == true)\n"
    "  ck(rm.call_set_result(call, 0x1007C, 3) == true)\n"
    "  ck(rm.call_set_result_vfp(call, 0, 0x40900000) == true)\n"
    "end)\n"
    "if not h2 then error(e2) end\n"
    "local h3, e3 = rm.hook('game.item.effect', rm.AFTER, 10, function(call)\n"
    "  local av, ae = rm.call_arg_vfp(call, 0)\n"
    "  ck(err_has(av, ae, 'not live'))\n"
    "  ck(rm.call_result(call, 0) == 0x11)\n"
    "  ck(rm.call_result(call, 1) == 0x122)\n"
    "  ck(rm.call_result(call, 2) == 0x130C)\n"
    "  ck(rm.call_result(call, 3) == 0x1007C)\n"
    "  ck(rm.call_result_vfp(call, 0) == 0x40900000)\n"
    "  ck(rm.call_result_vfp(call, 63) == 0xCAFEBABE)\n"
    "  ck(rm.call_set_result(call, 0x1011, 0) == true)\n"
    "  ck(rm.call_set_result_vfp(call, 63, 0xDEADBEEF) == true)\n"
    "end)\n"
    "if not h3 then error(e3) end\n"
    "rm.event('host.frame', function()\n"
    "  local ptr, pe = rm.guest_alloc(16)\n"
    "  if not ptr then error(pe) end\n"
    "  rm.guest_write_u32(ptr, 0x100)\n"
    "  rm.guest_write_u32(ptr + 4, 0x200)\n"
    "  local f = { r = {1, 2, ptr, 4}, stack = {0x10,0x20,0x30,0x40,0x1005,0x06,0x07,0x08,0x09,0x0A,0x0B,0x0C},\n"
    "    f = {1.5, 2.5, 3.0}, d = {[3] = 8.25}, v = {[33] = 0x12345678} }\n"
    "  local res = rm.guest_call_raw(0x4FAFC4, f)\n"
    "  local function hex(v) return string.format('%x', v) end\n"
    "  rm.guest_free(ptr)\n"
    "  rm.notify('frame-hook', table.concat({'bad='..bad, 'n='..checks, hex(res.r[1]), hex(res.r[2]), hex(res.r[3]), hex(res.r[4]), hex(res.r12), hex(res.fpscr), hex(res.v[1]), hex(res.v[4]), hex(res.v[5]), hex(res.v[6]), hex(res.v[33]), hex(res.v[64])}, '/'))\n"
    "end)\n";

static const char *LUA_SHADER_SCRIPT =
    "local h1 = rm.shader_patch(1, 0x11111111, 'color = vec4(1.0)', 'color = vec4(0.0)')\n"
    "local h2 = rm.shader_override(0, 0x22222222, 'void main(){return;}')\n"
    "local h3 = rm.shader_patch(1, 0, 'TAG', 'OK', {all=true})\n"
    "local bad1 = rm.shader_patch(9, 0x11111111, 'x', 'y')\n"
    "local bad2 = rm.shader_patch(1, 0x11111111, '', 'y')\n"
    "local bad3 = rm.shader_override(1, 0x11111111, '')\n"
    "rm.event('host.frame', function()\n"
    "  local c1 = rm.shader_clear(h1)\n"
    "  rm.shader_clear(h2)\n"
    "  rm.shader_clear(h3)\n"
    "  local c2 = rm.shader_clear(h1)\n"
    "  local c3 = rm.shader_clear(999)\n"
    "  rm.notify('shader-script', table.concat({tostring(h1), tostring(h2), tostring(h3), tostring(bad1), tostring(bad2), tostring(bad3), tostring(c1), tostring(c2), tostring(c3)}, '/'))\n"
    "end)\n";

static const char *LUA_REG_ID_A =
    "local mhgu = assert(load(rm.asset_read('lib/mhgu.lua')))()\n"
    "mhgu.weapon('id-a:blade', {name='A', kind=7, data_id=0x7f40, icon='icon'})\n"
    "mhgu.finalize()\n"
    "local w = mhgu.get('weapon','id-a:blade')\n"
    "rm.notify('regid', string.format('a id=0x%x icon=%d', w.values.piece_id, w.values.icon_slot or 0))\n";

static const char *LUA_REG_ID_B =
    "local mhgu = assert(load(rm.asset_read('lib/mhgu.lua')))()\n"
    "mhgu.weapon('id-b:blade', {name='B', kind=7, data_id=0x7f40})\n"
    "mhgu.finalize()\n"
    "local w = mhgu.get('weapon','id-b:blade')\n"
    "rm.notify('regid', string.format('b id=0x%x', w.values.piece_id))\n";

static const char *LUA_REG_AUTO_A =
    "local mhgu = assert(load(rm.asset_read('lib/mhgu.lua')))()\n"
    "mhgu.weapon('auto-a:blade', {name='AA', kind=7})\n"
    "mhgu.finalize()\n"
    "local w = mhgu.get('weapon','auto-a:blade')\n"
    "rm.guest_write_u32(0x12010020, w.values.piece_id)\n"
    "rm.notify('regauto', string.format('auto-a id=0x%x', w.values.piece_id))\n";

static const char *LUA_REG_AUTO_B =
    "local mhgu = assert(load(rm.asset_read('lib/mhgu.lua')))()\n"
    "mhgu.weapon('auto-b:blade', {name='BB', kind=7})\n"
    "mhgu.finalize()\n"
    "local w = mhgu.get('weapon','auto-b:blade')\n"
    "rm.guest_write_u32(0x12010024, w.values.piece_id)\n"
    "rm.notify('regauto', string.format('auto-b id=0x%x', w.values.piece_id))\n";

static const char *LUA_REG_RANGE =
    "local mhgu = assert(load(rm.asset_read('lib/mhgu.lua')))()\n"
    "local wr, mr = mhgu.WEAPON_ID_RANGE, mhgu.METADATA_AUTO_RANGE\n"
    "local wf, mf = 0, 0\n"
    "for i = wr[1], 0x7fff do if rm.content_claim('weapon_piece', i) then wf = wf + 1 end end\n"
    "for i = mr[1], 0x7fff do if rm.content_claim('item', i) then mf = mf + 1 end end\n"
    "local wex = (rm.content_claim('weapon_piece', 0xfffe) and true or false) and (rm.content_claim('weapon_piece', 0xffff) and true or false)\n"
    "local iex = rm.content_claim('item', 0xffff) and true or false\n"
    "local hi_ok = pcall(rm.content_claim, 'weapon_piece', 0x10000)\n"
    "local icon_ok, icon_err = rm.content_claim('icon_slot', 256)\n"
    "local style_ok, style_err = rm.content_claim('style_id', 9)\n"
    "mhgu.weapon('range:blade', {name='Range Blade', kind=7})\n"
    "mhgu.item('range:item', {name='Range Item'})\n"
    "mhgu.finalize()\n"
    "local w = mhgu.get('weapon', 'range:blade')\n"
    "local item_id = 0\n"
    "for _, row in ipairs(rm.content_list('item')) do if row.owner == 'registry-range' then item_id = row.id end end\n"
    "rm.notify('regrange', string.format('ranges=%x-%x/%x-%x fill=%d/%d explicit=%s/%s item=0x%x w=0x%x hi=%s icon256=%s style9=%s', wr[1], wr[2], mr[1], mr[2], wf, mf, tostring(wex), tostring(iex), item_id, w.values.piece_id, tostring(hi_ok), tostring(icon_ok ~= nil), tostring(style_ok ~= nil)))\n";

static const char *LUA_REG_ON_HIT =
    "local mhgu = assert(load(rm.asset_read('lib/mhgu.lua')))()\n"
    "mhgu.style('onhit:style', {name='OnHit', base='guild', apply=false, kinds={7},\n"
    "  on_hit=function(ctx, call) rm.call_set_result(call, 777); rm.guest_write_u32(0x12010030, 1) end})\n"
    "mhgu.weapon('onhit:blade', {name='OnHit Blade', kind=7, base_id=1, data_id=0x7f50, style='onhit:style'})\n"
    "mhgu.finalize()\n"
    "local done = false\n"
    "rm.hook('game.hit', rm.BEFORE, 10, function()\n"
    "  if not done then done = true; local ok, info = mhgu.equip('onhit:blade'); rm.log('info', 'onhit: equip='..tostring(ok)..' err='..tostring(info)) end\n"
    "end)\n";

static const char *LUA_REG_INST_FREE =
    "local list = rm.instance_list('weapon_piece')\n"
    "rm.notify('instfree', #list == 0 and 'empty' or ('leak ' .. tostring(#list)))\n";

static const char *LUA_REG_INSTANCES =
    "local mhgu = assert(load(rm.asset_read('lib/mhgu.lua')))()\n"
    "mhgu.weapon('inst:blade', {name='Instance Blade', kind=14, base_id=0x67, data_id=0x7f72})\n"
    "mhgu.finalize()\n"
    "local a, ea = mhgu.give('inst:blade', {level=3, meta='{\"rank\":\"rare\"}'})\n"
    "local b, eb = mhgu.give('inst:blade', {level=1})\n"
    "rm.guest_write_u32(0x12010050, a or 0); rm.guest_write_u32(0x12010054, b or 0)\n"
    "local up = a and rm.instance_update(a, 3, '{\"rank\":\"rare\",\"upgraded\":true}') or nil\n"
    "rm.notify('reginst', (a and b and up) and 'ok' or ('err a='..tostring(ea)..' b='..tostring(eb)..' up='..tostring(up)))\n";

static const char *LUA_REG_INSTANCE_MANY =
    "assert(rm.content_claim('custom',0x7000))\n"
    "local last\n"
    "for i=1,65537 do last = rm.instance_create('custom',0x7000,0) end\n"
    "local n=0; for _ in ipairs(rm.instance_list('custom')) do n=n+1 end\n"
    "rm.notify('instmany', (n==65537 and last==65537) and 'ok' or ('bad n='..n..' last='..tostring(last)))\n";

static const char *LUA_REG_INSTANCE_READER =
    "local ok, err = pcall(function()\n"
    "  local list = rm.instance_list('weapon_piece')\n"
    "  if #list == 0 then rm.notify('reginstread', 'empty'); return end\n"
    "  local f3, f1 = nil, nil\n"
    "  for _, r in ipairs(list) do if r.kind == 'weapon_piece' and r.content_id == 0x7f72 then\n"
    "    if r.level == 3 then f3 = r elseif r.level == 1 then f1 = r end end end\n"
    "  local good = f3 and f1 and f3.owner == 'registry-instances' and f3.meta:find('\"upgraded\":true', 1, true) ~= nil\n"
    "    and f1.meta:find('\"level\":1', 1, true) ~= nil\n"
    "  local u = f3 and rm.instance_update(f3.id, 9, 'x') or nil\n"
    "  local d = f3 and rm.instance_delete(f3.id) or nil\n"
    "  local g = f3 and rm.instance_get(f3.id) or nil\n"
    "  local ov = (u == nil) and (d == nil) and g and g.id == f3.id and g.owner == 'registry-instances' and g.level == 3\n"
    "  rm.notify('reginstread', (good and ov) and 'ok' or ('bad good='..tostring(good)..' ov='..tostring(ov)..' n='..tostring(#list)))\n"
    "end)\n"
    "if not ok then rm.notify('reginstread', 'error=' .. tostring(err)) end\n";

static const char *LUA_REG_NATIVE_FREE =
    "local mhgu = assert(load(rm.asset_read('lib/mhgu.lua')))()\n"
    "mhgu.weapon('nativefree:blade', {name='Free After Native', kind=7, base_id=1, data_id=0x7f71})\n"
    "mhgu.finalize()\n"
    "rm.notify('nativefree', 'ok')\n";

static const char *LUA_REG_NATIVE_META =
    "local mhgu = assert(load(rm.asset_read('lib/mhgu.lua')))()\n"
    "mhgu.weapon('nativemeta:blade', {name='Native Meta Blade', kind=7, base_id=1, data_id=0x7f70})\n"
    "mhgu.finalize()\n"
    "rm.notify('nativemeta', 'ok')\n";

static const char *LUA_REG_TRADE =
    "local mhgu = assert(load(rm.asset_read('lib/mhgu.lua')))()\n"
    "mhgu.item('trade:ore', {name='Trade Ore'})\n"
    "mhgu.weapon('trade:blade', {name='Trade Blade', kind=14, base_id=0x67, data_id=0x7f60,\n"
    "  obtain={box={level=3}, shop={price=58000, rank=3}, forge={materials={{item='extras:potion', qty=3}}}, upgrade={}, derive={}}})\n"
    "mhgu.recipe('trade:blade_shop', {kind='shop', content_id=0x7020, target='trade:blade', price=58000})\n"
    "mhgu.recipe('trade:blade_forge', {kind='forge', content_id=0x7021, target='trade:blade',\n"
    "  materials={{item='trade:ore', qty=2}, {item=0x7001, qty=1}}, price=1000})\n"
    "mhgu.finalize()\n"
    "rm.notify('regtrade', 'defs ok')\n";

static const char *LUA_REG_TRADE_BAD =
    "local mhgu = assert(load(rm.asset_read('lib/mhgu.lua')))()\n"
    "mhgu.weapon('tradebad:blade', {name='Bad', kind=14, base_id=0x67, data_id=0x7f61, obtain={shop={price=-1}}})\n"
    "mhgu.finalize()\n";

static const char *LUA_REG_SWITCH =
    "local mhgu = assert(load(rm.asset_read('lib/mhgu.lua')))()\n"
    "mhgu.weapon('switch:a', {name='Switch A', class='gs', base_id=1, data_id=0x7f56})\n"
    "mhgu.weapon('switch:b', {name='Switch B', class='gs', base_id=1, data_id=0x7f57})\n"
    "mhgu.finalize()\n"
    "local done = nil\n"
    "rm.hook('game.hit', rm.BEFORE, 10, function()\n"
    "  local want = rm.guest_read_u32(0x12010060)\n"
    "  if want ~= done then done = want; local ok, e = mhgu.equip(want == 1 and 'switch:b' or 'switch:a'); if not ok then rm.log('error', 'switch equip failed: ' .. tostring(e)) end end\n"
    "end)\n";

static const char *LUA_REG_RECIPE_BAD =
    "local mhgu = assert(load(rm.asset_read('lib/mhgu.lua')))()\n"
    "mhgu.recipe('recipebad:shop', {kind='shop', target='recipebad:missing'})\n"
    "mhgu.finalize()\n";

static const char *LUA_REG_TRADE_READER =
    "local ok, err = pcall(function()\n"
    "  local wmeta, fmeta, smeta = nil, nil, nil\n"
    "  for _, r in ipairs(rm.content_list('weapon_piece')) do if r.id == 0x7f60 then wmeta = r.meta end end\n"
    "  local f, fo = rm.content_meta_get('recipe', 0x7021); if f and fo == 'registry-trade' then fmeta = f end\n"
    "  local s, so = rm.content_meta_get('recipe', 0x7020); if s and so == 'registry-trade' then smeta = s end\n"
    "  local good = wmeta and wmeta:find('\"obtain\":{\"box\":{\"level\":3},\"shop\":{\"price\":58000,\"rank\":3},\"forge\":{\"materials\":[{\"item\":\"extras:potion\",\"qty\":3}]},\"upgrade\":{},\"derive\":{}}', 1, true) ~= nil\n"
    "    and fmeta and fmeta:find('\"recipe_kind\":\"forge\"', 1, true) and fmeta:find('\"target\":\"trade:blade\"', 1, true)\n"
    "    and fmeta:find('\"materials\":[{\"item\":\"trade:ore\",\"qty\":2},{\"item\":28673,\"qty\":1}]', 1, true)\n"
    "    and fmeta:find('\"price\":1000', 1, true)\n"
    "    and smeta and smeta:find('\"recipe_kind\":\"shop\"', 1, true) and smeta:find('\"target\":\"trade:blade\"', 1, true) and smeta:find('\"price\":58000', 1, true)\n"
    "  rm.notify('regtrade', (good and 'ok' or 'bad') .. ' w=' .. tostring(wmeta ~= nil) .. ' f=' .. tostring(fmeta ~= nil) .. ' s=' .. tostring(smeta ~= nil))\n"
    "end)\n"
    "if not ok then rm.notify('regtrade', 'error=' .. tostring(err)) end\n";

static const char *LUA_REG_EXTRAS =
    "local mhgu = assert(load(rm.asset_read('lib/mhgu.lua')))()\n"
    "mhgu.item('extras:potion', {name='Test Potion', content_id=0x7010, category='material', price=120, stack=99})\n"
    "mhgu.equipment('extras:helm', {name='Test Helm', slot='head', defense=42, rarity=4, slots=2})\n"
    "mhgu.recipe('extras:potion_shop', {kind='shop', content_id=0x7011, item='extras:potion', price=120})\n"
    "mhgu.trait('extras:atk', {name='Test Trait', kind='attack', level=2, duration=30})\n"
    "mhgu.monster('extras:m', {name='Test Monster'})\n"
    "mhgu.quest('extras:q', {name='Test Quest'})\n"
    "mhgu.map('extras:map', {name='Test Map'})\n"
    "mhgu.finalize()\n"
    "rm.notify('regextra', 'defs ok')\n";

static const char *LUA_REG_EXTRAS_DUP =
    "local mhgu = assert(load(rm.asset_read('lib/mhgu.lua')))()\n"
    "mhgu.item('extras-dup:potion', {name='Dup Potion', content_id=0x7010})\n"
    "mhgu.finalize()\n";

static const char *LUA_REG_EXTRAS_READER =
    "local ok, err = pcall(function()\n"
    "  local function one(kind) local l = rm.content_list(kind); return l[1], #l end\n"
    "  local item = one('item'); local equip = one('equipment'); local trait = one('trait')\n"
    "  local monster = one('monster'); local quest = one('quest'); local map = one('map'); local recipe = one('recipe')\n"
    "  local good = item and item.id == 0x7010 and item.meta:find('\"content_id\":28688', 1, true) and item.meta:find('\"id\":\"extras:potion\"', 1, true)\n"
    "    and item.meta:find('\"category\":\"material\"', 1, true) and item.meta:find('\"price\":120', 1, true) and item.meta:find('\"stack\":99', 1, true)\n"
    "    and equip.meta:find('\"slot\":\"head\"', 1, true) and equip.meta:find('\"defense\":42', 1, true)\n"
    "    and equip.meta:find('\"rarity\":4', 1, true) and equip.meta:find('\"slots\":2', 1, true)\n"
    "    and trait.meta:find('\"kind\":\"attack\"', 1, true) and trait.meta:find('\"level\":2', 1, true) and trait.meta:find('\"duration\":30', 1, true)\n"
    "    and equip and equip.id == 0x7000 and trait and trait.id == 0x7000 and monster and monster.id == 0x7000\n"
    "    and quest and quest.id == 0x7000 and map and map.id == 0x7000\n"
    "    and recipe and recipe.id == 0x7011 and recipe.meta:find('\"recipe_kind\":\"shop\"', 1, true) and recipe.meta:find('\"price\":120', 1, true)\n"
    "  rm.notify('regextra', (good and 'ok' or 'bad') .. string.format(' item=0x%x equip=0x%x trait=0x%x recipe=0x%x', item and item.id or 0, equip and equip.id or 0, trait and trait.id or 0, recipe and recipe.id or 0))\n"
    "end)\n"
    "if not ok then rm.notify('regextra', 'error=' .. tostring(err)) end\n";

// U28a: 8 catalog-only kinds use host-side u32 IDs (0x100..0xffffffff; custom 1..0xffffffff). Every claim keeps the
// full value through content_meta / content_meta_get / content_list / instance_*; guest-bound kinds keep their
// u16 ranges and still reject >0xffff with a range error. U29 raises icon_slot to u16 128..65535 (capability
// 0x0004 = 1/1): 256..65535 are valid claims/instances and 0x10000 is still rejected. mhgu.lua explicit metadata
// content_id is aligned to 0x100..0xffffffff while its auto range stays the legacy 0x7000..0xffff.
static const char *LUA_U28A_CATALOG =
    "local mhgu = assert(load(rm.asset_read('lib/mhgu.lua')))()\n"
    "local function m(kind, id) return '{\"id\":\"u28a:' .. kind .. '\",\"n\":' .. string.format('%d', id) .. '}' end\n"
    "local raw = {\n"
    "  { 'item', 0x12345678 }, { 'item', 0xfffffffe },\n"
    "  { 'equipment', 0x10001 },\n"
    "  { 'trait', 0x80000000 },\n"
    "  { 'monster', 0xdeadbeef },\n"
    "  { 'quest', 0x7fffffff },\n"
    "  { 'map', 0x10001 },\n"
    "  { 'recipe', 0xfffffffd },\n"
    "  { 'custom', 0xffff0000 }, { 'custom', 0xfffffffe }, { 'custom', 0x12345678 },\n"
    "}\n"
    "for _, v in ipairs(raw) do\n"
    "  assert(rm.content_claim(v[1], v[2]), 'claim ' .. v[1] .. ' ' .. string.format('0x%x', v[2]))\n"
    "  assert(rm.content_meta(v[1], v[2], m(v[1], v[2])), 'meta ' .. v[1])\n"
    "end\n"
    "-- Auto allocation uses the full catalog u32 range and returns the exact ID.\n"
    "assert(rm.content_alloc('trait', 0x10000000, 0x10000002) == 0x10000000)\n"
    "assert(rm.content_alloc('trait', 0x10000000, 0x10000002) == 0x10000001)\n"
    "assert(rm.content_alloc('trait', 0x10000000, 0x10000002) == 0x10000002)\n"
    "local ex1, exerr = rm.content_alloc('trait', 0x10000000, 0x10000002)\n"
    "assert(ex1 == nil and exerr:find('exhausted', 1, true), tostring(exerr))\n"
    "for _, id in ipairs({ 0x10000000, 0x10000001, 0x10000002 }) do assert(rm.content_meta('trait', id, m('trait', id))) end\n"
    "-- 0xffffffff is a valid catalog ID; allocating the last u32 value must not wrap, and a repeat reports exhausted.\n"
    "assert(rm.content_alloc('custom', 0xffffffff, 0xffffffff) == 0xffffffff)\n"
    "assert(rm.content_meta('custom', 0xffffffff, '{\"id\":\"u28a:custom:max\"}'))\n"
    "local ex2, exerr2 = rm.content_alloc('custom', 0xffffffff, 0xffffffff)\n"
    "assert(ex2 == nil and exerr2:find('exhausted', 1, true), tostring(exerr2))\n"
    "-- mhgu.lua explicit content_id limit is aligned to u32: item/equipment/recipe >0xffff.\n"
    "mhgu.item('u28a:mhgu_item', { name='U28A Item', content_id=0x10000 })\n"
    "mhgu.equipment('u28a:mhgu_equip', { name='U28A Equip', content_id=0x12345678 })\n"
    "mhgu.recipe('u28a:mhgu_recipe', { kind='shop', content_id=0xabcd1234, item='u28a:mhgu_item', price=10 })\n"
    "mhgu.finalize()\n"
    "-- content_list / content_meta_get return every full u32 ID (no 16-bit truncation); same numeric ID in\n"
    "-- different kinds stays a separate namespace.\n"
    "local expected = { item={0x10000,0x12345678,0xfffffffe}, equipment={0x10001,0x12345678}, trait={0x80000000,0x10000000,0x10000001,0x10000002}, monster={0xdeadbeef}, quest={0x7fffffff}, map={0x10001}, recipe={0xfffffffd,0xabcd1234}, custom={0xffff0000,0xfffffffe,0x12345678,0xffffffff} }\n"
    "for kind, ids in pairs(expected) do\n"
    "  local rows = rm.content_list(kind)\n"
    "  assert(#rows == #ids, kind .. ' count=' .. tostring(#rows))\n"
    "  for _, id in ipairs(ids) do\n"
    "    local row\n"
    "    for _, r in ipairs(rows) do if r.id == id then row = r end end\n"
    "    assert(row and row.owner == 'registry-u28a', kind .. ' list ' .. string.format('0x%x', id))\n"
    "    local meta, owner = rm.content_meta_get(kind, id)\n"
    "    assert(meta and owner == 'registry-u28a', kind .. ' get ' .. string.format('0x%x', id))\n"
    "    if id == 0x10000 and kind == 'item' then assert(meta:find('\"content_id\":65536', 1, true) and meta:find('\"id\":\"u28a:mhgu_item\"', 1, true), meta)\n"
    "    elseif id == 0x12345678 and kind == 'equipment' then assert(meta:find('\"content_id\":305419896', 1, true) and meta:find('\"id\":\"u28a:mhgu_equip\"', 1, true), meta)\n"
    "    elseif id == 0xabcd1234 and kind == 'recipe' then assert(meta:find('\"content_id\":2882343476', 1, true) and meta:find('\"id\":\"u28a:mhgu_recipe\"', 1, true), meta)\n"
    "    elseif id == 0xffffffff and kind == 'custom' then assert(meta == '{\"id\":\"u28a:custom:max\"}', meta)\n"
    "    else assert(meta == m(kind, id), meta) end\n"
    "  end\n"
    "end\n"
    "local dup, duperr = rm.content_claim('item', 0x12345678)\n"
    "assert(dup == nil and duperr:find('already claimed', 1, true) and duperr:find('0x12345678', 1, true), tostring(duperr))\n"
    "-- Instances accept catalog content IDs >0xffff and return the full u32 content_id (0xffffffff included).\n"
    "local i1 = assert(rm.instance_create('item', 0xfffffffe, 2, '{\"u28a\":\"item\"}'))\n"
    "local g1 = assert(rm.instance_get(i1))\n"
    "assert(g1.kind == 'item' and g1.content_id == 0xfffffffe and g1.level == 2 and g1.meta == '{\"u28a\":\"item\"}' and g1.owner == 'registry-u28a')\n"
    "local i2 = assert(rm.instance_create('custom', 0xffffffff, 1))\n"
    "local i3 = assert(rm.instance_create('trait', 0x10000002, 0, '{}'))\n"
    "local g2 = assert(rm.instance_get(i2)); assert(g2.kind == 'custom' and g2.content_id == 0xffffffff and g2.level == 1)\n"
    "local cl = rm.instance_list('custom'); assert(#cl == 1 and cl[1].id == i2 and cl[1].content_id == 0xffffffff)\n"
    "local il = rm.instance_list('item'); assert(#il == 1 and il[1].id == i1 and il[1].content_id == 0xfffffffe)\n"
    "local tl = rm.instance_list('trait'); assert(#tl == 1 and tl[1].id == i3 and tl[1].content_id == 0x10000002)\n"
    "-- Guest-bound kinds: valid u16 limits and the 0xffff sentinel still work; >0xffff is rejected. U29: icon_slot\n"
    "-- accepts 128..65535 (256 and 0xffff included), so only 0x10000 is out of range.\n"
    "assert(rm.content_claim('weapon_piece', 0x7f80) and rm.content_claim('weapon_piece', 0xffff))\n"
    "assert(rm.content_meta('weapon_piece', 0xffff, '{\"id\":\"u28a:wp:ffff\"}'))\n"
    "assert(rm.content_claim('style_id', 0xffff) and rm.content_claim('model_id', 0xffff) and rm.content_claim('weapon_type', 0x10000 - 1))\n"
    "assert(rm.content_claim('icon_slot', 255) and rm.content_claim('icon_slot', 256) and rm.content_claim('icon_slot', 0xffff))\n"
    "assert(rm.content_meta('icon_slot', 0xffff, '{\"id\":\"u29:icon16\"}'))\n"
    "local function claim_err(kind, id)\n"
    "  local ok, err = rm.content_claim(kind, id)\n"
    "  assert(ok == nil and type(err) == 'string' and err:find('outside', 1, true), kind .. ' accepted 0x' .. string.format('%x', id) .. ': ' .. tostring(err))\n"
    "  return err\n"
    "end\n"
    "local e1 = claim_err('weapon_piece', 0x10000); assert(e1:find('65535', 1, true), e1)\n"
    "claim_err('weapon', 0x10000); claim_err('style_id', 0x10000); claim_err('style', 0x10000)\n"
    "claim_err('model_id', 0x10000); claim_err('weapon_type', 0x10000); claim_err('icon_slot', 0x10000)\n"
    "for _, k in ipairs({ 'weapon_piece', 'style_id', 'model_id', 'weapon_type', 'icon_slot' }) do\n"
    "  local id, err = rm.content_alloc(k, 0x10000, 0x10001)\n"
    "  assert(id == nil and type(err) == 'string' and err:find('empty range', 1, true), k .. ' alloc: ' .. tostring(err))\n"
    "end\n"
    "local m1, m2 = rm.content_meta_get('weapon_piece', 0x10000); assert(m1 == nil and m2 == nil)\n"
    "local cm, cmerr = rm.content_meta('weapon_piece', 0x10000, '{}')\n"
    "assert(cm == nil and cmerr:find('invalid args', 1, true), tostring(cmerr))\n"
    "local ic1, ie1 = rm.instance_create('weapon_piece', 0x10000, 0)\n"
    "assert(ic1 == nil and ie1:find('invalid kind/content', 1, true), tostring(ie1))\n"
    "local ic2, ie2 = rm.instance_create('style_id', 0x10000, 0)\n"
    "assert(ic2 == nil and ie2:find('invalid kind/content', 1, true), tostring(ie2))\n"
    "local ic3, ie3 = rm.instance_create('icon_slot', 0x10000, 0)\n"
    "assert(ic3 == nil and ie3:find('invalid kind/content', 1, true), tostring(ie3))\n"
    "-- U29: an icon_slot instance above 255 carries the full u16 slot (0xffff) and a u16 slot (256).\n"
    "local i5 = assert(rm.instance_create('icon_slot', 0xffff, 0, '{\"u29\":\"icon\"}'))\n"
    "local g5 = assert(rm.instance_get(i5)); assert(g5.kind == 'icon_slot' and g5.content_id == 0xffff)\n"
    "local i6 = assert(rm.instance_create('icon_slot', 256, 0)); assert(rm.instance_get(i6).content_id == 256)\n"
    "-- Catalog IDs still work for instances; values outside u32 / unclaimed catalog IDs are rejected.\n"
    "local i4 = assert(rm.instance_create('map', 0x10001, 0)); assert(rm.instance_get(i4).content_id == 0x10001)\n"
    "local a1, ae1 = rm.content_claim('item', -1); assert(a1 == nil and ae1:find('0..0xffffffff', 1, true), tostring(ae1))\n"
    "local a2, ae2 = rm.content_claim('item', 0x100000000); assert(a2 == nil and ae2:find('0..0xffffffff', 1, true), tostring(ae2))\n"
    "local al, ale = rm.content_alloc('item', 0, 0x100000000); assert(al == nil and ale:find('0..0xffffffff', 1, true), tostring(ale))\n"
    "local am, ame = rm.content_meta('item', 0x100000000, '{}'); assert(am == nil and ame:find('0..0xffffffff', 1, true), tostring(ame))\n"
    "local ag, age = rm.content_meta_get('item', 0x100000000); assert(ag == nil and age:find('0..0xffffffff', 1, true), tostring(age))\n"
    "local ii, iie = rm.instance_create('item', 0x100000000, 0); assert(ii == nil and iie:find('0..0xffffffff', 1, true), tostring(iie))\n"
    "local iu, iue = rm.instance_create('item', 0x10001, 0); assert(iu == nil and iue:find('not registered', 1, true), tostring(iue))\n"
    "rm.guest_write_u32(0x12010080, 1)\n"
    "rm.notify('u28a-complete', 'ok')\n";

// U28a conflict/release with >0xffff IDs: A owns item 0x12345678; B's same-kind claim conflicts (first claim wins,
// full ID in the error) while the same numeric ID in equipment is a separate namespace; after A unloads B claims it.
static const char *LUA_U28A_CLAIM_A =
    "assert(rm.content_claim('item', 0x12345678))\n"
    "assert(rm.content_meta('item', 0x12345678, '{\"id\":\"u28a:a\"}'))\n";

static const char *LUA_U28A_CLAIM_B =
    "local ok, err = rm.content_claim('item', 0x12345678)\n"
    "if ok then\n"
    "  assert(rm.content_meta('item', 0x12345678, '{\"id\":\"u28a:b\"}'))\n"
    "  rm.guest_write_u32(0x12010090, 1)\n"
    "else\n"
    "  assert(type(err) == 'string' and err:find('already claimed', 1, true) and err:find('0x12345678', 1, true), tostring(err))\n"
    "  local meta, owner = rm.content_meta_get('item', 0x12345678)\n"
    "  assert(meta == '{\"id\":\"u28a:a\"}' and owner == 'u28a-claim-a', tostring(meta) .. '/' .. tostring(owner))\n"
    "  rm.guest_write_u32(0x12010090, 2)\n"
    "end\n"
    "assert(rm.content_claim('equipment', 0x12345678))\n"
    "assert(rm.content_meta('equipment', 0x12345678, '{\"id\":\"u28a:b:equip\"}'))\n"
    "rm.notify('u28a-claim-b', 'ok')\n";

// mhgu.lua metadata content_id upper bound: 0x100000000 is rejected, 0xffffffff is accepted.
static const char *LUA_U28A_BAD =
    "local mhgu = assert(load(rm.asset_read('lib/mhgu.lua')))()\n"
    "mhgu.item('u28a:bad', { name='Too Big', content_id=0x100000000 })\n"
    "mhgu.finalize()\n";

static const char *LUA_U28A_MHGU_MAX =
    "local mhgu = assert(load(rm.asset_read('lib/mhgu.lua')))()\n"
    "mhgu.item('u28a:max', { name='Max Item', content_id=0xffffffff })\n"
    "mhgu.finalize()\n";

static const char *LUA_REG_ARTS =
    "local mhgu = assert(load(rm.asset_read('lib/mhgu.lua')))()\n"
    "mhgu.style('arts:style', {name='ArtsTwo', base='valor', apply=false, kinds={7}, art_slots=2})\n"
    "mhgu.weapon('arts:blade', {name='Arts Blade', kind=7, base_id=1, data_id=0x7f52, style='arts:style'})\n"
    "mhgu.finalize()\n"
    "local done = false\n"
    "rm.hook('game.hit', rm.BEFORE, 10, function() if not done then done = true; mhgu.equip('arts:blade') end end)\n";

static const char *LUA_REG_COMMANDS =
    "local mhgu = assert(load(rm.asset_read('lib/mhgu.lua')))()\n"
    "rm.guest_write_u32(0x12010070, 0)\n"
    "mhgu.style('cmd:style', {name='Cmd', base='guild', apply=false, kinds={7},\n"
    "  commands={{id='x', buttons={'Pad X'}, handler=function(ctx)\n"
    "    local n = rm.guest_read_u32(0x12010070) or 0\n"
    "    rm.guest_write_u32(0x12010070, n + 1)\n"
    "  end}}})\n"
    "mhgu.weapon('cmd:blade', {name='Cmd Blade', kind=7, base_id=1, data_id=0x7f55, style='cmd:style'})\n"
    "mhgu.finalize()\n"
    "local done = false\n"
    "rm.hook('game.hit', rm.BEFORE, 10, function() if not done then done = true; mhgu.equip('cmd:blade') end end)\n";

static const char *LUA_REG_EXTRAS_BAD =
    "local mhgu = assert(load(rm.asset_read('lib/mhgu.lua')))()\n"
    "mhgu.equipment('extrasbad:helm', {name='Bad Helm', slots=9})\n"
    "mhgu.finalize()\n";

static const char *LUA_REG_ARTS_LIST =
    "local mhgu = assert(load(rm.asset_read('lib/mhgu.lua')))()\n"
    "mhgu.style('artlist:filter', {name='ArtFilter', base='valor', apply=false, kinds={7}, art_slots=2, arts={100, 200}})\n"
    "mhgu.weapon('artlist:a', {name='Art A', kind=7, base_id=1, data_id=0x7f53, style='artlist:filter'})\n"
    "mhgu.finalize()\n"
    "local done = false\n"
    "rm.hook('game.hit', rm.BEFORE, 10, function() if not done then done = true; mhgu.equip('artlist:a') end end)\n";

static const char *LUA_REG_ARTS_ZERO =
    "local mhgu = assert(load(rm.asset_read('lib/mhgu.lua')))()\n"
    "mhgu.style('artzero:none', {name='ArtNone', base='valor', apply=false, kinds={7}, art_slots=0})\n"
    "mhgu.weapon('artzero:b', {name='Art B', kind=7, base_id=1, data_id=0x7f54, style='artzero:none'})\n"
    "mhgu.finalize()\n"
    "local done = false\n"
    "rm.hook('game.hit', rm.BEFORE, 10, function() if not done then done = true; mhgu.equip('artzero:b') end end)\n";

static const char *LUA_REG_ON_DAMAGE =
    "local mhgu = assert(load(rm.asset_read('lib/mhgu.lua')))()\n"
    "mhgu.style('ondmg:style', {name='OnDmg', base='guild', apply=false, kinds={7},\n"
    "  on_damage=function(ctx, call)\n"
    "    local raw = rm.call_arg(call, 2)\n"
    "    rm.guest_write_u32(0x12010040, raw)\n"
    "    rm.call_set_arg(call, 2, math.floor(raw / 2))\n"
    "  end,\n"
    "  on_settle=function(ctx, call) rm.guest_write_u32(0x12010044, 1) end})\n"
    "mhgu.weapon('ondmg:blade', {name='OnDmg Blade', kind=7, base_id=1, data_id=0x7f51, style='ondmg:style'})\n"
    "mhgu.finalize()\n"
    "local done = false\n"
    "rm.hook('game.hit', rm.BEFORE, 10, function()\n"
    "  if not done then done = true; local ok, e = mhgu.equip('ondmg:blade'); rm.log('info', 'ondmg: equip='..tostring(ok)..' err='..tostring(e)) end\n"
    "end)\n";

static const char *LUA_REG_META_READER =
    "local ok, err = pcall(function()\n"
    "  local meta, owner = rm.content_meta_get('weapon_piece', 0x7f40)\n"
    "  local list = rm.content_list('weapon_piece')\n"
    "  local first = nil\n"
    "  for _, row in ipairs(list) do if row.id == 0x7f40 then first = row end end\n"
    "  local good = meta and owner == 'registry-id-a' and first and first.owner == 'registry-id-a' and first.meta == meta\n"
    "  local slist = rm.content_list('style_id')\n"
    "  local smeta = slist[1] and slist[1].meta or nil\n"
    "  rm.notify('regmeta', (good and 'ok' or 'bad') .. ' n=' .. tostring(#list) .. ' owner=' .. tostring(owner) .. ' meta=' .. tostring(meta) .. ' styles=' .. tostring(#slist) .. ' smeta=' .. tostring(smeta))\n"
    "end)\n"
    "if not ok then rm.notify('regmeta', 'error=' .. tostring(err)) end\n";

static const char *LUA_REG_AUDIO_BAD =
    "local mhgu = assert(load(rm.asset_read('lib/mhgu.lua')))()\n"
    "mhgu.audio('audio-bad:voice', {target_arc='nativeNX/arc/player/com/f/vo/15.arc',\n"
    "  slots={{id='00', file='a.wav', target='sound/se/pl/vo/f15/wav/f15_00.mca'},\n"
    "         {id='01', file='b.wav', target='sound/se/pl/vo/f15/wav/f15_00.mca'}}})\n"
    "mhgu.finalize()\n";

static const char *LUA_MHGU_BAD =
    "local mhgu = assert(load(rm.asset_read('lib/mhgu.lua')))()\n"
    "mhgu.weapon('bad:blade', {name='Bad', kind=7, style='bad:nope'})\n"
    "mhgu.finalize()\n";

static const char *LUA_CONTENT_STATS =
    "local content = assert(load(rm.asset_read('lib/content.lua')))()\n"
    "local s, err = content.weapon_stats(14, 1, 2)\n"
    "if not s then error('weapon_stats: ' .. tostring(err)) end\n"
    "rm.guest_write_u32(0x10000340, s.attack); rm.guest_write_u32(0x10000344, s.defense)\n"
    "rm.guest_write_u32(0x10000348, s.affinity); rm.guest_write_u32(0x1000034c, s.slots)\n"
    "rm.guest_write_u32(0x10000350, s.kire_type); rm.guest_write_u32(0x10000354, s.kire_level)\n"
    "rm.guest_write_u32(0x10000358, s.model_id); rm.guest_write_u32(0x1000035c, s.srqr_no)\n"
    "rm.guest_write_u32(0x10000360, s.rarity); rm.guest_write_u32(0x10000364, s.price)\n"
    "rm.guest_write_u32(0x10000368, s.sort_id); rm.guest_write_u32(0x1000036c, s.ui_level)\n"
    "rm.guest_write_u32(0x10000370, s.max_level); rm.guest_write_u32(0x10000374, s.level_start)\n"
    "local hi = content.weapon_stats(14, 1, 99); rm.guest_write_u32(0x10000378, hi and hi.attack or 0)\n"
    "local bad = content.weapon_stats(14, 9, 0); rm.guest_write_u32(0x1000037c, bad == nil and 1 or 0)\n";

static const char *LUA_NVN_DRAW =
    "local d = rm.nvn_draw()\n"
    "if d then\n"
    "  rm.guest_write_u32(0x10000a00, d.generation)\n"
    "  rm.guest_write_u32(0x10000a04, d.lr)\n"
    "  rm.guest_write_u32(0x10000a08, d.count)\n"
    "  rm.guest_write_u32(0x10000a0c, d.vb_count)\n"
    "  rm.guest_write_u32(0x10000a10, d.index_buffer & 0xffffffff)\n"
    "  rm.guest_write_u32(0x10000a14, d.vb[2] and (d.vb[2].address & 0xffffffff) or 0)\n"
    "  rm.guest_write_u32(0x10000a18, d.vb[2] and d.vb[2].size or 0)\n"
    "  rm.guest_write_u32(0x10000a1c, #d.what)\n"
    "  local r = rm.nvn_draws(16)\n"
    "  rm.guest_write_u32(0x10000a20, #r)\n"
    "  rm.guest_write_u32(0x10000a24, r[1] and r[1].count or 0)\n"
    "else rm.guest_write_u32(0x10000a00, 0xffffffff) end\n";

static const char *LUA_MODEL_POINT =
    "local model = assert(load(rm.asset_read('lib/model.lua')))()\n"
    "local saved = {}\n"
    "rm.guest_write_u32(0x10000620, rm.point_addr('game.model.before_draw'))\n"
    "rm.guest_write_u32(0x10000624, rm.point_addr('game.model.after_draw'))\n"
    "rm.guest_write_u32(0x10000628, rm.point_addr('game.model.draw'))\n"
    "rm.guest_write_u32(0x1000062c, rm.point_addr('game.model.stage_draw'))\n"
    "rm.hook('game.model.before_draw', rm.BEFORE, 0, function(call)\n"
    "  local m = rm.call_arg(call, 0)\n"
    "  local ctx = model.context(m)\n"
    "  rm.guest_write_u32(0x10000600, 1)\n"
    "  rm.guest_write_u32(0x10000604, ctx.joint_count)\n"
    "  rm.guest_write_u32(0x10000608, #ctx.path)\n"
    "  rm.guest_write_u32(0x10000630, ctx.res_nv or 0); rm.guest_write_u32(0x10000634, ctx.res_ni or 0)\n"
    "  rm.guest_write_u32(0x10000638, ctx.res_mesh_count or 0); rm.guest_write_u32(0x1000063c, ctx.res_vb or 0)\n"
    "  local tok = model.shift_joints(m, 100, 0, 0)\n"
    "  saved[m] = tok\n"
    "  local x = model.joint_translation(m, 0)\n"
    "  rm.guest_write_u32(0x1000060c, model.u32_from_float(x or 0))\n"
    "end)\n"
    "rm.hook('game.model.after_draw', rm.AFTER, 0, function(call)\n"
    "  local m = rm.call_arg(call, 0)\n"
    "  local x = model.joint_translation(m, 0)\n"
    "  rm.guest_write_u32(0x10000610, model.u32_from_float(x or 0))\n"
    "  local n = model.restore_joints(saved[m]); saved[m] = nil\n"
    "  rm.guest_write_u32(0x10000614, n)\n"
    "  local x2 = model.joint_translation(m, 0)\n"
    "  rm.guest_write_u32(0x10000618, model.u32_from_float(x2 or 0))\n"
    "end)\n"
    "-- run192 helpers: plain joint skeleton + float bits + shift_words + apply_plain_skeleton\n"
    "local plain = model.plain_skeleton(0x10000500)\n"
    "model.shift_words(plain.root, 1.0, 0, 0)\n"
    "model.shift_words(plain.joints[2].words, 1.5, 0, 0)\n"
    "rm.guest_write_u32(0x10000640, #plain.joints)\n"
    "rm.guest_write_u32(0x10000644, model.u32_from_float(model.float_from_bits(plain.root[13])))\n"
    "rm.guest_write_u32(0x10000648, model.u32_from_float(model.float_from_bits(plain.joints[2].words[13])))\n"
    "rm.guest_write_u32(0x10000b00 + 0x490, 2)\n"
    "rm.guest_write_u32(0x10000b00 + 0x494, 0x10000d00)\n"
    "local wrote = model.apply_plain_skeleton(0x10000b00, plain)\n"
    "rm.guest_write_u32(0x1000064c, wrote)\n"
    "rm.guest_write_u32(0x10000650, rm.guest_read_u32(0x10000b00 + 0xb0 + 0x30))\n"
    "rm.guest_write_u32(0x10000654, rm.guest_read_u32(0x10000d00 + 0xa0 + 0x10 + 0x30))\n";

static const char *LUA_MEMTEST =
    "local b = rm.guest_read_bytes(0x10000800, 4)\n"
    "if type(b) ~= 'string' or #b ~= 4 then error('guest_read_bytes failed') end\n"
    "if not rm.guest_write_bytes(0x10000800, 'ABCD') then error('guest_write_bytes failed') end\n"
    "if rm.guest_read_u32(0x10000800) ~= 0x44434241 then error('guest u32 mismatch') end\n"
    "if rm.guest_write_bytes(0x10000800, 'x') ~= true then error('guest 1-byte write') end\n"
    "if rm.point_addr('game.hit') ~= 0x370968 then error('point_addr') end\n"
    "if rm.point_addr('no-such-point') ~= nil then error('point_addr unknown') end\n"
    "if rm.guest_write_bytes(0x10000700, 'MGHU') ~= true then error('scan seed write') end\n"
    "local hits = rm.guest_scan('MGHU', 0x10000000, 0x1000)\n"
    "if type(hits) ~= 'table' or #hits < 1 or hits[1] ~= 0x10000700 then error('guest_scan: '..tostring(hits and hits[1])) end\n"
    "rm.log('info', 'memory checks passed')\n";

static const char *LUA_PATCH_A =
    "local h,e = rm.patch_add(0x10000000, {0x11, 0x22}, 'a')\n"
    "if not h then error(e) end\n"
    "local done = false\n"
    "local ev,ee = rm.event('host.frame', function() if not done then done = true; rm.patch_remove(h) end end)\n"
    "if not ev then error(ee) end\n";

static const char *LUA_PATCH_B =
    "local h,e = rm.patch_add(0x10000002, '\\51', 'b')\n"
    "if not h then error(e) end\n";

static const char *LUA_PATCH_SAME =
    "local h,e = rm.patch_add(0x10000001, {0x22}, 'same')\n"
    "if not h then error(e) end\n";

static const char *LUA_PATCH_CONFLICT =
    "local h,e = rm.patch_add(0x10000002, {0x99}, 'c')\n"
    "if not h then error(e) end\n";

// P? three-way patch merge: two mods patch the same range, each changing a different byte relative to the original
// bytes (the other byte is left at its original value); overlapping untouched bytes are not conflicts.
static const char *LUA_PATCH_MERGE_A =
    "local h,e = rm.patch_add(0x10000000, {0x11, 0x00}, 'ma')\n"
    "if not h then error(e) end\n"
    "local done = false\n"
    "local ev,ee = rm.event('host.frame', function() if not done then done = true; rm.patch_remove(h) end end)\n"
    "if not ev then error(ee) end\n";
static const char *LUA_PATCH_MERGE_B =
    "local h,e = rm.patch_add(0x10000000, {0x00, 0x33}, 'mb')\n"
    "if not h then error(e) end\n";
// Real overlap conflict with an extra non-conflicting byte: patch-b has byte2=0x33, this patch wants byte2=0x99 (a
// third value, conflict) and byte3=0x44; the whole patch must be rejected atomically (byte3 stays original 0x00).
static const char *LUA_PATCH_OVERLAP =
    "local h,e = rm.patch_add(0x10000002, {0x99, 0x44}, 'oc')\n"
    "if not h then error(e) end\n";
static const char *LUA_PATCH_CODE =
    "local h,e = rm.patch_add(0x370968, {0xAA, 0xBB}, 'code')\n"
    "if not h then error(e) end\n"
    "local done = false\n"
    "local ev,ee = rm.event('host.frame', function() if not done then done = true; rm.patch_remove(h) end end)\n"
    "if not ev then error(ee) end\n";

static const char *LUA_DEP_LIB =
    "rm.log('info','dep-lib init')\n"
    "rm.setting_bool{ id='lib_on', label='Lib on', default=true }\n";

static const char *LUA_DEP_USER =
    "if not rm.mod_loaded('dep-lib') then error('dep-lib not loaded before dep-user') end\n"
    "if rm.mod_version('dep-lib') ~= '2.1.0' then error('bad dep-lib version: '..tostring(rm.mod_version('dep-lib'))) end\n"
    "rm.log('info','dep-user sees dep-lib '..tostring(rm.mod_version('dep-lib')))\n"
    "local h,e=rm.hook('game.hit', rm.AFTER, 40, function(call) rm.call_set_result(call, rm.call_result(call)+1000) end)\n"
    "if not h then error(e) end\n";

static const char *LUA_DEP_OPTIONAL =
    "if rm.mod_loaded('dep-lib') then rm.log('info','optional: dep-lib present '..tostring(rm.mod_version('dep-lib'))) "
    "else rm.log('info','optional: dep-lib absent') end\n";

static const char *LUA_DEP_LOG = "rm.log('info','loaded')\n";

// ---- tests ----
static void test_trust_full_lua(void) {
    printf("\n== trust model: full Lua stdlib, require(), no permissions ==\n");
    const char *ids[] = {"trust", "trust-perms"};
    start(ids, 2);
    printf("trust: loaded=%d failed=%d err=%s\n", runtime_mods_loaded_count(), runtime_mods_failed_count(), runtime_mods_last_init_error());
    CHECK(runtime_mods_loaded_count() == 2);
    CHECK(runtime_mods_failed_count() == 0);
    CHECK(runtime_mods_error_count("trust") == 0);
    CHECK(runtime_mods_error_count("trust-perms") == 0);
    CHECK(runtime_mods_hook_count() == 2);
    CHECK(runtime_mods_setting_count() == 1);
    char io_path[1400];
    snprintf(io_path, sizeof io_path, "obj/runtime-mod-test/trust-io.txt");
    CHECK(access(io_path, R_OK) == 0);
    stop();
}

static void test_scene_filter_settings(void) {
    const char *ids[] = {"filter-controls", "other-controls"};
    mod(ids[1], "", "rm.setting_bool{id='scene_enabled',default=true}\n");
    mod(ids[0], "",
        "rm.setting_bool{id='scene_enabled',default=true}\n"
        "rm.setting_float{id='gain',key='scene_0',default=1.25,min=0,max=4,step=0.25}\n"
        "rm.setting_choice{id='scene_7',choices={'half','full'},default='full'}\n"
        "rm.setting_bool{id='scene_15',default=true}\n"
        "rm.setting_float{id='scene_20',default=0.75,min=0,max=2,step=0.25}\n"
        "rm.setting_float{id='scene_21',default=-45,min=-180,max=180,step=5}\n"
        "rm.setting_bool{id='scene_22',default=false}\n"
        "rm.setting_float{id='scene_23',default=1,min=0,max=2,step=0.25}\n"
        "rm.setting_float{id='scene_24',default=0.75,min=0,max=2,step=0.25}\n"
        "rm.setting_bool{id='scene_25',default=false}\n"
        "rm.setting_choice{id='scene_26',choices={'off','auto','manual'},default='off'}\n"
        "rm.setting_float{id='scene_27',default=600,min=50,max=10000,step=10}\n"
        "rm.setting_float{id='scene_28',default=1,min=0,max=2,step=0.05}\n"
        "rm.setting_float{id='scene_29',default=0.25,min=0.05,max=0.8,step=0.025}\n"
        "rm.setting_choice{id='scene_30',choices={'off','on','split'},default='off'}\n"
        "rm.setting_float{id='scene_34',default=0.5,min=0,max=1,step=0.05}\n"
        "assert(rm.scene_environment_version()==2)\n"
        "assert(rm.scene_bake_status()==0) rm.scene_bake_refresh()\n"
        "rm.setting_bool{id='scene_43',default=true}\n"
        "rm.setting_choice{id='scene_45',choices={'normal','sky','bounce'},default='bounce'}\n"
        "rm.setting_float{id='scene_44',default=0.75,min=0,max=1,step=0.05}\n"
        "rm.setting_choice{id='scene_35',choices={'off','auto','day','night'},default='auto'}\n"
        "rm.setting_float{id='scene_42',default=0.5,min=0,max=1,step=0.05}\n"
        "rm.setting_action{id='restore',fn=function() rm.reset_settings() end}\n");
    start(ids, 2);
    float p[RM_SCENE_PARAMS];
    rm_render_watch_scene("absent");
    CHECK(!rm_render_scene_options(p) && !rm_render_scene_enabled());
    rm_render_watch_scene(ids[0]);
    CHECK(rm_render_scene_enabled());
    CHECK(rm_render_scene_options(p) && p[0] == 1.25f && p[1] == 0 && p[7] == 1);
    CHECK(p[20] == 0.75f && p[21] == -45.f);
    CHECK(p[26] == 0 && p[27] == 600 && p[28] == 1 && p[29] == 0.25f);
    CHECK(p[30] == 0 && p[31] == 0 && p[34] == 0.5f);
    CHECK(p[45] == 2);
    CHECK(p[43] == 1 && p[44] == 0.75f && rm_scene_bake_revision() > 0);
    rm_scene_bake_report(4);
    CHECK(rm_scene_bake_status()==4);
    rm_scene_bake_report(0);
    CHECK(p[35] == 1 && p[36] == 0 && p[42] == 0.5f);
    rm_ui_set_choice("rm.filter-controls.scene_35", 3);
    rm_ui_set_float("rm.filter-controls.scene_42", 0.75);
    rm_ui_set_choice("rm.filter-controls.scene_30", 2);
    rm_ui_set_float("rm.filter-controls.scene_34", 0.75);
    rm_ui_set_float("rm.filter-controls.scene_23", 0.5);
    rm_ui_set_float("rm.filter-controls.scene_24", 1.5);
    rm_ui_adjust("rm.filter-controls.scene_25", 1);
    rm_ui_set_choice("rm.filter-controls.scene_26", 2);
    rm_ui_set_float("rm.filter-controls.scene_27", 2000);
    rm_ui_set_float("rm.filter-controls.scene_28", 0.5);
    rm_ui_set_float("rm.filter-controls.scene_29", 0.125);
    rm_ui_adjust("rm.filter-controls.scene_22", 1);
    rm_ui_set_float("rm.filter-controls.scene_21", 35);
    rm_ui_set_float("rm.filter-controls.gain", 2.5);
    rm_ui_set_choice("rm.filter-controls.scene_7", 0);
    rm_ui_adjust("rm.filter-controls.scene_15", -1);
    rm_ui_adjust("rm.other-controls.scene_enabled", -1);
    runtime_mods_frame(.016f);
    CHECK(rm_render_scene_options(p) && p[0] == 2.5f && p[7] == 0 && p[15] == 0 && p[21] == 35.f && p[22] == 1);
    CHECK(p[23] == 0.5f && p[24] == 1.5f && p[25] == 1);
    CHECK(p[30] == 2 && p[34] == 0.75f);
    CHECK(p[35] == 3 && p[42] == 0.75f);
    rm_scene_nr_report(-1);
    CHECK(rm_scene_nr_status() == -1);
    rm_scene_nr_report(0);
    CHECK(p[26] == 2 && p[27] == 2000 && p[28] == 0.5f && p[29] == 0.125f);
    rm_ui_adjust("rm.filter-controls.scene_enabled", -1);
    runtime_mods_frame(.016f);
    CHECK(!rm_render_scene_options(p) && !rm_render_scene_enabled());
    rm_ui_adjust("rm.filter-controls.scene_enabled", 1);
    runtime_mods_frame(.016f);
    CHECK(rm_render_scene_options(p) && rm_render_scene_enabled());
    rm_ui_adjust("rm.filter-controls.scene_enabled", -1);
    runtime_mods_frame(.016f);
    CHECK(!rm_render_scene_enabled());
    CHECK(rm_ui_save() == 0 && !rm_ui_dirty());
    rm_ui_activate("rm.filter-controls.restore");
    CHECK(rm_ui_dirty());
    runtime_mods_frame(.016f);
    CHECK(rm_render_scene_options(p) && p[0] == 1.25f && p[7] == 1 && p[15] == 1 && p[21] == -45.f && p[22] == 0);
    CHECK(p[23] == 1.f && p[24] == 0.75f && p[25] == 0);
    CHECK(p[26] == 0 && p[27] == 600 && p[28] == 1 && p[29] == 0.25f);
    rm_render_watch_scene(ids[1]);
    CHECK(!rm_render_scene_options(p));
    CHECK(rm_ui_save() == 0 && !rm_ui_dirty());
    stop();
    CHECK(!rm_render_scene_options(p));
    start(ids, 2);
    rm_render_watch_scene(ids[0]);
    CHECK(rm_render_scene_options(p) && p[0] == 1.25f && p[7] == 1 && p[15] == 1);
    CHECK(p[26] == 0 && p[27] == 600 && p[28] == 1 && p[29] == 0.25f);
    rm_render_watch_scene(ids[1]);
    CHECK(!rm_render_scene_options(p));
    stop();
}

static void test_f1_events(void) {
    printf("\n== F1 rows / dirty / Save / Reset / Discard / persistence / locales / events ==\n");
    const char *ids[] = {"hit-info"};
    start(ids, 1);
    CHECK(runtime_mods_loaded_count() == 1);
    CHECK(runtime_mods_setting_count() == 2);
    CHECK(runtime_mods_hook_count() == 3);
    CHECK(runtime_mods_event_count() == 1);
    Rows b;
    memset(&b, 0, sizeof b);
    rm_ui_rows(6, 0, collect, &b);
    printf("rows en=%d:", b.n);
    for (int i = 0; i < b.n; i++) printf(" [%s=%s]", b.rows[i].id, b.rows[i].value);
    printf("\n");
    CHECK(b.n == 3);  // header + two settings
    const RmUiRow *hdr = row_find(&b, "rm.hit-info.header");
    CHECK(hdr && hdr->kind == RM_UI_HEADER && hdr->header);
    const RmUiRow *sd = row_find(&b, "rm.hit-info.show_damage");
    CHECK(sd && sd->kind == RM_UI_BOOL && row_value_is(sd, "On"));
    CHECK(sd && !strcmp(sd->title, "Show damage numbers"));
    const RmUiRow *sty = row_find(&b, "rm.hit-info.style");
    CHECK(sty && sty->kind == RM_UI_CHOICE && sty->menu && sty->nchoices == 2 && row_value_is(sty, "Compact"));
    memset(&b, 0, sizeof b);
    rm_ui_rows(6, 2, collect, &b);
    sd = row_find(&b, "rm.hit-info.show_damage");
    sty = row_find(&b, "rm.hit-info.style");
    printf("zh: label=%s value=%s style=%s\n", sd ? sd->title : "?", sd ? sd->value : "?", sty ? sty->value : "?");
    CHECK(sd && !strcmp(sd->title, "显示伤害数字") && row_value_is(sd, "开"));
    CHECK(sd && !strcmp(sd->help, "显示每次命中造成的伤害。"));
    CHECK(sty && row_value_is(sty, "紧凑") && !strcmp(sty->choices[1], "完整"));
    // management/conflict subview rows + enable/disable toggle (writes enabled.txt; restart required)
    memset(&b, 0, sizeof b);
    rm_ui_rows(RM_UI_PAGE_MANAGE, 0, collect, &b);
    const RmUiRow *mh = row_find(&b, "rm.manage.header");
    const RmUiRow *mt = row_find(mod_list(0), "rm.manage:priority:hit-info");
    CHECK(mh && mh->header && !strcmp(mh->title, "Runtime Mods"));
    CHECK(mt && mt->on && mt->settings_page);
    CHECK(row_find(&b, "rm.manage.conflicts") && row_find(&b, "rm.manage.no_conflicts"));
    rm_ui_activate("rm.manage:priority:hit-info");
    char enbuf[1024] = "";
    {
        FILE *ef = fopen("obj/runtime-mod-test/mods/enabled.txt", "rb");
        if (ef) { size_t rn = fread(enbuf, 1, sizeof enbuf - 1, ef); enbuf[rn] = 0; fclose(ef); }
    }
    CHECK(strstr(enbuf, "# off: hit-info") != NULL);  // drop-in: disabling writes a persistent opt-out, no longer removes the line
    memset(&b, 0, sizeof b);
    rm_ui_rows(RM_UI_PAGE_MANAGE, 2, collect, &b);
    CHECK(row_find(&b, "rm.manage.pending") != NULL);
    mt = row_find(mod_list(0), "rm.manage:priority:hit-info");
    CHECK(mt && !mt->on);
    CHECK(row_find(&b, "rm.manage.header") && !strcmp(row_find(&b, "rm.manage.header")->title, "运行时模组"));
    rm_ui_activate("rm.manage:priority:hit-info");
    memset(enbuf, 0, sizeof enbuf);
    {
        FILE *ef = fopen("obj/runtime-mod-test/mods/enabled.txt", "rb");
        if (ef) { size_t rn = fread(enbuf, 1, sizeof enbuf - 1, ef); enbuf[rn] = 0; fclose(ef); }
    }
    CHECK(strstr(enbuf, "hit-info") != NULL && strstr(enbuf, "# off: hit-info") == NULL);
    memset(&b, 0, sizeof b);
    rm_ui_rows(RM_UI_PAGE_MANAGE, 0, collect, &b);
    CHECK(row_find(&b, "rm.manage.pending") == NULL);
    mt = row_find(mod_list(0), "rm.manage:priority:hit-info");
    CHECK(mt && mt->on);
    rm_ui_adjust("rm.hit-info.show_damage", -1);
    rm_ui_set_choice("rm.hit-info.style", 1);
    CHECK(rm_ui_dirty() == 1);
    memset(&b, 0, sizeof b);
    rm_ui_rows(6, 0, collect, &b);
    sd = row_find(&b, "rm.hit-info.show_damage");
    sty = row_find(&b, "rm.hit-info.style");
    CHECK(row_value_is(sd, "Off") && row_value_is(sty, "Full"));
    CHECK(rm_ui_save() == 0);
    CHECK(rm_ui_dirty() == 0);
    char cfg[1400];
    snprintf(cfg, sizeof cfg, "%s/hit-info/config.ini", g_mods);
    CHECK(access(cfg, R_OK) == 0);
    CHECK(g_notify_count == 0);
    CHECK(runtime_mods_events_drain() == 1);
    CHECK(g_notify_count == 1 && !strcmp(g_notice_title, "Hit Info") && !strcmp(g_notice_text, "settings saved"));
    CHECK(rm_ui_reset_page(6) == 0);
    CHECK(rm_ui_dirty() == 1);
    memset(&b, 0, sizeof b);
    rm_ui_rows(6, 0, collect, &b);
    CHECK(row_value_is(row_find(&b, "rm.hit-info.show_damage"), "On"));
    CHECK(row_value_is(row_find(&b, "rm.hit-info.style"), "Compact"));
    rm_ui_discard();
    CHECK(rm_ui_dirty() == 0);
    memset(&b, 0, sizeof b);
    rm_ui_rows(6, 0, collect, &b);
    CHECK(row_value_is(row_find(&b, "rm.hit-info.show_damage"), "Off"));
    CHECK(row_value_is(row_find(&b, "rm.hit-info.style"), "Full"));
    stop();
    start(ids, 1);
    memset(&b, 0, sizeof b);
    rm_ui_rows(6, 0, collect, &b);
    CHECK(row_value_is(row_find(&b, "rm.hit-info.show_damage"), "Off"));
    CHECK(row_value_is(row_find(&b, "rm.hit-info.style"), "Full"));
    CHECK(rm_ui_dirty() == 0);
    rm_ui_reset_page(6);
    CHECK(rm_ui_dirty() == 1);
    stop();
    const char *ev[] = {"events"};
    start(ev, 1);
    g_notify_count = 0;
    runtime_mods_frame(0.016f);
    CHECK(g_notify_count == 1);
    CHECK(!strcmp(g_notice_title, "events") && strstr(g_notice_text, "frame:host.frame:0.016"));
    runtime_mods_frame(0.016f);
    CHECK(g_notify_count == 2);
    stop();
}

static uint32_t update_call(void) {
    Cpu c;
    memset(&c, 0, sizeof c);
    c.r[13] = 0x10000000u;
    g_cur_cpu = &c;
    runtime_mod_hook_enter(&c, 0x5DA8FCu);
    g_cur_cpu = NULL;
    return c.r[0];
}

static uint32_t hit_call(uint32_t a0, uint32_t a1, uint32_t a2) {
    Cpu c;
    memset(&c, 0, sizeof c);
    c.r[0] = a0, c.r[1] = a1, c.r[2] = a2, c.r[13] = 0x10000000u;
    g_cur_cpu = &c;
    runtime_mod_hook_enter(&c, 0x370968u);
    g_cur_cpu = NULL;
    return c.r[0];
}

static void test_style_routing(void) {
    printf("\n== style-filtered function hooks ==\n");
    mod("style-a", "",
        "local h=assert(rm.hook('game.hit', rm.BEFORE, 0, function(c)\n"
        "  assert(rm.style_query(rm.call_arg(c,0))==59271); rm.call_set_arg(c,0,8) end))\n"
        "assert(not rm.style_filter(h,9,0) and not rm.style_filter(h,65536,0))\n"
        "assert(not rm.style_filter(h,59271,4) and rm.style_filter(h,59271,0))\n"
        "assert(not rm.style_filter(h,59272,0))\n"
        "h=assert(rm.hook('game.hit',rm.AFTER,0,function(c) rm.call_set_result(c,rm.call_result(c)+1) end))\n"
        "assert(rm.style_filter(h,59271,0))\n");
    mod("style-b", "",
        "local h=assert(rm.hook('game.hit',rm.AROUND,0,function(c) rm.call_set_result(c,77) end))\n"
        "assert(rm.style_filter(h,59272,0))\n");
    for (int rev = 0; rev < 2; ++rev) {
        const char *ids[] = {rev ? "style-b" : "style-a", rev ? "style-a" : "style-b"};
        start(ids, 2);
        CHECK(runtime_mods_loaded_count() == 2 && runtime_mods_hook_count() == 3);
        g_original_calls = style_lookups = 0;
        test_style_id = 0;
        CHECK(hit_call(5,3,2) == 23 && g_original_calls == 1 && style_lookups == 1);
        test_style_id = 59271;
        CHECK(hit_call(5,3,2) == 33 && g_original_calls == 2); // AFTER still sees the entry route.
        test_style_id = 59272;
        CHECK(hit_call(5,3,2) == 77 && g_original_calls == 2);
        CHECK(hit_call(6,3,2) == 26 && g_original_calls == 3);
        CHECK(!runtime_mods_error_count("style-a") && !runtime_mods_error_count("style-b"));
        stop();
    }
    // An event inside the guest query appends a hook for the same address.
    // It may only take effect on the next dispatch, even if the vector grows.
    mod("style-reenter", "",
        "local h=assert(rm.hook('game.hit',rm.BEFORE,0,function() end))\n"
        "assert(rm.style_filter(h,59271,0))\n"
        "assert(rm.event('host.frame',function()\n"
        "  local late=assert(rm.hook('game.hit',rm.BEFORE,0,function(c) rm.call_set_arg(c,0,8) end))\n"
        "  assert(not rm.style_filter(late,59271,0)) end))\n");
    const char *nested[] = {"style-reenter"};
    start(nested, 1);
    test_style_id = 59271;
    style_reenter = 1;
    CHECK(hit_call(5,3,2) == 23 && runtime_mods_hook_count() == 2);
    CHECK(hit_call(5,3,2) == 32 && !runtime_mods_error_count("style-reenter"));
    stop();

    // A rejected content batch must not route to another mod's matching ID.
    mod("style-rejected", "",
        "assert(rm.register_content('{}'))\n"
        "local h=assert(rm.hook('game.hit',rm.AROUND,0,function(c) rm.call_set_result(c,99) end))\n"
        "assert(rm.style_filter(h,59271,0))\n");
    const char *rejected[] = {"style-rejected"};
    start(rejected, 1);
    CHECK(runtime_mods_hook_count() == 1 && hit_call(5,3,2) == 23);
    runtime_mods_content_drain(NULL, NULL);
    CHECK(hit_call(5,3,2) == 23);
    stop();

    mod("style-owner", "",
        "assert(rm.hook('game.hit',rm.BEFORE,0,function() end)==1)\n"
        "local h=assert(rm.hook('game.hit',rm.REPLACE,0,function(c) rm.call_set_result(c,87) end))\n"
        "assert(not rm.style_filter(h,59271,0))\n");
    mod("style-other", "", "assert(not rm.style_filter(1,59271,0))\n");
    const char *ownership[] = {"style-owner", "style-other"};
    start(ownership, 2);
    test_style_id = 0;
    CHECK(runtime_mods_loaded_count() == 2 && hit_call(5,3,2) == 87);
    stop();
}

static void test_hook_chain(void) {
    printf("\n== managed Lua hook chain (BEFORE/AROUND/AFTER + priority + next twice) ==\n");
    const char *ids[] = {"hit-info", "bonus-round"};
    start(ids, 2);
    CHECK(runtime_mods_loaded_count() == 2);
    CHECK(runtime_mods_hook_count() == 6);
    g_original_calls = 0;
    g_notify_count = 0;
    uint32_t r = hit_call(5, 3, 2);
    printf("game.hit(5,3,2) => %u (expected 120), originals=%d\n", r, g_original_calls);
    CHECK(r == 120);
    CHECK(g_original_calls == 1);
    r = hit_call(5, 3, 2);
    CHECK(r == 120);
    CHECK(g_original_calls == 2);
    CHECK(runtime_mods_error_count("hit-info") == 0);
    CHECK(runtime_mods_error_count("bonus-round") == 0);
    stop();
}

static void test_short_replace_errors(void) {
    printf("\n== short-circuit / REPLACE / fail-open errors ==\n");
    {
        const char *ids[] = {"hit-info", "bonus-round", "short-circuit"};
        start(ids, 3);
        g_original_calls = 0;
        uint32_t r = hit_call(5, 3, 2);
        printf("short-circuited => %u (expected 1012), originals=%d, short conflicts=%d\n", r, g_original_calls, runtime_mods_conflicts_count(RM_CONFLICT_SHORT_CIRCUIT));
        CHECK(r == 1012);
        CHECK(g_original_calls == 0);
        CHECK(runtime_mods_conflicts_count(RM_CONFLICT_SHORT_CIRCUIT) == 1);
        CHECK(hit_call(5, 3, 2) == 1012 && g_original_calls == 0);
        CHECK(runtime_mods_conflicts_count(RM_CONFLICT_SHORT_CIRCUIT) == 1);
        stop();
    }
    {
        const char *ids[] = {"hit-info", "replace-a", "replace-b"};
        g_notify_count = 0;
        start(ids, 3);
        g_original_calls = 0;
        uint32_t r = hit_call(5, 3, 2);
        printf("replace-a+b => %u (expected 535), originals=%d, replace conflicts=%d, notify=%d\n", r, g_original_calls,
               runtime_mods_conflicts_count(RM_CONFLICT_REPLACE_MULTIPLE), g_notify_count);
        CHECK(r == 535);
        CHECK(g_original_calls == 0);
        CHECK(runtime_mods_conflicts_count(RM_CONFLICT_REPLACE_MULTIPLE) == 1);
        CHECK(g_notify_count == 1 && !strcmp(g_notice_title, "replace-b") && strstr(g_notice_text, "replace conflict"));
        {
            Rows cb;
            memset(&cb, 0, sizeof cb);
            rm_ui_rows(RM_UI_PAGE_MANAGE, 0, collect, &cb);
            const RmUiRow *c = row_find(&cb, "rm.manage.conflict.0");
            CHECK(c && c->header && strstr(c->title, "REPLACE conflict"));
        }
        stop();
    }
    {
        const char *ids[] = {"hit-info", "errors"};
        start(ids, 2);
        g_original_calls = 0;
        for (int i = 0; i < 4; i++) {
            uint32_t r = hit_call(5, 3, 2);
            CHECK(r == 26);
            if (i == 2) CHECK(runtime_mods_error_count("errors") == 3);
        }
        printf("errors: count=%d originals=%d\n", runtime_mods_error_count("errors"), g_original_calls);
        CHECK(runtime_mods_error_count("errors") == 3);
        CHECK(runtime_mods_error_count("hit-info") == 0);
        CHECK(g_original_calls == 4);
        CHECK(runtime_mods_hook_count() == 4);
        stop();
    }
    {
        const char *ids[] = {"replace-a"};
        g_force_detour_addr = 0x370968u;
        g_force_detour = 0x1234u;
        start(ids, 1);
        printf("replace over detour: loaded=%d failed=%d err=%s\n", runtime_mods_loaded_count(), runtime_mods_failed_count(), runtime_mods_last_init_error());
        CHECK(runtime_mods_loaded_count() == 0);
        CHECK(runtime_mods_failed_count() == 1);
        g_force_detour = 0;
        stop();
    }
}

// Match owner and phase, not the load-order-dependent registration number.
static int stats_match(Rows *rows, const char *owner, const char *phase, const char *traffic, const char *detail) {
    int n = 0;
    for (int i = 0; i < rows->n; ++i) {
        const RmUiRow *r = &rows->rows[i];
        if (!strncmp(r->id, "rm.manage:hook:", 15) && !strncmp(r->title, owner, strlen(owner)) &&
            strstr(r->title, phase) && strstr(r->title, traffic) && strstr(r->help, detail)) ++n;
    }
    return n;
}

// ---- minimal strict JSON validator for the exported compatibility report ----
// The test binary has no JSON library. This validates the whole document (strings/escapes, numbers,
// literals, nesting, commas, no trailing garbage) so schema 2 additions cannot ship invalid JSON.
typedef struct { const char *s; size_t i; } JsonScan;

static void json_ws(JsonScan *j) {
    while (j->s[j->i] == ' ' || j->s[j->i] == '\t' || j->s[j->i] == '\n' || j->s[j->i] == '\r') j->i++;
}

static int json_string(JsonScan *j) {
    if (j->s[j->i] != '"') return 0;
    j->i++;
    while (j->s[j->i] && j->s[j->i] != '"') {
        unsigned char c = (unsigned char)j->s[j->i++];
        if (c == '\\') {
            char e = j->s[j->i++];
            if (!e) return 0;
            if (e == 'u') {
                for (int k = 0; k < 4; k++) {
                    char h = j->s[j->i++];
                    if (!((h >= '0' && h <= '9') || (h >= 'a' && h <= 'f') || (h >= 'A' && h <= 'F'))) return 0;
                }
            } else if (!strchr("\"\\/bfnrt", e)) return 0;
        } else if (c < 0x20) return 0;
    }
    if (j->s[j->i] != '"') return 0;
    j->i++;
    return 1;
}

static int json_number(JsonScan *j) {
    if (j->s[j->i] == '-') j->i++;
    if (j->s[j->i] == '0') j->i++;
    else if (j->s[j->i] >= '1' && j->s[j->i] <= '9') {
        while (j->s[j->i] >= '0' && j->s[j->i] <= '9') j->i++;
    } else return 0;
    if (j->s[j->i] == '.') {
        j->i++;
        if (!(j->s[j->i] >= '0' && j->s[j->i] <= '9')) return 0;
        while (j->s[j->i] >= '0' && j->s[j->i] <= '9') j->i++;
    }
    if (j->s[j->i] == 'e' || j->s[j->i] == 'E') {
        j->i++;
        if (j->s[j->i] == '+' || j->s[j->i] == '-') j->i++;
        if (!(j->s[j->i] >= '0' && j->s[j->i] <= '9')) return 0;
        while (j->s[j->i] >= '0' && j->s[j->i] <= '9') j->i++;
    }
    return 1;
}

static int json_value(JsonScan *j, int depth) {
    if (depth > 32) return 0;
    json_ws(j);
    char c = j->s[j->i];
    if (c == '{') {
        j->i++;
        json_ws(j);
        if (j->s[j->i] == '}') { j->i++; return 1; }
        for (;;) {
            json_ws(j);
            if (!json_string(j)) return 0;
            json_ws(j);
            if (j->s[j->i] != ':') return 0;
            j->i++;
            if (!json_value(j, depth + 1)) return 0;
            json_ws(j);
            if (j->s[j->i] == ',') { j->i++; continue; }
            if (j->s[j->i] == '}') { j->i++; return 1; }
            return 0;
        }
    }
    if (c == '[') {
        j->i++;
        json_ws(j);
        if (j->s[j->i] == ']') { j->i++; return 1; }
        for (;;) {
            if (!json_value(j, depth + 1)) return 0;
            json_ws(j);
            if (j->s[j->i] == ',') { j->i++; continue; }
            if (j->s[j->i] == ']') { j->i++; return 1; }
            return 0;
        }
    }
    if (c == '"') return json_string(j);
    if (c == '-' || (c >= '0' && c <= '9')) return json_number(j);
    if (!strncmp(j->s + j->i, "true", 4)) { j->i += 4; return 1; }
    if (!strncmp(j->s + j->i, "false", 5)) { j->i += 5; return 1; }
    if (!strncmp(j->s + j->i, "null", 4)) { j->i += 4; return 1; }
    return 0;
}

static int json_valid(const char *s) {
    JsonScan j = {s, 0};
    if (!json_value(&j, 0)) return 0;
    json_ws(&j);
    return j.s[j.i] == 0;
}

static int contains_range(const char *s, const char *e, const char *needle) {
    size_t n = strlen(needle);
    for (const char *p = s; p + n <= e; ++p)
        if (!memcmp(p, needle, n)) return 1;
    return 0;
}

// Expected platform string (mirrors report_platform in runtime_mod_report.inc).
static const char *expected_platform(void) {
#if defined(__ANDROID__)
    return "android";
#elif defined(MHGU_OHOS)
    return "ohos";
#elif defined(_WIN32)
    return "windows";
#elif defined(__APPLE__)
    return "macos";
#elif defined(__linux__)
    return "linux";
#else
    return "other";
#endif
}

// Expected schema-2 host object, derived from the native capability query (never hardcodes 0x0006 or effects).
static void expected_host_json(char *out, size_t cap) {
    static const uint32_t ids[6] = {0x0001u, 0x0002u, 0x0003u, 0x0004u, 0x0005u, 0x0006u};
    uint32_t s5 = 0, v5 = 0, f5 = 0;
    CHECK(rm_host_capability_query(0x0005u, &s5, &v5, &f5) == 0);
    size_t n = (size_t)snprintf(out, cap,
        "\"host\":{\"api\":1,\"native_abi\":18,\"abi_min\":13,\"abi_max\":18,\"platform\":\"%s\","
        "\"game\":\"1.4.0\",\"effects\":%s,\"capabilities\":[",
        expected_platform(), s5 ? "true" : "false");
    for (int i = 0; i < 6; i++) {
        uint32_t s = 0, v = 0, f = 0;
        CHECK(rm_host_capability_query(ids[i], &s, &v, &f) == 0);
        n += (size_t)snprintf(out + n, cap - n, "%s{\"id\":%u,\"supported\":%u,\"version\":%u,\"flags\":%u}",
                              i ? "," : "", ids[i], s, v, f);
    }
    snprintf(out + n, cap - n, "]}");
}

static char report_json[256*1024];
static char report_json2[256*1024];
// B1.2b: digest of the canonical empty entries array "[]" (sha256: + first 32 hex chars).
#define EMPTY_MAP_DIGEST "sha256:4f53cda18c2baa0c0354bb5f9a3ecbe5"
static void save_report(void) {
    char path[1200];
    snprintf(path, sizeof path, "%s/compatibility.json", g_mods);
    rm_ui_activate("rm.manage:export-compat");
    CHECK(row_value_is(row_find(diagnostic_rows(0), "rm.manage:export-compat"), "Report saved"));
    int len = read_log_file(path, report_json, sizeof report_json);
    CHECK(len > 0 && (size_t)len < sizeof report_json - 1 &&
          strstr(report_json, "\"format\":\"mhguxx-rm-compat\",\"schema\":2") &&
          !strstr(report_json, "\"schema\":1") && json_valid(report_json));
}

static void test_compat_report(void) {
    puts("== explicit compatibility report, rollback and redaction ==");
    mod("report-good", "",
        "local h=assert(rm.hook('game.hit',rm.BEFORE,-7,function() end))\n"
        "assert(rm.style_filter(h,59271,0))\n"
        "assert(rm.content_claim('custom',23) and rm.content_meta('custom',23,'PRIVATE-META'))\n"
        "local p=assert(rm.patch_add(0x10000000,{0x11,0x22},'PRIVATE-PATCH'))\n"
        "assert(rm.event('host.frame',function() rm.patch_remove(p); rm.hook_remove(h) end))\n");
    mod("report-fail", "", "assert(rm.hook('game.hit',rm.AFTER,0,function() end))\nerror('PRIVATE-ERROR')\n");
    mod("report-insn", "", LUA_INSN_AFTER);
    const char *ids[] = {"report-good", "report-fail", "report-insn"};
    char path[1200], tmp[1200];
    snprintf(path, sizeof path, "%s/compatibility.json", g_mods);
    snprintf(tmp, sizeof tmp, "%s.tmp", path);
    remove(path);
    remove(tmp);
    set_env("MHGU_RM_HOOK_STATS", "0");
    start(ids, 3);
    const RmUiRow *r = row_find(diagnostic_rows(0), "rm.manage:export-compat");
    CHECK(r && r->enabled && r->action && !r->value[0]);
    CHECK(read_log_file(path, report_json, sizeof report_json) == -1);
    rm_ui_adjust("rm.manage:priority:report-insn", -2);
    save_report();
    CHECK(strstr(report_json, "\"id\":\"report-insn\",\"version\":\"1.0.0\",\"kind\":\"lua\",\"state\":\"loaded\",\"batch\":\"none\",\"order\":2"));
    CHECK(strstr(report_json, "\"id\":\"report-fail\",\"version\":\"1.0.0\",\"kind\":\"lua\",\"state\":\"failed\""));
    CHECK(!strstr(report_json, "\"owner\":\"report-fail\"") && !strstr(report_json, "PRIVATE-") &&
          !strstr(report_json, "10000000") && !strstr(report_json, "\"stats\":"));
    CHECK(strstr(report_json, "\"region\":\"main\",\"offset\":\"0x170968\",\"phase\":\"before\",\"priority\":-7,\"size\":4,\"scope\":\"style:59271:r0\""));
    CHECK(strstr(report_json, "\"owner\":\"report-insn\",\"kind\":\"insn\"") && strstr(report_json, "\"offset\":\"0x67254\""));
    CHECK(strstr(report_json, "\"region\":\"other\",\"offset\":null,\"phase\":\"exclusive\",\"priority\":0,\"size\":2"));
    CHECK(strstr(report_json, "\"owner\":\"report-good\",\"type\":\"custom\",\"id\":23"));
    // Schema 2 is additive: schema-1 keys/values above are unchanged; new sections/fields follow.
    {
        char host_expected[1024];
        expected_host_json(host_expected, sizeof host_expected);
        CHECK(strstr(report_json, host_expected) != NULL);
        CHECK(strstr(report_json, "\"format\":\"mhguxx-rm-compat\",\"schema\":2,\"launcher\":\"test-version\",\"platform\":\"") != NULL);
        CHECK(strstr(report_json, "\"game\":\"1.4.0\",\"api\":1,\"native_abi\":18,\"hook_stats\":false,\n\"host\"") != NULL);
        CHECK(strstr(report_json, "\"id\":\"report-good\",\"version\":\"1.0.0\",\"kind\":\"lua\",\"state\":\"loaded\",\"batch\":\"none\",\"order\":1,\"hooks_disabled\":false,\"declared_abi\":null,\"actual_abi\":null,\"capabilities\":{\"required\":[],\"optional\":[],\"missing\":[]},\"registration\":{\"batch\":\"none\",\"accepted\":0,\"rejected\":0,\"rc\":0},\"identity\":{\"claims\":1}"));
        CHECK(strstr(report_json, "\"id\":\"report-fail\",\"version\":\"1.0.0\",\"kind\":\"lua\",\"state\":\"failed\",\"batch\":\"none\",\"declared_abi\":null,\"actual_abi\":null,\"capabilities\":{\"required\":[],\"optional\":[],\"missing\":[]},\"registration\":{\"batch\":\"none\",\"accepted\":0,\"rejected\":0,\"rc\":0},\"reason\":\"load_failed\",\"identity\":{\"claims\":0}"));
        // B1.2b: mapping is loaded (absent file = empty mapping, version 0 + digest of "[]"); this scenario is unkeyed.
        CHECK(strstr(report_json, "\"identity\":{\"mapping_version\":0,\"digest\":\"" EMPTY_MAP_DIGEST "\",\"implemented\":true,\n\"entries\":[\n{\"owner\":\"report-good\",\"kind\":\"custom\",\"id\":23,\"key\":null,\"status\":\"unkeyed\"}],\n\"conflicts\":[],\n\"unresolved\":[]}"));
        CHECK(strstr(report_json, "\"resources\":{\"effects_owners\":[],\"guest_blocks\":0,\"ldn_sockets\":[],\"claims\":1,\"instances\":0,\"stage_hooks\":0,\"content_batches\":0}"));
        CHECK(strstr(report_json, "\"formats\":{\"content\":1,\"wid\":2},\n\"handshake\":null\n}"));
        // hook_order: active hook + patch + instruction hook in registration (seq) order; target null when unportable.
        const char *hs = strstr(report_json, "\"hook_order\":[");
        const char *he = hs ? strstr(hs, "],\n\"identity\"") : NULL;
        const char *h1 = strstr(report_json, "\"owner\":\"report-good\",\"target\":{\"region\":\"main\",\"offset\":\"0x170968\"},\"kind\":\"hook\",\"priority\":-7,\"phase\":\"before\",\"size\":4}");
        const char *h2 = strstr(report_json, "\"owner\":\"report-good\",\"target\":null,\"kind\":\"patch\",\"priority\":0,\"phase\":\"exclusive\",\"size\":2}");
        const char *h3 = strstr(report_json, "\"owner\":\"report-insn\",\"target\":{\"region\":\"main\",\"offset\":\"0x67254\"},\"kind\":\"insn\",\"priority\":0,\"phase\":\"after\",\"size\":4}");
        CHECK(hs && he && h1 && h2 && h3 && h1 > hs && h2 > h1 && h3 > h2 && h3 < he);
        unsigned long long seqs[8];
        int nseq = 0;
        for (const char *p = hs; hs && he && p < he && nseq < 8;) {
            const char *q = strstr(p, "{\"seq\":");
            if (!q || q >= he) break;
            seqs[nseq++] = strtoull(q + 7, NULL, 10);
            p = q + 7;
        }
        CHECK(nseq == 3 && seqs[0] < seqs[1] && seqs[1] < seqs[2]);
    }
    // An occupied staging name must not damage the previous report or that file.
    put("compatibility.json.tmp", "busy");
    rm_ui_activate("rm.manage:export-compat");
    CHECK(row_value_is(row_find(diagnostic_rows(0), "rm.manage:export-compat"), "Report export failed"));
    CHECK(read_log_file(tmp, report_json, sizeof report_json) == 4 && !strcmp(report_json, "busy"));
    CHECK(read_log_file(path, report_json, sizeof report_json) > 0 && strstr(report_json, "style:59271:r0"));
    remove(tmp);
    runtime_mods_frame(.016f);
    save_report();
    CHECK(!strstr(report_json, "style:59271:r0") && !strstr(report_json, "\"kind\":\"patch\""));
    {
        const char *hs = strstr(report_json, "\"hook_order\":[");
        const char *he = hs ? strstr(hs, "],\n\"identity\"") : NULL;
        CHECK(hs && he);
        CHECK(hs && he && contains_range(hs, he, "\"owner\":\"report-insn\",\"target\":{\"region\":\"main\",\"offset\":\"0x67254\"},\"kind\":\"insn\",\"priority\":0,\"phase\":\"after\",\"size\":4}"));
        CHECK(hs && he && !contains_range(hs, he, "\"owner\":\"report-good\""));
        CHECK(strstr(report_json, "\"identity\":{\"mapping_version\":0,\"digest\":\"" EMPTY_MAP_DIGEST "\",\"implemented\":true,\n\"entries\":[\n{\"owner\":\"report-good\",\"kind\":\"custom\",\"id\":23,\"key\":null,\"status\":\"unkeyed\"}]") != NULL);
        CHECK(strstr(report_json, "\"resources\":{\"effects_owners\":[],\"guest_blocks\":0,\"ldn_sockets\":[],\"claims\":1,\"instances\":0,\"stage_hooks\":0,\"content_batches\":0}"));
    }
    stop();
}

static void test_hook_stats(void) {
    printf("\n== per-registration hook diagnostics ==\n");
    const char *chain[] = {"hit-info", "short-circuit", "bonus-round", "replace-a"};
    set_env("MHGU_RM_HOOK_STATS", "0");
    start(chain, 4);
    CHECK(hit_call(5, 3, 2) == 1012);
    CHECK(!row_find(diagnostic_rows(0), "rm.manage:hooks"));
    stop();

    set_env("MHGU_RM_HOOK_STATS", "1");
    start(chain, 4);
    g_original_calls = 0;
    CHECK(hit_call(5, 3, 2) == 1012 && hit_call(5, 3, 2) == 1012);
    CHECK(!g_original_calls && runtime_mods_conflicts_count(RM_CONFLICT_SHORT_CIRCUIT) == 1);
    Rows *rows = diagnostic_rows(0);
    CHECK(row_find(rows, "rm.manage:hooks"));
    CHECK(stats_match(rows, "short-circuit#", "AROUND", "calls=2 missed=0", "next=0 skip=0 no_next=2 errors=0") == 1);
    CHECK(stats_match(rows, "hit-info#", "AROUND", "calls=0 missed=2", "last=short-circuit#") == 1);
    CHECK(stats_match(rows, "bonus-round#", "AROUND", "calls=0 missed=2", "last=short-circuit#") == 1);
    CHECK(stats_match(rows, "replace-a#", "REPLACE", "calls=0 missed=2", "last=short-circuit#") == 1);
    CHECK(stats_match(rows, "hit-info#", "BEFORE", "calls=2 missed=0", "") == 1);
    CHECK(stats_match(rows, "hit-info#", "AFTER", "calls=2 missed=0", "") == 1);
    save_report();
    CHECK(strstr(report_json, "\"missed\":2,\"last\":{\"owner\":\"short-circuit\""));
    CHECK(strstr(report_json, "\"kind\":\"short_circuit\",\"owner\":\"short-circuit\""));
    stop();

    const char *ids[] = {"hit-info", "stats-gate", "errors"};
    start(ids, 3);
    g_original_calls = 0;
    CHECK(hit_call(5, 3, 2) == 42);   // explicit skip, then AFTER
    CHECK(hit_call(5, 3, 2) == 26);   // call_skip then call_next twice
    CHECK(hit_call(5, 3, 2) == 26);   // error before next, fall through
    CHECK(hit_call(5, 3, 2) == 26);   // error after next, no second dispatch
    CHECK(hit_call(5, 3, 2) == 42);   // the failing downstream hook is now disabled
    CHECK(g_original_calls == 3);
    rows = diagnostic_rows(0);
    CHECK(stats_match(rows, "stats-gate#", "AROUND", "", "") == 1); // removed sibling never counted
    CHECK(stats_match(rows, "stats-gate#", "AROUND", "calls=5 missed=0", "next=2 skip=2 no_next=0 errors=2") == 1);
    CHECK(stats_match(rows, "hit-info#", "AROUND", "calls=3 missed=2", "next=3 skip=0 no_next=0 errors=0 last=stats-gate#") == 1);
    CHECK(stats_match(rows, "errors#", "AROUND", "calls=3 missed=1", "next=0 skip=0 no_next=0 errors=3 last=stats-gate#") == 1);
    stop();

    // Fail-open reuses the same frame depth. A previous call_skip must not
    // turn the next handler's ordinary early return into an explicit skip.
    const char *recover[] = {"stats-gate", "short-circuit"};
    start(recover, 2);
    CHECK(hit_call(5, 3, 2) == 48);
    CHECK(hit_call(5, 3, 2) == 1006);
    CHECK(hit_call(5, 3, 2) == 1006);
    rows = diagnostic_rows(0);
    CHECK(stats_match(rows, "short-circuit#", "AROUND", "calls=2 missed=1", "next=0 skip=0 no_next=2 errors=0") == 1);
    stop();

    const char *only[] = {"replace-a"};
    start(only, 1);
    CHECK(hit_call(5, 3, 2) == 532);
    CHECK(stats_match(diagnostic_rows(0), "replace-a#", "REPLACE", "calls=1 missed=0", "errors=0") == 1);
    stop();
    set_env("MHGU_RM_HOOK_STATS", "0");
}

static void test_init_failures(void) {
    printf("\n== optional limits / OOM / rollback ==\n");
    struct { const char *id, *needle; } cases[] = {
        {"loop", "instruction limit"},
        {"slow", "timeout"},
        {"oom", "memory"},
        {"half-init", "abort after register"},
    };
    for (size_t i = 0; i < sizeof cases / sizeof cases[0]; i++) {
        const char *ids[] = {cases[i].id};
        start(ids, 1);
        printf("[%s] loaded=%d failed=%d err=\"%s\"\n", cases[i].id, runtime_mods_loaded_count(), runtime_mods_failed_count(),
               runtime_mods_last_init_error());
        CHECK(runtime_mods_loaded_count() == 0);
        CHECK(runtime_mods_failed_count() == 1);
        CHECK(strstr(runtime_mods_last_init_error(), cases[i].needle) != NULL);
        CHECK(runtime_mods_setting_count() == 0);
        CHECK(runtime_mods_hook_count() == 0);
        stop();
    }
    const char *ids[] = {"hit-info", "half-init"};
    start(ids, 2);
    CHECK(runtime_mods_loaded_count() == 1);
    CHECK(runtime_mods_failed_count() == 1);
    CHECK(runtime_mods_setting_count() == 2);
    CHECK(runtime_mods_hook_count() == 3);
    g_original_calls = 0;
    CHECK(hit_call(5, 3, 2) == 26);
    CHECK(g_original_calls == 1);
    stop();
}

static int order_is(const char *const *want, int n) {
    if (runtime_mods_loaded_count() != n) return 0;
    for (int i = 0; i < n; i++) {
        const char *id = runtime_mods_loaded_id(i);
        if (!id || strcmp(id, want[i])) return 0;
    }
    return 1;
}

static void test_dependencies(void) {
    printf("\n== dependencies: required/optional/conflicts/version ranges/load order/cycles ==\n");
    {
        const char *ids[] = {"dep-user", "dep-lib"};
        const char *want[] = {"dep-lib", "dep-user"};
        start(ids, 2);
        printf("dep order: loaded=%d failed=%d order=[%s,%s] err=%s\n", runtime_mods_loaded_count(), runtime_mods_failed_count(),
               runtime_mods_loaded_id(0) ? runtime_mods_loaded_id(0) : "-", runtime_mods_loaded_id(1) ? runtime_mods_loaded_id(1) : "-",
               runtime_mods_last_init_error());
        CHECK(runtime_mods_loaded_count() == 2);
        CHECK(runtime_mods_failed_count() == 0);
        CHECK(order_is(want, 2));
        CHECK(runtime_mods_loaded_id(2) == NULL);
        CHECK(hit_call(5, 3, 2) == 1023);  // 23 + dep-user AFTER 1000
        {
            Rows db;
            memset(&db, 0, sizeof db);
            rm_ui_rows(RM_UI_PAGE_MANAGE, 0, collect, &db);
            const RmUiRow *du = row_find(&db, "rm.manage.hdr.dep-user");
            CHECK(du && strstr(du->help, "requires dep-lib >=2.0.0, <3.0.0") != NULL);
            CHECK(du && strstr(du->help, "after dep-lib") == NULL);
        }
        stop();
    }
    {
        const char *ids[] = {"dep-lib", "dep-after"};
        const char *want[] = {"dep-lib", "dep-after"};
        start(ids, 2);
        CHECK(order_is(want, 2));
        stop();
    }
    {
        const char *ids[] = {"dep-before", "dep-lib"};
        const char *want[] = {"dep-before", "dep-lib"};
        start(ids, 2);
        CHECK(order_is(want, 2));
        CHECK(runtime_mods_loaded_count() == 2);
        stop();
    }
    {
        const char *ids[] = {"dep-optional"};
        start(ids, 1);
        CHECK(runtime_mods_loaded_count() == 1);
        CHECK(runtime_mods_failed_count() == 0);
        stop();
    }
    {
        const char *ids[] = {"dep-optional", "dep-lib"};
        const char *want[] = {"dep-lib", "dep-optional"};
        start(ids, 2);
        CHECK(order_is(want, 2));
        stop();
    }
    {
        const char *ids[] = {"dep-optional-bad", "dep-lib"};
        start(ids, 2);
        printf("optional-bad + lib: loaded=%d failed=%d err=%s\n", runtime_mods_loaded_count(), runtime_mods_failed_count(), runtime_mods_last_init_error());
        CHECK(runtime_mods_loaded_count() == 1);
        CHECK(runtime_mods_failed_count() == 1);
        CHECK(strstr(runtime_mods_last_init_error(), "optional dependency dep-lib >=9.0.0, found 2.1.0") != NULL);
        stop();
        const char *one[] = {"dep-optional-bad"};
        start(one, 1);
        CHECK(runtime_mods_loaded_count() == 1);  // optional absent: fine
        stop();
    }
    {
        const char *ids[] = {"dep-conflict", "dep-lib"};
        start(ids, 2);
        printf("conflict + lib: loaded=%d failed=%d err=%s\n", runtime_mods_loaded_count(), runtime_mods_failed_count(), runtime_mods_last_init_error());
        CHECK(runtime_mods_loaded_count() == 1);
        CHECK(runtime_mods_failed_count() == 1);
        CHECK(strstr(runtime_mods_last_init_error(), "conflicts with dep-lib 2.1.0") != NULL);
        stop();
        const char *one[] = {"dep-conflict"};
        start(one, 1);
        CHECK(runtime_mods_loaded_count() == 1);
        stop();
    }
    {
        const char *both[] = {"dep-missing", "dep-old", "dep-lib"};
        start(both, 3);
        Rows *errors = diagnostic_rows(0);
        const RmUiRow *missing = row_find(errors, "rm.manage.hdr.dep-missing");
        const RmUiRow *old = row_find(errors, "rm.manage.diagnostic.dep-old");
        CHECK(runtime_mods_failed_count() == 2 && runtime_mods_loaded_count() == 1);
        CHECK(missing && strstr(missing->help, "'not-there' is not enabled") && !strstr(missing->help, "dep-lib"));
        CHECK(old && strstr(old->title, "found 2.1.0") && !strstr(old->title, "not-there"));
        CHECK(!row_find(errors, "rm.manage.diagnostic.dep-lib"));
        stop();
        const char *ids[] = {"dep-missing"};
        start(ids, 1);
        printf("missing dep: loaded=%d failed=%d err=%s\n", runtime_mods_loaded_count(), runtime_mods_failed_count(), runtime_mods_last_init_error());
        CHECK(runtime_mods_loaded_count() == 0);
        CHECK(runtime_mods_failed_count() == 1);
        CHECK(strstr(runtime_mods_last_init_error(), "required dependency 'not-there' is not enabled") != NULL);
        stop();
    }
    {
        const char *ids[] = {"dep-old", "dep-lib"};
        start(ids, 2);
        printf("old dep: loaded=%d failed=%d err=%s\n", runtime_mods_loaded_count(), runtime_mods_failed_count(), runtime_mods_last_init_error());
        CHECK(runtime_mods_loaded_count() == 1);
        CHECK(runtime_mods_failed_count() == 1);
        CHECK(strstr(runtime_mods_last_init_error(), "requires dep-lib >=3.0.0, found 2.1.0") != NULL);
        stop();
    }
    {
        const char *ids[] = {"dep-cascade", "dep-old", "dep-lib"};
        start(ids, 3);
        printf("cascade: loaded=%d failed=%d err=%s\n", runtime_mods_loaded_count(), runtime_mods_failed_count(), runtime_mods_last_init_error());
        CHECK(runtime_mods_loaded_count() == 1);
        CHECK(runtime_mods_failed_count() == 2);
        CHECK(strstr(runtime_mods_last_init_error(), "required dependency 'dep-old' failed to load") != NULL);
        stop();
    }
    {
        const char *ids[] = {"dep-cycle-a", "dep-cycle-b", "dep-lib"};
        start(ids, 3);
        printf("cycle: loaded=%d failed=%d err=%s\n", runtime_mods_loaded_count(), runtime_mods_failed_count(), runtime_mods_last_init_error());
        CHECK(runtime_mods_loaded_count() == 1);
        CHECK(runtime_mods_failed_count() == 2);
        CHECK(strstr(runtime_mods_last_init_error(), "cycle") != NULL);
        CHECK(strstr(runtime_mods_last_init_error(), "dep-cycle-a") != NULL && strstr(runtime_mods_last_init_error(), "dep-cycle-b") != NULL);
        stop();
    }
    {
        // version range operators: ^ / ~ / bare / wildcard (via required deps on dep-lib 2.1.0)
        struct { const char *name; const char *range; int ok; } ranges[] = {
            {"range-caret-ok", "^2.0.0", 1},
            {"range-tilde-ok", "~2.1.0", 1},
            {"range-wild-ok", "2.1.x", 1},
            {"range-or-ok", ">=3.0.0 || 2.1.0", 1},
            {"range-bad", "^3.0.0", 0},
        };
        for (size_t i = 0; i < sizeof ranges / sizeof ranges[0]; i++) {
            char rel[128];
            snprintf(rel, sizeof rel, "%s/mod.ini", ranges[i].name);
            char ini[1024];
            snprintf(ini, sizeof ini,
                     "[mod]\nid = %s\nname = %s\nversion = 1.0.0\nkind = lua\napi = 1\ngame = 1.4.0\nlua = main.lua\n"
                     "[dependencies]\ndep-lib = %s\n",
                     ranges[i].name, ranges[i].name, ranges[i].range);
            put(rel, ini);
            snprintf(rel, sizeof rel, "%s/main.lua", ranges[i].name);
            put(rel, "rm.log('info','loaded')\n");
        }
        const char *ids[] = {"range-caret-ok", "range-tilde-ok", "range-wild-ok", "range-or-ok", "range-bad", "dep-lib"};
        start(ids, 6);
        printf("ranges: loaded=%d failed=%d err=%s\n", runtime_mods_loaded_count(), runtime_mods_failed_count(), runtime_mods_last_init_error());
        CHECK(runtime_mods_loaded_count() == 5);
        CHECK(runtime_mods_failed_count() == 1);
        CHECK(strstr(runtime_mods_last_init_error(), "requires dep-lib ^3.0.0, found 2.1.0") != NULL);
        stop();
    }
}

// task-59: dependency/conflict tiers (recommends/suggests/soft_conflicts), [mod] provides aliases, alias-aware
// validation/ordering/cycle edges, startup diagnostics log lines and F1 summary/failure/advisory rows.
static void test_dependency_tiers(void) {
    printf("\n== dependency tiers: provides aliases, recommends/suggests/soft_conflicts, cycle edges, diagnostics ==\n");
    // This 1024-row buffer alone uses ~1.8 MiB. The caller can already
    // have an inlined Rows on MinGW's 2 MiB test stack.
    static Rows b;
    // ---- provides aliases: required / optional / conflict / after / before, exact-id precedence ----
    {
        const char *ids[] = {"alias-prov-a", "alias-req"};
        const char *want[] = {"alias-prov-a", "alias-req"};
        start(ids, 2);
        printf("alias required: loaded=%d failed=%d order=[%s,%s] err=%s\n", runtime_mods_loaded_count(), runtime_mods_failed_count(),
               runtime_mods_loaded_id(0) ? runtime_mods_loaded_id(0) : "-", runtime_mods_loaded_id(1) ? runtime_mods_loaded_id(1) : "-",
               runtime_mods_last_init_error());
        CHECK(runtime_mods_loaded_count() == 2 && runtime_mods_failed_count() == 0);
        CHECK(order_is(want, 2));
        CHECK(runtime_mods_last_init_error()[0] == 0);
        memset(&b, 0, sizeof b);
        rm_ui_rows(RM_UI_PAGE_MANAGE, 0, collect, &b);
        const RmUiRow *prov = row_find(&b, "rm.manage.hdr.alias-prov-a");
        CHECK(prov && strstr(prov->help, "provides=core, corelib") != NULL);
        const RmUiRow *req = row_find(&b, "rm.manage.hdr.alias-req");
        CHECK(req && strstr(req->help, "requires core >=2.0.0: ok 2.1.0 (provider alias-prov-a)") != NULL);
        const RmUiRow *dr = row_find(&b, "rm.manage.dep.alias-req.0");
        CHECK(dr && strstr(dr->title, "requires core >=2.0.0 -> ok 2.1.0 (provider alias-prov-a)") != NULL);
        stop();
    }
    {
        const char *ids[] = {"alias-prov-a", "alias-req2"};
        const char *want[] = {"alias-prov-a", "alias-req2"};
        start(ids, 2);
        CHECK(order_is(want, 2) && runtime_mods_failed_count() == 0);
        stop();
    }
    {
        // Multiple providers: required is satisfied by any matching provider and waits for all providers.
        const char *ids[] = {"alias-prov-a", "alias-prov-b", "alias-req"};
        const char *want[] = {"alias-prov-a", "alias-prov-b", "alias-req"};
        start(ids, 3);
        CHECK(order_is(want, 3) && runtime_mods_failed_count() == 0);
        stop();
    }
    {
        // A matching provider already loaded satisfies the dependency: alias-req must not wait for alias-prov-dep
        // (a second provider that itself depends on alias-req) — that would be a false cycle.
        const char *ids[] = {"alias-prov-a", "alias-req", "alias-prov-dep"};
        const char *want[] = {"alias-prov-a", "alias-req", "alias-prov-dep"};
        start(ids, 3);
        printf("alias loaded provider: order=[%s,%s,%s] failed=%d err=%s\n", runtime_mods_loaded_id(0) ? runtime_mods_loaded_id(0) : "-",
               runtime_mods_loaded_id(1) ? runtime_mods_loaded_id(1) : "-", runtime_mods_loaded_id(2) ? runtime_mods_loaded_id(2) : "-",
               runtime_mods_failed_count(), runtime_mods_last_init_error());
        CHECK(order_is(want, 3) && runtime_mods_failed_count() == 0);
        CHECK(runtime_mods_last_init_error()[0] == 0);
        stop();
    }
    {
        const char *ids[] = {"alias-prov-a", "alias-req-old"};
        start(ids, 2);
        printf("alias required mismatch: loaded=%d failed=%d err=%s\n", runtime_mods_loaded_count(), runtime_mods_failed_count(),
               runtime_mods_last_init_error());
        CHECK(runtime_mods_loaded_count() == 1 && runtime_mods_failed_count() == 1);
        CHECK(strstr(runtime_mods_last_init_error(),
                     "requires alias 'core' >=3.0.0, no provider matches (alias-prov-a 2.1.0)") != NULL);
        memset(&b, 0, sizeof b);
        rm_ui_rows(RM_UI_PAGE_MANAGE, 0, collect, &b);
        const RmUiRow *dr = row_find(&b, "rm.manage.dep.alias-req-old.0");
        CHECK(dr && strstr(dr->title, "requires core >=3.0.0 -> needs >=3.0.0, no provider matches (alias-prov-a 2.1.0)") != NULL);
        const RmUiRow *fail = row_find(&b, "rm.manage.diag.fail.alias-req-old");
        CHECK(fail && strstr(fail->title, "requires alias 'core' >=3.0.0") != NULL && strstr(fail->help, "fix:") != NULL);
        stop();
    }
    {
        // Disabled alias provider: the error names the alias and the disabled provider(s).
        const char *ids[] = {"alias-req2"};
        start(ids, 1);
        printf("alias disabled provider: loaded=%d failed=%d err=%s\n", runtime_mods_loaded_count(), runtime_mods_failed_count(),
               runtime_mods_last_init_error());
        CHECK(runtime_mods_loaded_count() == 0 && runtime_mods_failed_count() == 1);
        CHECK(strstr(runtime_mods_last_init_error(),
                     "required dependency alias 'corelib' is not enabled (no enabled provider; disabled provider: alias-prov-a 2.1.0") != NULL);
        CHECK(strstr(runtime_mods_last_init_error(), "alias 'corelib'") != NULL);
        stop();
        // No provider at all: names the dependency and says no provider (keeps the historical prefix).
        const char *ghost[] = {"alias-req-ghost"};
        start(ghost, 1);
        printf("alias missing: loaded=%d failed=%d err=%s\n", runtime_mods_loaded_count(), runtime_mods_failed_count(),
               runtime_mods_last_init_error());
        CHECK(runtime_mods_loaded_count() == 0 && runtime_mods_failed_count() == 1);
        CHECK(strstr(runtime_mods_last_init_error(),
                     "required dependency 'ghostlib' is not enabled (no provider: not installed as a mod id or alias)") != NULL);
        stop();
    }
    {
        // Exact mod id wins over alias providers for required dependencies.
        const char *ids[] = {"core", "alias-prov-a", "alias-req"};
        start(ids, 3);
        printf("exact id precedence required: loaded=%d failed=%d err=%s\n", runtime_mods_loaded_count(), runtime_mods_failed_count(),
               runtime_mods_last_init_error());
        CHECK(runtime_mods_loaded_count() == 2 && runtime_mods_failed_count() == 1);
        CHECK(strstr(runtime_mods_last_init_error(), "requires core >=2.0.0, found 1.0.0") != NULL);
        stop();
    }
    {
        // Exact mod id wins over alias providers for hard conflicts as well.
        const char *ids[] = {"core", "alias-prov-a", "alias-conflict"};
        start(ids, 3);
        CHECK(runtime_mods_loaded_count() == 3 && runtime_mods_failed_count() == 0);
        CHECK(runtime_mods_last_init_error()[0] == 0);
        stop();
    }
    {
        // Optional alias: absent/disabled OK; any matching provider OK; present but no match fails.
        const char *one[] = {"alias-opt"};
        start(one, 1);
        CHECK(runtime_mods_loaded_count() == 1 && runtime_mods_failed_count() == 0);
        CHECK(runtime_mods_last_init_error()[0] == 0);
        stop();
        const char *ids[] = {"alias-prov-a", "alias-opt"};
        const char *want[] = {"alias-prov-a", "alias-opt"};
        start(ids, 2);
        CHECK(order_is(want, 2) && runtime_mods_failed_count() == 0);
        stop();
        const char *bad[] = {"alias-prov-old", "alias-opt"};
        start(bad, 2);
        printf("alias optional mismatch: loaded=%d failed=%d err=%s\n", runtime_mods_loaded_count(), runtime_mods_failed_count(),
               runtime_mods_last_init_error());
        CHECK(runtime_mods_loaded_count() == 1 && runtime_mods_failed_count() == 1);
        CHECK(strstr(runtime_mods_last_init_error(),
                     "optional dependency alias 'core' >=2.0.0, no provider matches (alias-prov-old 1.0.0)") != NULL);
        stop();
        const char *both[] = {"alias-prov-a", "alias-prov-old", "alias-opt"};
        const char *want3[] = {"alias-prov-a", "alias-prov-old", "alias-opt"};
        start(both, 3);
        CHECK(order_is(want3, 3) && runtime_mods_failed_count() == 0);
        stop();
    }
    {
        // Hard conflict through an alias; mismatch/absent stay clear.
        const char *ids[] = {"alias-prov-a", "alias-conflict"};
        start(ids, 2);
        printf("alias conflict: loaded=%d failed=%d err=%s\n", runtime_mods_loaded_count(), runtime_mods_failed_count(),
               runtime_mods_last_init_error());
        CHECK(runtime_mods_loaded_count() == 1 && runtime_mods_failed_count() == 1);
        CHECK(strstr(runtime_mods_last_init_error(), "conflicts with alias 'core' (provider alias-prov-a 2.1.0)") != NULL);
        stop();
        const char *one[] = {"alias-conflict"};
        start(one, 1);
        CHECK(runtime_mods_loaded_count() == 1 && runtime_mods_failed_count() == 0);
        stop();
        const char *old[] = {"alias-prov-old", "alias-conflict"};
        start(old, 2);
        CHECK(runtime_mods_loaded_count() == 2 && runtime_mods_failed_count() == 0);
        stop();
    }
    {
        // after alias waits for all providers; before alias makes all providers wait for the declarer.
        const char *ids[] = {"alias-prov-a", "alias-prov-b", "alias-after"};
        const char *want[] = {"alias-prov-a", "alias-prov-b", "alias-after"};
        start(ids, 3);
        printf("alias after: order=[%s,%s,%s] failed=%d\n", runtime_mods_loaded_id(0) ? runtime_mods_loaded_id(0) : "-",
               runtime_mods_loaded_id(1) ? runtime_mods_loaded_id(1) : "-", runtime_mods_loaded_id(2) ? runtime_mods_loaded_id(2) : "-",
               runtime_mods_failed_count());
        CHECK(order_is(want, 3) && runtime_mods_failed_count() == 0);
        stop();
        const char *bids[] = {"alias-prov-a", "alias-before", "alias-prov-b"};
        const char *bwant[] = {"alias-before", "alias-prov-a", "alias-prov-b"};
        start(bids, 3);
        printf("alias before: order=[%s,%s,%s] failed=%d\n", runtime_mods_loaded_id(0) ? runtime_mods_loaded_id(0) : "-",
               runtime_mods_loaded_id(1) ? runtime_mods_loaded_id(1) : "-", runtime_mods_loaded_id(2) ? runtime_mods_loaded_id(2) : "-",
               runtime_mods_failed_count());
        CHECK(order_is(bwant, 3) && runtime_mods_failed_count() == 0);
        stop();
        // Exact mod id wins for [load_order] after too: alias-prov-b (provides core) is not waited for.
        const char *eids[] = {"core", "alias-after", "alias-prov-b"};
        const char *ewant[] = {"core", "alias-after", "alias-prov-b"};
        start(eids, 3);
        CHECK(order_is(ewant, 3) && runtime_mods_failed_count() == 0);
        stop();
    }
    {
        // Required alias whose only matching provider fails init propagates to the dependent.
        const char *ids[] = {"alias-prov-fail", "alias-req-fail"};
        start(ids, 2);
        printf("alias provider failed: loaded=%d failed=%d err=%s\n", runtime_mods_loaded_count(), runtime_mods_failed_count(),
               runtime_mods_last_init_error());
        CHECK(runtime_mods_loaded_count() == 0 && runtime_mods_failed_count() == 2);
        CHECK(strstr(runtime_mods_last_init_error(),
                     "required dependency alias 'faillib' failed to load (no matching provider loaded; failed: alias-prov-fail 1.0.0)") !=
              NULL);
        memset(&b, 0, sizeof b);
        rm_ui_rows(RM_UI_PAGE_MANAGE, 0, collect, &b);
        CHECK(row_find(&b, "rm.manage.diag.fail.alias-prov-fail") && row_find(&b, "rm.manage.diag.fail.alias-req-fail"));
        CHECK(row_find(&b, "rm.manage.diag.fail.alias-req-fail") &&
              strstr(row_find(&b, "rm.manage.diag.fail.alias-req-fail")->title, "failed to load") != NULL);
        stop();
    }

    // ---- load-order/dependency cycle diagnostics: participants + one edge per participant ----
    {
        const char *ids[] = {"dep-cycle-a", "dep-cycle-b", "dep-lib"};
        start(ids, 3);
        printf("required cycle: loaded=%d failed=%d err=%s\n", runtime_mods_loaded_count(), runtime_mods_failed_count(),
               runtime_mods_last_init_error());
        CHECK(runtime_mods_loaded_count() == 1 && runtime_mods_failed_count() == 2);
        CHECK(strstr(runtime_mods_last_init_error(), "dependency/load-order cycle among: dep-cycle-a, dep-cycle-b") != NULL);
        CHECK(strstr(runtime_mods_last_init_error(), "dep-cycle-a requires dep-cycle-b") != NULL);
        CHECK(strstr(runtime_mods_last_init_error(), "dep-cycle-b requires dep-cycle-a") != NULL);
        stop();
    }
    {
        const char *ids[] = {"alias-cycle-a", "alias-cycle-b"};
        start(ids, 2);
        printf("alias-after cycle: loaded=%d failed=%d err=%s\n", runtime_mods_loaded_count(), runtime_mods_failed_count(),
               runtime_mods_last_init_error());
        CHECK(runtime_mods_loaded_count() == 0 && runtime_mods_failed_count() == 2);
        CHECK(strstr(runtime_mods_last_init_error(), "dependency/load-order cycle among: alias-cycle-a, alias-cycle-b") != NULL);
        CHECK(strstr(runtime_mods_last_init_error(), "alias-cycle-a after alias 'cyc-b' -> alias-cycle-b") != NULL);
        CHECK(strstr(runtime_mods_last_init_error(), "alias-cycle-b after alias 'cyc-a' -> alias-cycle-a") != NULL);
        stop();
    }
    {
        const char *ids[] = {"before-cycle-a", "before-cycle-b"};
        start(ids, 2);
        printf("before cycle: loaded=%d failed=%d err=%s\n", runtime_mods_loaded_count(), runtime_mods_failed_count(),
               runtime_mods_last_init_error());
        CHECK(runtime_mods_loaded_count() == 0 && runtime_mods_failed_count() == 2);
        CHECK(strstr(runtime_mods_last_init_error(), "before-cycle-a before before-cycle-b") != NULL);
        CHECK(strstr(runtime_mods_last_init_error(), "before-cycle-b before before-cycle-a") != NULL);
        stop();
    }
    {
        const char *ids[] = {"opt-cycle-a", "opt-cycle-b"};
        start(ids, 2);
        printf("optional cycle: loaded=%d failed=%d err=%s\n", runtime_mods_loaded_count(), runtime_mods_failed_count(),
               runtime_mods_last_init_error());
        CHECK(runtime_mods_loaded_count() == 0 && runtime_mods_failed_count() == 2);
        CHECK(strstr(runtime_mods_last_init_error(), "opt-cycle-a optional opt-cycle-b") != NULL);
        CHECK(strstr(runtime_mods_last_init_error(), "opt-cycle-b optional opt-cycle-a") != NULL);
        stop();
    }
    {
        // A pending mod with no outgoing edge (held only by another mod's before) still appears in the edge list.
        const char *ids[] = {"before-tail", "before-cycle-a", "before-cycle-b"};
        start(ids, 3);
        printf("before cycle tail: loaded=%d failed=%d err=%s\n", runtime_mods_loaded_count(), runtime_mods_failed_count(),
               runtime_mods_last_init_error());
        CHECK(runtime_mods_loaded_count() == 0 && runtime_mods_failed_count() == 3);
        CHECK(strstr(runtime_mods_last_init_error(),
                     "dependency/load-order cycle among: before-tail, before-cycle-a, before-cycle-b") != NULL);
        CHECK(strstr(runtime_mods_last_init_error(), "before-cycle-a before before-tail") != NULL);
        CHECK(strstr(runtime_mods_last_init_error(), "before-cycle-a before before-cycle-b") != NULL);
        CHECK(strstr(runtime_mods_last_init_error(), "before-cycle-b before before-cycle-a") != NULL);
        // The edge is listed once, not duplicated by the incoming-edge fallback.
        const char *e = runtime_mods_last_init_error();
        const char *first = strstr(e, "before-cycle-a before before-tail");
        CHECK(first && strstr(first + 1, "before-cycle-a before before-tail") == NULL);
        stop();
    }
    {
        // An unrelated mod blocked by the cycle fails with the same list (historical behavior).
        const char *ids[] = {"dep-cycle-a", "dep-cycle-b", "cyc-tail", "dep-lib"};
        start(ids, 4);
        printf("cycle tail: loaded=%d failed=%d err=%s\n", runtime_mods_loaded_count(), runtime_mods_failed_count(),
               runtime_mods_last_init_error());
        CHECK(runtime_mods_loaded_count() == 1 && runtime_mods_failed_count() == 3);
        CHECK(strstr(runtime_mods_last_init_error(), "dependency/load-order cycle among: dep-cycle-a, dep-cycle-b, cyc-tail") != NULL);
        CHECK(strstr(runtime_mods_last_init_error(), "dep-cycle-a requires dep-cycle-b") != NULL);
        CHECK(strstr(runtime_mods_last_init_error(), "cyc-tail after dep-cycle-a") != NULL);
        memset(&b, 0, sizeof b);
        rm_ui_rows(RM_UI_PAGE_MANAGE, 0, collect, &b);
        const RmUiRow *tail = row_find(&b, "rm.manage.diag.fail.cyc-tail");
        CHECK(tail && strstr(tail->title, "cycle") != NULL);
        CHECK(tail && strstr(tail->help, "fix: break the dependency/load-order cycle") != NULL);
        stop();
    }

    // ---- recommends / suggests / soft_conflicts: never fail, advisory rows + startup logs ----
    {
        const char *ids[] = {"rec-missing"};
        start(ids, 1);
        CHECK(runtime_mods_loaded_count() == 1 && runtime_mods_failed_count() == 0);
        CHECK(runtime_mods_last_init_error()[0] == 0);
        memset(&b, 0, sizeof b);
        rm_ui_rows(RM_UI_PAGE_MANAGE, 0, collect, &b);
        const RmUiRow *w = row_find(&b, "rm.manage.diag.warn.rec-missing.0");
        CHECK(w && strstr(w->title, "recommends not-installed >=1.0.0") != NULL);
        CHECK(w && strstr(w->title, "not installed (no provider)") != NULL && strstr(w->help, "fix:") != NULL);
        const RmUiRow *hdr = row_find(&b, "rm.manage.hdr.rec-missing");
        CHECK(hdr && strstr(hdr->help, "recommends not-installed >=1.0.0") != NULL && strstr(hdr->help, "advisory:") != NULL);
        const RmUiRow *dr = row_find(&b, "rm.manage.dep.rec-missing.0");
        CHECK(dr && strstr(dr->title, "recommends not-installed >=1.0.0 -> not installed (advisory)") != NULL);
        CHECK(!row_find(&b, "rm.manage.diag.fail.rec-missing") && !row_find(&b, "rm.manage.last_error"));
        stop();
    }
    {
        // recommends a disabled mod: advisory only, no failure.
        const char *ids[] = {"rec-disabled"};
        start(ids, 1);
        CHECK(runtime_mods_loaded_count() == 1 && runtime_mods_failed_count() == 0);
        memset(&b, 0, sizeof b);
        rm_ui_rows(RM_UI_PAGE_MANAGE, 0, collect, &b);
        const RmUiRow *w = row_find(&b, "rm.manage.diag.warn.rec-disabled.0");
        CHECK(w && strstr(w->title, "recommends dep-lib >=2.0.0") != NULL && strstr(w->title, "not enabled (disabled in enabled.txt)") != NULL);
        const RmUiRow *dr = row_find(&b, "rm.manage.dep.rec-disabled.0");
        CHECK(dr && strstr(dr->title, "recommends dep-lib >=2.0.0 -> not enabled (advisory)") != NULL);
        stop();
    }
    {
        // recommends present but version-mismatched: advisory only.
        const char *ids[] = {"rec-mismatch", "dep-lib"};
        start(ids, 2);
        CHECK(runtime_mods_loaded_count() == 2 && runtime_mods_failed_count() == 0);
        CHECK(runtime_mods_last_init_error()[0] == 0);
        memset(&b, 0, sizeof b);
        rm_ui_rows(RM_UI_PAGE_MANAGE, 0, collect, &b);
        const RmUiRow *w = row_find(&b, "rm.manage.diag.warn.rec-mismatch.0");
        CHECK(w && strstr(w->title, "recommends dep-lib >=9.0.0") != NULL);
        CHECK(w && strstr(w->title, "version mismatch: needs >=9.0.0, found dep-lib 2.1.0") != NULL && strstr(w->help, "fix:") != NULL);
        const RmUiRow *dr = row_find(&b, "rm.manage.dep.rec-mismatch.0");
        CHECK(dr && strstr(dr->title, "recommends dep-lib >=9.0.0 -> version mismatch (advisory): needs >=9.0.0, found 2.1.0") != NULL);
        stop();
    }
    {
        // recommends satisfied: no advisory row; dep row shows ok.
        const char *ids[] = {"rec-ok", "dep-lib"};
        start(ids, 2);
        CHECK(runtime_mods_loaded_count() == 2 && runtime_mods_failed_count() == 0);
        memset(&b, 0, sizeof b);
        rm_ui_rows(RM_UI_PAGE_MANAGE, 0, collect, &b);
        CHECK(!row_find(&b, "rm.manage.diag.warn.rec-ok.0"));
        const RmUiRow *dr = row_find(&b, "rm.manage.dep.rec-ok.0");
        CHECK(dr && strstr(dr->title, "recommends dep-lib >=2.0.0 -> ok 2.1.0") != NULL);
        const RmUiRow *hdr = row_find(&b, "rm.manage.hdr.rec-ok");
        CHECK(hdr && strstr(hdr->help, "advisory:") == NULL);
        stop();
    }
    {
        // suggests: missing and mismatched are hints only; satisfied produces no advisory.
        const char *one[] = {"sug-missing"};
        start(one, 1);
        CHECK(runtime_mods_loaded_count() == 1 && runtime_mods_failed_count() == 0);
        memset(&b, 0, sizeof b);
        rm_ui_rows(RM_UI_PAGE_MANAGE, 0, collect, &b);
        const RmUiRow *w = row_find(&b, "rm.manage.diag.warn.sug-missing.0");
        CHECK(w && strstr(w->title, "suggests not-installed *") != NULL && strstr(w->title, "not installed (no provider) (hint)") != NULL);
        CHECK(w && strstr(w->help, "fix:") != NULL);
        const RmUiRow *dr = row_find(&b, "rm.manage.dep.sug-missing.0");
        CHECK(dr && strstr(dr->title, "suggests not-installed * -> not installed (hint)") != NULL);
        stop();
        const char *bad[] = {"sug-mismatch", "dep-lib"};
        start(bad, 2);
        CHECK(runtime_mods_loaded_count() == 2 && runtime_mods_failed_count() == 0);
        memset(&b, 0, sizeof b);
        rm_ui_rows(RM_UI_PAGE_MANAGE, 0, collect, &b);
        const RmUiRow *mw = row_find(&b, "rm.manage.diag.warn.sug-mismatch.0");
        CHECK(mw && strstr(mw->title, "suggests dep-lib >=9.0.0") != NULL && strstr(mw->title, "(hint)") != NULL);
        const RmUiRow *mdr = row_find(&b, "rm.manage.dep.sug-mismatch.0");
        CHECK(mdr && strstr(mdr->title, "suggests dep-lib >=9.0.0 -> version mismatch (hint): needs >=9.0.0, found 2.1.0") != NULL);
        stop();
        const char *ok[] = {"sug-ok", "dep-lib"};
        start(ok, 2);
        CHECK(runtime_mods_loaded_count() == 2 && runtime_mods_failed_count() == 0);
        memset(&b, 0, sizeof b);
        rm_ui_rows(RM_UI_PAGE_MANAGE, 0, collect, &b);
        CHECK(!row_find(&b, "rm.manage.diag.warn.sug-ok.0"));
        const RmUiRow *odr = row_find(&b, "rm.manage.dep.sug-ok.0");
        CHECK(odr && strstr(odr->title, "suggests dep-lib >=2.0.0 -> ok 2.1.0") != NULL);
        stop();
    }
    {
        // soft conflict: warning only, load continues; absent/disabled/mismatch produce no advisory.
        const char *ids[] = {"soft-conflict", "dep-lib"};
        start(ids, 2);
        printf("soft conflict: loaded=%d failed=%d err=\"%s\"\n", runtime_mods_loaded_count(), runtime_mods_failed_count(),
               runtime_mods_last_init_error());
        CHECK(runtime_mods_loaded_count() == 2 && runtime_mods_failed_count() == 0);
        CHECK(runtime_mods_last_init_error()[0] == 0);
        memset(&b, 0, sizeof b);
        rm_ui_rows(RM_UI_PAGE_MANAGE, 0, collect, &b);
        const RmUiRow *w = row_find(&b, "rm.manage.diag.warn.soft-conflict.0");
        CHECK(w && strstr(w->title, "soft-conflicts dep-lib >=2.0.0") != NULL);
        CHECK(w && strstr(w->title, "soft conflict with dep-lib 2.1.0") != NULL && strstr(w->help, "fix:") != NULL);
        const RmUiRow *hdr = row_find(&b, "rm.manage.hdr.soft-conflict");
        CHECK(hdr && strstr(hdr->help, "soft-conflicts dep-lib >=2.0.0: SOFT CONFLICT with dep-lib 2.1.0 (warning)") != NULL);
        const RmUiRow *dr = row_find(&b, "rm.manage.dep.soft-conflict.0");
        CHECK(dr && strstr(dr->title, "soft-conflicts dep-lib >=2.0.0 -> SOFT CONFLICT with dep-lib 2.1.0 (warning)") != NULL);
        CHECK(!row_find(&b, "rm.manage.diag.fail.soft-conflict") && !row_find(&b, "rm.manage.last_error"));
        stop();
        const char *one[] = {"soft-conflict"};
        start(one, 1);
        CHECK(runtime_mods_loaded_count() == 1 && runtime_mods_failed_count() == 0);
        memset(&b, 0, sizeof b);
        rm_ui_rows(RM_UI_PAGE_MANAGE, 0, collect, &b);
        CHECK(!row_find(&b, "rm.manage.diag.warn.soft-conflict.0"));
        const RmUiRow *cdr = row_find(&b, "rm.manage.dep.soft-conflict.0");
        CHECK(cdr && strstr(cdr->title, "soft-conflicts dep-lib >=2.0.0 -> clear (dep-lib 2.1.0 is disabled)") != NULL);
        stop();
    }
    {
        // One mod with all three advisory tiers: deterministic .0/.1/.2 rows in manifest order.
        const char *ids[] = {"advisory-multi", "dep-lib", "soft-other"};
        start(ids, 3);
        CHECK(runtime_mods_loaded_count() == 3 && runtime_mods_failed_count() == 0);
        CHECK(runtime_mods_last_init_error()[0] == 0);
        memset(&b, 0, sizeof b);
        rm_ui_rows(RM_UI_PAGE_MANAGE, 0, collect, &b);
        const RmUiRow *w0 = row_find(&b, "rm.manage.diag.warn.advisory-multi.0");
        const RmUiRow *w1 = row_find(&b, "rm.manage.diag.warn.advisory-multi.1");
        const RmUiRow *w2 = row_find(&b, "rm.manage.diag.warn.advisory-multi.2");
        CHECK(w0 && strstr(w0->title, "recommends not-installed *") != NULL);
        CHECK(w1 && strstr(w1->title, "suggests dep-lib >=9.0.0") != NULL);
        CHECK(w2 && strstr(w2->title, "soft-conflicts soft-other >=1.0.0") != NULL);
        CHECK(!row_find(&b, "rm.manage.diag.warn.advisory-multi.3"));
        const RmUiRow *sum = row_find(&b, "rm.manage.diag.summary");
        CHECK(sum && strstr(sum->help, "loaded=3 failed=0 skipped=") != NULL && strstr(sum->help, "advisories=3") != NULL);
        const RmUiRow *hdr = row_find(&b, "rm.manage.hdr.advisory-multi");
        CHECK(hdr && strstr(hdr->help, "advisory: recommends not-installed *: not installed (no provider); suggests dep-lib >=9.0.0: version mismatch") != NULL);
        stop();
    }
    {
        // Alias advisory: recommends a disabled alias provider -> advisory; enabled matching provider -> satisfied.
        const char *one[] = {"alias-rec"};
        start(one, 1);
        CHECK(runtime_mods_loaded_count() == 1 && runtime_mods_failed_count() == 0);
        memset(&b, 0, sizeof b);
        rm_ui_rows(RM_UI_PAGE_MANAGE, 0, collect, &b);
        const RmUiRow *w = row_find(&b, "rm.manage.diag.warn.alias-rec.0");
        CHECK(w && strstr(w->title, "recommends corelib >=2.0.0") != NULL);
        CHECK(w && strstr(w->title, "not enabled (alias 'corelib'; provider disabled: alias-prov-a 2.1.0)") != NULL);
        const RmUiRow *dr = row_find(&b, "rm.manage.dep.alias-rec.0");
        CHECK(dr && strstr(dr->title, "recommends corelib >=2.0.0 -> not enabled (advisory; alias 'corelib' provider disabled: alias-prov-a 2.1.0)") !=
                       NULL);
        stop();
        const char *ids[] = {"alias-prov-a", "alias-rec"};
        start(ids, 2);
        CHECK(runtime_mods_loaded_count() == 2 && runtime_mods_failed_count() == 0);
        memset(&b, 0, sizeof b);
        rm_ui_rows(RM_UI_PAGE_MANAGE, 0, collect, &b);
        CHECK(!row_find(&b, "rm.manage.diag.warn.alias-rec.0"));
        const RmUiRow *odr = row_find(&b, "rm.manage.dep.alias-rec.0");
        CHECK(odr && strstr(odr->title, "recommends corelib >=2.0.0 -> ok 2.1.0 (provider alias-prov-a)") != NULL);
        stop();
    }
    {
        // Alias soft conflict: warning only.
        const char *ids[] = {"alias-soft", "alias-prov-a"};
        start(ids, 2);
        CHECK(runtime_mods_loaded_count() == 2 && runtime_mods_failed_count() == 0);
        CHECK(runtime_mods_last_init_error()[0] == 0);
        memset(&b, 0, sizeof b);
        rm_ui_rows(RM_UI_PAGE_MANAGE, 0, collect, &b);
        const RmUiRow *w = row_find(&b, "rm.manage.diag.warn.alias-soft.0");
        CHECK(w && strstr(w->title, "soft-conflicts core >=2.0.0") != NULL);
        CHECK(w && strstr(w->title, "soft conflict with alias 'core' (provider alias-prov-a 2.1.0)") != NULL);
        const RmUiRow *dr = row_find(&b, "rm.manage.dep.alias-soft.0");
        CHECK(dr && strstr(dr->title, "soft-conflicts core >=2.0.0 -> SOFT CONFLICT with alias 'core' (provider alias-prov-a 2.1.0) (warning)") !=
                       NULL);
        stop();
    }

    // ---- manifest validation: duplicate/bad provides, cross-tier duplicates, unknown load_order key, bad ranges ----
    {
        const char *bad[] = {"bad-provides-name", "bad-provides-dup", "bad-provides-own", "bad-provides-empty",
                             "bad-cross-dup", "bad-order-key", "bad-rec-range", "bad-rec-id"};
        start(bad, 8);
        printf("bad tier manifests: loaded=%d failed=%d last=%s\n", runtime_mods_loaded_count(), runtime_mods_failed_count(),
               runtime_mods_last_init_error());
        CHECK(runtime_mods_loaded_count() == 0 && runtime_mods_failed_count() == 8);
        memset(&b, 0, sizeof b);
        rm_ui_rows(RM_UI_PAGE_MANAGE, 0, collect, &b);
        static const char *const expect[][2] = {
            {"bad-provides-name", "bad provides alias 'bad/alias' in [mod] provides"},
            {"bad-provides-dup", "duplicate provides alias 'dup'"},
            {"bad-provides-own", "provides alias 'bad-provides-own' duplicates mod id"},
            {"bad-provides-empty", "empty [mod] provides"},
            {"bad-cross-dup", "duplicate dependency entry 'dep-lib'"},
            {"bad-order-key", "unknown [load_order] key 'sideways'"},
            {"bad-rec-range", "bad version range for 'dep-lib' ('>=oops')"},
            {"bad-rec-id", "[recommends] bad mod id 'bad/id'"},
        };
        for (size_t i = 0; i < sizeof expect / sizeof expect[0]; i++) {
            char rid[96];
            snprintf(rid, sizeof rid, "rm.manage.diag.fail.%s", expect[i][0]);
            const RmUiRow *r = row_find(&b, rid);
            printf("  %s -> %s\n", rid, r ? r->title : "(missing)");
            CHECK(r && strstr(r->title, expect[i][1]) != NULL);
            CHECK(r && strstr(r->help, "fix:") != NULL);
        }
        stop();
    }

    // ---- F1 diagnostics summary + startup log capture ----
    {
        const char *log_path = "obj/runtime-mod-test/init-diag.log";
        remove(log_path);
        int captured = capture_log_begin(log_path);
        const char *ids[] = {"rec-missing", "dep-lib", "soft-conflict", "dep-missing"};
        start(ids, 4);
        capture_log_end();
        printf("diag scenario: loaded=%d failed=%d last=%s captured=%d\n", runtime_mods_loaded_count(), runtime_mods_failed_count(),
               runtime_mods_last_init_error(), captured);
        CHECK(runtime_mods_loaded_count() == 3 && runtime_mods_failed_count() == 1);
        CHECK(strstr(runtime_mods_last_init_error(), "required dependency 'not-there' is not enabled") != NULL);
        memset(&b, 0, sizeof b);
        rm_ui_rows(RM_UI_PAGE_MANAGE, 0, collect, &b);
        const RmUiRow *sum = row_find(&b, "rm.manage.diag.summary");
        CHECK(sum && strstr(sum->help, "loaded=3 failed=1 skipped=") != NULL && strstr(sum->help, "advisories=2") != NULL);
        const RmUiRow *fail = row_find(&b, "rm.manage.diag.fail.dep-missing");
        CHECK(fail && strstr(fail->title, "dep-missing: required dependency 'not-there' is not enabled") != NULL);
        CHECK(fail && strstr(fail->help, "fix: enable the missing dependency") != NULL);
        CHECK(fail && strstr(fail->help, "reason:") != NULL);
        const RmUiRow *w0 = row_find(&b, "rm.manage.diag.warn.rec-missing.0");
        const RmUiRow *w1 = row_find(&b, "rm.manage.diag.warn.soft-conflict.0");
        CHECK(w0 && strstr(w0->title, "recommends not-installed >=1.0.0 - not installed (no provider)") != NULL);
        CHECK(w0 && strstr(w0->help, "fix:") != NULL);
        CHECK(w1 && strstr(w1->title, "soft-conflicts dep-lib >=2.0.0 - soft conflict with dep-lib 2.1.0") != NULL);
        CHECK(!row_find(&b, "rm.manage.diag.warn.dep-lib.0"));
        // Existing row IDs/help prefixes remain present alongside the new diagnostics rows.
        CHECK(row_find(&b, "rm.manage.header") && strstr(row_find(&b, "rm.manage.header")->help, "3 loaded, 1 failed") != NULL);
        CHECK(row_find(&b, "rm.manage.section.mods") && row_find(&b, "rm.manage.section.order") && row_find(&b, "rm.manage.conflicts"));
        CHECK(row_find(&b, "rm.manage.hdr.dep-missing") && row_find(&b, "rm.manage.diagnostic.dep-missing"));
        CHECK(row_find(&b, "rm.manage.dep.dep-missing.0") && row_find(&b, "rm.manage.last_error"));
        CHECK(!row_find(&b, "rm.manage.dep.rec-missing.1"));  // one dep row per declared entry
        if (captured) {
            static char log[65536];
            int n = read_log_file(log_path, log, sizeof log);
            printf("captured log: %d bytes\n", n);
            CHECK(n > 0);
            CHECK(strstr(log, "[rm] Runtime Mods: 3 loaded, 1 failed (Lua ") != NULL);
            CHECK(strstr(log, "[rm] Runtime Mods summary: 3 loaded, 1 failed, ") != NULL);
            CHECK(strstr(log, "skipped (disabled)") != NULL && strstr(log, "2 advisory") != NULL);
            CHECK(strstr(log, "[rm] failed mod dep-missing: required dependency 'not-there' is not enabled") != NULL);
            CHECK(strstr(log, "(fix: enable the missing dependency") != NULL);
            CHECK(strstr(log, "[rm] skipped mods (disabled, ") != NULL);
            CHECK(strstr(log, "[rm] advisory rec-missing: recommends not-installed >=1.0.0: not installed (no provider)") != NULL);
            CHECK(strstr(log, "[rm] advisory soft-conflict: soft-conflicts dep-lib >=2.0.0: soft conflict with dep-lib 2.1.0") != NULL);
        } else {
            printf("stderr log capture unavailable; skipped log-line checks\n");
        }
        stop();
        remove(log_path);
    }
}

// The management report and individual settings pages have disjoint contents.
static void test_mod_panel(void) {
    printf("\n== unified Runtime Mods panel: manifest metadata, dependency status, load order, settings/toggles ==\n");
    {
        const char *ids[] = {"meta-panel", "hit-info"};
        start(ids, 2);
        CHECK(runtime_mods_loaded_count() == 2);
        Rows b;
        memset(&b, 0, sizeof b);
        rm_ui_rows(RM_UI_PAGE_MANAGE, 0, collect, &b);
        const RmUiRow *hdr = row_find(&b, "rm.manage.hdr.meta-panel");
        CHECK(hdr && strstr(hdr->help, "kind=lua") && strstr(hdr->help, "version=1.0.0") != NULL);
        CHECK(hdr && strstr(hdr->help, "author=Alice") && strstr(hdr->help, "Panel demo mod") != NULL);
        CHECK(hdr && strstr(hdr->help, "homepage=https://example.invalid/meta") && strstr(hdr->help, "license=MIT") != NULL);
        const RmUiRow *meta = row_find(&b, "rm.manage.meta.meta-panel");
        CHECK(meta && !strcmp(meta->title, "1.0.0 - Alice: Panel demo mod") && !strcmp(meta->help, "https://example.invalid/meta"));
        CHECK(row_find(&b, "rm.manage.section.mods") && row_find(&b, "rm.manage.section.order") && !row_find(&b, "rm.manage.section.settings"));
        // load order rows exist for both loaded mods
        CHECK(row_find(&b, "rm.manage.order.0") && row_find(&b, "rm.manage.order.1") && !row_find(&b, "rm.manage.order.2"));
        CHECK(!row_find(&b, "rm.meta-panel.flag") && !row_find(&b, "rm.manage:priority:meta-panel"));
        const RmUiRow *dep_hdr = row_find(&b, "rm.manage.hdr.dep-lib");
        CHECK(dep_hdr && strstr(dep_hdr->help, "kind=lua") && strstr(dep_hdr->help, "; disabled") != NULL);
        Rows *list = mod_list(0);
        const RmUiRow *meta_row = row_find(list, "rm.manage:priority:meta-panel");
        const RmUiRow *disabled = row_find(list, "rm.manage:priority:dep-lib");
        CHECK(disabled && !disabled->settings_page && !disabled->on);
        CHECK(meta_row && meta_row->settings_page);
        b.n = 0;
        rm_ui_rows(meta_row->settings_page, 0, collect, &b);
        const RmUiRow *flag = row_find(&b, "rm.meta-panel.flag");
        const RmUiRow *mode = row_find(&b, "rm.meta-panel.mode");
        CHECK(flag && flag->kind == RM_UI_BOOL && row_value_is(flag, "On"));
        CHECK(mode && mode->kind == RM_UI_CHOICE && mode->selected == 1 && row_value_is(mode, "B"));
        CHECK(!row_find(&b, "rm.hit-info.show_damage"));
        rm_ui_adjust("rm.meta-panel.flag", -1);
        CHECK(rm_ui_dirty() == 1);
        memset(&b, 0, sizeof b);
        rm_ui_rows(meta_row->settings_page, 0, collect, &b);
        CHECK(row_value_is(row_find(&b, "rm.meta-panel.flag"), "Off"));
        CHECK(rm_ui_save() == 0 && rm_ui_dirty() == 0);
        stop();
    }
    {
        const char *ids[] = {"dep-user", "dep-lib"};
        start(ids, 2);
        Rows b;
        memset(&b, 0, sizeof b);
        rm_ui_rows(RM_UI_PAGE_MANAGE, 0, collect, &b);
        const RmUiRow *du = row_find(&b, "rm.manage.hdr.dep-user");
        CHECK(du && strstr(du->help, "requires dep-lib >=2.0.0, <3.0.0") != NULL);
        CHECK(du && strstr(du->help, "requires dep-lib >=2.0.0, <3.0.0: ok 2.1.0") != NULL);
        CHECK(du && strstr(du->help, "after dep-lib") == NULL);
        const RmUiRow *dep = row_find(&b, "rm.manage.dep.dep-user.0");
        CHECK(dep && strstr(dep->title, "requires dep-lib >=2.0.0, <3.0.0 -> ok 2.1.0") != NULL);
        const RmUiRow *o0 = row_find(&b, "rm.manage.order.0");
        const RmUiRow *o1 = row_find(&b, "rm.manage.order.1");
        CHECK(o0 && o1 && strstr(o0->title, "dep-lib") && strstr(o1->title, "dep-user"));
        stop();
    }
    {
        const char *ids[] = {"dep-old", "dep-lib"};
        start(ids, 2);
        Rows b;
        memset(&b, 0, sizeof b);
        rm_ui_rows(RM_UI_PAGE_MANAGE, 0, collect, &b);
        const RmUiRow *old = row_find(&b, "rm.manage.dep.dep-old.0");
        CHECK(old && strstr(old->title, "needs >=3.0.0, found 2.1.0") != NULL);
        const RmUiRow *oldh = row_find(&b, "rm.manage.hdr.dep-old");
        CHECK(oldh && strstr(oldh->help, "requires dep-lib >=3.0.0: needs >=3.0.0, found 2.1.0") != NULL);
        stop();
    }
    {
        const char *ids[] = {"dep-missing"};
        start(ids, 1);
        Rows b;
        memset(&b, 0, sizeof b);
        rm_ui_rows(RM_UI_PAGE_MANAGE, 0, collect, &b);
        const RmUiRow *miss = row_find(&b, "rm.manage.dep.dep-missing.0");
        CHECK(miss && strstr(miss->title, "requires not-there >=1.0.0 -> missing") != NULL);
        stop();
    }
}

static void native_entry_case(const char *extra, const char *expected) {
    mod("native-test", extra, "");
    const char *ids[] = {"native-test"};
    start(ids, 1);
    CHECK(runtime_mods_loaded_count() == !!expected);
    CHECK(runtime_mods_failed_count() == !expected);
    g_notify_count = 0;
    runtime_mods_frame(0.016f);
    if (expected) {
        CHECK(g_notify_count == 1 && !strcmp(g_notice_title, "abi") && !strcmp(g_notice_text, expected));
    } else {
        CHECK(g_notify_count == 0);
    }
    stop();
}

static const char *v18_ext(void);

static void abi_case(int mode, const char *bounds, const char *expected) {
    char extra[512];
    snprintf(extra, sizeof extra, "kind = native\nnative = abi-%d.%s\n%s\n", mode, v18_ext(), bounds);
    native_entry_case(extra, expected);
}

static void test_native_views(void) {
    abi_case(17, "", "17");
#if defined(_WIN32) && (defined(__x86_64__) || defined(_M_X64))
    abi_case(13, "native_android_aarch64=foreign.so\nnative_windows_x86_64=abi-17.dll", "17");
    native_entry_case("kind=native\nnative_windows_x86_64=abi-17.dll\nnative=missing.dll", "17");
    native_entry_case("kind=native\nnative_windows_x86_64=abi-17.dll", "17");
    abi_case(17, "native_windows_x86_64=missing.dll", NULL);
    abi_case(17, "native_windows_x86_64=../abi-17.dll", NULL);
#elif defined(__linux__) && defined(__x86_64__) && !defined(__ANDROID__)
    abi_case(13, "native_windows_x86_64=foreign.dll\nnative_linux_x86_64=abi-17.so", "17");
    native_entry_case("kind=native\nnative_linux_x86_64=abi-17.so\nnative=missing.so", "17");
    native_entry_case("kind=native\nnative_linux_x86_64=abi-17.so", "17");
    abi_case(17, "native_linux_x86_64=missing.so", NULL);
    abi_case(17, "native_linux_x86_64=../abi-17.so", NULL);
#endif
    abi_case(17, "native_abi_min=13\nnative_abi_max=18", "17");
    abi_case(13, "native_abi_max=13", "13");
    abi_case(13, "", "13");  // legacy v17 rejection followed by v13
    abi_case(113, "", NULL);  // ...but never when the failed v17 attempt registered host state (no duplicate hooks)
    abi_case(13, "native_abi_min=17", NULL);
    abi_case(17, "native_abi_min=14\nnative_abi_max=16", NULL);
    abi_case(17, "native_abi_min=17\nnative_abi_max=13", NULL);
    abi_case(117, "native_abi_min=13\nnative_abi_max=13", "17");
    // ---- v18 negotiation matrix (host max 18; v17 prefix/v13 unchanged) ----
    abi_case(17, "native_abi_min=17\nnative_abi_max=17", "17");   // explicit 17..17 -> v17 (never auto-upgrades)
    abi_case(17, "native_abi_min=13\nnative_abi_max=17", "17");   // 13..17 -> v17
    abi_case(118, "", "18");                                       // export 18..18 -> v18
    abi_case(218, "native_abi_min=17\nnative_abi_max=17", "18");   // exports win over manifest 17..17 -> v18
    abi_case(318, "", "18");                                       // export 17..18 -> highest common v18
    abi_case(318, "native_abi_min=13\nnative_abi_max=18", "18");   // 13..18 -> v18 (export range 17..18)
    abi_case(18, "native_abi_min=13\nnative_abi_max=18", "18");    // manifest 13..18 -> v18
    abi_case(18, "native_abi_min=17\nnative_abi_max=18", "18");    // manifest 17..18 -> v18
    abi_case(18, "native_abi_min=18\nnative_abi_max=18", "18");    // manifest 18..18 -> v18
    abi_case(18, "native_abi_min=17\nnative_abi_max=17", NULL);    // explicit 17..17 does not reach an 18-only mod
    abi_case(18, "native_abi_min=13\nnative_abi_max=17", NULL);    // 13..17 does not reach an 18-only mod
    abi_case(117, "native_abi_min=13\nnative_abi_max=18", "17");   // export 17..17 beats manifest 13..18
    abi_case(18, "", NULL);                                        // undeclared default {17,13} never gets v18
    // export 17..18: v18 is tried first; registering host state before failing forbids the v17 retry.
    {
        char extra[128];
        snprintf(extra, sizeof extra, "kind = native\nnative = abi-418.%s\nnative_abi_min=17\nnative_abi_max=18\n", v18_ext());
        mod("native-test", extra, "");
        const char *ids[] = {"native-test"};
        start(ids, 1);
        CHECK(runtime_mods_loaded_count() == 0 && runtime_mods_failed_count() == 1);
        CHECK(strstr(runtime_mods_last_init_error(), "not retrying older ABI") != NULL);
        CHECK(strstr(runtime_mods_last_init_error(), "simulated failure after registering host state") != NULL);
        CHECK(runtime_mods_event_count() == 0);  // event registered before failing was rolled back
        CHECK(runtime_mods_hook_count() == 0);
        g_notify_count = 0;
        runtime_mods_frame(0.016f);
        CHECK(g_notify_count == 0);  // rolled-back event must not fire
        stop();
    }
    // 19..19 is outside the host range: the error dynamically lists every supported candidate view.
    abi_case(119, "", NULL);
    CHECK(strstr(runtime_mods_last_init_error(), "no compatible native ABI") != NULL);
    CHECK(strstr(runtime_mods_last_init_error(), "v19") != NULL);
    CHECK(strstr(runtime_mods_last_init_error(), "v13") != NULL);
    CHECK(strstr(runtime_mods_last_init_error(), "v17") != NULL);
    CHECK(strstr(runtime_mods_last_init_error(), "v18") != NULL);
}

// ---- v18 capability / lifecycle / readiness / manifest capability tests ----

static const char *v18_ext(void) {
#ifdef _WIN32
    return "dll";
#else
    return "so";
#endif
}

// Install the native v18 fixture (tests/native_v18_mod.c variants) under mod id "v18".
static void v18_fixture(const char *lib, const char *extra) {
    char ini[512];
    snprintf(ini, sizeof ini, "kind=native\nnative=%s.%s\n%s", lib, v18_ext(), extra ? extra : "");
    mod("v18", ini, "");
}

static uint32_t v18_accept_batch(Cpu *cpu, const char *json, uint32_t len) {
    (void)cpu;
    (void)json;
    (void)len;
    return 0;
}

static uint32_t v18_reject_batch(Cpu *cpu, const char *json, uint32_t len) {
    (void)cpu;
    (void)json;
    (void)len;
    rm_host_content_error("v18 batch rejected", 18);
    return 1;
}

// Lua mod that tries to claim weapon_piece id from a host.frame event: succeeds only if a failed mod's claim rolled back.
static void v18_claim_after(uint32_t id) {
    char lua[512];
    snprintf(lua, sizeof lua,
             "assert(rm.event('host.frame', function()\n"
             "  local ok = rm.content_claim('weapon_piece', %u)\n"
             "  rm.notify('claim-after', ok and 'ok' or 'taken')\n"
             "end))\n",
             id);
    mod("claim-after", "", lua);
}

static int v18_state(const char *id, RmModStateV1 *st) {
    memset(st, 0, sizeof *st);
    st->size = (uint32_t)sizeof *st;
    st->version = RM_MOD_STATE_V1;
    return rm_mod_state_v1(NULL, id, st);
}

static void test_v18_capabilities_env(void) {
    printf("\n== v18 capability_query + environment_get (host helpers, native fixture, Lua) ==\n");
    uint32_t sup = 9, ver = 9, flags = 9;
    CHECK(rm_host_capability_query(RM_CAP_LIFECYCLE_V1, &sup, &ver, &flags) == 0 && sup == 1 && ver == 1 && flags == 0);
    CHECK(rm_host_capability_query(RM_CAP_ENVIRONMENT_V1, &sup, &ver, &flags) == 0 && sup == 1 && ver == 1 && flags == 0);
    CHECK(rm_host_capability_query(RM_CAP_CONTENT32_V1, &sup, &ver, &flags) == 0 && sup == 0 && ver == 0 && flags == 0);
    CHECK(rm_host_capability_query(RM_CAP_ICON16_V1, &sup, &ver, &flags) == 0 && sup == 1 && ver == 1 && flags == 0);
    CHECK(rm_host_capability_query(RM_CAP_CONTENT32_CATALOG_V1, &sup, &ver, &flags) == 0 && sup == 1 && ver == 1 && flags == 0);
    // default build (no EFFEKSEER export): render.effects unsupported; a host exporting rm_native_effects_v1 answers 1/1/flags=1.
    CHECK(rm_host_capability_query(RM_CAP_RENDER_EFFECTS_V1, &sup, &ver, &flags) == 0 && sup == 0 && ver == 0 && flags == 0);
    CHECK(rm_host_capability_query(0x9999u, &sup, &ver, &flags) == 0 && sup == 0 && ver == 0 && flags == 0);
    CHECK(rm_host_capability_query(0u, &sup, &ver, &flags) == 0 && sup == 0 && ver == 0 && flags == 0);
    // The native fixture validates capability_query (six known IDs, unknown, invalid size/version/flags/NULL -> -1)
    // and environment_get (client/0, invalid size/version/NULL -> -1) from inside rmod_init.
    v18_fixture("v18", "");
    {
        const char *ids[] = {"v18"};
        g_notify_count = 0;
        start(ids, 1);
        printf("v18 fixture: loaded=%d failed=%d err=%s notify=%d '%s/%s'\n", runtime_mods_loaded_count(),
               runtime_mods_failed_count(), runtime_mods_last_init_error(), g_notify_count, g_notice_title, g_notice_text);
        CHECK(runtime_mods_loaded_count() == 1 && runtime_mods_failed_count() == 0);
        CHECK(g_notify_count == 2 && !strcmp(g_notice_title, "native-v18") && !strcmp(g_notice_text, "ready"));
        CHECK(rm_host_stage() == RM_STAGE_READY);
        stop();
    }
    // Lua rm.capability / rm.capability_flags: 1/1 + 1/1 + 1/1 (0x0006 U28a) + 1/1 (0x0004 U29 icon16) + 0/0
    // placeholder (0x0003 content32), unknown and invalid args answer 0 (no error).
    mod("cap-lua", "",
        "assert(rm.capability(0x0001) == 1 and rm.capability_flags(0x0001) == 0, 'lifecycle')\n"
        "assert(rm.capability(0x0002) == 1 and rm.capability_flags(0x0002) == 0, 'environment')\n"
        "assert(rm.capability(0x0003) == 0 and rm.capability_flags(0x0003) == 0, 'content32')\n"
        "assert(rm.capability(0x0004) == 1 and rm.capability_flags(0x0004) == 0, 'icon16')\n"
        "assert(rm.capability(0x0005) == 0 and rm.capability_flags(0x0005) == 0, 'effects')\n"
        "assert(rm.capability(0x0006) == 1 and rm.capability_flags(0x0006) == 0, 'content32.catalog')\n"
        "assert(rm.capability(0x9999) == 0 and rm.capability_flags(0x9999) == 0, 'unknown')\n"
        "assert(rm.capability(0) == 0 and rm.capability_flags(0) == 0, 'zero')\n"
        "assert(rm.capability(-1) == 0 and rm.capability('x') == 0 and rm.capability() == 0, 'invalid')\n"
        "rm.notify('cap-lua', 'ok')\n");
    {
        const char *ids[] = {"cap-lua"};
        g_notify_count = 0;
        start(ids, 1);
        printf("cap-lua: loaded=%d failed=%d err=%s\n", runtime_mods_loaded_count(), runtime_mods_failed_count(),
               runtime_mods_last_init_error());
        CHECK(runtime_mods_loaded_count() == 1 && runtime_mods_failed_count() == 0);
        CHECK(g_notify_count == 1 && !strcmp(g_notice_title, "cap-lua") && !strcmp(g_notice_text, "ok"));
        stop();
    }
}

static void test_v18_lifecycle_native(void) {
    printf("\n== v18 lifecycle stages/hooks + readiness (native fixture) ==\n");
    RmModStateV1 st;
    int state = -1, stage = -1;
    char reason[128] = "x";
    CHECK(rm_host_stage() == RM_STAGE_PRE_REGISTER);
    CHECK(rm_mod_ready_v1(NULL, "v18") == 0);
    CHECK(v18_state("v18", &st) == 0 && st.state == RM_MOD_STATE_ABSENT && st.stage == RM_STAGE_PRE_REGISTER && st.reason[0] == 0);
    CHECK(rm_host_mod_state("v18", &state, &stage, reason, sizeof reason) == 0 && state == RM_MOD_STATE_ABSENT &&
          stage == RM_STAGE_PRE_REGISTER && reason[0] == 0);
    CHECK(rm_host_mod_state(NULL, &state, &stage, reason, sizeof reason) == -1);
    // 1) no content batch: SETUP then READY fire during runtime_mods_init; each hook fires once.
    v18_fixture("v18", "");
    {
        const char *ids[] = {"v18"};
        g_notify_count = 0;
        start(ids, 1);
        CHECK(runtime_mods_loaded_count() == 1 && runtime_mods_failed_count() == 0);
        CHECK(g_notify_count == 2 && !strcmp(g_notice_title, "native-v18") && !strcmp(g_notice_text, "ready"));
        CHECK(rm_host_stage() == RM_STAGE_READY);
        CHECK(rm_host_mod_ready("v18") == 1 && rm_mod_ready_v1(NULL, "v18") == 1);
        CHECK(v18_state("v18", &st) == 0 && st.state == RM_MOD_STATE_READY && st.stage == RM_STAGE_READY && st.reason[0] == 0);
        CHECK(rm_host_mod_state("v18", &state, &stage, reason, sizeof reason) == 0 && state == RM_MOD_STATE_READY &&
              stage == RM_STAGE_READY && reason[0] == 0);
        CHECK(!runtime_mods_content_pending());
        runtime_mods_frame(0.016f);
        runtime_mods_frame(0.016f);
        runtime_mods_content_drain(NULL, NULL);
        CHECK(g_notify_count == 2);  // SETUP/READY hooks are one-shot
        stop();
        CHECK(g_notify_count == 3 && !strcmp(g_notice_title, "native-v18") && !strcmp(g_notice_text, "shutdown"));
        CHECK(rm_host_stage() == RM_STAGE_PRE_REGISTER);
        CHECK(rm_mod_ready_v1(NULL, "v18") == 0);
        CHECK(v18_state("v18", &st) == 0 && st.state == RM_MOD_STATE_ABSENT && st.stage == RM_STAGE_PRE_REGISTER);
        stop();
        CHECK(g_notify_count == 3);  // second shutdown is a no-op
    }
    // 2) pending content batch: SETUP fires during init, READY only after drain; readiness/state follow the stage.
    v18_fixture("v18-content", "");
    {
        const char *ids[] = {"v18"};
        g_notify_count = 0;
        start(ids, 1);
        CHECK(runtime_mods_loaded_count() == 1 && runtime_mods_failed_count() == 0);
        CHECK(runtime_mods_content_pending() == 1);
        CHECK(rm_host_stage() == RM_STAGE_SETUP);
        CHECK(g_notify_count == 1 && !strcmp(g_notice_title, "native-v18") && !strcmp(g_notice_text, "setup"));
        CHECK(rm_mod_ready_v1(NULL, "v18") == 0 && rm_host_mod_ready("v18") == 0);
        CHECK(v18_state("v18", &st) == 0 && st.state == RM_MOD_STATE_SETUP && st.stage == RM_STAGE_SETUP && st.reason[0] == 0);
        runtime_mods_content_drain(NULL, v18_accept_batch);
        CHECK(runtime_mods_content_pending() == 0 && rm_host_stage() == RM_STAGE_READY);
        CHECK(g_notify_count == 2 && !strcmp(g_notice_text, "ready"));
        CHECK(rm_mod_ready_v1(NULL, "v18") == 1 && rm_host_mod_ready("v18") == 1);
        CHECK(v18_state("v18", &st) == 0 && st.state == RM_MOD_STATE_READY && st.stage == RM_STAGE_READY);
        runtime_mods_content_drain(NULL, v18_accept_batch);
        CHECK(g_notify_count == 2);  // READY not refired by later drains
        stop();
        CHECK(g_notify_count == 3 && !strcmp(g_notice_text, "shutdown"));
    }
    // 3) rejected content batch: global stage still becomes READY, but the mod is FAILED/not ready with a reason.
    v18_fixture("v18-content", "");
    {
        const char *ids[] = {"v18"};
        g_notify_count = 0;
        start(ids, 1);
        CHECK(runtime_mods_content_pending() == 1 && rm_host_stage() == RM_STAGE_SETUP);
        CHECK(rm_mod_ready_v1(NULL, "v18") == 0);
        runtime_mods_content_drain(NULL, v18_reject_batch);
        CHECK(runtime_mods_content_pending() == 0 && rm_host_stage() == RM_STAGE_READY);
        CHECK(g_notify_count == 2 && !strcmp(g_notice_text, "ready"));  // READY hook still fires; mod reports failure
        CHECK(rm_mod_ready_v1(NULL, "v18") == 0 && rm_host_mod_ready("v18") == 0);
        CHECK(v18_state("v18", &st) == 0 && st.state == RM_MOD_STATE_FAILED && st.stage == RM_STAGE_READY);
        CHECK(strstr(st.reason, "v18 batch rejected") != NULL);
        stop();
    }
}

static void test_v18_lifecycle_lua(void) {
    printf("\n== v18 lifecycle hooks + readiness (Lua) ==\n");
    RmModStateV1 st;
    // Lua stage hooks: init-time stage/state/capability view; setup -> ready -> shutdown once; invalid args.
    mod("lua-life", "",
        "assert(rm.stage() == 'register', 'init stage='..tostring(rm.stage()))\n"
        "assert(rm.mod_state('lua-life') == 'registering')\n"
        "assert(rm.mod_ready('lua-life') == false)\n"
        "assert(rm.capability(0x0001) == 1 and rm.capability_flags(0x0001) == 0)\n"
        "assert(rm.capability(0x0002) == 1 and rm.capability_flags(0x0002) == 0)\n"
        "assert(rm.capability(0x0003) == 0 and rm.capability(0x0004) == 1 and rm.capability(0x9999) == 0)\n"
        "local hs, err = rm.on_stage('setup', function(st)\n"
        "  assert(st == 'setup' and rm.stage() == 'setup', 'setup stage')\n"
        "  assert(rm.mod_state('lua-life') == 'setup')\n"
        "  assert(rm.mod_ready('lua-life') == false)\n"
        "  rm.notify('lua-stage', 'setup')\n"
        "end)\n"
        "assert(hs, err)\n"
        "local hr, er = rm.on_stage('ready', function(st)\n"
        "  assert(st == 'ready' and rm.stage() == 'ready', 'ready stage')\n"
        "  assert(rm.mod_state('lua-life') == 'ready')\n"
        "  assert(rm.mod_ready('lua-life') == true)\n"
        "  rm.notify('lua-stage', 'ready')\n"
        "end)\n"
        "assert(hr, er)\n"
        "local hd, ed = rm.on_stage('shutdown', function(st)\n"
        "  assert(st == 'shutdown' and rm.stage() == 'shutdown', 'shutdown stage')\n"
        "  assert(rm.mod_ready('lua-life') == false)\n"
        "  assert(rm.mod_state('lua-life') == 'setup', 'active non-ready state during shutdown')\n"
        "  rm.notify('lua-stage', 'shutdown')\n"
        "end)\n"
        "assert(hd, ed)\n"
        "local bad, berr = rm.on_stage('bogus', function() end)\n"
        "assert(bad == nil and berr ~= nil, 'bad stage accepted')\n"
        "bad, berr = rm.on_stage('setup', 'not-a-function')\n"
        "assert(bad == nil and berr ~= nil, 'bad callback accepted')\n"
        "assert(not rm.stage_hook_remove(99999))\n"
        "assert(not rm.stage_hook_remove(0))\n");
    {
        const char *ids[] = {"lua-life"};
        g_notify_count = 0;
        start(ids, 1);
        printf("lua-life: loaded=%d failed=%d err=%s notify=%d '%s/%s'\n", runtime_mods_loaded_count(),
               runtime_mods_failed_count(), runtime_mods_last_init_error(), g_notify_count, g_notice_title, g_notice_text);
        CHECK(runtime_mods_loaded_count() == 1 && runtime_mods_failed_count() == 0);
        CHECK(g_notify_count == 2 && !strcmp(g_notice_title, "lua-stage") && !strcmp(g_notice_text, "ready"));
        CHECK(rm_host_stage() == RM_STAGE_READY);
        CHECK(rm_mod_ready_v1(NULL, "lua-life") == 1);
        CHECK(v18_state("lua-life", &st) == 0 && st.state == RM_MOD_STATE_READY && st.stage == RM_STAGE_READY);
        stop();
        CHECK(g_notify_count == 3 && !strcmp(g_notice_title, "lua-stage") && !strcmp(g_notice_text, "shutdown"));
        CHECK(rm_mod_ready_v1(NULL, "lua-life") == 0);
    }
    // on_stage after init (from a runtime event) is rejected with "only during mod init".
    mod("lua-late-stage", "",
        "assert(rm.event('host.frame', function()\n"
        "  local h, err = rm.on_stage('ready', function() end)\n"
        "  assert(h == nil and err and string.find(err, 'only during mod init', 1, true), 'late on_stage accepted: '..tostring(err))\n"
        "  rm.notify('lua-late-stage', 'ok')\n"
        "end))\n");
    {
        const char *ids[] = {"lua-late-stage"};
        g_notify_count = 0;
        start(ids, 1);
        CHECK(runtime_mods_loaded_count() == 1 && runtime_mods_failed_count() == 0);
        runtime_mods_frame(0.016f);
        CHECK(g_notify_count == 1 && !strcmp(g_notice_title, "lua-late-stage") && !strcmp(g_notice_text, "ok"));
        stop();
    }
    // Errors in Lua stage callbacks are contained/logged; later hooks still fire; the mod stays healthy.
    mod("lua-stage-err", "",
        "assert(rm.on_stage('setup', function() rm.notify('lua-stage-err', 'setup') end))\n"
        "assert(rm.on_stage('setup', function() error('setup boom') end))\n"
        "assert(rm.on_stage('ready', function() error('ready boom') end))\n"
        "assert(rm.on_stage('ready', function() rm.notify('lua-stage-err', 'ready') end))\n");
    {
        const char *ids[] = {"lua-stage-err"};
        const char *log_path = "obj/runtime-mod-test/v18-stage-err.log";
        remove(log_path);
        int captured = capture_log_begin(log_path);
        g_notify_count = 0;
        start(ids, 1);
        capture_log_end();
        CHECK(runtime_mods_loaded_count() == 1 && runtime_mods_failed_count() == 0);
        CHECK(g_notify_count == 2 && !strcmp(g_notice_title, "lua-stage-err") && !strcmp(g_notice_text, "ready"));
        CHECK(rm_mod_ready_v1(NULL, "lua-stage-err") == 1);
        CHECK(runtime_mods_error_count("lua-stage-err") == 0);  // stage callback errors do not poison the mod
        if (captured) {
            static char log[65536];
            int n = read_log_file(log_path, log, sizeof log);
            // Lua prefixes errors with "main.lua:<line>: " (kept for diagnostics like other callback errors).
            CHECK(n > 0 && strstr(log, "stage hook 'setup' error:") != NULL && strstr(log, "setup boom") != NULL &&
                  strstr(log, "stage hook 'ready' error:") != NULL && strstr(log, "ready boom") != NULL);
        }
        stop();
        remove(log_path);
    }
    // rm.stage_hook_remove: drop a pending READY hook from SETUP and the SHUTDOWN hook at init; second remove is false.
    mod("lua-stage-remove", "",
        "local hh = assert(rm.on_stage('ready', function() rm.notify('lua-stage-remove', 'ready') end))\n"
        "local hs = assert(rm.on_stage('setup', function()\n"
        "  assert(rm.stage_hook_remove(hh))\n"
        "  assert(not rm.stage_hook_remove(hh))\n"
        "  rm.notify('lua-stage-remove', 'setup')\n"
        "end))\n"
        "local hd = assert(rm.on_stage('shutdown', function() rm.notify('lua-stage-remove', 'shutdown') end))\n"
        "assert(rm.stage_hook_remove(hd))\n");
    {
        const char *ids[] = {"lua-stage-remove"};
        g_notify_count = 0;
        start(ids, 1);
        CHECK(runtime_mods_loaded_count() == 1 && runtime_mods_failed_count() == 0);
        CHECK(rm_host_stage() == RM_STAGE_READY);
        CHECK(g_notify_count == 1 && !strcmp(g_notice_title, "lua-stage-remove") && !strcmp(g_notice_text, "setup"));
        CHECK(rm_mod_ready_v1(NULL, "lua-stage-remove") == 1);
        stop();
        CHECK(g_notify_count == 1);  // READY hook was removed and SHUTDOWN hook was removed too
    }
}

static void test_v18_readiness_content_lua(void) {
    printf("\n== v18 readiness: content batches, controllers, failed state/reason (Lua) ==\n");
    RmModStateV1 st;
    // Batch mod: pending -> SETUP/not ready; accepted drain -> READY/ready.
    mod("lua-life-content", "",
        "assert(rm.register_content('{}'))\n"
        "assert(rm.on_stage('setup', function(st)\n"
        "  assert(rm.stage() == 'setup' and st == 'setup')\n"
        "  assert(rm.mod_ready('lua-life-content') == false)\n"
        "  assert(rm.mod_state('lua-life-content') == 'setup')\n"
        "  rm.notify('lua-content', st)\n"
        "end))\n"
        "assert(rm.on_stage('ready', function(st)\n"
        "  assert(rm.stage() == 'ready' and st == 'ready')\n"
        "  assert(rm.mod_ready('lua-life-content') == true)\n"
        "  assert(rm.mod_state('lua-life-content') == 'ready')\n"
        "  rm.notify('lua-content', st)\n"
        "end))\n");
    {
        const char *ids[] = {"lua-life-content"};
        g_notify_count = 0;
        start(ids, 1);
        CHECK(runtime_mods_loaded_count() == 1 && runtime_mods_failed_count() == 0);
        CHECK(runtime_mods_content_pending() == 1 && rm_host_stage() == RM_STAGE_SETUP);
        CHECK(g_notify_count == 1 && !strcmp(g_notice_title, "lua-content") && !strcmp(g_notice_text, "setup"));
        CHECK(rm_mod_ready_v1(NULL, "lua-life-content") == 0);
        CHECK(v18_state("lua-life-content", &st) == 0 && st.state == RM_MOD_STATE_SETUP && st.stage == RM_STAGE_SETUP);
        runtime_mods_content_drain(NULL, v18_accept_batch);
        CHECK(runtime_mods_content_pending() == 0 && rm_host_stage() == RM_STAGE_READY);
        CHECK(g_notify_count == 2 && !strcmp(g_notice_text, "ready"));
        CHECK(rm_mod_ready_v1(NULL, "lua-life-content") == 1);
        CHECK(v18_state("lua-life-content", &st) == 0 && st.state == RM_MOD_STATE_READY && st.stage == RM_STAGE_READY);
        stop();
    }
    // Controller without content: ready right after init.
    mod("lua-ctl", "", "assert(rm.register_controller_v1(function(dt) end))\n");
    {
        const char *ids[] = {"lua-ctl"};
        start(ids, 1);
        CHECK(runtime_mods_loaded_count() == 1 && rm_host_stage() == RM_STAGE_READY);
        CHECK(rm_mod_ready_v1(NULL, "lua-ctl") == 1);
        CHECK(v18_state("lua-ctl", &st) == 0 && st.state == RM_MOD_STATE_READY && st.stage == RM_STAGE_READY);
        stop();
    }
    // Controller with pending batch: not ready until drain accepts; rejected batch -> FAILED + reason.
    mod("lua-ctl-batch", "", "assert(rm.register_controller_v1(function(dt) end))\nassert(rm.register_content('{}'))\n");
    {
        const char *ids[] = {"lua-ctl-batch"};
        start(ids, 1);
        CHECK(runtime_mods_content_pending() == 1 && rm_host_stage() == RM_STAGE_SETUP);
        CHECK(rm_mod_ready_v1(NULL, "lua-ctl-batch") == 0);
        CHECK(v18_state("lua-ctl-batch", &st) == 0 && st.state == RM_MOD_STATE_SETUP && st.stage == RM_STAGE_SETUP);
        runtime_mods_content_drain(NULL, v18_accept_batch);
        CHECK(rm_host_stage() == RM_STAGE_READY && rm_mod_ready_v1(NULL, "lua-ctl-batch") == 1);
        CHECK(v18_state("lua-ctl-batch", &st) == 0 && st.state == RM_MOD_STATE_READY);
        stop();
    }
    {
        const char *ids[] = {"lua-ctl-batch"};
        start(ids, 1);
        runtime_mods_content_drain(NULL, v18_reject_batch);
        CHECK(runtime_mods_content_pending() == 0 && rm_host_stage() == RM_STAGE_READY);
        CHECK(rm_mod_ready_v1(NULL, "lua-ctl-batch") == 0 && rm_host_mod_ready("lua-ctl-batch") == 0);
        CHECK(v18_state("lua-ctl-batch", &st) == 0 && st.state == RM_MOD_STATE_FAILED && st.stage == RM_STAGE_READY);
        CHECK(strstr(st.reason, "v18 batch rejected") != NULL);
        stop();
    }
    // Failed init: FAILED state with reason; unknown/disabled ids report ABSENT/DISABLED and are never ready.
    mod("v18-fail-lua", "", "assert(rm.on_stage('ready', function() rm.notify('v18-fail-lua', 'stale') end))\nerror('lua init boom')\n");
    {
        const char *ids[] = {"v18-fail-lua", "lua-ctl"};
        g_notify_count = 0;
        start(ids, 2);
        CHECK(runtime_mods_loaded_count() == 1 && runtime_mods_failed_count() == 1);
        CHECK(rm_host_stage() == RM_STAGE_READY);
        CHECK(g_notify_count == 0);  // failed mod's READY hook was rolled back
        CHECK(rm_mod_ready_v1(NULL, "v18-fail-lua") == 0);
        CHECK(v18_state("v18-fail-lua", &st) == 0 && st.state == RM_MOD_STATE_FAILED && st.stage == RM_STAGE_READY);
        CHECK(strstr(st.reason, "lua init boom") != NULL);
        CHECK(rm_mod_ready_v1(NULL, "lua-ctl") == 1);
        CHECK(rm_mod_ready_v1(NULL, "no-such-mod") == 0);
        CHECK(v18_state("no-such-mod", &st) == 0 && st.state == RM_MOD_STATE_ABSENT && st.stage == RM_STAGE_READY && st.reason[0] == 0);
        CHECK(v18_state("hit-info", &st) == 0 && st.state == RM_MOD_STATE_DISABLED && st.stage == RM_STAGE_READY && st.reason[0] == 0);
        CHECK(rm_mod_ready_v1(NULL, "hit-info") == 0);
        CHECK(rm_mod_ready_v1(NULL, NULL) == 0 && rm_mod_ready_v1(NULL, "") == 0);
        stop();
    }
}

static void test_v18_rollback(void) {
    printf("\n== v18 rollback: failed init removes stage hooks/events/claims (native + Lua) ==\n");
    RmModStateV1 st;
    // Native v18-fail: registers SETUP/READY/SHUTDOWN hooks + host.frame event + content claim, then fails.
    v18_fixture("v18-fail", "");
    {
        const char *ids[] = {"v18"};
        g_notify_count = 0;
        start(ids, 1);
        printf("v18-fail: loaded=%d failed=%d err=%s notify=%d\n", runtime_mods_loaded_count(), runtime_mods_failed_count(),
               runtime_mods_last_init_error(), g_notify_count);
        CHECK(runtime_mods_loaded_count() == 0 && runtime_mods_failed_count() == 1);
        CHECK(strstr(runtime_mods_last_init_error(), "v18 fixture failed after registering host state") != NULL);
        CHECK(runtime_mods_event_count() == 0);
        CHECK(g_notify_count == 0);  // setup/ready hooks of the failed mod never fired
        CHECK(rm_host_stage() == RM_STAGE_READY);
        CHECK(rm_mod_ready_v1(NULL, "v18") == 0);
        CHECK(v18_state("v18", &st) == 0 && st.state == RM_MOD_STATE_FAILED && st.stage == RM_STAGE_READY);
        CHECK(strstr(st.reason, "failed after registering host state") != NULL);
        runtime_mods_frame(0.016f);
        CHECK(g_notify_count == 0);  // rolled-back event did not fire
        runtime_mods_content_drain(NULL, NULL);
        CHECK(g_notify_count == 0);
        stop();
        CHECK(g_notify_count == 0);  // SHUTDOWN hook was rolled back too
    }
    // Claim rollback: a Lua mod loaded after the failed native mod can claim the same weapon_piece id.
    v18_fixture("v18-fail", "");
    v18_claim_after(0x7f71u);
    {
        const char *ids[] = {"v18", "claim-after"};
        g_notify_count = 0;
        start(ids, 2);
        CHECK(runtime_mods_loaded_count() == 1 && runtime_mods_failed_count() == 1);
        CHECK(g_notify_count == 0);
        runtime_mods_frame(0.016f);
        CHECK(g_notify_count == 1 && !strcmp(g_notice_title, "claim-after") && !strcmp(g_notice_text, "ok"));
        stop();
    }
    // Lua failed init: stage hooks/event/claim registered before error('...') are dropped.
    mod("lua-rollback", "",
        "assert(rm.on_stage('setup', function() rm.notify('lua-rollback', 'stale-setup') end))\n"
        "assert(rm.on_stage('ready', function() rm.notify('lua-rollback', 'stale-ready') end))\n"
        "assert(rm.on_stage('shutdown', function() rm.notify('lua-rollback', 'stale-shutdown') end))\n"
        "assert(rm.event('host.frame', function() rm.notify('lua-rollback', 'stale-event') end))\n"
        "assert(rm.content_claim('weapon_piece', 0x7f72))\n"
        "error('rollback after register')\n");
    {
        const char *ids[] = {"lua-rollback"};
        g_notify_count = 0;
        start(ids, 1);
        CHECK(runtime_mods_loaded_count() == 0 && runtime_mods_failed_count() == 1);
        CHECK(strstr(runtime_mods_last_init_error(), "rollback after register") != NULL);
        CHECK(runtime_mods_event_count() == 0 && g_notify_count == 0);
        CHECK(v18_state("lua-rollback", &st) == 0 && st.state == RM_MOD_STATE_FAILED &&
              strstr(st.reason, "rollback after register") != NULL);
        runtime_mods_frame(0.016f);
        runtime_mods_content_drain(NULL, NULL);
        CHECK(g_notify_count == 0);
        stop();
        CHECK(g_notify_count == 0);
    }
    v18_claim_after(0x7f72u);
    {
        const char *ids[] = {"lua-rollback", "claim-after"};
        g_notify_count = 0;
        start(ids, 2);
        CHECK(runtime_mods_loaded_count() == 1 && runtime_mods_failed_count() == 1);
        CHECK(g_notify_count == 0);
        runtime_mods_frame(0.016f);
        CHECK(g_notify_count == 1 && !strcmp(g_notice_title, "claim-after") && !strcmp(g_notice_text, "ok"));
        stop();
    }
}

static void test_v18_manifest_capabilities(void) {
    printf("\n== v18 manifest capability negotiation (requires/optional, @min_version, parse errors) ==\n");
    // Satisfied required capabilities (hex, decimal, space/comma tokens, @1) load normally; init runs.
    mod("cap-ok", "requires_capabilities = 0x0001, 0x0002@1\noptional_capabilities = 0x0001 0x0002\n",
        "rm.notify('cap-ok', 'init')\n");
    {
        const char *ids[] = {"cap-ok"};
        g_notify_count = 0;
        start(ids, 1);
        printf("cap-ok: loaded=%d failed=%d err=%s\n", runtime_mods_loaded_count(), runtime_mods_failed_count(),
               runtime_mods_last_init_error());
        CHECK(runtime_mods_loaded_count() == 1 && runtime_mods_failed_count() == 0);
        CHECK(g_notify_count == 1 && !strcmp(g_notice_title, "cap-ok") && !strcmp(g_notice_text, "init"));
        stop();
    }
    mod("cap-decimal", "requires_capabilities = 1\n", "rm.notify('cap-decimal', 'init')\n");
    {
        const char *ids[] = {"cap-decimal"};
        g_notify_count = 0;
        start(ids, 1);
        CHECK(runtime_mods_loaded_count() == 1 && g_notify_count == 1 && !strcmp(g_notice_text, "init"));
        stop();
    }
    // U28a: 0x0006 content32.catalog is advertised at v1, so @1 is satisfied and @2 is a missing required capability.
    mod("cap-catalog", "requires_capabilities = 0x0006@1\n", "rm.notify('cap-catalog', 'init')\n");
    {
        const char *ids[] = {"cap-catalog"};
        g_notify_count = 0;
        start(ids, 1);
        printf("cap-catalog: loaded=%d failed=%d err=%s\n", runtime_mods_loaded_count(), runtime_mods_failed_count(),
               runtime_mods_last_init_error());
        CHECK(runtime_mods_loaded_count() == 1 && runtime_mods_failed_count() == 0);
        CHECK(g_notify_count == 1 && !strcmp(g_notice_title, "cap-catalog") && !strcmp(g_notice_text, "init"));
        stop();
    }
    mod("cap-catalog-bad", "requires_capabilities = 0x0006@2\n", "rm.notify('cap-catalog-bad', 'init')\n");
    {
        const char *ids[] = {"cap-catalog-bad"};
        g_notify_count = 0;
        start(ids, 1);
        CHECK(runtime_mods_loaded_count() == 0 && runtime_mods_failed_count() == 1 && g_notify_count == 0);
        CHECK(strstr(runtime_mods_last_init_error(), "missing required capabilities: 0x0006@2") != NULL);
        stop();
    }
    // Missing required capabilities fail before instantiation (init never runs); error lists missing tokens in order.
    mod("cap-missing", "requires_capabilities = 0x0005, 0x0003, 0x0001@2\n", "rm.notify('cap-missing', 'init')\n");
    {
        const char *ids[] = {"cap-missing"};
        g_notify_count = 0;
        start(ids, 1);
        printf("cap-missing: loaded=%d failed=%d err=%s\n", runtime_mods_loaded_count(), runtime_mods_failed_count(),
               runtime_mods_last_init_error());
        CHECK(runtime_mods_loaded_count() == 0 && runtime_mods_failed_count() == 1);
        CHECK(g_notify_count == 0);  // init was never instantiated/run
        CHECK(strstr(runtime_mods_last_init_error(), "missing required capabilities: 0x0005, 0x0003, 0x0001@2") != NULL);
        stop();
    }
    // @min_version: lifecycle v1 satisfies @1 but not @2; unsupported ID fails regardless of version.
    mod("cap-min-ok", "requires_capabilities = 0x0001@1\n", "rm.notify('cap-min-ok', 'init')\n");
    {
        const char *ids[] = {"cap-min-ok"};
        g_notify_count = 0;
        start(ids, 1);
        CHECK(runtime_mods_loaded_count() == 1 && g_notify_count == 1 && !strcmp(g_notice_text, "init"));
        stop();
    }
    mod("cap-min-bad", "requires_capabilities = 0x0001@2\n", "rm.notify('cap-min-bad', 'init')\n");
    {
        const char *ids[] = {"cap-min-bad"};
        g_notify_count = 0;
        start(ids, 1);
        CHECK(runtime_mods_loaded_count() == 0 && runtime_mods_failed_count() == 1 && g_notify_count == 0);
        CHECK(strstr(runtime_mods_last_init_error(), "missing required capabilities: 0x0001@2") != NULL);
        stop();
    }
    mod("cap-min-fx", "requires_capabilities = 0x0005@2\n", "rm.notify('cap-min-fx', 'init')\n");
    {
        const char *ids[] = {"cap-min-fx"};
        g_notify_count = 0;
        start(ids, 1);
        CHECK(runtime_mods_loaded_count() == 0 && runtime_mods_failed_count() == 1 && g_notify_count == 0);
        CHECK(strstr(runtime_mods_last_init_error(), "missing required capabilities: 0x0005@2") != NULL);
        stop();
    }
    // Native v18 fixture: a missing required capability fails before rmod_init, so no stage hooks/notifications run.
    v18_fixture("v18", "requires_capabilities = 0x0005\n");
    {
        const char *ids[] = {"v18"};
        g_notify_count = 0;
        start(ids, 1);
        CHECK(runtime_mods_loaded_count() == 0 && runtime_mods_failed_count() == 1 && g_notify_count == 0);
        CHECK(strstr(runtime_mods_last_init_error(), "missing required capabilities: 0x0005") != NULL);
        CHECK(rm_host_stage() == RM_STAGE_READY);  // no pending content, and no callbacks from the failed mod
        stop();
    }
    // Optional capabilities missing: log once, continue loading (mod may degrade); satisfied optional logs nothing.
    {
        const char *log_path = "obj/runtime-mod-test/v18-optional.log";
        remove(log_path);
        int captured = capture_log_begin(log_path);
        mod("cap-opt", "requires_capabilities = 0x0001\noptional_capabilities = 0x0005, 0x0003@2\n",
            "rm.notify('cap-opt', 'init')\n");
        const char *ids[] = {"cap-opt"};
        g_notify_count = 0;
        start(ids, 1);
        capture_log_end();
        CHECK(runtime_mods_loaded_count() == 1 && runtime_mods_failed_count() == 0);
        CHECK(g_notify_count == 1 && !strcmp(g_notice_title, "cap-opt") && !strcmp(g_notice_text, "init"));
        if (captured) {
            static char log[65536];
            int n = read_log_file(log_path, log, sizeof log);
            printf("v18 optional log: %d bytes\n", n);
            CHECK(n > 0 && strstr(log, "[rm] cap-opt: optional capabilities unavailable: 0x0005, 0x0003@2") != NULL);
        } else {
            printf("stderr log capture unavailable; skipped optional capability log check\n");
        }
        stop();
        remove(log_path);
    }
    {
        const char *log_path = "obj/runtime-mod-test/v18-optional-ok.log";
        remove(log_path);
        int captured = capture_log_begin(log_path);
        mod("cap-opt-ok", "optional_capabilities = 0x0001, 0x0002@1\n", "rm.notify('cap-opt-ok', 'init')\n");
        const char *ids[] = {"cap-opt-ok"};
        g_notify_count = 0;
        start(ids, 1);
        capture_log_end();
        CHECK(runtime_mods_loaded_count() == 1 && g_notify_count == 1 && !strcmp(g_notice_text, "init"));
        if (captured) {
            static char log[65536];
            int n = read_log_file(log_path, log, sizeof log);
            CHECK(n > 0 && strstr(log, "[rm] cap-opt-ok: optional capabilities unavailable") == NULL);
        }
        stop();
        remove(log_path);
    }
    // Invalid capability manifests fail parsing (init never runs) with a readable error.
    static const struct { const char *id, *cap, *needle; } bad[] = {
        {"cap-bad-id", "requires_capabilities = 0xZZ\n", "bad capability id '0xZZ'"},
        {"cap-bad-ver", "requires_capabilities = 0x0001@0\n", "bad capability version in '0x0001@0'"},
        {"cap-bad-tail", "requires_capabilities = 0x0001x\n", "bad capability token '0x0001x'"},
        {"cap-dup", "requires_capabilities = 0x0001, 1\n", "duplicate capability id 0x0001"},
        {"cap-empty", "requires_capabilities =\n", "empty capability list"},
        {"cap-many", "requires_capabilities = 1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17\n",
         "too many capability entries (max 16)"},
    };
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        mod(bad[i].id, bad[i].cap, "rm.notify('cap-bad', 'init')\n");
        const char *ids[] = {bad[i].id};
        g_notify_count = 0;
        start(ids, 1);
        printf("[%s] loaded=%d failed=%d err=%s\n", bad[i].id, runtime_mods_loaded_count(), runtime_mods_failed_count(),
               runtime_mods_last_init_error());
        CHECK(runtime_mods_loaded_count() == 0 && runtime_mods_failed_count() == 1);
        CHECK(g_notify_count == 0);
        CHECK(strstr(runtime_mods_last_init_error(), bad[i].needle) != NULL);
        stop();
    }
}

static void test_compat_report_schema2(void) {
    printf("\n== compatibility report schema 2: host/modules/hook_order/identity/resources/batches/ABI ==\n");
    set_env("MHGU_RM_HOOK_STATS", "0");
    // A) Lua fixtures: live claims/instance/guest block/shutdown stage hook/hook; required+optional
    //    capabilities; failed manifest-capability load; failed init rollback; numeric content-claim conflict.
    mod("r2-claims", "",
        "assert(rm.content_claim('item', 0x7001))\n"
        "assert(rm.content_claim('custom', 23))\n"
        "assert(rm.instance_create('custom', 23, 0))\n"
        "assert(rm.guest_alloc(64))\n"
        "assert(rm.on_stage('shutdown', function() end))\n"
        "assert(rm.hook('game.hit', rm.AFTER, 5, function() end))\n");
    mod("r2-cap", "requires_capabilities = 0x0001@1, 0x0002\noptional_capabilities = 0x0003, 0x0006\n", "");
    mod("r2-cap-fail", "requires_capabilities = 0x0003, 0x0001@2\noptional_capabilities = 0x0004\n",
        "rm.notify('r2-cap-fail', 'init')\n");
    mod("r2-fail", "",
        "assert(rm.content_claim('custom', 99))\n"
        "assert(rm.hook('game.hit', rm.BEFORE, 0, function() end))\n"
        "error('PRIVATE-R2')\n");
    mod("r2-claim-a", "", "assert(rm.content_claim('item', 0x7010))\n");
    mod("r2-claim-b", "", "assert(rm.content_claim('item', 0x7010))\n");
    {
        const char *ids[] = {"r2-claims", "r2-cap", "r2-cap-fail", "r2-fail", "r2-claim-a", "r2-claim-b"};
        g_notify_count = 0;
        start(ids, 6);
        CHECK(runtime_mods_loaded_count() == 3 && runtime_mods_failed_count() == 3);
        CHECK(g_notify_count == 0);  // r2-cap-fail never instantiated; failed mods wrote no notify
        save_report();
        // host: capabilities mirror capability_query; 0x0006 is never hardcoded (pre-U28a 0/0, after U28a 1/1).
        char host_expected[1024];
        expected_host_json(host_expected, sizeof host_expected);
        CHECK(strstr(report_json, host_expected) != NULL);
        uint32_t s3 = 0, v3 = 0, f3 = 0, s6 = 0, v6 = 0, f6 = 0;
        CHECK(rm_host_capability_query(0x0003u, &s3, &v3, &f3) == 0);
        CHECK(rm_host_capability_query(0x0006u, &s6, &v6, &f6) == 0);
        int cap3_ok = s3 == 1 && v3 >= 1, cap6_ok = s6 == 1 && v6 >= 1;
        printf("0x0006 content32.catalog: supported=%u version=%u flags=%u (report follows capability_query; U28a changes both)\n",
               s6, v6, f6);
        char miss[128] = "";
        if (!cap3_ok) strncat(miss, "{\"id\":3,\"min\":1}", sizeof miss - strlen(miss) - 1);
        if (!cap6_ok) {
            if (*miss) strncat(miss, ",", sizeof miss - strlen(miss) - 1);
            strncat(miss, "{\"id\":6,\"min\":1}", sizeof miss - strlen(miss) - 1);
        }
        char expect_cap[1024];
        snprintf(expect_cap, sizeof expect_cap,
                 "\"id\":\"r2-cap\",\"version\":\"1.0.0\",\"kind\":\"lua\",\"state\":\"loaded\",\"batch\":\"none\",\"order\":2,"
                 "\"hooks_disabled\":false,\"declared_abi\":null,\"actual_abi\":null,"
                 "\"capabilities\":{\"required\":[{\"id\":1,\"min\":1},{\"id\":2,\"min\":1}],"
                 "\"optional\":[{\"id\":3,\"min\":1},{\"id\":6,\"min\":1}],\"missing\":[%s]},"
                 "\"registration\":{\"batch\":\"none\",\"accepted\":0,\"rejected\":0,\"rc\":0},\"identity\":{\"claims\":0}}",
                 miss);
        CHECK(strstr(report_json, expect_cap) != NULL);
        CHECK(strstr(report_json, "\"id\":\"r2-claims\",\"version\":\"1.0.0\",\"kind\":\"lua\",\"state\":\"loaded\",\"batch\":\"none\",\"order\":1,\"hooks_disabled\":false,\"declared_abi\":null,\"actual_abi\":null,\"capabilities\":{\"required\":[],\"optional\":[],\"missing\":[]},\"registration\":{\"batch\":\"none\",\"accepted\":0,\"rejected\":0,\"rc\":0},\"identity\":{\"claims\":2}}") != NULL);
        // Failed manifest-capability module: declarations retained; missing = required then optional.
        CHECK(strstr(report_json, "\"id\":\"r2-cap-fail\",\"version\":\"1.0.0\",\"kind\":\"lua\",\"state\":\"failed\",\"batch\":\"none\",\"declared_abi\":null,\"actual_abi\":null,\"capabilities\":{\"required\":[{\"id\":3,\"min\":1},{\"id\":1,\"min\":2}],\"optional\":[{\"id\":4,\"min\":1}],\"missing\":[{\"id\":3,\"min\":1},{\"id\":1,\"min\":2}]},\"registration\":{\"batch\":\"none\",\"accepted\":0,\"rejected\":0,\"rc\":0},\"reason\":\"missing_capabilities\",\"identity\":{\"claims\":0}}") != NULL);
        // Failed init mods: rolled-back claim/hook absent, safe reason code only (no free-form text).
        CHECK(strstr(report_json, "\"id\":\"r2-fail\",\"version\":\"1.0.0\",\"kind\":\"lua\",\"state\":\"failed\",\"batch\":\"none\",\"declared_abi\":null,\"actual_abi\":null,\"capabilities\":{\"required\":[],\"optional\":[],\"missing\":[]},\"registration\":{\"batch\":\"none\",\"accepted\":0,\"rejected\":0,\"rc\":0},\"reason\":\"load_failed\",\"identity\":{\"claims\":0}}") != NULL);
        CHECK(!strstr(report_json, "\"owner\":\"r2-fail\""));
        // r2-claim-b only appears as the acting owner of the schema-1 conflict row (not as a live claim/hook).
        {
            const char *cb = strstr(report_json, "\"owner\":\"r2-claim-b\"");
            CHECK(cb && !strstr(cb + 1, "\"owner\":\"r2-claim-b\""));
        }
        CHECK(!strstr(report_json, "\"id\":99") && !strstr(report_json, "PRIVATE-R2"));
        // identity.entries: only live claims, sorted by kind then id, no fabricated keys/mapping.
        CHECK(strstr(report_json, "\"identity\":{\"mapping_version\":0,\"digest\":\"" EMPTY_MAP_DIGEST "\",\"implemented\":true,\n\"entries\":[\n{\"owner\":\"r2-claims\",\"kind\":\"custom\",\"id\":23,\"key\":null,\"status\":\"unkeyed\"},\n{\"owner\":\"r2-claims\",\"kind\":\"item\",\"id\":28673,\"key\":null,\"status\":\"unkeyed\"},\n{\"owner\":\"r2-claim-a\",\"kind\":\"item\",\"id\":28688,\"key\":null,\"status\":\"unkeyed\"}],\n\"conflicts\":[\n{\"class\":\"numeric\",\"kind\":\"item\",\"id\":28688,\"owners\":[\"r2-claim-a\",\"r2-claim-b\"]}],\n\"unresolved\":[]}") != NULL);
        // Schema-1 conflicts row for the same content-claim conflict is preserved.
        CHECK(strstr(report_json, "\"kind\":\"content_claim\",\"earlier\":\"r2-claim-a\",\"owner\":\"r2-claim-b\",\"type\":\"item\",\"id\":28688}") != NULL);
        // hook_order: only r2-claims' live hook; the rolled-back r2-fail hook is absent.
        const char *hs = strstr(report_json, "\"hook_order\":[");
        const char *he = hs ? strstr(hs, "],\n\"identity\"") : NULL;
        CHECK(hs && he);
        CHECK(hs && he && contains_range(hs, he, "\"owner\":\"r2-claims\",\"target\":{\"region\":\"main\",\"offset\":\"0x170968\"},\"kind\":\"hook\",\"priority\":5,\"phase\":\"after\",\"size\":4}"));
        CHECK(hs && he && !contains_range(hs, he, "\"owner\":\"r2-fail\""));
        // resources: claims=3, instances=1, one active shutdown stage hook, one guest arena span, no pending batch.
        CHECK(strstr(report_json, "\"resources\":{\"effects_owners\":[],\"guest_blocks\":1,\"ldn_sockets\":[],\"claims\":3,\"instances\":1,\"stage_hooks\":1,\"content_batches\":0}") != NULL);
        // Deterministic output: exporting the same unchanged state again yields identical bytes.
        memcpy(report_json2, report_json, strlen(report_json) + 1);
        save_report();
        CHECK(!strcmp(report_json, report_json2));
        stop();
    }

    // B) Native fixture: declared vs actual ABI, capability list, and pending/registered/rejected/unavailable batches.
    v18_fixture("v18-content", "native_abi_min = 17\nnative_abi_max = 18\noptional_capabilities = 0x0004\n");
    {
        const char *ids[] = {"v18"};
        g_notify_count = 0;
        start(ids, 1);
        CHECK(runtime_mods_loaded_count() == 1 && runtime_mods_content_pending() && rm_host_stage() == RM_STAGE_SETUP);
        save_report();
        CHECK(strstr(report_json, "\"id\":\"v18\",\"version\":\"1.0.0\",\"kind\":\"native\",\"state\":\"loaded\",\"batch\":\"pending\",\"order\":1,\"hooks_disabled\":false,\"native_abi\":18,\"declared_abi\":{\"min\":17,\"max\":18},\"actual_abi\":18,\"capabilities\":{\"required\":[],\"optional\":[{\"id\":4,\"min\":1}],\"missing\":[]},\"registration\":{\"batch\":\"pending\",\"accepted\":0,\"rejected\":0,\"rc\":0},\"identity\":{\"claims\":0}}") != NULL);
        // SETUP + pending batch: setup fired, ready + shutdown stage hooks still active (2), one pending batch.
        CHECK(strstr(report_json, "\"resources\":{\"effects_owners\":[],\"guest_blocks\":0,\"ldn_sockets\":[],\"claims\":0,\"instances\":0,\"stage_hooks\":2,\"content_batches\":1}") != NULL);
        runtime_mods_content_drain(NULL, v18_accept_batch);
        save_report();
        CHECK(rm_host_stage() == RM_STAGE_READY && !runtime_mods_content_pending());
        CHECK(strstr(report_json, "\"id\":\"v18\",\"version\":\"1.0.0\",\"kind\":\"native\",\"state\":\"loaded\",\"batch\":\"registered\",\"order\":1,\"hooks_disabled\":false,\"native_abi\":18,\"accepted_batches\":1,\"batch_rc\":0,\"notes_incomplete\":false,\"content\":[],\"declared_abi\":{\"min\":17,\"max\":18},\"actual_abi\":18,\"capabilities\":{\"required\":[],\"optional\":[{\"id\":4,\"min\":1}],\"missing\":[]},\"registration\":{\"batch\":\"registered\",\"accepted\":1,\"rejected\":0,\"rc\":0},\"identity\":{\"claims\":0}}") != NULL);
        CHECK(strstr(report_json, "\"resources\":{\"effects_owners\":[],\"guest_blocks\":0,\"ldn_sockets\":[],\"claims\":0,\"instances\":0,\"stage_hooks\":1,\"content_batches\":0}") != NULL);
        stop();
    }
    v18_fixture("v18-content", "native_abi_min = 18\n");
    {
        const char *ids[] = {"v18"};
        start(ids, 1);
        CHECK(runtime_mods_content_pending());
        runtime_mods_content_drain(NULL, v18_reject_batch);
        save_report();
        CHECK(strstr(report_json, "\"id\":\"v18\",\"version\":\"1.0.0\",\"kind\":\"native\",\"state\":\"loaded\",\"batch\":\"rejected\",\"order\":1,\"hooks_disabled\":false,\"native_abi\":18,\"accepted_batches\":0,\"batch_rc\":1,\"notes_incomplete\":false,\"content\":[],\"declared_abi\":{\"min\":18,\"max\":18},\"actual_abi\":18,\"capabilities\":{\"required\":[],\"optional\":[],\"missing\":[]},\"registration\":{\"batch\":\"rejected\",\"accepted\":0,\"rejected\":1,\"rc\":1},\"reason\":\"content_rejected\",\"identity\":{\"claims\":0}}") != NULL);
        stop();
    }
    v18_fixture("v18-content", "");
    {
        const char *ids[] = {"v18"};
        start(ids, 1);
        runtime_mods_content_drain(NULL, NULL);
        save_report();
        CHECK(strstr(report_json, "\"id\":\"v18\",\"version\":\"1.0.0\",\"kind\":\"native\",\"state\":\"loaded\",\"batch\":\"unavailable\",\"order\":1,\"hooks_disabled\":false,\"native_abi\":18,\"accepted_batches\":0,\"batch_rc\":4294967295,\"notes_incomplete\":false,\"content\":[],\"declared_abi\":null,\"actual_abi\":18,\"capabilities\":{\"required\":[],\"optional\":[],\"missing\":[]},\"registration\":{\"batch\":\"unavailable\",\"accepted\":0,\"rejected\":0,\"rc\":4294967295},\"reason\":\"content_unavailable\",\"identity\":{\"claims\":0}}") != NULL);
        stop();
    }
    v18_fixture("v18", "native_abi_min = 17\nnative_abi_max = 18\nrequires_capabilities = 0x0001\noptional_capabilities = 0x0004\n");
    {
        const char *ids[] = {"v18"};
        start(ids, 1);
        save_report();
        CHECK(strstr(report_json, "\"id\":\"v18\",\"version\":\"1.0.0\",\"kind\":\"native\",\"state\":\"loaded\",\"batch\":\"none\",\"order\":1,\"hooks_disabled\":false,\"native_abi\":18,\"declared_abi\":{\"min\":17,\"max\":18},\"actual_abi\":18,\"capabilities\":{\"required\":[{\"id\":1,\"min\":1}],\"optional\":[{\"id\":4,\"min\":1}],\"missing\":[]},\"registration\":{\"batch\":\"none\",\"accepted\":0,\"rejected\":0,\"rc\":0},\"identity\":{\"claims\":0}}") != NULL);
        stop();
    }
    // Failed native init after registering host state: claim/hooks rolled back; declared ABI kept, actual_abi null.
    v18_fixture("v18-fail", "native_abi_min = 18\nnative_abi_max = 18\n");
    {
        const char *ids[] = {"v18"};
        start(ids, 1);
        save_report();
        CHECK(strstr(report_json, "\"id\":\"v18\",\"version\":\"1.0.0\",\"kind\":\"native\",\"state\":\"failed\",\"batch\":\"none\",\"declared_abi\":{\"min\":18,\"max\":18},\"actual_abi\":null,\"capabilities\":{\"required\":[],\"optional\":[],\"missing\":[]},\"registration\":{\"batch\":\"none\",\"accepted\":0,\"rejected\":0,\"rc\":0},\"reason\":\"load_failed\",\"identity\":{\"claims\":0}}") != NULL);
        CHECK(strstr(report_json, "\"identity\":{\"mapping_version\":0,\"digest\":\"" EMPTY_MAP_DIGEST "\",\"implemented\":true,\n\"entries\":[],\n\"conflicts\":[],\n\"unresolved\":[]}") != NULL);
        CHECK(strstr(report_json, "\"resources\":{\"effects_owners\":[],\"guest_blocks\":0,\"ldn_sockets\":[],\"claims\":0,\"instances\":0,\"stage_hooks\":0,\"content_batches\":0}") != NULL);
        stop();
    }
}


// ---- B4-min handshake report wiring (slice 1): bound host -> compatibility.json.handshake ---------------------

typedef struct HsReportFake {
    uint64_t now_ms;
    bool net_up;
    uint32_t own_ip;
    uint32_t mapping_version;
    uint8_t mapping_digest[16];
    bool mapping_available;
    uint8_t lag_comp;
    int sent;
} HsReportFake;

static bool hr_net_up(void *ctx) { return ((HsReportFake *)ctx)->net_up; }
static uint32_t hr_own_ip(void *ctx) { return ((HsReportFake *)ctx)->own_ip; }
static uint64_t hr_now_ms(void *ctx) { return ((HsReportFake *)ctx)->now_ms; }
static bool hr_send(void *ctx, const uint8_t *frame, size_t len) {
    (void)frame;
    (void)len;
    ((HsReportFake *)ctx)->sent++;
    return true;
}
static void hr_identity(void *ctx, uint32_t *out_version, uint8_t out_digest[16], bool *out_available) {
    HsReportFake *f = (HsReportFake *)ctx;
    *out_version = f->mapping_version;
    memcpy(out_digest, f->mapping_digest, 16);
    *out_available = f->mapping_available;
}
static uint8_t hr_lag_comp(void *ctx) { return ((HsReportFake *)ctx)->lag_comp; }
static const RmHsHostOps HR_OPS = {hr_net_up,   hr_own_ip, hr_now_ms, hr_send, NULL, hr_identity,
                                   hr_lag_comp, NULL,      NULL,      NULL,    NULL};

static void test_compat_report_handshake(void) {
    printf("\n== compatibility report: handshake object via host report binding (B4-min slice 1) ==\n");
    const char *ids[] = {"report-good"};
    HsReportFake f;
    RmHsHost h;
    RmHsHostConfig cfg;
    RmHsHello peer;
    uint8_t frame[RMHS_MAX_FRAME];
    char obj[1024], want[1200];
    uint32_t iv = 99;
    uint8_t idg[16];
    bool iav = true;
    static const uint8_t empty_digest[16] = {0x4f, 0x53, 0xcd, 0xa1, 0x8c, 0x2b, 0xaa, 0x0c,
                                            0x03, 0x54, 0xbb, 0x5f, 0x9a, 0x3e, 0xcb, 0xe5};
    int fn;

    /* Identity snapshot helper: unavailable before init, available empty mapping after init, unavailable after stop. */
    rm_hs_host_report_bind(NULL, NULL, NULL, NULL);
    runtime_mods_identity_snapshot(&iv, idg, &iav);
    CHECK(!iav && iv == 0);
    for (int i = 0; i < 16; i++) CHECK(idg[i] == 0);

    set_env("MHGU_RM_HOOK_STATS", "0");
    start(ids, 1);
    runtime_mods_identity_snapshot(&iv, idg, &iav);
    CHECK(iav && iv == 0);
    for (int i = 0; i < 16; i++) CHECK(idg[i] == empty_digest[i]);

    /* Unbound (headless/unit default): report keeps handshake:null. */
    save_report();
    CHECK(strstr(report_json, "\"formats\":{\"content\":1,\"wid\":2},\n\"handshake\":null\n}") != NULL);
    CHECK(json_valid(report_json));

    /* Initialised + enabled host with one fresh peer: exact deterministic object in the report. */
    memset(&f, 0, sizeof f);
    f.now_ms = 1000;
    f.net_up = true;
    f.own_ip = 0x0A0000F1u;
    f.mapping_version = 7;
    for (int i = 0; i < 16; i++) f.mapping_digest[i] = (uint8_t)i;
    f.mapping_available = true;
    f.lag_comp = RMHS_LAG_ON;
    memset(&cfg, 0, sizeof cfg);
    cfg.env_value = "1";
    cfg.instance = 0x1111111111111111ULL;
    cfg.abi_actual = RM_HS_HOST_ABI_ACTUAL;
    cfg.abi_min = RM_HS_HOST_ABI_MIN;
    cfg.abi_max = RM_HS_HOST_ABI_MAX;
    cfg.content_fmt = RM_HS_HOST_CONTENT_FMT;
    cfg.wid_ver = RM_HS_HOST_WID_VER;
    cfg.save_ver = RM_HS_HOST_SAVE_VER;
    cfg.icon_bits = RM_HS_HOST_ICON_BITS;
    CHECK(rm_hs_host_init(&h, &HR_OPS, &f, &cfg) == 0);
    rm_hs_host_tick(&h);
    CHECK(f.sent == 1);
    memset(&peer, 0, sizeof peer);
    peer.instance = 0x2222222222222222ULL;
    peer.ip = 0x0A0000F2u;
    peer.mapping_version = 7;
    for (int i = 0; i < 16; i++) peer.mapping_digest[i] = (uint8_t)(0x10 + i);
    peer.abi_actual = 18;
    peer.abi_min = 13;
    peer.abi_max = 18;
    peer.content_fmt = 1;
    peer.wid_ver = 2;
    peer.save_ver = 3;
    peer.icon_bits = 8;
    peer.supports_v2 = false;
    peer.lag_comp = RMHS_LAG_ON;
    fn = rm_hs_encode_hello(frame, sizeof frame, &peer);
    CHECK(fn > 0);
    rm_hs_host_receive(&h, peer.ip, frame, (size_t)fn);
    f.now_ms = 1500; /* peer age 500 at export time */
    rm_hs_host_report_bind(&h, NULL, NULL, NULL);
    save_report();
    CHECK(json_valid(report_json));
    snprintf(obj, sizeof obj,
             "{\"enabled\":true,\"protocol\":1,\"instance\":\"0x1111111111111111\",\"peers\":["
             "{\"ip\":\"10.0.0.242\",\"instance\":\"0x2222222222222222\",\"mapping_version\":7,"
             "\"mapping_digest\":\"101112131415161718191a1b1c1d1e1f\",\"abi_actual\":18,\"abi_min\":13,"
             "\"abi_max\":18,\"formats\":{\"content\":1,\"wid\":2,\"save\":3,\"icon\":8},"
             "\"lag_comp\":\"on\",\"age_ms\":500}],"
             "\"stats\":{\"hello_tx\":1,\"hello_rx\":1,\"drops\":0,\"malformed\":0}}");
    snprintf(want, sizeof want, ",\n\"formats\":{\"content\":1,\"wid\":2},\n\"handshake\":%s\n}", obj);
    CHECK(strstr(report_json, want) != NULL);
    CHECK(strstr(report_json, "\"schema\":2") != NULL);
    CHECK(strstr(report_json, "\"handshake\":null") == NULL);
    /* Repeat export with unchanged state is byte-identical. */
    memcpy(report_json2, report_json, strlen(report_json) + 1);
    save_report();
    CHECK(!strcmp(report_json, report_json2));

    /* Unbinding restores handshake:null (headless/unit report path unchanged). */
    rm_hs_host_report_bind(NULL, NULL, NULL, NULL);
    save_report();
    CHECK(strstr(report_json, "\"formats\":{\"content\":1,\"wid\":2},\n\"handshake\":null\n}") != NULL);
    CHECK(json_valid(report_json));
    rm_hs_host_shutdown(&h);

    /* Disabled switch (MHGU_RM_HANDSHAKE=0 model): enabled:false + empty peers, still a handshake object. */
    memset(&f, 0, sizeof f);
    f.net_up = true;
    f.own_ip = 0x0A0000F1u;
    f.mapping_available = true;
    cfg.env_value = "0";
    cfg.instance = 0x000000000000002aULL;
    CHECK(rm_hs_host_init(&h, &HR_OPS, &f, &cfg) == 0);
    rm_hs_host_tick(&h);
    CHECK(f.sent == 0);
    rm_hs_host_report_bind(&h, NULL, NULL, NULL);
    save_report();
    CHECK(json_valid(report_json));
    snprintf(obj, sizeof obj,
             "{\"enabled\":false,\"protocol\":1,\"instance\":\"0x000000000000002a\",\"peers\":[],"
             "\"stats\":{\"hello_tx\":0,\"hello_rx\":0,\"drops\":0,\"malformed\":0}}");
    snprintf(want, sizeof want, ",\n\"formats\":{\"content\":1,\"wid\":2},\n\"handshake\":%s\n}", obj);
    CHECK(strstr(report_json, want) != NULL);
    rm_hs_host_report_bind(NULL, NULL, NULL, NULL);
    rm_hs_host_shutdown(&h);
    stop();
    runtime_mods_identity_snapshot(&iv, idg, &iav);
    CHECK(!iav && iv == 0);
    for (int i = 0; i < 16; i++) CHECK(idg[i] == 0);
}

static void test_native_scene_rim(RmSceneFrame *f) {
    RmSceneVertexV1 v[3] = {0};
    uint16_t indices[] = {0, 1, 2};
    const uint32_t flags = RM_SCENE_ADDITIVE_V1 | RM_SCENE_INDEXED_V1 | RM_SCENE_RIM_V1;
    RmSceneRimV1 r = {{{sizeof r, RM_SCENE_VERSION_V1, flags, 3, v}, 0, 3, indices}, 2, .75f, {.8f, .45f}};
    RmSceneBatchV1 *b = &r.mesh.batch;
    b->size--;
    CHECK(rm_scene_append(f, 0, b) < 0);
    b->size++;
    const uint32_t bad[] = {RM_SCENE_ADDITIVE_V1, RM_SCENE_INDEXED_V1, RM_SCENE_TEXTURED_V1,
                            RM_SCENE_RADIAL_V1, RM_SCENE_DEPTH_FADE_V1, RM_SCENE_SOFT_EDGE_V1,
                            RM_SCENE_CENTER_DEPTH_V1};
    for (unsigned i = 0; i < sizeof bad / sizeof *bad; i++) {
        b->flags = flags ^ bad[i];
        CHECK(rm_scene_append(f, 0, b) < 0);
    }
    b->flags = flags;
    r.power = NAN; CHECK(rm_scene_append(f, 0, b) < 0);
    r.power = 129; CHECK(rm_scene_append(f, 0, b) < 0);
    r.power = 2;
    r.gain = INFINITY; CHECK(rm_scene_append(f, 0, b) < 0);
    r.gain = 0; CHECK(rm_scene_append(f, 0, b) < 0);
    r.gain = .75f;
    r.inv_projection[1] = -.1f; CHECK(rm_scene_append(f, 0, b) < 0);
    r.inv_projection[1] = .45f;
    v[1].uv[0] = -1.01f; CHECK(rm_scene_append(f, 0, b) < 0);
    v[1].uv[0] = -1;
    indices[2] = 3; CHECK(rm_scene_append(f, 0, b) < 0);
    CHECK(!f->count && !f->used && !f->images);
    indices[2] = 2;
    CHECK(!rm_scene_append(f, 0, b));
    v[1].uv[0] = 0;
    r.gain = r.power = r.inv_projection[1] = 0;
    CHECK(f->count == 1 && f->used == 3 && !f->draws[0].atlas && f->vertices[1].uv[0] == -1);
    CHECK(f->draws[0].power == 2 && f->draws[0].gain == .75f && f->draws[0].inv_projection[1] == .45f);
    CHECK(rm_scene_can_filter(f) && rm_scene_can_continue(f));
    b->flags = RM_SCENE_ADDITIVE_V1;
    CHECK(!rm_scene_append(f, 1, b));
    CHECK(!rm_scene_can_filter(f) && !rm_scene_can_continue(f));
    CHECK(!f->draws[1].power && !f->draws[1].gain);
    f->count = f->used = 0;
}

static void test_native_scene(void) {
    SceneFilterPasses history = {0};
    ScenePass *world = scene_filter_begin(&history, 1, 10, 20);
    for (int i = 0; i < 13; ++i) scene_pass_draw(world, 7, true, false);
    CHECK(!scene_filter_ready(world, false, true));  // only 13 opaque writes
    ScenePass *other = scene_filter_begin(&history, 1, 11, 20);
    scene_pass_draw(other, 7, true, false);
    CHECK(scene_filter_begin(&history, 1, 10, 20) == world);
    for (int i = 0; i < 3; ++i) scene_pass_draw(world, 7, true, false);
    CHECK(!scene_filter_ready(world, false, false));  // mask target using the same depth
    CHECK(!scene_filter_ready(world, true, true));    // attachment feedback
    CHECK(scene_filter_ready(world, false, true));    // Hub without translucent draws
    CHECK(scene_filter_boundary(world, 7, false, true));
    CHECK(!scene_filter_boundary(world, 4, false, true));
    CHECK(!scene_filter_boundary(world, 7, true, true));
    CHECK(!scene_filter_boundary(world, 7, false, false));
    CHECK(!scene_filter_boundary(other, 7, false, true));
    world->closed = true;
    CHECK(!scene_filter_boundary(scene_filter_begin(&history, 1, 10, 20), 7, false, true));
    world->closed = false;
    CHECK(!scene_pass_ready(world));                  // geometry queue uses its existing rule
    scene_pass_draw(world, 7, false, true);
    CHECK(scene_filter_ready(world, false, false));
    CHECK(scene_pass_ready(world) && !scene_pass_ready(other));
    scene_filter_clear(&history, 11, 0);
    CHECK(scene_pass_ready(world) && !other->writes);
    world->closed = true;
    scene_filter_clear(&history, 0, 20);
    CHECK(!world->closed);
    CHECK(!scene_pass_ready(world) && !world->writes);
    CHECK(!scene_filter_ready(world, false, true));
    scene_pass_draw(world, 7, true, false);
    CHECK(!scene_filter_begin(&history, 2, 10, 20)->writes);
    ScenePass pass = {0};
    scene_pass_begin(&pass, 1, 10, 20, true);
    for (int i = 0; i < 37; i++) scene_pass_draw(&pass, 4, true, false);  // mask
    scene_pass_draw(&pass, 7, false, true);
    CHECK(!scene_pass_ready(&pass));
    scene_pass_begin(&pass, 1, 11, 20, true);
    for (int i = 0; i < 16; i++) scene_pass_draw(&pass, 7, true, false);
    CHECK(!scene_pass_ready(&pass));
    scene_pass_begin(&pass, 1, 11, 20, true);  // same scene continues
    scene_pass_draw(&pass, 15, false, true);
    CHECK(scene_pass_ready(&pass));
    scene_pass_clear(&pass);
    scene_pass_draw(&pass, 15, false, true);
    CHECK(!scene_pass_ready(&pass));
    for (int i = 0; i < 16; i++) scene_pass_draw(&pass, 7, true, false);
    scene_pass_begin(&pass, 1, 11, 21, true);  // unrelated depth
    CHECK(!pass.writes);
    scene_pass_draw(&pass, 7, true, false);
    scene_pass_begin(&pass, 2, 11, 21, true);
    CHECK(!pass.writes);
    scene_pass_begin(&pass, 2, 11, 21, false);  // HUD / menu
    CHECK(!pass.color && !scene_pass_ready(&pass));

    static RmSceneFrame scratch;
    test_native_scene_rim(&scratch);
    static RmSceneVertexV1 v[RM_SCENE_MAX_VERTICES_V1];
    RmSceneBatchV1 b = {sizeof b, RM_SCENE_VERSION_V1, RM_SCENE_RADIAL_V1, 3, v};
    b.version++; CHECK(rm_scene_append(&scratch, 0, &b) < 0); b.version--;
    b.size--; CHECK(rm_scene_append(&scratch, 0, &b) < 0); b.size++;
    b.flags |= 256; CHECK(rm_scene_append(&scratch, 0, &b) < 0); b.flags &= ~256u;
    static uint16_t idx[RM_SCENE_MAX_INDICES_V1] = {0, 1, 2, 2, 3, 0};
    RmSceneIndexedV1 mesh = {b, .002f, 6, idx};
    mesh.batch.flags |= RM_SCENE_INDEXED_V1;
    CHECK(rm_scene_append(&scratch, 0, &mesh.batch) < 0); // missing extension
    mesh.batch.size = sizeof mesh;
    CHECK(rm_scene_append(&scratch, 0, &mesh.batch) < 0); // index 3 out of range
    mesh.batch.count = 4;
    mesh.indices = NULL; CHECK(rm_scene_append(&scratch, 0, &mesh.batch) < 0); mesh.indices = idx;
    mesh.index_count = 0; CHECK(rm_scene_append(&scratch, 0, &mesh.batch) < 0);
    mesh.index_count = 5; CHECK(rm_scene_append(&scratch, 0, &mesh.batch) < 0);
    mesh.index_count = RM_SCENE_MAX_INDICES_V1 + 3; CHECK(rm_scene_append(&scratch, 0, &mesh.batch) < 0);
    mesh.index_count = 6;
    v[3].uv[0] = NAN; CHECK(rm_scene_append(&scratch, 0, &mesh.batch) < 0); v[3].uv[0] = 0;
    mesh.batch.count = 5;
    v[4].clip[0] = NAN; CHECK(rm_scene_append(&scratch, 0, &mesh.batch) < 0); v[4].clip[0] = 0;
    mesh.batch.count = 4;
    CHECK(!scratch.count && !scratch.used);
    v[2].rgba = 42;
    CHECK(!rm_scene_append(&scratch, 0, &mesh.batch));
    v[2].rgba = 0;
    idx[3] = 0;
    CHECK(scratch.used == 6 && scratch.count == 1 && scratch.draws[0].count == 6);
    CHECK(scratch.draws[0].flags == b.flags && scratch.draws[0].depth_span == 0);
    CHECK(scratch.vertices[2].rgba == 42 && scratch.vertices[3].rgba == 42);
    idx[3] = 2;
    b.count = RM_SCENE_MAX_VERTICES_V1 - 3;
    CHECK(rm_scene_append(&scratch, 0, &b) < 0); // shared source budget
    b.count = 3;
    scratch.count = scratch.used = 0;
    mesh.batch.flags |= RM_SCENE_ADDITIVE_V1 | RM_SCENE_DEPTH_FADE_V1;
    mesh.index_count = RM_SCENE_MAX_INDICES_V1;
    CHECK(!rm_scene_append(&scratch, 0, &mesh.batch));
    CHECK(scratch.draws[0].depth_span == mesh.depth_span && rm_scene_can_continue(&scratch));
    CHECK(rm_scene_append(&scratch, 0, &b) < 0); // per-owner expansion limit
    b.count = RM_SCENE_MAX_VERTICES_V1;
    CHECK(!rm_scene_append(&scratch, 1, &b) && scratch.used == RM_SCENE_VERTICES);
    b.count = 3;
    CHECK(rm_scene_append(&scratch, 2, &b) < 0);
    scratch.count = scratch.used = 0;
    RmSceneDepthFadeV1 fade = {b, .0025f};
    fade.batch.flags |= RM_SCENE_ADDITIVE_V1 | RM_SCENE_DEPTH_FADE_V1;
    CHECK(rm_scene_append(&scratch, 0, &fade.batch) < 0);  // no tail
    fade.batch.size = sizeof fade;
    fade.batch.flags &= ~RM_SCENE_ADDITIVE_V1;
    CHECK(rm_scene_append(&scratch, 0, &fade.batch) < 0);  // source-over
    fade.batch.flags |= RM_SCENE_ADDITIVE_V1;
    const float invalid_spans[] = {0, -.1f, 1.01f, NAN, INFINITY};
    for (unsigned i = 0; i < sizeof invalid_spans / sizeof *invalid_spans; i++) {
        fade.depth_span = invalid_spans[i];
        CHECK(rm_scene_append(&scratch, 0, &fade.batch) < 0);
    }
    CHECK(!scratch.used && !scratch.count && !rm_scene_can_continue(&scratch));
    fade.depth_span = .0025f;
    CHECK(!rm_scene_append(&scratch, 0, &fade.batch));
    fade.depth_span = 0;
    CHECK(scratch.used == 3 && scratch.count == 1 && scratch.draws[0].depth_span == .0025f);
    CHECK(rm_scene_can_continue(&scratch));
    CHECK(!rm_scene_append(&scratch, 0, &b) && scratch.draws[1].depth_span == 0);
    CHECK(!rm_scene_can_continue(&scratch));  // preserve the timing of a mixed frame
    scratch.count = scratch.used = 0;
    uint8_t texel[4] = {42, 3, 2, 1};
    RmSceneAtlasV1 a = {sizeof a, RM_SCENE_VERSION_V1, 1, 1, sizeof texel, texel};
    CHECK(rm_scene_register(&scratch, 0, NULL) < 0);
    a.size--; CHECK(rm_scene_register(&scratch, 0, &a) < 0); a.size++;
    a.version++; CHECK(rm_scene_register(&scratch, 0, &a) < 0); a.version--;
    a.bytes--; CHECK(rm_scene_register(&scratch, 0, &a) < 0); a.bytes++;
    a.rgba = NULL; CHECK(rm_scene_register(&scratch, 0, &a) < 0); a.rgba = texel;
    a.width = UINT32_MAX; CHECK(rm_scene_register(&scratch, 0, &a) < 0); a.width = 1;
    a.height = 0; CHECK(rm_scene_register(&scratch, 0, &a) < 0); a.height = 1;
    scratch.pixels = RM_SCENE_PIXEL_LIMIT;
    CHECK(rm_scene_register(&scratch, 0, &a) < 0);
    scratch.pixels = 0;
    for (int i = 0; i < RM_SCENE_ATLASES; i++) CHECK(!rm_scene_register(&scratch, i, &a));
    CHECK(rm_scene_register(&scratch, RM_SCENE_ATLASES, &a) < 0);
    b.flags = RM_SCENE_TEXTURED_V1 | RM_SCENE_RADIAL_V1;
    CHECK(rm_scene_append(&scratch, 0, &b) < 0);
    b.flags = RM_SCENE_TEXTURED_V1;
    CHECK(rm_scene_append(&scratch, RM_SCENE_ATLASES, &b) < 0);
    CHECK(!rm_scene_append(&scratch, 1, &b) && scratch.draws[0].atlas == 2);
    CHECK(!rm_scene_append(&scratch, 0, &b) && scratch.draws[1].atlas == 1);
    fade.batch.flags = RM_SCENE_ADDITIVE_V1 | RM_SCENE_TEXTURED_V1 | RM_SCENE_DEPTH_FADE_V1;
    fade.depth_span = 1;
    CHECK(!rm_scene_append(&scratch, 1, &fade.batch));
    CHECK(scratch.draws[2].atlas == 2 && scratch.draws[2].depth_span == 1 && scratch.used == 9);
    CHECK(!rm_scene_can_continue(&scratch));
    scratch.used = scratch.count = 0;
    CHECK(!rm_scene_append(&scratch, 1, &fade.batch));
    CHECK(!rm_scene_append(&scratch, 0, &fade.batch));
    CHECK(rm_scene_can_continue(&scratch));
    CHECK(!rm_scene_can_filter(&scratch));
    fade.batch.flags |= RM_SCENE_SOFT_EDGE_V1;
    CHECK(!rm_scene_append(&scratch, 1, &fade.batch));
    CHECK(!rm_scene_can_filter(&scratch)); // mixed soft and ordinary depth fades
    scratch.count = scratch.used = 0;
    CHECK(!rm_scene_can_filter(&scratch));
    const uint32_t required[] = {RM_SCENE_TEXTURED_V1, RM_SCENE_ADDITIVE_V1, RM_SCENE_DEPTH_FADE_V1};
    for (unsigned i = 0; i < sizeof required / sizeof *required; i++) {
        fade.batch.flags &= ~required[i];
        CHECK(rm_scene_append(&scratch, 0, &fade.batch) < 0);
        fade.batch.flags |= required[i];
    }
    CHECK(!scratch.count && !scratch.used);
    CHECK(!rm_scene_append(&scratch, 0, &fade.batch));
    CHECK(!rm_scene_append(&scratch, 1, &fade.batch));
    CHECK(rm_scene_can_filter(&scratch) && rm_scene_can_continue(&scratch));
    CHECK(scratch.draws[0].atlas == 1 && scratch.draws[1].atlas == 2);
    mesh.batch.flags = fade.batch.flags | RM_SCENE_INDEXED_V1;
    mesh.index_count = 6;
    CHECK(!rm_scene_append(&scratch, 1, &mesh.batch));
    CHECK(scratch.draws[2].atlas == 2 && rm_scene_can_filter(&scratch));
    RmSceneRimV1 surface = {mesh, 4, 1, {0, 0}};
    surface.mesh.batch.size = sizeof surface;
    surface.mesh.batch.flags = RM_SCENE_RIM_V1 | RM_SCENE_INDEXED_V1 | RM_SCENE_ADDITIVE_V1;
    CHECK(!rm_scene_append(&scratch, 0, &surface.mesh.batch));
    CHECK(!scratch.draws[3].atlas && rm_scene_can_filter(&scratch) && rm_scene_can_continue(&scratch));
    // A plain texture and a fade may opt in to center sampling. Keep
    // the atlas, blend flags and depth span of each draw, in order.
    fade.batch.flags |= RM_SCENE_CENTER_DEPTH_V1;
    CHECK(rm_scene_append(&scratch, 0, &fade.batch) < 0); // conflicting filters
    fade.batch.flags &= ~RM_SCENE_SOFT_EDGE_V1;
    RmSceneBatchV1 plain = b;
    plain.flags = RM_SCENE_CENTER_DEPTH_V1;
    CHECK(rm_scene_append(&scratch, 0, &plain) < 0); // needs an atlas
    plain.flags |= RM_SCENE_TEXTURED_V1;
    CHECK(scratch.count == 4);
    CHECK(!rm_scene_append(&scratch, 0, &plain));
    CHECK(!rm_scene_append(&scratch, 0, &fade.batch));
    mesh.batch.flags = fade.batch.flags | RM_SCENE_INDEXED_V1;
    CHECK(!rm_scene_append(&scratch, 1, &mesh.batch));
    CHECK(rm_scene_can_filter(&scratch) && rm_scene_can_continue(&scratch));
    CHECK(scratch.draws[4].flags == plain.flags && !scratch.draws[4].depth_span);
    CHECK(scratch.draws[5].flags == fade.batch.flags && scratch.draws[5].depth_span == fade.depth_span);
    CHECK(scratch.draws[6].flags == fade.batch.flags && scratch.draws[6].depth_span == mesh.depth_span);
    plain.flags &= ~RM_SCENE_CENTER_DEPTH_V1;
    CHECK(!rm_scene_append(&scratch, 1, &plain));
    CHECK(!rm_scene_can_filter(&scratch) && !rm_scene_can_continue(&scratch));
    rm_scene_free_images(&scratch);
    CHECK(!scratch.images && !scratch.pixels);
    scratch.count = scratch.used = 0;
    b.flags = RM_SCENE_RADIAL_V1;
    b.vertices = NULL; CHECK(rm_scene_append(&scratch, 0, &b) < 0); b.vertices = v;
    b.count = 0; CHECK(rm_scene_append(&scratch, 0, &b) < 0);
    b.count = 4; CHECK(rm_scene_append(&scratch, 0, &b) < 0);
    b.count = UINT32_MAX; CHECK(rm_scene_append(&scratch, 0, &b) < 0);
    b.count = 3;
    v[2].uv[0] = NAN; CHECK(rm_scene_append(&scratch, 0, &b) < 0); v[2].uv[0] = 0;
    v[1].clip[3] = INFINITY; CHECK(rm_scene_append(&scratch, 0, &b) < 0); v[1].clip[3] = 1;
    CHECK(!scratch.count && !scratch.used);
    for (int i = 0; i < RM_SCENE_BATCHES; i++) {
        CHECK(!rm_scene_append(&scratch, i / RM_SCENE_MOD_BATCHES, &b));
        if (i == RM_SCENE_MOD_BATCHES - 1) CHECK(rm_scene_append(&scratch, 0, &b) < 0);
        CHECK(scratch.draws[i].first == i * 3u);
    }
    CHECK(rm_scene_append(&scratch, 5, &b) < 0);
    scratch.count = scratch.used = 0;
    b.count = RM_SCENE_MAX_VERTICES_V1;
    for (int i = 0; i < 4; i++) {
        CHECK(!rm_scene_append(&scratch, i, &b));
        CHECK(rm_scene_append(&scratch, i, &b) < 0);
    }
    CHECK(rm_scene_append(&scratch, 5, &b) < 0);
#ifdef _WIN32
    mod("native-test", "kind=native\nnative=scene.dll\nnative_abi_min=17\n", "");
#else
    mod("native-test", "kind=native\nnative=scene.so\nnative_abi_min=17\n", "");
#endif
    const char *ids[] = {"native-test"};
    start(ids, 1);
    CHECK(runtime_mods_loaded_count() == 1);
    g_notify_count = 0;
    runtime_mods_frame(.016f);
    CHECK(g_notify_count == 1 && !strcmp(g_notice_text, "rejected"));  // no renderer
    rm_scene_enable();
    CHECK(!rm_scene_pending());
    runtime_mods_frame(.016f);
    CHECK(g_notify_count == 2 && !strcmp(g_notice_text, "accepted"));
    CHECK(rm_scene_pending());
    const RmSceneFrame *f = rm_scene_take();
    CHECK(f && f->count == 2 && f->used == 6 && f->vertices[0].rgba == 0x00ffffffu);
    CHECK(f && f->images == 1 && f->image[0].pixels[0] == 21 && f->draws[1].atlas == 1);
    runtime_mods_frame(.016f);
    CHECK(g_notify_count == 3 && !strcmp(g_notice_text, "rejected"));
    CHECK(!rm_scene_take());
    rm_scene_present();
    runtime_mods_frame(.016f);
    CHECK(g_notify_count == 4 && !strcmp(g_notice_text, "accepted"));
    rm_scene_present();  // no scene, no replay next frame
    CHECK(!rm_scene_pending());
    CHECK(!rm_scene_take());
    rm_scene_present();
    runtime_mods_frame(.016f);
    f = rm_scene_take();
    stop();  // unload while borrowed
    CHECK(f && f->images == 1 && f->image[0].pixels[0] == 21);
    CHECK(rm_scene_present() && !rm_scene_pending());
    CHECK(!rm_scene_present());
}

static void test_native_origin(void) {
#ifdef _WIN32
    mod("native-test", "kind=native\nnative=origin.dll\nnative_abi_min=17\n", "");
#else
    mod("native-test", "kind=native\nnative=origin.so\nnative_abi_min=17\n", "");
#endif
    const char *ids[] = {"native-test"};
    start(ids, 1);
    CHECK(runtime_mods_loaded_count() == 1);
    Cpu c = {0};
    c.r[1] = c.r[14] = 0x123401u;
    c.r[13] = 0x10000000u;
    g_original_calls = g_notify_count = 0;
    runtime_mod_hook_enter(&c, 0x370968u);
    CHECK(g_original_calls == 2 && g_notify_count == 2 && !strcmp(g_notice_text, "outer"));
    c.r[1] = c.r[14] = 0;
    runtime_mod_hook_enter(&c, 0x370968u);
    CHECK(g_original_calls == 3 && g_notify_count == 3);
    c.r[13] = 0x12010000u;
    c.r[1] = c.r[14] = 0xabcdu;
    runtime_mod_hook_enter(&c, 0x370968u);
    CHECK(g_original_calls == 3 && g_notify_count == 4 && !strcmp(g_notice_text, "returned"));
    CHECK(c.r[0] == 42 && c.r[14] == 0xabcdu && c.r[13] == 0x12010000u);
    stop();
}

static void test_native(void) {
    printf("\n== B layer: kind=native shared library (F1, hooks, events, dependency, shutdown) ==\n");
#ifdef _WIN32
    const char *native_lib = "native-test-mod.dll";
#else
    const char *native_lib = "native-test-mod.so";
#endif
    char extra[512];
    snprintf(extra, sizeof extra, "kind = native\nnative = %s\n[dependencies]\ndep-lib = >=2.0.0\n", native_lib);
    mod("native-test", extra, "");
    locale("native-test", "zh", "name=原生测试\nnative.flag=原生开关\nnative.help=原生帮助\n");
    const char *ids[] = {"native-test", "dep-lib", "hit-info"};
    const char *want[] = {"dep-lib", "native-test", "hit-info"};
    start(ids, 3);
    printf("native: loaded=%d failed=%d err=%s order=[%s,%s,%s]\n", runtime_mods_loaded_count(), runtime_mods_failed_count(),
           runtime_mods_last_init_error(), runtime_mods_loaded_id(0) ? runtime_mods_loaded_id(0) : "-",
           runtime_mods_loaded_id(1) ? runtime_mods_loaded_id(1) : "-", runtime_mods_loaded_id(2) ? runtime_mods_loaded_id(2) : "-");
    CHECK(runtime_mods_failed_count() == 0);
    CHECK(order_is(want, 3));
    CHECK(runtime_mods_hook_count() == 6);  // hit-info 3 + native 3
    CHECK(runtime_mods_setting_count() == 8);  // dep-lib 1 + hit-info 2 + native 5 (v3 text/float/action)
    Rows b;
    memset(&b, 0, sizeof b);
    rm_ui_rows(6, 0, collect, &b);
    const RmUiRow *nf = row_find(&b, "rm.native-test.native_flag");
    const RmUiRow *nm = row_find(&b, "rm.native-test.native_mode");
    printf("native rows: total=%d flag=%s mode=%s\n", b.n, nf ? nf->value : "?", nm ? nm->value : "?");
    CHECK(nf && nf->kind == RM_UI_BOOL && row_value_is(nf, "On") && !strcmp(nf->title, "Native flag"));
    CHECK(nm && nm->kind == RM_UI_CHOICE && row_value_is(nm, "One"));
    CHECK(row_value_is(row_find(&b, "rm.native-test.native_note"), "hello"));
    CHECK(row_value_is(row_find(&b, "rm.native-test.native_rate"), "1.50"));
    CHECK(row_find(&b, "rm.native-test.native_ping") && row_find(&b, "rm.native-test.native_ping")->action);
    memset(&b, 0, sizeof b);
    rm_ui_rows(6, 2, collect, &b);
    CHECK(row_find(&b, "rm.native-test.native_flag") && !strcmp(row_find(&b, "rm.native-test.native_flag")->title, "原生开关") &&
          !strcmp(row_find(&b, "rm.native-test.native_flag")->help, "原生帮助"));
    g_original_calls = 0;
    uint32_t r = hit_call(5, 3, 2);
    printf("native+Lua hit(5,3,2) => %u (expected 41), originals=%d\n", r, g_original_calls);
    CHECK(r == 41);
    CHECK(g_original_calls == 1);
    Cpu fp = {0};
    fp.r[0] = 99;
    fp.r[13] = 0x10000000u;
    runtime_mod_hook_enter(&fp, 0x370968u);
    CHECK(fp.v.f[0] == 9.25f && g_original_calls == 1);
    // native action row calls the C callback (RmActionFn)
    g_notify_count = 0;
    rm_ui_activate("rm.native-test.native_ping");
    CHECK(g_notify_count == 1 && !strcmp(g_notice_title, "native") && !strcmp(g_notice_text, "action"));
    // F1 edit + save for native settings
    rm_ui_adjust("rm.native-test.native_flag", -1);
    CHECK(rm_ui_dirty() == 1);
    g_notify_count = 0;
    CHECK(rm_ui_save() == 0);
    CHECK(runtime_mods_events_drain() == 1);  // hit-info host.settings_save
    CHECK(g_notify_count == 1 && !strcmp(g_notice_title, "Hit Info"));
    runtime_mods_frame(0.016f);  // native host.frame event
    CHECK(g_notify_count == 2 && !strcmp(g_notice_title, "native") && !strcmp(g_notice_text, "host.frame"));
    memset(&b, 0, sizeof b);
    rm_ui_rows(6, 0, collect, &b);
    CHECK(row_value_is(row_find(&b, "rm.native-test.native_flag"), "Off"));
    rm_ui_reset_page(6);
    CHECK(rm_ui_dirty() == 1);
    rm_ui_discard();
    stop();
    printf("native shutdown/log complete\n");
}

static void test_setting_types(void) {
    printf("\n== F1 text / float / action rows ==\n");
    const char *ids[] = {"types"};
    start(ids, 1);
    CHECK(runtime_mods_loaded_count() == 1);
    CHECK(runtime_mods_setting_count() == 3);
    Rows b;
    memset(&b, 0, sizeof b);
    rm_ui_rows(6, 0, collect, &b);
    const RmUiRow *tx = row_find(&b, "rm.types.label");
    const RmUiRow *fl = row_find(&b, "rm.types.rate");
    const RmUiRow *ac = row_find(&b, "rm.types.ping");
    printf("types: text=%s kind=%d; float=%s kind=%d range=[%.1f,%.1f,%.2f]; action=%s kind=%d action=%d\n",
           tx ? tx->value : "?", tx ? tx->kind : 0, fl ? fl->value : "?", fl ? fl->kind : 0,
           fl ? fl->fmin : 0, fl ? fl->fmax : 0, fl ? fl->fstep : 0, ac ? ac->title : "?", ac ? ac->kind : 0, ac ? ac->action : 0);
    CHECK(tx && tx->kind == RM_UI_TEXT && !strcmp(tx->value, "Hunter"));
    CHECK(fl && fl->kind == RM_UI_FLOAT && !strcmp(fl->value, "1.50") && fl->fmin == 0 && fl->fmax == 10 && fl->fstep == 0.5);
    CHECK(fl && fl->fdefault == 1.5);
    CHECK(ac && ac->kind == RM_UI_ACTION && ac->action && !strcmp(ac->title, "Ping"));
    CHECK(!strcmp(rm_ui_get_text("rm.types.label"), "Hunter"));
    CHECK(rm_ui_get_float("rm.types.rate") == 1.5);
    CHECK(rm_ui_set_text("rm.types.label", "Palico") == 0);
    rm_ui_set_float("rm.types.rate", 3.25);
    CHECK(rm_ui_dirty() == 1);
    g_notify_count = 0;
    rm_ui_activate("rm.types.ping");
    CHECK(g_notify_count == 1 && !strcmp(g_notice_title, "types") && !strcmp(g_notice_text, "ping"));
    CHECK(rm_ui_save() == 0);
    CHECK(rm_ui_dirty() == 0);
    char cfg[1400];
    snprintf(cfg, sizeof cfg, "%s/types/config.ini", g_mods);
    {
        FILE *f = fopen(cfg, "rb");
        CHECK(f != NULL);
        char buf[512] = "";
        if (f) { size_t rn = fread(buf, 1, sizeof buf - 1, f); buf[rn] = 0; fclose(f); }
        printf("types config: %s", buf);
        CHECK(strstr(buf, "label=Palico") != NULL && strstr(buf, "rate=3.25") != NULL && strstr(buf, "ping=") == NULL);
    }
    memset(&b, 0, sizeof b);
    rm_ui_rows(6, 0, collect, &b);
    CHECK(!strcmp(row_find(&b, "rm.types.label")->value, "Palico"));
    CHECK(!strcmp(row_find(&b, "rm.types.rate")->value, "3.25"));
    CHECK(rm_ui_reset_page(6) == 0);
    CHECK(rm_ui_dirty() == 1);
    memset(&b, 0, sizeof b);
    rm_ui_rows(6, 0, collect, &b);
    CHECK(!strcmp(row_find(&b, "rm.types.label")->value, "Hunter"));
    CHECK(!strcmp(row_find(&b, "rm.types.rate")->value, "1.50"));
    rm_ui_discard();
    CHECK(rm_ui_dirty() == 0);
    CHECK(!strcmp(rm_ui_get_text("rm.types.label"), "Palico") && rm_ui_get_float("rm.types.rate") == 3.25);
    CHECK(rm_ui_set_text("rm.types.label", "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa") != 0);
    stop();
    start(ids, 1);
    memset(&b, 0, sizeof b);
    rm_ui_rows(6, 0, collect, &b);
    CHECK(!strcmp(row_find(&b, "rm.types.label")->value, "Palico"));
    CHECK(!strcmp(row_find(&b, "rm.types.rate")->value, "3.25"));
    stop();
}

static void test_setting_groups(void) {
    const char *ids[] = {"types"};
    put("types/settings_groups.ini", "\xef\xbb\xbf# Optional groups\r\n"
        "empty = Empty | missing\r\n"
        "timing = Timing | ra*\r\n"
        "actions = Actions | ping, rate\r\n");
    start(ids, 1);
    CHECK(runtime_mods_setting_count() == 3);
    Rows *list = mod_list(0);
    const RmUiRow *types_mod = row_find(list, "rm.manage:priority:types");
    CHECK(types_mod && types_mod->settings_page >= RM_UI_PAGE_SETTINGS);
    int page = types_mod ? types_mod->settings_page : RM_UI_PAGE_SETTINGS;
    static Rows rows;
    rows.n = 0;
    rm_ui_rows(page, 0, collect, &rows);
    CHECK(rows.n == 5);
    CHECK(!strcmp(rows.rows[0].id, "rm.types.label"));
    CHECK(rows.rows[1].kind == RM_UI_SETTING_GROUP && !strcmp(rows.rows[1].title, "Timing"));
    CHECK(!strcmp(rows.rows[2].id, "rm.types.rate"));
    CHECK(rows.rows[3].kind == RM_UI_SETTING_GROUP && !strcmp(rows.rows[3].title, "Actions"));
    CHECK(!strcmp(rows.rows[4].id, "rm.types.ping"));
    CHECK(!row_find(&rows, "rm-group.types:empty"));
    rows.n = 0;
    rm_ui_rows(6, 0, collect, &rows);
    CHECK(!row_find(&rows, "rm-group.types:timing") && row_find(&rows, "rm.types.rate"));
    CHECK(!rm_ui_dirty());
    rm_ui_set_float("rm.types.rate", 4.5);
    CHECK(rm_ui_dirty() && rm_ui_get_float("rm.types.rate") == 4.5);
    rm_ui_discard();
    CHECK(!rm_ui_dirty());
    stop();

    put("types/settings_groups.ini", "duplicate = Timing | rate\nduplicate = Actions | ping\n");
    start(ids, 1);
    rows.n = 0;
    rm_ui_rows(page, 0, collect, &rows);
    CHECK(rows.n == 3 && row_find(&rows, "rm.types.rate") && !row_find(&rows, "rm-group.types:duplicate"));
    stop();
    char path[1400];
    snprintf(path, sizeof path, "%s/types/settings_groups.ini", g_mods);
    remove(path);

    // Dots are legal in both IDs. These groups used to share one panel expansion key.
    const char *dotted[] = {"a.b", "a"};
    for (int i = 0; i < 2; i++)
        mod(dotted[i], "", "rm.setting_bool{id='flag',label='Flag',default=true}\n");
    put("a.b/settings_groups.ini", "c = First | flag\n");
    put("a/settings_groups.ini", "b.c = Second | flag\n");
    start(dotted, 2);
    list = mod_list(0);
    const RmUiRow *first = row_find(list, "rm.manage:priority:a.b");
    const RmUiRow *second = row_find(list, "rm.manage:priority:a");
    CHECK(first && second && first->settings_page != second->settings_page);
    if (first && second) {
        rows.n = 0;
        rm_ui_rows(first->settings_page, 0, collect, &rows);
        rm_ui_rows(second->settings_page, 0, collect, &rows);
        CHECK(rows.n == 4 && rows.rows[0].kind == RM_UI_SETTING_GROUP && rows.rows[2].kind == RM_UI_SETTING_GROUP);
        CHECK(!strcmp(rows.rows[0].id, "rm-group.a.b:c"));
        CHECK(!strcmp(rows.rows[2].id, "rm-group.a:b.c"));
    }
    stop();
}

static void test_addr_hooks(void) {
    printf("\n== address hooks: rm.hook(addr) / rm.game_base() / more named points ==\n");
    {
        const char *ids[] = {"addr-hook"};
        start(ids, 1);
        CHECK(runtime_mods_loaded_count() == 1);
        CHECK(runtime_mods_hook_count() == 1);
        g_original_calls = 0;
        uint32_t r = hit_call(5, 3, 2);  // BEFORE r2 += 5 -> 3*5 + 2*3 + 7 = 28
        printf("addr-hook hit(5,3,2) => %u (expected 28), originals=%d\n", r, g_original_calls);
        CHECK(r == 28);
        CHECK(g_original_calls == 1);
        stop();
    }
    {
        const char *ids[] = {"net-action"};
        start(ids, 1);
        CHECK(runtime_mods_hook_count() == 1);
        Cpu c;
        memset(&c, 0, sizeof c);
        c.r[0] = 5, c.r[13] = 0x10000000u;
        runtime_mod_hook_enter(&c, 0x3FF308u);  // game.net.action: BEFORE r0+7 -> 12; stub original adds 100
        printf("game.net.action(5) => %u (expected 112)\n", c.r[0]);
        CHECK(c.r[0] == 112);
        stop();
    }
}

static void test_insn_hooks(void) {
    printf("\n== Phase 2 instruction-level hooks (BEFORE on a PC; interpreted function) ==\n");
    const char *ids[] = {"insn-test"};
    start(ids, 1);
    CHECK(runtime_mods_loaded_count() == 1);
    CHECK(runtime_mods_insn_count() == 1);
    CHECK(g_interp_insn_hook != NULL);
    Cpu c;
    memset(&c, 0, sizeof c);
    c.r[3] = 5;
    if (g_interp_insn_hook) g_interp_insn_hook(&c, 0x267254u);
    printf("insn hook: r3 5 -> %u (expected 47), errors=%d\n", c.r[3], runtime_mods_error_count("insn-test"));
    CHECK(c.r[3] == 47);
    CHECK(runtime_mods_error_count("insn-test") == 0);
    stop();
    CHECK(runtime_mods_insn_count() == 0);
    CHECK(g_interp_insn_hook == NULL);
    const char *rids[] = {"insn-rem"};
    start(rids, 1);
    CHECK(runtime_mods_loaded_count() == 1);
    CHECK(runtime_mods_insn_count() == 0);
    CHECK(g_interp_insn_hook == NULL);
    stop();
    // BEFORE skip: the hook returns the new PC instead of executing the instruction
    const char *skids[] = {"insn-skip"};
    start(skids, 1);
    CHECK(runtime_mods_insn_count() == 1 && g_interp_insn_hook != NULL);
    memset(&c, 0, sizeof c);
    uint32_t sk = g_interp_insn_hook ? g_interp_insn_hook(&c, 0x267254u) : 0;
    printf("insn BEFORE skip -> next pc %08x (expected 00267300), errors=%d\n", sk, runtime_mods_error_count("insn-skip"));
    CHECK(sk == 0x267300u);
    CHECK(runtime_mods_error_count("insn-skip") == 0);
    stop();
    // AFTER: sees the post-instruction state and edits registers
    const char *aids[] = {"insn-after"};
    start(aids, 1);
    CHECK(runtime_mods_insn_count() == 1 && g_interp_insn_hook == NULL && g_interp_insn_after != NULL);
    memset(&c, 0, sizeof c);
    c.r[3] = 10;
    uint32_t nxt = g_interp_insn_after ? g_interp_insn_after(&c, 0x267254u, 0x267258u) : 1;
    printf("insn AFTER: r3 10 -> %u (expected 17), next=%x\n", c.r[3], nxt);
    CHECK(c.r[3] == 17);
    CHECK(nxt == 0);
    CHECK(runtime_mods_error_count("insn-after") == 0);
    stop();
    CHECK(runtime_mods_insn_count() == 0 && g_interp_insn_hook == NULL && g_interp_insn_after == NULL);
}

static char g_ui_text_seen[128];
static int g_ui_button_seen;
static void test_ui_text(const char *s) { snprintf(g_ui_text_seen, sizeof g_ui_text_seen, "%s", s ? s : ""); }
static int test_ui_button(const char *l) { (void)l; g_ui_button_seen++; return 1; }
static int test_ui_checkbox(const char *l, int v) { (void)l; return v ? 1 : 0; }
static double test_ui_slider(const char *l, double v, double mn, double mx, double st) { (void)l; (void)v; (void)mn; (void)mx; (void)st; return 7.5; }
static int test_ui_input(const char *l, char *buf, int size) { (void)l; if (buf && size > 6) snprintf(buf, (size_t)size, "typed"); return 1; }
static int test_ui_select(const char *l, const char *opts, int index) { (void)l; (void)opts; (void)index; return 2; }
static int g_ui_tree_end_seen;
static int test_ui_table(const char *l, const char *data) { (void)l; return (data && strstr(data, "Hits|12")) ? 1 : -1; }
static int test_ui_tree(const char *l) { (void)l; return 1; }
static void test_ui_tree_end(void) { g_ui_tree_end_seen++; }
static int g_p4_space, g_p4_rect, g_p4_line, g_p4_text_at, g_p4_image, g_p4_image_at, g_p4_progress;
static void test_ui_space(float h) { (void)h; g_p4_space++; }
static void test_ui_rect(float x, float y, float w, float h, uint32_t c) { (void)x; (void)y; (void)w; (void)h; (void)c; g_p4_rect++; }
static void test_ui_line(float x1, float y1, float x2, float y2, float th, uint32_t c) { (void)x1; (void)y1; (void)x2; (void)y2; (void)th; (void)c; g_p4_line++; }
static void test_ui_text_at(float x, float y, const char *s, uint32_t c) { (void)x; (void)y; (void)s; (void)c; g_p4_text_at++; }
static void test_ui_image(int handle, float w, float h) { (void)handle; (void)w; (void)h; g_p4_image++; }
static void test_ui_image_at(int handle, float x, float y, float w, float h) { (void)handle; (void)x; (void)y; (void)w; (void)h; g_p4_image_at++; }
static void test_ui_progress(float x, float y, float w, float h, float f, uint32_t fg, uint32_t bg) { (void)x; (void)y; (void)w; (void)h; (void)f; (void)fg; (void)bg; g_p4_progress++; }
static float test_ui_content_w(void) { return 320.0f; }
static float test_ui_content_h(void) { return 200.0f; }
static void test_limits(void) {
    printf("\n== dynamic (no fixed caps): 200 mods, 5000 hooks, 2000 settings, 1000 events, 1000 insns, 300 patches, 100 panels ==\n");
    for (int i = 0; i < 200; i++) {
        char id[32];
        snprintf(id, sizeof id, "lim-mod-%03d", i);
        mod(id, "", "rm.setting_bool{id='x',label='X',default=true}\n");
    }
    const char *ids[] = {"limits"};
    start(ids, 1);
    printf("limits: loaded=%d failed=%d err=%s hooks=%d settings=%d events=%d insns=%d patches=%d panels=%d\n",
           runtime_mods_loaded_count(), runtime_mods_failed_count(), runtime_mods_last_init_error(), runtime_mods_hook_count(),
           runtime_mods_setting_count(), runtime_mods_event_count(), runtime_mods_insn_count(), runtime_mods_patch_count(),
           runtime_mods_ui_panel_count());
    CHECK(runtime_mods_loaded_count() == 1);
    CHECK(runtime_mods_failed_count() == 0);
    CHECK(runtime_mods_hook_count() == 5000);
    CHECK(runtime_mods_setting_count() == 2000);
    CHECK(runtime_mods_event_count() == 1000);
    CHECK(runtime_mods_insn_count() == 1000);
    CHECK(runtime_mods_patch_count() == 300);
    CHECK(runtime_mods_ui_panel_count() == 100);
    CHECK(hit_call(5, 3, 2) == 23);  // 5000 BEFORE hooks run through the dynamic list; original result unchanged
    CHECK(runtime_mods_error_count("limits") == 0);
    stop();
    CHECK(runtime_mods_patch_count() == 0 && runtime_mods_insn_count() == 0 && runtime_mods_ui_panel_count() == 0);
    const char *mids[200];
    char names[200][32];
    for (int i = 0; i < 200; i++) {
        snprintf(names[i], sizeof names[i], "lim-mod-%03d", i);
        mids[i] = names[i];
    }
    start(mids, 200);
    printf("limits: 200 mods loaded=%d failed=%d settings=%d err=%s\n", runtime_mods_loaded_count(), runtime_mods_failed_count(),
           runtime_mods_setting_count(), runtime_mods_last_init_error());
    CHECK(runtime_mods_loaded_count() == 200);
    CHECK(runtime_mods_failed_count() == 0);
    CHECK(runtime_mods_setting_count() == 200);
    stop();
}

static void test_guest_arena_stats(void) {
    printf("\n== guest arena: split at capacity, coalescing and snapshot ==\n");
    start(NULL, 0);
    uint32_t saved_next = g_fake_hle_next;
    g_fake_hle_next = 0x14000000u;
    RmGuestArenaStats stats = { .size = sizeof stats, .version = 2, .live_bytes = 123 };
    CHECK(rm_native_guest_arena_stats(NULL) == -1);
    CHECK(rm_native_guest_arena_stats(&stats) == -1 && stats.version == 2 && stats.live_bytes == 123);
    stats.version = 1;
    stats.size--;
    CHECK(rm_native_guest_arena_stats(&stats) == -1 && stats.live_bytes == 123);
    stats.size++;
    CHECK(rm_native_guest_arena_stats(&stats) == 0 && stats.live_bytes == 0 && stats.reusable_bytes == 0);

    // The 65th metadata entry grows the vector during the split of a
    // 256-byte span. The smaller span should win over the 1024-byte span.
    uint32_t addresses[64];
    for (int i = 0; i < 64; i++)
        addresses[i] = rm_host_guest_alloc(NULL, i == 0 ? 1024 : i == 2 ? 256 : 1);
    CHECK(addresses[0] == 0x14000000u && addresses[63] == addresses[0] + 1024 + 256 + 61 * 64);
    ST32(addresses[2], 0x12345678u);
    CHECK(rm_host_guest_free(NULL, addresses[0] + 64) == -1);
    CHECK(!rm_host_guest_free(NULL, addresses[0]));
    CHECK(!rm_host_guest_free(NULL, addresses[2]));
    CHECK(rm_host_guest_free(NULL, addresses[2]) == -1);
    CHECK(rm_host_guest_alloc(NULL, 129) == addresses[2] && LD32(addresses[2]) == 0);
    CHECK(!rm_native_guest_arena_stats(&stats) && stats.live_blocks == 63 && stats.free_blocks == 2);
    CHECK(stats.live_bytes == 62 * 64 + 192 && stats.reusable_bytes == 1088 && stats.largest_free == 1024);

    int released = 1;
    for (int parity = 0; parity < 2; parity++)
        for (int i = parity ? 1 : 2; i < 64; i += 2)
            if (rm_host_guest_free(NULL, addresses[i])) released = 0;
    CHECK(released);
    uint32_t end = g_fake_hle_next;
    int reused = 1;
    for (uint32_t size = 1; size <= 4096; size++) {
        uint32_t addr = rm_host_guest_alloc(NULL, size);
        if (addr != addresses[0] || rm_host_guest_free(NULL, addr)) { reused = 0; break; }
    }
    CHECK(reused && g_fake_hle_next == end);
    CHECK(!rm_native_guest_arena_stats(&stats) && stats.live_blocks == 0 && stats.free_blocks == 1);
    CHECK(stats.reusable_bytes == end - addresses[0] && stats.largest_free == stats.reusable_bytes);

    // This allocation comes from another HLE user. It must stay outside
    // the snapshot and prevent the surrounding Runtime Mod spans merging.
    uint32_t gap = hle_try_alloc(64);
    ST32(gap, 123);
    uint32_t large = rm_host_guest_alloc(NULL, 8192);
    CHECK(large == gap + 64 && !rm_host_guest_free(NULL, large));
    CHECK(!rm_native_guest_arena_stats(&stats) && stats.free_blocks == 2 && stats.largest_free == 8192);
    CHECK(stats.reusable_bytes == 8192 + end - addresses[0] && LD32(gap) == 123);
    stop();
    CHECK(!rm_native_guest_arena_stats(&stats) && !stats.reusable_bytes && !stats.live_bytes);
    g_fake_hle_next = saved_next;
}

static void test_guest_alloc_exec(void) {
    printf("\n== P4 guest arena + guest_call 8 args + guest_exec (r0-r3 + 4 stack words) ==\n");
    const char *ids[] = {"guest-alloc"};
    start(ids, 1);
    CHECK(runtime_mods_loaded_count() == 1 && runtime_mods_failed_count() == 0);
    uint32_t r = hit_call(5, 3, 2);
    printf("guest_call/exec 8-arg sum: hit => %u (expected 72 = 36+36), errors=%d\n", r, runtime_mods_error_count("guest-alloc"));
    CHECK(r == 72);
    CHECK(runtime_mods_error_count("guest-alloc") == 0);
    stop();
}

static void test_hook_write_merge(void) {
    printf("\n== two mods writing the same arg/result: RMW composes, identical merges, absolute overwrite records conflict ==\n");
    {
        const char *ids[] = {"merge-a", "merge-b"};
        start(ids, 2);
        uint32_t r = hit_call(5, 3, 2);
        printf("RMW arg: hit(5,3,2) => %u (expected 353), conflicts=%d\n", r, runtime_mods_conflicts_count(RM_CONFLICT_HOOK_WRITE));
        CHECK(r == 353);
        CHECK(runtime_mods_conflicts_count(RM_CONFLICT_HOOK_WRITE) == 0);
        stop();
    }
    {
        const char *ids[] = {"same-a", "same-b"};
        start(ids, 2);
        uint32_t r = hit_call(5, 3, 2);
        printf("same value arg: hit(5,3,2) => %u (expected 29), conflicts=%d\n", r, runtime_mods_conflicts_count(RM_CONFLICT_HOOK_WRITE));
        CHECK(r == 29);
        CHECK(runtime_mods_conflicts_count(RM_CONFLICT_HOOK_WRITE) == 0);
        stop();
    }
    {
        const char *ids[] = {"over-a", "over-b"};
        start(ids, 2);
        uint32_t r = hit_call(5, 3, 2);
        printf("absolute overwrite arg: hit(5,3,2) => %u (expected 35 last-wins), conflicts=%d\n", r,
               runtime_mods_conflicts_count(RM_CONFLICT_HOOK_WRITE));
        CHECK(r == 35);
        CHECK(runtime_mods_conflicts_count(RM_CONFLICT_HOOK_WRITE) == 1);
        Rows b;
        memset(&b, 0, sizeof b);
        rm_ui_rows(RM_UI_PAGE_MANAGE, 0, collect, &b);
        const RmUiRow *cf = row_find(&b, "rm.manage.conflict.0");
        CHECK(cf && strstr(cf->title, "hook arg conflict at game.hit") && strstr(cf->title, "over-b writes 9"));
        CHECK(cf && strstr(cf->title, "[r0]"));
        stop();
    }
    {
        const char *ids[] = {"res-a", "res-b"};
        start(ids, 2);
        uint32_t r = hit_call(5, 3, 2);
        printf("RMW result: hit(5,3,2) => %u (expected 26), conflicts=%d\n", r, runtime_mods_conflicts_count(RM_CONFLICT_HOOK_WRITE));
        CHECK(r == 26);
        CHECK(runtime_mods_conflicts_count(RM_CONFLICT_HOOK_WRITE) == 0);
        stop();
    }
    {
        const char *ids[] = {"resover-a", "resover-b"};
        start(ids, 2);
        uint32_t r = hit_call(5, 3, 2);
        printf("absolute overwrite result: hit(5,3,2) => %u (expected 100 last-wins: AFTER runs priority 0 then 10), conflicts=%d\n", r,
               runtime_mods_conflicts_count(RM_CONFLICT_HOOK_WRITE));
        CHECK(r == 100);
        CHECK(runtime_mods_conflicts_count(RM_CONFLICT_HOOK_WRITE) == 1);
        CHECK(hit_call(5, 3, 2) == 100);
        Rows b = {0};
        rm_ui_rows(RM_UI_PAGE_MANAGE, 0, collect, &b);
        const RmUiRow *cf = row_find(&b, "rm.manage.conflict.0");
        CHECK(cf && strstr(cf->title, "x2 | first: hook result conflict") && strstr(cf->title, "[result]"));
        stop();
    }
}

// One busy hook, two slots and opposite writer orders. Vary values on every
// call to catch grouping by formatted text. A fresh host must start empty.
static void test_hook_write_groups(void) {
    mod("slots-a", "",
        "local n=0\n"
        "rm.hook('game.hit', rm.BEFORE, 10, function(c)\n"
        "  n=n+1; rm.call_set_arg(c, 1, n)\n"
        "  if n%2==1 then rm.call_set_arg(c, 7, n) end\n"
        "end)\n"
        "rm.hook('game.hit', rm.BEFORE, -10, function(c) rm.call_set_arg(c, 1, 4) end)\n");
    mod("slots-b", "",
        "rm.hook('game.hit', rm.BEFORE, 0, function(c)\n"
        "  rm.call_set_arg(c, 1, 0); rm.call_set_arg(c, 7, 0)\n"
        "end)\n");
    uint32_t saved = LD32(0x1000000cu);
    const char *ids[] = {"slots-a", "slots-b"};
    for (int pass = 0; pass < 2; pass++) {
        start(ids, 2);
        CHECK(runtime_mods_conflicts_count(RM_CONFLICT_HOOK_WRITE) == 0);
        int mismatches = 0;
        for (int i = 0; i < 512; i++)
            if (hit_call(5, 3, 2) != 25) mismatches++;
        CHECK(mismatches == 0);
        CHECK(runtime_mods_conflicts_count(RM_CONFLICT_HOOK_WRITE) == 3);
        Rows b = {0};
        rm_ui_rows(RM_UI_PAGE_MANAGE, 0, collect, &b);
        const RmUiRow *reg = row_find(&b, "rm.manage.conflict.0");
        const RmUiRow *stack = row_find(&b, "rm.manage.conflict.1");
        const RmUiRow *reverse = row_find(&b, "rm.manage.conflict.2");
        CHECK(reg && strstr(reg->title, "x512 |") && strstr(reg->title, "[r1]") &&
              strstr(reg->title, "slots-a set 1, slots-b writes 0"));
        CHECK(stack && strstr(stack->title, "x256 |") && strstr(stack->title, "[entry_sp+12]"));
        CHECK(reverse && strstr(reverse->title, "x512 |") && strstr(reverse->title, "[r1]") &&
              strstr(reverse->title, "slots-b set 0, slots-a writes 4"));
        CHECK(!row_find(&b, "rm.manage.conflict.3"));
        stop();
    }
    ST32(0x1000000cu, saved);
}

static void test_ui_panel(void) {
    printf("\n== Phase 2 custom UI panels (rm.ui_panel / ui_text / ui_button) ==\n");
    const char *ids[] = {"ui-test"};
    start(ids, 1);
    CHECK(runtime_mods_loaded_count() == 1);
    CHECK(runtime_mods_ui_panel_count() == 1);
    CHECK(runtime_mods_ui_panel_title(0) && !strcmp(runtime_mods_ui_panel_title(0), "RM UI Test"));
    g_ui_text_seen[0] = 0; g_ui_button_seen = 0; g_notify_count = 0;
    RmUiDrawOps ops = {test_ui_text, test_ui_button, test_ui_checkbox, test_ui_slider, test_ui_input, test_ui_select,
                       test_ui_table, test_ui_tree, test_ui_tree_end, test_ui_space, test_ui_rect, test_ui_line,
                       test_ui_text_at, test_ui_image, test_ui_image_at, test_ui_progress, test_ui_content_w, test_ui_content_h};
    g_ui_tree_end_seen = 0;
    rm_ui_draw_bind(&ops);
    CHECK(runtime_mods_ui_panel_draw(0) == 0);
    rm_ui_draw_bind(NULL);
    printf("ui panel: text='%s' buttons=%d notify=%d errors=%d\n", g_ui_text_seen, g_ui_button_seen, g_notify_count,
           runtime_mods_error_count("ui-test"));
    CHECK(!strcmp(g_ui_text_seen, "checkbox=true slider=7.5 input=typed select=2 table=1 tree=true"));
    CHECK(g_ui_tree_end_seen == 1);
    CHECK(g_ui_button_seen == 1);
    CHECK(g_notify_count == 1 && !strcmp(g_notice_title, "ui") && !strcmp(g_notice_text, "clicked"));
    CHECK(runtime_mods_error_count("ui-test") == 0);
    runtime_mods_ui_panel_close(0);
    CHECK(runtime_mods_ui_panel_count() == 0);
    stop();
    CHECK(runtime_mods_ui_panel_count() == 0);
}

static void test_guest_call(void) {
    printf("\n== guest_call from a hook (host -> recompiled function) ==\n");
    const char *ids[] = {"guest-call"};
    start(ids, 1);
    CHECK(runtime_mods_loaded_count() == 1);
    g_original_calls = 0;
    uint32_t r = hit_call(5, 3, 2);
    printf("guest-call hit(5,3,2) => %u (expected 23), originals=%d, errors=%d\n", r, g_original_calls,
           runtime_mods_error_count("guest-call"));
    CHECK(r == 23);
    CHECK(g_original_calls == 1);
    CHECK(runtime_mods_error_count("guest-call") == 0);
    stop();
}

#if defined(__linux__) || defined(_WIN32)
static void test_memory_patches(void) {
    printf("\n== guest bytes + managed data patches (overlay/conflict/remove/restore) ==\n");
    {
        const char *ids[] = {"memtest"};
        start(ids, 1);
        CHECK(runtime_mods_loaded_count() == 1);
        CHECK(runtime_mods_failed_count() == 0);
        CHECK((LD8(0x10000800) == 'x'));
        stop();
    }
    // clear the test page between scenarios
    memset(G2H(0x10000000), 0, 0x1000);
    {
        const char *ids[] = {"patch-a", "patch-b"};
        start(ids, 2);
        printf("patch-a+b: loaded=%d failed=%d patches=%d bytes=%02x %02x %02x\n", runtime_mods_loaded_count(),
               runtime_mods_failed_count(), runtime_mods_patch_count(), LD8(0x10000000), LD8(0x10000001), LD8(0x10000002));
        CHECK(runtime_mods_loaded_count() == 2);
        CHECK(runtime_mods_failed_count() == 0);
        CHECK(runtime_mods_patch_count() == 2);
        CHECK(LD8(0x10000000) == 0x11 && LD8(0x10000001) == 0x22 && LD8(0x10000002) == 0x33);
        CHECK(runtime_mods_conflicts_count(RM_CONFLICT_PATCH_BYTES) == 0);
        runtime_mods_frame(0.016f);  // patch-a's host.frame removes its layer
        printf("after patch-a remove: patches=%d bytes=%02x %02x %02x\n", runtime_mods_patch_count(), LD8(0x10000000),
               LD8(0x10000001), LD8(0x10000002));
        CHECK(runtime_mods_patch_count() == 1);
        CHECK(LD8(0x10000000) == 0x00 && LD8(0x10000001) == 0x00 && LD8(0x10000002) == 0x33);
        runtime_mods_frame(0.016f);
        CHECK(LD8(0x10000002) == 0x33);
        stop();  // shutdown removes patch-b and restores its original byte
        CHECK(runtime_mods_patch_count() == 0);
        CHECK(LD8(0x10000000) == 0x00 && LD8(0x10000001) == 0x00 && LD8(0x10000002) == 0x00);
    }
    memset(G2H(0x10000000), 0, 0x1000);
    {
        const char *ids[] = {"patch-a", "patch-same"};
        start(ids, 2);
        CHECK(runtime_mods_loaded_count() == 2);
        CHECK(runtime_mods_patch_count() == 2);
        CHECK(runtime_mods_conflicts_count(RM_CONFLICT_PATCH_BYTES) == 0);
        CHECK(LD8(0x10000000) == 0x11 && LD8(0x10000001) == 0x22);
        stop();
        CHECK(LD8(0x10000000) == 0x00 && LD8(0x10000001) == 0x00);
    }
    memset(G2H(0x10000000), 0, 0x1000);
    {
        const char *ids[] = {"patch-b", "patch-conflict"};
        start(ids, 2);
        printf("patch conflict: loaded=%d failed=%d conflicts=%d err=%s\n", runtime_mods_loaded_count(),
               runtime_mods_failed_count(), runtime_mods_conflicts_count(RM_CONFLICT_PATCH_BYTES), runtime_mods_last_init_error());
        CHECK(runtime_mods_loaded_count() == 1);
        CHECK(runtime_mods_failed_count() == 1);
        CHECK(runtime_mods_conflicts_count(RM_CONFLICT_PATCH_BYTES) == 1);
        CHECK(strstr(runtime_mods_last_init_error(), "patch conflict") != NULL);
        CHECK(LD8(0x10000002) == 0x33);
        stop();
        CHECK(LD8(0x10000002) == 0x00);
    }
    memset(G2H(0x10000000), 0, 0x1000);
    {
        // diff3 merge: A changes byte 0, B changes byte 1, both pass the whole 2-byte range with the other byte at its
        // original value (0x00) -> both layers merge; removing A leaves B's change only.
        const char *ids[] = {"patch-merge-a", "patch-merge-b"};
        start(ids, 2);
        printf("patch merge: loaded=%d failed=%d patches=%d bytes=%02x %02x conflicts=%d\n", runtime_mods_loaded_count(),
               runtime_mods_failed_count(), runtime_mods_patch_count(), LD8(0x10000000), LD8(0x10000001),
               runtime_mods_conflicts_count(RM_CONFLICT_PATCH_BYTES));
        CHECK(runtime_mods_loaded_count() == 2 && runtime_mods_failed_count() == 0);
        CHECK(runtime_mods_patch_count() == 2);
        CHECK(runtime_mods_conflicts_count(RM_CONFLICT_PATCH_BYTES) == 0);
        CHECK(LD8(0x10000000) == 0x11 && LD8(0x10000001) == 0x33);
        runtime_mods_frame(0.016f);  // merge-a's host.frame removes its layer
        printf("after merge-a remove: patches=%d bytes=%02x %02x\n", runtime_mods_patch_count(), LD8(0x10000000), LD8(0x10000001));
        CHECK(runtime_mods_patch_count() == 1);
        CHECK(LD8(0x10000000) == 0x00 && LD8(0x10000001) == 0x33);
        stop();
        CHECK(LD8(0x10000000) == 0x00 && LD8(0x10000001) == 0x00);
    }
    memset(G2H(0x10000000), 0, 0x1000);
    {
        // true overlap: patch-b changed byte 2; overlap changes byte 2 to a third value and byte 3 to a new value ->
        // whole patch rejected atomically, byte 2 keeps 0x33, byte 3 stays 0x00, one conflict row with original/current/wanted.
        const char *ids[] = {"patch-b", "patch-overlap"};
        start(ids, 2);
        printf("patch overlap conflict: loaded=%d failed=%d patches=%d conflicts=%d bytes=%02x %02x err=%s\n",
               runtime_mods_loaded_count(), runtime_mods_failed_count(), runtime_mods_patch_count(),
               runtime_mods_conflicts_count(RM_CONFLICT_PATCH_BYTES), LD8(0x10000002), LD8(0x10000003),
               runtime_mods_last_init_error());
        CHECK(runtime_mods_loaded_count() == 1 && runtime_mods_failed_count() == 1);
        CHECK(runtime_mods_patch_count() == 1);
        CHECK(runtime_mods_conflicts_count(RM_CONFLICT_PATCH_BYTES) == 1);
        CHECK(strstr(runtime_mods_last_init_error(), "patch conflict") != NULL);
        CHECK(strstr(runtime_mods_last_init_error(), "original 00") != NULL);
        CHECK(strstr(runtime_mods_last_init_error(), "has 33") != NULL);
        CHECK(strstr(runtime_mods_last_init_error(), "wanted 99") != NULL);
        CHECK(LD8(0x10000002) == 0x33 && LD8(0x10000003) == 0x00);
        Rows cb = {0};
        rm_ui_rows(RM_UI_PAGE_MANAGE, 0, collect, &cb);
        const RmUiRow *cf = row_find(&cb, "rm.manage.conflict.0");
        CHECK(cf && strstr(cf->title, "patch conflict at 10000002") && strstr(cf->title, "original 00") &&
              strstr(cf->title, "patch-b has 33") && strstr(cf->title, "patch-overlap wants 99"));
        stop();
        CHECK(LD8(0x10000002) == 0x00 && LD8(0x10000003) == 0x00);
    }
    {
        const char *ids[] = {"patch-code"};
        g_interp_calls = 0;
        memset(G2H(0x370968), 0, 4);
        start(ids, 1);
        printf("code patch: loaded=%d failed=%d patches=%d interp=%d bytes=%02x %02x err=%s\n", runtime_mods_loaded_count(),
               runtime_mods_failed_count(), runtime_mods_patch_count(), g_interp_calls, LD8(0x370968), LD8(0x370969),
               runtime_mods_last_init_error());
        CHECK(runtime_mods_loaded_count() == 1);
        CHECK(runtime_mods_patch_count() == 1);
        CHECK(g_interp_calls == 1);
        CHECK(LD8(0x370968) == 0xAA && LD8(0x370969) == 0xBB);
        runtime_mods_frame(0.016f);  // patch-code removes its layer -> original bytes restored
        CHECK(runtime_mods_patch_count() == 0);
        CHECK(LD8(0x370968) == 0x00 && LD8(0x370969) == 0x00);
        stop();
    }
}
#endif

#if defined(__linux__) || defined(_WIN32)
static int screen_ops;
static void screen_measure(float size, const char *s, float *w, float *h) {
    CHECK(size == 18 && !strcmp(s, "A中"));
    *w = 24;
    *h = size;
    screen_ops++;
}
static void screen_text(float x, float y, float size, uint32_t color, const char *s) {
    CHECK(x == 1 && y == 2 && size == 18 && color == 0x11223344 && !strcmp(s, "A中"));
    screen_ops++;
}
static void screen_rect(float x, float y, float r, float b, uint32_t color, float rounding) {
    CHECK(x == 1 && y == 2 && r == 3 && b == 4 && color == 0x55667788 && rounding == 2);
    screen_ops++;
}
static void screen_circle(float x, float y, float radius, uint32_t color) {
    CHECK(x == 5 && y == 6 && radius == 7 && color == 0x12345678);
    screen_ops++;
}
static void screen_triangle(float x, float y, float x2, float y2, float x3, float y3, uint32_t color) {
    CHECK(x == 10 && y == 11 && x2 == 12 && y2 == 13 && x3 == 14 && y3 == 15 && color == 0xabcdef01);
    screen_ops++;
}
// The active quest globals share a mapped heap with other tests. Keep
// the fixture away from the P4 stack/guest-call canary above 0x12010000.
enum {
    QP_QUEST = 0x12000000, QP_GAME = 0x12001700, QP_SELECT = 0x12001800,
    QP_NET = 0x12002800, QP_LINK = 0x12002c00, QP_CTX = 0x12003000, QP_PLAYERS = 0x12007400
};
static unsigned qp_pending, qp_reseat;
static bool qp_actor_pending(unsigned seat) {
    if (seat == 0 && qp_reseat && !--qp_reseat) ST32(QP_CTX + 12236, 999);
    return !!(qp_pending & (1u << seat));
}
static const RmNetLdnOps party_ops = {.net_up = test_ldn_connected, .actor_pending = qp_actor_pending};
static void quest_fixture(unsigned local) {
    ST32(0x1a8ad90, QP_QUEST); ST32(0x1a8ca48, QP_GAME); ST32(0x1a8ae38, QP_SELECT);
    ST32(0x1a85b58, QP_PLAYERS); ST32(0x23267d4, QP_NET);
    ST32(QP_NET + 520, QP_LINK); ST32(QP_LINK + 8, QP_CTX);
    ST32(QP_QUEST + 224, 12345);
    ST8(QP_QUEST + 80, 2); ST8(QP_QUEST + 50, 0); ST8(QP_QUEST + 82, 0);
    ST8(QP_QUEST + 85, 0); ST8(QP_QUEST + 5470, 0);
    ST8(QP_GAME + 72, 2); ST8(QP_GAME + 73, 3); ST8(QP_GAME + 76, 255);
    ST32(QP_GAME + 48, local); ST32(QP_SELECT + 3452, local); ST32(QP_CTX + 16844, local);
    for (unsigned i = 0; i < 4; i++) {
        uint32_t a = 0x12008000 + 0x2000 * i, eq = a + 0x1800;
        ST8(QP_CTX + 12336 + 296 * i, 1); ST32(QP_CTX + 12236 + 296 * i, 100 + i);
        ST32(QP_PLAYERS + 28 + 4 * i, a);
        ST8(a + 4, 1); ST32(a + 240, 1);
        ST32(a + 0x13cc, i == local); ST8(a + 0x1054, i != local && i == 0 ? 4 : 3);
        ST16(a + 0x13d6, i == 3 ? 0 : 100);
        ST32(a + 0x13c4, eq); ST8(eq + 1236, i + 10);
    }
    qp_pending = qp_reseat = 0;
}
static void quest_fixture_end(void) {
    ST32(0x1a8ad90, 0); ST32(0x1a8ca48, 0); ST32(0x1a8ae38, 0);
    ST32(0x1a85b58, 0); ST32(0x23267d4, 0);
    rm_net_ldn_bind(NULL);
    ldn_connected = false;
}

static void test_quest_party(void) {
    printf("\n== quest party: four seats, partial readiness, transitions, Lua ==\n");
    static RmMod mod = {.id = "quest-party"};
    RmQuestPartyV1 s = {.size = sizeof s, .quest_id = 77};
    CHECK(rm_host_quest_party(&mod, &s) == -1 && s.quest_id == 77);
    Cpu cpu = {0};
    g_cur_cpu = &cpu;
    CHECK(rm_host_quest_party(NULL, &s) == -1 && rm_host_quest_party(&mod, NULL) == -1);
    s.size--;
    CHECK(rm_host_quest_party(&mod, &s) == -1 && s.quest_id == 77);
    s.size++;
    rm_net_ldn_bind(&party_ops);
    ldn_connected = false;
    quest_fixture(2);
    CHECK(rm_host_quest_party(&mod, &s) == 1 && s.quest_id == 77);
    ldn_connected = true;
    for (unsigned i = 0; i < 4; i++) {
        quest_fixture(i);
        CHECK(rm_host_quest_party(&mod, &s) == 0 && s.local_seat == i);
        CHECK(s.quest_id == 12345 && s.connected_mask == 15 && s.ready_mask == 15);
        CHECK(s.members[i].member_id == 100 + i && s.members[i].weapon == 10 + i &&
              s.members[i].actor == LD32(QP_PLAYERS + 28 + 4 * i) && s.members[i].area == 3);
        CHECK(!s.members[3].alive && s.members[0].alive);
    }
    quest_fixture(2);
    ST8(QP_QUEST + 50, 1);
    CHECK(!rm_host_quest_party(&mod, &s) && s.connected_mask == 15 && s.ready_mask == 15);
    ST8(QP_QUEST + 50, 0);
    qp_pending = 2;
    ST8(QP_CTX + 12336 + 3 * 296, 0);
    CHECK(!rm_host_quest_party(&mod, &s) && s.connected_mask == 7 && s.ready_mask == 5);
    CHECK(s.members[1].member_id == 101 && !s.members[1].actor && !s.members[1].weapon &&
          !s.members[3].member_id && !s.members[3].actor && s.members[0].area == 4);
    qp_pending = 0;
    ST32(QP_PLAYERS + 32, 0xfffffffc);
    CHECK(!rm_host_quest_party(&mod, &s) && s.ready_mask == 5 && !s.members[1].actor);
    s.quest_id = 77;
    RmQuestPartyV1 old = s;
#define REJECT_PARTY(change) do { quest_fixture(2); change; \
    CHECK(rm_host_quest_party(&mod, &s) == 1 && !memcmp(&s, &old, sizeof s)); } while (0)
    REJECT_PARTY(ST32(0x23267d4, 0xfffffffcu));
    REJECT_PARTY(ST32(QP_LINK + 8, 0x1201fffcu));
    REJECT_PARTY(ST32(QP_SELECT + 3452, 1));
    REJECT_PARTY(ST32(QP_CTX + 16844, 3));
    REJECT_PARTY(ST32(QP_CTX + 12236, 101));
    REJECT_PARTY(ST32(QP_CTX + 12236, 0));
    REJECT_PARTY(ST8(QP_CTX + 12336 + 2 * 296, 0));
    REJECT_PARTY(ST8(QP_QUEST + 80, 1));
    REJECT_PARTY(ST8(QP_QUEST + 82, 1));
    REJECT_PARTY(ST8(QP_QUEST + 85, 1));
    REJECT_PARTY(ST8(QP_QUEST + 5470, 1));
    REJECT_PARTY(ST8(QP_GAME + 73, 4));
    REJECT_PARTY(ST8(QP_GAME + 76, 2));
    REJECT_PARTY(ST32(QP_PLAYERS + 32, LD32(QP_PLAYERS + 28)));
    REJECT_PARTY(ST32(LD32(QP_PLAYERS + 28) + 0x13cc, 1));
    REJECT_PARTY(ST32(LD32(QP_PLAYERS + 36) + 0x13c4, 0));
    REJECT_PARTY(qp_pending = 4);
    REJECT_PARTY(qp_reseat = 2);
#undef REJECT_PARTY
    quest_fixture(2);
    const char *ids[] = {"quest-party"};
    g_notify_count = 0;
    start(ids, 1);
    runtime_mods_frame(0.016f);
    CHECK(g_notify_count == 1 && !strcmp(g_notice_text, "ok"));
    ldn_connected = false;
    runtime_mods_frame(0.016f);
    CHECK(g_notify_count == 2 && !strcmp(g_notice_text, "offline"));
    CHECK(!runtime_mods_error_count(ids[0]));
    stop();
    quest_fixture_end();
    g_cur_cpu = NULL;
}

static void test_wasm_p4(void) {
    printf("\n== P4.3 WASM parity: keybinds, TCP/UDP loopback, HUD panel, input snapshot ==\n");
    const char *ids[] = {"wasm-p4"};
    g_in_mouse_free = 0;
    g_notify_count = 0;
    g_notice_title[0] = 0;
    g_notice_text[0] = 0;
    start(ids, 1);
    printf("wasm-p4: loaded=%d failed=%d err=%s panels=%d\n", runtime_mods_loaded_count(), runtime_mods_failed_count(),
           runtime_mods_last_init_error(), runtime_mods_ui_panel_count());
    CHECK(runtime_mods_loaded_count() == 1 && runtime_mods_failed_count() == 0);
    CHECK(runtime_mods_ui_panel_count() == 3 && !runtime_mods_ui_panel_input(2) && !runtime_mods_ui_panel_page(2));
    CHECK(runtime_mods_ui_panel_draw(2) == -1);
    RmHudFrame hud = {sizeof hud, RM_HUD_VERSION, 960, 540, 1, test_hud_image, screen_rect, screen_circle,
                      screen_triangle, screen_text, screen_measure};
    screen_ops = hud_seen = 0;
    CHECK(runtime_mods_ui_draw_hud(0, &hud) == 0);
    hud.size--;
    CHECK(runtime_mods_ui_draw_hud(2, &hud) == 1 && !screen_ops && !hud_seen);
    hud.size++;
    hud.menu_open = 0;
    CHECK(runtime_mods_ui_draw_hud(2, &hud) == 1 && !screen_ops && !hud_seen);
    hud.menu_open = 1;
    CHECK(runtime_mods_ui_draw_hud(2, &hud) == 1 && screen_ops == 5 && hud_seen);
    CHECK(!runtime_mods_ui_draw_hud(2, &hud));
    hud_seen = 0;
    CHECK(runtime_mods_ui_panel_count() == 2 && runtime_mods_ui_panel_input(0) == 0 && runtime_mods_ui_panel_page(0) == 0);
    CHECK(runtime_mods_ui_panel_input(1) == 1 && runtime_mods_ui_panel_page(1) == 1);
    float px = 0, py = 0, pw = 0, ph = 0;
    CHECK(runtime_mods_ui_panel_pos(0, &px, &py) == 1 && px == 120.0f && py == 40.0f);
    CHECK(runtime_mods_ui_panel_size(0, &pw, &ph) == 1 && pw == 160.0f && ph == 48.0f);
    RmUiDrawOps ops = {test_ui_text, test_ui_button, test_ui_checkbox, test_ui_slider, test_ui_input, test_ui_select,
                       test_ui_table, test_ui_tree, test_ui_tree_end, test_ui_space, test_ui_rect, test_ui_line,
                       test_ui_text_at, test_ui_image, test_ui_image_at, test_ui_progress, test_ui_content_w, test_ui_content_h};
    g_ui_text_seen[0] = 0;
    rm_ui_draw_bind(&ops);
    CHECK(runtime_mods_ui_panel_draw(0) == 0);
    rm_ui_draw_bind(NULL);
    CHECK(!strcmp(g_ui_text_seen, "wasm hud"));
    g_ui_text_seen[0] = 0;
    rm_ui_draw_bind(&ops);
    CHECK(runtime_mods_ui_panel_draw(1) == 0);
    rm_ui_draw_bind(NULL);
    CHECK(!strcmp(g_ui_text_seen, "wasm page"));
    g_in_n = 2; g_in_codes[0] = 44; g_in_codes[1] = 0x2000; g_in_key = 44;
    memset(&g_in_mouse, 0, sizeof g_in_mouse);
    g_in_mouse.x = 100.5f; g_in_mouse.y = 20.0f; g_in_mouse.inside = true; g_in_mouse.buttons = 1;
    g_in_sticks[0] = -32767; g_in_sticks[1] = 0; g_in_sticks[2] = 32767; g_in_sticks[3] = 0;
    g_in_touch = 1; g_in_touch_x = 320.0f; g_in_touch_y = 240.0f;
    Cpu wcpu; memset(&wcpu, 0, sizeof wcpu); wcpu.r[13] = 0x10000000u; g_cur_cpu = &wcpu;
    ldn_connected = true;
    ldn_compensation = 0;
    rm_net_ldn_bind(&status_ops);
    quest_fixture(2);
    runtime_mods_frame(0.016f);
    quest_fixture_end();
    g_cur_cpu = NULL;
    printf("wasm-p4 notify=%d '%s/%s' mouse_free=%d errors=%d\n", g_notify_count, g_notice_title, g_notice_text, g_in_mouse_free,
           runtime_mods_error_count("wasm-p4"));
    CHECK(g_notify_count == 1 && !strcmp(g_notice_title, "wasm-p4") && !strcmp(g_notice_text, "input-ok"));
    CHECK(g_in_mouse_free == 0);
    CHECK(runtime_mods_error_count("wasm-p4") == 0);
    stop();

    // A trap must leave the instance usable and eventually disable all the mod's callbacks.
    start(ids, 1);
    hud.width = 640;
    CHECK(runtime_mods_ui_draw_hud(2, &hud) && runtime_mods_error_count("wasm-p4") == 1);
    CHECK(strstr(runtime_mods_last_error(), "HUD error") != NULL);
    CHECK(runtime_mods_ui_panel_count() == 3);
    CHECK(runtime_mods_ui_draw_hud(2, &hud) && runtime_mods_error_count("wasm-p4") == 2);
    CHECK(runtime_mods_ui_draw_hud(2, &hud) && runtime_mods_error_count("wasm-p4") == 3);
    CHECK(!runtime_mods_ui_panel_count() && !runtime_mods_ui_draw_hud(2, &hud));
    stop();
}

static void test_wasm_aot(void) {
    printf("\n== WASM AOT (wamrc .aot loaded via aot_x86_64=) ==\n");
    if (access("obj/runtime-mod-test/mods/wasm-aot/mod.aot", F_OK) != 0) {
        printf("(wasm-aot/mod.aot not built: wamrc missing; AOT test skipped)\n");
        return;
    }
    mod("wasm-aot", "kind = wasm\nwasm = mod.wasm\naot_x86_64 = mod.aot\n[dependencies]\ndep-lib = >=2.0.0\n", "");
    const char *ids[] = {"wasm-aot", "dep-lib"};
    const char *want[] = {"dep-lib", "wasm-aot"};
    start(ids, 2);
    printf("wasm-aot: loaded=%d failed=%d err=%s order=[%s,%s]\n", runtime_mods_loaded_count(), runtime_mods_failed_count(),
           runtime_mods_last_init_error(), runtime_mods_loaded_id(0) ? runtime_mods_loaded_id(0) : "-",
           runtime_mods_loaded_id(1) ? runtime_mods_loaded_id(1) : "-");
    CHECK(runtime_mods_loaded_count() == 2);
    CHECK(runtime_mods_failed_count() == 0);
    CHECK(order_is(want, 2));
    CHECK(runtime_mods_setting_count() == 7);
    CHECK(runtime_mods_hook_count() == 2);
    CHECK(runtime_mods_event_count() == 2);
    CHECK(runtime_mods_insn_count() == 1);
    Rows b;
    memset(&b, 0, sizeof b);
    rm_ui_rows(6, 0, collect, &b);
    CHECK(row_value_is(row_find(&b, "rm.wasm-aot.flag"), "On"));
    CHECK(row_value_is(row_find(&b, "rm.wasm-aot.note"), "Hunter"));
    g_original_calls = 0;
    uint32_t r = hit_call(5, 3, 2);
    printf("wasm-aot hit(5,3,2) => %u (expected 25), errors=%d\n", r, runtime_mods_error_count("wasm-aot"));
    CHECK(r == 25);
    CHECK(runtime_mods_error_count("wasm-aot") == 0);
    g_notify_count = 0;
    runtime_mods_frame(0.016f);
    CHECK(g_notify_count == 1 && !strcmp(g_notice_title, "wasm") && !strcmp(g_notice_text, "host.frame"));
    uint32_t ur = update_call();
    printf("wasm-aot guest_call game.reaction.rank(0) => %u (expected 7)\n", ur);
    CHECK(ur == 7);
    CHECK(runtime_mods_error_count("wasm-aot") == 0);
    stop();
}

static void test_wasm(void) {
    printf("\n== WASM (kind=wasm, WAMR 2.3.0): dependency + F1 rows + AROUND hook + event ==\n");
    mod("wasm-test", "kind = wasm\nwasm = mod.wasm\n[dependencies]\ndep-lib = >=2.0.0\n", "");
    locale("wasm-test", "zh", "name=WASM 测试\nlabel.note=中文注释\nhelp.note=中文帮助\n");
    const char *ids[] = {"wasm-test", "dep-lib"};
    const char *want[] = {"dep-lib", "wasm-test"};
    start(ids, 2);
    printf("wasm: loaded=%d failed=%d err=%s order=[%s,%s]\n", runtime_mods_loaded_count(), runtime_mods_failed_count(),
           runtime_mods_last_init_error(), runtime_mods_loaded_id(0) ? runtime_mods_loaded_id(0) : "-",
           runtime_mods_loaded_id(1) ? runtime_mods_loaded_id(1) : "-");
    CHECK(runtime_mods_loaded_count() == 2);
    CHECK(runtime_mods_failed_count() == 0);
    CHECK(order_is(want, 2));
    CHECK(runtime_mods_setting_count() == 7);  // dep-lib 1 + wasm 6 (bool/int/text/float/choice/action)
    CHECK(runtime_mods_hook_count() == 2);     // game.hit + game.update
    CHECK(runtime_mods_event_count() == 2);    // host.frame + game.hit
    CHECK(runtime_mods_insn_count() == 1);     // instruction hook at game.reaction.rank
    {
        CHECK(g_interp_insn_hook != NULL);
        Cpu ic; memset(&ic, 0, sizeof ic); ic.r[3] = 0;
        if (g_interp_insn_hook) g_interp_insn_hook(&ic, 0x267254u);
        CHECK(ic.r[3] == 77);
        CHECK(runtime_mods_error_count("wasm-test") == 0);
    }
    Rows b;
    memset(&b, 0, sizeof b);
    rm_ui_rows(6, 0, collect, &b);
    const RmUiRow *wf = row_find(&b, "rm.wasm-test.flag");
    const RmUiRow *wc = row_find(&b, "rm.wasm-test.count");
    CHECK(wf && wf->kind == RM_UI_BOOL && row_value_is(wf, "On"));
    CHECK(wc && wc->kind == RM_UI_INT && row_value_is(wc, "7"));
    CHECK(row_value_is(row_find(&b, "rm.wasm-test.note"), "Hunter"));
    CHECK(row_value_is(row_find(&b, "rm.wasm-test.rate"), "1.50"));
    CHECK(row_value_is(row_find(&b, "rm.wasm-test.mode"), "High"));
    CHECK(row_find(&b, "rm.wasm-test.action") && row_find(&b, "rm.wasm-test.action")->action);
    memset(&b, 0, sizeof b);
    rm_ui_rows(RM_UI_PAGE_MANAGE, 0, collect, &b);
    CHECK(row_find(&b, "rm.manage.hdr.wasm-test") && strstr(row_find(&b, "rm.manage.hdr.wasm-test")->help, "kind=wasm") != NULL);
    CHECK(row_find(&b, "rm.manage.hdr.dep-lib") && strstr(row_find(&b, "rm.manage.hdr.dep-lib")->help, "kind=lua") != NULL);
    memset(&b, 0, sizeof b);
    rm_ui_rows(6, 2, collect, &b);
    CHECK(row_find(&b, "rm.wasm-test.note") && !strcmp(row_find(&b, "rm.wasm-test.note")->title, "中文注释") &&
          !strcmp(row_find(&b, "rm.wasm-test.note")->help, "中文帮助"));
    g_original_calls = 0;
    g_notify_count = 0;
    uint32_t r = hit_call(5, 3, 2);
    printf("wasm hook hit(5,3,2) => %u (expected 25), originals=%d, errors=%d\n", r, g_original_calls,
           runtime_mods_error_count("wasm-test"));
    CHECK(r == 25);
    CHECK(g_original_calls == 1);
    CHECK(runtime_mods_error_count("wasm-test") == 0);
    CHECK(g_notify_count == 1 && !strcmp(g_notice_title, "wasm") && !strcmp(g_notice_text, "game.hit"));
    g_notify_count = 0;
    test_nested_insn = 1;
    uint32_t ur = update_call();
    CHECK(test_nested_insn == 2);
    test_nested_insn = 0;
    printf("wasm guest_call game.reaction.rank(0) => %u (expected 7)\n", ur);
    CHECK(ur == 7);
    CHECK(runtime_mods_error_count("wasm-test") == 0);
    g_notify_count = 0;
    runtime_mods_frame(0.016f);
    CHECK(g_notify_count == 1 && !strcmp(g_notice_title, "wasm") && !strcmp(g_notice_text, "host.frame"));
    g_notify_count = 0;
    rm_ui_activate("rm.wasm-test.action");
    CHECK(g_notify_count == 1 && !strcmp(g_notice_title, "wasm") && !strcmp(g_notice_text, "action"));
    rm_ui_adjust("rm.wasm-test.flag", -1);
    rm_ui_adjust("rm.wasm-test.count", 1);
    CHECK(rm_ui_set_text("rm.wasm-test.note", "Palico") == 0);
    rm_ui_set_float("rm.wasm-test.rate", 2.5);
    rm_ui_set_choice("rm.wasm-test.mode", 0);
    CHECK(rm_ui_dirty() == 1);
    CHECK(rm_ui_save() == 0);
    CHECK(rm_ui_dirty() == 0);
    char cfg[1400];
    snprintf(cfg, sizeof cfg, "%s/wasm-test/config.ini", g_mods);
    {
        FILE *f = fopen(cfg, "rb");
        CHECK(f != NULL);
        char buf[512] = "";
        if (f) { size_t rn = fread(buf, 1, sizeof buf - 1, f); buf[rn] = 0; fclose(f); }
        printf("wasm config: %s", buf);
        CHECK(strstr(buf, "flag=false") != NULL && strstr(buf, "count=8") != NULL && strstr(buf, "note=Palico") != NULL &&
              strstr(buf, "rate=2.5") != NULL && strstr(buf, "mode=Low") != NULL);
    }
    rm_ui_reset_page(6);
    rm_ui_discard();
    stop();
    start(ids, 2);
    memset(&b, 0, sizeof b);
    rm_ui_rows(6, 0, collect, &b);
    CHECK(row_value_is(row_find(&b, "rm.wasm-test.flag"), "Off"));
    CHECK(row_value_is(row_find(&b, "rm.wasm-test.count"), "8"));
    CHECK(row_value_is(row_find(&b, "rm.wasm-test.note"), "Palico"));
    CHECK(row_value_is(row_find(&b, "rm.wasm-test.rate"), "2.50"));
    CHECK(row_value_is(row_find(&b, "rm.wasm-test.mode"), "Low"));
    stop();
    // managed data patch from a WASM guest (headless fake page 0x10000000)
    mod("wasm-patch", "kind = wasm\nwasm = mod.wasm\n", "");
    const char *pids[] = {"wasm-patch"};
    memset(G2H(0x10000030), 0, 1);
    start(pids, 1);
    CHECK(runtime_mods_loaded_count() == 1);
    CHECK(runtime_mods_patch_count() == 1);
    CHECK(LD8(0x10000030) == 0x5A);
    stop();
    CHECK(runtime_mods_patch_count() == 0);
    CHECK(LD8(0x10000030) == 0x00);
}
#endif

static void setup_fake_player(void) {
    memset(G2H(0x1a80000), 0, 0x20000);
    memset(G2H(0x460000), 0, 0x10000);
    ST32(0x1a85b58, 0x12000000);
    ST32(0x1a8ca48, 0x12001000);
    ST32(0x12001000 + 0x30, 0);
    ST32(0x12000000 + 0x1c, 0x12002000);
    ST32(0x12002000 + 0x13c4, 0x12003000);
    ST8(0x12003000 + 0x4d4, 0);
    ST8(0x12003000 + 0x4d9, 0);
    ST16(0x12003018 + 4, 7);
    ST16(0x12003018 + 6, 1);
    ST16(0x12003018 + 8, 1);
    ST32(0x46ee4c, 0x100);
    ST32(0x46ede8, 0x12004000);
    ST32(0x12004000, 0x12005000);
    g_fake_weapon_data = 0x10000200;
    memset(G2H(0x10000200), 0x5A, 0x80);
    ST32(0x10000200 + 0x14, 0x12345678);
    // base id 2: slot layout -> slot 0x10000600 whose first word points at object 0x10000680
    g_fake_weapon_data2 = 0x10000600;
    memset(G2H(0x10000600), 0, 0x180);
    ST32(0x10000600, 0x10000680);
    memset(G2H(0x10000680), 0x5A, 0x100);
}

static void test_content_api(void) {
    printf("\n== P4 content API: mod weapon lookup/clone/patch + equip/unequip ==\n");
    memset(G2H(0x1a80000), 0, 0x20000);
    memset(G2H(0x460000), 0, 0x10000);
    ST32(0x1a85b58, 0x12000000);           // sPlayer manager (heap)
    ST32(0x1a8ca48, 0x12001000);           // game control
    ST32(0x12001000 + 0x30, 0);            // local slot 0
    ST32(0x12000000 + 0x1c, 0x12002000);   // player 0
    ST32(0x12002000 + 0x13c4, 0x12003000); // equipment record
    ST8(0x12003000 + 0x4d4, 0);            // class GS
    ST8(0x12003000 + 0x4d9, 0);            // style Guild
    ST16(0x12003018 + 4, 7);               // weapon kind 7 (GS)
    ST16(0x12003018 + 6, 1);               // weapon id 1
    ST16(0x12003018 + 8, 1);               // look
    ST32(0x46ee4c, 0x100);                 // GOT offset
    ST32(0x46ede8, 0x12004000);            // GOT slot -> &manager
    ST32(0x12004000, 0x12005000);          // manager
    g_fake_weapon_data = 0x10000200;
    memset(G2H(0x10000200), 0x5A, 0x80);
    ST32(0x10000200 + 0x14, 0x12345678);
    printf("fake: sp=%x gc=%x pl=%x rec=%x kind=%u id=%u; mapped=%d\n", LD32(0x1a85b58), LD32(0x1a8ca48),
           LD32(0x1200001c), LD32(0x12002000 + 0x13c4), LD16(0x12003018 + 4), LD16(0x12003018 + 6), kernel_mapped(0x1a85b58, 4));
    const char *ids[] = {"content-test"};
    start(ids, 1);
    CHECK(runtime_mods_loaded_count() == 1 && runtime_mods_failed_count() == 0);
    uint32_t r = hit_call(5, 3, 2);
    printf("content lookup+equip: result=0x%x (expected 0xaabbccdd), piece id now=%u (expected 32513), errors=%d\n", r,
           LD16(0x12003018 + 6), runtime_mods_error_count("content-test"));
    CHECK(r == 0xAABBCCDDu);
    CHECK(LD16(0x12003018 + 6) == 0x7F01u);
    CHECK(LD16(0x12003018 + 4) == 0x0047u);  // kind 7 | level 2<<5 (weapon_equip{level=2})
    CHECK(runtime_mods_error_count("content-test") == 0);
    stop();
    printf("after unload: piece id=%u (expected 1 restored by managed patch)\n", LD16(0x12003018 + 6));
    CHECK(LD16(0x12003018 + 6) == 1u);
}

static void test_mhgu_registry(void) {
    printf("\n== mhgu registration facade: namespaced weapon/style/setting + validation + fail-fast ==\n");
    setup_fake_player();
    g_notify_count = 0;
    char apath[1500];
    snprintf(apath, sizeof apath, "%s/registry-test/data/audio.json", g_mods);
    remove(apath);
    const char *ids[] = {"registry-test", "registry-bad"};
    start(ids, 2);
    printf("registry: loaded=%d failed=%d err=%s notice=%s\n", runtime_mods_loaded_count(), runtime_mods_failed_count(),
           runtime_mods_last_init_error(), g_notice_text);
    CHECK(runtime_mods_loaded_count() == 1);
    CHECK(runtime_mods_failed_count() == 1);
    CHECK(strstr(runtime_mods_last_init_error(), "style 'bad:nope' is not registered") != NULL);
    CHECK(g_notify_count == 1 && !strcmp(g_notice_title, "regtest"));
    CHECK(!strcmp(g_notice_text, "ok w=1 s=1 style=5 id=0x7f21 audio=1 sid=10"));
    CHECK(runtime_mods_error_count("registry-test") == 0);
    char abuf[4096]; size_t an = 0;
    FILE *af = fopen(apath, "rb");
    if (af) { an = fread(abuf, 1, sizeof abuf - 1, af); fclose(af); }
    abuf[an] = 0;
    CHECK(af != NULL && an > 0);
    CHECK(strstr(abuf, "\"target_arc\":\"nativeNX/arc/player/com/f/vo/15.arc\"") != NULL);
    CHECK(strstr(abuf, "\"target\":\"sound/se/pl/vo/f15/wav/f15_00.mca\"") != NULL);
    CHECK(strstr(abuf, "\"preserve_patterns\":[\"*.sbkr\",\"*.srqr\"]") != NULL);
    stop();
}

static int fake_font_add(const void *data, uint32_t len, float size) {
    (void)data;
    return (len == 200 && size == 14.0f) ? 4 : 0;
}
static int fake_font_builtin(const char *name, float size) {
    return name && !strcmp(name, "@jetbrains") && size == 20.0f ? 3 : 0;
}
static int fake_font_push(int handle) { return handle == 3 || handle == 4; }
static void fake_font_pop(void) {}
static const char *fake_font_error(void) { return "fake font error"; }

struct TestRenderArgs { uint64_t x[16]; float f[8]; };
static void fake_nvn_args_bridge(void *cpu, const char *sig, void *out) {
    struct TestRenderArgs *a = out;
    memset(a, 0, sizeof *a);
    if (cpu && sig && !strcmp(sig, "iiifl")) { a->x[0] = 11; a->x[1] = 22; a->x[2] = 0x1234; a->x[3] = 0x1122334455667788ull; a->f[0] = 1.5f; }
}

#define FAKE_LDN_Q 4
static struct { uint8_t data[256]; int len; } fake_ldn_q[FAKE_LDN_Q];
static int fake_ldn_qn, fake_ldn_on, fake_ldn_closed, fake_ldn_fds;
static uint32_t fake_ldn_dst_ip[2];
static uint16_t fake_ldn_dst_port[2];
static int fake_ldn_sends;
static int fake_ldn_open(uint16_t port, uint16_t *out_port) {
    fake_ldn_on++;
    if (out_port) *out_port = port ? port : (uint16_t)(50000 + fake_ldn_on);
    return 100 + fake_ldn_on;
}
static int fake_ldn_sendto(int fd, const void *data, uint32_t len, uint32_t ip, uint16_t port) {
    (void)fd;
    if (len > 256) return -1;
    if (fake_ldn_sends < 2) { fake_ldn_dst_ip[fake_ldn_sends] = ip; fake_ldn_dst_port[fake_ldn_sends] = port; }
    fake_ldn_sends++;
    if (fake_ldn_qn < FAKE_LDN_Q) {
        memcpy(fake_ldn_q[fake_ldn_qn].data, data, len);
        fake_ldn_q[fake_ldn_qn].len = (int)len;
        fake_ldn_qn++;
    }
    return (int)len;
}
static int fake_ldn_recvfrom(int fd, void *buf, uint32_t max, uint32_t *from_ip, uint16_t *from_port) {
    (void)fd;
    if (!fake_ldn_qn) return -1;
    int n = fake_ldn_q[0].len;
    if ((uint32_t)n > max) n = (int)max;
    memcpy(buf, fake_ldn_q[0].data, (size_t)n);
    if (from_ip) *from_ip = 0xA9FE0102u;
    if (from_port) *from_port = 47350;
    memmove(&fake_ldn_q[0], &fake_ldn_q[1], (size_t)(fake_ldn_qn - 1) * sizeof fake_ldn_q[0]);
    fake_ldn_qn--;
    return n;
}
static void fake_ldn_close(int fd) { (void)fd; fake_ldn_closed++; }
static uint32_t fake_ldn_own_ip(void) {
    if (ldn_leave_on_read) ldn_connected = false;
    return 0xA9FE0101u;
}
static uint32_t fake_ldn_broadcast_ip(void) { return 0xFFFFFFFFu; }

static bool fake_ldn_traffic(int fd, RmLdnTraffic *out) {
    if (fd == 103) return false;  // unavailable for the second owner
    *out = (RmLdnTraffic){0};
    if (fd == 102) {
        *out = (RmLdnTraffic){.tx = UINT64_C(5000000000), .rx = 11, .tx_bytes = 123, .rx_bytes = 456,
                              .queued = 3, .peak = 14, .full = 8, .truncated = 2};
    }
    return true;
}

static void test_net_ldn_api(void) {
    printf("\n== net_ldn_*: virtual-network UDP API (fake ops headless, Lua path) ==\n");
    fake_ldn_qn = fake_ldn_on = fake_ldn_closed = fake_ldn_sends = fake_ldn_fds = 0;
    memset(fake_ldn_dst_ip, 0, sizeof fake_ldn_dst_ip);
    memset(fake_ldn_dst_port, 0, sizeof fake_ldn_dst_port);
    ldn_connected = true;
    ldn_compensation = 1;
    const RmNetLdnOps ops = {fake_ldn_open, fake_ldn_sendto, fake_ldn_recvfrom, fake_ldn_close, fake_ldn_own_ip,
                             fake_ldn_broadcast_ip, test_ldn_connected, test_ldn_compensation};
    rm_net_ldn_bind(&ops);
    int port = 0;
    CHECK(rm_host_net_ldn_open(NULL, 47350, &port) == 0);  // no owner
    {
        static RmMod resv_mod = {.id = "resv-port-mod"};
        CHECK(rm_host_net_ldn_open(&resv_mod, 47360, &port) == 0);  // default reserved handshake port rejected
        CHECK(strstr(runtime_mods_last_error(), "reserved for runtime mod handshake") != NULL);
    }
    const char *ids[] = {"net-ldn-test"};
    g_notify_count = 0;
    g_notice_title[0] = g_notice_text[0] = 0;
    start(ids, 1);
    printf("net-ldn: loaded=%d failed=%d err=%s notify=%d '%s/%s' opened=%d sends=%d closed=%d dst=%08x:%u,%08x:%u errors=%d\n",
           runtime_mods_loaded_count(), runtime_mods_failed_count(), runtime_mods_last_init_error(), g_notify_count,
           g_notice_title, g_notice_text, fake_ldn_on, fake_ldn_sends, fake_ldn_closed, fake_ldn_dst_ip[0],
           fake_ldn_dst_port[0], fake_ldn_dst_ip[1], fake_ldn_dst_port[1], runtime_mods_error_count("net-ldn-test"));
    CHECK(runtime_mods_loaded_count() == 1 && runtime_mods_failed_count() == 0);
    CHECK(g_notify_count == 1 && !strcmp(g_notice_title, "net-ldn") &&
          !strcmp(g_notice_text, "1/5/hello/169.254.1.2/47350/2/true/nil"));
    CHECK(fake_ldn_on == 1 && fake_ldn_sends == 2 && fake_ldn_closed == 1);
    CHECK(fake_ldn_dst_ip[0] == 0xFFFFFFFFu && fake_ldn_dst_port[0] == 47350);
    CHECK(fake_ldn_dst_ip[1] == 0x7F000001u && fake_ldn_dst_port[1] == 1234);
    ldn_leave_on_read = true;
    runtime_mods_frame(0.016f);
    CHECK(!ldn_connected && !strcmp(g_notice_text, "false/true/"));
    ldn_leave_on_read = false;
    ldn_compensation = 0;
    ldn_connected = true;
    runtime_mods_frame(0.016f);
    CHECK(!strcmp(g_notice_text, "true/false/169.254.1.1"));
    rm_net_ldn_bind(NULL);
    runtime_mods_frame(0.016f);
    CHECK(!strcmp(g_notice_text, "unbound"));
    CHECK(fake_ldn_on == 1 && fake_ldn_sends == 2 && fake_ldn_closed == 1);
    // The status check above left the ops table unbound; rebind it for the live socket advisory below.
    rm_net_ldn_bind(&ops);
    CHECK(runtime_mods_error_count("net-ldn-test") == 0);

    // A live advisory, including same-owner duplicates and the port returned by open(0).
    static RmMod a = {.id = "test-a"}, b = {.id = "test-b"};
    int h1 = rm_host_net_ldn_open(&a, 0, &port);
    CHECK(h1 == 1 && port == 50002);
    CHECK(rm_host_net_ldn_open(&b, 47350, NULL) == 2);
    CHECK(row_find(diagnostic_rows(0), "rm.manage.no_conflicts"));
    CHECK(!row_find(diagnostic_rows(0), "rm.manage.section.ldn"));  // old/partial backend
    int pending = fake_ldn_qn;
    CHECK(pending == 1);
    RmNetLdnOps with_stats = ops;
    with_stats.traffic = fake_ldn_traffic;
    rm_net_ldn_bind(&with_stats);
    Rows *traffic = diagnostic_rows(0);
    const RmUiRow *tx = row_find(traffic, "rm.manage.traffic.50002.1");
    CHECK(row_find(traffic, "rm.manage.no_conflicts") && row_find(traffic, "rm.manage.section.ldn"));
    CHECK(tx && strstr(tx->title, "test-a #1") && strstr(tx->title, "TX 5000000000 RX 11"));
    CHECK(tx && strstr(tx->help, "Queued 3") && strstr(tx->help, "Peak queued 14") &&
          strstr(tx->help, "Queue full drops 8") && strstr(tx->help, "Truncated reads 2") &&
          strstr(tx->help, "TX 123 B RX 456 B"));
    CHECK(!row_find(traffic, "rm.manage.traffic.47350.2"));
    tx = row_find(diagnostic_rows(2), "rm.manage.traffic.50002.1");
    CHECK(tx && strstr(tx->help, "队列峰值 14") && strstr(tx->help, "截断读取 2"));
    CHECK(rm_host_net_ldn_open(&b, port, NULL) == 3);
    Rows *rows = diagnostic_rows(0);
    const RmUiRow *one = row_find(rows, "rm.manage.ldn.50002.1");
    const RmUiRow *three = row_find(rows, "rm.manage.ldn.50002.3");
    tx = row_find(rows, "rm.manage.traffic.50002.3");
    CHECK(tx && strstr(tx->title, "test-b #3") && strstr(tx->title, "TX 0 RX 0"));
    CHECK(one && strstr(one->title, "test-a") && strstr(one->help, "Unicast"));
    CHECK(three && strstr(three->title, "test-b") && strstr(three->title, "50002"));
    CHECK(!row_find(rows, "rm.manage.no_conflicts") && !row_find(rows, "rm.manage.ldn.47350.2"));
    one = row_find(diagnostic_rows(2), "rm.manage.ldn.50002.1");
    CHECK(one && strstr(one->title, "共享 LDN 端口") && strstr(one->help, "单播"));
    CHECK(rm_host_net_ldn_close(&b, 3) == 0);
    CHECK(!row_find(diagnostic_rows(0), "rm.manage.traffic.50002.3"));
    CHECK(row_find(diagnostic_rows(0), "rm.manage.no_conflicts"));
    CHECK(rm_host_net_ldn_open(&a, port, NULL) == 3);
    three = row_find(diagnostic_rows(0), "rm.manage.ldn.50002.3");
    CHECK(three && strstr(three->title, "test-a"));
    tx = row_find(diagnostic_rows(0), "rm.manage.traffic.50002.3");
    CHECK(tx && strstr(tx->title, "test-a #3") && strstr(tx->title, "TX 0 RX 0"));
    CHECK(rm_host_net_ldn_open(&b, port, NULL) == 4);
    CHECK(row_find(diagnostic_rows(0), "rm.manage.ldn.50002.4"));
    rm_net_ldn_drop_owner(&a);
    rows = diagnostic_rows(0);
    CHECK(row_find(rows, "rm.manage.no_conflicts") && !row_find(rows, "rm.manage.ldn.50002.4"));
    rm_net_ldn_drop_owner(&b);
    CHECK(fake_ldn_closed == 6);
    CHECK(!row_find(diagnostic_rows(0), "rm.manage.section.ldn"));
    CHECK(fake_ldn_qn == pending && fake_ldn_sends == 2);  // diagnostics never consumed or submitted a packet
    stop();
    rm_net_ldn_bind(NULL);
}

static void test_wasm_net_ldn(void) {
    printf("\n== WASM virtual UDP: bound port, sender and unicast reply ==\n");
    const RmNetLdnOps ops = {fake_ldn_open, fake_ldn_sendto, fake_ldn_recvfrom, fake_ldn_close, fake_ldn_own_ip, fake_ldn_broadcast_ip};
    fake_ldn_on = fake_ldn_closed = fake_ldn_sends = 0;
    fake_ldn_q[0].len = 0; // a zero-byte datagram still has a sender
    fake_ldn_qn = 1;
    rm_net_ldn_bind(&ops);
    mod("wasm-ldn", "kind = wasm\nwasm = mod.wasm\n", "");
    const char *ids[] = {"wasm-ldn"};
    g_notify_count = 0;
    start(ids, 1);
    printf("wasm-ldn: loaded=%d failed=%d opened=%d sends=%d closed=%d err=%s\n",
           runtime_mods_loaded_count(), runtime_mods_failed_count(), fake_ldn_on, fake_ldn_sends,
           fake_ldn_closed, runtime_mods_last_init_error());
    CHECK(runtime_mods_loaded_count() == 1 && runtime_mods_failed_count() == 0);
    CHECK(g_notify_count == 1 && !strcmp(g_notice_title, "wasm-ldn") && !strcmp(g_notice_text, "ok"));
    CHECK(runtime_mods_error_count("wasm-ldn") == 0);
    CHECK(fake_ldn_on == 2 && fake_ldn_sends == 2 && fake_ldn_closed == 2 && !fake_ldn_qn);
    CHECK(fake_ldn_dst_ip[0] == 0xFFFFFFFFu && fake_ldn_dst_port[0] == 50001);
    CHECK(fake_ldn_dst_ip[1] == 0xA9FE0102u && fake_ldn_dst_port[1] == 47350);
    stop();
    rm_net_ldn_bind(NULL);
}

static void test_proxy_api(void) {
    printf("\n== proxy_*: proxy model API (headless: create/model/destroy + pending ready) ==\n");
    const char *ids[] = {"proxy-api-test"};
    g_notify_count = 0;
    g_notice_title[0] = g_notice_text[0] = 0;
    start(ids, 1);
    printf("proxy-api: loaded=%d failed=%d err=%s notify=%d '%s/%s' errors=%d\n", runtime_mods_loaded_count(),
           runtime_mods_failed_count(), runtime_mods_last_init_error(), g_notify_count, g_notice_title, g_notice_text,
           runtime_mods_error_count("proxy-api-test"));
    CHECK(runtime_mods_loaded_count() == 1 && runtime_mods_failed_count() == 0);
    CHECK(g_notify_count == 1 && !strcmp(g_notice_title, "proxy-api") &&
          !strcmp(g_notice_text, "1/true/false/nil/nil/true/1/true"));
    CHECK(runtime_mods_error_count("proxy-api-test") == 0);
    stop();
}

static void test_call_point_api(void) {
    printf("\n== call_point: call a named game point (original bypass hook path / hooked path) ==\n");
    g_original_calls = 0;
    const char *ids[] = {"call-point-test"};
    g_notify_count = 0;
    g_notice_title[0] = g_notice_text[0] = 0;
    start(ids, 1);
    Cpu c;
    memset(&c, 0, sizeof c);
    c.r[13] = 0x10000000u;
    g_cur_cpu = &c;
    runtime_mods_frame(0.016f);
    g_cur_cpu = NULL;
    printf("call-point: loaded=%d failed=%d err=%s notify=%d '%s/%s' originals=%d errors=%d\n", runtime_mods_loaded_count(),
           runtime_mods_failed_count(), runtime_mods_last_init_error(), g_notify_count, g_notice_title, g_notice_text,
           g_original_calls, runtime_mods_error_count("call-point-test"));
    CHECK(runtime_mods_loaded_count() == 1 && runtime_mods_failed_count() == 0);
    CHECK(g_notify_count == 1 && !strcmp(g_notice_title, "call-point") &&
          !strcmp(g_notice_text, "43981/nil/7/nil/nil/nil"));
    CHECK(g_original_calls == 1);
    CHECK(runtime_mods_error_count("call-point-test") == 0);
    stop();
}

static void test_guest_call_raw(void) {
    printf("\n== raw full-frame guest call: r/stack/VFP, 64-bit pair, struct, >8 args, original bypass ==\n");
    // Direct host raw call: caller stack region (12 stack words, 64-bit pair, guest struct, VFP), large stack via
    // guest-arena scratch (> 4096 words), and validation errors that leave the output untouched.
    // Start the host first so the guest-arena vector belongs to a live host (runtime_mods_scan resets an unstarted
    // host, which would strand an arena vector allocated before init).
    start(NULL, 0);
    Cpu c;
    memset(&c, 0, sizeof c);
    c.r[13] = 0x12018000u;
    g_cur_cpu = &c;
    for (int i = 0; i < 12; i++) ST32(0x12010000u + 4u * (uint32_t)i, 0xAA000000u + (uint32_t)i);
    ST32(0x10000F00u, 0x100u);
    ST32(0x10000F04u, 0x200u);
    uint32_t st[12] = {0x10, 0x20, 0x30, 0x40, 0x1005, 0x06, 0x07, 0x08, 0x09, 0x0A, 0x0B, 0x0C};
    uint32_t vin[64] = {0};
    vin[0] = 0x3FC00000u;
    vin[1] = 0x40200000u;
    vin[2] = 0x40400000u;
    vin[4] = 0;
    vin[5] = 0x40208000u;
    vin[32] = 0x12345678u;
    RmGuestCallRawV1 in;
    RmGuestResultRawV1 out;
    memset(&in, 0, sizeof in);
    in.size = (uint32_t)sizeof in;
    in.version = RM_GUEST_RAW_VERSION;
    in.addr = 0x4FAFC4u;
    in.r[0] = 1;
    in.r[1] = 2;
    in.r[2] = 0x10000F00u;
    in.r[3] = 4;
    in.stack = st;
    in.stack_words = 12;
    memcpy(in.v, vin, sizeof vin);
    int runs0 = g_fixture_runs;
    memset(&out, 0, sizeof out);
    out.size = (uint32_t)sizeof out;
    out.version = RM_GUEST_RAW_VERSION;
    CHECK(rm_host_guest_call_raw(NULL, &in, &out) == 0);
    CHECK(g_fixture_runs == runs0 + 1);
    CHECK(out.r[0] == 0x11u && out.r[1] == 0x22u && out.r[2] == 0x30Cu && out.r[3] == 0x7Bu);
    CHECK(out.r12 == 0x12121005u && out.fpscr == 0x03000006u);
    CHECK(out.v[0] == 0x40E00000u && out.v[3] == 0x40B00000u && out.v[4] == 0 && out.v[5] == 0x40308000u);
    CHECK(out.v[32] == 0xEDCBA987u && out.v[63] == 0xC0DE0007u);
    CHECK(LD32(0x10000F08u) == 0x11u && LD32(0x10000F0Cu) == 0x22u);
    for (int i = 0; i < 12; i++)
        CHECK(LD32(0x12010000u + 4u * (uint32_t)i) == 0xAA000000u + (uint32_t)i);  // caller stack restored
    uint32_t *big = calloc(5000, sizeof *big);
    CHECK(big != NULL);
    if (big) {
        memcpy(big, st, sizeof st);
        in.stack = big;
        in.stack_words = 5000;  // > RM_GUEST_RAW_STACK_INLINE_WORDS: arena scratch with 32 KiB headroom
        memset(&out, 0, sizeof out);
        out.size = (uint32_t)sizeof out;
        out.version = RM_GUEST_RAW_VERSION;
        runs0 = g_fixture_runs;
        CHECK(rm_host_guest_call_raw(NULL, &in, &out) == 0);
        CHECK(g_fixture_runs == runs0 + 1);
        CHECK(out.r[0] == 0x11u && out.r[1] == 0x22u && out.r[2] == 0x30Cu && out.r[3] == 0x7Bu);
        CHECK(out.r12 == 0x12121005u && out.fpscr == 0x03000006u);
        CHECK(out.v[0] == 0x40E00000u && out.v[32] == 0xEDCBA987u && out.v[63] == 0xC0DE0007u);
        for (int i = 0; i < 12; i++)
            CHECK(LD32(0x12010000u + 4u * (uint32_t)i) == 0xAA000000u + (uint32_t)i);  // arena path leaves stack alone
        free(big);
    }
    in.stack = st;
    in.stack_words = 12;
    out.r[0] = 0xDEADBEEFu;
    RmGuestCallRawV1 bad = in;
    bad.version = 2;
    CHECK(rm_host_guest_call_raw(NULL, &bad, &out) < 0 && out.r[0] == 0xDEADBEEFu);
    CHECK(strstr(rm_host_last_error(), "input version") != NULL);
    bad = in;
    bad.size--;
    CHECK(rm_host_guest_call_raw(NULL, &bad, &out) < 0 && strstr(rm_host_last_error(), "input size") != NULL);
    bad = in;
    bad.flags = 2;
    CHECK(rm_host_guest_call_raw(NULL, &bad, &out) < 0 && strstr(rm_host_last_error(), "unsupported flags") != NULL);
    bad = in;
    bad.reserved = 1;
    CHECK(rm_host_guest_call_raw(NULL, &bad, &out) < 0 && strstr(rm_host_last_error(), "reserved") != NULL);
    bad = in;
    bad.addr = 0xDEADBEEFu;
    CHECK(rm_host_guest_call_raw(NULL, &bad, &out) < 0 && strstr(rm_host_last_error(), "recompiled function entry") != NULL);
    bad = in;
    bad.stack_words = RM_GUEST_RAW_MAX_STACK_WORDS + 1;
    CHECK(rm_host_guest_call_raw(NULL, &bad, &out) < 0 && strstr(rm_host_last_error(), "exceeds the bound") != NULL);
    bad = in;
    bad.stack = NULL;
    CHECK(rm_host_guest_call_raw(NULL, &bad, &out) < 0 && strstr(rm_host_last_error(), "stack pointer is NULL") != NULL);
    RmGuestResultRawV1 badout = out;
    badout.version = 2;
    CHECK(rm_host_guest_call_raw(NULL, &in, &badout) < 0 && strstr(rm_host_last_error(), "output version") != NULL);
    badout = out;
    badout.size--;
    CHECK(rm_host_guest_call_raw(NULL, &in, &badout) < 0 && strstr(rm_host_last_error(), "output size") != NULL);
    CHECK(rm_host_guest_call_raw(NULL, NULL, &out) < 0 && strstr(rm_host_last_error(), "input and output frames required") != NULL);
    g_cur_cpu = NULL;
    CHECK(rm_host_guest_call_raw(NULL, &in, &out) < 0 && strstr(rm_host_last_error(), "game thread") != NULL);
    CHECK(out.r[0] == 0xDEADBEEFu);
    // Lua fixture: hooks see the raw call (BEFORE changes r0), call_point_raw defaults to original (bypass), explicit
    // overrides, guest struct + 64-bit pair + VFP round-trip, and error paths.
    g_notify_count = 0;
    g_notice_title[0] = g_notice_text[0] = 0;
    const char *ids[] = {"guest-raw-test"};
    start(ids, 1);
    CHECK(runtime_mods_loaded_count() == 1 && runtime_mods_failed_count() == 0);
    Cpu c2;
    memset(&c2, 0, sizeof c2);
    c2.r[13] = 0x12018000u;
    g_cur_cpu = &c2;
    g_original_calls = 0;
    g_fixture_runs = 0;
    runtime_mods_frame(0.016f);
    g_cur_cpu = NULL;
    printf("guest-raw: notify=%d title='%s' text='%s' originals=%d runs=%d errors=%d\n", g_notify_count, g_notice_title,
           g_notice_text, g_original_calls, g_fixture_runs, runtime_mods_error_count("guest-raw-test"));
    const char *exp = "bad=0/111/11/12121005/3000006/40e00000/40b00000/40308000/edcba987/c0de0007/17/34/2";
    CHECK(g_notify_count == 1 && !strcmp(g_notice_title, "guest-raw"));
    CHECK(!strcmp(g_notice_text, exp));
    CHECK(g_original_calls == 4);
    CHECK(g_fixture_runs == 4);
    CHECK(runtime_mods_error_count("guest-raw-test") == 0);
    stop();
}

static void test_hook_frame_ext(void) {
    printf("\n== hook call frame: extended stack args, VFP words, r1-r3 results, repeated next ==\n");
    const char *ids[] = {"frame-test"};
    g_notify_count = 0;
    g_notice_title[0] = g_notice_text[0] = 0;
    ST32(0x10000010u, 0xABCD1234u);
    ST32(0x10000014u, 0);
    start(ids, 1);
    CHECK(runtime_mods_loaded_count() == 1 && runtime_mods_failed_count() == 0);
    Cpu c;
    memset(&c, 0, sizeof c);
    c.r[13] = 0x12018000u;
    g_cur_cpu = &c;
    g_original_calls = 0;
    g_fixture_runs = 0;
    runtime_mods_frame(0.016f);
    g_cur_cpu = NULL;
    uint32_t hr = hit_call(5, 3, 2);
    printf("frame-hook: notify=%d '%s' hit=%u originals=%d runs=%d errors=%d\n", g_notify_count, g_notice_text, hr,
           g_original_calls, g_fixture_runs, runtime_mods_error_count("frame-test"));
    CHECK(g_notify_count == 1 && !strcmp(g_notice_title, "frame-hook"));
    CHECK(!strncmp(g_notice_text, "bad=0/", 6));
    CHECK(strstr(g_notice_text, "/1011/122/130c/1007c/12122005/3000006/40900000/40d00000/0/40308000/edcba987/deadbeef") != NULL);
    CHECK(hr == 23);
    CHECK(g_original_calls == 2);
    CHECK(g_fixture_runs == 1);
    CHECK(LD32(0x10000010u) == 0xABCD1234u && LD32(0x10000014u) == 0x55u);
    CHECK(runtime_mods_error_count("frame-test") == 0);
    stop();
}

static const char *LUA_TOUCH_BUTTONS =
    "local h,e = rm.touch_button_add{ id='tb1', label='Test A', x=0.25, y=0.5, size=0.12, opacity=0.8, buttons='A' }\n"
    "if not h then error(tostring(e)) end\n"
    "local hw,we = rm.touch_button_add{ label='Wheel hit', x=0.5, y=0.5, size=0.2, visible=false, hit=true, buttons='' }\n"
    "if not hw then error(tostring(we)) end\n"
    "local hd,de = rm.touch_button_add{ label='Display', x=0.9, y=0.9, size=0.1, hit=false, buttons='' }\n"
    "if not hd then error(tostring(de)) end\n"
    "local bad = rm.touch_button_add{ label='bad', buttons='NOPE' }\n"
    "local setok = rm.touch_button_set(h, { x = 0.30, buttons = 'X+A' })\n"
    "local frames, lx, ly = 0, -1, -1\n"
    "rm.event('host.frame', function()\n"
    "  frames = frames + 1\n"
    "  local s = rm.touch_button_state(hw)\n"
    "  local sh = rm.touch_button_state(h)\n"
    "  if s and s.down then\n"
    "    if s.pressed or s.x ~= lx or s.y ~= ly then\n"
    "      lx, ly = s.x, s.y\n"
    "      rm.notify('touch-button', table.concat({tostring(s.pressed), tostring(s.pointers), string.format('%.2f', s.x), string.format('%.2f', s.y), string.format('%.2f', s.dx), string.format('%.2f', s.dy), tostring(s.inside), tostring(s.hit), tostring(s.visible)}, '/'))\n"
    "    end\n"
    "  elseif s and (s.released or s.canceled) then\n"
    "    rm.notify('touch-button-up', (s.released and 'released' or 'canceled') .. '/' .. tostring(s.pointers) .. '/' .. tostring(s.down))\n"
    "  end\n"
    "  if sh and sh.pressed then rm.notify('touch-button-h', table.concat({tostring(sh.down), tostring(sh.pointers), tostring(sh.hit), tostring(sh.visible), tostring(bad == nil), tostring(setok == true)}, '/')) end\n"
    "  if frames == 5 then\n"
    "    local rmok = rm.touch_button_remove(hd)\n"
    "    local gone = rm.touch_button_state(hd) == nil\n"
    "    local after = rm.touch_button_remove(hd)\n"
    "    rm.notify('touch-button-rm', tostring(rmok) .. '/' .. tostring(gone) .. '/' .. tostring(after == nil))\n"
    "  end\n"
    "end)\n"
    "rm.log('info', 'touch-button fixture loaded h='..tostring(h)..' hw='..tostring(hw)..' hd='..tostring(hd))\n";

static const char *LUA_TOUCH_STREAM =
    "rm.event('host.frame', function()\n"
    "  local pts = rm.touch_points()\n"
    "  local evs = rm.touch_events(32)\n"
    "  if #evs > 0 or #pts > 0 then\n"
    "    local p = pts[1]\n"
    "    local e = evs[1]\n"
    "    local ps = p and (p.source .. ':' .. string.format('%.2f', p.x) .. ':' .. string.format('%.2f', p.dx)) or '-'\n"
    "    local es = e and (e.phase .. ':' .. e.source .. ':' .. string.format('%.2f', e.dy)) or '-'\n"
    "    rm.notify('touch-stream', tostring(#pts) .. '/' .. tostring(#evs) .. '/' .. ps .. '/' .. es)\n"
    "  end\n"
    "end)\n"
    "rm.log('info', 'touch-stream fixture loaded')\n";

static const char *LUA_ASPECT43 =
    "rm.log('info', 'aspect43 fixture loaded')\n";

static void test_startup_aspect(void) {
    printf("\n== manifest startup_aspect: 4:3 picture request before config/renderer ==\n");
    mod("aspect43-test", "startup_aspect = 4:3", LUA_ASPECT43);
    mod("touch-button-test", "", LUA_TOUCH_BUTTONS);
    mod("touch-stream-test", "", LUA_TOUCH_STREAM);
    put("enabled.txt", "aspect43-test\n");
    float a = runtime_mods_startup_aspect();
    printf("startup_aspect: %.4f (expected 1.3333)\n", a);
    CHECK(fabsf(a - 4.0f / 3.0f) < 0.001f);
    const char *ids[] = {"aspect43-test"};
    start(ids, 1);
    CHECK(runtime_mods_loaded_count() == 1 && runtime_mods_failed_count() == 0);
    stop();
    mod("aspect-bad", "startup_aspect = 16:0", "rm.log('info', 'bad')\n");
    put("enabled.txt", "aspect-bad\n# off: aspect43-test\n");
    a = runtime_mods_startup_aspect();
    CHECK(a == 0.0f);
    const char *bad[] = {"aspect-bad"};
    start(bad, 1);
    printf("aspect-bad: loaded=%d failed=%d err=%s\n", runtime_mods_loaded_count(), runtime_mods_failed_count(),
           runtime_mods_last_init_error());
    CHECK(runtime_mods_failed_count() == 1 && strstr(runtime_mods_last_init_error(), "startup_aspect"));
    stop();
}

static void test_touch_button_api(void) {
    printf("\n== touch_button_* + touch stream: trajectory, edges, hit/visible, raw stream, owner cleanup ==\n");
    touch_buttons_reset_all();
    touch_track_reset();
    const char *ids[] = {"touch-button-test", "touch-stream-test"};
    g_notify_count = 0;
    g_notice_title[0] = g_notice_text[0] = 0;
    start(ids, 2);
    printf("touch-button: loaded=%d failed=%d count=%d err=%s\n", runtime_mods_loaded_count(), runtime_mods_failed_count(),
           touch_buttons_count(), runtime_mods_last_init_error());
    CHECK(runtime_mods_loaded_count() == 2 && runtime_mods_failed_count() == 0);
    CHECK(touch_buttons_count() == 3);  // h, hw (invisible hit), hd (display-only)
    // Wheel-style drag: press on invisible hit area, move out, release.
    CHECK(touch_buttons_finger_down(7, 0.5f, 0.5f, 16.f / 9.f));
    runtime_mods_frame(0.016f);  // frame 1
    printf("touch-button: f1 notify=%d '%s/%s'\n", g_notify_count, g_notice_title, g_notice_text);
    CHECK(g_notify_count == 1 && !strcmp(g_notice_title, "touch-button") &&
          !strcmp(g_notice_text, "true/1/0.50/0.50/0.00/0.00/true/true/false"));
    CHECK(touch_buttons_finger_motion(7, 0.6f, 0.4f, 16.f / 9.f));
    runtime_mods_frame(0.016f);  // frame 2
    CHECK(g_notify_count == 2 && !strcmp(g_notice_text, "false/1/0.60/0.40/0.18/-0.10/false/true/false"));
    CHECK(touch_buttons_finger_up(7, 0.6f, 0.4f, 16.f / 9.f, false));
    runtime_mods_frame(0.016f);  // frame 3
    CHECK(g_notify_count == 3 && !strcmp(g_notice_title, "touch-button-up") && !strcmp(g_notice_text, "released/0/false"));
    // h: moved to x=.30 + X+A; display-only hd is not hittable.
    CHECK(touch_buttons_finger_down(8, 0.30f, 0.5f, 16.f / 9.f));
    runtime_mods_frame(0.016f);  // frame 4
    CHECK(g_notify_count == 4 && !strcmp(g_notice_title, "touch-button-h") && !strcmp(g_notice_text, "true/1/true/true/true/true"));
    CHECK((touch_buttons_bits() & ((1ull << BTN_X) | (1ull << BTN_A))) == ((1ull << BTN_X) | (1ull << BTN_A)));
    CHECK(!touch_buttons_finger_down(9, 0.9f, 0.9f, 16.f / 9.f));  // hit=false
    touch_buttons_reset_input();  // cancel held h
    runtime_mods_frame(0.016f);  // frame 5: hd removed (touch-button-rm)
    printf("touch-button: f5 notify=%d '%s/%s' count=%d\n", g_notify_count, g_notice_title, g_notice_text,
           touch_buttons_count());
    CHECK(!strcmp(g_notice_title, "touch-button-rm") && !strcmp(g_notice_text, "true/true/true"));
    CHECK(touch_buttons_count() == 2);
    CHECK(touch_buttons_bits() == 0);
    // Raw stream (fixture polls rm.touch_points / rm.touch_events every frame).
    touch_track_event(TOUCH_SRC_MOUSE, 0, TOUCH_PHASE_DOWN, 0.2f, 0.3f, 16.f / 9.f);
    runtime_mods_frame(0.016f);  // frame 6
    printf("touch-stream: f6 notify=%d '%s/%s'\n", g_notify_count, g_notice_title, g_notice_text);
    CHECK(!strcmp(g_notice_title, "touch-stream") && !strcmp(g_notice_text, "1/1/mouse:0.20:0.00/down:mouse:0.00"));
    touch_track_event(TOUCH_SRC_MOUSE, 0, TOUCH_PHASE_MOVE, 0.4f, 0.5f, 16.f / 9.f);
    runtime_mods_frame(0.016f);  // frame 7
    CHECK(!strcmp(g_notice_title, "touch-stream") && !strcmp(g_notice_text, "1/1/mouse:0.40:0.36/move:mouse:0.20"));
    touch_track_event(TOUCH_SRC_MOUSE, 0, TOUCH_PHASE_UP, 0.4f, 0.5f, 16.f / 9.f);
    runtime_mods_frame(0.016f);  // frame 8
    CHECK(!strcmp(g_notice_text, "0/1/-/up:mouse:0.20"));
    CHECK(runtime_mods_error_count("touch-button-test") == 0 && runtime_mods_error_count("touch-stream-test") == 0);
    stop();
    CHECK(touch_buttons_count() == 0);  // owner drop on unload
    touch_track_reset();
}

static void test_shader_script_api(void) {
    printf("\n== shader_override/patch/clear: script shader transforms (override, patch, wildcard, chained, clear) ==\n");
    const char *ids[] = {"shader-script-test"};
    g_notify_count = 0;
    g_notice_title[0] = g_notice_text[0] = 0;
    start(ids, 1);
    CHECK(runtime_mods_loaded_count() == 1 && runtime_mods_failed_count() == 0);
    char *out = NULL;
    uint32_t n = 0;
    const char *src = "color = vec4(1.0); // TAG TAG";
    int r = rm_render_transform_glsl(1, 0x11111111u, 0x55, src, (uint32_t)strlen(src), &out, &n);
    const char *want = "color = vec4(0.0); // OK OK";
    printf("shader-script: patch+wildcard r=%d n=%u out='%s' want='%s'\n", r, n, out ? out : "(null)", want);
    CHECK(r == 1 && out && n == strlen(want) && !memcmp(out, want, n));
    free(out); out = NULL;
    r = rm_render_transform_glsl(1, 0x33333333u, 0x66, "TAG", 3, &out, &n);
    CHECK(r == 1 && out && n == 2 && !memcmp(out, "OK", 2));
    free(out); out = NULL;
    r = rm_render_transform_glsl(0, 0x22222222u, 0x77, "old", 3, &out, &n);
    const char *ov = "void main(){return;}";
    printf("shader-script: override r=%d n=%u out='%s'\n", r, n, out ? out : "(null)");
    CHECK(r == 1 && out && n == strlen(ov) && !memcmp(out, ov, n));
    free(out); out = NULL;
    CHECK(rm_render_transform_glsl(0, 0x11111111u, 0x88, "x", 1, &out, &n) == 0);
    CHECK(rm_render_transform_glsl(1, 0x44444444u, 0x99, "nothing", 7, &out, &n) == 0);
    CHECK(rm_render_transform_glsl(1, 0x11111111u, 0xaa, "nomatch", 7, &out, &n) == 0);
    runtime_mods_frame(0.016f);
    printf("shader-script: notify=%d '%s/%s' errors=%d\n", g_notify_count, g_notice_title, g_notice_text,
           runtime_mods_error_count("shader-script-test"));
    CHECK(g_notify_count == 1 && !strcmp(g_notice_title, "shader-script") &&
          !strcmp(g_notice_text, "1/2/3/nil/nil/nil/true/nil/nil"));
    CHECK(rm_render_transform_glsl(1, 0x11111111u, 0xbb, "color = vec4(1.0); // TAG", 26, &out, &n) == 0);
    CHECK(rm_render_transform_glsl(0, 0x22222222u, 0xcc, "old", 3, &out, &n) == 0);
    CHECK(runtime_mods_error_count("shader-script-test") == 0);
    stop();
}

static void test_render_api(void) {
    printf("\n== native render/shader interface: rm_native_render_v1 helpers and error paths ==\n");
    const RmNativeRenderV1 *r = rm_native_render_v1();
    CHECK(r && r->size == sizeof *r && r->abi == RM_RENDER_API_VERSION);
    CHECK(r->shader_transform_add && r->shader_transform_remove && r->route_hook && r->route_unhook && r->nvn_args);
    CHECK(r->shader_transform_add(NULL, NULL, NULL) == -1);
    CHECK(r->shader_transform_remove(NULL, 1) == -1);
    CHECK(r->route_hook(NULL, "nvnCommandBufferDrawElements", NULL, NULL) == -1);
    CHECK(r->route_unhook(NULL, "nvnCommandBufferDrawElements") == -1);
    CHECK(r->nvn_args(NULL, "i", NULL, NULL) == -1);
    uint64_t x[16];
    float f[8];
    struct Cpu cpu;
    memset(&cpu, 0, sizeof cpu);
    cpu.r[3] = 0x12345678u;
    cpu.v.f[2] = 2.5f;
    CHECK(r->arg_u32(&cpu, 3) == 0x12345678u && r->arg_u32(NULL, 3) == 0 && r->arg_u32(&cpu, 99) == 0);
    CHECK(r->arg_f32(&cpu, 2) == 2.5f && r->arg_f32(NULL, 0) == 0.0f);
    r->ret_u32(&cpu, 0xabcdef01u);
    CHECK(cpu.r[0] == 0xabcdef01u);
    r->ret_u64(&cpu, 0x1122334455667788ull);
    CHECK(cpu.r[0] == 0x55667788u && cpu.r[1] == 0x11223344u);
    r->ret_f32(&cpu, 1.25f);
    CHECK(cpu.v.f[0] == 1.25f);
    r->ret_u32(NULL, 1); r->ret_u64(NULL, 1); r->ret_f32(NULL, 1.0f);  // must be safe no-ops
    char *out = NULL;
    uint32_t olen = 0;
    CHECK(rm_render_transform_glsl(RM_SHADER_FRAGMENT, 0x1234, 0x55, "void main(){}", 13, &out, &olen) == 0 && !out);
    rm_render_bind_nvn_args(fake_nvn_args_bridge);
    memset(x, 0, sizeof x);
    memset(f, 0, sizeof f);
    CHECK(r->nvn_args(&cpu, "iiifl", x, f) == 0 && x[0] == 11 && x[1] == 22 && x[2] == 0x1234 &&
          x[3] == 0x1122334455667788ull && f[0] == 1.5f);
    rm_render_bind_nvn_args(NULL);
}

static void test_ui_font_api(void) {
    printf("\n== custom UI fonts: rm.ui_font / ui_font_raw / ui_font_use, native export, panel font binding ==\n");
    const RmNativeUiFontV1 *nf = rm_native_ui_font_v1();
    CHECK(nf && nf->abi == 1 && nf->size >= sizeof *nf && nf->load_asset && nf->load_builtin && nf->load_memory && nf->use);
    CHECK(nf && nf->load_asset(NULL, "x.ttf", 12, NULL) != 0 && nf->use(NULL, 0) != 0);
    RmUiFontOps ops = {fake_font_add, fake_font_builtin, fake_font_push, fake_font_pop, fake_font_error};
    rm_ui_font_bind(&ops);
    const char *ids[] = {"ui-font-test"};
    g_notify_count = 0;
    g_notice_title[0] = g_notice_text[0] = 0;
    start(ids, 1);
    printf("ui-font: loaded=%d failed=%d err=%s notify=%d '%s/%s' panels=%d font=%d errors=%d\n",
           runtime_mods_loaded_count(), runtime_mods_failed_count(), runtime_mods_last_init_error(), g_notify_count,
           g_notice_title, g_notice_text, runtime_mods_ui_panel_count(), runtime_mods_ui_panel_font(0),
           runtime_mods_error_count("ui-font-test"));
    CHECK(runtime_mods_loaded_count() == 1 && runtime_mods_failed_count() == 0);
    CHECK(g_notify_count == 1 && !strcmp(g_notice_title, "ui-font") && !strcmp(g_notice_text, "3/4/true"));
    CHECK(runtime_mods_ui_panel_count() == 1 && runtime_mods_ui_panel_font(0) == 3);
    CHECK(runtime_mods_error_count("ui-font-test") == 0);
    stop();
    rm_ui_font_bind(NULL);
}

static void test_mhgu_weapon_type(void) {
    printf("\n== mhgu weapon_type: new type + style + weapon under type all named 测试; icon/kind/base/style inheritance ==\n");
    setup_fake_player();
    g_notify_count = 0; g_notice_title[0] = 0; g_notice_text[0] = 0;
    const char *ids[] = {"registry-type"};
    start(ids, 1);
    printf("weapon_type: loaded=%d failed=%d err=%s notice=%s\n", runtime_mods_loaded_count(), runtime_mods_failed_count(),
           runtime_mods_last_init_error(), g_notice_text);
    CHECK(runtime_mods_loaded_count() == 1 && runtime_mods_failed_count() == 0);
    CHECK(g_notify_count == 1 && !strcmp(g_notice_title, "wtype"));
    CHECK(!strcmp(g_notice_text, "测试|测试|testreg:type|16|14|0x67|0x7f71|GUI\\testreg\\icon|200|200|testreg:style|testreg:style|5|true|2|2"));
    CHECK(runtime_mods_error_count("registry-type") == 0);
    stop();
}

static void test_mhgu_content_ids(void) {
    printf("\n== mhgu global content IDs: cross-mod piece/icon claims, conflict error, auto allocation, release ==\n");
    setup_fake_player();
    g_notify_count = 0; g_notice_title[0] = 0; g_notice_text[0] = 0;
    const char *ab[] = {"registry-id-a", "registry-id-b"};
    start(ab, 2);
    printf("ids clash: loaded=%d failed=%d err=%s notice=%s\n", runtime_mods_loaded_count(), runtime_mods_failed_count(),
           runtime_mods_last_init_error(), g_notice_text);
    CHECK(runtime_mods_loaded_count() == 1 && runtime_mods_failed_count() == 1);
    CHECK(strstr(runtime_mods_last_init_error(), "0x7f40") != NULL);
    CHECK(strstr(runtime_mods_last_init_error(), "already claimed") != NULL);
    CHECK(runtime_mods_conflicts_count(RM_CONFLICT_CONTENT_CLAIM) == 1);
    {
        Rows cb = {0};
        rm_ui_rows(RM_UI_PAGE_MANAGE, 0, collect, &cb);
        const RmUiRow *cf = row_find(&cb, "rm.manage.conflict.0");
        CHECK(cf && strstr(cf->title, "content claim conflict") && strstr(cf->title, "already claimed by") &&
              strstr(cf->title, "registry-id-a") && strstr(cf->title, "registry-id-b"));
    }
    CHECK(g_notify_count == 1 && !strcmp(g_notice_title, "regid"));
    CHECK(strstr(g_notice_text, "a id=0x7f40 icon=128") != NULL);
    stop();
    g_notify_count = 0; g_notice_text[0] = 0;
    const char *b[] = {"registry-id-b"};
    start(b, 1);
    printf("ids released: loaded=%d failed=%d notice=%s\n", runtime_mods_loaded_count(), runtime_mods_failed_count(), g_notice_text);
    CHECK(runtime_mods_loaded_count() == 1 && runtime_mods_failed_count() == 0);
    CHECK(g_notify_count == 1 && strstr(g_notice_text, "b id=0x7f40") != NULL);
    stop();
    ST32(0x12010020u, 0); ST32(0x12010024u, 0);
    const char *aa[] = {"registry-auto-a", "registry-auto-b"};
    start(aa, 2);
    printf("ids auto: loaded=%d failed=%d a=0x%x b=0x%x\n", runtime_mods_loaded_count(), runtime_mods_failed_count(),
           LD32(0x12010020u), LD32(0x12010024u));
    CHECK(runtime_mods_loaded_count() == 2 && runtime_mods_failed_count() == 0);
    CHECK(LD32(0x12010020u) == 0x7f00u && LD32(0x12010024u) == 0x7f01u);
    stop();
    ST32(0x12010020u, 0);
    const char *a1[] = {"registry-auto-a"};
    start(a1, 1);
    CHECK(runtime_mods_loaded_count() == 1 && LD32(0x12010020u) == 0x7f00u);
    stop();
}

static void test_mhgu_range_limits(void) {
    printf("\n== mhgu auto ranges: weapon 0x7f00..0xfffe, metadata 0x7000..0xffff; explicit 0xffff, boundary rejections, release ==\n");
    setup_fake_player();
    g_notify_count = 0; g_notice_title[0] = 0; g_notice_text[0] = 0;
    const char *ids[] = {"registry-range"};
    start(ids, 1);
    printf("range: loaded=%d failed=%d err=%s notice=%s\n", runtime_mods_loaded_count(), runtime_mods_failed_count(),
           runtime_mods_last_init_error(), g_notice_text);
    CHECK(runtime_mods_loaded_count() == 1 && runtime_mods_failed_count() == 0);
    CHECK(g_notify_count == 1 && !strcmp(g_notice_title, "regrange"));
    CHECK(strstr(g_notice_text, "ranges=7f00-fffe/7000-ffff") != NULL);
    CHECK(strstr(g_notice_text, "fill=256/4096") != NULL);
    CHECK(strstr(g_notice_text, "explicit=true/true") != NULL);
    CHECK(strstr(g_notice_text, "item=0x8000") != NULL);
    CHECK(strstr(g_notice_text, "w=0x8000") != NULL);
    CHECK(strstr(g_notice_text, "hi=true icon256=true style9=false") != NULL);
    stop();
    /* claims released: existing auto tests start again at 0x7f00 / 0x7000 */
    g_notify_count = 0; g_notice_text[0] = 0;
    const char *a[] = {"registry-auto-a"};
    start(a, 1);
    CHECK(runtime_mods_loaded_count() == 1 && LD32(0x12010020u) == 0x7f00u);
    stop();
}

static void test_mhgu_audio_pack(void) {
    printf("\n== mhgu audio/voice pack manifest: slot/target duplicates rejected, valid pack registered ==\n");
    setup_fake_player();
    g_notify_count = 0; g_notice_text[0] = 0;
    const char *bad[] = {"registry-audio-bad"};
    start(bad, 1);
    printf("audio-bad: loaded=%d failed=%d err=%s\n", runtime_mods_loaded_count(), runtime_mods_failed_count(), runtime_mods_last_init_error());
    CHECK(runtime_mods_loaded_count() == 0 && runtime_mods_failed_count() == 1);
    CHECK(strstr(runtime_mods_last_init_error(), "audio target") != NULL);
    CHECK(strstr(runtime_mods_last_init_error(), "duplicated") != NULL);
    stop();
}

static void test_u28a_catalog_content32(void) {
    printf("\n== U28a catalog-only 32-bit content IDs: 8 kinds claim/meta/list/alloc/instances, guest-bound rejects, conflict/release, mhgu limit ==\n");
    setup_fake_player();
    g_notify_count = 0; g_notice_title[0] = 0; g_notice_text[0] = 0;
    ST32(0x12010080u, 0);
    mod("registry-u28a", "", LUA_U28A_CATALOG);
    put_file("registry-u28a/lib/content.lua", "sdk/runtime-mod/lib/content.lua");
    put_file("registry-u28a/lib/registry.lua", "sdk/runtime-mod/lib/registry.lua");
    put_file("registry-u28a/lib/mhgu.lua", "sdk/runtime-mod/lib/mhgu.lua");
    const char *ids[] = {"registry-u28a"};
    start(ids, 1);
    printf("u28a: loaded=%d failed=%d err=%s notices=%d/%s/%s errors=%d mark=%u\n", runtime_mods_loaded_count(),
           runtime_mods_failed_count(), runtime_mods_last_init_error(), g_notify_count, g_notice_title, g_notice_text,
           runtime_mods_error_count("registry-u28a"), LD32(0x12010080u));
    CHECK(runtime_mods_loaded_count() == 1 && runtime_mods_failed_count() == 0);
    CHECK(g_notify_count == 1 && !strcmp(g_notice_title, "u28a-complete") && !strcmp(g_notice_text, "ok"));
    CHECK(runtime_mods_error_count("registry-u28a") == 0 && LD32(0x12010080u) == 1u);
    // Host-side cross-check (no 0xffff cap): full u32 IDs survive meta get/count/at; a 16-bit-truncated lookup misses.
    const char *owner = NULL, *json = NULL;
    uint32_t atid = 0;
    json = rm_host_content_meta_get("item", 0x10000u, &owner);
    CHECK(json && strstr(json, "\"content_id\":65536") && owner && !strcmp(owner, "registry-u28a"));
    json = rm_host_content_meta_get("item", 0xfffffffeu, &owner);
    CHECK(json && strstr(json, "\"id\":\"u28a:item\"") && strstr(json, "\"n\":4294967294"));
    json = rm_host_content_meta_get("equipment", 0x12345678u, &owner);
    CHECK(json && strstr(json, "\"content_id\":305419896") && strstr(json, "\"id\":\"u28a:mhgu_equip\""));
    json = rm_host_content_meta_get("recipe", 0xabcd1234u, &owner);
    CHECK(json && strstr(json, "\"content_id\":2882343476") && strstr(json, "\"id\":\"u28a:mhgu_recipe\""));
    json = rm_host_content_meta_get("custom", 0xffffffffu, &owner);
    CHECK(json && strstr(json, "u28a:custom:max"));
    CHECK(rm_host_content_meta_get("item", 0xfffeu, &owner) == NULL);
    CHECK(rm_host_content_meta_get("item", 0x1234u, &owner) == NULL);
    CHECK(rm_host_content_meta_count("item") == 3 && rm_host_content_meta_count("equipment") == 2 &&
          rm_host_content_meta_count("trait") == 4 && rm_host_content_meta_count("custom") == 4);
    CHECK(rm_host_content_meta_at("custom", 3, &atid, &owner, &json) == 1 && atid == 0xffffffffu && json &&
          strstr(json, "u28a:custom:max"));
    CHECK(rm_host_content_meta_at("trait", 3, &atid, &owner, &json) == 1 && atid == 0x10000002u);
    // Guest-bound kinds still reject >0xffff at the host helper; 0xffff stays a valid explicit ID (icon_slot is u16
    // 128..65535 since U29: 256..65535 are valid and only 0x10000 is out of range).
    CHECK(rm_host_content_meta_get("weapon_piece", 0x10000u, &owner) == NULL);
    CHECK(rm_host_content_meta_get("style_id", 0x10000u, &owner) == NULL);
    CHECK(rm_host_content_meta_get("model_id", 0x10000u, &owner) == NULL);
    CHECK(rm_host_content_meta_get("weapon_type", 0x10000u, &owner) == NULL);
    CHECK(rm_host_content_meta_get("icon_slot", 0x10000u, &owner) == NULL);
    json = rm_host_content_meta_get("icon_slot", 0xffffu, &owner);
    CHECK(json && strstr(json, "u29:icon16") && owner && !strcmp(owner, "registry-u28a"));
    json = rm_host_content_meta_get("weapon_piece", 0xffffu, &owner);
    CHECK(json && strstr(json, "u28a:wp:ffff") && owner && !strcmp(owner, "registry-u28a"));
    stop();
    // Conflict/used checks with >0xffff IDs: A owns item 0x12345678; B conflicts on item (full ID in error) but the
    // same numeric ID in equipment is a separate namespace; after A unloads, B claims item 0x12345678.
    ST32(0x12010090u, 0);
    mod("u28a-claim-a", "", LUA_U28A_CLAIM_A);
    mod("u28a-claim-b", "", LUA_U28A_CLAIM_B);
    const char *ab[] = {"u28a-claim-a", "u28a-claim-b"};
    g_notify_count = 0; g_notice_title[0] = 0; g_notice_text[0] = 0;
    start(ab, 2);
    printf("u28a claim a+b: loaded=%d failed=%d err=%s notices=%d/%s/%s conflicts=%d claimB=%u errors=%d/%d\n",
           runtime_mods_loaded_count(), runtime_mods_failed_count(), runtime_mods_last_init_error(), g_notify_count,
           g_notice_title, g_notice_text, runtime_mods_conflicts_count(RM_CONFLICT_CONTENT_CLAIM), LD32(0x12010090u),
           runtime_mods_error_count("u28a-claim-a"), runtime_mods_error_count("u28a-claim-b"));
    CHECK(runtime_mods_loaded_count() == 2 && runtime_mods_failed_count() == 0);
    CHECK(g_notify_count == 1 && !strcmp(g_notice_title, "u28a-claim-b") && !strcmp(g_notice_text, "ok"));
    CHECK(runtime_mods_conflicts_count(RM_CONFLICT_CONTENT_CLAIM) >= 1);
    CHECK(LD32(0x12010090u) == 2u);
    json = rm_host_content_meta_get("item", 0x12345678u, &owner);
    CHECK(json && !strcmp(json, "{\"id\":\"u28a:a\"}") && owner && !strcmp(owner, "u28a-claim-a"));
    json = rm_host_content_meta_get("equipment", 0x12345678u, &owner);
    CHECK(json && strstr(json, "u28a:b:equip") && owner && !strcmp(owner, "u28a-claim-b"));
    stop();
    ST32(0x12010090u, 0);
    g_notify_count = 0; g_notice_title[0] = 0; g_notice_text[0] = 0;
    const char *b[] = {"u28a-claim-b"};
    start(b, 1);
    printf("u28a claim b alone: loaded=%d failed=%d err=%s notices=%d/%s/%s conflicts=%d claimB=%u errors=%d\n",
           runtime_mods_loaded_count(), runtime_mods_failed_count(), runtime_mods_last_init_error(), g_notify_count,
           g_notice_title, g_notice_text, runtime_mods_conflicts_count(RM_CONFLICT_CONTENT_CLAIM), LD32(0x12010090u),
           runtime_mods_error_count("u28a-claim-b"));
    CHECK(runtime_mods_loaded_count() == 1 && runtime_mods_failed_count() == 0);
    CHECK(g_notify_count == 1 && !strcmp(g_notice_title, "u28a-claim-b") && !strcmp(g_notice_text, "ok"));
    CHECK(runtime_mods_conflicts_count(RM_CONFLICT_CONTENT_CLAIM) == 0);
    CHECK(LD32(0x12010090u) == 1u);
    json = rm_host_content_meta_get("item", 0x12345678u, &owner);
    CHECK(json && !strcmp(json, "{\"id\":\"u28a:b\"}") && owner && !strcmp(owner, "u28a-claim-b"));
    stop();
    // mhgu.lua metadata content_id bound: 0x100000000 rejected, 0xffffffff accepted (and survives meta retrieval).
    mod("u28a-bad", "", LUA_U28A_BAD);
    put_file("u28a-bad/lib/content.lua", "sdk/runtime-mod/lib/content.lua");
    put_file("u28a-bad/lib/registry.lua", "sdk/runtime-mod/lib/registry.lua");
    put_file("u28a-bad/lib/mhgu.lua", "sdk/runtime-mod/lib/mhgu.lua");
    const char *bad[] = {"u28a-bad"};
    start(bad, 1);
    printf("u28a bad: loaded=%d failed=%d err=%s\n", runtime_mods_loaded_count(), runtime_mods_failed_count(),
           runtime_mods_last_init_error());
    CHECK(runtime_mods_loaded_count() == 0 && runtime_mods_failed_count() == 1);
    CHECK(strstr(runtime_mods_last_init_error(), "content_id must be 0x100..0xffffffff") != NULL);
    stop();
    mod("u28a-mhgu-max", "", LUA_U28A_MHGU_MAX);
    put_file("u28a-mhgu-max/lib/content.lua", "sdk/runtime-mod/lib/content.lua");
    put_file("u28a-mhgu-max/lib/registry.lua", "sdk/runtime-mod/lib/registry.lua");
    put_file("u28a-mhgu-max/lib/mhgu.lua", "sdk/runtime-mod/lib/mhgu.lua");
    const char *maxids[] = {"u28a-mhgu-max"};
    start(maxids, 1);
    printf("u28a mhgu max: loaded=%d failed=%d err=%s errors=%d\n", runtime_mods_loaded_count(),
           runtime_mods_failed_count(), runtime_mods_last_init_error(), runtime_mods_error_count("u28a-mhgu-max"));
    CHECK(runtime_mods_loaded_count() == 1 && runtime_mods_failed_count() == 0);
    CHECK(runtime_mods_error_count("u28a-mhgu-max") == 0);
    json = rm_host_content_meta_get("item", 0xffffffffu, &owner);
    CHECK(json && strstr(json, "\"content_id\":4294967295") && strstr(json, "\"id\":\"u28a:max\"") && owner &&
          !strcmp(owner, "u28a-mhgu-max"));
    CHECK(rm_host_content_meta_get("item", 0x10000u, &owner) == NULL);
    stop();
}

static void test_mhgu_on_hit(void) {
    printf("\n== mhgu style on_hit: gear equip activates style callback; game.hit AFTER can override result ==\n");
    setup_fake_player();
    ST32(0x12010030u, 0);
    g_notify_count = 0;
    const char *ids[] = {"registry-onhit"};
    start(ids, 1);
    CHECK(runtime_mods_loaded_count() == 1 && runtime_mods_failed_count() == 0);
    uint32_t r = hit_call(5, 3, 2);
    printf("on-hit: hit_call(5,3,2)=%u (expected 777) marker=%u errors=%d\n", r, LD32(0x12010030u), runtime_mods_error_count("registry-onhit"));
    CHECK(r == 777);
    CHECK(LD32(0x12010030u) == 1);
    CHECK(runtime_mods_error_count("registry-onhit") == 0);
    stop();
    CHECK(LD16(0x12003018 + 6) == 1);  // equip managed patch restored on unload
}

static void hit_fake_setup(uint32_t attack, uint16_t num);
static void hit_fake_damage(uint32_t target, uint32_t damage);
static void hit_fake_apply(uint32_t target, uint32_t *out_result);

static void test_mhgu_on_damage_settle(void) {
    printf("\n== mhgu style settlement callbacks: on_damage halves game.hit.damage arg; on_settle fires after HP apply ==\n");
    hit_fake_setup(0x12008400, 78);
    ST32(0x12010040u, 0); ST32(0x12010044u, 0);
    g_notify_count = 0;
    const char *ids[] = {"registry-ondmg"};
    start(ids, 1);
    CHECK(runtime_mods_loaded_count() == 1 && runtime_mods_failed_count() == 0);
    hit_call(0, 0x12008400, 0x12006000);  // BEFORE hook equips the custom weapon -> style active
    CHECK(runtime_mods_error_count("registry-ondmg") == 0);
    hit_fake_damage(0x12006000, 100);      // on_damage sees 100 -> sets 50; original accumulates 50
    hit_fake_apply(0x12006000, NULL);      // settle applies 50, on_settle AFTER runs
    printf("ondmg: raw=%u pending=%u hp=%u settle_marker=%u errors=%d\n", LD32(0x12010040u), LD32(0x1200D000u),
           LD32(0x12007000u + 0x370u), LD32(0x12010044u), runtime_mods_error_count("registry-ondmg"));
    CHECK(LD32(0x12010040u) == 100);
    CHECK(LD32(0x1200D000u) == 0);
    CHECK(LD32(0x12007000u + 0x370u) == 50);
    CHECK(LD32(0x12010044u) == 1);
    CHECK(runtime_mods_error_count("registry-ondmg") == 0);
    stop();
}

static uint32_t hook_call_addr(uint32_t addr, uint32_t a0, uint32_t a1) {
    Cpu c;
    memset(&c, 0, sizeof c);
    c.r[0] = a0; c.r[1] = a1; c.r[13] = 0x10000000u;
    g_cur_cpu = &c;
    runtime_mod_hook_enter(&c, addr);
    g_cur_cpu = NULL;
    return c.r[0];
}

static void test_instance_registry(void) {
    printf("\n== P2.1 global instances: mhgu.give creates instances, cross-mod read, ownership checks, release/restart ==\n");
    setup_fake_player();
    ST32(0x12010050u, 0); ST32(0x12010054u, 0);
    g_notify_count = 0; g_notice_title[0] = 0; g_notice_text[0] = 0;
    const char *both[] = {"registry-instances", "registry-instance-reader"};
    start(both, 2);
    printf("instances: loaded=%d failed=%d ids=%u/%u notices=%d %s/%s\n", runtime_mods_loaded_count(), runtime_mods_failed_count(),
           LD32(0x12010050u), LD32(0x12010054u), g_notify_count, g_notice_title, g_notice_text);
    CHECK(runtime_mods_loaded_count() == 2 && runtime_mods_failed_count() == 0);
    CHECK(LD32(0x12010050u) == 1u && LD32(0x12010054u) == 2u);
    CHECK(g_notify_count == 2 && !strcmp(g_notice_title, "reginstread") && !strcmp(g_notice_text, "ok"));
    stop();
    g_notify_count = 0; g_notice_text[0] = 0;
    const char *alone[] = {"registry-instance-reader"};
    start(alone, 1);
    CHECK(runtime_mods_loaded_count() == 1 && g_notify_count == 1 && !strcmp(g_notice_text, "empty"));
    stop();
    g_notify_count = 0; g_notice_text[0] = 0;
    ST32(0x12010050u, 0); ST32(0x12010054u, 0);
    const char *again[] = {"registry-instances"};
    start(again, 1);
    printf("instances restart: loaded=%d ids=%u/%u text=%s\n", runtime_mods_loaded_count(), LD32(0x12010050u), LD32(0x12010054u), g_notice_text);
    CHECK(runtime_mods_loaded_count() == 1 && !strcmp(g_notice_text, "ok"));
    CHECK(LD32(0x12010050u) == 1u && LD32(0x12010054u) == 2u);  // IDs reset with the host instance table after shutdown
    stop();
    g_notify_count = 0; g_notice_title[0] = 0; g_notice_text[0] = 0;
    mod("registry-instance-many", "", LUA_REG_INSTANCE_MANY);
    const char *many[] = {"registry-instance-many"};
    start(many, 1);
    printf("instances many: loaded=%d failed=%d notice=%s\n", runtime_mods_loaded_count(), runtime_mods_failed_count(), g_notice_text);
    CHECK(runtime_mods_loaded_count() == 1 && runtime_mods_failed_count() == 0);
    CHECK(g_notify_count == 1 && !strcmp(g_notice_title, "instmany") && !strcmp(g_notice_text, "ok"));
    stop();
}

static void test_native_content_query(void) {
    printf("\n== P2.1 native content catalog query: dlsym(rm_native_content_query_v1) reads Lua weapon metadata ==\n");
    setup_fake_player();
    g_notify_count = 0; g_notice_title[0] = 0; g_notice_text[0] = 0;
#ifdef _WIN32
    const char *lib = "native-content-mod.dll";
#else
    const char *lib = "native-content-mod.so";
#endif
    char extra[256];
    snprintf(extra, sizeof extra, "kind = native\nnative = %s\n", lib);
    mod("registry-native-meta", "", LUA_REG_NATIVE_META);
    mod("registry-native-free", "", LUA_REG_NATIVE_FREE);
    mod("registry-instances", "", LUA_REG_INSTANCES);
    mod("registry-inst-free", "", LUA_REG_INST_FREE);
    mod("registry-instance-reader", "", LUA_REG_INSTANCE_READER);
    mod("native-content", extra, "");
    const char *ids[] = {"registry-native-meta", "native-content"};
    start(ids, 2);
    printf("native-content: loaded=%d failed=%d err=%s notices=%d %s/%s\n", runtime_mods_loaded_count(), runtime_mods_failed_count(),
           runtime_mods_last_init_error(), g_notify_count, g_notice_title, g_notice_text);
    CHECK(runtime_mods_loaded_count() == 2 && runtime_mods_failed_count() == 0);
    CHECK(g_notify_count == 2 && !strcmp(g_notice_title, "native-content") && !strcmp(g_notice_text, "ok"));
    CHECK(runtime_mods_error_count("native-content") == 0);
    stop();
    g_notify_count = 0; g_notice_title[0] = 0; g_notice_text[0] = 0;
    const char *free_ids[] = {"registry-native-free"};
    start(free_ids, 1);
    printf("native claim release: loaded=%d failed=%d err=%s notice=%s\n", runtime_mods_loaded_count(), runtime_mods_failed_count(),
           runtime_mods_last_init_error(), g_notice_text);
    CHECK(runtime_mods_loaded_count() == 1 && runtime_mods_failed_count() == 0);  // 0x7f71 released on native-content unload
    CHECK(g_notify_count == 1 && !strcmp(g_notice_title, "nativefree") && !strcmp(g_notice_text, "ok"));
    stop();
    g_notify_count = 0; g_notice_text[0] = 0;
    const char *ifree[] = {"registry-inst-free"};
    start(ifree, 1);
    CHECK(runtime_mods_loaded_count() == 1 && g_notify_count == 1 && !strcmp(g_notice_title, "instfree") && !strcmp(g_notice_text, "empty"));
    stop();
}

static void test_mhgu_trade_catalog(void) {
    printf("\n== mhgu trade/obtain catalog: obtain summary in weapon meta, recipe target/materials/price meta, bad validation ==\n");
    setup_fake_player();
    g_notify_count = 0; g_notice_title[0] = 0; g_notice_text[0] = 0;
    char opath[1500];
    snprintf(opath, sizeof opath, "%s/registry-trade/data/obtain.json", g_mods);
    remove(opath);
    const char *both[] = {"registry-trade", "registry-trade-reader"};
    start(both, 2);
    printf("trade: loaded=%d failed=%d notices=%d text=%s\n", runtime_mods_loaded_count(), runtime_mods_failed_count(), g_notify_count, g_notice_text);
    CHECK(runtime_mods_loaded_count() == 2 && runtime_mods_failed_count() == 0);
    CHECK(g_notify_count == 2 && !strcmp(g_notice_title, "regtrade"));
    CHECK(strstr(g_notice_text, "ok w=true f=true s=true") != NULL);
    char obuf[2048]; size_t on = 0; FILE *of = fopen(opath, "rb");
    if (of) { on = fread(obuf, 1, sizeof obuf - 1, of); fclose(of); }
    obuf[on] = 0;
    printf("obtain.json: %s\n", on ? obuf : "(missing)");
    CHECK(of != NULL && strstr(obuf, "\"piece_id\":32608") != NULL);  // 0x7f60
    CHECK(strstr(obuf, "\"instances\":[{\"id\":1,\"level\":3}]") != NULL);  // obtain.box default instance in manifest
    stop();
    const char *bad[] = {"registry-trade-bad"};
    start(bad, 1);
    printf("trade bad: loaded=%d failed=%d err=%s\n", runtime_mods_loaded_count(), runtime_mods_failed_count(), runtime_mods_last_init_error());
    CHECK(runtime_mods_loaded_count() == 0 && runtime_mods_failed_count() == 1);
    CHECK(strstr(runtime_mods_last_init_error(), "obtain.shop.price") != NULL);
    stop();
    const char *rbad[] = {"registry-recipe-bad"};
    start(rbad, 1);
    printf("recipe bad: loaded=%d failed=%d err=%s\n", runtime_mods_loaded_count(), runtime_mods_failed_count(), runtime_mods_last_init_error());
    CHECK(runtime_mods_loaded_count() == 0 && runtime_mods_failed_count() == 1);
    CHECK(strstr(runtime_mods_last_init_error(), "recipe.target 'recipebad:missing' is not registered in this mod") != NULL);
    stop();
}

static void test_mhgu_metadata_content_ids(void) {
    printf("\n== mhgu P2.3 metadata catalog IDs: item/equipment/trait/monster/quest/map/recipe claim+meta, cross-mod read, conflict/release ==\n");
    setup_fake_player();
    g_notify_count = 0; g_notice_title[0] = 0; g_notice_text[0] = 0;
    const char *both[] = {"registry-extras", "registry-extras-reader"};
    start(both, 2);
    printf("extras: loaded=%d failed=%d notices=%d text=%s\n", runtime_mods_loaded_count(), runtime_mods_failed_count(), g_notify_count, g_notice_text);
    CHECK(runtime_mods_loaded_count() == 2 && runtime_mods_failed_count() == 0);
    CHECK(g_notify_count == 2 && !strcmp(g_notice_title, "regextra"));
    CHECK(strstr(g_notice_text, "ok item=0x7010 equip=0x7000 trait=0x7000 recipe=0x7011") != NULL);
    stop();
    g_notify_count = 0; g_notice_text[0] = 0;
    const char *dup[] = {"registry-extras", "registry-extras-dup"};
    start(dup, 2);
    printf("extras dup: loaded=%d failed=%d err=%s\n", runtime_mods_loaded_count(), runtime_mods_failed_count(), runtime_mods_last_init_error());
    CHECK(runtime_mods_loaded_count() == 1 && runtime_mods_failed_count() == 1);
    CHECK(strstr(runtime_mods_last_init_error(), "item") != NULL);
    CHECK(strstr(runtime_mods_last_init_error(), "0x7010") != NULL);
    CHECK(strstr(runtime_mods_last_init_error(), "already claimed") != NULL);
    CHECK(runtime_mods_conflicts_count(RM_CONFLICT_CONTENT_CLAIM) == 1);
    stop();
    const char *alone[] = {"registry-extras-dup"};
    start(alone, 1);
    CHECK(runtime_mods_loaded_count() == 1 && runtime_mods_failed_count() == 0);
    stop();
    g_notify_count = 0; g_notice_text[0] = 0;
    const char *bad[] = {"registry-extras-bad"};
    start(bad, 1);
    printf("extras bad: loaded=%d failed=%d err=%s\n", runtime_mods_loaded_count(), runtime_mods_failed_count(), runtime_mods_last_init_error());
    CHECK(runtime_mods_loaded_count() == 0 && runtime_mods_failed_count() == 1);
    CHECK(strstr(runtime_mods_last_init_error(), "slots must be a number 0..3") != NULL);
    stop();
}

static uint32_t hook_call3(uint32_t addr, uint32_t a0, uint32_t a1, uint32_t a2) {
    Cpu c;
    memset(&c, 0, sizeof c);
    c.r[0] = a0; c.r[1] = a1; c.r[2] = a2; c.r[13] = 0x10000000u;
    g_cur_cpu = &c;
    runtime_mod_hook_enter(&c, addr);
    g_cur_cpu = NULL;
    return c.r[0];
}

static void test_mhgu_weapon_switch(void) {
    printf("\n== mhgu.equip switches custom weapons in the same mod (releases previous managed patches; no conflict) ==\n");
    hit_fake_setup(0x12008400, 78);
    ST32(0x12010060u, 0);
    const char *ids[] = {"registry-switch"};
    start(ids, 1);
    CHECK(runtime_mods_loaded_count() == 1 && runtime_mods_failed_count() == 0);
    hit_call(0, 0x12008400, 0x12006000);
    uint16_t id_a = LD16(0x12003018u + 6);
    ST32(0x12010060u, 1);
    hit_call(0, 0x12008400, 0x12006000);
    uint16_t id_b = LD16(0x12003018u + 6);
    ST32(0x12010060u, 0);
    hit_call(0, 0x12008400, 0x12006000);
    uint16_t id_a2 = LD16(0x12003018u + 6);
    printf("switch: a=0x%x b=0x%x a-again=0x%x errors=%d\n", id_a, id_b, id_a2, runtime_mods_error_count("registry-switch"));
    CHECK(id_a == 0x7f56u && id_b == 0x7f57u && id_a2 == 0x7f56u);
    CHECK(runtime_mods_error_count("registry-switch") == 0);
    stop();
}

static void test_mhgu_commands(void) {
    printf("\n== mhgu style commands: Pad X edge triggers handler once per press via game.update tick ==\n");
    hit_fake_setup(0x12008400, 78);
    const char *ids[] = {"registry-command"};
    start(ids, 1);
    CHECK(runtime_mods_loaded_count() == 1 && runtime_mods_failed_count() == 0);
    hit_call(0, 0x12008400, 0x12006000);  // equip cmd:blade -> style active
    CHECK(LD32(0x12010070u) == 0u);
    // advance two input snapshots: frame 1 no pad, frame 2 Pad X pressed (0x2002)
    g_in_n = 0; runtime_mods_frame(0.016f);
    g_in_n = 1; g_in_codes[0] = 0x2002; runtime_mods_frame(0.016f);
    Cpu c; memset(&c, 0, sizeof c); c.r[13] = 0x10000000u;
    g_cur_cpu = &c; runtime_mod_hook_enter(&c, 0x5DA8FCu); g_cur_cpu = NULL;  // game.update tick
    printf("commands: after Pad X update marker=%u r0=%u errors=%d\n", LD32(0x12010070u), c.r[0], runtime_mods_error_count("registry-command"));
    CHECK(LD32(0x12010070u) == 1u);
    CHECK(c.r[0] == 100u);  // original game.update still ran
    // release: next snapshot empty + next update -> no additional firing
    g_in_n = 0; runtime_mods_frame(0.016f);
    memset(&c, 0, sizeof c); c.r[13] = 0x10000000u;
    g_cur_cpu = &c; runtime_mod_hook_enter(&c, 0x5DA8FCu); g_cur_cpu = NULL;
    CHECK(LD32(0x12010070u) == 1u);
    // scripted/control-file press (host_input_scripted_held) merges into the RM input snapshot: Pad X fires once more
    g_in_n = 0; g_script_n = 1; g_script_codes[0] = 0x2002; runtime_mods_frame(0.016f);
    memset(&c, 0, sizeof c); c.r[13] = 0x10000000u;
    g_cur_cpu = &c; runtime_mod_hook_enter(&c, 0x5DA8FCu); g_cur_cpu = NULL;
    CHECK(LD32(0x12010070u) == 2u);
    g_script_n = 0; runtime_mods_frame(0.016f);
    memset(&c, 0, sizeof c); c.r[13] = 0x10000000u;
    g_cur_cpu = &c; runtime_mod_hook_enter(&c, 0x5DA8FCu); g_cur_cpu = NULL;
    CHECK(LD32(0x12010070u) == 2u);
    CHECK(runtime_mods_error_count("registry-command") == 0);
    stop();
}

static int batches;
static const char *bridge_backend;
static uint32_t check_content_batch(Cpu *cpu, const char *json, uint32_t len) {
    (void)cpu;
    char key[96];
    CHECK(!rm_host_town_key("../port", 7, key, false));
    CHECK(!rm_host_town_key("missing", 7, key, false));
    CHECK(!rm_host_town_key("port", 4, key, true));
    if (strcmp(bridge_backend, "lua")) {
        CHECK(rm_host_town_key("port", 4, key, false) > 0 && !strcmp(key, "forge-content-c/port"));
    } else {
        CHECK(!rm_host_town_key("port", 4, key, false));
    }
    CHECK(len == strlen(json) && len <= RM_CONTENT_BATCH_MAX);
    int demo = strstr(json, "Workshop Edge") != NULL;
    if (demo) {
        CHECK(strstr(json, "\"upgrade_recipe\"") && strstr(json, "\"target\":31002"));
        CHECK(strstr(json, "\"art_slots\":2") && strstr(json, "\"shop\":true"));
        CHECK(strstr(json, "\"moves\":[") && strstr(json, "\"art_cancel\":20"));
        CHECK(strstr(json, "\"hunter_arts\":[") && strstr(json, "Twin Arc"));
        CHECK(strstr(json, "\"infusions\":\"heavy\"") && strstr(json, "Anchor Cut"));
        CHECK(strstr(json, "\"stamina\":90") && strstr(json, "\"steer\":true"));
    } else {
        CHECK(strstr(json, "\"quest_id\":11000021") && strstr(json, "\"materials\":[[5302,2]]"));
        CHECK(strstr(json, "\"icon_slot\":201") && strstr(json, "\"template\":57"));
        CHECK(strstr(json, "\"slots\":2"));
        CHECK(strstr(json, "\"sweep\":{") && strstr(json, "\"spine\":[1,1]"));
        CHECK(strstr(json, "\"controllers\":[{") && strstr(json, "\"input\":\"stock\""));
    }
    char path[80];
    snprintf(path, sizeof path, "bridge-%s-%s.json", bridge_backend, demo ? "demo" : "rows");
    put(path, json);
    batches++;
    return 0;
}
static int test_terrain(void *ctx, uint32_t area, const RmMonsterTraceV1 *q, RmMonsterTraceResultV1 *out) {
    CHECK(area == *(uint32_t *)ctx && q->size == sizeof *q && q->version == 1);
    CHECK(q->layers == RM_TRACE_DEFAULT_LAYERS && q->start[1] == 10);
    CHECK(out->size == sizeof *out && out->version == 1);
    out->flags = RM_TRACE_HIT | RM_TRACE_NORMAL | RM_TRACE_SURFACE;
    out->kind = 16;
    out->object = 2;
    out->normal[1] = 1;
    out->distance = 10;
    out->fraction = .5f;
    if (q->mask == 1) return -1;
    if (q->mask == 2) out->size--;
    return 0;
}

static void test_monster_world(uint32_t owner, RmMonsterViewV2 view) {
    view.base.move = 224;
    view.base.flags = RM_MONSTER_ENTRY;
    RmMonsterControlV2 out = {0};
    RmMonsterActions batch = {0};
    batch.world = (RmMonsterWorldV1){.size = sizeof batch.world, .version = 1, .instance = view.base.instance,
        .flags = RM_WORLD_FLYING | RM_WORLD_EXTENDED_MOVES, .hunters = 4, .palicos = 2, .threshold = {1, 2, 130}, .count = 1,
        .roster = {{.species = 57, .revision = 9, .set_id = 8, .slot = 3, .local = 1}},
        .event_count = 1, .events = {{.kind = RM_EVENT_DAMAGE, .amount = 75}}};
    CHECK(rm_monster_actions(owner, &view, &out, NULL, &batch, NULL) == 127 && batch.count == 5);
    CHECK(batch.commands[3].kind == RM_ACTION_POSE_PAIR && batch.commands[3].data.pose.move == 4095);
    CHECK(batch.commands[4].kind == RM_ACTION_GRIP_TRACK && batch.commands[4].slot == 0 &&
          batch.commands[4].data.grip_track.track == 42 && batch.commands[4].data.grip_track.sample == 7.5f &&
          batch.commands[4].data.grip_track.yaw == -90 && batch.commands[4].data.grip_track.weight == .5f);
    CHECK(batch.commands[0].data.flight.relative == 1 && batch.commands[0].data.flight.radius == 7);
    CHECK(batch.commands[2].kind == RM_ACTION_CAMERA && batch.commands[2].data.camera.weight == .5f &&
          batch.commands[2].data.camera.height == 32 && batch.commands[2].data.camera.fov == 60 &&
          batch.commands[2].data.camera.radius == 150);
    CHECK(batch.commands[0].kind == RM_ACTION_FLIGHT && batch.commands[0].data.flight.velocity[1] == -24);
    CHECK(batch.commands[1].kind == RM_ACTION_TARGET && batch.commands[1].data.target.hunter == 2);
    view.base.move = 226;
    uint32_t signals = view.signals;
    view.signals = RM_HUNTER_SOLO | RM_HUNTER_REACTION_READY;
    batch.world.events[0] = (RmMonsterContactV1){.kind = RM_EVENT_PROJECTILE_HIT, .source_row = 26};
    CHECK(rm_monster_actions(owner, &view, &out, NULL, &batch, NULL) == 123 && batch.count == 1);
    CHECK(batch.commands[0].kind == RM_ACTION_REACTION_TRACK && batch.commands[0].slot == 0 &&
          batch.commands[0].data.grip_track.track == 190 && batch.commands[0].data.grip_track.sample == 12.5f &&
          batch.commands[0].data.grip_track.yaw == 0 && batch.commands[0].data.grip_track.weight == 1);
    view.signals = signals;
    batch.world.events[0] = (RmMonsterContactV1){.kind = RM_EVENT_DAMAGE, .amount = 75};
    view.base.move = 225;
    batch.world.flags = RM_WORLD_FLYING | RM_WORLD_SYNC;
    batch.world.count = 2;
    batch.world.roster[1] = (RmMonsterMemberV1){.species = 4119, .revision = 3, .set_id = 42, .slot = 1, .local = 1};
    CHECK(rm_monster_actions(owner, &view, &out, NULL, &batch, NULL) == 125 && batch.count == 10);
    CHECK(batch.commands[9].kind == RM_ACTION_WITHDRAW && batch.commands[9].slot == 1 &&
          batch.commands[9].data.withdraw.set_id == 42 && batch.commands[9].data.withdraw.revision == 3);
    CHECK(batch.commands[7].kind == RM_ACTION_REINFORCE && batch.commands[7].data.reinforce.species == 4119 &&
          batch.commands[7].data.reinforce.set_type == 2 && batch.commands[7].data.reinforce.limit == 2);
    CHECK(batch.commands[8].kind == RM_ACTION_RELOCATE && batch.commands[8].slot == 3 &&
          batch.commands[8].data.relocate.revision == 9 && batch.commands[8].data.relocate.area == 4);
    CHECK(batch.commands[6].kind == RM_ACTION_SYNC && batch.commands[6].slot == 255 &&
          batch.commands[6].data.sync.phase == 3 && batch.commands[6].data.sync.state == 81);
    CHECK(batch.commands[4].data.stage.map == 71 && batch.commands[5].data.bone.scale[0] == 2);
    CHECK(batch.commands[0].data.target.mode == RM_TARGET_PALICO && batch.commands[1].data.follow.joint == 255 &&
          batch.commands[1].data.follow.mirror_hp == 2);
    CHECK(batch.commands[2].slot == 31 && batch.commands[2].data.attack.joint == 17 &&
          batch.commands[3].data.ailment.threshold == 130);
    view.base.flags = RM_MONSTER_REPLICA;
    batch.world.events[0] = (RmMonsterContactV1){.kind=RM_EVENT_REPLICA, .phase=3, .state=81, .slot=5};
    CHECK(rm_monster_actions(owner, &view, &out, NULL, &batch, NULL) == 124 && !batch.count);
    ++batch.world.instance;
    CHECK(rm_monster_actions(owner, &view, &out, NULL, &batch, NULL) == RM_MONSTER_DEFAULT && batch.count == UINT32_MAX);
    --batch.world.instance;
    batch.world.event_count = 17;
    CHECK(rm_monster_actions(owner, &view, &out, NULL, &batch, NULL) == RM_MONSTER_DEFAULT && batch.count == UINT32_MAX);
}
static void test_monster_observations(uint32_t owner, RmMonsterViewV2 view) {
    RmMonsterFrameV1 *f = &view.base;
    test_monster_world(owner, view);
    f->move = 223;
    RmMonsterActions batch = {0};
    batch.pose = (RmMonsterPoseV1){.size = sizeof batch.pose, .version = 1, .instance = f->instance,
        .joint_count = 64, .joint_mask = {0, 0x80000000u}, .joint = {[63][3][2] = -41}};
    batch.combat = (RmMonsterCombatV1){.size = sizeof batch.combat, .version = 1, .instance = f->instance,
                                          .hits = 2, .last_part = 6, .accepted = {[6] = 137}};
    batch.slots[1] = (RmMonsterActionStateV1){.kind = RM_ACTION_ATTACK, .status = RM_ACTION_ACTIVE, .remaining = 8};
    RmMonsterControlV2 plain = {0};
    CHECK(rm_monster_think(owner, &view, &plain) == 12);
    RmMonsterTerrain terrain = {test_terrain, &f->area};
    CHECK(rm_monster_actions(owner, &view, &plain, NULL, &batch, &terrain) == 13 && batch.count == RM_ACTION_LIMIT);
    CHECK(batch.commands[0].kind == RM_ACTION_ATTACK && batch.commands[0].data.attack.radius == 10);
    CHECK(batch.commands[0].data.attack.flags == (RM_ACTION_CLIP_TERRAIN | (255u << 8) | (7u << 16)));
    CHECK(batch.commands[1].slot == 1 && batch.commands[1].kind == RM_ACTION_RESHAPE);
    CHECK(batch.commands[RM_ACTION_LIMIT - 1].data.bone.scale[2] == 1);
    CHECK(rm_monster_think(owner, &view, &plain) == 12);
    // A later terminal tick has a fresh pose but no receipts or permission to attack.
    f->flags = RM_MONSTER_SLAIN;
    batch.combat = (RmMonsterCombatV1){0};
    batch.slots[1] = (RmMonsterActionStateV1){0};
    batch.pose.joint[63][3][2] = -56;
    CHECK(rm_monster_actions(owner, &view, &plain, NULL, &batch, &terrain) == 14 && !batch.count);
    f->flags = RM_MONSTER_SUSPEND;
    CHECK(rm_monster_actions(owner, &view, &plain, NULL, &batch, &terrain) == RM_MONSTER_DEFAULT && batch.count == UINT32_MAX);
    f->move = 222;
    f->sample = 178.875f;
    f->flags = RM_MONSTER_END;
    RmMonsterControlV2 out = {0};
    RmMonsterObservationV1 obs = {
        .size = sizeof obs, .version = 1, .instance = f->instance,
        .previous_move = f->move, .previous_clip = f->clip, .previous_sample = 177.5f,
        .flags = RM_OBS_PREVIOUS | RM_OBS_MOTION_END, .last = 182.f, .end_exclusive = 183.f,
        .joint_count = 48, .joint_mask = {1u << 31, 1u << 15}
    };
    obs.joint[47][2] = 59.f;
    CHECK(rm_monster_think(owner, &view, &out) == 10);
    CHECK(rm_monster_observed(owner, &view, &out, &obs) == 11);
    CHECK(rm_monster_think(owner, &view, &out) == 10);
    CHECK(!out.flags && rm_monster_extra_joint(&obs, 31) && !rm_monster_extra_joint(&obs, 32));
    CHECK(!rm_monster_extra_joint(&obs, 48) && !rm_monster_extra_joint(&obs, UINT32_MAX));
    obs.joint_count++;
    CHECK(rm_monster_observed(owner, &view, &out, &obs) == RM_MONSTER_DEFAULT);
    obs.joint_count--;
    obs.instance++;
    CHECK(rm_monster_observed(owner, &view, &out, &obs) == RM_MONSTER_DEFAULT);
    obs.instance--;
    obs.size--;
    CHECK(rm_monster_observed(owner, &view, &out, &obs) == RM_MONSTER_DEFAULT);
    obs.size++;
    CHECK(rm_monster_cue_v1(f, &obs, 178, 0) == RM_CUE_CROSSED);
    CHECK(rm_monster_cue_v1(f, &obs, 177.5f, 8) == RM_CUE_NONE);
    CHECK(rm_monster_cue_v1(f, &obs, 180, 4) == RM_CUE_TAIL);
    CHECK(!rm_monster_cue_v1(f, &obs, 180, 0) && !rm_monster_cue_v1(f, &obs, 180, 9));
    CHECK(!rm_monster_cue_v1(f, &obs, 180, 2) && !rm_monster_cue_v1(f, &obs, 183, 8));
    obs.previous_flags = RM_MONSTER_END;
    CHECK(!rm_monster_cue_v1(f, &obs, 180, 8)); // repeated END
    obs.previous_flags = 0;
    obs.flags |= RM_OBS_LIMIT;
    CHECK(!rm_monster_cue_v1(f, &obs, 180, 8)); // authored cut
    obs.flags &= ~RM_OBS_LIMIT;
    const uint32_t skip[] = {RM_MONSTER_DAMAGE, RM_MONSTER_AREA_CHANGED, RM_MONSTER_SEEK,
                             RM_MONSTER_ENTRY, RM_MONSTER_REACTION, RM_MONSTER_SUSPEND, RM_MONSTER_RETIRED};
    for (size_t i = 0; i < sizeof skip / sizeof skip[0]; ++i) {
        f->flags = RM_MONSTER_END | skip[i];
        CHECK(!rm_monster_cue_v1(f, &obs, 180, 8));
    }
    CHECK(rm_monster_observed(owner, &view, &out, &obs) == RM_MONSTER_DEFAULT);
    f->flags = RM_MONSTER_SEEK;
    f->sample = 181;
    CHECK(!rm_monster_cue_v1(f, &obs, 180, 0) && rm_monster_cue_v1(f, &obs, 181, 0) == RM_CUE_CROSSED);
    f->flags = 0;
    CHECK(rm_monster_cue_v1(f, &obs, 180, 0) == RM_CUE_CROSSED);
    obs.flags |= RM_OBS_REWIND;
    CHECK(!rm_monster_cue_v1(f, &obs, 180, 0));

    // A pose selected by CONTROL_REACTION starts after the previous
    // callback. Its first observed tick can already be past pose.first.
    obs.flags = RM_OBS_PREVIOUS | RM_OBS_REPLACED | RM_OBS_POSE_ENTRY;
    obs.previous_move = 95;
    obs.first = 3;
    f->move = 105;
    f->sample = 4.75f;
    f->flags = RM_MONSTER_REACTION;
    CHECK(rm_monster_cue_v1(f, &obs, 3, 0) == RM_CUE_CROSSED);
    CHECK(rm_monster_cue_v1(f, &obs, 4, 0) == RM_CUE_CROSSED);
    CHECK(!rm_monster_cue_v1(f, &obs, 2, 8) && !rm_monster_cue_v1(f, &obs, 5, 8));
    f->flags |= RM_MONSTER_SEEK;
    CHECK(!rm_monster_cue_v1(f, &obs, 3, 8));
    f->sample = NAN;
    CHECK(!rm_monster_cue_v1(f, &obs, 4, 8));

    float source[] = {3.f, 4.f, 0.f};
    RmMonsterSpatialV1 spatial;
    CHECK(rm_monster_spatial_v1(&obs, source, 4, &spatial) == -1);
    obs.flags = RM_OBS_LISTENER;
    CHECK(!rm_monster_spatial_v1(&obs, source, 4, &spatial) && spatial.distance == 3 && spatial.pan == 0);
    obs.flags |= RM_OBS_CAMERA;
    obs.forward[2] = -1;
    obs.right[0] = 1;
    CHECK(!rm_monster_spatial_v1(&obs, source, 4, &spatial) && spatial.pan == .6f && spatial.distance == 3);
    source[0] *= -1;
    obs.flags = RM_OBS_CAMERA;
    CHECK(!rm_monster_spatial_v1(&obs, source, 4, &spatial) && spatial.pan == -.6f && spatial.distance == 5);
    CHECK(!rm_monster_spatial_v1(&obs, obs.eye, 4, &spatial) && spatial.pan == 0 && spatial.distance == 0);
    source[0] = NAN;
    CHECK(rm_monster_spatial_v1(&obs, source, 4, &spatial) == -1);
}

static void test_content_c(const char *backend, const char *ini) {
    const char *ids[] = {"forge-content-c"};
    mod(ids[0], ini, "");
    bridge_backend = backend;
    batches = 0;
    const char *asset = "forge-content-c/content.json";
    put_file(asset, "sdk/runtime-mod/examples/forge-content-c/content.json");
    for (int i = 0; i < 4; i++) {
        if (i == 1) {
            char path[1400];
            snprintf(path, sizeof path, "%s/bridge-lua-rows.json", g_mods);
            put_file(asset, path);
        } else if (i == 2) put_bytes(asset, (const unsigned char *)"x\0y", 3);
        else if (i == 3) {
            static unsigned char big[RM_CONTENT_BATCH_MAX + 1];
            memset(big, 'x', sizeof big);
            put_bytes(asset, big, sizeof big);
        }
        start(ids, 1);
        CHECK(runtime_mods_content_pending() == (i < 2));
        CHECK(runtime_mods_loaded_count() == (i < 2) && runtime_mods_failed_count() == (i >= 2));
        runtime_mods_content_drain(NULL, check_content_batch);
        stop();
    }
    CHECK(batches == 2);
    printf("register_content %s: %d batches\n", backend, batches);
}
static uint32_t monster_owners[3], monster_result;
static int monster_count;
static uint32_t accept_monster_batch(Cpu *cpu, const char *json, uint32_t len) {
    (void)cpu;
    CHECK(monster_count < 3 && len == strlen(json) && strstr(json, "\"monsters\""));
    CHECK(rm_monster_batch_owner() != 0);
    if (!monster_result) {
        static const char *files[] = {"monster-native.json", "monster-lua.json", "monster-wasm.json"};
        put(files[monster_count], json);
    }
    monster_owners[monster_count++] = rm_monster_batch_owner();
    if (monster_result && monster_count == 1) rm_host_content_error("invalid\nmove", 12);
    return monster_result;
}

static void test_script_observations(uint32_t owner, RmMonsterViewV2 v) {
    v.base.flags = RM_MONSTER_END;
    v.base.hp = 20;
    test_monster_world(owner, v);
    v.base.sample = 178.875f;
    RmMonsterObservationV1 obs = {
        .size = sizeof obs, .version = 1, .instance = v.base.instance,
        .flags = RM_OBS_PREVIOUS | RM_OBS_MOTION_END | RM_OBS_CAMERA | RM_OBS_LISTENER | RM_OBS_LOCAL_HIT,
        .previous_move = v.base.move, .previous_clip = v.base.clip, .previous_sample = 177.5f,
        .before_seek = v.base.sample, .last = 182, .end_exclusive = 183,
        .forward = {0, 0, -1}, .right = {1, 0, 0},
        .joint_count = 48, .joint_mask = {1u << 31, 1u << 15}, .joint = {[47] = {3, 4, 0}}
    };
    RmMonsterControlV2 out = {0};
    CHECK(rm_monster_observed(owner, &v, &out, &obs) == 124 && out.flags == RM_CONTROL_SPEED && out.speed == 2);
    CHECK(obs.joint[47][0] == 3 && obs.last == 182 && v.base.sample == 178.875f);
    obs.flags |= RM_OBS_LIMIT;
    obs.end_exclusive = 179;
    out = (RmMonsterControlV2){0};
    CHECK(rm_monster_observed(owner, &v, &out, &obs) == 125 && out.speed == 2);
    RmMonsterActions batch = {0};
    batch.world = (RmMonsterWorldV1){.size = sizeof batch.world, .version = 1, .instance = v.base.instance,
        .event_count = 1, .events = {{.kind = RM_EVENT_DAMAGE, .part = 4, .amount = 91}}};
    batch.pose = (RmMonsterPoseV1){.size = sizeof batch.pose, .version = 1, .instance = 7,
        .flags = RM_POSE_CAMERA_V1, .fov = 48, .up = {0,1,0}, .target = {0,0,1}, .joint_count = 64,
        .joint_mask = {0, 0x80000000u}, .joint = {[63][3][2] = -41}};
    batch.combat = (RmMonsterCombatV1){.size = sizeof batch.combat, .version = 1, .instance = 7,
        .flags = RM_COMBAT_REACTION | RM_COMBAT_GUARDED, .reaction = 3, .part = 4, .secondary = 255,
        .bearing = -127.5f, .accepted = {[4] = 256, [7] = 12}, .last_part = 7, .hits = 3};
    batch.slots[3] = (RmMonsterActionStateV1){.instance = 7, .status = RM_ACTION_ACTIVE, .remaining = 29};
    v.base.flags = RM_MONSTER_TARGET;
    RmMonsterTerrain terrain = {test_terrain, &v.base.area};
    CHECK(rm_monster_actions(owner, &v, &out, &obs, &batch, &terrain) == 126 && batch.count == 11);
    CHECK(batch.commands[0].kind == RM_ACTION_LAUNCH && batch.commands[0].data.attack.velocity[2] == 40);
    CHECK(batch.commands[0].data.attack.flags == ((5u << 8) | (9u << 16)));
    CHECK(batch.commands[1].kind == RM_ACTION_CANCEL && batch.commands[1].slot == 3);
    CHECK(batch.commands[2].kind == RM_ACTION_BONE && batch.commands[2].data.bone.scale[2] == 2);
    CHECK(batch.commands[3].kind == RM_ACTION_MATERIAL && batch.commands[3].data.material.color[1] == .5f);
    CHECK(batch.commands[3].data.material.flags == (RM_MATERIAL_COLOR | RM_MATERIAL_BASE_MAP) &&
          batch.commands[3].data.material.source == 5);
    CHECK(batch.commands[4].kind == RM_ACTION_HIT_ZONE && batch.commands[4].data.part.value == 7);
    CHECK(batch.commands[5].kind == RM_ACTION_BREAK_HP && batch.commands[5].data.part.value == 32767);
    CHECK(batch.commands[6].kind == RM_ACTION_TRAP_BONUS && batch.commands[6].data.part.value == 300);
    CHECK(batch.commands[7].kind == RM_ACTION_POSE_PAIR && batch.commands[7].data.pose.move == 270 &&
          batch.commands[7].data.pose.weight == .25f);
    CHECK(batch.commands[8].kind == RM_ACTION_AIR_STEP && batch.commands[8].data.air.dy == -42 &&
          batch.commands[8].data.air.probe == 64);
    CHECK(batch.commands[9].kind == RM_ACTION_REACTION_GUARD && batch.commands[9].data.part.value == 3);
    CHECK(batch.commands[10].kind == RM_ACTION_GRIP_JOINT && batch.commands[10].data.grip.offset[1] == 50 &&
          batch.commands[10].data.grip.rotation[3] == 1 && batch.commands[10].data.grip.weight == .75f);
}

static void test_script_monsters(void) {
    const char *ids[] = {"native-monster2", "lua-monster", "wasm-monster"};
    mod(ids[1], "", "");
    put_file("lua-monster/main.lua", "tests/lua_monster_mod.lua");
    put_file("lua-monster/lib/registry.lua", "sdk/runtime-mod/lib/registry.lua");
    put_file("lua-monster/lib/mhgu.lua", "sdk/runtime-mod/lib/mhgu.lua");
    put_file("lua-monster/lib/content.lua", "sdk/runtime-mod/lib/content.lua");
    mod(ids[2], "kind=wasm\nwasm=mod.wasm\n", "");
    rm_scene_enable();
    for (monster_result = 0; monster_result <= 1; ++monster_result) {
        monster_count = 0;
        start(ids, 3);
        CHECK(runtime_mods_loaded_count() == 3);
        runtime_mods_content_drain(NULL, accept_monster_batch);
        CHECK(monster_count == 3);
        RmMonsterViewV2 v = {.base = {.size = sizeof v.base, .version = 1, .instance = 7, .hp = 20,
            .target = {0,16}, .move = 5, .flags = RM_MONSTER_SPAWN}, .size = sizeof v, .version = 2,
            .joint_mask = 1, .joint = {{24.f}}, .lanes[2][7] = -3, .break_remaining[7] = -1};
        for (int i = 0; i < 3; ++i) {
            CHECK(runtime_mods_monster_ready(ids[i]) == !monster_result);
            RmMonsterControlV2 out = {0};
            uint32_t move = rm_monster_think(monster_owners[i], &v, &out);
            if (move != (monster_result ? RM_MONSTER_DEFAULT : 7u + i))
                printf("monster client %s returned %u\n", ids[i], move);
            CHECK(move == (monster_result ? RM_MONSTER_DEFAULT : 7u + i) && v.base.hp == 20);
            if (!monster_result && i == 1) CHECK(out.flags == (RM_CONTROL_SPEED | RM_CONTROL_PLATFORM) && out.speed == 2);
            if (!monster_result && i == 2) CHECK(out.flags == (RM_CONTROL_TURN | RM_CONTROL_GATHER) && out.turn_degrees == 24);
        }
        float sink[6] = {0};
        rm_pcm_mix(sink, 1, 48000, NULL);
        const RmSceneFrame *f = rm_scene_take();
        if (!monster_result) {
            CHECK(f && f->count == 4 && f->images == 2 && f->draws[0].atlas != f->draws[1].atlas);
            CHECK(f && f->draws[1].depth_span == .25f);
            if (f && f->count == 4) {
                const RmSceneDraw *d = &f->draws[2];
                CHECK(d->owner == f->draws[1].owner && d->atlas == f->draws[1].atlas);
                CHECK(d->flags == f->draws[1].flags && d->depth_span == .5f);
                CHECK(d->source_count == 4 && d->count == 6 && f->draws[3].first == d->first + 6);
                const RmSceneVertexV1 *v = &f->vertices[d->first];
                CHECK(v[0].clip[0] == 0 && v[1].clip[0] == 1 && v[2].clip[1] == 1);
                CHECK(!memcmp(&v[2], &v[3], sizeof *v) && !memcmp(&v[1], &v[4], sizeof *v));
                CHECK(v[5].clip[0] == 1 && v[5].clip[1] == 1);
                CHECK(f->draws[3].depth_span == .75f && f->vertices[f->draws[3].first + 5].clip[0] == 0);
            }
            // The mix bus applies a sinc filter; check the contribution of all three voices.
            CHECK(sink[0] > .58f && sink[0] < .68f && sink[1] == .5f * sink[0]);
            for (int i = 1; i <= 2; ++i) {
                test_script_observations(monster_owners[i], v);
                RmMonsterControlV2 out = {0};
                v.base.flags = 0;
                v.base.hp = 0;
                // A trapped controller must not leave its observation visible in the next plain callback.
                RmMonsterObservationV1 obs = {.size = sizeof obs, .version = 1, .instance = v.base.instance};
                RmMonsterActions discarded = {0};
                CHECK(rm_monster_actions(monster_owners[i], &v, &out, &obs, &discarded, NULL) == RM_MONSTER_DEFAULT &&
                      !out.flags && discarded.count == UINT32_MAX && discarded.commands[0].kind == RM_ACTION_LAUNCH);
                CHECK(runtime_mods_error_count(ids[i]) == 1);
                v.base.hp = 20;
                CHECK(rm_monster_think(monster_owners[i], &v, &out) == 7u + i);
                v.base.flags = RM_MONSTER_RETIRED;
                CHECK(rm_monster_think(monster_owners[i], &v, &out) == RM_MONSTER_DEFAULT && !out.flags);
                v.base.hp = 0;
                for (int j = 0; j < 2; ++j)
                    CHECK(rm_monster_think(monster_owners[i], &v, &out) == RM_MONSTER_DEFAULT && !out.flags);
                CHECK(runtime_mods_error_count(ids[i]) == 3 && !runtime_mods_monster_ready(ids[i]));
                CHECK(runtime_mods_monster_ready(ids[0]));
                if (i == 1) CHECK(runtime_mods_monster_ready(ids[2]));
            }
        } else CHECK(!f && !sink[0]);
        stop();
        rm_scene_present();
        memset(sink, 0, sizeof sink);
        rm_pcm_mix(sink, 1, 48000, NULL);
        CHECK(!sink[0] && !runtime_mods_monster_ready(ids[2]));
    }
    puts("Native/Lua/WASM catalog, monster frames, traps, scene, voices and rollback tested");
}

static void test_monster_dispatch(void) {
    const char *ids[] = {"native-monster1", "native-monster2"};
#ifdef _WIN32
    const char *ini = "kind=native\nnative=monster.dll\nnative_abi_min=17\n";
#else
    const char *ini = "kind=native\nnative=monster.so\nnative_abi_min=17\n";
#endif
    mod(ids[0], ini, "");
    mod(ids[1], ini, "");
    RmMonsterViewV2 view = {
        .base = {.size = sizeof(RmMonsterFrameV1), .version = 1, .instance = 7, .move = 5},
        .size = sizeof view, .version = 2, .joint_mask = 1, .joint = {{24.f}}};
    RmMonsterControlV2 control = {0};
    for (monster_result = 0; monster_result <= 1; ++monster_result) {
        monster_count = 0;
        start(ids, 2);
        CHECK(runtime_mods_loaded_count() == 2 && runtime_mods_content_pending());
        CHECK(!runtime_mods_monster_ready(ids[0]) && !runtime_mods_monster_ready(ids[1]));
        Rows *rows = diagnostic_rows(0);
        const RmUiRow *first = row_find(rows, "rm.manage.diagnostic.native-monster1");
        CHECK(first && strstr(first->title, "pending"));
        const RmUiRow *hdr = row_find(rows, "rm.manage.hdr.native-monster1");
        CHECK(hdr && strstr(hdr->help, "native=monster."));
        runtime_mods_content_drain(NULL, accept_monster_batch);
        rows = diagnostic_rows(0);
        first = row_find(rows, "rm.manage.diagnostic.native-monster1");
        const RmUiRow *second = row_find(rows, "rm.manage.diagnostic.native-monster2");
        CHECK(first && strstr(first->title, monster_result ? "rejected (rc=1) invalid move" : "registered"));
        CHECK(second && !strstr(second->help, "invalid move"));
        const RmUiRow *toggle = row_find(mod_list(2), "rm.manage:priority:native-monster1");
        CHECK(toggle && strstr(toggle->help, monster_result ? "注册被拒绝" : "注册成功"));
        CHECK(runtime_mods_loaded_count() == 2 && !runtime_mods_failed_count());
        CHECK(monster_count == 2 && monster_owners[0] != monster_owners[1] && !rm_monster_batch_owner());
        CHECK(!runtime_mods_content_pending());
        CHECK(runtime_mods_monster_ready(ids[0]) == !monster_result);
        CHECK(runtime_mods_monster_ready(ids[1]) == !monster_result);
        CHECK(rm_monster_think(0, &view, &control) == RM_MONSTER_DEFAULT);
        CHECK(rm_monster_think(UINT32_MAX, &view, &control) == RM_MONSTER_DEFAULT);
        view.size--;
        CHECK(rm_monster_think(monster_owners[0], &view, &control) == RM_MONSTER_DEFAULT);
        view.size++;
        view.base.version++;
        CHECK(rm_monster_think(monster_owners[1], &view, &control) == RM_MONSTER_DEFAULT);
        view.base.version--;
        control = (RmMonsterControlV2){0};
        uint32_t a = rm_monster_think(monster_owners[0], &view, &control);
        CHECK(!control.flags);
        uint32_t b = rm_monster_think(monster_owners[1], &view, &control);
        float sink[6] = {0};
        rm_pcm_mix(sink, 1, 48000, NULL);
        if (!monster_result) {
            CHECK(a == 6 && b == 7 && control.flags == RM_CONTROL_TURN && control.turn_degrees == 24.f);
            CHECK(sink[0] == .375f && sink[1] == .1875f);
            test_monster_observations(monster_owners[1], view);
        } else {
            CHECK(a == RM_MONSTER_DEFAULT && b == RM_MONSTER_DEFAULT && !control.flags);
            CHECK(sink[0] == 0 && sink[1] == 0);
        }
        stop();
        CHECK(!runtime_mods_monster_ready(ids[0]));
        memset(sink, 0, sizeof sink);
        rm_pcm_mix(sink, 1, 48000, NULL);
        CHECK(sink[0] == 0 && sink[1] == 0);  // pending second sample retired with its owner
    }
    start(ids, 1);
    runtime_mods_content_drain(NULL, NULL);
    const RmUiRow *diag = row_find(diagnostic_rows(0), "rm.manage.diagnostic.native-monster1");
    CHECK(diag && strstr(diag->title, "adapter unavailable") && !strstr(diag->help, "invalid move"));
    CHECK(!runtime_mods_monster_ready(ids[0]) && !runtime_mods_content_pending());
    stop();
    puts("V1/V2 monster dispatch, batch ownership, rejection, PCM and shutdown OK");
}


#include "style_module_fixture.h"
static uint32_t check_style_batch(Cpu *cpu, const char *json, uint32_t len) {
    (void)cpu;
    uint32_t n;
    const void *image = rm_style_batch(&n);
    CHECK(!rm_monster_batch_owner() && len == sizeof style_json - 1 && !strcmp(json, style_json));
    CHECK(image && n == sizeof style_code && !memcmp(image, style_code, n));
    ++batches;
    return 0;
}

static void test_style_module(const char *ini, const char *lua, int expected) {
    const char *ids[] = {"forge-content-c"};
    uint32_t n;
    mod(ids[0], ini, lua);
    batches = 0;
    start(ids, 1);
    CHECK(runtime_mods_loaded_count() == expected && runtime_mods_failed_count() == !expected);
    CHECK(!rm_style_batch(&n) && !n);
    runtime_mods_content_drain(NULL, check_style_batch);
    CHECK(batches == expected && !rm_style_batch(&n) && !n && !runtime_mods_content_pending());
    stop();
}

#if defined(__linux__) || defined(_WIN32)
static int drawing_controller;
static void controller_rect(float x, float y, float x2, float y2, uint32_t color, float rounding) {
    RmMonsterHookV1 nested = {.size = sizeof nested, .event = RM_HOOK_REQUEST, .args = {0,0,42}};
    CHECK(!rm_monster_hook(drawing_controller, &nested));
    screen_rect(x, y, x2, y2, color, rounding);
}
#endif
extern void test_lua_effects(void);
void start_lua_effects(const char *first, const char *second) {
    const char *ids[] = {"lua-fx-a","lua-fx-b"};
    static const unsigned char efk[32] = {'E','F','K','E',0,0,0,0,'B','I','N','_',16,0,0,0,'S','K','F','E',18,7};
    static const unsigned char png[8] = {137,80,78,71,13,10,26,10};
    mod(ids[0], "", first);
    if (second) mod(ids[1], "", second);
    put_bytes("lua-fx-a/effects/test.efkefc", efk, sizeof efk);
    put_bytes("lua-fx-a/effects/sub/test.efkefc", efk, sizeof efk);
    put_bytes("lua-fx-a/effects/sub/p.png", png, sizeof png);
    put_bytes("lua-fx-a/effects/bad.png", efk, sizeof efk);
    put_bytes("lua-fx-b/effects/test.efkefc", efk, sizeof efk);
    start(ids, second ? 2 : 1);
}

static int wasm_tests_enabled(void) {
    const char *skip = getenv("RM_TEST_SKIP_WASM");
    return rm_wasm_available() && (!skip || *skip != '1');
}
#ifdef RM_USE_WAMR
extern void test_wasm_effects(RmMod *a, RmMod *b, RmMod *missing);
extern void test_wasm_effects_invalid(RmMod *mod, int bad_files);
void test_wasm_service_config(void) {
    const char *ids[] = {"camera-wasm"};
    mod(ids[0], "kind = wasm\nwasm = CONFIG.wasm\n", "");
    put("camera-wasm/config.ini", "quality=1\n");
    start(ids, 1);
    g_notify_count = 0;
    runtime_mods_frame(1);
    CHECK(runtime_mods_loaded_count() == 1 && !runtime_mods_error_count(ids[0]));
    CHECK(g_notify_count == 1 && !strcmp(g_notice_text, "configured"));
    stop();
}
static void test_wasm_playback(void) {
    // Same synthetic EFKE envelope as test_effects.cpp; never passed to the SDK.
    static const unsigned char efk[32] = {'E','F','K','E',0,0,0,0,'B','I','N','_',16,0,0,0,'S','K','F','E',18,7};
    put_bytes("wasm-effects/effects/0/test.efkefc", efk, sizeof efk);
    RmMod *mods = calloc(3, sizeof *mods);
    CHECK(mods != NULL);
    if (!mods) return;
    for (int i = 0; i < 3; ++i) {
        mods[i].is_wasm = 1;
        snprintf(mods[i].dir, sizeof mods[i].dir, "%s/wasm-effects%s", g_mods, i == 2 ? "-missing" : "");
        snprintf(mods[i].wasm_path, sizeof mods[i].wasm_path, "%s/wasm-effects/mod.wasm", g_mods);
    }
    test_wasm_effects(mods, mods + 1, mods + 2);
    snprintf(mods[2].dir, sizeof mods[2].dir, "%s/wasm-effects", g_mods);
    for (int i = 1; i <= 4; ++i) {
        snprintf(mods[2].wasm_path, sizeof mods[2].wasm_path, "%s/wasm-effects/bad%d.wasm", g_mods, i);
        test_wasm_effects_invalid(mods + 2, i >= 3);
    }
    free(mods);
}
#endif
static void test_wasm_v18(void) {
    printf("\n== v18 WASM query imports (rm_capability_version/flags, rm_stage, rm_mod_ready, rm_mod_state) ==\n");
    const char *ids[] = {"wasm-v18"};
    mod(ids[0], "kind=wasm\nwasm=mod.wasm\n", "");
    g_notify_count = 0;
    start(ids, 1);
    printf("wasm-v18: loaded=%d failed=%d err=%s\n", runtime_mods_loaded_count(), runtime_mods_failed_count(),
           runtime_mods_last_init_error());
    CHECK(runtime_mods_loaded_count() == 1 && runtime_mods_failed_count() == 0);
    CHECK(rm_host_stage() == RM_STAGE_READY && rm_mod_ready_v1(NULL, "wasm-v18") == 1);
    CHECK(g_notify_count == 0);
    runtime_mods_frame(0.016f);
    printf("wasm-v18: notify=%d '%s/%s'\n", g_notify_count, g_notice_title, g_notice_text);
    CHECK(g_notify_count == 1 && !strcmp(g_notice_title, "wasm-v18") && !strcmp(g_notice_text, "ok"));
    stop();
}
static void test_wasm_raw(void) {
    printf("\n== WASM raw full-frame call + hook call frame (rm_guest_call_raw / rm_call_point_raw) ==\n");
    if (!wasm_tests_enabled()) return;
    const char *ids[] = {"wasm-raw"};
    g_notify_count = 0;
    g_notice_title[0] = g_notice_text[0] = 0;
    start(ids, 1);
    printf("wasm-raw: loaded=%d failed=%d err=%s\n", runtime_mods_loaded_count(), runtime_mods_failed_count(),
           runtime_mods_last_init_error());
    CHECK(runtime_mods_loaded_count() == 1 && runtime_mods_failed_count() == 0);
    Cpu c;
    memset(&c, 0, sizeof c);
    c.r[13] = 0x12018000u;
    g_cur_cpu = &c;
    g_original_calls = 0;
    g_fixture_runs = 0;
    runtime_mods_frame(0.016f);
    g_cur_cpu = NULL;
    printf("wasm-raw: notify=%d '%s/%s' originals=%d runs=%d errors=%d\n", g_notify_count, g_notice_title,
           g_notice_text, g_original_calls, g_fixture_runs, runtime_mods_error_count("wasm-raw"));
    CHECK(g_notify_count == 1 && !strcmp(g_notice_title, "wasm-raw") && !strcmp(g_notice_text, "ok"));
    CHECK(g_fixture_runs == 3);  // hooked raw + original call_point_raw + NULL r/v raw call
    CHECK(runtime_mods_error_count("wasm-raw") == 0);
    stop();
}
static unsigned controller_index, controller_reject;
static uint32_t controller_send(Cpu *cpu, const char *json, uint32_t len) {
    uint32_t owner = rm_monster_batch_owner(), bytes;
    const void *image = rm_style_batch(&bytes);
    ++controller_index;
    if (image) {
        CHECK(!owner && bytes == sizeof style_code && !memcmp(image, style_code, bytes));
    } else {
        CHECK(len && !bytes && (owner & 0x80000000));
        RmMonsterHookV1 preflight = {.size=sizeof preflight, .event=RM_HOOK_BATCH_RESULT, .species=77};
        CHECK(rm_monster_hook(owner & 0x3fffffff, &preflight));
        CHECK(!rm_monster_hook((owner & 0x3fffffff)==1 ? 2 : 1, &preflight));
        if (len == 2 && *json == '[') CHECK(owner == 0x80000002u);
        else CHECK((owner & 0xc0000000) == 0xc0000000);
        if (len > 2 && *json == 'x') CHECK(len == RM_CONTENT_BATCH_MAX - strlen(style_json) - 12);
        if (len > 2 && *json == 'y') CHECK(len == RM_CONTENT_BATCH_MAX);
    }
    rm_host_content_note(1, 61000 + controller_index, NULL, 0);
    if (controller_index == 2)
        rm_host_content_note(7, 61002, "player\\mot\\x", 12);
    return controller_index == controller_reject;
}
static int controller_op(void *user, RmMonsterOpV1 *op, const char *json, uint32_t len) {
    ++*(int *)user;
    if (op->op == RM_MOP_MATERIAL) {
        CHECK(op->slot == 3 && len == 4 && !memcmp(json, "glow", len));
        op->result[0] = 77;
        return 0;
    }
    CHECK(op->op == RM_MOP_PROGRAM && op->slot == 2 && op->values[0] == -1.25f && op->args[0] == UINT32_MAX);
    CHECK(len == 2 && !memcmp(json, "{}", len) && !op->result[0] && !op->data[1]);
    op->result[0] = 0x87654321;
    op->data[1] = 0.125f;
    return 0;
}
static void test_controllers(void) {
    puts("== independent update/HUD, RM ownership, batches, callback errors and rollback ==");
    const char *ids[] = {"rm-native", "rm-lua", "rm-wasm"};
    int n = wasm_tests_enabled() ? 3 : 2;
#ifdef _WIN32
    mod(ids[0], "kind=native\nnative=controller.dll\nnative_abi_min=17\n", "");
#else
    mod(ids[0], "kind=native\nnative=controller.so\nnative_abi_min=17\n", "");
#endif
    mod(ids[2], "kind=wasm\nwasm=controller.wasm\n", "");
    mod(ids[1], "", "local t,d,receipts = 0,0,0\n"
        "assert(rm.content_claim('custom',23) and rm.content_meta('custom',23,'hello'))\n"
        "assert(rm.content_meta_get('custom',23)=='hello' and rm.instance_create('custom',23,0))\n"
        "assert(not rm.hud_rect(1,2,3,4,0) and not rm.register_controller_v1())\n"
        "assert(rm.register_controller_v1(function(dt) assert(dt==0.25); t=t+1 end, function(w,h,m)\n"
        "assert(w==960 and h==540 and m and rm.hud_rect(1,2,3,4,0x55667788,2)); d=d+1\n"
        "assert(rm.hud_circle(5,6,7,0x12345678) and rm.hud_triangle(10,11,12,13,14,15,0xabcdef01))\n"
        "assert(rm.hud_text(1,2,18,0x11223344,'A中') and rm.hud_measure(18,'A中')==24)\n"
        "assert(rm.hud_image(3,0,0,20,40,0.25,0,0.75,1,0x01020304)) end, function(e)\n"
        "assert(e.size==64 and rm.HOOK_HUNTER_HIT==25 and rm.HOOK_AI_SET==39 and rm.HOOK_AILMENT_METER==41)\n"
        "if e.event==rm.HOOK_BATCH_RESULT then assert(not rm.monster_op_v1{op=rm.MOP_RESOURCE,slot=77})\n"
        "if e.args[1]==3 then receipts=receipts+1; assert(e.species==0 and e.args[4]==10)\n"
        "assert(e.args[2]==receipts+(receipts>2 and 1 or 0)) end; return 0 end\n"
        "if e.event==rm.HOOK_DRIVE then local p=rm.monster_op_v1{op=rm.MOP_PROGRAM,slot=2,args={4294967295},values={-1.25},json='{}'}\n"
        "assert(p.result[1]==0x87654321 and p.data[2]==0.125 and not rm.monster_op_v1{op=rm.MOP_ACTION,json='x'})\n"
        "assert(not rm.monster_op_v1{op=rm.MOP_PROFILE,json=string.rep('x',8193)})\n"
        "local q={op=rm.MOP_PROGRAM,slot=2,args={4294967295},values={-1.25},json='{}'}\n"
        "assert(rm.HOOK_HIT_ACCEPTED==63 and rm.MOP_CARRY==63 and rm.monster_op_v1{op=rm.MOP_MATERIAL,slot=3,json='glow'}.result[1]==77)\n"
        "for i=3,64 do assert(rm.monster_op_v1(q)) end; assert(not rm.monster_op_v1(q)) end\n"
        "if e.event>=rm.HOOK_HUNTER_HIT then return e.event,e.args[1],e.args[4],2 end\n"
        "if e.event==rm.HOOK_REQUEST and e.args[3]==42 then assert(receipts==9); return t,d,e.species,2 end end))\n"
        "assert(not rm.register_controller_v1(function() end))\n"
        "local j=rm.asset_read('style.json'); assert(rm.register_content('{}'))\n"
        "assert(rm.register_monsters_v2('[]',function() return 5 end))\n"
        "assert(not rm.register_monsters_v2('[]',function() end))\n"
        "assert(rm.register_style_module_v1(j,rm.asset_read('test.rms')))\n"
        "for i=1,4 do assert(rm.register_content('{}')) end\n"
        "assert(rm.register_content(string.rep('x',1048576-#j-12)))\n"
        "assert(rm.register_content(string.rep('y',1048576)))\n"
        "assert(rm.register_content('{}'))\n"
        "assert(not rm.register_content(string.rep('z',1048577)))\n");
    put_bytes("rm-lua/test.rms", (const unsigned char *)style_code, sizeof style_code);
    put("rm-lua/style.json", style_json);
    RmMonsterHookV1 msg = {.size = sizeof msg, .event = RM_HOOK_REQUEST, .species = 223, .args = {0,0,42}};
    for (int pass = 0; pass <= 2; ++pass) {
        controller_index = 0;
        // First Lua batch rejected, or RMS1 rejected after V2 was committed.
        controller_reject = pass * 2;
        int panels = n - (pass != 0);
        start(ids, n);
        CHECK(runtime_mods_loaded_count() == n && !runtime_mods_ui_panel_count());
        runtime_mods_frame(.25f);
        CHECK(!rm_monster_hook(1, &msg));
        if (!pass) {
            save_report();
            CHECK(strstr(report_json, "\"batch\":\"pending\"") && !strstr(report_json, "\"content\":["));
        }
        runtime_mods_content_drain(NULL, controller_send);
        save_report();
        CHECK((strstr(report_json, "\"path\":\"player/mot/x\"") != NULL) == (pass != 1));
        if (pass == 2) {
            CHECK(strstr(report_json, "\"accepted_batches\":2,\"batch_rc\":1"));
            CHECK(strstr(report_json, "\"id\":61003") && !strstr(report_json, "\"id\":61004"));
        }
        CHECK(controller_index == (unsigned)n + (pass ? controller_reject - 2 : 9));
        CHECK(runtime_mods_ui_panel_count() == panels && runtime_mods_monster_ready(ids[1]) == (pass != 1));
        CHECK(!rm_monster_hook(0, &msg) && !rm_monster_hook(42, &msg));
        runtime_mods_frame(.25f);
        for (int i=1; i<=n; ++i) {
            if (pass && i == 2) { CHECK(!rm_monster_hook(i, &msg)); continue; }
            CHECK(rm_monster_hook(i, &msg) && msg.species == 223 && msg.result[0] == 1 && !msg.result[1] &&
                  msg.result[2] == 223 && msg.result[3] == (unsigned)i);
        }
#if defined(__linux__) || defined(_WIN32)
        RmHudFrame hud = {sizeof hud, RM_HUD_VERSION, 960, 540, 1, test_hud_image, controller_rect, screen_circle,
                          screen_triangle, screen_text, screen_measure};
        screen_ops = hud_seen = 0;
        for (int i=0; i<panels; ++i) {
            drawing_controller = i + 1 + (pass && i);
            CHECK(runtime_mods_ui_draw_hud(i, &hud));
        }
        CHECK(screen_ops == n + (pass ? -1 : 4) && hud_seen == !pass);
        runtime_mods_frame(.25f);
        for (int i=1; i<=n; ++i) {
            if (pass && i == 2) continue;
            CHECK(rm_monster_hook(i, &msg) && msg.result[0] == 2 && msg.result[1] == 1);
        }
#endif
        RmMonsterHookV1 ext = {.size = sizeof ext, .args = {0x80000001,0,0,UINT32_MAX}};
        for (int i=1; i<=n; ++i) {
            if (pass && i == 2) continue;
            for (ext.event=RM_HOOK_HUNTER_HIT; ext.event<=RM_HOOK_HIT_ACCEPTED; ++ext.event) {
                if (ext.event==RM_HOOK_BATCH_RESULT) continue;
                int calls = 0;
                CHECK(rm_monster_hook_scoped(i, &ext, controller_op, &calls) && calls == (ext.event == RM_HOOK_DRIVE ? (i==2 ? 64 : 2) : 0) &&
                      ext.result[0] == ext.event && ext.result[1] == ext.args[0] &&
                      ext.result[2] == UINT32_MAX && ext.result[3] == (unsigned)i);
            }
            ext.event=RM_HOOK_BATCH_RESULT;
            CHECK(!rm_monster_hook(i, &ext)); // Registration events only run during the submitting batch.
            ext.event=RM_HOOK_HIT_ACCEPTED+1;
            CHECK(!rm_monster_hook(i, &ext)); // All fixtures would accept an unknown event.
        }
        msg.event = RM_HOOK_TICK;
        for (int i=1; i<=n; ++i) CHECK(!rm_monster_hook(i, &msg));
        msg.event = RM_HOOK_REQUEST;
        stop();
        CHECK(!rm_monster_hook(1, &msg));
    }
    const char *alone[] = {"rm-alone", "rm-error", "rm-rollback"};
    mod(alone[0], "", "local t=0; assert(rm.register_controller_v1(function() t=t+1 end,nil,function() return t end))");
    mod(alone[1], "", "assert(rm.register_controller_v1(function() error('controlled') end,function() end))");
    mod(alone[2], "", "assert(rm.register_controller_v1(nil,function() end)); error('rollback')");
    start(alone,3);
    CHECK(runtime_mods_loaded_count()==2 && runtime_mods_failed_count()==1 && runtime_mods_ui_panel_count()==1);
    for (int i=0;i<4;++i) runtime_mods_frame(.25f);
    CHECK(runtime_mods_ui_panel_count()==0 && rm_monster_hook(1,&msg) && msg.result[0]==4);
    stop();
}

static void test_style_modules(void) {
    puts("== RMS1 style module: Lua, Native, WASM and init rollback ==");
    put_bytes("forge-content-c/test.rms", (const unsigned char *)style_code, sizeof style_code);
    put("forge-content-c/style.json", style_json);
    const char *lua = "local s = rm.asset_read('style.json')\n"
                      "assert(not rm.register_style_module_v1(s, 'RMS1'))\n"
                      "assert(rm.register_style_module_v1(s, rm.asset_read('test.rms')))\n";
    test_style_module("", lua, 1);
    test_style_module("", "assert(rm.register_style_module_v1(rm.asset_read('style.json'), rm.asset_read('test.rms')))\nerror('rollback')", 0);
#ifdef _WIN32
    test_style_module("kind = native\nnative = style.dll\nnative_abi_min = 17\n", "", 1);
#else
    test_style_module("kind = native\nnative = style.so\nnative_abi_min = 17\n", "", 1);
#endif
#ifdef RM_USE_WAMR
    if (wasm_tests_enabled())
        test_style_module("kind = wasm\nwasm = style.wasm\n", "", 1);
#endif
}

static void test_content_batch(void) {
    bridge_backend = "lua";
    const char *ids[] = {"forge-bridge", "forge-rows", "forge-rollback", "forge-invalid"};
    prepare_selection(ids, 1);
    runtime_mods_init("test-version");
    CHECK(!runtime_mods_failed_count() && runtime_mods_content_pending());
    runtime_mods_content_drain(NULL, check_content_batch);
    CHECK(batches == 1 && !runtime_mods_content_pending());
    batches = 0;
    stop();
    start(ids, 4);
    CHECK(runtime_mods_content_pending());
    CHECK(runtime_mods_loaded_count() == 3 && runtime_mods_failed_count() == 1);
    runtime_mods_content_drain(NULL, check_content_batch);
    CHECK(!runtime_mods_content_pending());
    runtime_mods_content_drain(NULL, check_content_batch);
    CHECK(batches == 2);
    stop();
#ifdef _WIN32
    test_content_c("native", "kind = native\nnative = bridge.dll\nnative_abi_min = 17\n");
#else
    test_content_c("native", "kind = native\nnative = bridge.so\nnative_abi_min = 17\n");
#endif
#ifdef RM_USE_WAMR
    if (wasm_tests_enabled())
        test_content_c("wasm", "kind = wasm\nwasm = bridge.wasm\n");
#endif
}

static int many_content_batches;
static uint32_t count_content_batches(Cpu *cpu, const char *json, uint32_t len) {
    (void)cpu;
    (void)json;
    CHECK(len == 200000 && many_content_batches < 9);
    many_content_batches++;
    return 0;
}

static void test_content_batches_dynamic(void) {
    puts("== startup batches: no mod total or 8-batch cap; per-batch guest scratch remains ==");
    const char *ids[] = {"content-many"};
    mod(ids[0], "", "local s=string.rep('a',200000)\n"
                    "for i=1,9 do assert(rm.register_content(s)) end\n"
                    "assert(not rm.register_content(string.rep('b',1048577)))\n");
    many_content_batches = 0;
    start(ids, 1);
    CHECK(runtime_mods_loaded_count() == 1 && runtime_mods_failed_count() == 0);
    CHECK(runtime_mods_content_pending());
    runtime_mods_content_drain(NULL, count_content_batches);
    CHECK(many_content_batches == 9 && !runtime_mods_content_pending());
    stop();
}

static void test_mhgu_arts_list(void) {
    printf("\n== mhgu arts list: art_compatible allow-list (0x477848) + art_ready disabled for art_slots=0 (0x4A26C8) ==\n");
    hit_fake_setup(0x12008400, 78);
    ST32(0x12010060u, 0);
    const char *ids[] = {"registry-artlist"};
    start(ids, 1);
    CHECK(runtime_mods_loaded_count() == 1 && runtime_mods_failed_count() == 0);
    hit_call(0, 0x12008400, 0x12006000);  // equip artlist:a (style filter: arts {100,200}, art_slots=2)
    uint32_t a100 = hook_call3(0x477848u, 0x12000000u, 7u, 100u);
    uint32_t a200 = hook_call3(0x477848u, 0x12000000u, 7u, 200u);
    uint32_t a150 = hook_call3(0x477848u, 0x12000000u, 7u, 150u);
    uint32_t r2 = hook_call_addr(0x4A26C8u, 0x12000000u, 0u);
    printf("arts list active(a): 100=%u 200=%u 150=%u ready=%u\n", a100, a200, a150, r2);
    CHECK(a100 == 1u && a200 == 1u && a150 == 0u);
    CHECK(r2 != 0u);  // art_slots=2: art_ready not overridden (original dispatch / r0 unchanged)
    CHECK(runtime_mods_error_count("registry-artlist") == 0);
    stop();
    const char *zids[] = {"registry-artzero"};
    start(zids, 1);
    CHECK(runtime_mods_loaded_count() == 1 && runtime_mods_failed_count() == 0);
    hit_call(0, 0x12008400, 0x12006000);  // equip artzero:b (no arts list, art_slots=0)
    uint32_t b100 = hook_call3(0x477848u, 0x12000000u, 7u, 100u);
    CHECK(hook_call_addr(0x4A26C8u, 0x12000000u, 0u) != 0);  // another actor
    uint32_t r0 = hook_call_addr(0x4A26C8u, 0x12002000u, 0u);
    printf("arts zero active(b): 100=%u ready=%u errors=%d\n", b100, r0, runtime_mods_error_count("registry-artzero"));
    CHECK(b100 != 1u);  // no arts list: compatibility not overridden
    CHECK(r0 == 0u);         // art_slots=0 disables art_ready
    CHECK(runtime_mods_error_count("registry-artzero") == 0);
    stop();
    CHECK(hook_call3(0x477848u, 0x12000000u, 7u, 100u) != 1u);  // hooks gone after unload
    CHECK(hook_call_addr(0x4A26C8u, 0x12000000u, 0u) != 0u);
}

static void test_mhgu_art_capacity(void) {
    printf("\n== mhgu art_slots: hooks GU art_capacity (0x4778AC) only while a style with art_slots is active ==\n");
    hit_fake_setup(0x12008400, 78);
    g_notify_count = 0;
    const char *ids[] = {"registry-arts"};
    start(ids, 1);
    CHECK(runtime_mods_loaded_count() == 1 && runtime_mods_failed_count() == 0);
    uint32_t orig = hook_call_addr(0x4778ACu, 0x12000000u, 5u);
    printf("art-capacity inactive: %u (original dispatch), ", orig);
    CHECK(orig == 0xABCDu);
    hit_call(0, 0x12008400, 0x12006000);  // equip -> style active
    uint32_t now = hook_call_addr(0x4778ACu, 0x12000000u, 5u);
    printf("active: %u (style art_slots=2), errors=%d\n", now, runtime_mods_error_count("registry-arts"));
    CHECK(now == 2);
    CHECK(runtime_mods_error_count("registry-arts") == 0);
    stop();
    uint32_t after = hook_call_addr(0x4778ACu, 0x12000000u, 5u);
    CHECK(after != 2);  // hook removed / inactive after unload (no override)
}

static void test_mhgu_content_meta(void) {
    printf("\n== mhgu global content metadata: cross-mod meta get/list, released on unload ==\n");
    setup_fake_player();
    g_notify_count = 0; g_notice_title[0] = 0; g_notice_text[0] = 0;
    const char *both[] = {"registry-id-a", "registry-meta-reader"};
    start(both, 2);
    printf("meta: loaded=%d failed=%d notices=%d title=%s text=%s\n", runtime_mods_loaded_count(), runtime_mods_failed_count(),
           g_notify_count, g_notice_title, g_notice_text);
    CHECK(runtime_mods_loaded_count() == 2 && runtime_mods_failed_count() == 0);
    CHECK(g_notify_count == 2 && !strcmp(g_notice_title, "regmeta"));
    CHECK(strstr(g_notice_text, "ok n=1 owner=registry-id-a") != NULL);
    CHECK(strstr(g_notice_text, "\"id\":\"id-a:blade\"") != NULL);
    CHECK(strstr(g_notice_text, "\"piece_id\":32576") != NULL);
    stop();
    g_notify_count = 0; g_notice_text[0] = 0;
    const char *alone[] = {"registry-meta-reader"};
    start(alone, 1);
    printf("meta after unload: loaded=%d notice=%s\n", runtime_mods_loaded_count(), g_notice_text);
    CHECK(runtime_mods_loaded_count() == 1 && runtime_mods_failed_count() == 0);
    CHECK(g_notify_count == 1 && strstr(g_notice_text, "bad n=0 owner=nil meta=nil styles=0 smeta=nil") != NULL);
    stop();
    g_notify_count = 0; g_notice_text[0] = 0;
    const char *sty[] = {"registry-test", "registry-meta-reader"};
    start(sty, 2);
    printf("style meta: loaded=%d failed=%d text=%s\n", runtime_mods_loaded_count(), runtime_mods_failed_count(), g_notice_text);
    CHECK(runtime_mods_loaded_count() == 2 && runtime_mods_failed_count() == 0);
    CHECK(g_notify_count == 2 && strstr(g_notice_text, "bad n=1 owner=nil meta=nil styles=1") != NULL);
    CHECK(strstr(g_notice_text, "\"id\":\"regtest:valor\"") != NULL);
    CHECK(strstr(g_notice_text, "\"style_id\":10") != NULL);
    CHECK(strstr(g_notice_text, "\"art_slots\":3") != NULL);
    stop();
}

static void test_guest_callback(void) {
#ifdef _WIN32
    mod("native-test", "kind=native\nnative=callback.dll\nnative_abi_min=17\n", "");
#else
    mod("native-test", "kind=native\nnative=callback.so\nnative_abi_min=17\n", "");
#endif
    const char *ids[] = {"native-test"};
    start(ids, 1);
    CHECK(runtime_mods_loaded_count() == 1);
    uint32_t entry = LD32(0x12000020u);
    Cpu c = {0};
    c.pc = entry; c.r[13] = 0x10000000u; c.r[14] = 77;
    c.r[0] = 2; c.r[3] = 5;
    runtime_mod_guest_callback(&c);
    CHECK(c.r[0] == 17 && c.r[3] == 5);
    c.r[0] = 1; g_original_calls = 0;
    runtime_mod_guest_callback(&c);
    CHECK(c.r[0] == 3 && g_original_calls == 1);
    stop();
    c.pc = entry;
    runtime_mod_guest_callback(&c);
    CHECK(c.r[0] == 0);
}

static void test_native_weapon(void) {
    printf("\n== P4 C content library (native): register/lookup/clone/patch/equip/unequip ==\n");
    setup_fake_player();
#ifdef _WIN32
    const char *lib = "native-weapon-mod.dll";
#else
    const char *lib = "native-weapon-mod.so";
#endif
    char extra[256];
    snprintf(extra, sizeof extra, "kind = native\nnative = %s\n", lib);
    mod("native-weapon", extra, "");
    const char *ids[] = {"native-weapon"};
    start(ids, 1);
    printf("native-weapon: loaded=%d failed=%d err=%s\n", runtime_mods_loaded_count(), runtime_mods_failed_count(), runtime_mods_last_init_error());
    CHECK(runtime_mods_loaded_count() == 1 && runtime_mods_failed_count() == 0);
    uint32_t r = hit_call(5, 3, 2);
    printf("native-weapon: result=0x%x piece=%u look=%u errors=%d\n", r, LD16(0x12003018 + 6), LD16(0x12003018 + 8), runtime_mods_error_count("native-weapon"));
    CHECK((r & 0x0FFFFFFFu) == 0x0ABBCCDDu && (r & 0x50000000u) == 0x50000000u);  // direct + slot-layout probe both ok
    CHECK(LD16(0x12003018 + 6) == 0x7F01u);
    CHECK(LD16(0x12003018 + 8) == 3u);
    CHECK(runtime_mods_error_count("native-weapon") == 0);
    stop();
    printf("native-weapon after unload: piece=%u look=%u (expected 1/1)\n", LD16(0x12003018 + 6), LD16(0x12003018 + 8));
    CHECK(LD16(0x12003018 + 6) == 1u && LD16(0x12003018 + 8) == 1u);
}

static void test_content_slot_layout(void) {
    printf("\n== P4 content slot layout: lookup returns slot -> clone slot+object, patch object (auto) ==\n");
    setup_fake_player();
    g_fake_weapon_data = 0x10000280;            // slot entry returned by lookup for base id 1
    memset(G2H(0x10000280), 0, 0x200);
    ST32(0x10000280, 0x10000300);               // slot[0] = object pointer
    memset(G2H(0x10000300), 0x5A, 0x100);
    ST32(0x10000300 + 0x14, 0x12345678);
    const char *ids[] = {"content-slot-test"};
    start(ids, 1);
    CHECK(runtime_mods_loaded_count() == 1 && runtime_mods_failed_count() == 0);
    uint32_t r = hit_call(5, 3, 2);
    printf("content slot: result=0x%x (expected 0xcafebabe), errors=%d\n", r, runtime_mods_error_count("content-slot-test"));
    CHECK(r == 0xCAFEBABEu);
    CHECK(runtime_mods_error_count("content-slot-test") == 0);
    stop();
}

static void test_fp_call(void) {
    printf("\n== P5 hard-float guest_call_fp: int+float (s0), int+double (d0) return, mixed rejected ==\n");
    const char *ids[] = {"fp-test"};
    start(ids, 1);
    CHECK(runtime_mods_loaded_count() == 1 && runtime_mods_failed_count() == 0);
    uint32_t r = hit_call(5, 3, 2);
    printf("fp-test: result=%u (expected 15), errors=%d\n", r, runtime_mods_error_count("fp-test"));
    CHECK(r == 15);
    CHECK(runtime_mods_error_count("fp-test") == 0);
    stop();
}

static const char *LUA_NOOP = "rm.log('info', 'noop test mod')\n";

static void test_empty_rm_originals(void) {
    printf("\n== P5 regression: tracking-only interception must still run originals (empty/no-hook mod, zero mods) ==\n");
    const char *ids[] = {"noop-test"};
    mod("noop-test", "", LUA_NOOP);
    start(ids, 1);
    CHECK(runtime_mods_loaded_count() == 1 && runtime_mods_failed_count() == 0);
    g_original_calls = 0;
    uint32_t r = hit_call(5, 3, 2);  // game.hit: original = 3*5+2*3+2 = 23; no RM hooks/events at game.hit
    printf("noop game.hit => %u (expected 23), originals=%d\n", r, g_original_calls);
    CHECK(r == 23u && g_original_calls == 1);
    Cpu c;
    memset(&c, 0, sizeof c);
    c.r[0] = 7; c.r[13] = 0x10000000;
    g_cur_cpu = &c;
    runtime_mod_hook_enter(&c, 0x5DA8FCu);  // game.update original: r0 += 100
    g_cur_cpu = NULL;
    printf("noop game.update => %u (expected 107), originals=%d\n", c.r[0], g_original_calls);
    CHECK(c.r[0] == 107u && g_original_calls == 2);
    setup_fake_player();
    ST32(0x12006000 + 0x1428, 0x12007000);
    ST32(0x12007000 + 0x370, 100);
    Cpu sc;
    memset(&sc, 0, sizeof sc);
    sc.r[0] = 0x12006000; sc.r[1] = 3; sc.r[2] = 30; sc.r[3] = 2; sc.r[13] = 0x10000000;
    g_cur_cpu = &sc;
    runtime_mod_hook_enter(&sc, 0x29d6f8u);  // game.hit.damage original: accumulate (HP still 100)
    CHECK(LD32(0x12007000 + 0x370) == 100u);
    memset(&sc, 0, sizeof sc);
    sc.r[0] = 0x12006000; sc.r[13] = 0x10000000;
    runtime_mod_hook_enter(&sc, 0x297ddcu);  // game.hit.settle / apply original: HP subtraction must run
    g_cur_cpu = NULL;
    printf("noop game.hit.settle => hp %u (expected 70), originals=%d\n", LD32(0x12007000 + 0x370), g_original_calls);
    CHECK(LD32(0x12007000 + 0x370) == 70u && g_original_calls == 4);
    stop();
    // zero mods loaded at all: tracking is still enabled once runtime_mods_init runs
    start(NULL, 0);
    g_original_calls = 0;
    r = hit_call(5, 3, 2);
    printf("zero mods game.hit => %u (expected 23), originals=%d\n", r, g_original_calls);
    CHECK(r == 23u && g_original_calls == 1);
    stop();
}

static void test_hit_settle(void) {
    printf("\n== P5 hit settlement: game.hit.settle + rm.hit_context (attacker/target/part/damage/attack instance/HP) ==\n");
    setup_fake_player();
    // fake attack (0x12008000) owned by local player 0; fake monster (0x12006000) with status (0x12007000), HP 100
    ST32(0x12006000 + 0x1428, 0x12007000);
    ST16(0x12007000 + 0x1b6, 1234);
    ST32(0x12007000 + 0x370, 100);
    ST32(0x12007000 + 0x374, 100);
    ST32(0x12008000 + 0x0c, 0x12002000);
    ST16(0x12008000 + 0x34, 77);
    ST16(0x12008000 + 0x38, 45);
    ST8(0x12008000 + 0x6d, 1);
    ST8(0x12008000 + 0x3a, 0x12);
    ST32(0x12008000 + 0x70, 0);
    const char *ids[] = {"hit-settle-test"};
    start(ids, 1);
    CHECK(runtime_mods_loaded_count() == 1 && runtime_mods_failed_count() == 0);
    // only game.hit.settle (+ damage) hooks are subscribed: game.update and game.hit have no hooks/events and must
    // still run their originals (regression for the tracking-only early return)
    g_original_calls = 0;
    Cpu uc;
    memset(&uc, 0, sizeof uc);
    uc.r[0] = 5; uc.r[13] = 0x10000000;
    g_cur_cpu = &uc;
    runtime_mod_hook_enter(&uc, 0x5DA8FCu);
    g_cur_cpu = NULL;
    CHECK(uc.r[0] == 105u);
    ST16(0x12002000 + 1204, 123);
    ST32(0x12002000 + 1280, 0x41840000); // 16.5
    ST32(0x12008000 + 36, 0x40800000); // world Y=4
    ST16(0x12006000 + 46576, 57);
    ST32(0x12008000 + 48, 1);
    ST32(0x10000008, 0x1200e000);
    ST8(0x1200e006, 2);
    ST32(0x12007000 + 1048 + 8, 0x1200e020);
    ST8(0x1200e022, 49);
    uint32_t hr = hit_call(0, 0x12008000, 0x12006000);  // game.hit original = 2*attack + target
    ST32(0x10000008, 0);
    ST16(0x12002000 + 1204, 0); // capture, not a late read after the pose changes
    ST8(0x1200e022, 0);
    CHECK(hr == (uint32_t)(2u * 0x12008000u + 0x12006000u));
    CHECK(g_original_calls == 2);
    Cpu sc;
    memset(&sc, 0, sizeof sc);
    sc.r[0] = 0x12006000; sc.r[1] = 3; sc.r[2] = 30; sc.r[3] = 2; sc.r[13] = 0x10000000;
    g_cur_cpu = &sc;
    runtime_mod_hook_enter(&sc, 0x29d6f8u);  // game.hit.damage: pending (BEFORE changes damage 30 -> 25)
    uint32_t hp_mid = LD32(0x12007000 + 0x370);
    memset(&sc, 0, sizeof sc);
    sc.r[0] = 0x12006000; sc.r[13] = 0x10000000;
    runtime_mod_hook_enter(&sc, 0x297ddcu);  // game.hit.settle: confirmed apply
    g_cur_cpu = NULL;
    uint32_t r = sc.r[0];
    printf("hit-settle-test: result=%u (expected 63), hp_mid=%u (expected 100), hp now=%u (expected 75), errors=%d\n", r, hp_mid,
           LD32(0x12007000 + 0x370), runtime_mods_error_count("hit-settle-test"));
    CHECK(r == 63);
    CHECK(hp_mid == 100u);
    CHECK(LD32(0x12007000 + 0x370) == 75u);
    CHECK(runtime_mods_error_count("hit-settle-test") == 0);
    stop();
}

static void test_shared_api(void) {
    printf("\n== P5 shared state KV: set/get/exists/keys/delete, invalid key, missing value ==\n");
    remove("obj/runtime-mod-test/mods/shared/snap.v1");
    const char *ids[] = {"shared-test"};
    g_notify_count = 0; g_notice_text[0] = 0;
    start(ids, 1);
    printf("shared-test: loaded=%d failed=%d notify=%d '%s' errors=%d\n", runtime_mods_loaded_count(), runtime_mods_failed_count(),
           g_notify_count, g_notice_text, runtime_mods_error_count("shared-test"));
    CHECK(runtime_mods_loaded_count() == 1 && runtime_mods_failed_count() == 0);
    CHECK(g_notify_count == 1);
    CHECK(strstr(g_notice_text, "ok=true v={\"schema_version\":1,\"gauge\":42} ex=true n=1 del=true gone=false bad=nil missing=nil") != NULL);
    CHECK(runtime_mods_error_count("shared-test") == 0);
    stop();
    remove("obj/runtime-mod-test/mods/shared/snap.v1");
}

static void hit_fake_setup(uint32_t attack, uint16_t num) {
    setup_fake_player();
    ST32(0x1200D000u, 0);
    ST32(0x12006000 + 0x1428, 0x12007000);
    ST16(0x12007000 + 0x1b6, 1234);
    ST32(0x12007000 + 0x370, 100);
    ST32(0x12007000 + 0x374, 100);
    ST16(0x12002000 + 1204, 123);
    ST32(attack + 0x0c, 0x12002000);
    ST16(attack + 0x34, num);
    ST16(attack + 0x38, 45);
    ST8(attack + 0x6d, 1);
    ST8(attack + 0x3a, 0x12);
    ST32(attack + 0x70, 0);
}
static void hit_fake_damage(uint32_t target, uint32_t damage) {
    Cpu sc;
    memset(&sc, 0, sizeof sc);
    sc.r[0] = target; sc.r[1] = 3; sc.r[2] = damage; sc.r[3] = 2; sc.r[13] = 0x10000000;
    g_cur_cpu = &sc;
    runtime_mod_hook_enter(&sc, 0x29d6f8u);  // game.hit.damage: pending accumulation
    g_cur_cpu = NULL;
}
static void hit_fake_apply(uint32_t target, uint32_t *out_result) {
    Cpu sc;
    memset(&sc, 0, sizeof sc);
    sc.r[0] = target; sc.r[13] = 0x10000000;
    g_cur_cpu = &sc;
    runtime_mod_hook_enter(&sc, 0x297ddcu);  // game.hit.settle / game.monster.apply: HP applied here
    g_cur_cpu = NULL;
    if (out_result) *out_result = sc.r[0];
}
static void hit_fake_settle_at(uint32_t target, uint32_t *out_result) {
    hit_fake_damage(target, 30);
    hit_fake_apply(target, out_result);
}
static void hit_fake_settle(uint32_t attack, uint32_t *out_result) {
    hit_call(0, attack, 0x12006000);
    hit_fake_settle_at(0x12006000, out_result);
}

static void test_hit_impact(void) {
    puts("\n== P5 hit impact: live nested damage and delayed snapshots ==");
    const char *ids[] = {"hit-impact"};
    for (int subscribed = 0; subscribed <= 1; ++subscribed) {
        char script[1024];
        snprintf(script, sizeof script, "%s%s",
            subscribed ? "assert(rm.hook('game.hit', rm.BEFORE, 0, function() end))\n" : "",
            "local y\n"
            "assert(rm.hook('game.hit.damage', rm.BEFORE, 0, function(c)\n"
            "  local p = rm.hit_context(c).world_pos; y = p and p[2] or -1\n"
            "end))\n"
            "assert(rm.hook('game.hit.settle', rm.AFTER, 0, function(c)\n"
            "  local h = rm.hit_context(c)\n"
            "  assert(h.positive and h.hp_loss == 30 and h.motion_id == 123)\n"
            "  assert(y == (h.world_pos and h.world_pos[2] or -1))\n"
            "  rm.notify('impact', string.format('%.1f', y))\n"
            "end))\n");
        mod(ids[0], "", script);
        for (int mode = 0; mode <= 3; ++mode) {
            hit_fake_setup(0x12008000u, 77);
            ST32(0x12008000u + 36, 0x40800000u); // stale 4.0, not a zero sentinel
            start(ids, 1);
            CHECK(runtime_mods_loaded_count() == 1);
            g_notify_count = 0;
            g_impact_case = mode;
            hit_call(0, 0x12008000u, 0x12006000u);
            g_impact_case = 0;
            ST32(0x12008000u + 36, 0x42c80000u); // packet reused after contact
            if (!mode) hit_fake_damage(0x12006000u, 30);
            hit_fake_apply(0x12006000u, NULL);
            CHECK(!runtime_mods_error_count(ids[0]) && g_notify_count == 1);
            CHECK(!strcmp(g_notice_text, !mode ? "4.0" : mode == 1 ? "12.5" : "-1.0"));
            stop();
        }
    }
}

#ifdef _WIN32
#undef near
#undef far
#endif
static void test_scene_camera(void) {
    puts("\n== Shared camera: one capture, Native/Lua/WASM copies and optional fallback ==");
    int watches = camera_watch_count, reads = camera_reads;
    const char *ids[] = {"camera-lua", "camera-native", "camera-wasm"};
    const int n = wasm_tests_enabled() ? 3 : 2;
    mod(ids[0], "", "assert(rm.camera_watch()); error('camera rollback')");
    start(ids, 1);
    runtime_mods_frame(1);
    CHECK(runtime_mods_failed_count() == 1 && camera_watch_count == watches && camera_reads == reads);
    stop();
    if (n == 3) {
        const char *bad[] = {"BAD_SIGNATURE", "BAD_BUFFER", "TRAP"};
        for (int i = 0; i < 3; i++) {
            char manifest[128];
            snprintf(manifest, sizeof manifest, "kind = wasm\nwasm = %s.wasm\n", bad[i]);
            mod(ids[2], manifest, "");
            start(ids + 2, 1);
            g_notify_count = 0;
            runtime_mods_frame(1);
            CHECK(runtime_mods_loaded_count() == 1 && !runtime_mods_error_count(ids[2]));
            CHECK(g_notify_count == 1 && !strcmp(g_notice_text, "fallback"));
            CHECK(camera_watch_count == watches && camera_reads == reads);
            stop();
        }
        mod(ids[2], "kind = wasm\nwasm = NORMAL.wasm\n", "");
    }
    mod(ids[0], "",
        "assert(not rm.camera() and rm.camera_watch() and rm.camera_watch() and not rm.camera())\n"
        "local n = 0\n"
        "assert(rm.event('host.frame', function()\n"
        "  n = n+1; local c = rm.camera(); assert(not rm.camera_watch())\n"
        "  if n == 2 or n == 6 then\n"
        "    assert(c.size == 200 and c.version == 1 and c.sequence == (n == 2 and 41 or 44))\n"
        "    assert(c.present == (n == 2 and 99 or 102) and c.eye[1]==11 and c.eye[2]==22 and c.eye[3]==33)\n"
        "    assert(c.forward[1]==1 and c.up[2]==1 and c.near_z==1 and c.far_z==1000 and c.fovy==1)\n"
        "    assert(#c.view==16 and #c.proj==16 and c.view[3]==-1 and c.proj[6]==2 and c.proj[9]==0)\n"
        "    c.eye[1]=0; assert(rm.camera().eye[1]==11)\n"
        "  else assert(c==nil) end\n"
        "  rm.notify('camera','ok')\n"
        "end))\n");
    RmInterfaceQuery q = {sizeof q, 1, "@host", RM_CAMERA_INTERFACE_V1, 1, sizeof(RmCameraApiV1)};
    CHECK(!rm_native_query_interface(&q));
    for (int abi = 17; abi <= 18; ++abi) {
        char manifest[128];
#ifdef _WIN32
        const char *lib = "probe.dll";
#else
        const char *lib = "probe.so";
#endif
        snprintf(manifest, sizeof manifest, "kind = native\nnative = %s\nnative_abi_min = %d\nnative_abi_max = %d\n", lib, abi, abi);
        mod(ids[1], manifest, "");
        CamRecord *v = &test_camera;
        memset(v, 0, sizeof *v);
        v->seq = 40; v->present = 99; g_present_count = 100;
        v->view[2] = -1; v->view[5] = v->view[8] = v->view[15] = 1;
        v->view[12] = -33; v->view[13] = -22; v->view[14] = 11;
        v->proj[0] = 1; v->proj[5] = 2; v->proj[11] = v->proj[14] = -1;
        v->near = 1; v->far = 1000; v->fovy = 1; v->gpu8 = .01f;
        start(ids, n);
        ++watches;
        CHECK(runtime_mods_loaded_count() == n && camera_watch_count == watches);
        CHECK(rm_native_query_interface(&q) != NULL);
        RmInterfaceQuery bad = q;
        bad.abi++; CHECK(!rm_native_query_interface(&bad));
        bad = q; bad.min_size++; CHECK(!rm_native_query_interface(&bad));
        bad = q; bad.name = "missing"; CHECK(!rm_native_query_interface(&bad));
        for (int step = 1; step <= 6; ++step) {
            if (step == 2) v->seq = 41;                       // first new capture
            if (step == 3) g_present_count = 102;             // stale
            if (step == 4) { v->seq = 42; v->present = 102; v->view[5] = 0; }
            if (step == 5) { v->seq = 43; v->view[5] = 1; v->proj[9] = NAN; }
            if (step == 6) { v->seq = 44; v->proj[9] = 0; }  // resume
            g_notify_count = 0;
            runtime_mods_frame(1);
            ++reads;
            CHECK(camera_reads == reads);
            CHECK(g_notify_count == n && !strcmp(g_notice_text, "ok"));
            for (int i = 0; i < n; ++i) CHECK(!runtime_mods_error_count(ids[i]));
        }
        stop();
        CHECK(!rm_native_query_interface(&q));
    }
    memset(&test_camera, 0, sizeof test_camera);
    g_present_count = 0;
}

static void test_hit_context_backends(void) {
    printf("\n== P5 hit_context parity: native ABI v15 + WASM rm_hit_context ==\n");
#ifdef _WIN32
    const char *lib = "native-hit-mod.dll";
#else
    const char *lib = "native-hit-mod.so";
#endif
    char extra[256];
    snprintf(extra, sizeof extra, "kind = native\nnative = %s\n", lib);
    mod("native-hit", extra, "");
    hit_fake_setup(0x12008400, 78);
    g_notify_count = 0; g_notice_title[0] = g_notice_text[0] = 0;
    const char *nids[] = {"native-hit"};
    start(nids, 1);
    printf("native-hit: loaded=%d failed=%d err=%s\n", runtime_mods_loaded_count(), runtime_mods_failed_count(), runtime_mods_last_init_error());
    CHECK(runtime_mods_loaded_count() == 1 && runtime_mods_failed_count() == 0);
    uint32_t r = 0;
    hit_fake_settle(0x12008400, &r);
    printf("native-hit: notify=%d '%s/%s' hp=%u errors=%d\n", g_notify_count, g_notice_title, g_notice_text,
           LD32(0x12007000 + 0x370), runtime_mods_error_count("native-hit"));
    CHECK(g_notify_count == 1 && !strcmp(g_notice_title, "native-hit") && !strcmp(g_notice_text, "ok"));
    CHECK(runtime_mods_error_count("native-hit") == 0);
    CHECK(LD32(0x12007000 + 0x370) == 70u);
    stop();
    if (!wasm_tests_enabled()) {
        printf("wasm-hit: skipped (WASM disabled)\n");
        return;
    }
    mod("wasm-hit", "kind = wasm\nwasm = mod.wasm\n", "");
    hit_fake_setup(0x12008800, 79);
    g_notify_count = 0; g_notice_title[0] = g_notice_text[0] = 0;
    const char *wids[] = {"wasm-hit"};
    start(wids, 1);
    printf("wasm-hit: loaded=%d failed=%d err=%s\n", runtime_mods_loaded_count(), runtime_mods_failed_count(), runtime_mods_last_init_error());
    CHECK(runtime_mods_loaded_count() == 1 && runtime_mods_failed_count() == 0);
    hit_fake_settle(0x12008800, &r);
    printf("wasm-hit: notify=%d '%s/%s' hp=%u errors=%d\n", g_notify_count, g_notice_title, g_notice_text,
           LD32(0x12007000 + 0x370), runtime_mods_error_count("wasm-hit"));
    CHECK(g_notify_count == 1 && !strcmp(g_notice_title, "wasm-hit") && !strcmp(g_notice_text, "ok"));
    CHECK(runtime_mods_error_count("wasm-hit") == 0);
    CHECK(LD32(0x12007000 + 0x370) == 70u);
    stop();
}

static void test_hit_attribution(void) {
    printf("\n== P5 hit attribution: unknown (no track, never cross-target) / ambiguous (two pending, oldest picked) / matched ==\n");
    const char *ids[] = {"hit-attr-test"};
    g_notify_count = 0; g_notice_title[0] = g_notice_text[0] = 0;
    start(ids, 1);
    CHECK(runtime_mods_loaded_count() == 1 && runtime_mods_failed_count() == 0);
    // unknown: fresh target 0x1200B000 (status 0x1200C000, HP 50) with no tracked game.hit on it
    hit_fake_setup(0x12008C00, 90);  // resets shared target 0x12006000 / also sets player
    ST32(0x1200B000 + 0x1428, 0x1200C000);
    ST16(0x1200C000 + 0x1b6, 4321);
    ST32(0x1200C000 + 0x370, 50);
    ST32(0x1200C000 + 0x374, 50);
    g_notify_count = 0; g_notice_title[0] = g_notice_text[0] = 0;
    hit_fake_settle_at(0x1200B000, NULL);
    printf("hit-attr unknown: '%s' hp=%u errors=%d\n", g_notice_text, LD32(0x1200C000 + 0x370), runtime_mods_error_count("hit-attr-test"));
    CHECK(g_notify_count == 1 && !strcmp(g_notice_title, "hit-attr"));
    CHECK(strstr(g_notice_text, "unknown atk=0 inst=0 idx=0 hp=50/20 dmg=30") != NULL);
    CHECK(LD32(0x1200C000 + 0x370) == 20u);
    // ambiguous: two attacks on the same target before one settle (A=0x12008C00/90 oldest, B=0x12008D00/91)
    hit_fake_setup(0x12008C00, 90);
    ST32(0x12008D00 + 0x0c, 0x12002000); ST16(0x12008D00 + 0x34, 91); ST16(0x12008D00 + 0x38, 60);
    ST8(0x12008D00 + 0x6d, 1); ST8(0x12008D00 + 0x3a, 0x12); ST32(0x12008D00 + 0x70, 0);
    hit_call(0, 0x12008C00, 0x12006000);
    hit_call(0, 0x12008D00, 0x12006000);
    g_notify_count = 0; g_notice_title[0] = g_notice_text[0] = 0;
    hit_fake_settle_at(0x12006000, NULL);
    printf("hit-attr ambiguous: '%s' hp=%u\n", g_notice_text, LD32(0x12007000 + 0x370));
    CHECK(g_notify_count == 1 && strstr(g_notice_text, "ambiguous atk=302025728 inst=") != NULL);  // 0x13230000? see below
    CHECK(strstr(g_notice_text, " idx=1 hp=100/70 dmg=30") != NULL);
    // second settle: only B remains pending -> matched, B's instance starts at hit_index 1
    g_notify_count = 0; g_notice_title[0] = g_notice_text[0] = 0;
    hit_fake_settle_at(0x12006000, NULL);
    printf("hit-attr matched: '%s' hp=%u\n", g_notice_text, LD32(0x12007000 + 0x370));
    CHECK(g_notify_count == 1 && strstr(g_notice_text, "matched atk=302025984 inst=") != NULL);
    CHECK(strstr(g_notice_text, " idx=1 hp=70/40 dmg=30") != NULL);
    CHECK(LD32(0x12007000 + 0x370) == 40u);
    CHECK(runtime_mods_error_count("hit-attr-test") == 0);
    stop();
}

static void test_hit_apply_edges(void) {
    printf("\n== P5 hit apply edges: aggregate (2 pending hits, no per-hit delta) / overkill (hp_loss < damage) ==\n");
    const char *ids[] = {"hit-apply-test"};
    start(ids, 1);
    CHECK(runtime_mods_loaded_count() == 1 && runtime_mods_failed_count() == 0);
    hit_fake_setup(0x12008C00, 90);
    ST32(0x12008D00 + 0x0c, 0x12002000); ST16(0x12008D00 + 0x34, 91); ST16(0x12008D00 + 0x38, 60);
    ST8(0x12008D00 + 0x6d, 1); ST8(0x12008D00 + 0x3a, 0x12); ST32(0x12008D00 + 0x70, 0);
    hit_call(0, 0x12008C00, 0x12006000);
    hit_call(0, 0x12008D00, 0x12006000);
    hit_fake_damage(0x12006000, 10);
    hit_fake_damage(0x12006000, 20);
    printf("hit-apply aggregate before apply: hp=%u (expected 100)\n", LD32(0x12007000 + 0x370));
    CHECK(LD32(0x12007000 + 0x370) == 100u);
    g_notify_count = 0; g_notice_text[0] = 0;
    hit_fake_apply(0x12006000, NULL);
    printf("hit-apply aggregate: '%s' hp=%u errors=%d\n", g_notice_text, LD32(0x12007000 + 0x370), runtime_mods_error_count("hit-apply-test"));
    CHECK(g_notify_count == 1 && !strcmp(g_notice_title, "hit-apply"));
    CHECK(strstr(g_notice_text, "ambiguous agg=true pend=2 atk=0 idx=0 dmg=30 hp=100/70 loss=30 pos=true settled=true") != NULL);
    CHECK(LD32(0x12007000 + 0x370) == 70u);
    // overkill: pending damage 50 against HP 20 -> hp_loss 20, damage 50, one matched hit
    hit_fake_setup(0x12008E00, 92);
    ST32(0x12007000 + 0x370, 20);
    ST32(0x12007000 + 0x374, 20);
    hit_call(0, 0x12008E00, 0x12006000);
    hit_fake_damage(0x12006000, 50);
    g_notify_count = 0; g_notice_text[0] = 0;
    hit_fake_apply(0x12006000, NULL);
    printf("hit-apply overkill: '%s' hp=%u errors=%d\n", g_notice_text, LD32(0x12007000 + 0x370), runtime_mods_error_count("hit-apply-test"));
    CHECK(g_notify_count == 1);
    CHECK(strstr(g_notice_text, "matched agg=false pend=1 atk=302026240 idx=1 dmg=50 hp=20/0 loss=20 pos=true settled=true") != NULL);
    CHECK(LD32(0x12007000 + 0x370) == 0u);
    CHECK(runtime_mods_error_count("hit-apply-test") == 0);
    stop();
}

static void test_content_name_override(void) {
    printf("\n== P4/M4 content: direct object layout (vtable first word + id at +4) + native name override via vt+0xbc ==\n");
    setup_fake_player();
    g_fake_weapon_data = 0x10000200;
    memset(G2H(0x10000200), 0x5A, 0x80);
    ST32(0x10000200, 0x10000400);  // vtable pointer (plausible pointer; must NOT be taken as a slot)
    ST32(0x10000204, 1);           // +4 = base id 1 -> direct object heuristic
    memset(G2H(0x10000400), 0, 0x100);
    ST32(0x10000400 + 0xbc, 0x220000);  // vtable +0xbc: display-name method (fake guest function)
    memset(G2H(0x10000300), 0, 0x20);
    ST16(0x12003018 + 4, 0x004Eu);  // kind 14 (not GS, no equip check here), level 2 -> p.level == 2
    const char *ids[] = {"content-name-test"};
    start(ids, 1);
    CHECK(runtime_mods_loaded_count() == 1 && runtime_mods_failed_count() == 0);
    hit_call(0, 0, 0);
    uint32_t clone = LD32(0x10000300);
    printf("content-name: clone=0x%x word0=0x%x word4=%u word+10=0x%x errors=%d\n", clone, clone ? LD32(clone) : 0, clone ? LD32(clone + 4) : 0,
           clone ? LD32(clone + 0x10) : 0, runtime_mods_error_count("content-name-test"));
    CHECK(clone != 0 && LD32(clone) == 0x10000400u && LD32(clone + 4) == 1u && LD32(clone + 0x10) == 0xAABBCCDDu);
    CHECK(clone != 0 && (LD32(clone + 8) & 0xFFFFu) == 0x1234u);  // model_id patch (entry+0x08 u16)
    Cpu c;
    memset(&c, 0, sizeof c);
    c.r[0] = clone; c.r[13] = 0x10000000;
    g_cur_cpu = &c;
    runtime_mod_hook_enter(&c, 0x220000u);  // name method call: AFTER hook must return our string
    g_cur_cpu = NULL;
    const char *name = c.r[0] && kernel_mapped(c.r[0], 10) ? (const char *)G2H(c.r[0]) : "";
    printf("content-name: name=0x%x '%s' (expected 'Clone Name')\n", c.r[0], name);
    CHECK(strcmp(name, "Clone Name") == 0);
    CHECK(LD32(0x10000310) == 2 && LD32(0x10000314) == 14 && LD32(0x10000318) == 2);  // level<<5|kind, weapon_level
    CHECK(runtime_mods_error_count("content-name-test") == 0);
    stop();
}

static void test_content_weapon_stats(void) {
    printf("\n== P4/M4 content: weapon base/level tables (attack/defense/affinity/slots/kire/model) via content.weapon_stats ==\n");
    setup_fake_player();  // manager = 0x12005000 via the GOT
    ST32(0x12005000 + (20 + 6) * 4, 0x12018000u);  // slot 26: LS base table (class 7 -> compact slot 6)
    ST32(0x12005000 + (34 + 6) * 4, 0x12019000u);  // slot 40: LS level table
    // base table object: count 4 at +100, rows 0x1201a000 at +108
    memset(G2H(0x12018000), 0, 0x200);
    ST32(0x12018000 + 100, 4); ST32(0x12018000 + 108, 0x1201a000u);
    memset(G2H(0x1201a000), 0, 0x100);
    uint32_t b = 0x1201a000u + 40;  // base row id 1
    ST32(b + 4, 1); ST16(b + 8, 171); ST16(b + 10, 171); ST8(b + 12, 1); ST8(b + 13, 2); ST8(b + 14, 1);
    ST8(b + 15, 9); ST32(b + 16, 58000); ST8(b + 20, 0); ST8(b + 21, 0); ST8(b + 22, 0); ST8(b + 24, 153);
    ST8(b + 26, 0); ST8(b + 27, 0); ST16(b + 0x26, 2);  // level rows start at row 2
    // level table object: count 8, rows 0x1201b000 (stride 20; mNo at +8, level at +9)
    memset(G2H(0x12019000), 0, 0x200);
    ST32(0x12019000 + 100, 8); ST32(0x12019000 + 108, 0x1201b000u);
    memset(G2H(0x1201b000), 0, 0x200);
    struct { uint32_t idx; uint16_t atk; uint8_t def, aff; uint8_t kire, klv; uint8_t slots; } rows[3] = {
        {2, 310, 60, 0, 133, 10, 3}, {3, 320, 60, 0, 134, 10, 3}, {4, 330, 60, 0, 135, 10, 3},
    };
    for (int i = 0; i < 3; i++) {
        uint32_t r = 0x1201b000u + (2 + i) * 20;
        ST32(r + 4, rows[i].idx); ST8(r + 8, 1); ST8(r + 9, (uint8_t)(i + 1));
        ST8(r + 10, rows[i].kire); ST8(r + 11, rows[i].klv); ST16(r + 12, rows[i].atk);
        ST8(r + 14, rows[i].def); ST8(r + 15, rows[i].aff); ST16(r + 16, 0); ST8(r + 18, rows[i].slots);
    }
    ST32(0x1201b000u + 5 * 20 + 4, 5); ST8(0x1201b000u + 5 * 20 + 8, 2); ST8(0x1201b000u + 5 * 20 + 9, 1);  // next weapon
    memset(G2H(0x10000340), 0, 0x40);
    const char *ids[] = {"content-stats-test"};
    start(ids, 1);
    CHECK(runtime_mods_loaded_count() == 1 && runtime_mods_failed_count() == 0);
    hit_call(0, 0, 0);
    printf("weapon-stats: atk=%u def=%u aff=%u slots=%u kire=%u/%u model=%u srqr=%u rarity=%u price=%u sort=%u uiLv=%u maxLv=%u start=%u clamp99=%u badId=%u errors=%d\n",
           LD32(0x10000340), LD32(0x10000344), LD32(0x10000348), LD32(0x1000034c), LD32(0x10000350), LD32(0x10000354),
           LD32(0x10000358), LD32(0x1000035c), LD32(0x10000360), LD32(0x10000364), LD32(0x10000368),
           LD32(0x1000036c), LD32(0x10000370), LD32(0x10000374), LD32(0x10000378), LD32(0x1000037c),
           runtime_mods_error_count("content-stats-test"));
    CHECK(LD32(0x10000340) == 330 && LD32(0x10000344) == 60 && LD32(0x10000348) == 0 && LD32(0x1000034c) == 3);
    CHECK(LD32(0x10000350) == 135 && LD32(0x10000354) == 10 && LD32(0x10000358) == 171 && LD32(0x1000035c) == 171);
    CHECK(LD32(0x10000360) == 9 && LD32(0x10000364) == 58000 && LD32(0x10000368) == 153);
    CHECK(LD32(0x1000036c) == 3 && LD32(0x10000370) == 3 && LD32(0x10000374) == 2 && LD32(0x10000378) == 330 && LD32(0x1000037c) == 1);
    CHECK(runtime_mods_error_count("content-stats-test") == 0);
    stop();
}

static void test_model_points(void) {
    printf("\n== P5/M5 model named points: game.model.before_draw/after_draw + model.lua context/joint shift/restore ==\n");
    memset(G2H(0x10000500), 0, 0x500);
    ST32(0x10000500 + 0x30, 0);            // parent 0
    ST32(0x10000500 + 0xb0 + 0x30, 0x3FC00000u);  // world x = 1.5
    ST32(0x10000500 + 0xb0 + 0x34, 0x40200000u);  // y = 2.5
    ST32(0x10000500 + 0xb0 + 0x38, 0x40600000u);  // z = 3.5
    ST32(0x10000500 + 0xf0, 0x10000680u);  // resource
    memcpy(G2H(0x10000688), "test/model", 11);
    ST32(0x10000680 + 0x8c, 0x8A5u); ST32(0x10000680 + 0x90, 0xDD0u);
    ST32(0x10000680 + 0x94, 2u); ST32(0x10000680 + 0x9c, 0x14C68u);
    ST32(0x10000500 + 0x490, 2);           // joint count
    ST32(0x10000500 + 0x494, 0x10000800u); // joint array
    ST32(0x10000800 + 0x10 + 0x30, 0x3FC00000u);  // joint0 x = 1.5
    ST32(0x10000800 + 0x10 + 0x34, 0x40200000u);
    ST32(0x10000800 + 0x10 + 0x38, 0x40600000u);
    ST32(0x10000800 + 0xa0 + 0x10 + 0x30, 0x40000000u);  // joint1 x = 2.0
    memset(G2H(0x10000600), 0, 0x40);
    const char *ids[] = {"model-point-test"};
    start(ids, 1);
    CHECK(runtime_mods_loaded_count() == 1 && runtime_mods_failed_count() == 0);
    Cpu c;
    memset(&c, 0, sizeof c);
    c.r[0] = 0x10000500u; c.r[1] = 0x1234u; c.r[13] = 0x10000000u;
    g_cur_cpu = &c;
    runtime_mod_hook_enter(&c, 0xA94FF0u);
    g_cur_cpu = NULL;
    float shifted = 101.5f, restored = 1.5f;
    uint32_t wshifted, wrestored;
    memcpy(&wshifted, &shifted, 4);
    memcpy(&wrestored, &restored, 4);
    printf("model-point: before=%u after_joints=%u pathlen=%u shifted=0x%x expect=0x%x restored=0x%x expect=0x%x restore_n=%u; addr=%08x/%08x/%08x/%08x\n",
           LD32(0x10000600), LD32(0x10000604), LD32(0x10000608), LD32(0x10000610), wshifted,
           LD32(0x10000618), wrestored, LD32(0x10000614),
           LD32(0x10000620), LD32(0x10000624), LD32(0x10000628), LD32(0x1000062c));
    CHECK(LD32(0x10000600) == 1 && LD32(0x10000604) == 2 && LD32(0x10000608) == 10);
    CHECK(LD32(0x1000060c) == wshifted && LD32(0x10000610) == wshifted);
    CHECK(LD32(0x10000614) == 2 && LD32(0x10000618) == wrestored && LD32(0x10000840) == wrestored && LD32(0x100008e0) == 0x40000000u);
    CHECK(LD32(0x10000620) == 0xA94FF0u && LD32(0x10000624) == 0xA94FF0u && LD32(0x10000628) == 0xA94FF0u && LD32(0x1000062c) == 0x71BED0u);
    CHECK(LD32(0x10000630) == 0x8A5u && LD32(0x10000634) == 0xDD0u && LD32(0x10000638) == 2u && LD32(0x1000063c) == 0x14C68u);
    CHECK(LD32(0x10000640) == 2 && LD32(0x10000644) == 0x40200000u && LD32(0x10000648) == 0x40600000u);
    CHECK(LD32(0x1000064c) == 2 && LD32(0x10000650) == 0x40200000u && LD32(0x10000654) == 0x40600000u);
    CHECK(runtime_mods_error_count("model-point-test") == 0);
    stop();
}

static void test_nvn_draw_api(void) {
    printf("\n== P5 M5-4 NVN draw snapshot: rm.nvn_draw() exposes index/vertex buffer addresses ==\n");
    memset(G2H(0x10000a00), 0, 0x20);
    uint64_t va[8] = {0}, vs[8] = {0};
    va[0] = 0x6FE10120ULL; vs[0] = 524096; va[1] = 0x6FE10900ULL; vs[1] = 522080;
    rm_nvn_draw_note("elements-basevertex", 0xDC03A0u, 118, 0x6FEA0060ULL, va, vs, 2);
    rm_nvn_draw_note("elements-basevertex", 0xDC03A0u, 376, 0x6FD20884ULL, va, vs, 2);
    const char *ids[] = {"nvn-draw-test"};
    start(ids, 1);
    CHECK(runtime_mods_loaded_count() == 1 && runtime_mods_failed_count() == 0);
    printf("nvn-draw: gen=%u lr=%x count=%u vbc=%u ib=%x vb2=%x/%u whatlen=%u ring=%u top=%u\n",
           LD32(0x10000a00), LD32(0x10000a04), LD32(0x10000a08), LD32(0x10000a0c),
           LD32(0x10000a10), LD32(0x10000a14), LD32(0x10000a18), LD32(0x10000a1c), LD32(0x10000a20), LD32(0x10000a24));
    CHECK(LD32(0x10000a00) == 2 && LD32(0x10000a04) == 0xDC03A0u && LD32(0x10000a08) == 376 && LD32(0x10000a0c) == 2);
    CHECK(LD32(0x10000a10) == 0x6FD20884u && LD32(0x10000a14) == 0x6FE10900u && LD32(0x10000a18) == 522080 && LD32(0x10000a1c) == 19);
    CHECK(LD32(0x10000a20) == 2 && LD32(0x10000a24) == 376);
    CHECK(runtime_mods_error_count("nvn-draw-test") == 0);
    stop();
    rm_nvn_draw_clear();
}

static void test_content_icon_record(void) {
    printf("\n== run182: icon record id accepts heap + stack records; zero/invalid rejected (detail/替换弹窗) ==\n");
    memset(g_notice_title, 0, sizeof g_notice_title);
    memset(g_notice_text, 0, sizeof g_notice_text);
    const char *ids[] = {"icon-record-test"};
    start(ids, 1);
    CHECK(runtime_mods_loaded_count() == 1 && runtime_mods_failed_count() == 0);
    printf("icon-record: title='%s' text='%s' (expected 32561/111/1066/nil/nil)\n", g_notice_title, g_notice_text);
    CHECK(!strcmp(g_notice_title, "icon-record"));
    CHECK(!strcmp(g_notice_text, "32561/111/1066/nil/nil"));
    CHECK(runtime_mods_error_count("icon-record-test") == 0);
    stop();
}

static void test_icon_hook(void) {
    printf("\n== P5 M4 icon hook: game.equip.icon_rect (0x760918) AFTER rewrites rect for custom weapon class ==\n");
    const char *ids[] = {"icon-rect-test"};
    start(ids, 1);
    CHECK(runtime_mods_loaded_count() == 1 && runtime_mods_failed_count() == 0);
    Cpu c;
    memset(&c, 0, sizeof c);
    c.r[0] = 0x12000000; c.r[1] = 4; c.r[2] = 5; c.r[3] = 0x1200A000; c.r[13] = 0x10000000;
    ST32(c.r[3], 0); ST32(c.r[3] + 4, 0); ST32(c.r[3] + 8, 0); ST32(c.r[3] + 12, 0);
    g_cur_cpu = &c;
    runtime_mod_hook_enter(&c, 0x760918u);
    printf("icon-rect class 5: %.1f %.1f %.1f %.1f (expected 10 20 30 40)\n", (double)LDF(c.r[3]), (double)LDF(c.r[3] + 4),
           (double)LDF(c.r[3] + 8), (double)LDF(c.r[3] + 12));
    CHECK(LD32(c.r[3]) == 0x41200000u && LD32(c.r[3] + 4) == 0x41A00000u && LD32(c.r[3] + 8) == 0x41F00000u && LD32(c.r[3] + 12) == 0x42200000u);
    Cpu d;
    memset(&d, 0, sizeof d);
    d.r[0] = 0x12000000; d.r[1] = 4; d.r[2] = 6; d.r[3] = 0x1200A000; d.r[13] = 0x10000000;
    ST32(d.r[3], 0); ST32(d.r[3] + 4, 0); ST32(d.r[3] + 8, 0); ST32(d.r[3] + 12, 0);
    g_cur_cpu = &d;
    runtime_mod_hook_enter(&d, 0x760918u);
    printf("icon-rect class 6: %.1f %.1f %.1f %.1f (expected default 1 2 3 4)\n", (double)LDF(d.r[3]), (double)LDF(d.r[3] + 4),
           (double)LDF(d.r[3] + 8), (double)LDF(d.r[3] + 12));
    CHECK(LD32(d.r[3]) == 0x3F800000u && LD32(d.r[3] + 12) == 0x40800000u);
    CHECK(runtime_mods_error_count("icon-rect-test") == 0);
    g_cur_cpu = NULL;
    stop();
}

static void test_snapshot_helper(void) {
    printf("\n== P5 M3 shared snapshot helper: parse/read/is_current (stale seq/tick, other quest, ended, bad schema) ==\n");
    put_file("snapshot-test/lib/forge_snapshot.lua", "sdk/runtime-mod/lib/forge_snapshot.lua");
    const char *ids[] = {"snapshot-test"};
    g_notify_count = 0; g_notice_title[0] = g_notice_text[0] = 0;
    start(ids, 1);
    printf("snapshot-test: loaded=%d notify=%d '%s' errors=%d\n", runtime_mods_loaded_count(), g_notify_count, g_notice_text, runtime_mods_error_count("snapshot-test"));
    CHECK(runtime_mods_loaded_count() == 1 && runtime_mods_failed_count() == 0);
    CHECK(g_notify_count == 1);
    CHECK(strstr(g_notice_text, "set=true read=42 cur=true other=false stale=false old=false bad=nil ended=false err=nil") != NULL);
    CHECK(runtime_mods_error_count("snapshot-test") == 0);
    stop();
}

static void test_net_api(void) {
    printf("\n== P4.3 network: loopback TCP listen/connect/accept/send/recv/timeout + UDP sendto/recvfrom + resolve ==\n");
    const char *ids[] = {"net-test"};
    g_notify_count = 0;
    g_notice_text[0] = 0;
    start(ids, 1);
    printf("net-test: loaded=%d failed=%d err=%s notify=%d '%s' errors=%d\n", runtime_mods_loaded_count(),
           runtime_mods_failed_count(), runtime_mods_last_init_error(), g_notify_count, g_notice_text,
           runtime_mods_error_count("net-test"));
    CHECK(runtime_mods_loaded_count() == 1 && runtime_mods_failed_count() == 0);
    CHECK(g_notify_count == 1);
    CHECK(strstr(g_notice_text, "tcp=hello/world n=5 udp=ping 127.0.0.1:") != NULL);
    CHECK(strstr(g_notice_text, "ip=127.0.0.1") != NULL);
    CHECK(runtime_mods_error_count("net-test") == 0);
    stop();
}

static void test_input_api(void) {
    printf("\n== P4.3 input: key/pad down/pressed/released, mouse state, key_pressed, mouse free ==\n");
    const char *ids[] = {"input-test"};
    g_in_mouse_free = 0;
    start(ids, 1);
    CHECK(runtime_mods_loaded_count() == 1 && runtime_mods_failed_count() == 0);
    g_in_n = 1; g_in_codes[0] = 0x2001;       // frame 1: Pad B held
    memset(&g_in_mouse, 0, sizeof g_in_mouse);
    g_in_key = 0;
    runtime_mods_frame(0.016f);               // snapshot frame 1 (prev)
    g_in_n = 2; g_in_codes[0] = 44; g_in_codes[1] = 0x2000;  // frame 2: Space + Pad A; Pad B released
    g_in_mouse.x = 100.5f; g_in_mouse.y = 20.0f; g_in_mouse.inside = true; g_in_mouse.buttons = 1;
    g_in_key = 44;
    g_in_sticks[0] = -32767; g_in_sticks[1] = 0; g_in_sticks[2] = 32767; g_in_sticks[3] = 0;
    g_in_touch = 1; g_in_touch_x = 320.0f; g_in_touch_y = 240.0f;
    runtime_mods_frame(0.016f);               // snapshot frame 2 (current)
    uint32_t r = hit_call(5, 3, 2);
    printf("input snapshot: hit => %u (expected 1023), errors=%d\n", r, runtime_mods_error_count("input-test"));
    CHECK(r == 1023);
    CHECK(runtime_mods_error_count("input-test") == 0);
    CHECK(g_in_mouse_free == 0);
    stop();
}

static void test_keybind_api(void) {
    printf("\n== P4.3 keybinds: rows, get/mod/set/restore, unknown row, invalid keys ==\n");
    const char *ids[] = {"keybind-test"};
    g_kb_mod_set = 0;
    start(ids, 1);
    CHECK(runtime_mods_loaded_count() == 1 && runtime_mods_failed_count() == 0);
    uint32_t r = hit_call(5, 3, 2);
    printf("keybind api: hit => %u (expected 255), mod_set=%d, errors=%d\n", r, g_kb_mod_set, runtime_mods_error_count("keybind-test"));
    CHECK(r == 255);
    CHECK(g_kb_mod_set == 0);
    CHECK(runtime_mods_error_count("keybind-test") == 0);
    stop();
}

static void test_hud_panel(void) {
    printf("\n== P4.3 HUD panel: input=false (NoInputs) + fixed position; normal panels still capture input ==\n");
    const char *hids[] = {"hud-test"};
    start(hids, 1);
    CHECK(runtime_mods_loaded_count() == 1 && runtime_mods_failed_count() == 0);
    CHECK(runtime_mods_ui_panel_count() == 1);
    CHECK(runtime_mods_ui_panel_input(0) == 0);
    CHECK(runtime_mods_ui_input_any() == 0);
    float px = 0, py = 0;
    CHECK(runtime_mods_ui_panel_pos(0, &px, &py) == 1 && px == 100.0f && py == 50.0f);
    RmUiDrawOps ops = {test_ui_text, test_ui_button, test_ui_checkbox, test_ui_slider, test_ui_input, test_ui_select,
                       test_ui_table, test_ui_tree, test_ui_tree_end, test_ui_space, test_ui_rect, test_ui_line,
                       test_ui_text_at, test_ui_image, test_ui_image_at, test_ui_progress, test_ui_content_w, test_ui_content_h};
    g_ui_text_seen[0] = 0;
    rm_ui_draw_bind(&ops);
    CHECK(runtime_mods_ui_panel_draw(0) == 0);
    rm_ui_draw_bind(NULL);
    CHECK(!strcmp(g_ui_text_seen, "hud text"));
    CHECK(runtime_mods_error_count("hud-test") == 0);
    stop();
    const char *nids[] = {"ui-test"};
    start(nids, 1);
    CHECK(runtime_mods_ui_panel_input(0) == 1);
    CHECK(runtime_mods_ui_input_any() == 1);
    CHECK(runtime_mods_ui_panel_pos(0, NULL, NULL) == 0);
    stop();
}

static void test_romfs_api(void) {
    printf("\n== P4.3 RomFS: app:/ read, bare relative, exists, missing, unsafe path ==\n");
    FILE *f = fopen("obj/runtime-mod-test/romfs-test.txt", "wb");
    CHECK(f != NULL);
    if (f) { fputs("romfs-hello", f); fclose(f); }
    const char *ids[] = {"romfs-test"};
    g_notify_count = 0;
    g_notice_text[0] = 0;
    start(ids, 1);
    printf("romfs-test: loaded=%d failed=%d err=%s notify=%d '%s'\n", runtime_mods_loaded_count(), runtime_mods_failed_count(),
           runtime_mods_last_init_error(), g_notify_count, g_notice_text);
    CHECK(runtime_mods_loaded_count() == 1 && runtime_mods_failed_count() == 0);
    CHECK(g_notify_count == 1);
    CHECK(strstr(g_notice_text, "a=romfs-hello b=romfs-hello ex=true no=false bad=nil list=2/3 page=1/nativeNX/sub/a.txt end=0") != NULL);
    CHECK(runtime_mods_error_count("romfs-test") == 0);
    stop();
}

static void test_native_p4(void) {
    printf("\n== P4.3 native ABI v9: keybinds, RomFS, TCP/UDP loopback, HUD panel, input snapshot ==\n");
    FILE *f = fopen("obj/runtime-mod-test/romfs-test.txt", "wb");
    CHECK(f != NULL);
    if (f) { fputs("romfs-hello", f); fclose(f); }
#ifdef _WIN32
    const char *lib = "native-p4-mod.dll";
#else
    const char *lib = "native-p4-mod.so";
#endif
    char extra[256];
    snprintf(extra, sizeof extra, "kind = native\nnative = %s\n", lib);
    mod("native-p4", extra, "");
    const char *ids[] = {"native-p4"};
    RmInterfaceQuery query = {sizeof query, 1, "native-p4", "probe", 1, sizeof(RmInterfaceHeader)};
    CHECK(!rm_native_query_interface(&query));
    start(NULL, 0);  // the provider is installed but disabled
    CHECK(!rm_native_query_interface(&query));
    stop();
    g_in_mouse_free = 0;
    g_notify_count = 0;
    g_notice_text[0] = 0;
    ldn_connected = false;
    ldn_compensation = 1;
    rm_net_ldn_bind(&status_ops);
    start(ids, 1);
    rm_net_ldn_bind(NULL);
    const RmInterfaceHeader *table = rm_native_query_interface(&query);
    CHECK(table && table->abi == 1 && table->size == sizeof(RmInterfaceHeader));
    RmInterfaceQuery invalid = query;
    invalid.min_size++;
    CHECK(!rm_native_query_interface(&invalid));
    invalid = query; invalid.abi++;
    CHECK(!rm_native_query_interface(&invalid));
    invalid = query; invalid.version++;
    CHECK(!rm_native_query_interface(&invalid));
    invalid = query; invalid.size--;
    CHECK(!rm_native_query_interface(&invalid));
    invalid = query; invalid.name = "missing";
    CHECK(!rm_native_query_interface(&invalid));
    invalid = query; invalid.mod_id = "missing";
    CHECK(!rm_native_query_interface(&invalid));
    CHECK(!rm_native_query_interface(NULL));
    printf("native-p4: loaded=%d failed=%d err=%s\n", runtime_mods_loaded_count(), runtime_mods_failed_count(), runtime_mods_last_init_error());
    CHECK(runtime_mods_loaded_count() == 1 && runtime_mods_failed_count() == 0);
    RmHudFrame hud = {sizeof hud, RM_HUD_VERSION, 960, 540, 1, test_hud_image};
    CHECK(runtime_mods_ui_panel_count() == 3 && !runtime_mods_ui_panel_input(2));
    CHECK(!runtime_mods_ui_draw_hud(0, &hud) && runtime_mods_ui_panel_draw(2) < 0);
    CHECK(runtime_mods_ui_draw_hud(2, NULL) && !hud_seen);
    CHECK(runtime_mods_ui_draw_hud(2, &hud) && hud_seen);
    CHECK(runtime_mods_ui_panel_count() == 2 && runtime_mods_ui_panel_input(0) == 0 && runtime_mods_ui_panel_page(0) == 0);
    CHECK(runtime_mods_ui_panel_input(1) == 1 && runtime_mods_ui_panel_page(1) == 1);
    uint64_t focus_seq = 0;
    CHECK(runtime_mods_ui_panel_focus(&focus_seq) == -1 && !focus_seq);  // no focus request yet
    float px = 0, py = 0, pw = 0, ph = 0;
    CHECK(runtime_mods_ui_panel_pos(0, &px, &py) == 1 && px == 120.0f && py == 40.0f);
    CHECK(runtime_mods_ui_panel_size(0, &pw, &ph) == 1 && pw == 160.0f && ph == 48.0f);
    RmUiDrawOps ops = {test_ui_text, test_ui_button, test_ui_checkbox, test_ui_slider, test_ui_input, test_ui_select,
                       test_ui_table, test_ui_tree, test_ui_tree_end, test_ui_space, test_ui_rect, test_ui_line,
                       test_ui_text_at, test_ui_image, test_ui_image_at, test_ui_progress, test_ui_content_w, test_ui_content_h};
    g_ui_text_seen[0] = 0; g_p4_progress = 0;
    rm_ui_draw_bind(&ops);
    CHECK(runtime_mods_ui_panel_draw(0) == 0);
    rm_ui_draw_bind(NULL);
    CHECK(!strcmp(g_ui_text_seen, "native hud") && g_p4_progress == 1);
    g_ui_text_seen[0] = 0;
    rm_ui_draw_bind(&ops);
    CHECK(runtime_mods_ui_panel_draw(1) == 0);
    rm_ui_draw_bind(NULL);
    CHECK(!strcmp(g_ui_text_seen, "native page"));  // on_page ran rm_native_panel_focus_v1 liveness/HUD-reject/focus checks
    CHECK(runtime_mods_ui_panel_focus(&focus_seq) == 1 && focus_seq != 0);  // page handle 2 -> visible index 1
    g_in_n = 2; g_in_codes[0] = 44; g_in_codes[1] = 0x2000; g_in_key = 44;
    memset(&g_in_mouse, 0, sizeof g_in_mouse);
    g_in_mouse.x = 100.5f; g_in_mouse.y = 20.0f; g_in_mouse.inside = true; g_in_mouse.buttons = 1;
    g_in_sticks[0] = -32767; g_in_sticks[1] = 0; g_in_sticks[2] = 32767; g_in_sticks[3] = 0;
    g_in_touch = 1; g_in_touch_x = 320.0f; g_in_touch_y = 240.0f;
    Cpu cpu; memset(&cpu, 0, sizeof cpu); cpu.r[13] = 0x12018000u; g_cur_cpu = &cpu;
    ST32(0x12010000u, 0xcafeu);
    rm_net_ldn_bind(&party_ops);
    quest_fixture(2);
    ldn_connected = true;
    runtime_mods_frame(0.016f);
    quest_fixture_end();
    CHECK(cpu.r[13] == 0x12018000u && cpu.r[0] == 0 && cpu.v.d[0] == 0 && LD32(0x12010000u) == 0xcafeu);
    g_cur_cpu = NULL;
    printf("native-p4 notify=%d '%s' mouse_free=%d errors=%d\n", g_notify_count, g_notice_text, g_in_mouse_free, runtime_mods_error_count("native-p4"));
    CHECK(g_notify_count == 1);
    CHECK(strstr(g_notice_text, "down=1 pressed=1 key=Space mouse=100.5/1/1 btn2=1 guest=1/42 sticks=-1.0/0.0/1.0/0.0 touch=1/320/240 fp=1 raw=1") != NULL);
    CHECK(g_in_mouse_free == 0);
    CHECK(runtime_mods_error_count("native-p4") == 0);
    // Native hook call-frame: game.hit entry SP 0x10000000 -> extended index 8 mapped, index 1028 (0x10001000) rejected.
    CHECK(hit_call(5, 3, 2) == 23);
    CHECK(runtime_mods_error_count("native-p4") == 0);
    // Removing the HUD shifts the visible page to index 0, not its handle.
    runtime_mods_ui_panel_close(0);
    CHECK(runtime_mods_ui_panel_count() == 1 && runtime_mods_ui_panel_page(0));
    CHECK(runtime_mods_ui_panel_focus(&focus_seq) == 0 && focus_seq != 0);
    CHECK(runtime_mods_ui_panel_input(0) && runtime_mods_ui_input_any());
    CHECK(runtime_mods_ui_panel_pos(0, &px, &py) && px == 0 && py == 0);
    CHECK(runtime_mods_ui_panel_size(0, &pw, &ph) && pw == 1280 && ph == 720);
    CHECK(!runtime_mods_ui_panel_page(1) && !runtime_mods_ui_panel_size(1, NULL, NULL));
    runtime_mods_ui_panel_close(0);
    CHECK(!runtime_mods_ui_panel_count() && !runtime_mods_ui_input_any());
    CHECK(runtime_mods_ui_panel_focus(&focus_seq) == -1 && !focus_seq);
    stop();
    CHECK(!rm_native_query_interface(&query));
}

static void test_save_api(void) {
    printf("\n== P4.3 save data (read-only): save_read/save_exists, missing, unsafe path ==\n");
    mkdir("obj/runtime-mod-test/save", 0755);
    mkdir("obj/runtime-mod-test/save/save_0", 0755);
    FILE *f = fopen("obj/runtime-mod-test/save/save_0/system", "wb");
    CHECK(f != NULL);
    if (f) { fputs("save-hello", f); fclose(f); }
    const char *ids[] = {"save-test"};
    g_notify_count = 0;
    g_notice_text[0] = 0;
    start(ids, 1);
    printf("save-test: loaded=%d failed=%d err=%s notify=%d '%s'\n", runtime_mods_loaded_count(), runtime_mods_failed_count(),
           runtime_mods_last_init_error(), g_notify_count, g_notice_text);
    CHECK(runtime_mods_loaded_count() == 1 && runtime_mods_failed_count() == 0);
    CHECK(g_notify_count == 1);
    CHECK(strstr(g_notice_text, "a=save-hello ex=true no=false bad=nil w=saved! d=true gone=false") != NULL);
    CHECK(runtime_mods_error_count("save-test") == 0);
    stop();
}

static void test_data_api(void) {
    printf("\n== P4.3 mod data store: data_write/read/exists across restart, traversal rejected ==\n");
    const char *ids[] = {"data-test"};
    char dpath[1500];
    snprintf(dpath, sizeof dpath, "%s/data-test/data/state/state.txt", g_mods);
    remove(dpath);
    g_notify_count = 0;
    g_notice_title[0] = 0;
    g_notice_text[0] = 0;
    start(ids, 1);
    printf("data-test run1: loaded=%d notify=%d title='%s' text='%s' errors=%d\n", runtime_mods_loaded_count(), g_notify_count,
           g_notice_title, g_notice_text, runtime_mods_error_count("data-test"));
    CHECK(runtime_mods_loaded_count() == 1 && runtime_mods_failed_count() == 0);
    CHECK(g_notify_count == 2);
    CHECK(!strcmp(g_notice_title, "data-test"));
    CHECK(strstr(g_notice_text, "wrote=true read=persisted-value list=1/1") != NULL);
    FILE *f = fopen(dpath, "rb");
    CHECK(f != NULL);
    if (f) fclose(f);
    stop();
    // second start: data exists on disk and can be read back (no write this time? data-test writes again; check exists0 before write is false since only state/state.txt exists)
    g_notify_count = 0;
    g_notice_text[0] = 0;
    start(ids, 1);
    printf("data-test run2: loaded=%d err=%s\n", runtime_mods_loaded_count(), runtime_mods_last_init_error());
    CHECK(runtime_mods_loaded_count() == 1 && runtime_mods_failed_count() == 0);
    stop();
    remove(dpath);
}

static void test_save_tx(void) {
    printf("\n== P4 save transaction: begin/write(staged)/commit, discard, delete, crash recovery ==\n");
    mkdir("obj/runtime-mod-test/save", 0755);
    mkdir("obj/runtime-mod-test/save/save_0", 0755);
    remove("obj/runtime-mod-test/save/save_0/tx.txt");
    {
        const char *ids[] = {"save-tx-test"};
        g_notify_count = 0; g_notice_text[0] = 0;
        start(ids, 1);
        printf("save-tx-test: loaded=%d failed=%d err=%s notify=%d '%s' errors=%d\n", runtime_mods_loaded_count(), runtime_mods_failed_count(),
               runtime_mods_last_init_error(), g_notify_count, g_notice_text, runtime_mods_error_count("save-tx-test"));
        CHECK(runtime_mods_loaded_count() == 1 && runtime_mods_failed_count() == 0);
        CHECK(g_notify_count == 1);
        CHECK(strstr(g_notice_text, "st=0/1 b=false a=tx-value d=tx-value c=true/true gone=false") != NULL);
        CHECK(runtime_mods_error_count("save-tx-test") == 0);
        stop();
    }
    // simulate a commit that stopped: base already replaced, backup + journal left behind
    {
        FILE *f;
        f = fopen("obj/runtime-mod-test/save/save_0/rec.txt", "wb"); CHECK(f != NULL); if (f) { fputs("partial-new", f); fclose(f); }
        f = fopen("obj/runtime-mod-test/save/save_0/rec.txt.mhgu-rm-bak", "wb"); CHECK(f != NULL); if (f) { fputs("orig", f); fclose(f); }
        f = fopen("obj/runtime-mod-test/save/.mhgu-rm-journal", "wb"); CHECK(f != NULL); if (f) { fputs("W save_0/rec.txt\n", f); fclose(f); }
        const char *ids[] = {"save-tx-recover"};
        g_notify_count = 0; g_notice_text[0] = 0;
        start(ids, 1);
        printf("save-tx-recover: notify=%d '%s' errors=%d\n", g_notify_count, g_notice_text, runtime_mods_error_count("save-tx-recover"));
        CHECK(runtime_mods_loaded_count() == 1 && runtime_mods_failed_count() == 0);
        CHECK(g_notify_count == 1 && strstr(g_notice_text, "ok=true v=orig") != NULL);
        stop();
        struct stat st;
        CHECK(stat("obj/runtime-mod-test/save/save_0/rec.txt.mhgu-rm-bak", &st) != 0);
        FILE *rf = fopen("obj/runtime-mod-test/save/save_0/rec.txt", "rb");
        char rb[32] = ""; if (rf) { size_t n = fread(rb, 1, sizeof rb - 1, rf); rb[n] = 0; fclose(rf); }
        CHECK(!strcmp(rb, "orig"));
        remove("obj/runtime-mod-test/save/save_0/rec.txt");
    }
}

static void test_page_view(void) {
    printf("\n== P4 full-page view: ui_page (fills overlay, captures input, title close / in-page close) ==\n");
    const char *ids[] = {"page-test"};
    start(ids, 1);
    CHECK(runtime_mods_loaded_count() == 1 && runtime_mods_failed_count() == 0);
    CHECK(runtime_mods_ui_panel_count() == 1);
    CHECK(runtime_mods_ui_panel_page(0) == 1);
    CHECK(runtime_mods_ui_input_any() == 1);
    CHECK(runtime_mods_ui_panel_input(0) == 1);
    RmUiDrawOps ops = {test_ui_text, test_ui_button, test_ui_checkbox, test_ui_slider, test_ui_input, test_ui_select,
                       test_ui_table, test_ui_tree, test_ui_tree_end, test_ui_space, test_ui_rect, test_ui_line,
                       test_ui_text_at, test_ui_image, test_ui_image_at, test_ui_progress, test_ui_content_w, test_ui_content_h};
    g_ui_text_seen[0] = 0; g_ui_button_seen = 0;
    rm_ui_draw_bind(&ops);
    CHECK(runtime_mods_ui_panel_draw(0) == 0);
    rm_ui_draw_bind(NULL);
    printf("page: text='%s' buttons=%d count=%d errors=%d\n", g_ui_text_seen, g_ui_button_seen, runtime_mods_ui_panel_count(),
           runtime_mods_error_count("page-test"));
    CHECK(!strcmp(g_ui_text_seen, "page body") && g_ui_button_seen == 1);
    CHECK(runtime_mods_ui_panel_count() == 0);  // in-page Close Page button removed the page
    CHECK(runtime_mods_error_count("page-test") == 0);
    stop();
}

static void test_p4_ui_assets(void) {
    printf("\n== P4 assets/image decode/textures/custom draw ==\n");
    int w = 0, h = 0;
    unsigned char *rgba = rm_image_decode_rgba(PNG_1X1_RED, (int)sizeof PNG_1X1_RED, &w, &h);
    printf("png decode: %dx%d rgba=%02x %02x %02x %02x\n", w, h, rgba ? rgba[0] : 0, rgba ? rgba[1] : 0,
           rgba ? rgba[2] : 0, rgba ? rgba[3] : 0);
    CHECK(rgba && w == 1 && h == 1 && rgba[0] > 200 && rgba[1] < 60 && rgba[2] < 60 && rgba[3] > 100);
    free(rgba);
    const char *bad = "not an image";
    CHECK(rm_image_decode_rgba((const unsigned char *)bad, (int)strlen(bad), NULL, NULL) == NULL);
    const char *ids[] = {"p4-ui"};
    g_tex_created = g_tex_destroyed = 0; g_tex_next_handle = 1; g_p4_space = g_p4_rect = g_p4_line = g_p4_text_at = g_p4_image = g_p4_image_at = g_p4_progress = 0;
    start(ids, 1);
    CHECK(runtime_mods_loaded_count() == 1 && runtime_mods_failed_count() == 0);
    g_ui_text_seen[0] = 0;
    RmUiDrawOps ops = {test_ui_text, test_ui_button, test_ui_checkbox, test_ui_slider, test_ui_input, test_ui_select,
                       test_ui_table, test_ui_tree, test_ui_tree_end, test_ui_space, test_ui_rect, test_ui_line,
                       test_ui_text_at, test_ui_image, test_ui_image_at, test_ui_progress, test_ui_content_w, test_ui_content_h};
    rm_ui_draw_bind(&ops);
    CHECK(runtime_mods_ui_panel_draw(0) == 0);
    rm_ui_draw_bind(NULL);
    printf("p4-ui: text='%s' tex_created=%d tex_destroyed=%d space=%d rect=%d line=%d text_at=%d image=%d image_at=%d progress=%d errors=%d\n",
           g_ui_text_seen, g_tex_created, g_tex_destroyed, g_p4_space, g_p4_rect, g_p4_line, g_p4_text_at, g_p4_image,
           g_p4_image_at, g_p4_progress, runtime_mods_error_count("p4-ui"));
    CHECK(strstr(g_ui_text_seen, "asset=hello-asset cw=320 ch=200 al=1/4") != NULL);
    CHECK(g_tex_created == 2 && g_tex_w == 1 && g_tex_h == 1);
    CHECK(g_tex_destroyed == 2);
    CHECK(g_p4_space == 1 && g_p4_rect == 1 && g_p4_line == 1 && g_p4_text_at == 1 && g_p4_image == 1 && g_p4_image_at == 1 && g_p4_progress == 1);
    CHECK(runtime_mods_error_count("p4-ui") == 0);
    stop();
}

static int enabled_is(const char *path, const char *expected) {
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    char text[512];
    size_t n = fread(text, 1, sizeof text, f);
    fclose(f);
    return n == strlen(expected) && !memcmp(text, expected, n);
}

// Reuse the drop-in fixture below: b-user requires z-lib, wrong-game must stay off, a-new is unlisted.
static void test_manage_order(const char *path, Rows *rows) {
    printf("\n== Runtime Mods: startup order / Save / Discard / immediate toggles ==\n");
    const char *initial = "# priority\nz-lib  # library\n; note\n# off: wrong-game ; incompatible\nb-user\n";
    put("enabled.txt", initial);
    runtime_mods_init("test-version");
    rows->n = 0;
    rm_ui_rows(RM_UI_PAGE_MANAGE, 0, collect, rows);
    const RmUiRow *z = row_find(mod_list(0), "rm.manage:priority:z-lib");
    CHECK(z && z->kind == RM_UI_ORDER && z->enabled && z->cold && !strcmp(z->title, "1. z-lib"));
    CHECK(row_value_is(z, "On") && row_value_is(row_find(mod_list(0), "rm.manage:priority:wrong-game"), "Off"));
    rm_ui_adjust("rm.manage:priority:z-lib", -1);
    rm_ui_adjust("rm.manage:priority:unknown", 2);
    CHECK(!rm_ui_dirty());
    rm_ui_adjust("rm.manage:priority:z-lib", 3);
    CHECK(rm_ui_dirty() && enabled_is(path, initial));
    rm_ui_discard();
    CHECK(!rm_ui_dirty() && enabled_is(path, initial));
    rows->n = 0;
    rm_ui_rows(RM_UI_PAGE_MANAGE, 0, collect, rows);
    z = row_find(mod_list(0), "rm.manage:priority:z-lib");
    CHECK(z && !strcmp(z->title, "1. z-lib") && !row_find(rows, "rm.manage.pending"));

    rm_ui_adjust("rm.manage:priority:z-lib", 3);
    rm_ui_adjust("rm.manage:priority:a-new", -2);
    rm_ui_activate("rm.manage:priority:a-new");
    const char *toggled = "# priority\nz-lib  # library\n; note\n# off: wrong-game ; incompatible\nb-user\n# off: a-new\n";
    CHECK(rm_ui_dirty() && enabled_is(path, toggled));  // the immediate toggle did not save the draft
    put_bytes("enabled.txt", (const unsigned char *)"z-lib\0", 6);
    CHECK(rm_ui_save() != 0 && rm_ui_dirty() && strstr(rm_ui_last_error(), "enabled.txt"));
    put("enabled.txt", toggled);
    CHECK(rm_ui_save() == 0 && !rm_ui_dirty());
    CHECK(enabled_is(path, "# priority\n# off: a-new\n; note\n# off: wrong-game ; incompatible\nb-user\nz-lib  # library\n"));
    rm_ui_activate("rm.manage:priority:a-new");
    rm_ui_adjust("rm.manage:priority:z-lib", -3);
    rm_ui_discard();  // restore the newly saved order, not the boot order
    rows->n = 0;
    rm_ui_rows(RM_UI_PAGE_MANAGE, 0, collect, rows);
    z = row_find(mod_list(0), "rm.manage:priority:z-lib");
    const RmUiRow *first = row_find(rows, "rm.manage.order.0");
    CHECK(z && !strcmp(z->title, "4. z-lib") && row_find(rows, "rm.manage.pending"));
    CHECK(first && first->header && !strcmp(first->help, "z-lib"));  // actual order is unchanged
    CHECK(runtime_mods_loaded_id(0) && !strcmp(runtime_mods_loaded_id(0), "z-lib"));
    stop();

    runtime_mods_init("test-version");
    CHECK(runtime_mods_loaded_count() == 3 && !runtime_mods_failed_count());
    CHECK(runtime_mods_loaded_id(0) && !strcmp(runtime_mods_loaded_id(0), "a-new"));
    CHECK(runtime_mods_loaded_id(1) && !strcmp(runtime_mods_loaded_id(1), "z-lib"));  // dependency still wins
    CHECK(runtime_mods_loaded_id(2) && !strcmp(runtime_mods_loaded_id(2), "b-user"));
    rows->n = 0;
    rm_ui_rows(RM_UI_PAGE_MANAGE, 0, collect, rows);
    CHECK(!rm_ui_dirty() && !row_find(rows, "rm.manage.pending"));
    stop();
}

static void test_android_drop_in(void) {
    printf("\n== drop-in folders / opt-outs / RomFS (auto-load on all platforms) ==\n");
    size_t base = strlen(g_mods);
    // A fresh directory per process: the normal and valgrind test binaries share obj/runtime-mod-test and a fixed
    // drop-in dir would keep stale mods from the previous run (the Android auto-discovery tests would then see them).
    char sub[64];
#if defined(_WIN32)
    snprintf(sub, sizeof sub, "/drop-in-%lu", (unsigned long)_getpid());
#else
    snprintf(sub, sizeof sub, "/drop-in-%lu", (unsigned long)getpid());
#endif
    snprintf(g_mods + base, sizeof g_mods - base, "%s", sub);
    set_env("MHGU_RUNTIME_MODS_DIR", g_mods);
    mkdir(g_mods, 0755);
    char path[1200];
    snprintf(path, sizeof path, "%s/enabled.txt", g_mods);
    remove(path);
    mod("z-lib", "", "return 1");
    mod("a-new", "", "return 1");
    mod(".hidden", "", "return 1");
    mod("shared", "", "return 1");
    put("a-new/romfs/item", "test");
    put("no-manifest/romfs/item", "test");
    const char *layers[4];
    runtime_mods_init("test-version");  // all platforms: drop-in folders auto-load; .hidden/shared/no-manifest ignored
    CHECK(runtime_mods_loaded_count() == 2 && runtime_mods_failed_count() == 0);
    stop();
    runtime_mods_scan(1);
    int n = runtime_mods_romfs_layers(layers, 4);
    CHECK(n == 1 && strstr(layers[0], "/a-new/romfs"));
    CHECK(runtime_mods_loaded_count() == 0);  // discovery itself must not execute code
    for (int i = 0; i < n; i++) free((void *)layers[i]);
    runtime_mods_init("test-version");
    CHECK(runtime_mods_loaded_count() == 2 && runtime_mods_failed_count() == 0);
    CHECK(runtime_mods_loaded_id(0) && !strcmp(runtime_mods_loaded_id(0), "a-new"));
    Rows rows = {0};
    rm_ui_rows(RM_UI_PAGE_MANAGE, 0, collect, &rows);
    const RmUiRow *toggle = row_find(mod_list(0), "rm.manage:priority:a-new");
    CHECK(toggle && toggle->on && !row_find(&rows, "rm.manage.pending"));
    rm_ui_activate("rm.manage:priority:a-new");
    CHECK(runtime_mods_loaded_count() == 2);  // no hot unloading
    stop();

    mod("b-user", "[dependencies]\nz-lib = *", "return 1");
    mod("wrong-game", "game = 1.5.0", "return 1");
    put("wrong-game/romfs/item", "invalid");
    runtime_mods_scan(1);
    CHECK(runtime_mods_romfs_layers(layers, 4) == 0);
    runtime_mods_init("test-version");
    CHECK(runtime_mods_loaded_count() == 2 && runtime_mods_failed_count() == 1);
    CHECK(runtime_mods_loaded_id(0) && !strcmp(runtime_mods_loaded_id(0), "z-lib"));
    CHECK(runtime_mods_loaded_id(1) && !strcmp(runtime_mods_loaded_id(1), "b-user"));
    rows.n = 0;
    rm_ui_rows(RM_UI_PAGE_MANAGE, 0, collect, &rows);
    toggle = row_find(mod_list(0), "rm.manage:priority:a-new");
    CHECK(toggle && !toggle->on && !row_find(&rows, "rm.manage.pending"));
    rm_ui_activate("rm.manage:priority:a-new");
    stop();
    runtime_mods_scan(1);
    runtime_mods_init("test-version");
    CHECK(runtime_mods_loaded_count() == 3 && runtime_mods_failed_count() == 1);
    stop();

    put("enabled.txt", "\xef\xbb\xbfz-lib  # first\r\n# off: wrong-game\r\n");
    runtime_mods_scan(1);
    runtime_mods_init("test-version");
    CHECK(runtime_mods_loaded_count() == 3 && runtime_mods_failed_count() == 0);
    CHECK(runtime_mods_loaded_id(0) && !strcmp(runtime_mods_loaded_id(0), "z-lib"));
    rm_ui_activate("rm.manage:priority:z-lib");
    stop();
    runtime_mods_scan(1);
    runtime_mods_init("test-version");
    CHECK(runtime_mods_loaded_count() == 1 && runtime_mods_failed_count() == 1);  // b-user needs disabled z-lib
    CHECK(runtime_mods_loaded_id(0) && !strcmp(runtime_mods_loaded_id(0), "a-new"));
    stop();
    put("enabled.txt", "");
    runtime_mods_scan(1);
    runtime_mods_init("test-version");
    CHECK(runtime_mods_loaded_count() == 3 && runtime_mods_failed_count() == 1);
    stop();
    test_manage_order(path, &rows);
    put_bytes("enabled.txt", (const unsigned char *)"z-lib\0", 6);
    runtime_mods_scan(1);
    runtime_mods_init("test-version");
    CHECK(runtime_mods_loaded_count() == 0 && runtime_mods_failed_count() == 1);
    stop();
    g_mods[base] = 0;
    set_env("MHGU_RUNTIME_MODS_DIR", g_mods);
}

static void test_manifest_and_optin(void) {
    printf("\n== manifest validation / stale enabled.txt entries ==\n");
    start(NULL, 0);
    CHECK(runtime_mods_loaded_count() == 0);
    stop();
    mod("bad-kind", "kind = wasm\n", "rm.log('x')");
    mod("bad-game", "game = 1.5.0\n", "rm.log('x')");
    mod("bad-api", "api = 2\n", "rm.log('x')");
    mod("bad-version", "version = not-semver\n", "rm.log('x')");
    mod("bad-range", "[dependencies]\ndep-lib = >=oops\n", "rm.log('x')");
    mod("bad-section", "[nonsense]\nx = 1\n", "rm.log('x')");
    mod("bad-id", "id = other\n", "rm.log('x')");
    mod("bad-lua", "lua = nope.lua\n", "rm.log('x')");
    const char *bad[] = {"bad-kind", "bad-game", "bad-api", "bad-version", "bad-range", "bad-section", "bad-id", "bad-lua"};
    start(bad, 8);
    printf("bad manifests: loaded=%d failed=%d last=\"%s\"\n", runtime_mods_loaded_count(), runtime_mods_failed_count(), runtime_mods_last_init_error());
    CHECK(runtime_mods_loaded_count() == 0);
    CHECK(runtime_mods_failed_count() == 8);
    stop();
    const char *missing[] = {"no-such-mod"};
    start(missing, 1);
    CHECK(runtime_mods_loaded_count() == 0);
    CHECK(runtime_mods_failed_count() == 0);  // stale line for a deleted/uninstalled mod is ignored, not an error
    CHECK(runtime_mods_last_init_error()[0] == 0);
    stop();

    // W6 / U30 Stage 1: [mod] environment = client | server | both (default client).
    printf("\n== manifest environment (W6/U30 Stage 1) ==\n");
    mod("env-client", "environment = client\n", "rm.log('info', 'env-client ok')");
    mod("env-both", "environment = both\n", "rm.log('info', 'env-both ok')");
    mod("env-server", "environment = server\n", "error('server mod must not instantiate on client host')");
    mod("env-bad", "environment = headless\n", "rm.log('info', 'never')");
    const char *envs_ok[] = {"env-client", "env-both"};
    start(envs_ok, 2);
    CHECK(runtime_mods_loaded_count() == 2);
    CHECK(runtime_mods_failed_count() == 0);
    stop();
    const char *env_srv[] = {"env-server"};
    start(env_srv, 1);
    CHECK(runtime_mods_loaded_count() == 0);
    CHECK(runtime_mods_failed_count() == 1);
    CHECK(strstr(runtime_mods_last_init_error(), "requires server environment") != NULL);
    stop();
    const char *env_bad[] = {"env-bad"};
    start(env_bad, 1);
    CHECK(runtime_mods_loaded_count() == 0);
    CHECK(runtime_mods_failed_count() == 1);
    CHECK(strstr(runtime_mods_last_init_error(), "bad environment") != NULL);
    stop();
}

// Drop-in default + opt-out + stale enabled.txt entries (the old opt-in list is gone): no enabled.txt -> every mod
// loads; "# off: <id>" hides one; a deleted folder or an entry for an uninstalled id is ignored with no error.
static void test_drop_in_and_stale(void) {
    printf("\n== drop-in auto-load / # off: opt-out / stale enabled.txt (no errors after deleting a mod) ==\n");
    size_t base = strlen(g_mods);
#if defined(_WIN32)
    snprintf(g_mods + base, sizeof g_mods - base, "/stale-%lu", (unsigned long)_getpid());
#else
    snprintf(g_mods + base, sizeof g_mods - base, "/stale-%lu", (unsigned long)getpid());
#endif
    set_env("MHGU_RUNTIME_MODS_DIR", g_mods);
    mkdir(g_mods, 0755);
    char path[1200];
    snprintf(path, sizeof path, "%s/enabled.txt", g_mods);
    remove(path);
    mod("m1", "", "rm.log('info', 'm1 loaded')");
    mod("m2", "", "rm.log('info', 'm2 loaded')");
    // 1) no enabled.txt at all: both drop-in mods load, no error
    runtime_mods_init("test-version");
    CHECK(runtime_mods_loaded_count() == 2 && runtime_mods_failed_count() == 0);
    CHECK(runtime_mods_last_init_error()[0] == 0);
    stop();
    // 2) stale entries for never-installed mods + "# off: m2": stale lines ignored; m1 loads; no error
    put("enabled.txt", "deleted-mod\n# off: also-deleted\n# off: m2\n");
    runtime_mods_init("test-version");
    CHECK(runtime_mods_loaded_count() == 1 && runtime_mods_failed_count() == 0);
    CHECK(runtime_mods_loaded_id(0) && !strcmp(runtime_mods_loaded_id(0), "m1"));
    CHECK(runtime_mods_last_init_error()[0] == 0);
    // toggling a mod rewrites enabled.txt and drops the stale entries (deleted-mod / also-deleted) in passing
    rm_ui_activate("rm.manage:priority:m1");
    {
        char enbuf[2048] = "";
        snprintf(path, sizeof path, "%s/enabled.txt", g_mods);
        FILE *ef = fopen(path, "rb");
        if (ef) { size_t rn = fread(enbuf, 1, sizeof enbuf - 1, ef); enbuf[rn] = 0; fclose(ef); }
        CHECK(strstr(enbuf, "deleted-mod") == NULL && strstr(enbuf, "also-deleted") == NULL);
        CHECK(strstr(enbuf, "# off: m1") != NULL && strstr(enbuf, "# off: m2") != NULL);
    }
    stop();
    // 3) a listed mod folder is removed (mod.ini gone) while enabled.txt still has its line: no error; m2 still loads
    snprintf(path, sizeof path, "%s/m1/mod.ini", g_mods);
    remove(path);
    snprintf(path, sizeof path, "%s/m1/main.lua", g_mods);
    remove(path);
    put("enabled.txt", "m1\ndeleted-mod\n");
    runtime_mods_init("test-version");
    CHECK(runtime_mods_loaded_count() == 1 && runtime_mods_failed_count() == 0);
    CHECK(runtime_mods_loaded_id(0) && !strcmp(runtime_mods_loaded_id(0), "m2"));
    CHECK(runtime_mods_last_init_error()[0] == 0);
    stop();
    g_mods[base] = 0;
    set_env("MHGU_RUNTIME_MODS_DIR", g_mods);
}

static void test_chinese_mod_names(void) {
    printf("\n== Chinese/UTF-8 mod folder names, UTF-8 ids, BOM mod.ini, folder != id ==\n");
    size_t base = strlen(g_mods);
#if defined(_WIN32)
    snprintf(g_mods + base, sizeof g_mods - base, "/zh-%lu", (unsigned long)_getpid());
#else
    snprintf(g_mods + base, sizeof g_mods - base, "/zh-%lu", (unsigned long)getpid());
#endif
    set_env("MHGU_RUNTIME_MODS_DIR", g_mods);
    mkdir(g_mods, 0755);

    // 1) Chinese folder + Chinese id + UTF-8 BOM in mod.ini + romfs + dependency on another Chinese mod
    put("\xE4\xB8\xAD\xE6\x96\x87\xE5\x9F\xBA\xE7\xA1\x80\xE5\xBA\x93/mod.ini",
        "[mod]\n"
        "id = \xE4\xB8\xAD\xE6\x96\x87\xE5\x9F\xBA\xE7\xA1\x80\xE5\xBA\x93\n"
        "name = \xE4\xB8\xAD\xE6\x96\x87\xE5\x9F\xBA\xE7\xA1\x80\xE5\xBA\x93\n"
        "version = 1.0.0\n"
        "kind = lua\n"
        "lua = main.lua\n"
        "api = 1\n"
        "game = 1.4.0\n");
    put("\xE4\xB8\xAD\xE6\x96\x87\xE5\x9F\xBA\xE7\xA1\x80\xE5\xBA\x93/main.lua", "rm.log('info', 'zh-lib ok')");

    put("\xE6\x98\xBE\xE8\xA1\x80\xE6\x8F\x92\xE4\xBB\xB6/mod.ini",
        "\xEF\xBB\xBF[mod]\n"
        "id = \xE6\x98\xBE\xE8\xA1\x80\xE6\x8F\x92\xE4\xBB\xB6\n"
        "name = \xE6\x98\xBE\xE8\xA1\x80\xE6\x8F\x92\xE4\xBB\xB6\n"
        "version = 1.2.0\n"
        "kind = lua\n"
        "lua = main.lua\n"
        "api = 1\n"
        "game = 1.4.0\n"
        "[dependencies]\n"
        "\xE4\xB8\xAD\xE6\x96\x87\xE5\x9F\xBA\xE7\xA1\x80\xE5\xBA\x93 = >=1.0.0\n");
    put("\xE6\x98\xBE\xE8\xA1\x80\xE6\x8F\x92\xE4\xBB\xB6/main.lua",
        "rm.setting_bool{id='show_hp', key='show_hp', label='\xE6\x98\xBE\xE7\xA4\xBA\xE8\xA1\x80\xE9\x87\x8F', default=true}\n"
        "rm.log('info', 'zh-hp ok')\n");
    put("\xE6\x98\xBE\xE8\xA1\x80\xE6\x8F\x92\xE4\xBB\xB6/romfs/marker.txt", "ok");

    // 2) Chinese folder with spaces + ASCII id (user renamed folder to Chinese)
    put("\xE5\xA4\xAA\xE5\x88\x80 \xE5\x8A\xA8\xE4\xBD\x9C\xE4\xBF\xAE\xE6\x94\xB9/mod.ini",
        "[mod]\n"
        "id = ls-motion\n"
        "name = \xE5\xA4\xAA\xE5\x88\x80\xE5\x8A\xA8\xE4\xBD\x9C\xE4\xBF\xAE\xE6\x94\xB9\n"
        "version = 2.0.0\n"
        "kind = lua\n"
        "lua = main.lua\n"
        "api = 1\n"
        "game = 1.4.0\n");
    put("\xE5\xA4\xAA\xE5\x88\x80 \xE5\x8A\xA8\xE4\xBD\x9C\xE4\xBF\xAE\xE6\x94\xB9/main.lua", "rm.log('info', 'ls-motion ok')");
    put("\xE5\xA4\xAA\xE5\x88\x80 \xE5\x8A\xA8\xE4\xBD\x9C\xE4\xBF\xAE\xE6\x94\xB9/romfs/marker.txt", "ok");

    // All three auto-load cleanly, RomFS layers found from actual folders, config & report work
    const char *layers[8] = {0};
    int nl = runtime_mods_romfs_layers(layers, 8);
    CHECK(nl == 2);
    int found_zh_romfs = 0, found_ls_romfs = 0;
    for (int i = 0; i < nl; i++) {
        if (strstr(layers[i], "\xE6\x98\xBE\xE8\xA1\x80\xE6\x8F\x92\xE4\xBB\xB6/romfs")) found_zh_romfs = 1;
        if (strstr(layers[i], "\xE5\xA4\xAA\xE5\x88\x80 \xE5\x8A\xA8\xE4\xBD\x9C\xE4\xBF\xAE\xE6\x94\xB9/romfs")) found_ls_romfs = 1;
        free((void *)layers[i]);
    }
    CHECK(found_zh_romfs && found_ls_romfs);

    runtime_mods_init("test-version");
    CHECK(runtime_mods_loaded_count() == 3 && runtime_mods_failed_count() == 0);
    CHECK(runtime_mods_last_init_error()[0] == 0);

    // Toggle setting and save config.ini inside the Chinese folder
    rm_ui_adjust("rm.\xE6\x98\xBE\xE8\xA1\x80\xE6\x8F\x92\xE4\xBB\xB6.show_hp", -1);
    CHECK(rm_ui_dirty() == 1);
    CHECK(rm_ui_save() == 0);
    {
        char cfg[1200], buf[256] = "";
        snprintf(cfg, sizeof cfg, "%s/\xE6\x98\xBE\xE8\xA1\x80\xE6\x8F\x92\xE4\xBB\xB6/config.ini", g_mods);
        FILE *cf = fopen(cfg, "rb");
        CHECK(cf != NULL);
        if (cf) { size_t rn = fread(buf, 1, sizeof buf - 1, cf); buf[rn] = 0; fclose(cf); }
        CHECK(strstr(buf, "show_hp=false") != NULL);
    }

    // compatibility.json contains both Chinese id and ASCII id cleanly
    rm_ui_activate("rm.manage:export-compat");
    {
        char rp[1200];
        snprintf(rp, sizeof rp, "%s/compatibility.json", g_mods);
        FILE *rf = fopen(rp, "rb");
        CHECK(rf != NULL);
        if (rf) {
            fseek(rf, 0, SEEK_END);
            long sz = ftell(rf);
            fseek(rf, 0, SEEK_SET);
            char *rb = sz > 0 ? calloc(1, (size_t)sz + 1) : NULL;
            if (rb && fread(rb, 1, (size_t)sz, rf) == (size_t)sz) {
                CHECK(strstr(rb, "\"id\":\"\xE6\x98\xBE\xE8\xA1\x80\xE6\x8F\x92\xE4\xBB\xB6\"") != NULL);
                CHECK(strstr(rb, "\"id\":\"ls-motion\"") != NULL);
            } else {
                CHECK(0);
            }
            free(rb);
            fclose(rf);
        }
    }
    stop();

    // 3) Opt-out in enabled.txt by Chinese id and by ASCII id
    put("enabled.txt", "# off: \xE6\x98\xBE\xE8\xA1\x80\xE6\x8F\x92\xE4\xBB\xB6\n# off: ls-motion\n");
    runtime_mods_init("test-version");
    CHECK(runtime_mods_loaded_count() == 1 && runtime_mods_failed_count() == 0);
    CHECK(runtime_mods_loaded_id(0) && !strcmp(runtime_mods_loaded_id(0), "\xE4\xB8\xAD\xE6\x96\x87\xE5\x9F\xBA\xE7\xA1\x80\xE5\xBA\x93"));
    stop();

    // 4) Invalid manifest id (path traversal / invalid UTF-8) is still rejected
    put("bad-zh-id/mod.ini",
        "[mod]\n"
        "id = ../evil\n"
        "name = Bad\n"
        "version = 1.0.0\n"
        "kind = lua\n"
        "lua = main.lua\n"
        "api = 1\n"
        "game = 1.4.0\n");
    put("bad-zh-id/main.lua", "");
    put("bad-utf8-id/mod.ini",
        "[mod]\n"
        "id = \xFF\xFE\n"
        "name = BadUTF8\n"
        "version = 1.0.0\n"
        "kind = lua\n"
        "lua = main.lua\n"
        "api = 1\n"
        "game = 1.4.0\n");
    put("bad-utf8-id/main.lua", "");
    put("enabled.txt", "bad-zh-id\nbad-utf8-id\n# off: \xE4\xB8\xAD\xE6\x96\x87\xE5\x9F\xBA\xE7\xA1\x80\xE5\xBA\x93\n# off: \xE6\x98\xBE\xE8\xA1\x80\xE6\x8F\x92\xE4\xBB\xB6\n# off: ls-motion\n");
    runtime_mods_init("test-version");
    CHECK(runtime_mods_loaded_count() == 0 && runtime_mods_failed_count() == 2);
    stop();

    g_mods[base] = 0;
    set_env("MHGU_RUNTIME_MODS_DIR", g_mods);
}

// Feedback #3 issue 1: one attack instance hits X then Y; another instance contacts X before the first settles on Y.
// No target has more than one pending record, yet A's second hit on Y must keep inst=1 idx=2 (not restart at 1).
static void test_interleaved_hit_index(void) {
    printf("\n== P5 hit index: interleaved attacks keep per-instance hit_index ==\n");
    const char *ids[] = {"hit-attr-test"};
    const uint32_t a = 0x12008C00u, b = 0x12008D00u, x = 0x12006000u, y = 0x1200B000u;
    for (int order = 0; order < 3; ++order) {
        start(ids, 1);
        hit_fake_setup(a, 90);
        hit_fake_setup(b, 91);
        ST32(y + 0x1428, 0x1200C000);
        ST16(0x1200C000 + 0x1b6, 4321);
        ST32(0x1200C000 + 0x370, 100);
        ST32(0x1200C000 + 0x374, 100);
        hit_call(0, a, x);
        hit_fake_settle_at(x, NULL);
        CHECK(strstr(g_notice_text, " inst=1 idx=1 ") != NULL);
        hit_call(0, a, y);
        if (order != 0) hit_call(0, b, x);
        if (order == 2) hit_fake_settle_at(x, NULL);
        g_notify_count = 0;
        g_notice_text[0] = 0;
        hit_fake_settle_at(y, NULL);
        printf("interleaved order=%d A-Y: %s (expected inst=1 idx=2)\n", order, g_notice_text);
        CHECK(g_notify_count == 1 && !strncmp(g_notice_text, "matched ", 8));
        CHECK(strstr(g_notice_text, " inst=1 idx=2 ") != NULL);
        if (order == 0) hit_call(0, b, x);
        if (order != 2) hit_fake_settle_at(x, NULL);
        stop();
    }
}

// ---- B1.2b identity mapping tests -----------------------------------------------------------------------------------
// Logical keys, .identity/mapping.json (schema/version/digest/content_hash), reservations, identity conflicts and the
// schema-2 identity report. Expected digests/hashes are recomputed independently with updater/sha256.c.
#define IDENT_META_SCALE "{\"logical_key\":\"scale\",\"id\":\"ident-a:zeta\",\"aliases\":[\"b\",\"a\",\"a\"],\"name\":\"Scale\"}"
#define IDENT_META_SCALE2 "{\"logical_key\":\"scale\",\"id\":\"ident-a:scale2\",\"aliases\":[\"z\"],\"name\":\"Scale v2\"}"

static void ident_sha(const char *data, size_t len, char out[40]) {
    Sha256 s;
    char hex[65];
    sha256_init(&s);
    if (len) sha256_update(&s, data, len);
    sha256_hex(&s, hex);
    memcpy(out, "sha256:", 7);
    memcpy(out + 7, hex, 32);
    out[39] = 0;
}
static int test_rmdir_p(const char *p) {
#if defined(_WIN32)
    return _rmdir(p);
#else
    return rmdir(p);
#endif
}
static void ident_path(char *out, size_t cap, const char *suffix) {
    snprintf(out, cap, "%s/.identity/%s", g_mods, suffix);
}
static void ident_clean(void) {
    char p[1400];
    ident_path(p, sizeof p, "mapping.json.tmp");
    remove(p);
    test_rmdir_p(p);
    ident_path(p, sizeof p, "mapping.json");
    remove(p);
    snprintf(p, sizeof p, "%s/.identity", g_mods);
    test_rmdir_p(p);
}
static void ident_mkdir(const char *rel) {
    char p[1400];
    snprintf(p, sizeof p, "%s/%s", g_mods, rel);
    mkdir(p, 0755);
}
static int ident_exists(void) {
    char p[1400];
    ident_path(p, sizeof p, "mapping.json");
    struct stat st;
    return stat(p, &st) == 0;
}
static int ident_dir_exists(void) {
    char p[1400];
    snprintf(p, sizeof p, "%s/.identity", g_mods);
    struct stat st;
    return stat(p, &st) == 0;
}
static int ident_read(char *out, size_t cap) {
    char p[1400];
    ident_path(p, sizeof p, "mapping.json");
    return read_log_file(p, out, cap);
}
// Independent digest check: hash the entries array bytes taken from the file and compare with the file's digest.
static int ident_file_digest_matches(const char *txt) {
    const char *e = strstr(txt, "\"entries\":");
    if (!e) return 0;
    const char *arr = e + strlen("\"entries\":");
    if (*arr != '[') return 0;
    const char *end = strrchr(arr, ']');
    if (!end) return 0;
    char got[40];
    ident_sha(arr, (size_t)(end - arr + 1), got);
    const char *d = strstr(txt, "\"digest\":\"");
    if (!d) return 0;
    return !strncmp(d + 10, got, 39) && d[10 + 39] == '"';
}
// Writes a canonical mapping file from entries-array content (one object or comma-separated objects, already sorted).
static void ident_write_mapping(const char *entries, int version) {
    char digest[40], arr[16384], buf[16600];
    snprintf(arr, sizeof arr, "[%s]", entries);
    ident_sha(arr, strlen(arr), digest);
    snprintf(buf, sizeof buf, "{\"schema\":1,\"mapping_version\":%d,\"digest\":\"%s\",\"entries\":%s}\n", version, digest,
             arr);
    put(".identity/mapping.json", buf);
}
static void ident_escape_lua(const char *s, char *out, size_t cap) {
    size_t w = 0;
    for (const unsigned char *p = (const unsigned char *)s; *p && w + 8 < cap; ++p) {
        if (*p == '\\' || *p == '"') { out[w++] = '\\'; out[w++] = (char)*p; }
        else if (*p == '\n') { out[w++] = '\\'; out[w++] = 'n'; }
        else if (*p == '\r') { out[w++] = '\\'; out[w++] = 'r'; }
        else out[w++] = (char)*p;
    }
    out[w] = 0;
}
static void ident_reset_notify(void) {
    g_notify_count = 0;
    g_notice_title[0] = 0;
    g_notice_text[0] = 0;
}
static int ident_notify_ok(void) {
    return g_notify_count == 1 && !strcmp(g_notice_title, "ident") && !strcmp(g_notice_text, "ok|");
}
static int ident_notify_err(const char *needle) {
    if (g_notify_count != 1 || strcmp(g_notice_title, "ident") || strncmp(g_notice_text, "err|", 4)) return 0;
    return !needle || strstr(g_notice_text, needle) != NULL;
}
// Lua mod: claim (kind,id) then rm.content_meta(kind,id,meta); notify "ok|" or "err|<error>".
static void ident_mod_meta(const char *id, const char *kind, uint32_t cid, const char *meta) {
    char esc[2048], lua[3072];
    ident_escape_lua(meta, esc, sizeof esc);
    snprintf(lua, sizeof lua,
             "local ok,err=rm.content_claim('%s',%u)\n"
             "if not ok then rm.notify('ident','claim|'..tostring(err)); return end\n"
             "local mok,merr=rm.content_meta('%s',%u,\"%s\")\n"
             "rm.notify('ident',(mok and 'ok' or 'err')..'|'..tostring(merr or ''))\n",
             kind, (unsigned)cid, kind, (unsigned)cid, esc);
    mod(id, "", lua);
}
static void ident_mod_lua(const char *id, const char *fmt, ...) {
    char lua[4096];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(lua, sizeof lua, fmt, ap);
    va_end(ap);
    mod(id, "", lua);
}

static void test_identity_mapping(void) {
    printf("\n== B1.2b identity mapping: logical keys, mapping.json/version/digest, reservations, conflicts, report ==\n");
    // No earlier (unkeyed) scenario may create a mapping file: unkeyed meta never creates .identity/mapping.json.
    CHECK(!ident_exists() && !ident_dir_exists());
    ident_clean();
    setup_fake_player();
    const char *a_ids[] = {"ident-a"};

    // ---- A: keyed Lua meta binds mapping + file/version/digest/entry; report; restart persistence/idempotence --------
    {
        char map[8192], entry[1400], h[40], digest[40], expect[2048], want[2600];
        ident_reset_notify();
        ident_sha(IDENT_META_SCALE, strlen(IDENT_META_SCALE), h);
        ident_mod_meta("ident-a", "item", 3540, IDENT_META_SCALE);
        start(a_ids, 1);
        printf("identity A: loaded=%d failed=%d notice=%s\n", runtime_mods_loaded_count(), runtime_mods_failed_count(),
               g_notice_text);
        CHECK(runtime_mods_loaded_count() == 1 && runtime_mods_failed_count() == 0);
        CHECK(ident_notify_ok());
        const char *owner = NULL;
        const char *j = rm_host_content_meta_get("item", 3540, &owner);
        CHECK(j && !strcmp(j, IDENT_META_SCALE) && owner && !strcmp(owner, "ident-a"));
        CHECK(ident_read(map, sizeof map) > 0 && json_valid(map) && ident_file_digest_matches(map));
        snprintf(entry, sizeof entry,
                 "{\"owner\":\"ident-a\",\"kind\":\"item\",\"key\":\"ident-a/item/scale\",\"id\":3540,"
                 "\"legacy_ids\":[],\"aliases\":[\"a\",\"b\",\"ident-a:zeta\"],\"status\":\"active\","
                 "\"content_hash\":\"%s\"}",
                 h);
        {
            char arr[1500];
            snprintf(arr, sizeof arr, "[%s]", entry);
            ident_sha(arr, strlen(arr), digest);
        }
        snprintf(expect, sizeof expect,
                 "{\"schema\":1,\"mapping_version\":1,\"digest\":\"%s\",\"entries\":[%s]}\n", digest, entry);
        CHECK(!strcmp(map, expect));
        printf("identity mapping sample: %s", map);
        save_report();
        snprintf(want, sizeof want,
                 "\"identity\":{\"mapping_version\":1,\"digest\":\"%s\",\"implemented\":true,\n\"entries\":[\n"
                 "{\"owner\":\"ident-a\",\"kind\":\"item\",\"id\":3540,\"key\":\"ident-a/item/scale\",\"status\":\"active\","
                 "\"aliases\":[\"a\",\"b\",\"ident-a:zeta\"],\"legacy_ids\":[],\"content_hash\":\"%s\"}],\n"
                 "\"conflicts\":[],\n\"unresolved\":[]}",
                 digest, h);
        CHECK(strstr(report_json, want) != NULL);
        CHECK(strstr(report_json, "\"resources\":{\"effects_owners\":[],\"guest_blocks\":0,\"ldn_sockets\":[],\"claims\":1,") != NULL);
        printf("identity report sample: %s\n", want);
        stop();
        // Restart on the same directory: same mod claims the same id and re-binds the same key/meta -> idempotent:
        // mapping version/digest/file stay unchanged, no rewrite.
        ident_reset_notify();
        start(a_ids, 1);
        CHECK(runtime_mods_loaded_count() == 1 && runtime_mods_failed_count() == 0 && ident_notify_ok());
        CHECK(ident_read(map, sizeof map) > 0 && !strcmp(map, expect));
        CHECK(runtime_mods_conflicts_count(RM_CONFLICT_IDENTITY) == 0 &&
              runtime_mods_conflicts_count(RM_CONFLICT_CONTENT_CLAIM) == 0);
        save_report();
        CHECK(strstr(report_json, want) != NULL);
        stop();
    }

    // ---- B: same entry update: aliases/content_hash changed -> version++/digest/file update ----------------------------
    {
        char entries[1400], map[8192], entry[1400], h0[40], h[40], digest[40], expect[2048];
        ident_clean();
        ident_sha(IDENT_META_SCALE, strlen(IDENT_META_SCALE), h0);
        snprintf(entries, sizeof entries,
                 "{\"owner\":\"ident-a\",\"kind\":\"item\",\"key\":\"ident-a/item/scale\",\"id\":3540,"
                 "\"legacy_ids\":[],\"aliases\":[\"a\",\"b\",\"ident-a:zeta\"],\"status\":\"active\","
                 "\"content_hash\":\"%s\"}",
                 h0);
        ident_write_mapping(entries, 1);
        ident_reset_notify();
        ident_sha(IDENT_META_SCALE2, strlen(IDENT_META_SCALE2), h);
        ident_mod_meta("ident-a", "item", 3540, IDENT_META_SCALE2);
        start(a_ids, 1);
        CHECK(runtime_mods_loaded_count() == 1 && ident_notify_ok());
        snprintf(entry, sizeof entry,
                 "{\"owner\":\"ident-a\",\"kind\":\"item\",\"key\":\"ident-a/item/scale\",\"id\":3540,"
                 "\"legacy_ids\":[],\"aliases\":[\"ident-a:scale2\",\"z\"],\"status\":\"active\","
                 "\"content_hash\":\"%s\"}",
                 h);
        {
            char arr[1500];
            snprintf(arr, sizeof arr, "[%s]", entry);
            ident_sha(arr, strlen(arr), digest);
        }
        snprintf(expect, sizeof expect,
                 "{\"schema\":1,\"mapping_version\":2,\"digest\":\"%s\",\"entries\":[%s]}\n", digest, entry);
        CHECK(ident_read(map, sizeof map) > 0 && !strcmp(map, expect) && ident_file_digest_matches(map) && json_valid(map));
        save_report();
        CHECK(strstr(report_json, "\"mapping_version\":2,") != NULL);
        CHECK(strstr(report_json, "\"aliases\":[\"ident-a:scale2\",\"z\"]") != NULL && strstr(report_json, h) != NULL);
        stop();
    }

    // ---- C: unkeyed follow-up meta on an existing entry keeps key/status, updates content_hash/aliases ----------------
    {
        char map[8192], entry[1400], h[40];
        ident_clean();
        ident_reset_notify();
        ident_mod_meta("ident-a", "item", 3540, IDENT_META_SCALE);
        start(a_ids, 1);
        CHECK(runtime_mods_loaded_count() == 1 && ident_notify_ok());
        stop();
        // C1: valid JSON, no logical_key, string id = alias -> key kept, aliases recomputed to the string id, hash updated.
        const char *c1 = "{\"id\":\"ident-a:zeta\",\"name\":\"Scale v3\"}";
        ident_sha(c1, strlen(c1), h);
        ident_reset_notify();
        ident_mod_meta("ident-a", "item", 3540, c1);
        start(a_ids, 1);
        CHECK(runtime_mods_loaded_count() == 1 && ident_notify_ok());
        snprintf(entry, sizeof entry,
                 "{\"owner\":\"ident-a\",\"kind\":\"item\",\"key\":\"ident-a/item/scale\",\"id\":3540,"
                 "\"legacy_ids\":[],\"aliases\":[\"ident-a:zeta\"],\"status\":\"active\",\"content_hash\":\"%s\"}",
                 h);
        CHECK(ident_read(map, sizeof map) > 0 && strstr(map, "\"mapping_version\":2,") && strstr(map, entry) &&
              ident_file_digest_matches(map) && json_valid(map));
        stop();
        // C2: private/non-JSON meta -> hash updated, existing aliases preserved (no alias declaration to apply).
        const char *c2 = "PRIVATE-IDENT";
        ident_sha(c2, strlen(c2), h);
        ident_reset_notify();
        ident_mod_meta("ident-a", "item", 3540, c2);
        start(a_ids, 1);
        CHECK(runtime_mods_loaded_count() == 1 && ident_notify_ok());
        snprintf(entry, sizeof entry,
                 "{\"owner\":\"ident-a\",\"kind\":\"item\",\"key\":\"ident-a/item/scale\",\"id\":3540,"
                 "\"legacy_ids\":[],\"aliases\":[\"ident-a:zeta\"],\"status\":\"active\",\"content_hash\":\"%s\"}",
                 h);
        CHECK(ident_read(map, sizeof map) > 0 && strstr(map, "\"mapping_version\":3,") && strstr(map, entry) &&
              ident_file_digest_matches(map) && json_valid(map));
        {
            const char *owner = NULL;
            const char *j = rm_host_content_meta_get("item", 3540, &owner);
            CHECK(j && !strcmp(j, c2) && owner && !strcmp(owner, "ident-a"));
        }
        stop();
        // C3: valid JSON without aliases/id -> aliases recomputed to [] (key still kept), hash updated.
        const char *c3 = "{\"name\":\"Scale v5\"}";
        ident_sha(c3, strlen(c3), h);
        ident_reset_notify();
        ident_mod_meta("ident-a", "item", 3540, c3);
        start(a_ids, 1);
        CHECK(runtime_mods_loaded_count() == 1 && ident_notify_ok());
        snprintf(entry, sizeof entry,
                 "{\"owner\":\"ident-a\",\"kind\":\"item\",\"key\":\"ident-a/item/scale\",\"id\":3540,"
                 "\"legacy_ids\":[],\"aliases\":[],\"status\":\"active\",\"content_hash\":\"%s\"}",
                 h);
        CHECK(ident_read(map, sizeof map) > 0 && strstr(map, "\"mapping_version\":4,") && strstr(map, entry) &&
              ident_file_digest_matches(map) && json_valid(map));
        save_report();
        CHECK(strstr(report_json, "\"mapping_version\":4,") != NULL &&
              strstr(report_json, "\"aliases\":[],\"legacy_ids\":[]") != NULL);
        stop();
    }

    // ---- D: no logical_key -> unkeyed (numeric/string id never creates a key); keyed meta later binds ----------------
    {
        char map[8192], hh[40], ent[600];
        ident_clean();
        ident_reset_notify();
        ident_mod_lua("ident-unkeyed",
                      "local function put(id,j)\n"
                      "  local ok,err=rm.content_claim('item',id)\n"
                      "  assert(ok,err)\n"
                      "  local m,e=rm.content_meta('item',id,j)\n"
                      "  assert(m,e)\n"
                      "end\n"
                      "put(28673,'{\"id\":123,\"name\":\"numeric id\"}')\n"
                      "put(28674,'{\"id\":\"123\",\"name\":\"numeric string id\"}')\n"
                      "put(28675,'{\"id\":\"ident-unkeyed:str\",\"name\":\"string id\"}')\n"
                      "put(28676,'PRIVATE-UNKEYED')\n"
                      "rm.notify('ident','unkeyed-ok')\n");
        const char *ids[] = {"ident-unkeyed"};
        start(ids, 1);
        CHECK(runtime_mods_loaded_count() == 1 && runtime_mods_failed_count() == 0);
        CHECK(g_notify_count == 1 && !strcmp(g_notice_title, "ident") && !strcmp(g_notice_text, "unkeyed-ok"));
        CHECK(!ident_exists() && !ident_dir_exists());
        const char *owner = NULL;
        const char *j = NULL;
        CHECK((j = rm_host_content_meta_get("item", 28673, &owner)) && !strcmp(j, "{\"id\":123,\"name\":\"numeric id\"}"));
        CHECK((j = rm_host_content_meta_get("item", 28674, &owner)) && !strcmp(j, "{\"id\":\"123\",\"name\":\"numeric string id\"}"));
        CHECK((j = rm_host_content_meta_get("item", 28675, &owner)) && strstr(j, "ident-unkeyed:str") != NULL);
        CHECK((j = rm_host_content_meta_get("item", 28676, &owner)) && !strcmp(j, "PRIVATE-UNKEYED"));
        save_report();
        CHECK(strstr(report_json,
                     "\"identity\":{\"mapping_version\":0,\"digest\":\"" EMPTY_MAP_DIGEST "\",\"implemented\":true,\n"
                     "\"entries\":[\n"
                     "{\"owner\":\"ident-unkeyed\",\"kind\":\"item\",\"id\":28673,\"key\":null,\"status\":\"unkeyed\"},\n"
                     "{\"owner\":\"ident-unkeyed\",\"kind\":\"item\",\"id\":28674,\"key\":null,\"status\":\"unkeyed\"},\n"
                     "{\"owner\":\"ident-unkeyed\",\"kind\":\"item\",\"id\":28675,\"key\":null,\"status\":\"unkeyed\"},\n"
                     "{\"owner\":\"ident-unkeyed\",\"kind\":\"item\",\"id\":28676,\"key\":null,\"status\":\"unkeyed\"}],\n"
                     "\"conflicts\":[],\n\"unresolved\":[]}") != NULL);
        stop();
        // Same owner + unkeyed meta before ever keyed: unkeyed, no mapping; a later keyed meta binds the entry.
        ident_reset_notify();
        ident_mod_meta("ident-a", "item", 3540, "{\"id\":\"ident-a:pre\"}");
        start(a_ids, 1);
        CHECK(runtime_mods_loaded_count() == 1 && ident_notify_ok());
        CHECK(!ident_exists() && !ident_dir_exists());
        stop();
        const char *later = "{\"logical_key\":\"later\",\"id\":\"ident-a:later\"}";
        ident_reset_notify();
        ident_mod_meta("ident-a", "item", 3540, later);
        start(a_ids, 1);
        CHECK(runtime_mods_loaded_count() == 1 && ident_notify_ok());
        ident_sha(later, strlen(later), hh);
        snprintf(ent, sizeof ent,
                 "{\"owner\":\"ident-a\",\"kind\":\"item\",\"key\":\"ident-a/item/later\",\"id\":3540,"
                 "\"legacy_ids\":[],\"aliases\":[\"ident-a:later\"],\"status\":\"active\",\"content_hash\":\"%s\"}",
                 hh);
        CHECK(ident_read(map, sizeof map) > 0 && json_valid(map) && ident_file_digest_matches(map) &&
              strstr(map, "\"mapping_version\":1,") && strstr(map, ent));
        stop();
        ident_clean();
    }

    // ---- E: numeric-string id is not an alias; invalid keyed declarations are rejected without side effects -------
    {
        char map[2048], entry[700], hh[40];
        ident_clean();
        const char *plain = "{\"logical_key\":\"plain\",\"id\":\"123\"}";
        ident_sha(plain, strlen(plain), hh);
        ident_reset_notify();
        ident_mod_meta("ident-a", "item", 3540, plain);
        start(a_ids, 1);
        CHECK(runtime_mods_loaded_count() == 1 && ident_notify_ok());
        snprintf(entry, sizeof entry,
                 "{\"owner\":\"ident-a\",\"kind\":\"item\",\"key\":\"ident-a/item/plain\",\"id\":3540,"
                 "\"legacy_ids\":[],\"aliases\":[],\"status\":\"active\",\"content_hash\":\"%s\"}",
                 hh);
        CHECK(ident_read(map, sizeof map) > 0 && strstr(map, entry) && ident_file_digest_matches(map) && json_valid(map));
        stop();
        ident_clean();
        ident_reset_notify();
        // A single mod tries each invalid declaration; all must fail with the documented error and leave no mapping
        // file/entry; an unkeyed meta with invalid aliases keeps the old behavior (accepted, no mapping).
        ident_mod_lua("ident-a",
                      "assert(rm.content_claim('item',29440))\n"
                      "local ok,err=rm.content_meta('item',29440,'{\"logical_key\":7}')\n"
                      "assert(not ok and err and err:find('logical_key must be a string',1,true), tostring(err))\n"
                      "ok,err=rm.content_meta('item',29440,'{\"logical_key\":\"bad/key\"}')\n"
                      "assert(not ok and err and err:find('logical_key must match',1,true), tostring(err))\n"
                      "ok,err=rm.content_meta('item',29440,'{\"logical_key\":\"'..string.rep('a',65)..'\"}')\n"
                      "assert(not ok and err and err:find('logical_key must match',1,true), tostring(err))\n"
                      "ok,err=rm.content_meta('item',29440,'{\"logical_key\":\"ok\",\"aliases\":\"nope\"}')\n"
                      "assert(not ok and err and err:find('aliases must be an array',1,true), tostring(err))\n"
                      "ok,err=rm.content_meta('item',29440,'{\"logical_key\":\"ok\",\"aliases\":[1]}')\n"
                      "assert(not ok and err and err:find('aliases must be an array',1,true), tostring(err))\n"
                      "ok,err=rm.content_meta('item',29440,'{\"logical_key\":\"ok\",\"aliases\":[\"\"]}')\n"
                      "assert(not ok and err and err:find('alias must be 1..128',1,true), tostring(err))\n"
                      "ok,err=rm.content_meta('item',29440,'{\"logical_key\":\"ok\",\"aliases\":[\"'..string.rep('b',129)..'\"]}')\n"
                      "assert(not ok and err and err:find('alias must be 1..128',1,true), tostring(err))\n"
                      "ok,err=rm.content_meta('item',29440,'{\"logical_key\":\"ok\",\"aliases\":[\"1\",\"2\",\"3\",\"4\",\"5\",\"6\",\"7\",\"8\"],\"id\":\"ident-a:nine\"}')\n"
                      "assert(not ok and err and err:find('too many aliases',1,true), tostring(err))\n"
                      "assert(rm.content_claim('item',29441))\n"
                      "local m,e=rm.content_meta('item',29441,'{\"aliases\":\"weird\",\"id\":123}')\n"
                      "assert(m,e)\n"
                      "rm.notify('ident','invalid-ok')\n");
        start(a_ids, 1);
        CHECK(runtime_mods_loaded_count() == 1 && runtime_mods_failed_count() == 0);
        CHECK(g_notify_count == 1 && !strcmp(g_notice_title, "ident") && !strcmp(g_notice_text, "invalid-ok"));
        CHECK(!ident_exists() && !ident_dir_exists());
        CHECK(runtime_mods_conflicts_count(RM_CONFLICT_IDENTITY) == 0);
        const char *owner = NULL;
        CHECK(rm_host_content_meta_get("item", 29440, &owner) == NULL);
        const char *j = rm_host_content_meta_get("item", 29441, &owner);
        CHECK(j && !strcmp(j, "{\"aliases\":\"weird\",\"id\":123}"));
        save_report();
        CHECK(strstr(report_json, "\"implemented\":true") != NULL && strstr(report_json, "\"mapping_version\":0,") != NULL &&
              strstr(report_json, "\"key\":null,\"status\":\"unkeyed\"") != NULL);
        stop();
        ident_clean();
    }

    // ---- F: reservations: explicit claim reserved conflict, auto alloc skips, same owner allowed, legacy ids -------
    {
        char entries[1400], seed_hash[40], map[8192], before[8192], want[1600];
        ident_clean();
        ident_sha("{}", 2, seed_hash);
        snprintf(entries, sizeof entries,
                 "{\"owner\":\"seed-owner\",\"kind\":\"item\",\"key\":\"seed-owner/item/scale\",\"id\":28672,"
                 "\"legacy_ids\":[28656],\"aliases\":[],\"status\":\"active\",\"content_hash\":\"%s\"}",
                 seed_hash);
        ident_write_mapping(entries, 3);
        CHECK(ident_read(before, sizeof before) > 0 && json_valid(before) && ident_file_digest_matches(before));
        // Install seed-owner as a known-but-disabled mod so its effective status is deterministic ("disabled") even
        // when the suite reruns on a mods directory left by a previous run (leak-runtime-mod reruns the binary).
        mod("seed-owner", "", "return 1");
        // F1: another owner cannot explicitly claim the primary or the legacy reserved id.
        ident_reset_notify();
        ident_mod_lua("ident-other",
                      "local c,e=rm.content_claim('item',28656)\n"
                      "rm.notify('ident',(c and 'ok' or 'err')..'|'..tostring(e or ''))\n");
        const char *other[] = {"ident-other"};
        start(other, 1);
        printf("identity F1: loaded=%d notice=%s\n", runtime_mods_loaded_count(), g_notice_text);
        CHECK(runtime_mods_loaded_count() == 1 && ident_notify_err("reserved by mapping legacy_ids"));
        CHECK(strstr(g_notice_text, "owner seed-owner") && strstr(g_notice_text, "key seed-owner/item/scale"));
        CHECK(runtime_mods_conflicts_count(RM_CONFLICT_CONTENT_CLAIM) == 1 &&
              runtime_mods_conflicts_count(RM_CONFLICT_IDENTITY) == 0);
        save_report();
        snprintf(want, sizeof want,
                 "\"entries\":[\n{\"owner\":\"seed-owner\",\"kind\":\"item\",\"id\":28672,\"key\":\"seed-owner/item/scale\","
                 "\"status\":\"disabled\",\"aliases\":[],\"legacy_ids\":[28656],\"content_hash\":\"%s\"}],\n",
                 seed_hash);
        CHECK(strstr(report_json, want) != NULL);
        CHECK(strstr(report_json, "\"conflicts\":[\n{\"class\":\"numeric\",\"kind\":\"item\",\"id\":28656,\"owners\":[\"seed-owner\",\"ident-other\"]}],\n\"unresolved\":[]}") != NULL);
        CHECK(strstr(report_json, "\"kind\":\"content_claim\",\"earlier\":\"seed-owner\",\"owner\":\"ident-other\",\"type\":\"item\",\"id\":28656,\"reserved\":true,\"key\":\"seed-owner/item/scale\"}") != NULL);
        CHECK(ident_read(map, sizeof map) > 0 && !strcmp(map, before));
        stop();
        // F2: primary reservation conflict + auto allocation skips reserved ids (primary/legacy) for another owner.
        ident_reset_notify();
        ident_mod_lua("ident-other",
                      "local c,e=rm.content_claim('item',28672)\n"
                      "local a,ae=rm.content_alloc('item',28672,28680)\n"
                      "rm.notify('ident',(c and 'ok' or 'err')..'|'..tostring(e or 'nil')..'|'..tostring(a)..'|'..tostring(ae or 'nil'))\n");
        start(other, 1);
        printf("identity F2: notice=%s\n", g_notice_text);
        CHECK(runtime_mods_loaded_count() == 1 && !strncmp(g_notice_text, "err|", 4));
        CHECK(strstr(g_notice_text, "reserved by mapping for owner seed-owner") &&
              strstr(g_notice_text, "key seed-owner/item/scale") && strstr(g_notice_text, "|28673|nil"));
        CHECK(runtime_mods_conflicts_count(RM_CONFLICT_CONTENT_CLAIM) == 1);
        save_report();
        snprintf(want, sizeof want,
                 "\"entries\":[\n{\"owner\":\"seed-owner\",\"kind\":\"item\",\"id\":28672,\"key\":\"seed-owner/item/scale\","
                 "\"status\":\"disabled\",\"aliases\":[],\"legacy_ids\":[28656],\"content_hash\":\"%s\"},\n"
                 "{\"owner\":\"ident-other\",\"kind\":\"item\",\"id\":28673,\"key\":null,\"status\":\"unkeyed\"}],\n"
                 "\"conflicts\":[\n{\"class\":\"numeric\",\"kind\":\"item\",\"id\":28672,\"owners\":[\"seed-owner\",\"ident-other\"]}],\n"
                 "\"unresolved\":[]}",
                 seed_hash);
        CHECK(strstr(report_json, want) != NULL);
        CHECK(strstr(report_json, "\"kind\":\"content_claim\",\"earlier\":\"seed-owner\",\"owner\":\"ident-other\",\"type\":\"item\",\"id\":28672,\"reserved\":true,\"key\":\"seed-owner/item/scale\"}") != NULL);
        CHECK(ident_read(map, sizeof map) > 0 && !strcmp(map, before));
        stop();
        // F3: the owner may claim its reserved primary + legacy id explicitly; auto allocation still skips its own
        // reserved id (alloc returns 28673, not 28672); an unkeyed claim on the legacy id is covered by the mapping.
        ident_reset_notify();
        ident_mod_lua("seed-owner",
                      "local c1,e1=rm.content_claim('item',28672)\n"
                      "local c2,e2=rm.content_claim('item',28656)\n"
                      "local a,ae=rm.content_alloc('item',28672,28680)\n"
                      "rm.notify('ident',tostring(c1)..'|'..tostring(e1 or 'nil')..'|'..tostring(c2)..'|'..tostring(e2 or 'nil')..'|'..tostring(a)..'|'..tostring(ae or 'nil'))\n");
        const char *seeds[] = {"seed-owner"};
        start(seeds, 1);
        printf("identity F3: notice=%s\n", g_notice_text);
        CHECK(runtime_mods_loaded_count() == 1 && !strcmp(g_notice_text, "true|nil|true|nil|28673|nil"));
        CHECK(runtime_mods_conflicts_count(RM_CONFLICT_CONTENT_CLAIM) == 0 &&
              runtime_mods_conflicts_count(RM_CONFLICT_IDENTITY) == 0);
        save_report();
        snprintf(want, sizeof want,
                 "\"entries\":[\n{\"owner\":\"seed-owner\",\"kind\":\"item\",\"id\":28672,\"key\":\"seed-owner/item/scale\","
                 "\"status\":\"active\",\"aliases\":[],\"legacy_ids\":[28656],\"content_hash\":\"%s\"},\n"
                 "{\"owner\":\"seed-owner\",\"kind\":\"item\",\"id\":28673,\"key\":null,\"status\":\"unkeyed\"}],\n"
                 "\"conflicts\":[],\n\"unresolved\":[]}",
                 seed_hash);
        CHECK(strstr(report_json, want) != NULL);
        CHECK(strstr(report_json, "\"resources\":{\"effects_owners\":[],\"guest_blocks\":0,\"ldn_sockets\":[],\"claims\":3,") != NULL);
        CHECK(ident_read(map, sizeof map) > 0 && !strcmp(map, before));
        stop();
        // F4: native content claim with id=0 (rm_host_content_claim_auto) skips mapping-reserved ids even for the
        // owner; the mapping entry is untouched (the native metas carry no logical_key).
        ident_clean();
        ident_sha("{}", 2, seed_hash);
        snprintf(entries, sizeof entries,
                 "{\"owner\":\"native-content\",\"kind\":\"trait\",\"key\":\"native-content/trait/seed\",\"id\":256,"
                 "\"legacy_ids\":[],\"aliases\":[],\"status\":\"active\",\"content_hash\":\"%s\"}",
                 seed_hash);
        ident_write_mapping(entries, 1);
        CHECK(ident_read(before, sizeof before) > 0 && json_valid(before) && ident_file_digest_matches(before));
        ident_reset_notify();
        const char *nids[] = {"registry-native-meta", "native-content"};
        start(nids, 2);
        printf("identity F4: loaded=%d failed=%d notices=%d last=%s/%s\n", runtime_mods_loaded_count(),
               runtime_mods_failed_count(), g_notify_count, g_notice_title, g_notice_text);
        CHECK(runtime_mods_loaded_count() == 2 && runtime_mods_failed_count() == 0);
        CHECK(g_notify_count == 2 && !strcmp(g_notice_title, "native-content") && !strcmp(g_notice_text, "ok"));
        {
            const char *owner = NULL;
            CHECK(rm_host_content_meta_get("trait", 256, &owner) == NULL);  // reserved -> auto alloc skipped it
            const char *tj = rm_host_content_meta_get("trait", 257, &owner);
            CHECK(tj && strstr(tj, "native:trait") && owner && !strcmp(owner, "native-content"));
        }
        CHECK(ident_read(map, sizeof map) > 0 && !strcmp(map, before));
        save_report();
        CHECK(strstr(report_json, "{\"owner\":\"native-content\",\"kind\":\"trait\",\"id\":256,\"key\":\"native-content/trait/seed\",\"status\":\"active\",\"aliases\":[],\"legacy_ids\":[],\"content_hash\":\"") != NULL);
        CHECK(strstr(report_json, "{\"owner\":\"native-content\",\"kind\":\"trait\",\"id\":257,\"key\":null,\"status\":\"unkeyed\"}") != NULL);
        {
            // Report entries sort by canonical kind name, then id: custom, item, trait (mapped 256, unkeyed 257),
            // weapon_piece (0x7f70 then 0x7f71).
            const char *pc = strstr(report_json, "\"kind\":\"custom\",\"id\":4294967295");
            const char *pi = strstr(report_json, "\"kind\":\"item\",\"id\":305419896");
            const char *pt1 = strstr(report_json, "\"kind\":\"trait\",\"id\":256,\"key\":\"native-content/trait/seed\"");
            const char *pt2 = strstr(report_json, "\"kind\":\"trait\",\"id\":257,\"key\":null");
            const char *pw1 = strstr(report_json, "\"kind\":\"weapon_piece\",\"id\":32624");
            const char *pw2 = strstr(report_json, "\"kind\":\"weapon_piece\",\"id\":32625");
            CHECK(pc && pi && pt1 && pt2 && pw1 && pw2 && pc < pi && pi < pt1 && pt1 < pt2 && pt2 < pw1 && pw1 < pw2);
        }
        stop();
        ident_clean();
    }

    // ---- G: pre-seeded statuses: reservations for any status, effective disabled/orphan, no boot rewrite ----------
    {
        char entries[4096], h[40], map[8192], before[8192];
        ident_clean();
        ident_sha("{}", 2, h);
        int off = 0;
        off += snprintf(entries + off, sizeof entries - (size_t)off,
                        "{\"owner\":\"ident-owner\",\"kind\":\"item\",\"key\":\"ident-owner/item/scale\",\"id\":28928,"
                        "\"legacy_ids\":[],\"aliases\":[],\"status\":\"active\",\"content_hash\":\"%s\"},", h);
        off += snprintf(entries + off, sizeof entries - (size_t)off,
                        "{\"owner\":\"disabled-mod\",\"kind\":\"item\",\"key\":\"disabled-mod/item/off\",\"id\":28929,"
                        "\"legacy_ids\":[],\"aliases\":[],\"status\":\"active\",\"content_hash\":\"%s\"},", h);
        off += snprintf(entries + off, sizeof entries - (size_t)off,
                        "{\"owner\":\"ghost-mod\",\"kind\":\"item\",\"key\":\"ghost-mod/item/ghost\",\"id\":28930,"
                        "\"legacy_ids\":[],\"aliases\":[],\"status\":\"active\",\"content_hash\":\"%s\"},", h);
        off += snprintf(entries + off, sizeof entries - (size_t)off,
                        "{\"owner\":\"ident-owner\",\"kind\":\"item\",\"key\":\"ident-owner/item/stored-disabled\",\"id\":28931,"
                        "\"legacy_ids\":[],\"aliases\":[],\"status\":\"disabled\",\"content_hash\":\"%s\"},", h);
        off += snprintf(entries + off, sizeof entries - (size_t)off,
                        "{\"owner\":\"ident-owner\",\"kind\":\"item\",\"key\":\"ident-owner/item/stored-orphan\",\"id\":28932,"
                        "\"legacy_ids\":[],\"aliases\":[],\"status\":\"orphan\",\"content_hash\":\"%s\"}", h);
        ident_write_mapping(entries, 4);
        CHECK(ident_read(before, sizeof before) > 0 && json_valid(before) && ident_file_digest_matches(before));
        mod("disabled-mod", "", "return 1");  // installed but disabled in this boot (prepare_selection writes # off)
        ident_reset_notify();
        // ident-owner claims 28928 (active), 28931 (stored disabled) and 28932 (stored orphan): all reserved by itself.
        ident_mod_lua("ident-owner",
                      "assert(rm.content_claim('item',28928))\n"
                      "assert(rm.content_claim('item',28931))\n"
                      "assert(rm.content_claim('item',28932))\n");
        ident_mod_lua("ident-other",
                      "local c,e=rm.content_claim('item',28929)\n"
                      "local a,ae=rm.content_alloc('item',28928,28940)\n"
                      "rm.notify('ident',(c and 'ok' or 'err')..'|'..tostring(e or 'nil')..'|'..tostring(a)..'|'..tostring(ae or 'nil'))\n");
        const char *ids[] = {"ident-owner", "ident-other"};
        start(ids, 2);
        printf("identity G: loaded=%d failed=%d notice=%s\n", runtime_mods_loaded_count(), runtime_mods_failed_count(),
               g_notice_text);
        CHECK(runtime_mods_loaded_count() == 2 && runtime_mods_failed_count() == 0);
        CHECK(!strncmp(g_notice_text, "err|", 4) && strstr(g_notice_text, "reserved by mapping for owner disabled-mod") &&
              strstr(g_notice_text, "key disabled-mod/item/off") && strstr(g_notice_text, "|28933|nil"));
        save_report();
        // Effective status: stored active + owner loaded -> active; stored active + known disabled -> disabled;
        // stored active + unknown/absent owner -> orphan; stored disabled/orphan are kept verbatim.
        CHECK(strstr(report_json, "{\"owner\":\"ident-owner\",\"kind\":\"item\",\"id\":28928,\"key\":\"ident-owner/item/scale\",\"status\":\"active\",\"aliases\":[],\"legacy_ids\":[],\"content_hash\":\"") != NULL);
        CHECK(strstr(report_json, "{\"owner\":\"disabled-mod\",\"kind\":\"item\",\"id\":28929,\"key\":\"disabled-mod/item/off\",\"status\":\"disabled\",\"aliases\":[],\"legacy_ids\":[],\"content_hash\":\"") != NULL);
        CHECK(strstr(report_json, "{\"owner\":\"ghost-mod\",\"kind\":\"item\",\"id\":28930,\"key\":\"ghost-mod/item/ghost\",\"status\":\"orphan\",\"aliases\":[],\"legacy_ids\":[],\"content_hash\":\"") != NULL);
        CHECK(strstr(report_json, "{\"owner\":\"ident-owner\",\"kind\":\"item\",\"id\":28931,\"key\":\"ident-owner/item/stored-disabled\",\"status\":\"disabled\",\"aliases\":[],\"legacy_ids\":[],\"content_hash\":\"") != NULL);
        CHECK(strstr(report_json, "{\"owner\":\"ident-owner\",\"kind\":\"item\",\"id\":28932,\"key\":\"ident-owner/item/stored-orphan\",\"status\":\"orphan\",\"aliases\":[],\"legacy_ids\":[],\"content_hash\":\"") != NULL);
        CHECK(strstr(report_json, ",\n{\"owner\":\"ident-other\",\"kind\":\"item\",\"id\":28933,\"key\":null,\"status\":\"unkeyed\"}],\n\"conflicts\":[\n{\"class\":\"numeric\",\"kind\":\"item\",\"id\":28929,\"owners\":[\"disabled-mod\",\"ident-other\"]}],\n\"unresolved\":[]}") != NULL);
        {
            const char *p1 = strstr(report_json, "\"id\":28928,\"key\":\"ident-owner/item/scale\"");
            const char *p2 = strstr(report_json, "\"id\":28929,\"key\":\"disabled-mod/item/off\"");
            const char *p3 = strstr(report_json, "\"id\":28930,\"key\":\"ghost-mod/item/ghost\"");
            const char *p4 = strstr(report_json, "\"id\":28931,\"key\":\"ident-owner/item/stored-disabled\"");
            const char *p5 = strstr(report_json, "\"id\":28932,\"key\":\"ident-owner/item/stored-orphan\"");
            const char *p6 = strstr(report_json, "\"id\":28933,\"key\":null");
            CHECK(p1 && p2 && p3 && p4 && p5 && p6 && p1 < p2 && p2 < p3 && p3 < p4 && p4 < p5 && p5 < p6);
        }
        CHECK(strstr(report_json, "\"resources\":{\"effects_owners\":[],\"guest_blocks\":0,\"ldn_sockets\":[],\"claims\":4,") != NULL);
        CHECK(ident_read(map, sizeof map) > 0 && !strcmp(map, before));  // report computes effective status; file unchanged
        stop();
        // An orphan (ghost owner) reserved id is rejected for another mod as well.
        ident_reset_notify();
        ident_mod_meta("ident-other", "item", 28930, "{\"logical_key\":\"ghost-try\"}");
        const char *other[] = {"ident-other"};
        start(other, 1);
        CHECK(runtime_mods_loaded_count() == 1 && g_notify_count == 1 && !strcmp(g_notice_title, "ident") &&
              !strncmp(g_notice_text, "claim|", 6));
        CHECK(strstr(g_notice_text, "ghost-mod") && strstr(g_notice_text, "key ghost-mod/item/ghost"));
        CHECK(ident_read(map, sizeof map) > 0 && !strcmp(map, before));
        stop();
        ident_clean();
    }

    // ---- H: logical-key conflicts: same id/different key, same key/different id, legacy-reserved; rollback ---------
    {
        char entries[1400], map[8192], before[8192], seed_hash[40];
        ident_clean();
        ident_sha("{}", 2, seed_hash);
        // H1: (kind,id) already mapped to a different key (same owner) -> identity conflict, mapping/meta unchanged.
        snprintf(entries, sizeof entries,
                 "{\"owner\":\"ident-a\",\"kind\":\"item\",\"key\":\"ident-a/item/old\",\"id\":29184,"
                 "\"legacy_ids\":[],\"aliases\":[],\"status\":\"active\",\"content_hash\":\"%s\"}", seed_hash);
        ident_write_mapping(entries, 2);
        ident_read(before, sizeof before);
        ident_reset_notify();
        ident_mod_meta("ident-a", "item", 29184, "{\"logical_key\":\"new\",\"id\":\"ident-a:new\"}");
        start(a_ids, 1);
        printf("identity H1: notice=%s\n", g_notice_text);
        CHECK(runtime_mods_loaded_count() == 1 && ident_notify_err("identity conflict:"));
        CHECK(strstr(g_notice_text, "ident-a/item/old") && strstr(g_notice_text, "ident-a/item/new"));
        CHECK(runtime_mods_conflicts_count(RM_CONFLICT_IDENTITY) == 1 &&
              runtime_mods_conflicts_count(RM_CONFLICT_CONTENT_CLAIM) == 0);
        { const char *owner = NULL; CHECK(rm_host_content_meta_get("item", 29184, &owner) == NULL); }
        CHECK(ident_read(map, sizeof map) > 0 && !strcmp(map, before));
        save_report();
        CHECK(strstr(report_json, "\"entries\":[\n{\"owner\":\"ident-a\",\"kind\":\"item\",\"id\":29184,\"key\":\"ident-a/item/old\",\"status\":\"active\",\"aliases\":[],\"legacy_ids\":[],\"content_hash\":\"") != NULL);
        CHECK(strstr(report_json, "\"conflicts\":[\n{\"class\":\"identity\",\"kind\":\"item\",\"id\":29184,\"key\":\"ident-a/item/new\",\"owners\":[\"ident-a\"]}],\n\"unresolved\":[]}") != NULL);
        CHECK(strstr(report_json, "\"kind\":\"identity\",\"earlier\":\"ident-a\",\"owner\":\"ident-a\",\"type\":\"item\",\"id\":29184,\"class\":\"identity\",\"key\":\"ident-a/item/new\",\"owners\":[\"ident-a\"]}") != NULL);
        stop();
        // H2: (owner,kind,key) already mapped to a different id -> identity conflict; the uncovered claim shows as unkeyed.
        ident_clean();
        snprintf(entries, sizeof entries,
                 "{\"owner\":\"ident-a\",\"kind\":\"item\",\"key\":\"ident-a/item/scale\",\"id\":29184,"
                 "\"legacy_ids\":[],\"aliases\":[],\"status\":\"active\",\"content_hash\":\"%s\"}", seed_hash);
        ident_write_mapping(entries, 2);
        ident_read(before, sizeof before);
        ident_reset_notify();
        ident_mod_meta("ident-a", "item", 29185, "{\"logical_key\":\"scale\",\"id\":\"ident-a:other\"}");
        start(a_ids, 1);
        printf("identity H2: notice=%s\n", g_notice_text);
        CHECK(runtime_mods_loaded_count() == 1 && ident_notify_err("identity conflict:"));
        CHECK(strstr(g_notice_text, "key ident-a/item/scale is already mapped to item 0x7200") &&
              strstr(g_notice_text, "cannot bind item 0x7201"));
        CHECK(runtime_mods_conflicts_count(RM_CONFLICT_IDENTITY) == 1);
        CHECK(ident_read(map, sizeof map) > 0 && !strcmp(map, before));
        save_report();
        CHECK(strstr(report_json, "\"entries\":[\n{\"owner\":\"ident-a\",\"kind\":\"item\",\"id\":29184,\"key\":\"ident-a/item/scale\",\"status\":\"active\",\"aliases\":[],\"legacy_ids\":[],\"content_hash\":\"") != NULL);
        CHECK(strstr(report_json, ",\n{\"owner\":\"ident-a\",\"kind\":\"item\",\"id\":29185,\"key\":null,\"status\":\"unkeyed\"}],\n\"conflicts\":[\n{\"class\":\"identity\",\"kind\":\"item\",\"id\":29185,\"key\":\"ident-a/item/scale\",\"owners\":[\"ident-a\"]}],\n\"unresolved\":[]}") != NULL);
        stop();
        // H3: id is another entry's legacy id -> identity conflict even for the mapping owner; the claim stays covered.
        ident_clean();
        snprintf(entries, sizeof entries,
                 "{\"owner\":\"ident-a\",\"kind\":\"item\",\"key\":\"ident-a/item/scale\",\"id\":29184,"
                 "\"legacy_ids\":[28656],\"aliases\":[],\"status\":\"active\",\"content_hash\":\"%s\"}", seed_hash);
        ident_write_mapping(entries, 2);
        ident_read(before, sizeof before);
        ident_reset_notify();
        ident_mod_meta("ident-a", "item", 28656, "{\"logical_key\":\"other\",\"id\":\"ident-a:other\"}");
        start(a_ids, 1);
        printf("identity H3: notice=%s\n", g_notice_text);
        CHECK(runtime_mods_loaded_count() == 1 && ident_notify_err("identity conflict:"));
        CHECK(strstr(g_notice_text, "reserved by mapping legacy_ids of key ident-a/item/scale") &&
              strstr(g_notice_text, "0x6ff0"));
        CHECK(runtime_mods_conflicts_count(RM_CONFLICT_IDENTITY) == 1);
        { const char *owner = NULL; CHECK(rm_host_content_meta_get("item", 28656, &owner) == NULL); }
        CHECK(ident_read(map, sizeof map) > 0 && !strcmp(map, before));
        save_report();
        CHECK(strstr(report_json, "\"entries\":[\n{\"owner\":\"ident-a\",\"kind\":\"item\",\"id\":29184,\"key\":\"ident-a/item/scale\",\"status\":\"active\",\"aliases\":[],\"legacy_ids\":[28656],\"content_hash\":\"") != NULL);
        CHECK(strstr(report_json, "\"conflicts\":[\n{\"class\":\"identity\",\"kind\":\"item\",\"id\":28656,\"key\":\"ident-a/item/other\",\"owners\":[\"ident-a\"]}],\n\"unresolved\":[]}") != NULL);
        CHECK(strstr(report_json, "\"kind\":\"identity\",\"earlier\":\"ident-a\",\"owner\":\"ident-a\",\"type\":\"item\",\"id\":28656,\"class\":\"identity\",\"key\":\"ident-a/item/other\",\"owners\":[\"ident-a\"]}") != NULL);
        stop();
        ident_clean();
    }

    // ---- I: unavailable mapping (corrupt/digest mismatch/duplicates): file untouched, unkeyed works, keyed fails --
    {
        char corrupt[] = "{\"schema\":1,\"mapping_version\":1";
        char log[16384], logpath[1200], map[8192];
        ident_clean();
        put(".identity/mapping.json", corrupt);
        ident_reset_notify();
        ident_mod_lua("ident-a",
                      "assert(rm.content_claim('item',29200))\n"
                      "local m1,me1=rm.content_meta('item',29200,'{\"logical_key\":\"scale\"}')\n"
                      "assert(rm.content_claim('item',29201))\n"
                      "local m2,me2=rm.content_meta('item',29201,'{\"id\":\"ident-a:plain\"}')\n"
                      "rm.notify('ident',(m1 and 'ok' or 'err')..'|'..tostring(me1 or 'nil')..'|'..tostring(m2)..'|'..tostring(me2 or 'nil'))\n");
        ident_mod_lua("ident-other", "local c,e=rm.content_claim('item',29200)\nassert(not c and e)\n");
        const char *i1_ids[] = {"ident-a", "ident-other"};
        snprintf(logpath, sizeof logpath, "obj/runtime-mod-test/identity-unavailable.log");
        CHECK(capture_log_begin(logpath));
        start(i1_ids, 2);
        capture_log_end();
        printf("identity I1: notice=%s\n", g_notice_text);
        CHECK(runtime_mods_loaded_count() == 2 && runtime_mods_failed_count() == 0);
        CHECK(g_notify_count == 1 && strstr(g_notice_text, "err|identity: mapping unavailable:") != NULL &&
              strstr(g_notice_text, "|true|nil") != NULL);
        CHECK(read_log_file(logpath, log, sizeof log) > 0 &&
              strstr(log, "[rm] identity: mapping unavailable: invalid JSON at byte") != NULL);
        CHECK(ident_read(map, sizeof map) > 0 && !strcmp(map, corrupt));  // never overwritten on load failure
        const char *owner = NULL;
        CHECK(rm_host_content_meta_get("item", 29200, &owner) == NULL);
        const char *j = rm_host_content_meta_get("item", 29201, &owner);
        CHECK(j && !strcmp(j, "{\"id\":\"ident-a:plain\"}") && owner && !strcmp(owner, "ident-a"));
        CHECK(runtime_mods_conflicts_count(RM_CONFLICT_IDENTITY) == 0 &&
              runtime_mods_conflicts_count(RM_CONFLICT_CONTENT_CLAIM) == 1);
        save_report();
        // Mapping unavailable: entries are unkeyed active claims; numeric content-claim conflicts are still reported.
        CHECK(strstr(report_json, "\"identity\":{\"mapping_version\":0,\"digest\":\"\",\"implemented\":false,\n\"entries\":[\n{\"owner\":\"ident-a\",\"kind\":\"item\",\"id\":29200,\"key\":null,\"status\":\"unkeyed\"},\n{\"owner\":\"ident-a\",\"kind\":\"item\",\"id\":29201,\"key\":null,\"status\":\"unkeyed\"}],\n\"conflicts\":[\n{\"class\":\"numeric\",\"kind\":\"item\",\"id\":29200,\"owners\":[\"ident-a\",\"ident-other\"]}],\n\"unresolved\":[]}") != NULL);
        CHECK(strstr(report_json, "\"kind\":\"content_claim\",\"earlier\":\"ident-a\",\"owner\":\"ident-other\",\"type\":\"item\",\"id\":29200}") != NULL);
        stop();
        ident_clean();
    }
    {
        // Digest mismatch: structurally valid file but wrong digest -> unavailable, file unchanged.
        char entries[1400], bad[1800], before[1800], map[1800], h[40];
        ident_clean();
        ident_sha("{}", 2, h);
        snprintf(entries, sizeof entries,
                 "{\"owner\":\"ident-a\",\"kind\":\"item\",\"key\":\"ident-a/item/scale\",\"id\":29200,"
                 "\"legacy_ids\":[],\"aliases\":[],\"status\":\"active\",\"content_hash\":\"%s\"}", h);
        snprintf(bad, sizeof bad,
                 "{\"schema\":1,\"mapping_version\":1,\"digest\":\"sha256:00000000000000000000000000000000\",\"entries\":[%s]}\n",
                 entries);
        put(".identity/mapping.json", bad);
        ident_read(before, sizeof before);
        CHECK(!strcmp(before, bad));
        ident_reset_notify();
        ident_mod_meta("ident-a", "item", 29200, "{\"logical_key\":\"scale\"}");
        start(a_ids, 1);
        printf("identity I2: notice=%s\n", g_notice_text);
        CHECK(runtime_mods_loaded_count() == 1 && ident_notify_err("mapping unavailable") &&
              strstr(g_notice_text, "digest mismatch"));
        CHECK(ident_read(map, sizeof map) > 0 && !strcmp(map, bad));
        save_report();
        CHECK(strstr(report_json, "\"identity\":{\"mapping_version\":0,\"digest\":\"\",\"implemented\":false,\n\"entries\":[\n{\"owner\":\"ident-a\",\"kind\":\"item\",\"id\":29200,\"key\":null,\"status\":\"unkeyed\"}],\n\"conflicts\":[],\n\"unresolved\":[]}") != NULL);
        stop();
        ident_clean();
    }
    {
        // Duplicate (kind,id) (valid digest over the duplicate entries): validation failure -> unavailable, unchanged.
        char entries[1600], before[1800], map[1800], h[40];
        ident_clean();
        ident_sha("{}", 2, h);
        snprintf(entries, sizeof entries,
                 "{\"owner\":\"ident-a\",\"kind\":\"item\",\"key\":\"ident-a/item/a\",\"id\":29210,"
                 "\"legacy_ids\":[],\"aliases\":[],\"status\":\"active\",\"content_hash\":\"%s\"},"
                 "{\"owner\":\"ident-a\",\"kind\":\"item\",\"key\":\"ident-a/item/b\",\"id\":29210,"
                 "\"legacy_ids\":[],\"aliases\":[],\"status\":\"active\",\"content_hash\":\"%s\"}",
                 h, h);
        ident_write_mapping(entries, 1);
        ident_read(before, sizeof before);
        ident_reset_notify();
        ident_mod_meta("ident-a", "item", 29210, "{\"logical_key\":\"a\"}");
        start(a_ids, 1);
        printf("identity I3: notice=%s\n", g_notice_text);
        CHECK(runtime_mods_loaded_count() == 1 && ident_notify_err("mapping unavailable") &&
              strstr(g_notice_text, "duplicate (kind,id)"));
        CHECK(ident_read(map, sizeof map) > 0 && !strcmp(map, before));
        save_report();
        CHECK(strstr(report_json, "\"implemented\":false") != NULL &&
              strstr(report_json, "\"key\":null,\"status\":\"unkeyed\"") != NULL);
        stop();
        ident_clean();
    }
    {
        // Duplicate full key across two ids: validation failure -> unavailable, file unchanged.
        char entries[1600], before[1800], map[1800], h[40];
        ident_clean();
        ident_sha("{}", 2, h);
        snprintf(entries, sizeof entries,
                 "{\"owner\":\"ident-a\",\"kind\":\"item\",\"key\":\"ident-a/item/a\",\"id\":29210,"
                 "\"legacy_ids\":[],\"aliases\":[],\"status\":\"active\",\"content_hash\":\"%s\"},"
                 "{\"owner\":\"ident-a\",\"kind\":\"item\",\"key\":\"ident-a/item/a\",\"id\":29211,"
                 "\"legacy_ids\":[],\"aliases\":[],\"status\":\"active\",\"content_hash\":\"%s\"}",
                 h, h);
        ident_write_mapping(entries, 1);
        ident_read(before, sizeof before);
        ident_reset_notify();
        ident_mod_meta("ident-a", "item", 29210, "{\"logical_key\":\"a\"}");
        start(a_ids, 1);
        printf("identity I4: notice=%s\n", g_notice_text);
        CHECK(runtime_mods_loaded_count() == 1 && ident_notify_err("mapping unavailable") &&
              strstr(g_notice_text, "duplicate key"));
        CHECK(ident_read(map, sizeof map) > 0 && !strcmp(map, before));
        stop();
        ident_clean();
    }

    // ---- J: mapping save failure rolls back in-memory state/version and preserves the old file ----------------------
    {
        // J1: create path: tmp path is a directory -> save fails, entry/version rolled back, no mapping.json appears.
        char map[8192], h[40], entry[1400];
        ident_clean();
        ident_mkdir(".identity");
        ident_mkdir(".identity/mapping.json.tmp");  // blocks fopen(tmp,"wb")
        const char *meta = "{\"logical_key\":\"retry\",\"id\":\"ident-a:retry\"}";
        ident_sha(meta, strlen(meta), h);
        ident_reset_notify();
        ident_mod_meta("ident-a", "item", 29312, meta);
        start(a_ids, 1);
        printf("identity J1: notice=%s\n", g_notice_text);
        CHECK(runtime_mods_loaded_count() == 1 && runtime_mods_failed_count() == 0);
        CHECK(ident_notify_err("mapping save failed"));
        CHECK(!ident_exists());
        const char *owner = NULL;
        CHECK(rm_host_content_meta_get("item", 29312, &owner) == NULL);  // meta not updated on binding failure
        CHECK(runtime_mods_conflicts_count(RM_CONFLICT_IDENTITY) == 0);
        save_report();
        // The mapping itself is still loaded/available (empty): version 0 + digest of "[]", claim reported unkeyed.
        CHECK(strstr(report_json, "\"identity\":{\"mapping_version\":0,\"digest\":\"" EMPTY_MAP_DIGEST "\",\"implemented\":true,\n\"entries\":[\n{\"owner\":\"ident-a\",\"kind\":\"item\",\"id\":29312,\"key\":null,\"status\":\"unkeyed\"}],\n\"conflicts\":[],\n\"unresolved\":[]}") != NULL);
        stop();
        {
            char p[1400];
            ident_path(p, sizeof p, "mapping.json.tmp");
            test_rmdir_p(p);
        }
        ident_reset_notify();
        start(a_ids, 1);
        CHECK(runtime_mods_loaded_count() == 1 && ident_notify_ok());
        snprintf(entry, sizeof entry,
                 "{\"owner\":\"ident-a\",\"kind\":\"item\",\"key\":\"ident-a/item/retry\",\"id\":29312,"
                 "\"legacy_ids\":[],\"aliases\":[\"ident-a:retry\"],\"status\":\"active\",\"content_hash\":\"%s\"}", h);
        CHECK(ident_read(map, sizeof map) > 0 && strstr(map, "\"mapping_version\":1,") && strstr(map, entry) &&
              ident_file_digest_matches(map) && json_valid(map));
        stop();
        ident_clean();
    }
    {
        // J2: update path: version/hash/aliases rolled back on save failure; old file stays; retry persists version++.
        char entries[1400], before[8192], map[8192], old_hash[40], new_hash[40];
        ident_clean();
        ident_sha("{}", 2, old_hash);
        snprintf(entries, sizeof entries,
                 "{\"owner\":\"ident-a\",\"kind\":\"item\",\"key\":\"ident-a/item/scale\",\"id\":29312,"
                 "\"legacy_ids\":[],\"aliases\":[\"old\"],\"status\":\"active\",\"content_hash\":\"%s\"}", old_hash);
        ident_write_mapping(entries, 5);
        ident_read(before, sizeof before);
        ident_mkdir(".identity/mapping.json.tmp");
        const char *meta = "{\"logical_key\":\"scale\",\"id\":\"ident-a:new\"}";
        ident_sha(meta, strlen(meta), new_hash);
        ident_reset_notify();
        ident_mod_meta("ident-a", "item", 29312, meta);
        start(a_ids, 1);
        printf("identity J2: notice=%s\n", g_notice_text);
        CHECK(runtime_mods_loaded_count() == 1 && ident_notify_err("mapping save failed"));
        CHECK(ident_read(map, sizeof map) > 0 && !strcmp(map, before));
        const char *owner = NULL;
        CHECK(rm_host_content_meta_get("item", 29312, &owner) == NULL);
        save_report();
        CHECK(strstr(report_json, "\"identity\":{\"mapping_version\":5,\"digest\":\"") != NULL);
        CHECK(strstr(report_json, "\"aliases\":[\"old\"]") != NULL && strstr(report_json, old_hash) != NULL &&
              strstr(report_json, new_hash) == NULL);
        stop();
        {
            char p[1400];
            ident_path(p, sizeof p, "mapping.json.tmp");
            test_rmdir_p(p);
        }
        ident_reset_notify();
        start(a_ids, 1);
        CHECK(runtime_mods_loaded_count() == 1 && ident_notify_ok());
        CHECK(ident_read(map, sizeof map) > 0 && strstr(map, "\"mapping_version\":6,") &&
              strstr(map, "\"aliases\":[\"ident-a:new\"]") && strstr(map, new_hash) && ident_file_digest_matches(map) &&
              json_valid(map));
        save_report();
        CHECK(strstr(report_json, "\"mapping_version\":6,") != NULL && strstr(report_json, new_hash) != NULL);
        stop();
        ident_clean();
    }

    // ---- K (W8): F1 identity status, explicit backup, orphan cleanup (preserving active+disabled), and restore ----
    {
        char entries[2400], map[8192], bak[1400], h1[40], h2[40], h3[40];
        ident_clean();
        ident_sha("{\"logical_key\":\"blade\"}", 23, h1);
        ident_sha("{\"logical_key\":\"off\"}", 21, h2);
        ident_sha("{\"logical_key\":\"ghost\"}", 23, h3);
        snprintf(entries, sizeof entries,
                 "{\"owner\":\"ident-a\",\"kind\":\"item\",\"key\":\"ident-a/item/blade\",\"id\":29312,"
                 "\"legacy_ids\":[],\"aliases\":[],\"status\":\"active\",\"content_hash\":\"%s\"},"
                 "{\"owner\":\"ident-b\",\"kind\":\"item\",\"key\":\"ident-b/item/off\",\"id\":29313,"
                 "\"legacy_ids\":[],\"aliases\":[],\"status\":\"active\",\"content_hash\":\"%s\"},"
                 "{\"owner\":\"ghost-mod\",\"kind\":\"item\",\"key\":\"ghost-mod/item/ghost\",\"id\":29314,"
                 "\"legacy_ids\":[],\"aliases\":[],\"status\":\"active\",\"content_hash\":\"%s\"}",
                 h1, h2, h3);
        ident_write_mapping(entries, 10);
        ident_mod_meta("ident-a", "item", 29312, "{\"logical_key\":\"blade\"}");
        ident_mod_meta("ident-b", "item", 29313, "{\"logical_key\":\"off\"}");
        start(a_ids, 1); /* ident-a active, ident-b known-disabled, ghost-mod orphan */

        static Rows b;
        memset(&b, 0, sizeof b);
        rm_ui_rows(RM_UI_PAGE_MANAGE, 0, collect, &b);
        const RmUiRow *st = row_find(&b, "rm.manage.identity.status");
        const RmUiRow *bk = row_find(&b, "rm.manage:identity-backup");
        const RmUiRow *pr = row_find(&b, "rm.manage:identity-prune-orphans");
        CHECK(st && strstr(st->help, "mapping v10;") != NULL &&
              strstr(st->help, "entries=3 (active=1, disabled=1, orphan=1)") != NULL);
        CHECK(bk != NULL && pr != NULL && row_find(&b, "rm.manage:identity-restore-backup") == NULL);

        /* Explicit backup creates mapping.json.bak and surfaces restore action */
        rm_ui_activate("rm.manage:identity-backup");
        ident_path(bak, sizeof bak, "mapping.json.bak");
        {
            FILE *bf = fopen(bak, "rb");
            CHECK(bf != NULL);
            if (bf) fclose(bf);
        }
        memset(&b, 0, sizeof b);
        rm_ui_rows(RM_UI_PAGE_MANAGE, 0, collect, &b);
        CHECK(row_find(&b, "rm.manage:identity-restore-backup") != NULL);

        /* Explicit orphan cleanup removes ONLY ghost-mod (keeps ident-a active & ident-b disabled) and bumps v10 -> v11 */
        rm_ui_activate("rm.manage:identity-prune-orphans");
        CHECK(ident_read(map, sizeof map) > 0 && strstr(map, "\"mapping_version\":11,") != NULL &&
              strstr(map, "ident-a/item/blade") != NULL && strstr(map, "ident-b/item/off") != NULL &&
              strstr(map, "ghost-mod/item/ghost") == NULL && ident_file_digest_matches(map));
        memset(&b, 0, sizeof b);
        rm_ui_rows(RM_UI_PAGE_MANAGE, 0, collect, &b);
        st = row_find(&b, "rm.manage.identity.status");
        CHECK(st && strstr(st->help, "mapping v11;") != NULL &&
              strstr(st->help, "entries=2 (active=1, disabled=1, orphan=0)") != NULL);
        CHECK(row_find(&b, "rm.manage:identity-prune-orphans") == NULL);

        /* Explicit restore brings back v10 with all 3 entries (including ghost-mod) */
        rm_ui_activate("rm.manage:identity-restore-backup");
        CHECK(ident_read(map, sizeof map) > 0 && strstr(map, "\"mapping_version\":10,") != NULL &&
              strstr(map, "ghost-mod/item/ghost") != NULL && ident_file_digest_matches(map));
        memset(&b, 0, sizeof b);
        rm_ui_rows(RM_UI_PAGE_MANAGE, 0, collect, &b);
        st = row_find(&b, "rm.manage.identity.status");
        CHECK(st && strstr(st->help, "mapping v10;") != NULL &&
              strstr(st->help, "entries=3 (active=1, disabled=1, orphan=1)") != NULL);

        /* Corrupt backup is strictly rejected without altering mapping.json */
        {
            FILE *bf = fopen(bak, "wb");
            CHECK(bf != NULL);
            if (bf) { fputs("{\"schema\":1,\"mapping_version\":99,\"digest\":\"sha256:00000000000000000000000000000000\",\"entries\":[]}\n", bf); fclose(bf); }
        }
        rm_ui_activate("rm.manage:identity-restore-backup");
        CHECK(ident_read(map, sizeof map) > 0 && strstr(map, "\"mapping_version\":10,") != NULL &&
              strstr(map, "ghost-mod/item/ghost") != NULL);

        remove(bak);
        stop();
        ident_clean();
    }

    CHECK(!ident_exists() && !ident_dir_exists());  // every keyed scenario cleaned up after itself
}

typedef struct {
    HsReportFake base;
    uint32_t peer_ip;
    uint8_t last_q[RMHS_MAX_FRAME];
    size_t last_q_len;
    int unicast_sent;
} HsGateFake;

static bool hgf_net_up(void *ctx) { return ((HsGateFake *)ctx)->base.net_up; }
static uint32_t hgf_own_ip(void *ctx) { return ((HsGateFake *)ctx)->base.own_ip; }
static uint64_t hgf_now_ms(void *ctx) { return ((HsGateFake *)ctx)->base.now_ms; }
static bool hgf_send_bcast(void *ctx, const uint8_t *data, size_t len) {
    (void)data;
    (void)len;
    ((HsGateFake *)ctx)->base.sent++;
    return true;
}
static bool hgf_send_uni(void *ctx, uint32_t dst_ip, const uint8_t *data, size_t len) {
    HsGateFake *g = (HsGateFake *)ctx;
    if (dst_ip != g->peer_ip || len > sizeof g->last_q) return false;
    memcpy(g->last_q, data, len);
    g->last_q_len = len;
    g->unicast_sent++;
    return true;
}
static void hgf_identity(void *ctx, uint32_t *v, uint8_t d[16], bool *av) {
    runtime_mods_identity_snapshot(v, d, av);
    (void)ctx;
}
static uint8_t hgf_lag(void *ctx) { return ((HsGateFake *)ctx)->base.lag_comp; }
static size_t hgf_providers(void *ctx, RmHsProvider *out, size_t cap) {
    (void)ctx;
    return runtime_mods_handshake_providers(out, cap);
}
static bool hgf_quest_online(void *ctx, uint32_t qid, RmHsOnline *out) {
    (void)ctx;
    return runtime_mods_handshake_quest_online(qid, out);
}
static size_t hgf_participants(void *ctx, uint32_t *out, size_t cap) {
    HsGateFake *g = (HsGateFake *)ctx;
    if (!g->peer_ip || cap == 0) return 0;
    out[0] = g->peer_ip;
    return 1;
}
static const RmHsHostOps HGF_OPS = {hgf_net_up,   hgf_own_ip,    hgf_now_ms,       hgf_send_bcast,
                                    NULL,         hgf_identity,  hgf_lag,          hgf_send_uni,
                                    hgf_providers, hgf_quest_online, hgf_participants};

static void test_handshake_providers_and_gate(void) {
    printf("\n== B4-min slice 2b/2c: runtime_mods_handshake_providers/quest_online + host gate + last_gate report ==\n");
    RmHsProvider prov[16];
    RmHsOnline on;
    CHECK(runtime_mods_handshake_providers(prov, 16) == 0);
    CHECK(!runtime_mods_handshake_quest_online(11401, &on));

    ident_clean();
    const char *ids[] = {"hs-gate-mod"};
    ident_mod_lua(
        "hs-gate-mod",
        "assert(rm.content_claim('map', 300))\n"
        "assert(rm.content_meta('map', 300, '{\"logical_key\":\"arena\","
        "\"online\":{\"guest_id\":78,\"version\":2,"
        "\"provides\":[{\"category\":\"behavior\",\"key\":\"hs-gate-mod/behavior/ai\",\"version\":3}]}}'))\n"
        "assert(rm.content_claim('quest', 9000))\n"
        "assert(rm.content_meta('quest', 9000, '{\"logical_key\":\"trial\","
        "\"online\":{\"guest_id\":11401,\"version\":2,"
        "\"requires\":[{\"category\":\"map\",\"key\":\"hs-gate-mod/map/arena\",\"guest_id\":78,\"version\":2},"
        "{\"category\":\"behavior\",\"key\":\"hs-gate-mod/behavior/ai\",\"version\":3}]}}'))\n");
    start(ids, 1);
    CHECK(runtime_mods_loaded_count() == 1 && runtime_mods_failed_count() == 0);

    size_t n = runtime_mods_handshake_providers(prov, 16);
    CHECK(n == 3);
    int found_map = 0, found_beh = 0, found_q = 0;
    for (size_t i = 0; i < n; i++) {
        if (prov[i].category == RMHS_CAT_MAP && prov[i].catalog_id == 300) {
            CHECK(prov[i].kind == RMHS_KIND_MAP && prov[i].guest_id == 78 && prov[i].version == 2);
            CHECK(!strcmp(prov[i].key, "hs-gate-mod/map/arena") && !strcmp(prov[i].owner, "hs-gate-mod"));
            CHECK(prov[i].status == RMHS_PROVIDER_ACTIVE);
            found_map++;
        } else if (prov[i].category == RMHS_CAT_BEHAVIOR) {
            CHECK(prov[i].kind == RMHS_KIND_NONE && prov[i].version == 3);
            CHECK(!strcmp(prov[i].key, "hs-gate-mod/behavior/ai") && !strcmp(prov[i].owner, "hs-gate-mod"));
            found_beh++;
        } else if (prov[i].category == RMHS_CAT_QUEST && prov[i].catalog_id == 9000) {
            CHECK(prov[i].kind == RMHS_KIND_QUEST && prov[i].guest_id == 11401 && prov[i].version == 2);
            CHECK(!strcmp(prov[i].key, "hs-gate-mod/quest/trial"));
            found_q++;
        }
    }
    CHECK(found_map == 1 && found_beh == 1 && found_q == 1);

    CHECK(runtime_mods_handshake_quest_online(11401, &on));
    CHECK(on.present && on.guest_id == 11401 && on.version == 2 && on.requires_count == 2);
    CHECK(!runtime_mods_handshake_quest_online(99999, &on));

    /* Drive RmHsHost depart gate against a peer that lacks the mod -> BLOCK + last_gate in compatibility.json. */
    HsGateFake g;
    RmHsHost h;
    RmHsHostConfig cfg;
    RmHsHello peer;
    RmHsQuery q;
    RmHsAnswer ans;
    RmHsGateResult res;
    uint8_t frame[RMHS_MAX_FRAME];
    int fn;

    memset(&g, 0, sizeof g);
    g.base.now_ms = 2000;
    g.base.net_up = true;
    g.base.own_ip = 0x0A000001u;
    g.base.lag_comp = RMHS_LAG_ON;
    g.peer_ip = 0x0A000002u;
    memset(&cfg, 0, sizeof cfg);
    cfg.env_value = "1";
    cfg.instance = 0x1010101010101010ULL;
    cfg.abi_actual = RM_HS_HOST_ABI_ACTUAL;
    cfg.abi_min = RM_HS_HOST_ABI_MIN;
    cfg.abi_max = RM_HS_HOST_ABI_MAX;
    cfg.content_fmt = RM_HS_HOST_CONTENT_FMT;
    cfg.wid_ver = RM_HS_HOST_WID_VER;
    cfg.save_ver = RM_HS_HOST_SAVE_VER;
    cfg.icon_bits = RM_HS_HOST_ICON_BITS;
    CHECK(rm_hs_host_init(&h, &HGF_OPS, &g, &cfg) == 0);
    rm_hs_host_tick(&h);

    memset(&peer, 0, sizeof peer);
    peer.instance = 0x2020202020202020ULL;
    peer.ip = g.peer_ip;
    peer.abi_actual = 18;
    peer.abi_min = 13;
    peer.abi_max = 18;
    peer.content_fmt = 1;
    peer.wid_ver = 2;
    peer.save_ver = 3;
    peer.icon_bits = 8;
    peer.lag_comp = RMHS_LAG_ON;
    fn = rm_hs_encode_hello(frame, sizeof frame, &peer);
    CHECK(fn > 0);
    rm_hs_host_receive(&h, peer.ip, frame, (size_t)fn);

    RmHsTaskInfo task;
    RmHsPeerEval pev;
    RmHsProviderSet empty_pset = {NULL, 0};

    memset(&task, 0, sizeof task);
    task.quest_id = 11401;
    CHECK(rm_hs_host_gate_begin(&h, RMHS_MODE_DEPART, &task, 0) == 0);
    CHECK(rm_hs_host_gate_poll(&h, &res) == RMHS_GATE_PENDING);
    CHECK(g.unicast_sent == 1 && g.last_q_len > 0);
    CHECK(rm_hs_decode_query(g.last_q, g.last_q_len, &q) == RMHS_ERR_OK);
    CHECK(q.mode == RMHS_MODE_DEPART && q.dep_count == 3); /* quest + required map + required behavior */

    /* Peer has no providers: evaluate peer self against q -> MISSING, send ANSWER back. */
    CHECK(rm_hs_eval_self(q.deps, q.dep_count, NULL, &peer, &empty_pset, &pev) == RMHS_ERR_OK);
    CHECK(rm_hs_answer_from_eval(&pev, q.request_id, peer.instance, peer.mapping_version, peer.mapping_digest, false,
                                 &ans) == RMHS_ERR_OK);
    fn = rm_hs_encode_answer(frame, sizeof frame, &ans);
    CHECK(fn > 0);
    rm_hs_host_receive(&h, peer.ip, frame, (size_t)fn);

    CHECK(rm_hs_host_gate_poll(&h, &res) == RMHS_GATE_DONE);
    CHECK(res.verdict == RMHS_BLOCK && res.quest_id == 11401 && res.mode == RMHS_MODE_DEPART && res.peer_count == 1 &&
          !res.timed_out && !res.self_blocked);
    CHECK(strstr(res.summary, "BLOCK") != NULL && strstr(res.summary, "hs-gate-mod/map/arena") != NULL);

    rm_hs_host_report_bind(&h, NULL, NULL, NULL);
    save_report();
    CHECK(json_valid(report_json));
    CHECK(strstr(report_json, "\"last_gate\":{\"quest\":11401,\"mode\":\"depart\",\"verdict\":\"BLOCK\","
                              "\"peers\":1,\"timed_out\":false,\"summary\":") != NULL);

    /* W2 F1 handshake status panel: emits status, peer, last_gate, and per-item issue rows while bound. */
    {
        static Rows b;
        memset(&b, 0, sizeof b);
        rm_ui_rows(RM_UI_PAGE_MANAGE, 0, collect, &b);
        const RmUiRow *st = row_find(&b, "rm.manage.handshake.status");
        const RmUiRow *pr = row_find(&b, "rm.manage.handshake.peer.0");
        const RmUiRow *lg = row_find(&b, "rm.manage.handshake.last_gate");
        const RmUiRow *is0 = row_find(&b, "rm.manage.handshake.issue.0");
        const RmUiRow *is1 = row_find(&b, "rm.manage.handshake.issue.1");
        CHECK(st && strstr(st->help, "enabled; peers=1;") != NULL);
        CHECK(pr && strstr(pr->title, "10.0.0.2") != NULL && strstr(pr->title, "ABI v18") != NULL);
        CHECK(lg && strstr(lg->title, "depart quest #11401 -> BLOCK") != NULL &&
              strstr(lg->help, "missing map hs-gate-mod/map/arena") != NULL);
        CHECK(is0 && strstr(is0->title, "10.0.0.2") != NULL && strstr(is0->title, "missing") != NULL);
        CHECK(is1 && strstr(is1->title, "10.0.0.2") != NULL &&
              strstr(is1->title, "hs-gate-mod/map/arena") != NULL);
    }

    rm_hs_host_report_bind(NULL, NULL, NULL, NULL);
    {
        static Rows b;
        memset(&b, 0, sizeof b);
        rm_ui_rows(RM_UI_PAGE_MANAGE, 0, collect, &b);
        CHECK(row_find(&b, "rm.manage.handshake.status") == NULL);
    }
    rm_hs_host_shutdown(&h);
    stop();
    ident_clean();
    // ---- W8: identity.unresolved cross-mod reference resolution (read-only over content_meta.online) ----
    {
        char entries[2048], before[8192], after[8192];
        const char *sh = "sha256:0123456789abcdef0123456789abcdef";
        ident_clean();
        snprintf(entries, sizeof entries,
                 "{\"owner\":\"ident-active\",\"kind\":\"map\",\"key\":\"ident-active/map/ok\",\"id\":29301,"
                 "\"legacy_ids\":[29399],\"aliases\":[\"ident-active/map/ok_alias\"],\"status\":\"active\",\"content_hash\":\"%s\"},"
                 "{\"owner\":\"ident-off\",\"kind\":\"map\",\"key\":\"ident-off/map/off\",\"id\":29302,"
                 "\"legacy_ids\":[],\"aliases\":[],\"status\":\"active\",\"content_hash\":\"%s\"},"
                 "{\"owner\":\"ident-gone\",\"kind\":\"monster\",\"key\":\"ident-gone/monster/ghost\",\"id\":29303,"
                 "\"legacy_ids\":[],\"aliases\":[],\"status\":\"active\",\"content_hash\":\"%s\"}",
                 sh, sh, sh);
        ident_write_mapping(entries, 3);
        ident_read(before, sizeof before);
        // Active provider mod (loaded) and disabled mod (present on disk, not enabled)
        ident_mod_lua("ident-active", "assert(rm.content_claim('map', 29301))\n");
        ident_mod_lua("ident-off", "assert(rm.content_claim('map', 29302))\n");
        // Quest mod declaring a mix of resolved (key, alias, legacy_id, numeric live) and unresolved refs
        ident_mod_lua("ident-q",
                      "assert(rm.content_claim('quest', 29310))\n"
                      "assert(rm.content_meta('quest', 29310, '{"
                      "\"online\":{"
                      "\"requires\":["
                      "{\"category\":\"map\",\"key\":\"ident-active/map/ok\",\"id\":29301},"
                      "{\"category\":\"map\",\"key\":\"ident-active/map/ok_alias\"},"
                      "{\"category\":\"map\",\"id\":29399},"
                      "{\"category\":\"map\",\"key\":\"ident-active/map/ok\",\"id\":29355},"
                      "{\"category\":\"map\",\"key\":\"ident-off/map/off\"},"
                      "{\"category\":\"monster\",\"key\":\"ident-gone/monster/ghost\"},"
                      "{\"category\":\"item\",\"key\":\"nobody/item/missing\"},"
                      "{\"category\":\"monster\",\"id\":29388}"
                      "],"
                      "\"optional\":["
                      "{\"category\":\"item\",\"key\":\"nobody/item/opt_miss\"}"
                      "]}}'))\n");
        const char *u_ids[] = {"ident-active", "ident-q"};
        start(u_ids, 2);
        CHECK(runtime_mods_loaded_count() == 2 && runtime_mods_failed_count() == 0);
        save_report();
        // Mapping file must remain strictly untouched (read-only scan)
        CHECK(ident_read(after, sizeof after) > 0 && !strcmp(before, after));
        // Resolved refs must NOT appear in unresolved
        CHECK(strstr(report_json, "\"key\":\"ident-active/map/ok_alias\"") == NULL);
        CHECK(strstr(report_json, "\"id\":29399") == NULL);
        // Unresolved refs must appear with exact reasons & scope
        CHECK(strstr(report_json, "\"source\":\"ident-q/quest/29310\",\"scope\":\"content_meta.online\",\"severity\":\"required\",\"category\":\"map\",\"key\":\"ident-active/map/ok\",\"id\":29355,\"reason\":\"conflict\"") != NULL);
        CHECK(strstr(report_json, "\"source\":\"ident-q/quest/29310\",\"scope\":\"content_meta.online\",\"severity\":\"required\",\"category\":\"map\",\"key\":\"ident-off/map/off\",\"id\":0,\"reason\":\"disabled\"") != NULL);
        CHECK(strstr(report_json, "\"source\":\"ident-q/quest/29310\",\"scope\":\"content_meta.online\",\"severity\":\"required\",\"category\":\"monster\",\"key\":\"ident-gone/monster/ghost\",\"id\":0,\"reason\":\"orphan\"") != NULL);
        CHECK(strstr(report_json, "\"source\":\"ident-q/quest/29310\",\"scope\":\"content_meta.online\",\"severity\":\"required\",\"category\":\"item\",\"key\":\"nobody/item/missing\",\"id\":0,\"reason\":\"missing\"") != NULL);
        CHECK(strstr(report_json, "\"source\":\"ident-q/quest/29310\",\"scope\":\"content_meta.online\",\"severity\":\"required\",\"category\":\"monster\",\"key\":null,\"id\":29388,\"reason\":\"missing\"") != NULL);
        CHECK(strstr(report_json, "\"source\":\"ident-q/quest/29310\",\"scope\":\"content_meta.online\",\"severity\":\"optional\",\"category\":\"item\",\"key\":\"nobody/item/opt_miss\",\"id\":0,\"reason\":\"missing\"") != NULL);
        stop();
        ident_clean();
    }
    CHECK(!ident_exists() && !ident_dir_exists());
}


// ---- U32: effects owner bridge (host side; fake ops simulate the enabled-build effects module) ----
static int fx_owner_n;
static void *fx_owner_tags[16];
static int fx_state;
static int fx_state_seq;   // non-zero: state_count() returns an incrementing counter (one delta per init attempt)
static int fx_state_calls;
static void *(*fx_bridge_tag)(void);
static int fx_nseen;
static void *fx_seen[8];   // distinct non-NULL tags observed through the bridge while g_native_running is set
static int fx_revoke_calls;
static void *fx_last_revoked;

static int fake_fx_owner_count(void) { return fx_owner_n; }
static int fake_fx_state_count(void) {
    if (fx_bridge_tag) {
        void *tag = fx_bridge_tag();
        if (tag) {
            if (!fx_nseen || fx_seen[fx_nseen - 1] != tag) {
                if (fx_nseen < 8) fx_seen[fx_nseen++] = tag;
            }
        }
    }
    if (fx_state_seq) return fx_state_calls++;
    return fx_state;
}
static int fake_fx_revoke_tag(void *tag) {
    if (!tag) return -1;
    fx_revoke_calls++;
    fx_last_revoked = tag;
    return 1;
}
static int fake_fx_snapshot(void **tags, int max) {
    if (tags && max > 0)
        for (int i = 0; i < fx_owner_n && i < max; i++) tags[i] = fx_owner_tags[i];
    return fx_owner_n;
}
static void fake_fx_set_tag_getter(void *(*getter)(void)) { fx_bridge_tag = getter; }
static const RmEffectsOwnerOpsV1 fake_fx_ops = {
    sizeof(RmEffectsOwnerOpsV1), 1, fake_fx_owner_count, fake_fx_state_count, fake_fx_revoke_tag, fake_fx_snapshot,
    fake_fx_set_tag_getter};

static void test_effects_owner_bridge(void) {
    printf("\n== U32 effects owner bridge: native_registration_count, rollback revoke, report effects_owners ==\n");
    rm_effects_owner_install(&fake_fx_ops);
    fx_owner_n = 0; fx_state = 0; fx_state_seq = 0; fx_state_calls = 0;
    fx_nseen = 0; fx_revoke_calls = 0; fx_last_revoked = NULL;
    // One native mod: report stays [] with no owner; live owners are grouped by module id (unknown tags -> null).
    {
        v18_fixture("v18", "");
        const char *ids[] = {"v18"};
        start(ids, 1);
        printf("fx-owner report: loaded=%d failed=%d tags=%d\n", runtime_mods_loaded_count(),
               runtime_mods_failed_count(), fx_nseen);
        CHECK(runtime_mods_loaded_count() == 1 && runtime_mods_failed_count() == 0);
        CHECK(fx_nseen == 1 && fx_seen[0] != NULL);
        save_report();
        CHECK(strstr(report_json, "\"effects_owners\":[]") != NULL);
        static int unknown_tag;
        fx_owner_n = 2;
        fx_owner_tags[0] = fx_seen[0];
        fx_owner_tags[1] = &unknown_tag;
        save_report();
        CHECK(strstr(report_json, "\"effects_owners\":[{\"owner\":\"v18\",\"count\":1},{\"owner\":null,\"count\":1}]") != NULL);
        fx_owner_n = 3;
        fx_owner_tags[2] = fx_seen[0];
        save_report();
        CHECK(strstr(report_json, "\"effects_owners\":[{\"owner\":\"v18\",\"count\":2},{\"owner\":null,\"count\":1}]") != NULL);
        fx_owner_n = 0;
        // Unload/shutdown revokes the mod's owners (remove_mod_bits) with the same opaque tag.
        fx_revoke_calls = 0; fx_last_revoked = NULL;
        stop();
        CHECK(fx_revoke_calls >= 1 && fx_last_revoked == fx_seen[0]);
    }
    // Two native mods: rows sorted by module id, untagged last.
    {
        char lib[32], ini[96], src[1200], dst[96];
        snprintf(lib, sizeof lib, "v18.%s", v18_ext());
        snprintf(ini, sizeof ini, "kind=native\nnative=%s\n", lib);
        snprintf(src, sizeof src, "%s/v18/%s", g_mods, lib);
        snprintf(dst, sizeof dst, "v18b/%s", lib);
        mod("v18b", ini, "");
        put_file(dst, src);
        v18_fixture("v18", "");
        const char *ids[] = {"v18", "v18b"};
        fx_nseen = 0;
        start(ids, 2);
        printf("fx-owner two mods: loaded=%d failed=%d tags=%d\n", runtime_mods_loaded_count(),
               runtime_mods_failed_count(), fx_nseen);
        CHECK(runtime_mods_loaded_count() == 2 && runtime_mods_failed_count() == 0);
        CHECK(fx_nseen == 2);
        static int unknown_tag2;
        fx_owner_n = 3;
        fx_owner_tags[0] = fx_seen[0];
        fx_owner_tags[1] = fx_seen[1];
        fx_owner_tags[2] = &unknown_tag2;
        save_report();
        CHECK(strstr(report_json,
                     "\"effects_owners\":[{\"owner\":\"v18\",\"count\":1},{\"owner\":\"v18b\",\"count\":1},"
                     "{\"owner\":null,\"count\":1}]") != NULL);
        fx_owner_n = 0;
        fx_revoke_calls = 0;
        stop();
        CHECK(fx_revoke_calls >= 2);
    }
    // An effects owner state acquired during a failed v18 attempt counts as registered host state: no v17 retry.
    {
        fx_state_seq = 1; fx_state_calls = 0; fx_nseen = 0; fx_revoke_calls = 0; fx_last_revoked = NULL;
        char manifest[128];
        snprintf(manifest, sizeof manifest, "kind=native\nnative=abi-17.%s\nnative_abi_min=13\nnative_abi_max=18\n",
                 v18_ext());
        mod("native-test", manifest, "");
        const char *ids[] = {"native-test"};
        start(ids, 1);
        printf("fx-owner fallback: loaded=%d failed=%d err=%s revoke=%d tags=%d\n", runtime_mods_loaded_count(),
               runtime_mods_failed_count(), runtime_mods_last_init_error(), fx_revoke_calls, fx_nseen);
        CHECK(runtime_mods_loaded_count() == 0 && runtime_mods_failed_count() == 1);
        CHECK(strstr(runtime_mods_last_init_error(), "not retrying older ABI") != NULL);
        CHECK(fx_nseen == 1 && fx_revoke_calls >= 1 && fx_last_revoked == fx_seen[0]);
        stop();
        // Without the effects state delta the same fixture falls back to v17 and loads.
        fx_state_seq = 0; fx_state = 0;
        native_entry_case(manifest, "17");
    }
    rm_effects_owner_install(NULL);
}

int main(int argc, char **argv) {
    setvbuf(stdout, NULL, _IONBF, 0);
    snprintf(g_mods, sizeof g_mods, "%s", argc > 1 ? argv[1] : "obj/runtime-mod-test/mods");
    set_env("MHGU_RUNTIME_MODS_DIR", g_mods);
    mkdir("obj", 0755);
    mkdir("obj/runtime-mod-test", 0755);
    mkdir(g_mods, 0755);
    g_modules[0].base = 0x200000u;
    g_modules[0].text_off = 0;
    g_modules[0].text_size = 0x2147000u;
#if defined(__linux__) || defined(_WIN32) || defined(_WIN32)
    void *fake = guest_map((uintptr_t)(GUEST_BASE + 0x10000000ull), 0x1000);
    if (!fake) { perror("map fake guest page"); return 2; }
    memset(fake, 0, 0x1000);
    void *fake_code = guest_map((uintptr_t)(GUEST_BASE + 0x200000ull), 0x180000);
    if (!fake_code) { perror("map fake code page"); return 2; }
    memset(fake_code, 0, 0x180000);
    void *fake_content = guest_map((uintptr_t)(GUEST_BASE + 0x1a80000ull), 0x20000);
    if (!fake_content) { perror("map fake content region"); return 2; }
    memset(fake_content, 0, 0x20000);
    if (!guest_map((uintptr_t)(GUEST_BASE + 0x2320000ull), 0x10000)) { perror("map fake network global"); return 2; }
    void *fake_heap = guest_map((uintptr_t)(GUEST_BASE + 0x12000000ull), 0x20000);
    if (!fake_heap) { perror("map fake heap region"); return 2; }
    memset(fake_heap, 0, 0x20000);
    void *fake_stack = guest_map((uintptr_t)(GUEST_BASE + 0xEFFF0000ull), 0x1000);
    if (!fake_stack) { perror("map fake stack page"); return 2; }
    memset(fake_stack, 0, 0x1000);
    void *fake_got = guest_map((uintptr_t)(GUEST_BASE + 0x460000ull), 0x10000);
    if (!fake_got) { perror("map fake GOT region"); return 2; }
    if (!guest_map((uintptr_t)(GUEST_BASE + 0x14000000ull), 0x10000)) {
        perror("map guest arena"); return 2;
    }
    memset(fake_got, 0, 0x10000);
#endif
    remove("obj/runtime-mod-test/trust-io.txt");
    mkdir("obj/runtime-mod-test/save", 0755);
    mkdir("obj/runtime-mod-test/save/save_0", 0755);

    // trust / legacy permissions / F1 / hooks / events
    mod("trust", "", LUA_TRUST);
    put("trust/helper.lua", "return 42\n");
    mod("trust-perms", "permissions = legacy.unknown, ui.settings\n", LUA_TRUST_LEGACY_PERMS);
    mod("hit-info", "", LUA_HIT_INFO);
    locale("hit-info", "zh", "name = 命中信息\nlabel.show_damage = 显示伤害数字\nhelp.show_damage = 显示每次命中造成的伤害。\n"
                             "label.style = 伤害样式\nhelp.style = 紧凑或完整显示。\nchoice.compact = 紧凑\nchoice.full = 完整\n");
    mod("bonus-round", "", LUA_BONUS);
    mod("short-circuit", "", LUA_SHORT);
    mod("stats-gate", "",
        "local sibling = rm.hook('game.hit', rm.AROUND, -10, function(c) rm.call_next(c) end)\n"
        "local n = 0\n"
        "assert(rm.hook('game.hit', rm.AROUND, 150, function(c)\n"
        "  n = n + 1\n"
        "  if n == 1 then rm.hook_remove(sibling) end\n"
        "  rm.call_skip(c, 41)\n"
        "  if n == 3 then error('before next') end\n"
        "  if n == 2 or n == 4 then rm.call_next(c) rm.call_next(c) end\n"
        "  if n == 4 then error('after next') end\n"
        "end))\n");
    mod("replace-a", "", LUA_REPLACE_A);
    mod("replace-b", "", LUA_REPLACE_B);
    mod("errors", "", LUA_ERRORS);
    mod("events", "", LUA_EVENTS);
    // optional limits (default is unlimited; these opt in explicitly)
    mod("loop", "instruction_limit = 20000\ntimeout_ms = 1000\njit = off\n", "while true do end\n");
    mod("slow", "instruction_limit = 0\ntimeout_ms = 1\njit = off\n", "while true do end\n");
    mod("oom", "memory_max = 512KiB\ninstruction_limit = 2000000\ntimeout_ms = 1000\njit = off\n",
        "local t={}; for i=1,100000 do t[i]=string.rep('x',4096) end\n");
    mod("half-init", "", "local s,se=rm.setting_bool{id='ephemeral',label='Ephemeral'}; if not s then error(se) end\n"
                          "local h,he=rm.hook('game.hit', rm.BEFORE, 0, function(call) rm.call_set_arg(call,3,1) end); if not h then error(he) end\n"
                          "error('abort after register')\n");
    // dependencies
    mod("dep-lib", "version = 2.1.0\n", LUA_DEP_LIB);
    mod("dep-user", "[dependencies]\ndep-lib = >=2.0.0, <3.0.0\n", LUA_DEP_USER);
    mod("dep-old", "[dependencies]\ndep-lib = >=3.0.0\n", LUA_DEP_LOG);
    mod("dep-optional", "[optional_dependencies]\ndep-lib = >=2.0.0\n", LUA_DEP_OPTIONAL);
    mod("dep-optional-bad", "[optional_dependencies]\ndep-lib = >=9.0.0\n", LUA_DEP_OPTIONAL);
    mod("dep-conflict", "[conflicts]\ndep-lib = >=2.0.0\n", LUA_DEP_LOG);
    mod("dep-missing", "[dependencies]\nnot-there = >=1.0.0\n", LUA_DEP_LOG);
    mod("dep-cycle-a", "[dependencies]\ndep-cycle-b = >=1.0.0\n", LUA_DEP_LOG);
    mod("dep-cycle-b", "[dependencies]\ndep-cycle-a = >=1.0.0\n", LUA_DEP_LOG);
    mod("dep-cascade", "[dependencies]\ndep-old = >=1.0.0\n", LUA_DEP_LOG);
    mod("dep-after", "[load_order]\nafter = dep-lib\n", LUA_DEP_LOG);
    mod("dep-before", "[load_order]\nbefore = dep-lib\n", LUA_DEP_LOG);
    // dependency tiers + [mod] provides aliases + advisory/cycle diagnostics (task-59)
    mod("core", "version = 1.0.0\n", LUA_DEP_LOG);
    mod("alias-prov-a", "version = 2.1.0\nprovides = core, corelib\n", LUA_DEP_LOG);
    mod("alias-prov-b", "version = 2.1.5\nprovides = core\n", LUA_DEP_LOG);
    mod("alias-prov-old", "version = 1.0.0\nprovides = core\n", LUA_DEP_LOG);
    mod("alias-prov-dep", "provides = core\n[dependencies]\nalias-req = >=1.0.0\n", LUA_DEP_LOG);
    mod("alias-prov-fail", "provides = faillib\n", "error('alias provider boom')\n");
    mod("alias-req", "[dependencies]\ncore = >=2.0.0\n", LUA_DEP_LOG);
    mod("alias-req2", "[dependencies]\ncorelib = >=2.0.0\n", LUA_DEP_LOG);
    mod("alias-req-old", "[dependencies]\ncore = >=3.0.0\n", LUA_DEP_LOG);
    mod("alias-req-fail", "[dependencies]\nfaillib = >=1.0.0\n", LUA_DEP_LOG);
    mod("alias-req-ghost", "[dependencies]\nghostlib = >=1.0.0\n", LUA_DEP_LOG);
    mod("alias-opt", "[optional_dependencies]\ncore = >=2.0.0\n", LUA_DEP_LOG);
    mod("alias-conflict", "[conflicts]\ncore = >=2.0.0\n", LUA_DEP_LOG);
    mod("alias-soft", "[soft_conflicts]\ncore = >=2.0.0\n", LUA_DEP_LOG);
    mod("alias-rec", "[recommends]\ncorelib = >=2.0.0\n", LUA_DEP_LOG);
    mod("alias-after", "[load_order]\nafter = core\n", LUA_DEP_LOG);
    mod("alias-before", "[load_order]\nbefore = core\n", LUA_DEP_LOG);
    mod("alias-cycle-a", "provides = cyc-a\n[load_order]\nafter = cyc-b\n", LUA_DEP_LOG);
    mod("alias-cycle-b", "provides = cyc-b\n[load_order]\nafter = cyc-a\n", LUA_DEP_LOG);
    mod("before-cycle-a", "[load_order]\nbefore = before-cycle-b, before-tail\n", LUA_DEP_LOG);
    mod("before-cycle-b", "[load_order]\nbefore = before-cycle-a\n", LUA_DEP_LOG);
    mod("before-tail", "", LUA_DEP_LOG);
    mod("opt-cycle-a", "[optional_dependencies]\nopt-cycle-b = *\n", LUA_DEP_LOG);
    mod("opt-cycle-b", "[optional_dependencies]\nopt-cycle-a = *\n", LUA_DEP_LOG);
    mod("cyc-tail", "[load_order]\nafter = dep-cycle-a\n", LUA_DEP_LOG);
    mod("rec-missing", "[recommends]\nnot-installed = >=1.0.0\n", LUA_DEP_LOG);
    mod("rec-disabled", "[recommends]\ndep-lib = >=2.0.0\n", LUA_DEP_LOG);
    mod("rec-mismatch", "[recommends]\ndep-lib = >=9.0.0\n", LUA_DEP_LOG);
    mod("rec-ok", "[recommends]\ndep-lib = >=2.0.0\n", LUA_DEP_LOG);
    mod("sug-missing", "[suggests]\nnot-installed = *\n", LUA_DEP_LOG);
    mod("sug-mismatch", "[suggests]\ndep-lib = >=9.0.0\n", LUA_DEP_LOG);
    mod("sug-ok", "[suggests]\ndep-lib = >=2.0.0\n", LUA_DEP_LOG);
    mod("soft-conflict", "[soft_conflicts]\ndep-lib = >=2.0.0\n", LUA_DEP_LOG);
    mod("soft-other", "version = 1.0.0\n", LUA_DEP_LOG);
    mod("advisory-multi", "[recommends]\nnot-installed = *\n[suggests]\ndep-lib = >=9.0.0\n[soft_conflicts]\nsoft-other = >=1.0.0\n",
        LUA_DEP_LOG);
    // malformed tier/provides manifests (selected only by the tier test; disabled elsewhere)
    mod("bad-provides-name", "provides = bad/alias\n", LUA_DEP_LOG);
    mod("bad-provides-dup", "provides = dup, dup\n", LUA_DEP_LOG);
    mod("bad-provides-own", "provides = bad-provides-own\n", LUA_DEP_LOG);
    mod("bad-provides-empty", "provides =\n", LUA_DEP_LOG);
    mod("bad-cross-dup", "[dependencies]\ndep-lib = *\n[recommends]\ndep-lib = *\n", LUA_DEP_LOG);
    mod("bad-order-key", "[load_order]\nsideways = dep-lib\n", LUA_DEP_LOG);
    mod("bad-rec-range", "[recommends]\ndep-lib = >=oops\n", LUA_DEP_LOG);
    mod("bad-rec-id", "[recommends]\nbad/id = *\n", LUA_DEP_LOG);
    mod("meta-panel", "author = Alice\ndescription = Panel demo mod\nhomepage = https://example.invalid/meta\nlicense = MIT\n",
        "rm.setting_bool{ id='flag', label='Flag', default=true }\n"
        "rm.setting_choice{ id='mode', label='Mode', choices={'A','B'}, default='B' }\n"
        "rm.log('info', 'meta-panel loaded')\n");
    mod("types", "", LUA_TYPES);
    mod("addr-hook", "", LUA_ADDR_HOOK);
    mod("net-action", "", LUA_NET_ACTION);
    mod("memtest", "", LUA_MEMTEST);
    mod("guest-call", "", LUA_GUEST_CALL);
    mod("insn-test", "", LUA_INSN);
    mod("insn-rem", "", LUA_INSN_REM);
    mod("insn-skip", "", LUA_INSN_SKIP);
    mod("insn-after", "", LUA_INSN_AFTER);
    mod("ui-test", "", LUA_UI);
    mod("p4-ui", "", LUA_P4_UI);
    mod("content-test", "", LUA_CONTENT);
    mod("fp-test", "", LUA_FP);
    mod("hit-settle-test", "", LUA_HIT_SETTLE);
    mod("shared-test", "", LUA_SHARED);
    mod("icon-rect-test", "", LUA_ICON_RECT);
    mod("icon-record-test", "", LUA_ICON_RECORD);
    mod("snapshot-test", "", LUA_SNAPSHOT);
    mod("hit-attr-test", "", LUA_HIT_ATTR);
    mod("hit-apply-test", "", LUA_HIT_APPLY);
    mod("content-name-test", "", LUA_CONTENT_NAME);
    mod("model-point-test", "", LUA_MODEL_POINT);
    mod("nvn-draw-test", "", LUA_NVN_DRAW);
    mod("content-stats-test", "", LUA_CONTENT_STATS);
    mod("content-slot-test", "", LUA_CONTENT_SLOT);
    mod("registry-test", "", LUA_MHGU_REGISTRY);
    mod("registry-type", "", LUA_MHGU_WEAPON_TYPE);
    mod("ui-font-test", "", LUA_UI_FONT);
    mod("net-ldn-test", "", LUA_NET_LDN);
    mod("quest-party", "",
        "rm.event('host.frame', function()\n"
        "  local p, err = rm.quest_party()\n"
        "  assert(not err)\n"
        "  if not p then rm.notify('party', 'offline') return end\n"
        "  assert(p.local_seat == 2 and p.connected_mask == 15 and p.ready_mask == 15 and p.quest_id == 12345)\n"
        "  assert(#p.members == 4 and p.members[3].member_id == 102 and p.members[3].weapon == 12)\n"
        "  assert(p.members[1].area == 4 and p.members[3].actor ~= 0 and not p.members[4].alive)\n"
        "  rm.notify('party', 'ok')\n"
        "end)\n");
    mod("proxy-api-test", "", LUA_PROXY_API);
    mod("call-point-test", "", LUA_CALL_POINT);
    mod("guest-raw-test", "", LUA_GUEST_RAW);
    mod("frame-test", "", LUA_FRAME_HOOK);
    mod("shader-script-test", "", LUA_SHADER_SCRIPT);
    mod("registry-bad", "", LUA_MHGU_BAD);
    mod("registry-id-a", "", LUA_REG_ID_A);
    mod("registry-id-b", "", LUA_REG_ID_B);
    mod("registry-auto-a", "", LUA_REG_AUTO_A);
    mod("registry-auto-b", "", LUA_REG_AUTO_B);
    mod("registry-range", "", LUA_REG_RANGE);
    mod("registry-audio-bad", "", LUA_REG_AUDIO_BAD);
    mod("registry-onhit", "", LUA_REG_ON_HIT);
    mod("registry-meta-reader", "", LUA_REG_META_READER);
    mod("registry-ondmg", "", LUA_REG_ON_DAMAGE);
    mod("forge-bridge", "", "");
    mod("forge-rows", "", "");
    mod("forge-rollback", "", "assert(rm.forge_content('{}')); error('rollback')");
    mod("forge-invalid", "", "assert(not rm.forge_content('x\\0y')); assert(not rm.forge_content(string.rep('x',1048577))); assert(not rm.forge_content(''))");
    put_file("forge-bridge/main.lua", "sdk/runtime-mod/examples/forge-bridge/main.lua");
    put_file("forge-rows/main.lua", "tests/forge_rows.lua");
    const char *bridge_mods[] = {"forge-bridge", "forge-rows"};
    const char *bridge_libs[] = {"registry", "content", "mhgu"};
    for (int i = 0; i < 2; i++) for (int j = 0; j < 3; j++) {
        char dest[128], src[128];
        snprintf(dest, sizeof dest, "%s/lib/%s.lua", bridge_mods[i], bridge_libs[j]);
        snprintf(src, sizeof src, "sdk/runtime-mod/lib/%s.lua", bridge_libs[j]);
        put_file(dest, src);
    }
    mod("registry-arts", "", LUA_REG_ARTS);
    mod("registry-artlist", "", LUA_REG_ARTS_LIST);
    mod("registry-artzero", "", LUA_REG_ARTS_ZERO);
    mod("registry-command", "", LUA_REG_COMMANDS);
    mod("registry-extras", "", LUA_REG_EXTRAS);
    mod("registry-extras-dup", "", LUA_REG_EXTRAS_DUP);
    mod("registry-extras-reader", "", LUA_REG_EXTRAS_READER);
    mod("registry-extras-bad", "", LUA_REG_EXTRAS_BAD);
    mod("registry-trade", "", LUA_REG_TRADE);
    mod("registry-trade-bad", "", LUA_REG_TRADE_BAD);
    mod("registry-trade-reader", "", LUA_REG_TRADE_READER);
    mod("registry-recipe-bad", "", LUA_REG_RECIPE_BAD);
    mod("registry-switch", "", LUA_REG_SWITCH);
    mod("registry-native-meta", "", LUA_REG_NATIVE_META);
    mod("wasm-weapon", "kind = wasm\nwasm = mod.wasm\n", "");
    mod("wasm-p4", "kind = wasm\nwasm = mod.wasm\n", "");  // created here so it loads even when the AOT test is skipped
    mod("wasm-raw", "kind = wasm\nwasm = mod.wasm\n", "");
    mod("net-test", "", LUA_NET);
    mod("input-test", "", LUA_INPUT);
    mod("keybind-test", "", LUA_KEYBIND);
    mod("hud-test", "", LUA_HUD);
    mod("page-test", "", LUA_PAGE);
    mod("romfs-test", "", LUA_ROMFS);
    mod("save-test", "", LUA_SAVE);
    mod("data-test", "", LUA_DATA);
    mod("save-tx-test", "", LUA_SAVE_TX);
    mod("save-tx-recover", "", LUA_SAVE_RECOVER);
    put_file("content-test/lib/content.lua", "sdk/runtime-mod/lib/content.lua");
    put_file("icon-record-test/lib/content.lua", "sdk/runtime-mod/lib/content.lua");
    put_file("content-name-test/lib/content.lua", "sdk/runtime-mod/lib/content.lua");
    put_file("model-point-test/lib/model.lua", "sdk/runtime-mod/lib/model.lua");
    put_file("content-stats-test/lib/content.lua", "sdk/runtime-mod/lib/content.lua");
    put_file("content-slot-test/lib/content.lua", "sdk/runtime-mod/lib/content.lua");
    put_file("registry-test/lib/content.lua", "sdk/runtime-mod/lib/content.lua");
    put_file("registry-test/lib/registry.lua", "sdk/runtime-mod/lib/registry.lua");
    put_file("registry-test/lib/mhgu.lua", "sdk/runtime-mod/lib/mhgu.lua");
    put_file("registry-type/lib/content.lua", "sdk/runtime-mod/lib/content.lua");
    put_file("registry-type/lib/registry.lua", "sdk/runtime-mod/lib/registry.lua");
    put_file("registry-type/lib/mhgu.lua", "sdk/runtime-mod/lib/mhgu.lua");
    put_file("registry-bad/lib/content.lua", "sdk/runtime-mod/lib/content.lua");
    put_file("registry-bad/lib/registry.lua", "sdk/runtime-mod/lib/registry.lua");
    put_file("registry-bad/lib/mhgu.lua", "sdk/runtime-mod/lib/mhgu.lua");
    put_file("registry-id-a/lib/content.lua", "sdk/runtime-mod/lib/content.lua");
    put_file("registry-id-a/lib/registry.lua", "sdk/runtime-mod/lib/registry.lua");
    put_file("registry-id-a/lib/mhgu.lua", "sdk/runtime-mod/lib/mhgu.lua");
    put_file("registry-id-b/lib/content.lua", "sdk/runtime-mod/lib/content.lua");
    put_file("registry-id-b/lib/registry.lua", "sdk/runtime-mod/lib/registry.lua");
    put_file("registry-id-b/lib/mhgu.lua", "sdk/runtime-mod/lib/mhgu.lua");
    put_file("registry-auto-a/lib/content.lua", "sdk/runtime-mod/lib/content.lua");
    put_file("registry-auto-a/lib/registry.lua", "sdk/runtime-mod/lib/registry.lua");
    put_file("registry-auto-a/lib/mhgu.lua", "sdk/runtime-mod/lib/mhgu.lua");
    put_file("registry-auto-b/lib/content.lua", "sdk/runtime-mod/lib/content.lua");
    put_file("registry-auto-b/lib/registry.lua", "sdk/runtime-mod/lib/registry.lua");
    put_file("registry-auto-b/lib/mhgu.lua", "sdk/runtime-mod/lib/mhgu.lua");
    put_file("registry-range/lib/content.lua", "sdk/runtime-mod/lib/content.lua");
    put_file("registry-range/lib/registry.lua", "sdk/runtime-mod/lib/registry.lua");
    put_file("registry-range/lib/mhgu.lua", "sdk/runtime-mod/lib/mhgu.lua");
    put_file("registry-audio-bad/lib/content.lua", "sdk/runtime-mod/lib/content.lua");
    put_file("registry-audio-bad/lib/registry.lua", "sdk/runtime-mod/lib/registry.lua");
    put_file("registry-audio-bad/lib/mhgu.lua", "sdk/runtime-mod/lib/mhgu.lua");
    put_file("registry-onhit/lib/content.lua", "sdk/runtime-mod/lib/content.lua");
    put_file("registry-onhit/lib/registry.lua", "sdk/runtime-mod/lib/registry.lua");
    put_file("registry-onhit/lib/mhgu.lua", "sdk/runtime-mod/lib/mhgu.lua");
    put_file("registry-meta-reader/lib/content.lua", "sdk/runtime-mod/lib/content.lua");
    put_file("registry-meta-reader/lib/registry.lua", "sdk/runtime-mod/lib/registry.lua");
    put_file("registry-meta-reader/lib/mhgu.lua", "sdk/runtime-mod/lib/mhgu.lua");
    put_file("registry-ondmg/lib/content.lua", "sdk/runtime-mod/lib/content.lua");
    put_file("registry-ondmg/lib/registry.lua", "sdk/runtime-mod/lib/registry.lua");
    put_file("registry-ondmg/lib/mhgu.lua", "sdk/runtime-mod/lib/mhgu.lua");
    put_file("registry-arts/lib/content.lua", "sdk/runtime-mod/lib/content.lua");
    put_file("registry-arts/lib/registry.lua", "sdk/runtime-mod/lib/registry.lua");
    put_file("registry-arts/lib/mhgu.lua", "sdk/runtime-mod/lib/mhgu.lua");
    put_file("registry-artlist/lib/content.lua", "sdk/runtime-mod/lib/content.lua");
    put_file("registry-artlist/lib/registry.lua", "sdk/runtime-mod/lib/registry.lua");
    put_file("registry-artlist/lib/mhgu.lua", "sdk/runtime-mod/lib/mhgu.lua");
    put_file("registry-artzero/lib/content.lua", "sdk/runtime-mod/lib/content.lua");
    put_file("registry-artzero/lib/registry.lua", "sdk/runtime-mod/lib/registry.lua");
    put_file("registry-artzero/lib/mhgu.lua", "sdk/runtime-mod/lib/mhgu.lua");
    put_file("registry-command/lib/content.lua", "sdk/runtime-mod/lib/content.lua");
    put_file("registry-command/lib/registry.lua", "sdk/runtime-mod/lib/registry.lua");
    put_file("registry-command/lib/mhgu.lua", "sdk/runtime-mod/lib/mhgu.lua");
    put_file("registry-extras/lib/content.lua", "sdk/runtime-mod/lib/content.lua");
    put_file("registry-extras/lib/registry.lua", "sdk/runtime-mod/lib/registry.lua");
    put_file("registry-extras/lib/mhgu.lua", "sdk/runtime-mod/lib/mhgu.lua");
    put_file("registry-extras-dup/lib/content.lua", "sdk/runtime-mod/lib/content.lua");
    put_file("registry-extras-dup/lib/registry.lua", "sdk/runtime-mod/lib/registry.lua");
    put_file("registry-extras-dup/lib/mhgu.lua", "sdk/runtime-mod/lib/mhgu.lua");
    put_file("registry-extras-reader/lib/content.lua", "sdk/runtime-mod/lib/content.lua");
    put_file("registry-extras-reader/lib/registry.lua", "sdk/runtime-mod/lib/registry.lua");
    put_file("registry-extras-reader/lib/mhgu.lua", "sdk/runtime-mod/lib/mhgu.lua");
    put_file("registry-extras-bad/lib/content.lua", "sdk/runtime-mod/lib/content.lua");
    put_file("registry-extras-bad/lib/registry.lua", "sdk/runtime-mod/lib/registry.lua");
    put_file("registry-extras-bad/lib/mhgu.lua", "sdk/runtime-mod/lib/mhgu.lua");
    put_file("registry-trade/lib/content.lua", "sdk/runtime-mod/lib/content.lua");
    put_file("registry-trade/lib/registry.lua", "sdk/runtime-mod/lib/registry.lua");
    put_file("registry-trade/lib/mhgu.lua", "sdk/runtime-mod/lib/mhgu.lua");
    put_file("registry-trade-bad/lib/content.lua", "sdk/runtime-mod/lib/content.lua");
    put_file("registry-trade-bad/lib/registry.lua", "sdk/runtime-mod/lib/registry.lua");
    put_file("registry-trade-bad/lib/mhgu.lua", "sdk/runtime-mod/lib/mhgu.lua");
    put_file("registry-trade-reader/lib/content.lua", "sdk/runtime-mod/lib/content.lua");
    put_file("registry-trade-reader/lib/registry.lua", "sdk/runtime-mod/lib/registry.lua");
    put_file("registry-trade-reader/lib/mhgu.lua", "sdk/runtime-mod/lib/mhgu.lua");
    put_file("registry-recipe-bad/lib/content.lua", "sdk/runtime-mod/lib/content.lua");
    put_file("registry-recipe-bad/lib/registry.lua", "sdk/runtime-mod/lib/registry.lua");
    put_file("registry-recipe-bad/lib/mhgu.lua", "sdk/runtime-mod/lib/mhgu.lua");
    put_file("registry-switch/lib/content.lua", "sdk/runtime-mod/lib/content.lua");
    put_file("registry-switch/lib/registry.lua", "sdk/runtime-mod/lib/registry.lua");
    put_file("registry-switch/lib/mhgu.lua", "sdk/runtime-mod/lib/mhgu.lua");
    put_file("registry-native-meta/lib/content.lua", "sdk/runtime-mod/lib/content.lua");
    put_file("registry-native-meta/lib/registry.lua", "sdk/runtime-mod/lib/registry.lua");
    put_file("registry-native-meta/lib/mhgu.lua", "sdk/runtime-mod/lib/mhgu.lua");
    put_file("registry-native-free/lib/content.lua", "sdk/runtime-mod/lib/content.lua");
    put_file("registry-native-free/lib/registry.lua", "sdk/runtime-mod/lib/registry.lua");
    put_file("registry-native-free/lib/mhgu.lua", "sdk/runtime-mod/lib/mhgu.lua");
    put_file("registry-instances/lib/content.lua", "sdk/runtime-mod/lib/content.lua");
    put_file("registry-instances/lib/registry.lua", "sdk/runtime-mod/lib/registry.lua");
    put_file("registry-instances/lib/mhgu.lua", "sdk/runtime-mod/lib/mhgu.lua");
    put_file("registry-inst-free/lib/content.lua", "sdk/runtime-mod/lib/content.lua");
    put_file("registry-inst-free/lib/registry.lua", "sdk/runtime-mod/lib/registry.lua");
    put_file("registry-inst-free/lib/mhgu.lua", "sdk/runtime-mod/lib/mhgu.lua");
    put_file("registry-instance-reader/lib/content.lua", "sdk/runtime-mod/lib/content.lua");
    put_file("registry-instance-reader/lib/registry.lua", "sdk/runtime-mod/lib/registry.lua");
    put_file("registry-instance-reader/lib/mhgu.lua", "sdk/runtime-mod/lib/mhgu.lua");
    put_bytes("p4-ui/data/hello.txt", (const unsigned char *)"hello-asset", 11);
    put_bytes("p4-ui/icon.png", PNG_1X1_RED, (int)sizeof PNG_1X1_RED);
    mod("guest-alloc", "", LUA_GUEST_ALLOC);
    mod("merge-a", "", LUA_MERGE_A); mod("merge-b", "", LUA_MERGE_B);
    mod("same-a", "", LUA_SAME_A); mod("same-b", "", LUA_SAME_B);
    mod("over-a", "", LUA_OVER_A); mod("over-b", "", LUA_OVER_B);
    mod("res-a", "", LUA_RES_A); mod("res-b", "", LUA_RES_B);
    mod("resover-a", "", LUA_RES_OVER_A); mod("resover-b", "", LUA_RES_OVER_B);
    mod("limits", "", LUA_LIMITS);
    mod("patch-a", "", LUA_PATCH_A);
    mod("patch-b", "", LUA_PATCH_B);
    mod("patch-same", "", LUA_PATCH_SAME);
    mod("patch-conflict", "", LUA_PATCH_CONFLICT);
    mod("patch-merge-a", "", LUA_PATCH_MERGE_A);
    mod("patch-merge-b", "", LUA_PATCH_MERGE_B);
    mod("patch-overlap", "", LUA_PATCH_OVERLAP);
    mod("patch-code", "", LUA_PATCH_CODE);

    test_android_drop_in();
    test_drop_in_and_stale();
    test_chinese_mod_names();
    test_trust_full_lua();
    test_f1_events();
    test_scene_filter_settings();
    test_style_routing();
    test_hook_chain();
    test_hook_write_merge();
    test_hook_write_groups();
    test_guest_alloc_exec();
    test_guest_arena_stats();
    test_short_replace_errors();
    test_compat_report();
    test_hook_stats();
    test_init_failures();
    test_dependencies();
    test_dependency_tiers();
    test_mod_panel();
    test_native_views();
    test_v18_capabilities_env();
    test_v18_lifecycle_native();
    test_v18_lifecycle_lua();
    test_v18_readiness_content_lua();
    test_v18_rollback();
    test_v18_manifest_capabilities();
    test_compat_report_schema2();
    test_compat_report_handshake();
    test_effects_owner_bridge();
    test_native_scene();
    test_native_origin();
    test_native();
    test_setting_types();
    test_setting_groups();
    test_addr_hooks();
    test_guest_call();
    test_fp_call();
    test_empty_rm_originals();
    test_hit_settle();
    test_hit_impact();
    test_scene_camera();
    test_hit_context_backends();
    test_hit_attribution();
    test_hit_apply_edges();
    test_interleaved_hit_index();
    test_content_name_override();
    test_content_weapon_stats();
    test_mhgu_registry();
    test_mhgu_weapon_type();
    test_ui_font_api();
    test_render_api();
    test_net_ldn_api();
    if (wasm_tests_enabled()) test_wasm_net_ldn();
    test_proxy_api();
    test_call_point_api();
    test_guest_call_raw();
    test_hook_frame_ext();
    test_startup_aspect();
    test_touch_button_api();
    test_shader_script_api();
    test_mhgu_content_ids();
    test_mhgu_range_limits();
    test_u28a_catalog_content32();
    test_mhgu_audio_pack();
    test_mhgu_on_hit();
    test_mhgu_content_meta();
    test_mhgu_on_damage_settle();
    test_content_batch();
    test_content_batches_dynamic();
    test_style_modules();
#ifdef RM_USE_WAMR
    CHECK(rm_wasm_available());
#else
    CHECK(!rm_wasm_available());
#endif
    test_controllers();
    test_monster_dispatch();
    if (wasm_tests_enabled())
        test_script_monsters();
    test_mhgu_art_capacity();
    test_mhgu_arts_list();
    test_mhgu_commands();
    test_mhgu_weapon_switch();
    test_mhgu_metadata_content_ids();
    test_mhgu_trade_catalog();
    test_native_content_query();
    test_instance_registry();
    test_model_points();
    test_nvn_draw_api();
    test_icon_hook();
    test_content_icon_record();
    test_shared_api();
    test_snapshot_helper();
    test_insn_hooks();
    test_ui_panel();
    test_limits();
#if defined(__linux__) || defined(_WIN32)
    test_memory_patches();
    test_quest_party();
    test_lua_effects();
    if (wasm_tests_enabled()) {
        test_wasm();
        test_wasm_aot();
    test_wasm_p4();
    test_wasm_raw();
    test_wasm_v18();
#ifdef RM_USE_WAMR
    test_wasm_playback();
#endif
    {
        printf("\n== P4 C content library (WASM): register/lookup/clone/patch/equip/unequip ==\n");
        setup_fake_player();
        const char *ids[] = {"wasm-weapon"};
        start(ids, 1);
        printf("wasm-weapon: loaded=%d failed=%d err=%s\n", runtime_mods_loaded_count(), runtime_mods_failed_count(), runtime_mods_last_init_error());
        CHECK(runtime_mods_loaded_count() == 1 && runtime_mods_failed_count() == 0);
        uint32_t r = hit_call(5, 3, 2);
        printf("wasm-weapon hit1 (direct): result=0x%x piece=%u look=%u errors=%d\n", r, LD16(0x12003018 + 6), LD16(0x12003018 + 8),
               runtime_mods_error_count("wasm-weapon"));
        CHECK((r & 0x0FFFFFFFu) == 0x0ABBCCDDu && (r & 0x10000000u));
        CHECK(LD16(0x12003018 + 6) == 0x7F01u);
        CHECK(LD16(0x12003018 + 8) == 3u);
        uint32_t r2 = hit_call(5, 3, 2);
        printf("wasm-weapon hit2 (slot): result=0x%x errors=%d\n", r2, runtime_mods_error_count("wasm-weapon"));
        CHECK(r2 == 0xCAFEBABEu);
        CHECK(runtime_mods_error_count("wasm-weapon") == 0);
        stop();
        printf("wasm-weapon after unload: piece=%u look=%u (expected 1/1)\n", LD16(0x12003018 + 6), LD16(0x12003018 + 8));
        CHECK(LD16(0x12003018 + 6) == 1u && LD16(0x12003018 + 8) == 1u);
    }
    } else {
        printf("\n(skipping WASM tests: RM_WASM=0 or RM_TEST_SKIP_WASM=1)\n");
    }
#endif
    test_content_api();
    test_guest_callback();
    test_native_weapon();
    test_content_slot_layout();
    test_net_api();
    test_native_p4();
    test_input_api();
    test_keybind_api();
    test_hud_panel();
    test_page_view();
    test_romfs_api();
    test_save_tx();
    test_save_api();
    test_data_api();
    test_p4_ui_assets();
    test_manifest_and_optin();
    test_identity_mapping();
    test_handshake_providers_and_gate();

    printf("\n[runtime-mod-test] %d checks, %d failures\n", checks, fails);
    printf(fails ? "[runtime-mod-test] FAILED\n" : "[runtime-mod-test] OK\n");
    return fails ? 1 : 0;
}
