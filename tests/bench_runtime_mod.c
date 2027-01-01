// Hook-chain latency benchmark (host-only): baseline original vs RM empty/BEFORE/AROUND/Lua/native chains.
// Not a game/Forge benchmark: stub dispatch; measures the managed hook layer's per-call cost in this process.
#define _GNU_SOURCE
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "rt.h"
#include "camera_jitter.h"
#include "runtime_mod.h"
#include "runtime_mod_internal.h"

volatile uint64_t g_present_count;
void camjit_watch_scene(void) {}
bool camjit_latest(CamRecord *out) { (void)out; return false; }
uint64_t camjit_seq(void) { return 0; }

Module g_modules[MAX_MODULES];
int g_nmodules, g_nexefs;
static volatile uint32_t g_sink;
uint32_t (*g_interp_insn_hook)(Cpu *, uint32_t);  // (stubs; real ones in runtime/interp.c)
uint32_t (*g_interp_insn_after)(Cpu *, uint32_t, uint32_t);
int (*g_interp_insn_need_interp)(uint32_t entry);
void interp_add_range(uint32_t lo, uint32_t hi) { (void)lo; (void)hi; }
int rm_ui_texture_create_raw(const void *rgba, int w, int h) { (void)rgba; (void)w; (void)h; return 0; }
void rm_ui_texture_destroy(int handle) { (void)handle; }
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
void host_input_rm_mouse(HostMouse *out) { *out = g_in_mouse; g_in_mouse.dx = g_in_mouse.dy = 0; }
int host_input_rm_key_take(void) { int k = g_in_key; g_in_key = 0; return k; }
void host_input_set_mouse_free(bool free) { g_in_mouse_free = free ? 1 : 0; }
bool host_input_mouse_free(void) { return g_in_mouse_free != 0; }
int host_input_key_code(const char *name) { return name && !strcmp(name, "Space") ? 44 : 0; }
const char *host_input_key_name(int code) { return code == 44 ? "Space" : ""; }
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
    if (rpath && !strcmp(rpath, "nativeNX/romfs-test.txt")) return "obj/runtime-mod-test/romfs-test.txt";
    return NULL;
}
// P4.3 save-dir stub (the real one is runtime/services/fs.c)
const char *g_save_dir = "save";
static uint32_t g_fake_hle_next;
uint32_t hle_try_alloc(uint32_t size) {
    uint32_t a = g_fake_hle_next ? g_fake_hle_next : 0x240000u;
    g_fake_hle_next = a + ((size + 63u) & ~63u);
    return a;
}
static int g_interp_exec_runs;
void interp_run(Cpu *c) {
    g_interp_exec_runs++;
    if (LD32(c->pc) == 0xE3A0002Au) { c->r[0] = 42u; return; }  // mov r0,#42; bx lr
    c->r[0] = c->r[0] + c->r[1] + c->r[2] + c->r[3];
    if (c->r[13] && (c->r[13] & 0xF0000000u) == 0x10000000u)
        c->r[0] += LD32(c->r[13]) + LD32(c->r[13] + 4) + LD32(c->r[13] + 8) + LD32(c->r[13] + 12);
}
static void dummy_fn(Cpu *c) { (void)c; }
GuestFn dispatch_lookup(uint32_t addr) {
    if (addr == 0x5DA8FCu || addr == 0x370968u || addr == 0x297DDCu || addr == 0x29DD40u ||
        addr == 0x267254u || addr == 0x3FF308u || addr == 0x33C208u) return dummy_fn;
    return NULL;
}
uint32_t fnhook_get(uint32_t addr) { (void)addr; return 0; }
void fnhook_call_original(Cpu *c, uint32_t addr) { (void)addr; c->r[0] = 3u * c->r[0] + 2u * c->r[1] + c->r[2]; g_sink += c->r[0]; }
void rt_dispatch(Cpu *c) { (void)c; }
void fnhook_rm_update(uint32_t addr) { (void)addr; }
bool kernel_mapped(uint64_t a, uint32_t s) { (void)a; (void)s; return false; }
void overlay_notice(const char *a, const char *b) { (void)a; (void)b; }
void rt_fatal_trace(void) { abort(); }
uint32_t gu_actor_style(Cpu *c, uint32_t actor) { (void)c; (void)actor; return 0; }
int gu_town_call(Cpu *c, uint32_t slot, uint32_t retail, RmTownV1 *out) {
    (void)c; (void)slot; (void)retail; (void)out;
    return -1;
}
Cpu *kernel_current_cpu(void) { return NULL; }
uint64_t plat_now_ns(void) { struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts); return (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec; }
static int g_orig;
uint32_t dispatch_function_at(uint32_t a, uint32_t *n) { (void)a; if (n) *n = 0; return 0; }
int dispatch_interpret(uint32_t a, uint32_t b) { (void)a; (void)b; return 1; }

static void put(const char *path, const char *text) {
    char dir[1024];
    snprintf(dir, sizeof dir, "%s", path);
    for (char *p = dir + 1; *p; p++) if (*p == '/') { *p = 0; mkdir(dir, 0755); *p = '/'; }
    FILE *f = fopen(path, "wb");
    if (!f) { perror(path); exit(2); }
    fputs(text, f);
    fclose(f);
}
static const uint64_t N = 200000;
static double bench_hit(uint32_t a0, uint32_t a1, uint32_t a2) {
    Cpu c;
    memset(&c, 0, sizeof c);
    c.r[0] = a0, c.r[1] = a1, c.r[2] = a2, c.r[13] = 0x10000000u;
    uint64_t t0 = plat_now_ns();
    for (uint64_t i = 0; i < N; i++) runtime_mod_hook_enter(&c, 0x370968u);
    uint64_t t1 = plat_now_ns();
    g_sink += c.r[0];
    return (double)(t1 - t0) / (double)N;
}
int main(int argc, char **argv) {
    const char *dir = argc > 1 ? argv[1] : "obj/runtime-mod-test/benchmods";
    (void)g_orig;
    g_modules[0].base = 0x200000u;
    g_modules[0].text_off = 0;
    g_modules[0].text_size = 0x2147000u;
    char cwd[1024], absdir[1200];
    if (!getcwd(cwd, sizeof cwd)) return 2;
    snprintf(absdir, sizeof absdir, "%s/%s", cwd, dir);
    mkdir(absdir, 0755);
    if (chdir(absdir) != 0) { perror("chdir"); return 2; }
    setenv("MHGU_RUNTIME_MODS_DIR", absdir, 1);
    // base: direct original call, no RM hooks
    uint64_t t0 = plat_now_ns();
    for (uint64_t i = 0; i < N; i++) { Cpu c; memset(&c, 0, sizeof c); c.r[0] = 5, c.r[1] = 3, c.r[2] = 2, c.r[13] = 0x10000000u; fnhook_call_original(&c, 0x370968u); g_sink += c.r[0]; }
    double base = (double)(plat_now_ns() - t0) / (double)N;
    printf("baseline original call: %.1f ns/call\n", base);

    put("bench-empty/mod.ini", "[mod]\nid = bench-empty\nname = bench-empty\nversion = 1.0.0\nkind = lua\napi = 1\ngame = 1.4.0\nlua = main.lua\n");
    put("bench-empty/main.lua", "local h,e=rm.hook('game.hit', rm.BEFORE, 0, function(call) end)\nif not h then error(e) end\n");
    put("bench-empty2/mod.ini", "[mod]\nid = bench-empty2\nname = bench-empty2\nversion = 1.0.0\nkind = lua\napi = 1\ngame = 1.4.0\nlua = main.lua\n");
    put("bench-empty2/main.lua", "local h,e=rm.hook('game.hit', rm.BEFORE, 0, function(call) end)\nif not h then error(e) end\n");
    put("bench-around/mod.ini", "[mod]\nid = bench-around\nname = bench-around\nversion = 1.0.0\nkind = lua\napi = 1\ngame = 1.4.0\nlua = main.lua\n");
    put("bench-around/main.lua", "local h,e=rm.hook('game.hit', rm.AROUND, 0, function(call) rm.call_next(call) end)\nif not h then error(e) end\n");
    put("bench-around2/mod.ini", "[mod]\nid = bench-around2\nname = bench-around2\nversion = 1.0.0\nkind = lua\napi = 1\ngame = 1.4.0\nlua = main.lua\n");
    put("bench-around2/main.lua", "local h,e=rm.hook('game.hit', rm.AROUND, 0, function(call) rm.call_next(call) end)\nif not h then error(e) end\n");
    put("bench-native/mod.ini", "[mod]\nid = bench-native\nname = bench-native\nversion = 1.0.0\nkind = native\nnative = native-bench.so\napi = 1\ngame = 1.4.0\n");
    put("enabled.txt", "bench-empty\n");
    printf("NOTE: native-bench.so must be built into %s/bench-native/ by the Makefile target.\n", dir);
    // The caller (Makefile) prepares native-bench.so; run scenarios by rewriting enabled.txt and re-init.
    struct { const char *name; const char *list; } cases[] = {
        {"BEFORE empty x1 (Lua)", "bench-empty\n"},
        {"BEFORE empty x2 (Lua)", "bench-empty\nbench-empty2\n"},
        {"AROUND x1 (Lua call_next)", "bench-around\n"},
        {"AROUND x2 (Lua call_next)", "bench-around\nbench-around2\n"},
        {"AROUND native x1", "bench-native\n"},
        {"AROUND native + Lua", "bench-native\nbench-around\n"},
    };
    printf("%-28s %10s\n", "chain", "ns/call");
    for (size_t i = 0; i < sizeof cases / sizeof cases[0]; i++) {
        put("enabled.txt", cases[i].list);
        runtime_mods_shutdown();
        runtime_mods_init("bench");
        if (runtime_mods_failed_count()) printf("  (%s: load failed: %s)\n", cases[i].name, runtime_mods_last_init_error());
        double ns = bench_hit(5, 3, 2);
        printf("%-28s %10.1f\n", cases[i].name, ns);
    }
    runtime_mods_shutdown();
    printf("(stub dispatch; per-call cost includes LuaJIT/Lua callback + managed chain; Forge detour not included)\n");
    return 0;
}
