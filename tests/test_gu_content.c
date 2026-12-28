// Execute the actual embedded client image through gu_content.c and Relink's ARM interpreter.
// No game files: stand in for the GU thread, allocator, code entry table and save directory.
#define _GNU_SOURCE
#include <assert.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#endif
#include "interp.h"
#include "rt.h"
#include "runtime_mod_internal.h"

#define RUN (MAIN_BASE + 0xb8692c)
#define RANGE (MAIN_BASE + 0x6f3e04)
#define THREAD (MAIN_BASE + 0x13effd4)
#define STAGE_MANAGER (MAIN_BASE + 0x21270e0)
Module g_modules[MAX_MODULES];
const char *g_save_dir;
float camera_fovy(float fovy, float aspect) {
    assert(aspect == 1.75f && fovy > 0.87f && fovy < 0.88f);
    return fovy * 1.25f;
}
uint8_t g_fnhook[HLE_BASE >> 5];
static uint32_t outer, heap = HEAP_BASE;
static HostFn callbacks[16], monster_service;
static uint32_t reward_lookup;
static uint32_t queue_hit, capture_health, hit_original, capture_original;
static unsigned gather_hooks, ground_hooks;
static unsigned enemy_updates, enemy_destroys, reward_hooks;
static int count, hooks, prev, continued, weapons, levels;
static bool full, mixed, shared, invalid;
static int descriptors, scans;
static uint32_t stage;
bool forge_has_legacy_sdk(void) { return mixed; }
void forge_use_builtin_sdk(void) { assert(mixed && !shared && stage && hooks); shared = true; }
static Cpu args;

void plat_commit(uint64_t addr, uint64_t size) {
#ifdef _WIN32
    assert(VirtualAlloc((void *)addr, size, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE) == (void *)addr);
#else
    assert(mmap((void *)addr, size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0) == (void *)addr);
#endif
}
static uint32_t next_hle = HLE_HEAP, last_hle;
uint32_t hle_try_alloc(uint32_t n) {
    last_hle = next_hle;
    next_hle += (n + 63) & ~63u;
    assert(next_hle <= HLE_HEAP + 0x400000);
    return last_hle;
}
void kernel_map_region(uint32_t a, uint32_t n, uint32_t t, uint32_t p) {
    assert(a >= GU_CONTENT_BASE && a+n <= GU_CONTENT_END);
    plat_commit(GUEST_BASE + a, n);
}
bool kernel_mapped(uint64_t a, uint32_t n) { return a >= MAIN_BASE && a+n < GUEST_SPACE; }
uint32_t kernel_heap_size(void) { return heap - HEAP_BASE; }
uint64_t plat_now_ns(void) { return 0; }
uint64_t rt_ticks(void) { return 0; }
void rt_fatal_trace(void) { abort(); }
void rt_bkpt(Cpu *c, uint32_t i, uint32_t p) { abort(); }
void rt_udf(Cpu *c, uint32_t p) { abort(); }
void rt_thumb(Cpu *c, uint32_t p) { abort(); }
void rt_svc(Cpu *c, uint32_t i, uint32_t p) { abort(); }
void forge_guest_fault(uint32_t p, uint32_t a, int n, int w, const char *why) { FATAL("%x at %x: %s\n", a, p, why); }
bool mods_code_word(uint32_t a, uint32_t *w) { return false; }
bool fnhook_entry_word(uint32_t a, uint32_t *w) { return false; }
bool fnhook_diverts(uint32_t a, uint32_t b) { return false; }
bool fnhook_room(uint32_t a, bool t) { return !full || !hooks; }
uint32_t fnhook_get(uint32_t a) { return 0; }
static int probe_attached, probe_removed;
bool fnhook_set(uint32_t a, uint32_t to) {
    assert(!to || interp_owns(to));
    if (to && a == MAIN_BASE + 0xadb3c) ++enemy_updates;
    if (to && a == MAIN_BASE + 0xc9d98) ++enemy_destroys;
    if (to && a == MAIN_BASE + 0x3a3874) { ++reward_hooks; reward_lookup = to; }
    if (a == MAIN_BASE + 0x9d8b4) queue_hit = to;
    if (a == MAIN_BASE + 0x81b2c) capture_health = to;
    if (to && a == MAIN_BASE + 0x31b6e0) ++gather_hooks;
    if (to && a == MAIN_BASE + 0x2e846c) ++ground_hooks;
    if (a == MAIN_BASE) { if (to) ++probe_attached; else ++probe_removed; }
    hooks += to ? 1 : -1;
    return true;
}
bool fnhook_set_outer(uint32_t a, uint32_t to) { assert(a == RUN); outer = to; return true; }
bool fnhook_add_trampoline(uint32_t slot, uint32_t target, bool original) {
    assert(original && slot >= GU_CONTENT_TRAMP && slot < GU_CONTENT_END && !interp_owns(slot));
    if (target == MAIN_BASE + 0x9d8b4) hit_original = slot;
    if (target == MAIN_BASE + 0x81b2c) capture_original = slot;
    ++prev;
    return true;
}
void fnhook_call_next(Cpu *c, uint32_t a) { assert(a == RUN && !outer && !memcmp(&args, c, sizeof args)); ++continued; }
uint32_t dispatch_function_at(uint32_t a, uint32_t *next) { *next = a+16; return a == RANGE ? a-4 : a; }
GuestFn dispatch_lookup(uint32_t a) { return rt_dispatch; }
int dispatch_interpret(uint32_t start, uint32_t end) { assert(start == RANGE-4 && end > RANGE+8); return 1; }
static HostFn load_slot, store_slot;
static const char legacy[] = "save_0/mhgu-sdk-0.json", current[] = "save_0/relink-content-0.json";
static FILE *sidecar(const char *p, const char *mode) {
    char path[1024];
    assert(g_save_dir && (!strcmp(p, legacy) || !strcmp(p, current)));
    int n = snprintf(path, sizeof path, "%s/%s", g_save_dir, p);
    assert(n > 0 && n < sizeof path);
    FILE *f = fopen(path, mode);
    assert(f);
    return f;
}
int rm_host_save_read(const char *p, void **data, int *n, int max) {
    FILE *f = sidecar(p, "rb");
    *data = malloc(max);
    *n = (int)fread(*data, 1, max, f);
    assert(!ferror(f) && !fclose(f));
    return 0;
}
int rm_host_save_write(const char *p, const void *data, int n) {
    assert(!strcmp(p, current));
    FILE *f = sidecar(p, "wb");
    assert(fwrite(data, 1, n, f) == (size_t)n && !fclose(f));
    return 0;
}
static void test_slots(const char *directory) {
    g_save_dir = directory;
    FILE *f = sidecar(legacy, "wb");
    assert(fputs("old", f) >= 0 && !fclose(f));
    uint32_t dst = HEAP_BASE + 0xefe000;
    Cpu cpu = {0};
    load_slot(&cpu);
    assert(cpu.r[0] == 3);
    cpu.r[0] = 0; cpu.r[1] = dst; cpu.r[2] = 3;
    load_slot(&cpu);
    assert(cpu.r[0] == 3 && !memcmp(G2H(dst), "old", 3));
    memcpy(G2H(dst), "new", 3);
    cpu.r[0] = 0;
    store_slot(&cpu);
    assert(!cpu.r[0]);
    ST32(dst, 0);
    load_slot(&cpu);
    assert(cpu.r[0] == 3 && !memcmp(G2H(dst), "new", 3));
    fclose(sidecar(current, "wb"));
    cpu.r[0] = cpu.r[1] = 0;
    load_slot(&cpu);
    assert((int)cpu.r[0] == -2); // an empty Relink file must not resurrect the old inventory
    f = sidecar(legacy, "rb");
    assert(fread(G2H(dst), 1, 3, f) == 3 && !memcmp(G2H(dst), "old", 3) && !fclose(f));
}
uint32_t hle_register(const char *name, HostFn fn) {
    assert(count < 16);
    if (!strcmp(name, "gu:load")) load_slot = fn;
    if (!strcmp(name, "gu:store")) store_slot = fn;
    if (!strcmp(name, "gu:monster")) monster_service = fn;
    callbacks[count] = fn;
    return HLE_BASE + 16 * count++;
}
static void allocate(Cpu *c) {
    uint32_t align = c->r[0];
    assert(align && !(align & (align-1)));
    c->r[0] = (heap + align-1) & -align;
    heap = c->r[0]+c->r[1];
    assert(heap < HEAP_BASE + 0x1000000);
}
static void release(Cpu *c) { assert(c->r[0] >= HEAP_BASE && c->r[0] < heap); }
uint32_t loader_find_symbol(const char *name) {
    assert(!strcmp(name, "memalign") || !strcmp(name, "free"));
    return hle_register(name, !strcmp(name, "free") ? release : allocate);
}
// Supply one flat test surface to the real guest query entry. The filter,
// result layout, projection, initial-overlap handling and nested CPU call
// all run in the adapter, in both interpreter and JIT modes.
static int filters, contacts;
static void trace_floor(Cpu *c) {
    assert(c->r[0] == LD32(STAGE_MANAGER) && c->r[3] == 3);
    const float *to = G2H(c->r[1]), *from = G2H(c->r[2]);
    uint32_t sp = c->r[13], surface = LD32(sp + 4);
    assert(LD32(sp + 8) == RM_TRACE_DEFAULT_LAYERS && !LD32(sp + 12));
    c->r[0] = 0;
    if (from[1] <= 0 || to[1] > 0) return;
    memcpy(G2H(LD32(sp)), (float[3]){0}, 12);
    ST32(surface, 4u << 24);
    memcpy(G2H(surface + 32), (float[3]){0, 1, 0}, 12);
    c->r[0] = 16;
}
static void sweep_floor(Cpu *c) {
    assert(filters == 1 && contacts == 1 && c->r[0] == LD32(STAGE_MANAGER));
    float *to = G2H(c->r[1]), *sphere = G2H(c->r[3]);
    c->r[0] = to[1] <= sphere[3];
    if (c->r[0]) to[1] = sphere[3] + .1f;
}
void rt_dispatch(Cpu *c) {
    if (interp_owns(c->pc)) interp_run(c);
    else if (c->pc == hit_original) {
        assert(c->r[3] == 81 && LD32(c->r[13]+4) == 42);
        c->r[0] = LD32(c->r[13]);
    }
    else if (c->pc == capture_original) c->r[0] = 1;
    else if (c->pc == THREAD) c->r[0] = 42;
    else if (c->pc == MAIN_BASE + 0x1838fc) trace_floor(c);
    else if (c->pc == MAIN_BASE + 0xc178c0) ++filters;
    else if (c->pc == MAIN_BASE + 0xc17aa0) {
        assert(filters == 1 && c->r[1] == RM_TRACE_DEFAULT_LAYERS && !c->r[2] && c->r[3] == (1 << 3));
    }
    else if (c->pc == MAIN_BASE + 0xc179e4) --filters;
    else if (c->pc == MAIN_BASE + 0xc1c3b8) ++contacts;
    else if (c->pc == MAIN_BASE + 0xc1bb28) --contacts;
    else if (c->pc == MAIN_BASE + 0xc31ca8) sweep_floor(c);
    else if (c->pc == MAIN_BASE + 0x183240) memcpy(G2H(c->r[0]), (float[4]){0,1,0,0}, 16);
    else if (c->pc == MAIN_BASE + 0x7cbdb4) {
        c->r[0] &= 0x7fffffff; // stand-in ID: address of the static name
    }
    else if (c->pc == MAIN_BASE + 0x7aef68) c->r[0] = 0;
    else if (c->pc == MAIN_BASE + 0x13f0478) { ++scans; c->r[0] = 0x202; }
    else if (c->pc == MAIN_BASE + 0x7aedcc) {
        uint32_t storage = c->r[0], name = c->r[1];
        if (c->r[2] == MAIN_BASE + 0x18533f8) {  // common large actor, not an SDK service
            assert((!strcmp(G2H(name), "uEm180_00") || !strcmp(G2H(name), "uEm181_00")) && c->r[3] == 0x10000);
            ST32(storage+4, name);
            return;
        }
        assert(mixed && !full && hooks && !shared);
        ST32(storage+4, name);
        assert(LD32(storage+36) != 0);
        if (!strcmp(G2H(name), "mhgu::Stage")) {
            assert(!stage && LD32(storage+32) == 0x32475453); // STG2
            stage = LD32(storage+36);
        }
        ++descriptors;
    }
    // The great sword adapter clones the base constructor's vtable before adding level queries.
    else if (c->pc == MAIN_BASE + 0xf5630) { ST32(c->r[0], MAIN_BASE + 0x1500000); ++weapons; }
    else if (c->pc == MAIN_BASE + 0xf6f80) ++levels;
    else if (c->pc >= HLE_BASE && (c->pc-HLE_BASE)/16 < count) callbacks[(c->pc-HLE_BASE)/16](c);
    else FATAL("unexpected guest call %x lr=%x\n", c->pc, c->r[14]);
}
void guest_call(Cpu *c, uint32_t pc) {
    uint32_t lr = c->r[14];
    c->r[14] = 0;
    c->pc = pc;
    rt_dispatch(c);
    c->r[14] = lr;
}
// Exercise the real guest serde, species preflight and factory setup without
// requiring retail data. No actor construction or motion playback is simulated.
static uint32_t test_owner;
uint32_t rm_monster_batch_owner(void) { return test_owner; }
uint32_t rm_monster_think(uint32_t owner, const RmMonsterViewV2 *view, RmMonsterControlV2 *out) {
    assert(owner == 7 && view->base.instance == 9 && view->base.species == 180);
    assert(view->version == 2 && view->joint[15][2] == 42.f && !out->flags);
    out->flags = RM_CONTROL_SPEED;
    out->speed = 1.5f;
    return 127;
}
uint32_t rm_monster_observed(uint32_t owner, const RmMonsterViewV2 *view, RmMonsterControlV2 *out,
                             const RmMonsterObservationV1 *obs) {
    assert(obs->size == sizeof *obs && obs->version == 1 && obs->instance == view->base.instance);
    assert(rm_monster_extra_joint(obs, 47) && rm_monster_extra_joint(obs, 47)[2] == -7.f);
    return rm_monster_think(owner, view, out);
}
uint32_t rm_monster_actions(uint32_t owner, const RmMonsterViewV2 *view, RmMonsterControlV2 *out,
                            const RmMonsterObservationV1 *obs, RmMonsterActions *batch,
                            const RmMonsterTerrain *terrain) {
    assert(terrain && terrain->query && terrain->ctx);
    RmMonsterTraceV1 q = {.size = sizeof q, .version = 1, .layers = RM_TRACE_DEFAULT_LAYERS,
                          .start = {0, 10, 0}, .end = {0, -10, 0}};
    RmMonsterTraceResultV1 h = {0};
    assert(terrain->query(terrain->ctx, 13, &q, &h) == -1 && !h.size);
    assert(!LD32(STAGE_MANAGER));
    assert(terrain->query(terrain->ctx, 3, &q, &h) == -1 && !h.size);
    ST32(STAGE_MANAGER, HEAP_BASE);
    assert(!terrain->query(terrain->ctx, 3, &q, &h));
    assert(h.size == sizeof h && h.version == 1 && h.flags == (RM_TRACE_HIT | RM_TRACE_NORMAL | RM_TRACE_SURFACE));
    assert(h.kind == 16 && h.object == 4 && h.normal[1] == 1 && h.fraction == .5f && h.distance == 10);
    q.radius = 2;
    assert(!terrain->query(terrain->ctx, 3, &q, &h));
    assert(h.position[1] == 2 && h.point[1] == 0 && h.distance == 8 && h.fraction == .4f);
    q.end[1] = 10;
    assert(!terrain->query(terrain->ctx, 3, &q, &h) && !h.flags && h.fraction == 1 && h.position[1] == 10);
    q.start[1] = 1;
    assert(!terrain->query(terrain->ctx, 3, &q, &h) && (h.flags & RM_TRACE_INITIAL));
    assert(h.position[1] == 1 && !h.distance && !h.fraction && !filters && !contacts);
    ST32(STAGE_MANAGER, 0);
    assert(batch->slots[15].remaining == 123.5f && batch->count == UINT32_MAX);
    if (batch->pose.size) {
        const float (*joint)[3] = rm_monster_pose_joint(&batch->pose, 63);
        assert(joint && joint[3][2] == -41 && !rm_monster_pose_joint(&batch->pose, 62));
        assert(!rm_monster_pose_joint(&batch->pose, 64));
        if (!batch->combat.size) {
            assert(batch->pose.flags == RM_POSE_CAMERA_V1);
            assert(batch->pose.fov > 62.49f && batch->pose.fov < 62.51f);
        } else assert(!batch->pose.flags);
    }
    if (batch->combat.size) {
        assert(batch->combat.instance == view->base.instance && batch->combat.version == 1);
        assert(batch->combat.accepted[3] == 175 && batch->combat.last_part == 3);
    } else {
        assert(!batch->combat.accepted[3] && !batch->combat.hits);
    }
    batch->commands[0] = (RmMonsterActionV1){.size = sizeof(RmMonsterActionV1), .version = 1,
        .kind = RM_ACTION_BONE, .slot = 254, .data.bone.scale = {1, 2, 3}};
    batch->count = 1;
    if (batch->world.size) {
        assert(batch->world.size == sizeof batch->world && batch->world.instance == 9 && batch->world.palicos == 4);
        batch->commands[0].slot = 12;
    }
    return obs ? rm_monster_observed(owner, view, out, obs) : rm_monster_think(owner, view, out) - 1;
}
static void monster_exchange(void) {
    const uint32_t addr = HEAP_BASE + 0xef0000;
    RmMonsterViewV2 view = {.base = {.size = sizeof view.base, .version = 1, .species = 180, .instance = 9},
                            .size = sizeof view, .version = 2};
    view.joint[15][2] = 42.f;
    RmMonsterControlV2 control = {.flags = UINT32_MAX};
    memcpy(G2H(addr), &view, sizeof view);
    memcpy(G2H(addr + sizeof view), &control, sizeof control);
    Cpu probe = {0};
    probe.r[0] = 7;
    probe.r[1] = addr;
    probe.r[2] = sizeof view + sizeof control - 1;
    assert(monster_service);
    monster_service(&probe);
    assert(probe.r[0] == RM_MONSTER_DEFAULT && LD32(addr + sizeof view) == UINT32_MAX);
    probe.r[0] = 7;
    ++probe.r[2];
    monster_service(&probe);
    memcpy(&control, G2H(addr + sizeof view), sizeof control);
    assert(probe.r[0] == 127 && control.flags == RM_CONTROL_SPEED && control.speed == 1.5f);
    RmMonsterObservationV1 obs = {.size = sizeof obs, .version = 1, .instance = 9, .joint_count = 48,
                                  .joint_mask = {0, 1u << 15}};
    obs.joint[47][2] = -7.f;
    const uint32_t suffix = addr + sizeof view + sizeof control;
    memcpy(G2H(suffix), &obs, sizeof obs);
    probe.r[0] = 7;
    probe.r[2] += sizeof obs - 1;
    monster_service(&probe);
    assert(probe.r[0] == RM_MONSTER_DEFAULT);
    probe.r[0] = 7;
    ++probe.r[2];
    monster_service(&probe);
    assert(probe.r[0] == 127 && !memcmp(G2H(suffix), &obs, sizeof obs));
    assert(!memcmp(G2H(addr), &view, sizeof view));
    const uint32_t observed = suffix + sizeof obs, start = observed + 4;
    RmMonsterActions batch = {0};
    batch.slots[15].remaining = 123.5f;
    batch.commands[1].kind = 99;
    probe.r[13] = STACK_BASE + 0x80000;
    probe.r[14] = 1234;
    batch.world = (RmMonsterWorldV1){.size = sizeof batch.world, .version = 1, .instance = 9, .palicos = 4};
    batch.combat = (RmMonsterCombatV1){.size = sizeof batch.combat, .version = 1, .instance = 9,
                                        .accepted = {[3] = 175}, .last_part = 3, .hits = 2};
    for (int trial = 0; trial < 20; ++trial) {
        int enabled = trial % 3;
        // All three older layouts, poses with and without combat, then invalid tails.
        probe.r[2] = start - addr + (trial < 3 ? offsetof(RmMonsterActions, world) :
                                     trial < 6 ? offsetof(RmMonsterActions, combat) :
                                     trial < 9 ? offsetof(RmMonsterActions, pose) : sizeof batch);
        batch.pose = (RmMonsterPoseV1){.size = sizeof batch.pose, .version = 1, .instance = 9,
            .joint_count = 64, .joint_mask = {0, 0x80000000u}, .joint = {[63][3][2] = -41}};
        if (trial == 12) {
            batch.combat = (RmMonsterCombatV1){0};
            batch.pose.flags = RM_POSE_CAMERA_V1;
            batch.pose.fov = 50.f;
            batch.pose.aspect = 1.75f;
        }
        if (trial == 13) batch.pose.instance++;
        if (trial == 14) batch.pose.version++;
        if (trial == 15) batch.pose.joint_count++;
        if (trial == 16) batch.pose.joint_count = 0;
        if (trial == 17) batch.pose.size--;
        if (trial == 18) --probe.r[2];
        if (trial == 19) {
            probe.r[2] = start - addr + offsetof(RmMonsterActions, pose);
            batch.combat.size = sizeof batch.combat;
            batch.combat.version = 1;
            batch.combat.instance = 10;
        }
        ST32(observed, enabled);
        memcpy(G2H(start), &batch, sizeof batch);
        probe.r[0] = 7;
        monster_service(&probe);
        RmMonsterActions result;
        memcpy(&result, G2H(start), sizeof result);
        assert(!memcmp(&batch.world, &result.world, sizeof batch.world));
        assert(!memcmp(&batch.combat, &result.combat, sizeof batch.combat));
        assert(!memcmp(&batch.pose, &result.pose, sizeof batch.pose));
        if (enabled == 2 || trial >= 13) {
            assert(probe.r[0] == RM_MONSTER_DEFAULT && !memcmp(&result, &batch, sizeof batch));
            continue;
        }
        assert(probe.r[0] == (uint32_t)(126 + enabled) && result.count == 1);
        assert(probe.r[1] == addr && probe.r[13] == STACK_BASE + 0x80000 && probe.r[14] == 1234);
        assert(result.commands[0].slot == (trial < 3 ? 254 : 12) && result.commands[0].data.bone.scale[2] == 3);
        assert(result.commands[1].kind == 99 && !memcmp(result.slots, batch.slots, sizeof batch.slots));
    }
}
static void monster_ailments(Cpu *c) {
    assert(queue_hit && capture_health && hit_original && capture_original);
    assert(gather_hooks == 1 && ground_hooks == 1);
    const uint32_t actor = HEAP_BASE + 0xec0000;
    static const int cases[][3] = {
        {11, 9, 4}, {11, 1, 1}, {12, 3, 0}, {13, 8, 8}, {14, 5, 5},
        {15, 5, 10}, {15, 20000, 32767}, {12, -3, -3}, {10, 8, 8}
    };
    for (int id = 180; id <= 181; ++id) {
        ST32(actor+46576, id);
        Cpu probe = *c;
        probe.r[0] = actor;
        guest_call(&probe, capture_health);
        assert(probe.r[0] == (id != 180));
        for (size_t i = 0; i < sizeof cases / sizeof cases[0]; ++i) {
            probe = *c;
            probe.r[0] = actor;
            probe.r[2] = cases[i][0];
            probe.r[3] = 81;
            probe.r[13] -= 32;
            ST32(probe.r[13], (uint32_t)cases[i][1]);
            ST32(probe.r[13]+4, 42);
            guest_call(&probe, queue_hit);
            assert((int32_t)probe.r[0] == cases[i][id == 180 ? 2 : 1]);
        }
    }
}
#define CONTENT(x) "{\"monsters\":[" x "]}"
#define COMMON "{\"id\":180,\"name\":\"Creature\",\"actor\":\"common\",\"resource_template\":43,"
#define CONTROL "\"controller\":{\"initial\":0,\"slain\":1,"
#define MOVES "\"moves\":[{\"id\":0,\"clip\":1,\"next\":0"
#define FINISH "},{\"id\":1,\"clip\":2,\"next\":1}]}}"
#define GRAPH CONTROL MOVES FINISH
#define BAD(x) CONTENT(COMMON x)
static void monster_batches(Cpu *c, uint32_t (*send)(Cpu *, const char *, uint32_t)) {
    const unsigned base = MAIN_BASE;
    ST32(base+0x1597ea4,43); // stand-in for one occupied retail kind
    ST32(base+0x1597ea4+4,1);
    static const char *bad[] = {
        CONTENT("{\"id\":43,\"name\":\"taken\",\"template\":43}"),
        CONTENT("{\"id\":180,\"name\":\"bad\",\"actor\":\"common\"}"),
        CONTENT("{\"id\":180,\"name\":\"bad\",\"actor\":\"common\"," GRAPH),
        CONTENT(COMMON GRAPH "," COMMON GRAPH),
        BAD("\"ailments\":{\"buildup_percent\":[100,100,100,100]}," GRAPH),
        BAD("\"ailments\":{\"buildup_percent\":[0,0,0,0,1001]}," GRAPH),
        BAD("\"ailments\":{\"first_poison_tick\":32768}," GRAPH),
        BAD(CONTROL "\"platform\":{\"radius\":40}," MOVES FINISH),
        BAD(CONTROL "\"carry\":{\"radius\":40}," MOVES FINISH),
        BAD("\"behavior\":true," GRAPH),
        BAD("\"template\":43," GRAPH),
        BAD("\"no_terrain\":true," GRAPH),
        BAD("\"atlas\":1,\"icon_tile\":2," GRAPH),
        BAD("\"names\":[\"one\",\"\"]," GRAPH),
        BAD("\"resources\":[{\"slot\":36,\"path\":\"a\"}]," GRAPH),
        BAD("\"resources\":[{\"slot\":4,\"path\":\"../a\"}]," GRAPH),
        BAD("\"resources\":[{\"slot\":4,\"path\":\"a\"},{\"slot\":4,\"path\":\"b\"}]," GRAPH),
        BAD(CONTROL "\"native\":true," MOVES FINISH),
        BAD(CONTROL MOVES "},{\"id\":255,\"clip\":3,\"next\":0" FINISH),
        BAD(CONTROL MOVES "},{\"id\":256,\"clip\":3,\"next\":0" FINISH),
#define WIDE CONTROL "\"wide_moves\":true," MOVES
        BAD(WIDE "},{\"id\":1024,\"clip\":3,\"next\":0" FINISH),
        BAD(WIDE "},{\"id\":320,\"clip\":3,\"next\":256" FINISH),
        BAD(WIDE "},{\"id\":256,\"clip\":3,\"next\":0},{\"id\":256,\"clip\":4,\"next\":0" FINISH),
        BAD(WIDE "},{\"id\":256,\"clip\":511,\"next\":0" FINISH),
        BAD(WIDE ",\"links\":[{\"to\":256}]" FINISH),
        BAD(WIDE ",\"on_slain\":[0,20,257]" FINISH),
        BAD(WIDE ",\"on_slain\":[]" FINISH),
        BAD(WIDE ",\"on_slain\":[[1,5,1],[4,8,1]]" FINISH),
        BAD(WIDE ",\"on_slain\":[[1,4,1],[8,9,257]]" FINISH),
        BAD(WIDE ",\"on_slain\":[[1,4,1],[8,8,1]]" FINISH),
#undef WIDE
        BAD(CONTROL "\"watch_joints\":[255]," MOVES FINISH),
        BAD(CONTROL "\"observations\":{}," MOVES FINISH),
        BAD(CONTROL "\"actions\":true," MOVES FINISH),
        BAD(CONTROL "\"native\":true,\"combat\":true," MOVES FINISH),
        BAD(CONTROL "\"callback\":true,\"pose_joints\":[0]," MOVES FINISH),
        BAD(CONTROL "\"callback\":true,\"actions\":true,\"pose_joints\":[255]," MOVES FINISH),
        BAD(CONTROL "\"callback\":true,\"attack_rows\":2,\"elemental_damage\":[[2,75,50]]," MOVES FINISH),
        BAD(CONTROL "\"callback\":true,\"attack_rows\":2,\"elemental_damage\":[[1,75,76]]," MOVES FINISH),
        BAD(CONTROL "\"callback\":true,\"attack_rows\":2,\"elemental_damage\":[[1,75,0]]," MOVES FINISH),
        BAD(CONTROL "\"callback\":true,\"attack_rows\":2,\"elemental_damage\":[[1,75,10],[1,75,30]]," MOVES FINISH),
        BAD(CONTROL "\"grip_frames\":180,\"watch_joints\":[1]," MOVES FINISH),
        BAD(CONTROL MOVES ",\"grip_hits\":[[10,1]]" FINISH),
        BAD(CONTROL "\"watch_joints\":[1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17]," MOVES FINISH),
        BAD(CONTROL "\"encounter\":{\"attack\":0,\"defense\":1}," MOVES FINISH),
        BAD(CONTROL "\"encounter\":{\"attack\":1,\"defense\":9}," MOVES FINISH),
        BAD(CONTROL "\"encounter\":{\"attack\":1,\"defense\":1,\"flash\":[60,0]}," MOVES FINISH),
        BAD(CONTROL "\"encounter\":{\"attack\":1,\"defense\":1,\"riding\":[0,100,550]}," MOVES FINISH),
        BAD(CONTROL "\"encounter\":{\"attack\":1,\"defense\":1,\"riding\":[50,100,45]}," MOVES FINISH),
        BAD(CONTROL "\"encounter\":{\"attack\":1,\"defense\":1,\"riding\":[50,100,32768]}," MOVES FINISH),
        BAD(CONTROL MOVES ",\"links\":[{\"to\":3}]" FINISH),
        BAD(CONTROL MOVES ",\"hits\":[{\"row\":1,\"start\":1,\"stop\":2}]" FINISH),
        BAD(CONTROL "\"attack_rows\":2," MOVES ",\"hits\":[{\"row\":1,\"start\":2,\"stop\":8},"
            "{\"row\":0,\"start\":7,\"stop\":9}]" FINISH),
        BAD(CONTROL "\"attack_rows\":2," MOVES ",\"hits\":[{\"row\":0,\"start\":1,\"stop\":8,\"require_mask\":1,\"exclude_mask\":1}]" FINISH),
        BAD(CONTROL "\"attack_rows\":2," MOVES ",\"hits\":[{\"row\":0,\"start\":0,\"stop\":8,\"strike\":256}]" FINISH),
        BAD(CONTROL "\"callback\":true,\"actions\":true,\"jump_slain\":{\"move\":1,\"impact\":4,\"gravity\":1,\"speed\":2}," MOVES FINISH),
        BAD(CONTROL "\"callback\":true,\"actions\":true,\"jump_slain\":{\"move\":2,\"impact\":4,\"gravity\":0,\"speed\":2}," MOVES "},{\"id\":2,\"clip\":4,\"next\":2" FINISH),
        BAD(CONTROL "\"callback\":true,\"actions\":true,\"jump_slain\":{\"move\":2,\"impact\":0,\"gravity\":1,\"speed\":2}," MOVES "},{\"id\":2,\"clip\":4,\"next\":2" FINISH),
        BAD(CONTROL "\"attack_rows\":2," MOVES ",\"hits\":[{\"row\":0,\"start\":0,\"stop\":8,\"carry\":true}]" FINISH),
        BAD(CONTROL "\"attack_rows\":2," MOVES ",\"hits\":[{\"row\":0,\"start\":1,\"stop\":8,\"strike\":1,\"carry\":true}]" FINISH),
        BAD(CONTROL "\"attack_rows\":2," MOVES ",\"hits\":[{\"row\":0,\"start\":1,\"stop\":8,\"require_mask\":1},"
            "{\"row\":1,\"start\":5,\"stop\":8,\"exclude_mask\":2}]" FINISH),
        BAD(CONTROL MOVES ",\"markers\":[{\"bit\":32,\"at\":0}]" FINISH),
        BAD(CONTROL MOVES ",\"track\":true,\"forward\":2" FINISH),
        BAD(CONTROL MOVES ",\"speed\":0" FINISH),
        BAD(CONTROL "\"captured\":[0,2]," MOVES FINISH),
        BAD(CONTROL "\"captured\":[0,0]," MOVES FINISH),
        BAD(CONTROL "\"captured\":[2,2]," MOVES ",\"links\":[{\"to\":2}]},{\"id\":2,\"clip\":3,\"next\":0" FINISH),
        BAD(CONTROL MOVES ",\"on_slain\":[2,3,2]},{\"id\":2,\"clip\":3,\"next\":0,\"track\":true" FINISH),
        BAD(CONTROL "\"rewards\":[{\"slot\":1,\"parts\":1,\"items\":[[95,1,43]]}]," MOVES FINISH),
        BAD(CONTROL "\"rewards\":[{\"slot\":1,\"parts\":1,\"items\":[[356,1,43]]}]," MOVES FINISH),
        BAD(CONTROL "\"rewards\":[{\"slot\":2,\"parts\":0,\"items\":[[100,2,43]]}]," MOVES FINISH),
        BAD(CONTROL "\"rewards\":[{\"slot\":0,\"parts\":0,\"items\":[[100,1,32000]]}]," MOVES FINISH),
        BAD(CONTROL "\"callback\":true,\"grip_pose\":true,\"actions\":true," MOVES FINISH),
        BAD(CONTROL MOVES ",\"sustain\":[40,40]" FINISH),
        BAD(CONTROL "\"callback\":true,\"actions\":true," MOVES ",\"impact\":4,\"end\":4" FINISH),
        BAD(CONTROL "\"callback\":true,\"actions\":true," MOVES ",\"impact\":4,\"interrupt\":0" FINISH),
        BAD(CONTROL "\"callback\":true,\"actions\":true," MOVES ",\"impact\":10,\"sustain\":[10,20]" FINISH),
        BAD(CONTROL MOVES ",\"impact\":5,\"sustain\":[10,20]" FINISH),
        BAD(CONTROL MOVES ",\"impact_from\":3" FINISH),
        BAD(CONTROL "\"callback\":true,\"actions\":true," MOVES ",\"impact\":3,\"impact_from\":3" FINISH),
        BAD(CONTROL MOVES ",\"track\":true,\"pose_track\":true" FINISH),
        BAD(CONTROL MOVES ",\"pose_track\":true,\"forward\":2" FINISH),
        BAD(CONTROL MOVES ",\"pose_track\":true,\"interrupt\":0" FINISH),
        BAD(CONTROL "\"attack_rows\":2," MOVES ",\"sustain\":[4,10],\"hits\":[{\"row\":1,\"start\":9,\"stop\":12}]" FINISH),
        BAD(CONTROL MOVES ",\"sustain\":[40,60],\"end\":55" FINISH),
        BAD(CONTROL MOVES ",\"sustain\":[40,60],\"track\":true" FINISH),
    };
    const int before=hooks, originals=prev;
    for (size_t i=0;i<sizeof bad/sizeof bad[0];++i) {
        assert(send(c,bad[i],(uint32_t)strlen(bad[i]))==2);
        assert(hooks==before && prev==originals);
    }
    // Fake parent DTI, resource directory and expected common vtable entries.
    uint32_t parent=base+0x18533f8, methods=base+0x1734d44;
    ST32(parent,methods);
    ST32(parent+24,0x4000);
    ST32(methods+4*38,base+0xafbbc);
    ST32(methods+4*209,base+0x6c18c);
    ST32(base+0x1839618,base+0x1800000);
#define GATHER "\"gather\":{\"kind\":\"bug_net\",\"radius\":55,\"height\":30,\"count\":3,"
    test_owner=7;
    static const char *bad_callback[] = {
        BAD(CONTROL "\"native\":true,\"callback\":true," MOVES FINISH),
        BAD(CONTROL "\"callback\":true,\"grip_frames\":180," MOVES FINISH),
        BAD(CONTROL "\"callback\":true,\"watch_joints\":[1],\"grip_frames\":601," MOVES FINISH),
#define HELD CONTROL "\"callback\":true,\"watch_joints\":[1],\"grip_frames\":180," MOVES
        BAD(HELD ",\"grip_hits\":[[10,3],[10,1]]" FINISH),
        BAD(HELD ",\"grip_hits\":[[10,0]]" FINISH),
        BAD(HELD ",\"grip_hits\":[[10,256]]" FINISH),
        BAD(HELD ",\"grip_hits\":[[10,1]],\"end\":10" FINISH),
        BAD(HELD ",\"grip_hits\":[[10,1]],\"sustain\":[3,9]" FINISH),
        BAD(HELD ",\"grip_slam\":{\"at\":9,\"frames\":0,\"distance\":320,\"loss\":1}" FINISH),
        BAD(HELD ",\"grip_slam\":{\"at\":9,\"frames\":6,\"distance\":320,\"loss\":1,\"gravity\":0.5}" FINISH),
        BAD(HELD ",\"grip_slam\":{\"at\":9,\"frames\":6,\"distance\":320,\"loss\":1,\"gravity\":-5}" FINISH),
        BAD(HELD ",\"grip_slam\":{\"at\":9,\"frames\":4,\"distance\":1201,\"loss\":1}" FINISH),
        BAD(HELD ",\"grip_hits\":[[9,5]],\"grip_slam\":{\"at\":9,\"frames\":5,\"distance\":310,\"loss\":1}" FINISH),
#undef HELD
        BAD(CONTROL "\"callback\":true,\"platform\":{\"radius\":0}," MOVES FINISH),
        BAD(CONTROL "\"callback\":true,\"platform\":{\"radius\":50,\"watch\":0}," MOVES FINISH),
        BAD(CONTROL "\"callback\":true," GATHER "\"items\":[[99,1,43]]}," MOVES FINISH),
        BAD(CONTROL "\"callback\":true," GATHER "\"items\":[[100,1,32000]]}," MOVES FINISH),
        BAD(CONTROL "\"callback\":true," GATHER "\"watch\":1,\"items\":[[100,1,43]]}," MOVES FINISH),
    };
    for (size_t i=0;i<sizeof bad_callback/sizeof bad_callback[0];++i) {
        assert(send(c,bad_callback[i],(uint32_t)strlen(bad_callback[i]))==2);
        assert(hooks==before && prev==originals);
    }
    const char good[] = CONTENT(COMMON "\"resources\":[{\"slot\":35,\"path\":\"enemy\\\\demo\"}],"
                "\"ailments\":{\"buildup_percent\":[50,0,100,100,200],\"allow_capture\":false},"
                CONTROL "\"callback\":true,\"wide_moves\":true,\"grip_frames\":180,\"grip_pose\":true,\"attack_rows\":2,\"preserve_area\":true,\"actions\":true,\"combat\":true,\"pose_joints\":[0,254],"
                "\"jump_slain\":{\"move\":253,\"impact\":4,\"gravity\":0.3,\"speed\":30},"
                "\"elemental_damage\":[[1,75,50]],"
                GATHER "\"watch\":1,\"items\":[[100,1,43]]},\"platform\":{\"watch\":0,\"radius\":48},"
                "\"watch_joints\":[0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15],"
                "\"observations\":{\"joints\":[16,17,254],\"offsets\":[[0,0,0],[1,-2,3],[4096,0,0]]},"
                "\"captured\":[254,254],\"rewards\":[{\"slot\":1,\"parts\":3,\"any_part\":true,\"min_stage\":2,\"items\":[[60,1,17],[40,2,9]]}],"
                "\"encounter\":{\"attack\":7,\"enraged_attack\":8,\"defense\":1,\"riding\":[50,100,550],\"flash\":[1200,960,720,480],"
                "\"pitfall\":[600,480,360,240,120],\"shock\":[480,360,240,120]}," MOVES
                ",\"hits\":[{\"row\":1,\"start\":2,\"stop\":8,\"exclude_mask\":1},"
                "{\"row\":0,\"start\":2,\"stop\":8,\"require_mask\":1},"
                "{\"row\":0,\"channel\":1,\"start\":7,\"stop\":9},"
                "{\"row\":0,\"channel\":1,\"start\":0,\"stop\":5,\"strike\":2,\"carry\":true},"
                "{\"row\":1,\"channel\":1,\"start\":5,\"stop\":7,\"strike\":2}]},"
                "{\"id\":127,\"clip\":3,\"next\":0,\"impact\":2,\"impact_from\":1,\"pose_track\":true,\"sustain\":[4,10],\"hits\":[{\"row\":1,\"start\":12,\"stop\":15}]},"
                "{\"id\":126,\"clip\":5,\"next\":0,\"grip_hits\":[[2,3],[9,1]],"
                "\"grip_slam\":{\"at\":12,\"frames\":6,\"distance\":320,\"loss\":8,\"gravity\":-0.25}},"
                "{\"id\":255,\"clip\":5,\"next\":256,\"links\":[{\"to\":1023}]},"
                "{\"id\":256,\"clip\":6,\"next\":1023,\"on_slain\":[4,8,254]},"
                "{\"id\":1023,\"clip\":7,\"next\":255,\"impact\":2,\"on_slain\":[[2,4,254],[6,8,254]]},"
                "{\"id\":253,\"clip\":8,\"next\":253,\"impact_from\":2,\"pose_track\":true},"
                "{\"id\":254,\"clip\":4,\"next\":0" FINISH);
    const char declarative[] = CONTENT(COMMON GRAPH);
    assert(send(c,declarative,sizeof declarative-1)==2 && hooks==before);
    static const char invalid_extra[] = BAD(CONTROL "\"native\":true,\"observations\":{\"joints\":[255]}," MOVES FINISH);
    assert(send(c, invalid_extra, sizeof invalid_extra-1) == 2 && hooks == before);
    static const char rage[] = BAD(CONTROL "\"callback\":true,\"encounter\":{\"attack\":7,\"defense\":1,\"enraged_attack\":31}," MOVES FINISH);
    static const char stage[] = BAD(CONTROL "\"callback\":true,\"rewards\":[{\"slot\":1,\"parts\":1,\"min_stage\":0,\"items\":[[100,1,17]]}]," MOVES FINISH);
    assert(send(c, rage, sizeof rage-1) == 2 && hooks == before);
    assert(send(c, stage, sizeof stage-1) == 2 && hooks == before);
    static const char mismatch[] = BAD(CONTROL "\"native\":true,\"observations\":{\"joints\":[1,1],\"offsets\":[[0,1,0]]}," MOVES FINISH);
    static const char outside[] = BAD(CONTROL "\"native\":true,\"observations\":{\"joints\":[1],\"offsets\":[[0,-4097,0]]}," MOVES FINISH);
    assert(send(c, mismatch, sizeof mismatch-1) == 2 && hooks == before);
    assert(send(c, outside, sizeof outside-1) == 2 && hooks == before);
    static const char too_many[] = BAD(CONTROL "\"native\":true,\"observations\":{\"joints\":["
        "0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,26,27,28,29,30,31,"
        "32,33,34,35,36,37,38,39,40,41,42,43,44,45,46,47,48]}," MOVES FINISH);
    assert(send(c, too_many, sizeof too_many-1) == 2 && hooks == before);
    assert(send(c,good,sizeof good-1)==0 && hooks>before);
    uint32_t root=LD32(base+0x1839618);
    assert(LD32(LD32(root+4*137)+4*35)==(0x40000000u | 137u<<8 | 35u));
    assert(send(c,good,sizeof good-1)==2);
    test_owner=0;
    // A plain content batch can also add a controller. Exercise the documented
    // minimum set of private resources without a native template or callback.
    const char plain[] = CONTENT("{\"id\":181,\"name\":\"Data only\",\"names\":[null,\"Fallback\"],"
            "\"resources\":[{\"slot\":0,\"path\":\"example\\\\model\"},{\"slot\":4,\"path\":\"example\\\\motion\"},"
            "{\"slot\":30,\"path\":\"example\\\\body\"},{\"slot\":32,\"path\":\"example\\\\base\"},"
            "{\"slot\":33,\"path\":\"example\\\\tune\"},{\"slot\":34,\"path\":\"example\\\\parts\"}]," GRAPH);
    assert(send(c, plain, sizeof plain - 1) == 0);
    assert(enemy_updates == 1 && enemy_destroys == 1 && reward_hooks == 1);
    monster_exchange();
    monster_ailments(c);
    // Fixed-rank shorthand shares the ordinary GU result lookup on all five ranks.
    const uint32_t quest = HEAP_BASE + 0xef1000, desc = quest + 512;
    ST32(quest + 164, desc);
    for (unsigned rank = 0; rank <= 4; ++rank) {
        Cpu probe = *c;
        ST32(desc + 44, rank);
        probe.r[0] = quest;
        probe.r[1] = 180;
        guest_call(&probe, reward_lookup);
        assert(probe.r[0]);
        const uint8_t *row = G2H(probe.r[0]);
        assert(row[6] == 20 && row[24] == 2 && row[42] == 60 && row[46] == 40 && row[50] == 255);
    }
    puts("Common monster declaration, native ownership, slot 35, contacts and rejection paths OK");
}
#include "style_module_fixture.h"
static uint32_t style_draw(unsigned op, const void *data, unsigned n, uint32_t value, float width) {
    assert(0 && "fixture stores draw arguments without drawing primitives");
    return 0;
}
static const void *style_source;
static uint32_t style_len, loaded[2];
const void *rm_style_batch(uint32_t *bytes) { *bytes = style_len; return style_source; }
static void style_batches(Cpu *c, uint32_t (*send)(Cpu *, const char *, uint32_t)) {
    uint32_t code[sizeof style_code / sizeof *style_code];
    memcpy(code, style_code, sizeof code);
    static const char other[] = "{\"id\":59272,\"weapon\":7,\"name\":\"Other\",\"details\":\"\",\"art_slots\":2}";
    assert(send(c, style_json, sizeof style_json - 1) == 2); // no code via plain register_content
    style_source = code;
    style_len = sizeof code;
    for (unsigned i = 0; i < sizeof code / sizeof *code; ++i) {
        if (i > 3 && i != 13 && i < 21) continue;
        uint32_t saved = code[i];
        code[i] = 0xffffffffu;
        assert(send(c, style_json, sizeof style_json - 1) == 1);
        code[i] = saved;
    }
    assert(send(c, other, sizeof other - 1) == 2);
    static const char invalid_slots[] = "{\"id\":59271,\"weapon\":7,\"name\":\"Guest\",\"details\":\"\",\"art_slots\":4}";
    assert(send(c, invalid_slots, sizeof invalid_slots - 1) == 2);
    code[11] = 3; // manifest weapon must match the code
    assert(send(c, style_json, sizeof style_json - 1) == 2);
    code[11] = 7;
    code[4] = 0xe3a00000; // init rejects, ID and callbacks must remain free
    assert(send(c, style_json, sizeof style_json - 1) == 2);
    code[4] = 0xe3a00001;
    assert(!gu_styles_have_hud());
    assert(!send(c, style_json, sizeof style_json - 1));
    loaded[0] = last_hle;
    assert(gu_styles_have_hud());
    assert(send(c, style_json, sizeof style_json - 1) == 2);
    // init: api->attach(game_base, init, NULL); api->attach(NULL, init, NULL); return true.
    // The second target fails at commit. Undo the first hook and leave the same ID available.
    static const uint32_t bad_hooks[] = {
        0x31534d52, 64, 108, 144,
        0xe92d4070, 0xe5904004, 0xe1a00001, 0xe24f1014, 0xe3a02000, 0xe12fff34,
        0xe3a00000, 0xe24f1024, 0xe3a02000, 0xe12fff34, 0xe3a00001, 0xe8bd8070,
        59272, 7, 0, 16, 16, 16, 16, 0, 0, 0, 0,
        76, 23, 80, 23, 84, 23, 88, 23,
    };
    int prior = hooks;
    style_source = bad_hooks;
    style_len = sizeof bad_hooks;
    assert(send(c, other, sizeof other - 1) == 1 && hooks == prior);
    assert(probe_attached == 1 && probe_removed == 1);
    style_source = code;
    style_len = sizeof code;
    code[10] = 59272;
    assert(!send(c, other, sizeof other - 1));
    loaded[1] = last_hle;
    style_source = NULL;
    style_len = 0;
}
static char rejection[256];
void rm_host_content_error(const char *reason, size_t len) {
    snprintf(rejection, sizeof rejection, "%.*s", (int)len, reason);
}
void runtime_mods_content_drain(Cpu *c, uint32_t (*send)(Cpu *, const char *, uint32_t)) {
    static char batch[RM_CONTENT_BATCH_MAX+1];
    FILE *f = fopen("sdk/runtime-mod/examples/forge-content-c/content.json", "rb");
    assert(f);
    size_t n = fread(batch, 1, sizeof batch, f);
    assert(n && n <= RM_CONTENT_BATCH_MAX && feof(f));
    fclose(f);
    assert(c && send && !outer);
    assert(send(c, "{", 1) == 2);
    assert(strstr(rejection, "batch:"));
    rejection[0] = 0;
    // Reject a free button route into a paid art before reserving the demo's style ID.
    static const char free_art[] =
        "{\"styles\":[{\"id\":60001,\"weapon\":0,\"name\":\"Bad\",\"details\":\"\",\"controller\":\"stock\",\"art_slots\":1,"
        "\"moves\":[{\"id\":1,\"button\":\"x\",\"motion\":5102,\"end\":40}],"
        "\"hunter_arts\":[{\"id\":1001,\"name\":\"Paid\",\"cost\":10,\"move_id\":1}]}]}";
    assert(send(c, free_art, sizeof free_art - 1) == 2);
    assert(*rejection && !strstr(rejection, "batch:"));
    assert(!hooks && !prev);
    if (invalid) return;
    if (full) {
        assert(send(c, batch, (uint32_t)n) == 1 && !hooks);
        assert(send(c, "{", 1) == 1 && !hooks);
        return;
    }
    style_batches(c, send);  // no ordinary batch required to bootstrap styles
    assert(send(c, batch, (uint32_t)n) == 0);
    assert(LD32(RANGE) == 0xe51ff004u && interp_owns(LD32(RANGE+4)));
    assert(send(c, batch, (uint32_t)n) == 2);
    monster_batches(c, send);
}
int main(int argc, char **argv) {
    mixed = argc > 1;
    full = mixed && !strcmp(argv[1], "full");
    invalid = mixed && !strcmp(argv[1], "invalid");
    g_modules[0] = (Module){.base=MAIN_BASE, .text_size=0x1400000};
    plat_commit(GUEST_BASE + MAIN_BASE, 0x2200000);
    plat_commit(GUEST_BASE + HEAP_BASE, 0x1000000);
    plat_commit(GUEST_BASE + HLE_HEAP, 0x400000);
    plat_commit(GUEST_BASE + STACK_BASE, 0x100000);
    ST32(MAIN_BASE + 0x18a6190 + 56, 42);
    gu_content_init();
    assert(outer && !hooks);
    args.r[0] = 123;
    args.r[13] = STACK_BASE + 0x100000;
    args.r[14] = 456;
    args.pc = outer;
    Cpu cpu = args;
    rt_dispatch(&cpu);
    assert(continued == 1 && shared == (mixed && !invalid && !full));
    assert(shared ? descriptors >= 30 : descriptors == 0);
    assert((scans > 0) == mixed);
    assert(gu_styles_have_hud() == (!invalid && !full));
    Cpu saved = cpu;
    gu_styles_update(&cpu, 0.5f);
    gu_styles_draw(&cpu, style_draw, 0, 720);  // minimized: frame callbacks still run, draws do not
    for (int i = 0; i < 2; ++i) if (loaded[i]) {
        assert(LD32(loaded[i]+132) == 0x3f000000 && !LD32(loaded[i]+136));
    }
    gu_styles_draw(&cpu, style_draw, 1280, 720);
    for (int i = 0; i < 2; ++i) if (loaded[i]) assert(LD32(loaded[i]+136) == 0x44a00000);
    assert(!memcmp(&cpu, &saved, sizeof cpu));
    if (invalid) { assert(!hooks && !prev); return 0; }
    if (shared) {
        if (argc == 3) test_slots(argv[2]);
        // An old SDK client calls the versioned Stage service directly after RM has registered.
        uint32_t reg = HEAP_BASE + 0xeff000;
        ST32(reg, 72 | (3 << 8));
        ST32(reg+8, reg+48);
        strcpy(G2H(reg+48), "Legacy map");
        cpu.r[0] = reg;
        guest_call(&cpu, LD32(stage));
        assert(!cpu.r[0]);
        cpu.r[0] = 72;
        guest_call(&cpu, LD32(stage+4));
        assert(cpu.r[0]);
        printf("Mixed SDK: %d services, %d directory reads\n", descriptors, scans);
    }
    // Two Edge levels; Branch builds its single level for all 14 infusion states.
    assert(weapons == 2 && levels == 2 + 14);
    assert(continued == 1 && prev && (full ? !hooks : hooks >= prev));
    printf("Embedded GU adapter OK (%d hooks, %d originals)\n", hooks, prev);
}
