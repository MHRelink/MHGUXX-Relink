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
static uint32_t reward_lookup, plain_methods, private_methods, ai_methods;
static uint32_t queue_hit, capture_health, hit_original, capture_original;
static unsigned gather_hooks, ground_hooks;
static unsigned enemy_updates, enemy_destroys, reward_hooks;
static uint32_t update_enemy, destroy_enemy, request_action, update_original, destroy_original, request_original;
static unsigned observed[RM_HOOK_HIT_ACCEPTED + 1];
enum { CREDIT, RATE, ACCUMULATE, REACT, LOOK, CONTACT, RECV_ACTION, RECV_SNAPSHOT, INIT_ACTOR, SEND_ACTION,
       ALLOC_NODE, RESET_NODE, EMC_EXEC, QUEUE_DAMAGE, SETTLE, TOWN_WALK, TOWN_CHANGE, TOWN_ENTER, ARC_PATH, QUEST_OPEN, PHASES };
static const uint32_t phases[PHASES] = {
    0x9dd40, 0xc0528, 0x9a34c, 0x9a828, 0xa79f8, 0x178b00, 0xcc154, 0x1f51f4, 0x6fb14, 0x1eb1e8,
    0x31b6e0, 0x3186d4, 0x82f80, 0x9d6f8, 0x97ddc, 0x6bd0fc, 0x6bdfd0, 0x6bcae8, 0x15339c, 0x3d7e90
};
static uint32_t handler[PHASES], phase_original[PHASES], chosen_group, selected_ai, ai_before, ai_after;
static unsigned requests, paints, schedules, scoped_requests, direct_packets, pose_packets;
static bool bad_reply;
static unsigned group_phase, wave_phase, handoffs;
static unsigned preflight;
static unsigned sent, acks, delivery, online, queued, interrupt, trace_carry;
static uint8_t last_packet[40];
static unsigned drove, middleware, thinking, opened, closed, removed, published, linked, released;
static uint32_t aux, node;
static const uint32_t payload[4] = {0x87654321, 0xfedcba98, 0x88, 0x70007};
static int count, hooks, prev, continued, weapons, levels;
static bool full, mixed, shared, invalid;
static int descriptors, scans;
static uint32_t stage, behavior;
static uint32_t art_count, art_previous, save_update, save_previous, style_registry;
static uint32_t style_motion;
static bool bind_motion;
static unsigned count_calls, equipped_arts;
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
    if (to && a == MAIN_BASE + 0xadb3c) { ++enemy_updates; update_enemy = to; }
    if (to && a == MAIN_BASE + 0xc9d98) { ++enemy_destroys; destroy_enemy = to; }
    for (int i=0; i<PHASES; ++i) if (a == MAIN_BASE + phases[i]) handler[i] = to;
    if (a == MAIN_BASE + 0xe79e8) art_count = to;
    if (a == MAIN_BASE + 0x3e6434) save_update = to;
    if (a == MAIN_BASE + 0x76154) request_action = to;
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
    if (target == MAIN_BASE + 0xadb3c) update_original = slot;
    if (target == MAIN_BASE + 0xc9d98) destroy_original = slot;
    for (int i=0; i<PHASES; ++i) if (target == MAIN_BASE + phases[i]) phase_original[i] = slot;
    if (target == MAIN_BASE + 0xe79e8) art_previous = slot;
    if (target == MAIN_BASE + 0x3e6434) save_previous = slot;
    if (target == MAIN_BASE + 0x76154) request_original = slot;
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
    assert(c->r[0] == LD32(STAGE_MANAGER) && (c->r[3] == 3 || c->r[3] == 1));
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
    else if (c->pc == MAIN_BASE + 0x6bff98 || c->pc == MAIN_BASE + 0x5088e0) c->r[0] = 1;
    else if (c->pc == MAIN_BASE + 0x50adfc) { assert(c->r[1] == 10); c->r[0] = 1; }
    else if (c->pc == MAIN_BASE + 0x7c8ce0) { // capture the unprefixed ARC path
        assert(!strcmp(G2H(c->r[1]), "%s"));
        ST32(c->r[0], c->r[2]);
    }
    else if (c->pc && c->pc == art_previous) { ++count_calls; c->r[0] = equipped_arts; }
    else if (c->pc && c->pc == save_previous) { ST32(c->r[0]+60, 17); c->r[0] = 1; }
    else if (c->pc == phase_original[QUEUE_DAMAGE]) { queued+=c->r[2]; c->r[0]=c->r[2]; }
    else if (c->pc == phase_original[SETTLE]) {
        const uint32_t hp=LD32(c->r[0]+5160)+880;
        ST32(hp,LD32(hp)-queued); queued=0; c->r[0]=1;
    }
    else if (c->pc == MAIN_BASE + 0x18192c) {
        assert(c->r[0] == LD32(STAGE_MANAGER) && LD32(c->r[13]) == 1);
        ST32(LD32(c->r[13]+4),0x40000000); // local floor y=2
        ST32(LD32(c->r[13]+8)+20,0x40400000); // secondary surface y=3
        c->r[0]=1;
    }
    else if (c->pc == MAIN_BASE + 0x2ffe74) {
        assert(c->r[0] == aux+2048);
        ST16(c->r[0]+12960,c->r[1]);
    }
    else if (c->pc == MAIN_BASE + 0x2ab670) {
        assert(c->r[0] == aux+2048);
        ST16(c->r[0]+9478,c->r[1]); ST16(c->r[0]+9482,c->r[2]);
    }
    else if (c->pc == MAIN_BASE + 0x6b3fc) { assert(c->r[1] == 4296); c->r[0] = 1; }
    else if (c->pc == MAIN_BASE + 0x6a960) {
        assert(c->r[3] == (group_phase == 6 ? 11 : 9) && LD32(c->r[13]) == 1);
        c->r[0] = 0;
    }
    else if (c->pc == MAIN_BASE + 0x6a4d8) {
        const uint32_t sp = c->r[13], point = LD32(sp + 24);
        assert(c->r[2] == 4296 && c->r[3] == 6 && !LD32(sp + 28));
        if (group_phase == 6) {
            assert(LD32(sp + 16) == 11 && point);
            assert(!memcmp(G2H(point), (float[]){7, 2, -9}, 12)); // y snaps to the sampled floor
        } else assert(LD32(sp + 16) == 9 && !point);
        ST16(c->r[0]+82, LD16(c->r[0]+4624+6)); ST16(c->r[0]+84,4296); ST8(c->r[0]+90,1); c->r[0]=1;
    }
    else if (c->pc == MAIN_BASE + 0x227ba8) c->r[0]=online;
    else if (c->pc == MAIN_BASE + 0x276278) c->r[0]=aux+2048;
    else if (c->pc == MAIN_BASE + 0x1070) c->r[0]=MAIN_BASE+0x1886bb8;
    else if (c->pc == MAIN_BASE + 0x890adc) c->r[0]=aux+0x5200;
    else if (c->pc == MAIN_BASE + 0xb0bb0c) c->r[0]=!strcmp(G2H(c->r[1]),"glow") ? 7 : UINT32_MAX;
    else if (c->pc == MAIN_BASE + 0xb0cab0) ST16(c->r[0]+80,c->r[2]);
    else if (c->pc == MAIN_BASE + 0x70ffc) c->r[0]=aux+800;
    else if (c->pc == MAIN_BASE + 0x7105c) c->r[0]=aux+928;
    else if (c->pc == MAIN_BASE + 0x16a4e4) c->r[0]=aux+0x5300;
    else if (c->pc == MAIN_BASE + 0x1687a8) c->r[0]=1;
    else if (c->pc == MAIN_BASE + 0x168be8) {
        ST8(c->r[0]+5,1); ST32(c->r[0]+12,c->r[2]); ST32(c->r[0]+96,0x41200000);
    }
    else if (c->pc == MAIN_BASE + 0x31b6e0) c->r[0]=node+128;
    else if (c->pc == MAIN_BASE + 0x3191a0) ST8(c->r[0]+85,c->r[1]);
    else if (c->pc == MAIN_BASE + 0x319358) ST32(c->r[0]+56,c->r[1]);
    else if (c->pc == MAIN_BASE + 0x31abac || c->pc == MAIN_BASE + 0x31aaf4) c->r[0]=1;
    else if (c->pc == phase_original[INIT_ACTOR]) { ST16(c->r[0]+29672, 123); c->r[0]=1; }
    else if (c->pc == phase_original[ALLOC_NODE]) c->r[0] = node;
    else if (c->pc == phase_original[EMC_EXEC]) c->r[0] = 0;
    else if (c->pc == MAIN_BASE + 0x8907c0) {
        assert(c->r[2]<512);
        uint32_t word=c->r[0]+272+4*(c->r[2]/32),bit=1u<<(c->r[2]%32);
        ST32(word,(LD32(word)&~bit)|(c->r[1]?bit:0));
    }
    else if (c->pc == MAIN_BASE + 0x76154) { assert(c->r[1]==3 && c->r[2]==2);
        if (c->r[3]==5) { ++interrupt; ST16(c->r[0]+29664,0x203); } else ++thinking; }
    else if (c->pc == MAIN_BASE + 0xbd184) ST8(LD32(c->r[0]+5160)+1285,c->r[1]);
    else if (c->pc == MAIN_BASE + 0x71304) c->r[0] = aux+32;
    else if (c->pc == MAIN_BASE + 0x87520 || c->pc == MAIN_BASE + 0x81640 || c->pc == MAIN_BASE + 0x2a67f4) c->r[0] = 0;
    else if (c->pc == MAIN_BASE + 0x979cc) c->r[0] = 7;
    else if (c->pc == MAIN_BASE + 0xc2f88) c->r[0] = aux+2048;
    else if (c->pc == MAIN_BASE + 0x1129214 || c->pc == MAIN_BASE + 0x1068) c->r[0] = 1;
    else if (c->pc == MAIN_BASE + 0x276748) c->r[0] = c->r[1]==1 ? aux+2048 : 0;
    else if (c->pc == MAIN_BASE + 0x31b16c) c->r[0] = c->r[1]==5 ? node+128 : node;
    else if (c->pc == MAIN_BASE + 0x1000) ST32(LD32(c->r[0]+5160)+23864, 4);
    else if (c->pc == MAIN_BASE + 0x1004) c->r[0] = aux+1600;
    else if (c->pc == MAIN_BASE + 0x1008) c->r[0] = aux+1700;
    else if (c->pc == MAIN_BASE + 0x100c) {
        assert(c->r[1] == MAIN_BASE+0x2125210 && c->r[3] == 1);
        assert(!strcmp(G2H(c->r[2]), "player\\mot\\h"));
        c->r[0] = aux+1700;
    }
    else if (c->pc == MAIN_BASE + 0x957400) {
        assert(c->r[0] == aux+2048 && c->r[1] == aux+1700 && c->r[2] == 15);
        if (bind_motion) ST32(c->r[0]+3844+4*c->r[2], c->r[1]);
    }
    else if (c->pc == MAIN_BASE + 0x7dc2c) {
        if (c->r[3] == 1) { c->r[0] = 0; return; } // GU refuses a replacement without closing the old hit.
        assert(c->r[1] == 1 && c->r[2] == 0 && c->r[3] == (opened ? 0x802 : 5));
        uint32_t hit = LD32(c->r[0]+5160)+2456+184;
        ST8(hit+5,1); ST16(hit+52,42+opened); ST32(hit+96,0x41200000); ++opened; c->r[0]=1;
    }
    else if (c->pc == MAIN_BASE + 0x7e048) {
        uint32_t hit = LD32(c->r[0]+5160)+2456+184;
        assert(c->r[1]==1 && LD32(hit+96)==0x41a00000 && LD16(hit+56)==55 && LD8(hit+58)==9);
        ST8(hit+5,0); ++closed;
    }
    else if (c->pc == MAIN_BASE + 0xc2100) {
        uint32_t st = LD32(c->r[0]+5160);
        assert(c->r[2]==4 && LD32(c->r[13])==4);
        ST8(st+23599,4); ST32(st+23600,c->r[1]); ST32(c->r[0]+48,c->r[1]); ++linked;
    }
    else if (c->pc == MAIN_BASE + 0xc21b0) { ST8(LD32(c->r[0]+5160)+23599,0); ++released; }
    else if (c->pc == MAIN_BASE + 0xc47f68) { assert(c->r[1]==aux+1700 && c->r[2]==2); c->r[0]=0; }
    else if (c->pc == MAIN_BASE + 0xc47dc8) ST32(aux+1828,c->r[1]);
    else if (c->pc == MAIN_BASE + 0xc47dec) ST32(aux+1800,c->r[1]);
    else if (c->pc == MAIN_BASE + 0xc473c0) { assert(LD32(aux+1800)==1 && LD32(c->r[2]+60)==0x3f800000); c->r[0]=1; }
    else if (c->pc == MAIN_BASE + 0xc482a0) ++removed;
    else if (c->pc == hit_original) {
        assert(c->r[3] == 81 && LD32(c->r[13]+4) == 42);
        c->r[0] = LD32(c->r[13]);
    }
    else if (c->pc == update_original || c->pc == destroy_original) c->r[0] = 0;
    else if (c->pc == request_original) { chosen_group = c->r[1]; c->r[0] = c->r[2]; }
    else if (c->pc == MAIN_BASE + 0xc0908) ++paints;
    else if (c->pc == MAIN_BASE + 0xb49e54 && c->r[0] == aux+1700) {
        if (c->r[1] != 127 && c->r[1] != 255) c->r[0] = 0;
    }
    else if (c->pc == MAIN_BASE + 0xb49e54) assert(c->r[1] == 1 || c->r[1] == 2); // one stub motion per bank
    else if (c->pc == MAIN_BASE + 0x7e084 || c->pc == MAIN_BASE + 0xaff40 || c->pc == MAIN_BASE + 0xb0870) c->r[0] = 1;
    else if (c->pc == MAIN_BASE + 0x227b3c) assert(c->r[1] == 68);
    else if (c->pc == MAIN_BASE + 0x49694) c->r[0] = 2;
    else if (c->pc == MAIN_BASE + 0x1f00f8) {
        uint32_t pkt = c->r[1];
        if (!memcmp(G2H(pkt+8),"MRX1",4)) {
            assert(LD8(pkt+1)==2 && LD8(pkt+38)==1 && LD8(pkt+39)==2 && LD32(pkt+32)==721);
            if (LD8(pkt+15)&0x80) ++acks;
            else { ++sent; memcpy(last_packet,G2H(pkt),40); }
            c->r[0]=1; return;
        }
        if (LD16(pkt+12)==184) {
            assert(!memcmp(G2H(pkt+16), payload, sizeof payload)); ++published; c->r[0]=1; return;
        }
        assert(LD8(pkt+1) == 2 && LD8(pkt+3) == 9 && LD16(pkt+12) == 182);
        if (LD32(pkt+20) == 0x9e000000u) {
            ++direct_packets;
            assert(LD32(pkt+16) == 0x30000 + direct_packets && LD32(pkt+24) == 0x80000001u && LD32(pkt+28) == 42);
        } else {
            ++pose_packets;
            assert(LD32(pkt+20) == 0x380);
        }
        c->r[0] = 1;
    }
    else if (c->pc == MAIN_BASE + 0xafbbc || c->pc == MAIN_BASE + 0x106f964) c->r[0] = 1;
    else if (c->pc == MAIN_BASE + 0x82510) ++schedules;
    else if (c->pc == MAIN_BASE + 0xa3c94) {
        uint32_t bits = LD32(c->r[0]+5160)+948;
        ST16(bits, LD16(bits) | c->r[1]);
    }
    else if (c->pc == MAIN_BASE + 0x9d458) {
        uint32_t bits = LD32(c->r[0]+5160)+23742;
        ST8(bits, LD8(bits) | (1u << c->r[1]));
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
            assert((!strcmp(G2H(name), "uEm180_00") || !strcmp(G2H(name), "uEm181_00") ||
                    !strcmp(G2H(name), "uEm182_00") || !strcmp(G2H(name), "uEm183_00") || !strcmp(G2H(name), "uEm184_00") ||
                    !strcmp(G2H(name), "uEm186_00") || !strcmp(G2H(name), "uEm187_00")) && c->r[3] == 0x10000);
            if (!strcmp(G2H(name), "uEm181_00")) plain_methods = LD32(storage + 32);
            if (!strcmp(G2H(name), "uEm182_00")) private_methods = LD32(storage + 32);
            if (!strcmp(G2H(name), "uEm183_00")) ai_methods = LD32(storage + 32);
            ST32(storage+4, name);
            return;
        }
        assert(mixed && !full && hooks && !shared);
        ST32(storage+4, name);
        assert(LD32(storage+36) != 0);
        if (!strcmp(G2H(name), "mhgu::StyleRegistryV4")) {
            assert(!style_registry && LD32(storage+32) == 0x34475253); // SRG4
            style_registry = LD32(storage+36);
        }
        if (!strcmp(G2H(name), "mhgu::Stage")) {
            assert(!stage && LD32(storage+32) == 0x32475453); // STG2
            stage = LD32(storage+36);
        }
        if (!strcmp(G2H(name), "mhgu::MonsterBehaviorV3")) {
            assert(!behavior && LD32(storage+32)==0x3342484d);
            behavior = LD32(LD32(storage+36));
        }
        ++descriptors;
    }
    // The great sword adapter clones the base constructor's vtable before adding level queries.
    else if (c->pc == MAIN_BASE + 0xf5630) { ST32(c->r[0], MAIN_BASE + 0x1500000); ++weapons; }
    else if (c->pc == MAIN_BASE + 0xf6f80) ++levels;
    else if (c->pc >= HLE_BASE && (c->pc-HLE_BASE)/16 < count) callbacks[(c->pc-HLE_BASE)/16](c);
    else {
        for (int i=0; i<PHASES; ++i) if (c->pc && c->pc == phase_original[i]) {
            if (i == RATE) ST32(LD32(c->r[0]+5160)+900, 0x3fc00000); // GU resets to 1.5
            c->r[0] = 1;
            return;
        }
        FATAL("unexpected guest call %x lr=%x\n", c->pc, c->r[14]);
    }
}
void guest_call(Cpu *c, uint32_t pc) {
    uint32_t lr = c->r[14];
    c->r[14] = 0;
    c->pc = pc;
    rt_dispatch(c);
    c->r[14] = lr;
}
// Guest serde, species preflight and factory setup run against synthetic actors and motion data.
static uint32_t test_owner;
static const char *town_owner = "one";
int rm_host_town_key(const char *local, uint32_t len, char key[96], bool npc) {
    if (npc || len != 4 || memcmp(local, "port", len)) return 0;
    return snprintf(key, 96, "%s/port", town_owner);
}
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
static void drive_ops(RmMonsterOpFn call, void *ctx, bool local, bool alive) {
    RmMonsterOpV1 q;
#define OP(k,s,...) (q=(RmMonsterOpV1){.size=sizeof q,.version=1,.op=RM_MOP_##k,.slot=(s),__VA_ARGS__},call(ctx,&q,NULL,0))
#define PLAN(k,s,text) (q=(RmMonsterOpV1){.size=sizeof q,.version=1,.op=RM_MOP_##k,.slot=(s)},call(ctx,&q,text,sizeof(text)-1))
    if (group_phase) {
        switch (group_phase) {
        case 1:
            assert(!OP(GROUP,1,.args={0,3}) && !OP(GROUP_STATE,1,) && q.result[3]);
            assert(!OP(CONTEXT,3,) && q.result[0]==901 && !OP(ROSTER,1,) && q.result[0]==187);
            assert(!OP(WAVE,0,.args={4296,6,1}) && q.result[1]==1 && q.result[3]==14);
            assert(OP(WAVE,0,.args={4296,6,1}));
            break;
        case 2:
            assert(OP(GROUP,1,.args={1,0,187,1}) && !OP(GROUP,1,.args={1,0,187,0}));
            break;
        case 3:
            assert(!OP(GROUP_STATE,0,) && q.result[1]==380 && !OP(GROUP_STATE,1,) && q.result[0]==2);
            break;
        case 4:
            assert(OP(GROUP_STATE,0,));
            break;
        case 6:
            assert(OP(WAVE,2,.args={4296,6,1},.values={7,131,-9}));
            assert(!OP(WAVE,2,.args={4296,6,1},.values={7,130,-9}) && q.result[1]==1 && q.result[3]==15);
            break;
        }
        return;
    }
    if (online && local && trace_carry) {
        assert(!OP(CARRY,2,.args={1},.values={0,0,0,50}) && q.result[0]==1 && q.result[1]);
        assert(OP(CARRY,2,.args={1},.values={0,0,0,50}));
        assert(!OP(CARRY,2,.args={2}) && q.result[0]==2);
        assert(!OP(CARRY,2,.args={3}) && !q.result[0] && !q.result[2]);
        assert(!OP(CARRY,1,.args={1},.values={0,0,0,50}) && q.result[2] && !q.result[1]);
        assert(OP(CARRY,1,.args={2}) && !OP(CARRY,1,.args={3}));
        assert(OP(EXCHANGE,8,) && OP(EXCHANGE,1,.args={2}));
        assert(!OP(EXCHANGE,1,.args={255,77,88,99}) && q.result[1]==2 && q.result[2]==2);
        assert(OP(EXCHANGE,1,.args={1,77,88,99}));
        trace_carry=0;
    }
    if (!local) { assert(OP(SET_RAGE,0,.args={1}) && PLAN(PROFILE,2,"")); return; }
    if (!alive) {
        if (!bad_reply) {
            q=(RmMonsterOpV1){.size=sizeof q,.version=1,.op=RM_MOP_NODE,.slot=7,.args={18,2},.values={1,2,3,40,20}};
            const char table[]="[[100,1,1]]";
            assert(!call(ctx,&q,table,sizeof table-1) && q.result[0]==2);
            assert(!OP(NODE_STATE,7,.args={2,0}) && q.result[0] && !OP(NODE_CLOSE,7,));
        }
        assert(!OP(FINISH_SLAIN,0,) && q.result[0]==!bad_reply);
        assert((OP(CARVE_VOLUME,0,.values={1,2,3,4}) != 0) == bad_reply);
        return;
    }
    ++drove;
    if (drove==1) {
        assert(!OP(SPECIES,43,) && q.result[0] && !q.result[2]);
        assert(!OP(SPECIES,184,) && q.result[1] && !q.result[2]);
        assert(!OP(SPECIES,185,) && q.result[2]);
        assert(!OP(RECORD,184,) && !q.result[2] && OP(RECORD,185,));
        assert(!OP(SIGHT,0,) && q.result[0]==33 && q.data[0]==20);
        assert(!OP(RECOGNITION,0,) && q.data[0]==50);
        assert(!OP(PITFALL,0,) && q.result[0]==2 && q.data[0]==80);
        assert(!OP(RESTORE_DETECTION,1,) && OP(RESTORE_DETECTION,2,));
        assert(!OP(TARGET,0,) && q.result[0]==7 && q.result[1] && q.result[2]==2);
        assert(!OP(RESTART_AILMENT,0,) && q.data[0]==60);
        assert(!OP(SET_RAGE,0,.args={1}) && !OP(EXTEND_RAGE,0,.values={40}));
        assert(!OP(RAGE,0,) && q.result[0]==1 && q.data[0]==40);
        assert(OP(SET_RAGE,0,.args={2}) && OP(EXTEND_RAGE,0,.values={7201}));
        assert(!OP(SET_RAGE,0,) && !OP(SET_RAGE,1,) && OP(EXTEND_RAGE,0,.values={10}));
        assert(!OP(SET_RAGE,1,.args={1},.values={80}) && !OP(RAGE,0,) && q.result[1] && q.data[0]==80);
        assert(OP(MOTION_POSE,0,.values={1000001}) && OP(MOTION_SEQUENCE,0,.args={90}));
        assert(OP(OPEN_CHANNEL,2,) && OP(OPEN_CHANNEL,1,.args={1}));
        assert(OP(OPEN_CHANNEL,1,.args={0,3}) && OP(EXTEND_CHANNEL,1,.values={5}));
        assert(!OP(OPEN_CHANNEL,1,.args={0,1},.values={3}) && q.result[0]==42);
        assert(OP(OPEN_CHANNEL,1,.args={0,0}));
        assert(!OP(OPEN_CHANNEL,1,.args={0,3}) && q.result[0]==42);
        assert(!OP(EXTEND_CHANNEL,1,.values={20}) && !OP(CHANNEL_HIT,1,.args={55,9}) && !OP(CLOSE_CHANNEL,1,));
        assert(OP(FOLLOW_JOINT,1,.args={43,0,99,4}) && !OP(FOLLOW_JOINT,1,.args={43,0,0,4}));
        assert(!OP(RELEASE_PARENT,0,) && OP(RELEASE_PARENT,0,));
        assert(!OP(COLLISION_ADD,3,.args={0,1}) && OP(COLLISION_ADD,3,.args={0,1}));
        assert(!OP(COLLISION_ENABLE,3,.args={1}) && !OP(COLLISION_MATRIX,3,.values={[0]=1,[5]=1,[10]=1,[15]=1}));
        assert(!OP(COLLISION_ENABLE,3,) && !OP(COLLISION_REMOVE,3,) && OP(COLLISION_REMOVE,3,));
        assert(!OP(COLLISION_ADD,3,.args={0,1}));
        assert(!OP(MOTION_POSE,1,.args={123},.values={20,30,40}));
        assert(!OP(RESTART_SEQUENCE,0,) && !OP(MOTION_SEQUENCE,0,) && q.result[1]==3);
        assert(PLAN(PROFILE,0,"[{\"then\":{\"replace\":99}}]"));
        assert(!PLAN(PROFILE,0,"[{\"slot\":1,\"then\":\"block\"}]"));
        assert(!PLAN(PROFILE,1,"[{\"slot\":1,\"then\":\"block\"}]"));
        assert(PLAN(PROFILE,0,"[{\"then\":\"block\"}]"));
        assert(!PLAN(PROGRAM,0,"{\"entries\":[{\"kind\":0,\"trigger\":[3,4],\"start_pc\":0,\"len\":1}],\"code\":[18]}"));
        assert(PLAN(OVERLAY,0,"[{\"table\":0,\"index\":1,\"bytes\":[0,3,6,255]}]"));
        assert(!PLAN(OVERLAY,0,"[{\"table\":0,\"index\":1,\"bytes\":[0,3,2,255]}]"));
    } else if (drove==2) {
        assert(!OP(CONTEXT,0,) && q.result[0]==382 && q.result[1]==500 && q.result[3]==20);
        assert(!OP(MOTION,0,) && OP(MOTION,2,));
        assert(!OP(TRACE,0,.args={RM_TRACE_DEFAULT_LAYERS},.values={0,10,0,0,-10,0}) && q.result[1]==16 && q.data[3]==.5f);
        assert(OP(TRACE,3,.args={RM_TRACE_DEFAULT_LAYERS},.values={0,10,0,0,-10,0}));
        assert(!OP(GROUND,0,.values={0,10,0}) && q.result[2] && q.data[0]==2 && q.data[1]==3);
        assert(!OP(JOINT,4,) && q.data[2]==6 && !OP(JOINT,4,.args={4}) && q.data[2]==6);
        assert(!OP(RIDING,2,.args={10,5,20}) && q.data[0]==10 && OP(RIDING,2,.args={21,5,20}));
        assert(!OP(CONTEXT,5,) && q.result[0] && !OP(CONTEXT,6,.args={7}) && OP(CONTEXT,6,.args={8}));
        assert(!OP(RIDING,1,.args={12}) && q.result[0]==12 && OP(RIDING,3,));
        assert(!OP(CONTEXT,7,) && q.result[0]==12 && !OP(CONTEXT,8,));
        assert(!OP(PLAY,0,.args={1,2}) && !OP(SPEED,1,) && !OP(SPEED,0,.values={1}));
        assert(OP(JOINT,255,) && OP(JOINT,0,.args={5}));
        assert(!OP(DRAW,100,.args={1,1}) && q.result[0]==1);
        assert(!OP(DRAW,3,.args={2,0x30,0x20}) && q.result[0]==0x20);
        assert(!OP(DRAW,511,.args={1,1}) && OP(DRAW,512,.args={1,1}));
        assert(OP(DRAW,16,.args={2}) && OP(DRAW,3,.args={2,2,4}));
        assert(!OP(RESOURCE,184,) && q.result[1] && q.result[3]<=118);
        assert(!OP(TRANSITION,0,.args={3,2,1}) && q.result[0]);
        assert(OP(TRANSITION,1,.args={11,1,1}) && OP(TRANSITION,1,.args={3,126,1}));
        assert(OP(TRANSITION,1,.args={3,2,2}) && OP(TRANSITION,2,.args={3,2,0}));
        assert(OP(WORLD_CREATE,32,) && OP(WORLD_CREATE,2,.args={1}) && OP(WORLD_CREATE,2,.args={0,0,0,8}));
        assert(!OP(WORLD_STATE,0,) && !q.result[0] && OP(WORLD_CANCEL,0,));
        assert(OP(PLAY,0,.args={1,90}) && OP(SPEED,0,.values={10}) && OP(INITIALIZE,0,));
        assert(OP(CONTROL,1,) && OP(GROUP,17,) && OP(NODE_STATE,0,) && OP(NODE_CLOSE,8,));
        assert(!PLAN(MATERIAL,2,"glow") && q.result[0]==7 && !q.result[1]);
        q=(RmMonsterOpV1){.size=sizeof q,.version=1,.op=RM_MOP_MATERIAL,.slot=2,.args={1}};
        assert(!call(ctx,&q,"glow",4) && q.result[1]==1 && PLAN(MATERIAL,2,"missing"));
        assert(!OP(WORLD_CREATE,0,.values={10,20,30,1}));
        uint32_t id=q.result[0];
        assert(id && !OP(WORLD_STATE,0,) && q.result[0]==id && q.result[2]);
        assert(OP(WORLD_UPDATE,0,.args={id+1}) && !OP(WORLD_UPDATE,0,.args={id,2},.values={21}));
        assert(!OP(WORLD_UPDATE,0,.args={id,0},.values={2,3,4}) && !OP(WORLD_CANCEL,0,.args={id}));
        assert(!OP(WORLD_STATE,0,) && !q.result[0]);
        assert(!OP(TRANSITION,2,.args={3,2,1}) && q.result[2]==1 && q.result[3]==0x302);
        assert(OP(TRANSITION,1,.args={3,2,1}));
        assert(!OP(METER,0,.args={1,10},.values={1,120}) && OP(METER,16,));
        assert(!OP(METER,0,.args={2,10}) && q.result[2] && q.data[1]==120);
        assert(OP(HOOK_GATE,44,) && !OP(HOOK_GATE,51,) && !OP(HOOK_GATE,51,.args={1}));
        assert(OP(RESTART_AILMENT,0,) && OP(MOTION_POSE,1,));
        assert(!PLAN(PROFILE,1,"[{\"slot\":1,\"then\":{\"replace\":2}}]"));
        assert(!PLAN(PROGRAM,1,"{\"entries\":[{\"kind\":0,\"trigger\":[3,5],\"start_pc\":0,\"len\":1}],\"code\":[18]}"));
        assert(!PLAN(OVERLAY,1,"[{\"table\":0,\"index\":1,\"bytes\":[255]}]"));
        assert(!OP(FOLLOW_JOINT,1,.args={43,0,0,4}));
    } else if (drove==3) {
        assert(observed[RM_HOOK_METER_CHANGE]==1 && !OP(METER,0,.args={3}) && OP(METER,0,));
        assert(!OP(PROFILE,2,) && OP(PROFILE,2,) && !OP(PROGRAM,2,) && !OP(OVERLAY,2,));
        // Six versions are already retained. A cached version still works at the limit.
        for (int i=0; i<=26; ++i) {
            char text[64];
            int n = snprintf(text,sizeof text,"[{\"priority\":%d,\"then\":\"block\"}]",i);
            q=(RmMonsterOpV1){.size=sizeof q,.version=1,.op=RM_MOP_PROFILE,.slot=1};
            assert((call(ctx,&q,text,n)!=0)==(i==26));
        }
        assert(!PLAN(PROFILE,1,"[{\"slot\":1,\"then\":\"block\"}]") && !OP(PROFILE,2,));
    } else if (drove==4 && behavior) {
        assert(OP(PROGRAM,2,));
        assert(PLAN(PROGRAM,1,"{\"entries\":[{\"kind\":0,\"trigger\":[3,5],\"start_pc\":0,\"len\":1}],\"code\":[16]}"));
    }
#undef OP
#undef PLAN
}
int rm_monster_hook_scoped(uint32_t owner, RmMonsterHookV1 *event, RmMonsterOpFn call, void *ctx) {
    assert(event->size == sizeof *event && event->event && event->event <= RM_HOOK_HIT_ACCEPTED);
    uint32_t *a = event->args, *r = event->result;
    if (owner == 10) {
        assert(event->event == RM_HOOK_AI_BEFORE || event->event == RM_HOOK_AI_AFTER);
        ++middleware;
        if (a[1] == 12) { r[0] = 1; return 1; }
        return 0;
    }
    if (event->species == 4296) {
        const unsigned expected[] = {0,2,0,1,0,2}; // veto, successful retry, duplicate ID
        assert(owner==7 && event->event==RM_HOOK_BATCH_RESULT && preflight<6);
        assert(a[0]==expected[preflight] && a[1]==(preflight>=3 ? 2 : 0));
        r[0]=(preflight++==0);
        return 1;
    }
    if (event->species == 186) {
        assert(owner==7 && event->event==RM_HOOK_DRIVE);
        RmMonsterOpV1 q={.size=sizeof q,.version=1,.op=RM_MOP_CONTROL,.slot=1};
        if (handoffs) {
            q.op=RM_MOP_TRANSITION; q.slot=0;
            assert(!call(ctx,&q,NULL,0)); // direct control survived the previous update
            q.op=RM_MOP_CONTROL; q.slot=0;
            assert(!call(ctx,&q,NULL,0) && !q.result[0]);
            q.op=RM_MOP_TRANSITION;
            assert(call(ctx,&q,NULL,0)); // graph owns actions again
            q.op=RM_MOP_CONTROL; q.slot=1;
        }
        assert(!call(ctx,&q,NULL,0) && q.result[0]); ++handoffs;
        return 0;
    }
    if (event->species == 187) {
        assert(owner==7);
        if (event->event==RM_HOOK_DRIVE) drive_ops(call,ctx,a[0],event->hp!=0);
        else if (event->event==RM_HOOK_WAVE_RESULT) {
            assert(a[2]==4296 && (a[3]&65535)==14 && a[1]==wave_phase+1); ++wave_phase;
        } else assert(event->event==RM_HOOK_GROUP_CHANGE && a[0]==1 && (group_phase!=4 || a[2]==4));
        return 0;
    }
    if (event->species == 184) {
        assert(owner==7 && call);
        ++observed[event->event];
        RmMonsterOpV1 q = {.size=sizeof q,.version=1,.op=RM_MOP_ACTION,.slot=9};
        switch (event->event) {
        case RM_HOOK_BATCH_RESULT:
            assert(a[0] <= 1 && a[1] == a[0]*2 && a[3]<=118);
            return 0;
        case RM_HOOK_MODEL_READY: case RM_HOOK_HUNT_RESULT: case RM_HOOK_RIDE: return 0;
        case RM_HOOK_BEFORE_DAMAGE: assert(a[0]==2 && a[3]==255); r[0]=a[1]==12 ? 7 : 0; break;
        case RM_HOOK_HIT_ACCEPTED: assert(a[0]==2 && a[1]==255 && a[2]==7); return 0;
        case RM_HOOK_DAMAGE_RESULT: assert(a[0]==0xff02 && a[1]==2 && a[2]==14 && a[3]==14); return 0;
        case RM_HOOK_CAPTURE_CHECK: r[0]=bad_reply?80:60; break;
        case RM_HOOK_EXCHANGE: assert((a[0]&65535)==0x101 && a[1]==77 && a[2]==88 && a[3]==99); r[0]=!bad_reply; break;
        case RM_HOOK_EXCHANGE_RESULT: assert((a[0]&65535)==0x101); delivery=a[1]+1; return 0;
        case RM_HOOK_METER_CHANGE:
            assert(a[0]==0 && a[1]==1 && a[2]==0 && a[3]==10); return 0;
        case RM_HOOK_CREATE:
            assert(!drove && !call(ctx,&q,NULL,0) && q.result[0]==123 && q.result[1]==0x4b4cca19u && q.result[2]==0x701 && q.result[3]==20);
            q.op = RM_MOP_SET_RAGE; assert(call(ctx,&q,NULL,0));
            q.op = RM_MOP_INITIALIZE; q.args[0]=400;
            assert(call(ctx,&q,NULL,0)); // cannot reset a wounded actor
            q.slot=1; assert(!call(ctx,&q,NULL,0));
            q.op = RM_MOP_CONTEXT; q.slot=0; assert(!call(ctx,&q,NULL,0) && q.result[2]==400);
            break;
        case RM_HOOK_DRIVE: drive_ops(call,ctx,a[0],event->hp!=0); break;
        case RM_HOOK_THINK: r[0]=2; r[1]=drove==1 ? 2 : 99; break;
        case RM_HOOK_EMC:
            q.op=RM_MOP_EMC; assert(!call(ctx,&q,NULL,0) && q.result[1]==1 && q.result[2]==0x302);
            r[0]=5; break;
        case RM_HOOK_CODEC_PACK: case RM_HOOK_CODEC_PUBLISH:
            if (bad_reply) return 0;
            if (event->event==RM_HOOK_CODEC_PACK) assert(event->action==0x302 && a[1]==0x303);
            memcpy(r,payload,sizeof payload); break;
        case RM_HOOK_CODEC_CHECK: case RM_HOOK_CODEC_VALIDATE:
            assert(!memcmp(a,payload,sizeof payload));
            r[0]=!bad_reply; r[1]=a[3]&65535; break;
        case RM_HOOK_CODEC_RECEIVE: case RM_HOOK_CODEC_UNPACK:
            assert(!bad_reply && !memcmp(a,payload,sizeof payload)); break;
        default: assert(0);
        }
        return 1;
    }
    if (owner == 9) {
        assert(event->event == RM_HOOK_REQUEST && event->species == 43);
        ++scoped_requests;
        return 0;
    }
    if (owner == 8 && (event->species & 255) == 43) {
        assert(event->event == RM_HOOK_REQUEST);
        ++requests;
        r[0] = a[0] == 3 ? 2 : 3;
        r[1] = a[1] == 2 ? 7 : 12;
        r[2] = 7;
        return 1;
    }
    if (event->event >= RM_HOOK_HUNTER_HIT || event->event == RM_HOOK_UNPACK || event->event == RM_HOOK_RECEIVE) {
        assert(owner == 7 && (event->species == 182 || event->species == 183));
        ++observed[event->event];
        switch (event->event) {
        case RM_HOOK_AI_SET: assert(a[1] == 2); ai_before = a[0]; r[0] = selected_ai; break;
        case RM_HOOK_AI_BEFORE: if (a[1] != 5) return 0; r[0] = 1; break;
        case RM_HOOK_AI_AFTER:
            ai_after = a[2];
            if (a[1] != 5) return 0;
            assert(a[2] == 1); r[0] = r[1] = 2; break;
        case RM_HOOK_EMC:
            assert(!a[0] && !a[1] && a[2] == 1 && a[3] == 0x302);
            r[0] = bad_reply ? 4 : 1; r[1] = 3; break;
        case RM_HOOK_PART_STATE:
            r[0] = bad_reply ? 8 : 2; r[1] = 4; r[2] = 0x20; r[3] = 2; break;
        case RM_HOOK_COLLISION: r[0] = 1; r[1] = bad_reply ? 4 : 3; r[2] = 1; break;
        case RM_HOOK_PAINT_APPLY: r[0] = bad_reply ? 2 : 1; break;
        case RM_HOOK_CREDIT: assert(a[0] == (a[2] ? 255 : 2) && a[1] == 31 && a[3] == 19); break;
        case RM_HOOK_ATTACK_BONUS: assert(a[0] == 1500); r[0] = bad_reply ? 30001 : (uint32_t)-250; break;
        case RM_HOOK_HUNTER_HIT: {
            RmMonsterOpV1 q={.size=sizeof q,.version=1,.op=RM_MOP_HIT};
            assert(!call(ctx,&q,NULL,0) && q.result[0]==4 && q.result[1]==5 && q.result[2]==600 && q.data[0]==2.5f && q.data[3]==40);
            }
            assert(a[0] == 0xfffd0502u && a[1] == 0x280010 && a[2] == 0x40003 && a[3] == 0x12340902);
            r[0] = 7; r[1] = bad_reply ? 32768 : 23; r[2] = 24; r[3] = 5; break;
        case RM_HOOK_BEFORE_AILMENTS:
            assert(a[0] == 10 && a[1] == 20 && a[2] == 30 && a[3] == 40);
            r[0] = 7; r[1] = 6; r[2] = 90; r[3] = bad_reply ? 32768 : 5; break;
        case RM_HOOK_AILMENT_METER:
            assert(a[0] == 1 && a[1] == 20 && a[2] == 50); r[0] = bad_reply ? 32768 : 25; break;
        case RM_HOOK_RESOLVE_REACTION:
            assert(a[0] == 3 && a[1] == 2); r[0] = 14; r[1] = 4; r[2] = bad_reply ? 255 : 5; break;
        case RM_HOOK_BEFORE_LOOK: r[0] = 2; r[1] = bad_reply; r[2] = 0x1234; break;
        case RM_HOOK_SNAPSHOT:
            assert(a[0] == 3 && !a[1] && !a[2]);
            r[0] = 0x80000001u; r[1] = 42; return observed[RM_HOOK_SNAPSHOT] < 3;
        case RM_HOOK_CHECK_ACTION: case RM_HOOK_CHECK_SNAPSHOT:
            assert(a[3] == 42); r[0] = !bad_reply; break;
        case RM_HOOK_RECEIVE: case RM_HOOK_UNPACK: assert(!bad_reply && a[3] == 42); break;
        default: assert(0);
        }
        return 1;
    }
    if (event->species == 43) {
        assert(owner == 7 && event->hp == 382);
        ++observed[event->event];
        if (event->event == RM_HOOK_AREA) assert(event->args[0] == 1 && event->args[1] == 255);
        if (event->event != RM_HOOK_REQUEST) return 0;
        event->result[0] = 2;
        event->result[1] = event->args[1] + 1;
        return 1;
    }
    if (event->event == RM_HOOK_PREDICATE) {
        assert(owner == 7 && event->species == 183 && event->args[0] == 3 && event->args[1] == 5);
        ++observed[event->event];
        event->result[0] = 1;
        return 1;
    }
    if (owner == 7 && event->event == RM_HOOK_BUILDUP) {
        assert(event->species == 180 && event->hp == 382 && event->args[3] == 81);
        if (event->args[0] == 15) {
            event->result[0] = event->args[1] == 10 ? 17 : UINT32_MAX;
            return 1;
        }
        return 0;
    }
    if (owner == 7 && event->event == RM_HOOK_DEATH) {
        assert(event->species == 182 && event->hp == 382);
        event->result[0] = 1;
        return 1;
    }
    if (owner == 7 && event->event == RM_HOOK_QUERY) {
        assert(event->species == 182 && event->args[0] == 5);
        event->result[0] = 42;
        return 1;
    }
    if (owner != 7 || event->event != RM_HOOK_REQUEST) return 0;
    event->species = 0;
    event->result[3] = event->args[1] + 1;
    return 1;
}
static void monster_exchange(void) {
    const uint32_t addr = HEAP_BASE + 0xef0000;
    RmMonsterHookV1 event = {.size = sizeof event, .event = RM_HOOK_REQUEST, .species = 180, .args = {0, 41}};
    Cpu msg = {0};
    msg.r[1] = addr;
    msg.r[2] = sizeof event;
    memcpy(G2H(addr), &event, sizeof event);
    msg.r[0] = 8;
    monster_service(&msg);
    assert(msg.r[0] == RM_MONSTER_DEFAULT && !LD32(addr + 60));
    msg.r[0] = 7;
    monster_service(&msg);
    assert(msg.r[0] == 1 && LD32(addr + 60) == 42 && LD32(addr + 8) == 180);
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
static uint32_t invoke(Cpu *c, uint32_t fn, uint32_t a, uint32_t b, uint32_t d, uint32_t e, uint32_t f) {
    assert(fn);
    Cpu p = *c;
    p.r[0] = a; p.r[1] = b; p.r[2] = d; p.r[3] = e;
    p.r[13] -= 16;
    ST32(p.r[13], f); ST32(p.r[13]+4, 0);
    guest_call(&p, fn);
    return p.r[0];
}
static void monster_events(Cpu *c, uint32_t actor) {
    assert(update_enemy && destroy_enemy && request_action && update_original && destroy_original && request_original);
    ST32(actor + 46576, 43);
    for (int i = 0; i < 3; ++i) {
        ST32(actor + 29728, i != 0);
        ST32(actor + 4180, i ? 255 : 1);
        Cpu p = *c;
        p.r[0] = actor;
        guest_call(&p, update_enemy);
    }
    assert(observed[RM_HOOK_SPAWN] == 1 && observed[RM_HOOK_TICK] == 3 && observed[RM_HOOK_AREA] == 1);
    assert(observed[RM_HOOK_AUTHORITY] == 2);
    // Allowed, undeclared and forced choices; finally a profile with an RM predicate.
    const unsigned cases[][4] = {{43,1,0,2}, {43,3,0,3}, {43,1,1,1}, {183,1,0,2}};
    for (unsigned i = 0; i < sizeof cases / sizeof cases[0]; ++i) {
        ST32(actor + 46576, cases[i][0]);
        assert(invoke(c, request_action, actor, 3, cases[i][1], cases[i][2], 0) == cases[i][3]);
    }
    assert(observed[RM_HOOK_REQUEST] == 2 && observed[RM_HOOK_PREDICATE] == 1);
    ST32(actor + 46576, 43);
    Cpu p = *c;
    p.r[0] = actor;
    guest_call(&p, destroy_enemy);
    assert(observed[RM_HOOK_DESTROY] == 1);
    // Both observers see group 3. The higher-priority invalid answer delegates to owner 7.
    assert(requests == 2);
    assert(invoke(c, request_action, actor, 3, 2, 0, 0) == 7 && chosen_group == 3);
    assert(invoke(c, request_action, actor, 1, 2, 0, 0) == 7 && chosen_group == 7);
    assert(invoke(c, request_action, actor, 1, 3, 0, 0) == 3 && chosen_group == 1);
    assert(invoke(c, request_action, actor, 1, 2, 1, 0) == 2 && chosen_group == 1);
    ST32(actor + 46576, 43 | 0x100);
    assert(invoke(c, request_action, actor, 3, 2, 0, 0) == 7);
    assert(requests == 5 && observed[RM_HOOK_REQUEST] == 3 && !scoped_requests);
    const uint32_t scene = actor+0x29000, quest = scene+128, desc = quest+512;
    ST32(actor+46576, 43);
    ST32(MAIN_BASE+0x188ca48, scene); ST32(scene+28, 5);
    ST32(MAIN_BASE+0x188ad90, quest); ST32(quest+164, desc); ST32(desc+8, 1);
    for (int i=0; i<3; ++i) {
        ST8(desc+44, i ? 4 : 2); ST8(desc+16, i == 1 ? 32 : 131);
        assert(invoke(c, request_action, actor, 3, 2, 0, 0) == 7);
        assert(scoped_requests == (i == 2));
    }
    ST32(MAIN_BASE+0x188ad90, 0); ST32(MAIN_BASE+0x188ca48, 0);
}
static void monster_controls(Cpu *c, uint32_t actor) {
    const uint32_t status = LD32(actor+5160), hunter = actor+0x20000, hit = hunter+0x5000, equip = hit+256;
    ST32(actor+46576, 183);
    ST8(actor+29728, 1);
    assert(ai_methods && interp_owns(LD32(ai_methods+38*4)) && interp_owns(LD32(ai_methods+209*4)));
    assert(invoke(c, LD32(ai_methods+38*4), actor, hit, 0, 0, 0) == 1 && LD8(hit+181) == 0x20);
    assert(invoke(c, LD32(ai_methods+209*4), actor, hit, 0, 0, 0) == 1);
    ST32(hit+12, actor); ST8(hit+16, 1); ST8(hit+109, 2);
    ST16(hit+52, 16); ST16(hit+56, 40); ST8(hit+58, 9);
    ST32(hunter+72,0x42200000); ST16(hunter+9478,4); ST16(hunter+9482,5); ST16(hunter+5280,600); ST32(hunter+11072,0x40200000);
    ST8(hunter+4177, 2); ST8(hunter+9477, 2); ST32(hunter+10320, 32);
    ST32(hunter+5060, equip); ST16(equip+848, -3);
    ST16(hunter+12838, 3); ST16(hunter+12860, 4); ST8(hunter+12822, 2); ST16(hunter+12824, 0x1234);
    const uint32_t tables = equip+1024, scripts = tables+128, code = scripts+32;
    ST32(actor+29428, tables); ST32(tables, scripts); ST32(scripts, code);
    ST32(code+1, 0xff020300); ST32(actor+29432, code+1);
    ST16(status+948, 0x80);
    selected_ai = 2;
    for (int pass=0; pass<2; ++pass) {
        bad_reply = !pass;
        assert(invoke(c, handler[CREDIT], actor, pass, 2, 31, 19) == 1);
        assert(invoke(c, handler[RATE], actor, 0, 0, 0, 0) == 1);
        assert(LD32(status+900) == (pass ? 0x3fa00000 : 0x3fc00000));
        assert(invoke(c, handler[CONTACT], 0, hit, hunter, 0, 0) == 1);
        assert(LD16(hunter+12838) == (pass ? 23 : 3) && LD16(hunter+12860) == (pass ? 24 : 4));
        assert(LD8(hunter+12822) == (pass ? 5 : 2));
        invoke(c, update_enemy, actor, 0, 0, 0, 0);
        assert(ai_before == (unsigned)pass + 1 && schedules == pass && paints == pass);
        assert(LD8(status+956+2*12) == (pass ? 4 : 0) && LD8(status+23742) == (pass ? 4 : 0));
        assert(LD16(status+948) == (pass ? 0xa1 : 0x80) && LD8(status+1321) == pass);
    }
    ST32(actor+29432, 0); ST32(actor+29428, 0);
    ST8(hit+58, 65);
    invoke(c, handler[CONTACT], 0, hit, hunter, 0, 0);
    assert(observed[RM_HOOK_HUNTER_HIT] == 2 && observed[RM_HOOK_EMC] == 2);
    assert(invoke(c, request_action, actor, 3, 1, 0, 0) == 0 && ai_after == 1);
    assert(invoke(c, request_action, actor, 3, 5, 0, 0) == 2);
    selected_ai = 3; // nonexistent set cannot change the previous pick
    invoke(c, update_enemy, actor, 0, 0, 0, 0);
    assert(invoke(c, request_action, actor, 3, 1, 0, 0) == 0);
    selected_ai = 0;
    invoke(c, update_enemy, actor, 0, 0, 0, 0);
    assert(invoke(c, request_action, actor, 3, 1, 0, 0) == 1 && !ai_after);
    ST8(actor+29728, 0);
    invoke(c, update_enemy, actor, 0, 0, 0, 0);
    invoke(c, handler[CREDIT], actor, 0, 2, 31, 19);
    assert(observed[RM_HOOK_AI_SET] == 4 && observed[RM_HOOK_CREDIT] == 2);
    ST8(actor+29728, 1);
    invoke(c, destroy_enemy, actor, 0, 0, 0, 0);
    assert(invoke(c, request_action, actor, 3, 1, 0, 0) == 2 && ai_after == 2);
    ST32(actor+46576, 182);
    ST16(status+1242, 10); ST16(status+23950, 20); ST16(status+1296, 30); ST16(status+23952, 40);
    ST16(status+23700, 20); ST16(status+23712, 50); ST16(status+942, 3); ST8(status+946, 2);
    for (int pass=0; pass<2; ++pass) {
        bad_reply = !pass;
        assert(invoke(c, handler[ACCUMULATE], actor, 0, 0, 0, 0) == 1);
        assert(LD16(status+1242) == (pass ? 6 : 10) && LD16(status+23950) == (pass ? 40 : 20));
        assert(LD16(status+1296) == (pass ? 5 : 30) && LD16(status+23700) == (pass ? 25 : 20));
        assert(invoke(c, handler[REACT], actor, 0, 0, 0, 0) == 1);
        assert(LD16(status+942) == (pass ? 14 : 3) && LD8(status+946) == (pass ? 4 : 2));
        assert(invoke(c, handler[LOOK], actor, 0, 0, 0, 0) == 1);
        assert(LD8(actor+30024) == (pass ? 3 : 0) && LD32(actor+30064) == (pass ? 0x1234 : 0));
    }
    ST16(status+942, 1);
    invoke(c, handler[REACT], actor, 0, 0, 0, 0);
    assert(observed[RM_HOOK_RESOLVE_REACTION] == 2 && LD16(status+942) == 1);
}
static void monster_network(Cpu *c, uint32_t actor) {
    const uint32_t status = LD32(actor+5160), data = actor+0x28000, packet = data+256, roster = packet+256;
    ST8(actor+29728, 0); ST8(actor+29732, 2); ST8(status+424, 8);
    ST8(data+1, 2); ST8(data+3, 1); ST8(data+107, 3); ST8(data+69, 1);
    ST16(data+134, 0x3152); ST32(data+136, 0x30007); ST32(data+140, 0x301);
    ST32(data+144, 182); ST32(data+148, 42);
    for (int i=0; i<3; ++i) {
        bad_reply = !i;
        assert(invoke(c, handler[RECV_ACTION], actor, data, 2, 0, 0) == (i == 1));
    }
    assert(observed[RM_HOOK_CHECK_ACTION] == 2 && observed[RM_HOOK_UNPACK] == 1);
    ST32(actor+240, roster); ST32(MAIN_BASE+0x1851fe0, roster); ST32(roster+28, actor);
    ST32(packet, MAIN_BASE+0x1741604); ST8(packet+9, 2); ST8(packet+11, 9);
    memcpy(G2H(packet+16), "MRS1", 4); ST16(packet+20, 182); ST8(packet+22, 255);
    ST32(packet+24, 0x30001); ST32(packet+36, 42);
    for (unsigned tag=0x9e; tag<=0x9f; ++tag) {
        ST32(packet+28, (tag << 24) | 8u); // wrong action entry
        invoke(c, handler[RECV_SNAPSHOT], 0, packet, 1, 2, 0);
        ST32(packet+28, (tag << 24) | 7u);
        for (int i=0; i<3; ++i) {
            bad_reply = !i;
            invoke(c, handler[RECV_SNAPSHOT], 0, packet, 1, 2, 0);
        }
    }
    assert(observed[RM_HOOK_CHECK_SNAPSHOT] == 4 && observed[RM_HOOK_RECEIVE] == 2);
    // Handoff resets the stream. Two accepted updates and one delegated update, only one pose due.
    const uint32_t bank = roster+256, process = bank+128;
    ST8(actor+29728, 1); ST16(actor+29664, 0x8003); ST32(status+884, 500);
    ST32(actor+28, 0x3f800000); ST32(actor+0xf04, bank); ST32(bank+8, 90);
    ST32(MAIN_BASE+0x18843f0, process); ST8(process+16, 1); ST32(process+36, 1);
    for (int i=0; i<3; ++i) invoke(c, update_enemy, actor, 0, 0, 0, 0);
    assert(observed[RM_HOOK_SNAPSHOT] == 3 && direct_packets == 2 && pose_packets == 1);
    invoke(c, destroy_enemy, actor, 0, 0, 0, 0);
    ST32(MAIN_BASE+0x18843f0, 0); ST32(MAIN_BASE+0x1851fe0, 0);
    ST32(actor+240, 0); ST8(status+424, 0); ST32(actor+0xf04, 0);
}
static void monster_codec(Cpu *c, uint32_t actor, uint32_t status) {
    const uint32_t data = aux+0x5000, packet = data+256, process = packet+256;
    ST8(status+424,8); ST8(actor+29732,2);
    ST32(MAIN_BASE+0x18843f0,process); ST8(process+16,1); ST32(process+36,1);
    invoke(c, update_enemy, actor, 0, 0, 0, 0);
    assert(published==1);
    ST8(data+1,2); ST8(data+3,1); ST8(data+107,3); ST8(data+69,2);
    bad_reply = true;
    invoke(c, handler[SEND_ACTION], packet, data, 0, 0, 0);
    assert(!LD16(packet+152));
    bad_reply = false;
    invoke(c, handler[SEND_ACTION], packet, data, 0, 0, 0);
    assert(LD16(packet+152)==0x3152 && !memcmp(G2H(packet+154),payload,sizeof payload));
    memcpy(G2H(data+134),G2H(packet+152),18);
    ST8(actor+29728,0);
    ST32(packet,MAIN_BASE+0x1741604); ST8(packet+9,2); ST8(packet+11,9);
    memcpy(G2H(packet+16),"MRS1",4); ST16(packet+20,184); ST8(packet+22,1);
    memcpy(G2H(packet+24),payload,sizeof payload);
    // Reject, retry with the same serial, then reject the duplicate on both streams.
    for (int i=0; i<3; ++i) {
        bad_reply = !i;
        assert(invoke(c, handler[RECV_ACTION], actor, data, 2, 0, 0)==(i==1));
        invoke(c, handler[RECV_SNAPSHOT], 0, packet, 1, 2, 0);
    }
    assert(observed[RM_HOOK_CODEC_UNPACK]==1 && observed[RM_HOOK_CODEC_RECEIVE]==1);
    invoke(c, update_enemy, actor, 0, 0, 0, 0);
    assert(published==1 && thinking==1);
    ST8(actor+29728,1);
    invoke(c, update_enemy, actor, 0, 0, 0, 0);
    ST8(actor+29728,0);
    assert(invoke(c, handler[RECV_ACTION], actor, data, 2, 0, 0)==1);
    assert(observed[RM_HOOK_CODEC_UNPACK]==2);
    ST8(actor+29728,1); ST8(status+424,0); ST32(MAIN_BASE+0x18843f0,0);
}
static void exchange_probe(Cpu *c, uint32_t actor, uint32_t st) {
    const uint32_t process=aux+0x5100, pkt=aux+0x5500, peer=aux+0xb000, vt=aux+0x4000;
    ST32(aux+32,peer); ST32(aux+36,aux+2048); ST32(vt+20,MAIN_BASE+0x1070);
    ST32(peer,vt); ST8(peer+4180,1); ST16(peer+5078,100);
    ST16(aux+2048+5078,100); ST16(aux+2048+9478,1); ST16(aux+2048+9482,0);
    ST8(st+424,8); ST8(actor+29732,2); ST32(MAIN_BASE+0x18843f0,process);
    ST8(process+16,1); ST32(process+36,1); online=trace_carry=1;
    bad_reply=true; // omit the old MRS1 stream for these frames
    for (int i=0;i<17;++i) invoke(c,update_enemy,actor,0,0,0,0);
    assert(sent==2 && !acks && !delivery);
    ST32(pkt,MAIN_BASE+0x1741604); memcpy(G2H(pkt+8),last_packet,40);
    ST8(pkt+9,1); ST8(pkt+46,2); ST8(pkt+23,0x81); memset(G2H(pkt+24),0,16);
    invoke(c,handler[RECV_SNAPSHOT],0,pkt,1,0,0); assert(!delivery); // wrong transport source
    invoke(c,handler[RECV_SNAPSHOT],0,pkt,1,1,0); assert(delivery==2);
    invoke(c,handler[RECV_SNAPSHOT],0,pkt,1,1,0); assert(observed[RM_HOOK_EXCHANGE_RESULT]==1);
    ST8(pkt+23,1); memcpy(G2H(pkt+24),last_packet+16,16);
    ST8(pkt+14,1); invoke(c,handler[RECV_SNAPSHOT],0,pkt,1,1,0); ST8(pkt+14,0);
    ST32(pkt+40,722); invoke(c,handler[RECV_SNAPSHOT],0,pkt,1,1,0); ST32(pkt+40,721);
    assert(!observed[RM_HOOK_EXCHANGE]);
    for(int i=0;i<3;++i) {bad_reply=!i; invoke(c,handler[RECV_SNAPSHOT],0,pkt,1,1,0);}
    assert(observed[RM_HOOK_EXCHANGE]==2 && acks==2); // rejected, applied, ACK only
    ST32(pkt+24,78); invoke(c,handler[RECV_SNAPSHOT],0,pkt,1,1,0); // same serial, new payload
    assert(observed[RM_HOOK_EXCHANGE]==2 && acks==2); ST32(pkt+24,77);
    ST16(pkt+44,LD16(pkt+44)-1); invoke(c,handler[RECV_SNAPSHOT],0,pkt,1,1,0); assert(acks==2);
    ST8(peer+4180,2); bad_reply=true; invoke(c,update_enemy,actor,0,0,0,0);
    ST8(peer+4180,1); for(int i=0;i<61;++i)invoke(c,update_enemy,actor,0,0,0,0);
    assert(sent==6 && delivery==1); // rejoin + bounded retry timeout
    ST8(st+424,0); ST32(MAIN_BASE+0x18843f0,0); ST32(aux+32,0); ST32(aux+36,0);
    online=0; bad_reply=false;
}
// Same two memory slots, three spawn identities. No callback is given the actor addresses.
static void group_probe(Cpu *c, uint32_t roster) {
    const uint32_t scene=aux+0x10000, quest=scene+256, child=scene+0x1000, parent=child+0x20000;
    ST32(MAIN_BASE+0x188ca48,scene); ST32(scene+28,5); ST8(scene+73,1);
    ST32(MAIN_BASE+0x188ad90,quest); ST32(quest+164,quest+256); ST32(quest+264,901);
    ST32(MAIN_BASE+0x18843f0,quest); ST32(aux+36,aux+2048);
    for(int i=0;i<2;++i) {
        uint32_t actor=i?child:parent,st=actor+0x10000;
        ST32(roster+28+4*i,actor); ST32(actor+5160,st); ST32(actor+46576,187); ST8(actor+29728,1);
        ST8(actor+46585,1); ST8(actor+30290,1); ST8(actor+4180,1); ST32(actor+240,aux+64);
        ST8(st+416,1); ST16(st+438,i); ST32(st+880,400); ST32(st+884,500); ST16(actor+29664,0x303);
    }
    const uint32_t row=roster+4624;
    ST16(row+4,4296); ST16(row+6,14); ST8(row+8,1); ST8(row+10,6); ST8(row+11,1); ST8(row+13,1); ST8(row+15,3);
    group_phase=1; invoke(c,update_enemy,parent,0,0,0,0);
    group_phase=2; invoke(c,update_enemy,child,0,0,0,0);
    ST8(child+0x10000+957,2); queued=20;
    invoke(c,handler[SETTLE],child,0,0,0,0);
    const uint32_t summon=aux+0x55000;
    ST32(roster+36,summon); ST32(summon+5160,summon+0x10000); ST16(summon+46576,4296);
    ST8(summon+46585,1); ST8(summon+30290,1); ST8(summon+4180,1); ST16(summon+0x10000+438,14);
    ST8(summon+0x10000+416,1); ST32(summon+0x10000+880,10);
    group_phase=3; invoke(c,update_enemy,child,0,0,0,0); invoke(c,update_enemy,parent,0,0,0,0);
    assert(LD32(parent+0x10000+880)==380 && wave_phase==2);
    queued=10; invoke(c,handler[SETTLE],parent,0,0,0,0);
    group_phase=5; invoke(c,update_enemy,child,0,0,0,0);
    assert(LD32(child+0x10000+880)==370);
    ST8(roster+90,0); ST16(row+6,15);
    group_phase=6; invoke(c,update_enemy,parent,0,0,0,0);
    invoke(c,destroy_enemy,parent,0,0,0,0);
    group_phase=4; invoke(c,update_enemy,child,0,0,0,0);invoke(c,destroy_enemy,child,0,0,0,0);
    group_phase=0; ST16(parent+46576,186); invoke(c,update_enemy,parent,0,0,0,0);
    invoke(c,update_enemy,parent,0,0,0,0);
    assert(handoffs==2); invoke(c,destroy_enemy,parent,0,0,0,0);
    ST32(MAIN_BASE+0x188ca48,0); ST32(MAIN_BASE+0x188ad90,0); ST32(MAIN_BASE+0x18843f0,0); ST32(aux+36,0);
}
static void monster_drive(Cpu *c) {
    const uint32_t actor = HEAP_BASE+0xe00000, st = actor+0x10000;
    const uint32_t parent = actor+0x20000, pst = actor+0x30000;
    aux = actor+0x40000;
    const uint32_t bank = aux+64, tune = aux+128, sight = aux+384, items = aux+432;
    const uint32_t pit = aux+448, paralysis = aux+464, hunter = aux+2048, vt = aux+0x4000;
    ST32(actor,vt); ST32(actor+5160,st); ST32(actor+46576,184); ST8(actor+29728,1); ST8(actor+4180,1);
    ST32(st+880,382); ST32(st+884,500); ST8(st+416,1); ST8(st+424,1); ST32(st+80,20); ST8(st+23765,1);
    ST16(actor+29666,0x0107); ST16(actor+29664,0x0303);
    ST32(actor+240,bank); ST32(actor+0xf04,bank); ST32(bank+8,90);
    ST32(actor+30184,tune); ST32(actor+30188,tune); ST32(tune+120,sight);
    ST32(sight+12,0x41a00000); ST16(sight+24,33); ST16(aux+32,50);
    ST32(tune+188,items); ST32(items,pit); ST16(pit+4,80);
    ST8(st+23908,3); ST8(st+1285,2); ST8(st+24072,4); ST32(tune+160,paralysis); ST16(paralysis+6,60);
    ST8(st+560,2); ST32(MAIN_BASE+0x1885468,aux); ST32(hunter+13096,aux);
    ST32(MAIN_BASE+0x1885b58,aux); ST32(hunter,vt); ST32(vt+136,MAIN_BASE+0x1068);
    ST8(hunter+4180,1); ST8(st+704,1); ST32(st+716,0x3f800000);
    const uint32_t attack = aux+512, shape = aux+640, hde = aux+768, rows = aux+800, hts = aux+928;
    ST32(actor+0x75d4,attack); ST32(actor+0x75dc,shape); ST32(attack+100,hde); ST32(attack+104,rows);
    ST32(shape+100,hts); ST32(hde+8,1); ST32(hts+8,1);
    const uint32_t roster = aux+0x6000, joints = aux+0x4500;
    ST32(MAIN_BASE+0x1851fe0,roster); ST8(roster+9492,1); ST32(roster+28,actor); ST32(roster+32,parent);
    ST32(parent+5160,pst); ST32(parent+46576,43); ST8(parent+46585,1); ST8(parent+30290,1);
    ST8(parent+4180,1); ST32(parent+240,bank); ST8(pst+416,1); ST32(pst+880,382); ST32(pst+884,500);
    ST32(parent,vt); ST32(vt+208,MAIN_BASE+0x1004); ST32(parent+1172,joints); ST32(parent+1176,joints);
    ST32(actor+1172,joints); ST32(actor+1176,joints); ST32(aux+1600+56,0x40c00000);
    ST16(st+23964,50);
    const uint32_t resources = aux+1024, manager = aux+1100, slots = aux+1400;
    ST32(MAIN_BASE+0x2126a64,resources); ST32(resources,vt); ST32(vt+48,MAIN_BASE+0x1008); ST32(aux+1780,1);
    ST32(STAGE_MANAGER,manager); ST32(manager+188,1); ST32(manager+200,slots);
    ST32(slots,aux+1800); ST32(aux+1884,aux+1700);
    const uint32_t tables = aux+0x4600, scripts = tables+128, code = scripts+32;
    ST32(actor+29428,tables); ST32(tables,scripts); ST32(scripts,code); ST32(code,0xff020300); ST32(actor+29432,code);
    const uint32_t mat=aux+0x5200, group=aux+0x5300;
    ST32(actor+248,mat); ST32(actor+252,1); ST32(mat+24,2<<22); ST32(mat+116,mat+128); ST32(mat+144,1);
    ST32(group+4,1); ST32(group+8,group+16); ST32(group+16,group+32); ST16(group+32,0xffff); ST32(group+44,0x41200000);
    unsigned before = schedules;
    invoke(c, handler[INIT_ACTOR], actor, 184, 0, 0, 0);
    assert(observed[RM_HOOK_CREATE]==1 && !drove);
    invoke(c, update_enemy, actor, 0, 0, 0, 0);
    assert(observed[RM_HOOK_BATCH_RESULT]==2 && observed[RM_HOOK_MODEL_READY]==1);
    assert(drove==1 && thinking==1 && schedules==before+1 && opened==2 && closed==1);
    assert(linked==1 && released==1 && removed==1 && LD32(st)==0x41a00000);
    ST32(actor+29432,0); ST8(st+23765,0); ST8(st+24072,0);
    invoke(c, handler[EMC_EXEC], actor, 0, 0, 0, 0);
    assert(LD32(actor+29428)!=tables && LD32(LD32(LD32(LD32(actor+29428))+4))==0xff020300);
    before = middleware;
    assert(!invoke(c, request_action, actor, 3, 12, 0, 0) && middleware>before);
    assert(!invoke(c, request_action, actor, 3, 1, 0, 0));
    assert(!invoke(c, request_action, actor, 3, 4, 0, 0));
    invoke(c, update_enemy, actor, 0, 0, 0, 0);
    assert(interrupt==1); ST16(actor+29664,0x303);
    ST32(st+904,0x3f800000);
    assert(!invoke(c,handler[QUEUE_DAMAGE],actor,2,9,0,0));
    for(int i=0;i<2;++i)assert(invoke(c,handler[QUEUE_DAMAGE],actor,2,12,0,0)==7);
    invoke(c,handler[SETTLE],actor,0,0,0,0);
    assert(observed[RM_HOOK_HIT_ACCEPTED]==2 && observed[RM_HOOK_DAMAGE_RESULT]==1 && LD32(st+880)==368);
    assert(!invoke(c,capture_health,actor,0,0,0,0)); bad_reply=true;
    assert(invoke(c,capture_health,actor,0,0,0,0)); bad_reply=false; ST32(st+880,382);
    assert(LD32(actor+29428)==tables);
    invoke(c, handler[EMC_EXEC], actor, 0, 0, 0, 0);
    assert(LD32(actor+29428)!=tables && LD8(LD32(LD32(LD32(actor+29428))+4))==255);
    assert(invoke(c, request_action, actor, 3, 1, 0, 0)==2);
    assert(invoke(c, request_action, actor, 3, 4, 0, 0)==4);
    assert(!invoke(c, request_action, actor, 3, 5, 0, 0));
    assert(LD32(actor+48)==parent && LD32(st+23600)==parent);
    invoke(c, destroy_enemy, parent, 0, 0, 0, 0);
    ST32(roster+32,0);
    assert(released==2 && !LD32(actor+48) && !LD32(st+23600));
    invoke(c, update_enemy, actor, 0, 0, 0, 0);
    assert(invoke(c, request_action, actor, 3, 1, 0, 0)==1);
    assert(invoke(c, request_action, actor, 3, 5, 0, 0)==5);
    assert(LD32(actor+29428)==tables);
    if (mixed) {
        // A legacy program installed after RM unregister must retain its forced-action semantics.
        const uint32_t program = aux+0x4900, entry = program+32, block = entry+16;
        ST16(program,184); ST32(program+4,entry); ST32(program+8,1); ST32(program+12,block); ST32(program+16,1);
        ST8(entry+1,3); ST8(entry+2,5); ST16(entry+8,1); ST32(block,18);
        assert(behavior && !invoke(c, LD32(behavior+2*4), program, 0, 0, 0, 0));
    }
    monster_codec(c,actor,st);
    exchange_probe(c,actor,st);
    if (mixed) {
        assert(!invoke(c, request_action, actor, 3, 5, 1, 0));
        assert(invoke(c, LD32(behavior+13*4), 184, 0, 0, 0, 0));
    }
    node = aux+0x9000;
    const uint32_t gather = aux+0x4800;
    ST32(st+880,0); ST16(actor+29664,11); ST8(st+417,1); ST8(actor+1206,4); ST32(st+23864,UINT32_MAX);
    ST32(vt+1056,MAIN_BASE+0x1000); ST32(MAIN_BASE+0x1889ec0,gather); ST32(gather+36,node);
    ST8(node+112,1); ST32(node+100,1); ST8(node+85,1); ST16(node+76,4);
    invoke(c, handler[ALLOC_NODE], gather, 1, 0, 0, 0);
    ST16(node+128+76,5); ST8(node+128+112,1);
    invoke(c,handler[RESET_NODE],node+128,0,0,0,0);
    invoke(c, update_enemy, actor, 0, 0, 0, 0);
    assert(LD32(node+72)==0x40800000 && LD32(node+4)==0x3f800000);
    invoke(c, handler[RESET_NODE], node, 0, 0, 0, 0);
    bad_reply = true;
    invoke(c, update_enemy, actor, 0, 0, 0, 0);
    bad_reply = false;
    invoke(c, destroy_enemy, actor, 0, 0, 0, 0);
    group_probe(c,roster);
    assert(removed==2);
    ST32(STAGE_MANAGER,0); ST32(MAIN_BASE+0x1889ec0,0); ST32(MAIN_BASE+0x1851fe0,0);
    ST32(MAIN_BASE+0x2126a64,0); ST32(MAIN_BASE+0x1885468,0); ST32(MAIN_BASE+0x1885b58,0);
}
static void monster_ailments(Cpu *c) {
    assert(queue_hit && capture_health && hit_original && capture_original);
    assert(gather_hooks == 1 && ground_hooks == 1);
    const uint32_t actor = HEAP_BASE + 0xec0000;
    ST32(actor + 5160, actor + 0x10000);
    ST32(actor + 0x10000 + 880, 382);
    monster_events(c, actor);
    monster_controls(c, actor);
    monster_network(c, actor);
    ST32(actor + 29728, 1);
    ST32(actor + 46576, 182);
    assert(private_methods && interp_owns(LD32(private_methods+4*175)));
    for (int i=0; i<2; ++i) {
        Cpu probe = *c;
        probe.r[0] = actor;
        probe.r[1] = 5;
        guest_call(&probe, LD32(private_methods+4*(i ? 133 : 175)));
        assert(probe.r[0] == (i ? 42 : 1));
    }
    static const int cases[][3] = {
        {11, 9, 4}, {11, 1, 1}, {12, 3, 0}, {13, 8, 8}, {14, 5, 5},
        {15, 5, 17}, {15, 20000, 32767}, {12, -3, -3}, {10, 8, 8}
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
    ST32(base+0x1597ea4+8,299); ST32(base+0x1597ea4+12,1);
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
        BAD("\"inherit_row\":true," GRAPH),
        BAD("\"ai\":{\"profile\":[{\"when\":{\"hp_below\":2},\"then\":\"block\"}]}}"),
        BAD("\"ai\":{\"profile\":[{\"then\":{\"replace\":12}}]}}"),
        BAD("\"ai\":{\"program\":{\"entries\":[{\"kind\":0,\"trigger\":[3,1],\"start_pc\":0,\"len\":2}],\"code\":[16]}}}"),
        BAD("\"ai\":{\"emc_overlay\":[{\"table\":0,\"index\":0,\"bytes\":[20,1,255]}]}}"),
        BAD("\"ai\":{\"emc_overlay\":[{\"table\":21,\"index\":0,\"bytes\":[255]}]}}"),
        BAD(CONTROL "\"platforms\":[{\"radius\":40}]," MOVES FINISH),
        BAD(CONTROL "\"collisions\":[{\"path\":\"enemy\",\"joint\":1}]," MOVES FINISH),
        BAD("\"behavior\":true," GRAPH),
        BAD("\"hooks\":[1]," GRAPH),
        BAD(CONTROL "\"extended_moves\":true," MOVES FINISH),
        BAD(CONTROL "\"wide_moves\":true,\"extended_moves\":true,\"sync\":1," MOVES FINISH),
        BAD(CONTROL "\"wide_moves\":true,\"extended_moves\":true," MOVES "},{\"id\":4096,\"clip\":2,\"next\":0" FINISH),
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
    ST32(methods+4*140,base+0x6bf54);
    ST32(methods+4*143,base+0x6bf6c);
    ST32(methods+4*175,base+0x6c034);
    ST32(methods+4*240,base+0xc0908);
    ST32(methods+4*247,base+0x75224);
    ST32(methods+4*209,base+0x6c18c);
    ST32(base+0x1839618,base+0x1800000);
#define GATHER "\"gather\":{\"kind\":\"bug_net\",\"radius\":55,\"height\":30,\"count\":3,"
    test_owner=0xc0000007u;
    static const char *bad_hooks[] = {
        CONTENT("{\"id\":182,\"name\":\"A\",\"template\":43,\"shared_hit\":true}"),
        BAD("\"hooks\":[5],\"hook_options\":{\"rank\":4}," GRAPH),
        BAD("\"hooks\":[5],\"hook_options\":{\"map\":100}," GRAPH),
        BAD("\"hooks\":[4],\"hook_options\":{\"actions\":[[1,16]]}," GRAPH),
        BAD("\"hooks\":[4],\"hook_options\":{\"actions\":[[7,1],[7,1]]}," GRAPH),
        BAD("\"hooks\":[31],\"hook_options\":{\"emc_states\":[1,1]}}"),
        BAD("\"hooks\":[31]," GRAPH), BAD("\"hooks\":[39]," GRAPH),
        BAD("\"hooks\":[36]," CONTROL "\"sync\":3," MOVES FINISH),
        BAD("\"hooks\":[37]," CONTROL "\"sync\":3," MOVES FINISH),
        BAD("\"hooks\":[22,38]," GRAPH),
        BAD("\"ai\":{\"profile\":[{\"then\":\"block\"}],\"alternatives\":[{}]}}"),
        BAD("\"hooks\":[39],\"ai\":{\"profile\":[{\"then\":\"block\"}],\"alternatives\":[{\"alternatives\":[{}]}]}}"),
        BAD("\"hooks\":[39],\"ai\":{\"profile\":[{\"then\":\"block\"}],\"alternatives\":[{\"profile\":[{\"then\":{\"replace\":4}}]}]}}"),
        "{\"monster_overrides\":[{\"id\":43,\"slots\":[],\"hooks\":[28]}]}",
        "{\"monster_overrides\":[{\"id\":43,\"slots\":[],\"hooks\":[5],\"hook_options\":{\"all_variants\":true}},"
        "{\"id\":299,\"slots\":[],\"hooks\":[5]}]}",
        BAD("\"hooks\":[1,1]," GRAPH), BAD("\"hooks\":[0]," GRAPH), BAD("\"hooks\":[64]," GRAPH),
        BAD("\"hooks\":[43]," GRAPH), BAD("\"hooks\":[45,46]," GRAPH), BAD("\"hooks\":[48,49,50]," GRAPH),
        BAD("\"hooks\":[61],\"hook_options\":{\"protocol\":99}," GRAPH),
        BAD("\"hooks\":[44,61]," GRAPH), BAD("\"hooks\":[44,62]," GRAPH),
        BAD("\"hooks\":[44],\"hook_options\":{\"handoff\":true}," CONTROL "\"sync\":1," MOVES FINISH),
        BAD("\"hooks\":[44],\"hook_options\":{\"manage\":true}," GRAPH),
        BAD("\"hooks\":[44],\"hook_options\":{\"attack_rows\":1}," GRAPH),
        BAD("\"hooks\":[44],\"hook_options\":{\"sequences\":[[{\"clip\":1}]]}," GRAPH),
        BAD("\"hooks\":[45,46,47]," CONTROL "\"sync\":3," MOVES FINISH),
        BAD("\"hooks\":[44],\"hook_options\":{\"sequences\":[[{\"clip\":1,\"markers\":[1,1]}]]}}"),
        BAD("\"hooks\":[5],\"hook_options\":{\"attack_rows\":2}}"),
        BAD("\"hooks\":[44],\"hook_options\":{\"surfaces\":[\"../x\"]}}"),
        BAD("\"hooks\":[44],\"hook_options\":{\"sequences\":[[{\"clip\":4096}]]}}"),
        "{\"monster_overrides\":[{\"id\":0,\"slots\":[],\"hooks\":[44]}]}",
        BAD("\"hooks\":[10]," GRAPH), BAD("\"hooks\":[18]," GRAPH), BAD("\"hooks\":[19]," GRAPH),
        BAD("\"hooks\":[4],\"hook_slots\":[128]," GRAPH),
        BAD("\"hooks\":[4],\"hook_slots\":[3,3]," GRAPH),
        BAD("\"hooks\":[19]," CONTROL "\"sync\":3," MOVES FINISH),
        BAD("\"hooks\":[21]," CONTROL "\"sync\":3," MOVES FINISH),
        BAD("\"ai\":{\"emc_overlay\":[{\"table\":3,\"index\":0,\"bytes\":[0,3,4,255]}]}}"),
        BAD("\"ai\":{\"emc_overlay\":[{\"table\":3,\"index\":0,\"bytes\":[0,3,4]}]}}"),
        "{\"monster_overrides\":[{\"id\":43,\"slots\":[],\"hooks\":[5],\"watch_joints\":[1]}]}",
        "{\"monsters\":[{\"id\":182,\"name\":\"A\",\"template\":43,\"hooks\":[1]}],"
        "\"monster_overrides\":[{\"id\":182,\"slots\":[],\"hooks\":[5]}]}",
    };
    for (size_t i=0; i<sizeof bad_hooks/sizeof *bad_hooks; i++) {
        assert(send(c, bad_hooks[i], (uint32_t)strlen(bad_hooks[i])) == 2 && hooks == before);
    }
    test_owner=7;
    static const char *bad_callback[] = {
        BAD(CONTROL "\"native\":true,\"callback\":true," MOVES FINISH),
        BAD(CONTROL "\"callback\":true,\"grip_frames\":180," MOVES FINISH),
        BAD(CONTROL "\"callback\":true,\"watch_joints\":[1],\"grip_frames\":601," MOVES FINISH),
#define LIMB "{\"joint\":19,\"rotations\":[[0,0,0,1]]}"
#define TRACK "{\"id\":7,\"frames\":2,\"joints\":[" LIMB "]}"
#define GRIP CONTROL "\"callback\":true,\"watch_joints\":[1],\"grip_frames\":180,\"actions\":true,"
#define TRACKS(x) BAD(GRIP "\"grip_pose\":true,\"grip_tracks\":[" x "]," MOVES FINISH)
        BAD(GRIP "\"grip_tracks\":[" TRACK "]," MOVES FINISH),
        TRACKS(TRACK "," TRACK),
        TRACKS("{\"id\":1,\"frames\":2,\"loop_from\":2,\"joints\":[" LIMB "]}"),
        TRACKS("{\"id\":1,\"frames\":2,\"joints\":[" LIMB "," LIMB "]}"),
        TRACKS("{\"id\":1,\"frames\":2,\"joints\":[{\"joint\":0,\"rotations\":[[0,0,0,1]]}]}"),
        TRACKS("{\"id\":1,\"frames\":2,\"joints\":[{\"joint\":4,\"rotations\":[[0,0,0,0]]}]}"),
#define REACTION CONTROL "\"callback\":true,\"actions\":true,"
#define POSES "\"reaction_tracks\":[" TRACK "],"
        BAD(REACTION POSES MOVES FINISH),
        BAD(REACTION "\"reaction_frames\":100," MOVES FINISH),
        BAD(REACTION "\"reaction_frames\":0," POSES MOVES FINISH),
        BAD(REACTION "\"reaction_frames\":1201," POSES MOVES FINISH),
        BAD(CONTROL "\"callback\":true,\"reaction_frames\":100," POSES MOVES FINISH),
        BAD(CONTROL "\"actions\":true,\"reaction_frames\":100," POSES MOVES FINISH),
        BAD(GRIP "\"reaction_frames\":100," POSES MOVES FINISH),
        BAD(REACTION "\"reaction_frames\":100,\"reaction_tracks\":[" TRACK "," TRACK "]," MOVES FINISH),
#undef POSES
#undef REACTION
#undef TRACKS
#undef GRIP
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
        BAD(CONTROL "\"callback\":true,\"collisions\":[{\"path\":\"../bad\",\"joint\":1}]," MOVES FINISH),
        BAD(CONTROL "\"callback\":true,\"collisions\":[{\"path\":\"enemy\",\"joint\":255}]," MOVES FINISH),
        BAD(CONTROL "\"callback\":true,\"platform\":{\"radius\":50,\"watch\":0}," MOVES FINISH),
        BAD(CONTROL "\"callback\":true," GATHER "\"items\":[[99,1,43]]}," MOVES FINISH),
        BAD(CONTROL "\"callback\":true," GATHER "\"items\":[[100,1,32000]]}," MOVES FINISH),
        BAD(CONTROL "\"callback\":true," GATHER "\"watch\":1,\"items\":[[100,1,43]]}," MOVES FINISH),
    };
    for (size_t i=0;i<sizeof bad_callback/sizeof bad_callback[0];++i) {
        assert(send(c,bad_callback[i],(uint32_t)strlen(bad_callback[i]))==2);
        assert(hooks==before && prev==originals);
    }
    test_owner=0x80000007u;
    const char good[] = CONTENT(COMMON "\"hooks\":[1,2,3,4,5,6,9,10,11,23,24],\"hook_slots\":[1,3],\"resources\":[{\"slot\":35,\"path\":\"enemy\\\\demo\"}],"
                "\"ailments\":{\"buildup_percent\":[50,0,100,100,200],\"allow_capture\":false},"
                CONTROL "\"callback\":true,\"wide_moves\":true,\"extended_moves\":true,\"grip_frames\":180,\"grip_pose\":true,\"attack_rows\":2,\"preserve_area\":true,\"actions\":true,\"combat\":true,\"pose_joints\":[0,254],"
                "\"grip_tracks\":[" TRACK ",{\"id\":1,\"frames\":2,\"loop_from\":0,\"offsets\":[[0,50,0],[1,51,3]],"
                "\"joints\":[{\"joint\":0,\"rotations\":[[0,0,0,1],[0,1,0,0]]}," LIMB "]}],"
                "\"jump_slain\":{\"move\":253,\"impact\":4,\"gravity\":0.3,\"speed\":30},"
                "\"elemental_damage\":[[1,75,50]],"
                "\"platforms\":[{\"watch\":2,\"radius\":28}],\"collisions\":[{\"path\":\"enemy\\\\wall\",\"joint\":3,\"wall\":true}],"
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
                "{\"id\":4095,\"clip\":7,\"next\":1023},"
                "{\"id\":1023,\"clip\":7,\"next\":255,\"impact\":2,\"on_slain\":[[2,4,254],[6,8,254]]},"
                "{\"id\":253,\"clip\":8,\"next\":253,\"impact_from\":2,\"pose_track\":true},"
                "{\"id\":254,\"clip\":4,\"next\":0" FINISH);
    const char declarative[] = CONTENT(COMMON GRAPH);
#undef TRACK
#undef LIMB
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
    const char plain[] = CONTENT("{\"id\":181,\"shared_hit\":false,\"name\":\"Data only\",\"names\":[null,\"Fallback\"],"
            "\"resources\":[{\"slot\":0,\"path\":\"example\\\\model\"},{\"slot\":4,\"path\":\"example\\\\motion\"},"
            "{\"slot\":30,\"path\":\"example\\\\body\"},{\"slot\":32,\"path\":\"example\\\\base\"},"
            "{\"slot\":33,\"path\":\"example\\\\tune\"},{\"slot\":34,\"path\":\"example\\\\parts\"}]," GRAPH);
    assert(send(c, plain, sizeof plain - 1) == 0);
    assert(plain_methods && LD32(plain_methods+4*38) == base+0xafbbc && LD32(plain_methods+4*209) == base+0x6c18c);
    test_owner = 0xc0000007u;
    const char observe[] = "{\"monster_overrides\":[{\"id\":43,\"slots\":[2],\"hooks\":[1,2,4,5,6,24]}]}";
    assert(send(c, observe, sizeof observe - 1) == 0);
    assert(send(c, observe, sizeof observe - 1) == 2);
    const char inherited[] = CONTENT("{\"id\":182,\"resource_template\":43,\"inherit_row\":true,"
            "\"hooks\":[1,5,6,9,12,13,14,15,16,17,19,20,21,22,28,29,30,36,37,38,41],"
            "\"hook_options\":{\"look\":[{\"joint\":255,\"rate\":0.015,\"positive\":[1,2,3,4,5,6],\"negative\":[0,0,0,0,0,0]}]},"
            CONTROL "\"sync\":3," MOVES FINISH);
    assert(send(c, inherited, sizeof inherited - 1) == 0);
    assert(private_methods && interp_owns(LD32(private_methods+4*38)) && interp_owns(LD32(private_methods+4*209)));
    assert(LD32(methods+4*175)==base+0x6c034); // only patch the private actor table
    const char ai[] = CONTENT("{\"id\":183,\"resource_template\":43,\"inherit_row\":true,\"shared_hit\":true,\"hook_slots\":[2],"
            "\"hooks\":[7,8,9,25,26,27,31,32,33,34,35,39,40],\"hook_options\":{\"collision_mask\":3,\"emc_states\":[0,2]},"
            "\"ai\":{\"profile\":[{\"slot\":1,\"when\":{\"predicate\":[3,5]},\"then\":{\"replace\":2}}],"
            "\"program\":{\"entries\":[{\"kind\":0,\"trigger\":[3,2],\"start_pc\":0,\"len\":1}],\"code\":[16]},"
            "\"alternatives\":[{\"profile\":[{\"slot\":1,\"when\":{\"fatigued\":false},\"then\":\"block\"}]}],"
            "\"emc_overlay\":[{\"table\":3,\"index\":0,\"bytes\":[0,3,2,255]}]}}");
    assert(send(c, ai, sizeof ai - 1) == 0);
    ST32(base+0x1597ea4+16,4097); ST32(base+0x1597ea4+20,2); ST32(base+0x1731e2c+8,base+0x18533f8);
    const char small[] = CONTENT("{\"id\":4296,\"template\":4097,\"inherit_row\":true,\"hooks\":[44,60]}");
    const char wrong[] = CONTENT("{\"id\":4296,\"template\":43,\"inherit_row\":true}");
    const char private_row[] = CONTENT("{\"id\":4296,\"template\":4097,\"name\":\"bad\"}");
    assert(send(c,wrong,sizeof wrong-1)==2 && send(c,private_row,sizeof private_row-1)==2);
    assert(send(c,small,sizeof small-1)==2 && preflight==2);
    assert(!send(c,small,sizeof small-1) && send(c,small,sizeof small-1)==2 && preflight==6);
    const char pair[] = CONTENT("{\"id\":187,\"resource_template\":43,\"inherit_row\":true,\"hooks\":[44,58,59]},"
        "{\"id\":186,\"resource_template\":43,\"inherit_row\":true,\"hooks\":[44],\"hook_options\":{\"handoff\":true}," GRAPH);
    assert(send(c,pair,sizeof pair-1)==0);
    const char driven[] = CONTENT("{\"id\":184,\"resource_template\":43,\"inherit_row\":true,\"hook_slots\":[2,3],"
        "\"hooks\":[31,42,43,44,45,46,47,48,49,50,51,52,53,54,55,56,57,60,61,62,63],\"ailments\":{},\"hook_options\":{\"protocol\":721,\"manage\":true,\"attack_rows\":1,"
        "\"sequences\":[[{\"clip\":1,\"markers\":[0],\"transition\":0},{\"clip\":1,\"markers\":[0]}]],\"surfaces\":[\"enemy\\\\platform\"]}}");
    assert(send(c, driven, sizeof driven - 1) == 0);
    test_owner = 0xc000000au;
    const char global[] = "{\"monster_overrides\":[{\"id\":0,\"slots\":[],\"hooks\":[32,33]}]}";
    assert(send(c, global, sizeof global - 1) == 0);
    const char graph_conflict[] = "{\"monster_overrides\":[{\"id\":181,\"slots\":[2],\"hooks\":[43]}]}";
    assert(send(c, graph_conflict, sizeof graph_conflict - 1) == 2);
    const char conflict[] = "{\"monster_overrides\":[{\"id\":184,\"slots\":[],\"hooks\":[44]}]}";
    assert(send(c, conflict, sizeof conflict - 1) == 2);
    test_owner = 0xc0000008u;
    const char second[] = "{\"monster_overrides\":[{\"id\":43,\"slots\":[7],\"hooks\":[4],"
        "\"hook_options\":{\"priority\":10,\"all_variants\":true,\"actions\":[[1,2],[7,7]]}}]}";
    assert(send(c, second, sizeof second - 1) == 0);
    assert(send(c, observe, sizeof observe - 1) == 2);
    test_owner = 0xc0000009u;
    const char scoped[] = "{\"monster_overrides\":[{\"id\":43,\"slots\":[],\"hooks\":[4],"
        "\"hook_options\":{\"rank\":3,\"map\":31}}]}";
    assert(send(c, scoped, sizeof scoped - 1) == 0);
    test_owner = 0;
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
static unsigned noted_banks, noted_style, noted_stock;
void rm_host_content_note(uint32_t kind, uint32_t id, const char *bank, size_t len) {
    if (kind == 7) {
        assert(id == 59273 && len == 12 && bank && !memcmp(bank, "player\\mot\\", 11));
        assert(bank[11] == 'a' + noted_banks);
        ++noted_banks;
    } else {
        assert(!bank && !len);
        if (kind == 1 && id == 59273) ++noted_style;
        if (kind == 1 && id == 60003) ++noted_stock;
    }
}
static uint32_t style_len, loaded[2];
const void *rm_style_batch(uint32_t *bytes) { *bytes = style_len; return style_source; }
static void style_bank_batches(Cpu *c, uint32_t (*send)(Cpu *, const char *, uint32_t)) {
    // init stores the API pointer at BSS +104 and returns true. No other callbacks run.
    static const uint32_t probe[] = {
        0x31534d52, 28, 72, 108, 0xe58f0050, 0xe3a00001, 0xe12fff1e,
        59273, 7, 0, 16, 24, 24, 24, 0, 0, 0, 0,
        40, 23, 44, 23, 48, 23, 52, 23,
    };
    style_source = probe;
    style_len = sizeof probe;
#define LMT(name) "\"player\\\\mot\\\\" name "\""
#define EIGHT_LMTS LMT("a") "," LMT("b") "," LMT("c") "," LMT("d") "," LMT("e") "," LMT("f") "," LMT("g") "," LMT("h")
    static const char *const cases[] = {
        "null", "[]", "[42]", "[\"other\"]", "[" LMT("../x") "]", "[" LMT("x.lmt") "]",
        "[" LMT("a") "," LMT("a") "]", "[" EIGHT_LMTS "," LMT("i") "]", "[" EIGHT_LMTS "]",
    };
#undef EIGHT_LMTS
#undef LMT
    for (unsigned i = 0; i < sizeof cases / sizeof *cases; ++i) {
        char json[512];
        int len = snprintf(json, sizeof json, "{\"id\":59273,\"weapon\":7,\"name\":\"Banks\","
                           "\"details\":\"\",\"art_slots\":1,\"motion_banks\":%s}", cases[i]);
        assert(len > 0 && (size_t)len < sizeof json);
        assert(send(c, json, len) == (i + 1 == sizeof cases / sizeof *cases ? 0 : 2));
    }
    assert(noted_style == 1 && noted_banks == 8);
    uint32_t api = LD32(last_hle+104);
    assert(api && interp_owns(LD32(api)));
    style_motion = LD32(api+20);
    assert(interp_owns(style_motion));
    assert(invoke(c, style_motion, 0, 59273, 7, 127, 0) == UINT32_MAX);
}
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
    style_bank_batches(c, send);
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
    static const char no_arts[] =
        "{\"styles\":[{\"id\":60003,\"weapon\":10,\"name\":\"No Arts\",\"details\":\"\","
        "\"controller\":\"stock\",\"art_slots\":0}]}";
    assert(!send(c, no_arts, sizeof no_arts - 1));
    assert(noted_stock == 1);
    // U29 icon16: batch icons[] and styles[].weapon_type.icon accept u16 slots 128..65535 (256, 300, 0xffff) while
    // native atlas slots <128, >0xffff and duplicates still fail; one batch registers type 300 with the u16 icon.
    static const char icon_low[] = "{\"icons\":[{\"slot\":127,\"path\":\"GUI\\\\u29\\\\low\"}]}";
    assert(send(c, icon_low, sizeof icon_low - 1) == 2);
    static const char icon_big[] = "{\"icons\":[{\"slot\":65536,\"path\":\"GUI\\\\u29\\\\big\"}]}";
    assert(send(c, icon_big, sizeof icon_big - 1) == 2);
    static const char icon16[] = "{\"icons\":[{\"slot\":256,\"path\":\"GUI\\\\u29\\\\i256\"},"
        "{\"slot\":300,\"path\":\"GUI\\\\u29\\\\i300\"},{\"slot\":65535,\"path\":\"GUI\\\\u29\\\\imax\"}],"
        "\"styles\":[{\"id\":60008,\"weapon\":300,\"weapon_type\":{\"name\":\"U29 class\",\"icon\":300,\"ranged\":false},"
        "\"name\":\"U29 type\",\"details\":\"\",\"controller\":\"stock\",\"art_slots\":0}]}";
    assert(!send(c, icon16, sizeof icon16 - 1));
    assert(send(c, icon16, sizeof icon16 - 1) == 2);  // duplicate icon slots/type/style id rejected on replay
    assert(send(c, batch, (uint32_t)n) == 0);
    assert(LD32(RANGE) == 0xe51ff004u && interp_owns(LD32(RANGE+4)));
    assert(send(c, batch, (uint32_t)n) == 2);
    monster_batches(c, send);
#define INTRO "{\"quests\":[{\"quest_id\":10000123,\"category\":\"village\",\"star\":1,\"group\":[1,0,0]," \
        "\"intro\":{\"map\":5,\"area\":2,\"archive\":\"event\\\\demo\",\"scheduler\":\"demo\",\"player_slot\":15," \
        "\"player_motions\":[\"a\",\"b\",\"c\",\"d\"],\"stream\":\"intro\",\"cue\":"
    const char invalid_intro[] = INTRO "997}}]}";
    assert(send(c, invalid_intro, sizeof invalid_intro - 1) == 2 && strstr(rejection, "intro"));
    const char intro[] = INTRO "996}}]}";
    assert(send(c, intro, sizeof intro - 1) == 0);
    assert(send(c, intro, sizeof intro - 1) == 2);
#undef INTRO
    // Arbitrary IDs with misleading rank digits. Register out of order and
    // reject a batch that would otherwise change an existing classification.
    const char quests[] = "{\"quests\":["
        "{\"quest_id\":12110409,\"category\":\"village\",\"star\":2,\"prowler\":true,\"group\":[1,0,0]},"
        "{\"quest_id\":12000408,\"category\":\"hub\",\"star\":3,\"group\":[1,0,0]}]}";
    assert(send(c, quests, sizeof quests - 1) == 0);
    assert(gu_quest_class(12000408) == 12000408);  // no partial table during startup
    const char duplicate[] = "{\"quests\":["
        "{\"quest_id\":12000407,\"category\":\"hub\",\"star\":3,\"group\":[1,0,0]},"
        "{\"quest_id\":12000408,\"category\":\"village\",\"star\":1,\"group\":[1,0,0]}]}";
    assert(send(c, duplicate, sizeof duplicate - 1) == 2);
    // Town names are private to their submitting owner. No partial rows on rejection.
    const char town[] = "{\"towns\":[{\"key\":\"port\",\"name\":\"Port\",\"carrier\":1}]}";
    const char duplicate_town[] = "{\"towns\":[{\"key\":\"port\",\"name\":\"First\",\"carrier\":1},"
                                  "{\"key\":\"port\",\"name\":\"Second\",\"carrier\":3}]}";
    const char bad_carrier[] = "{\"towns\":[{\"key\":\"port\",\"name\":\"Bad\",\"carrier\":5}]}";
    const char missing[] = "{\"towns\":[{\"key\":\"port\",\"name\":\"Bad\",\"carrier\":1,\"npc\":true}]}";
    const char restricted[] = "{\"towns\":[{\"key\":\"port\",\"name\":\"Port\",\"carrier\":1,"
                              "\"counter\":{\"quests\":[201,101]}}]}";
    const char *invalid_counters[] = {
        "{\"towns\":[{\"key\":\"port\",\"name\":\"Port\",\"carrier\":1,\"counter\":{\"quests\":[]}}]}",
        "{\"towns\":[{\"key\":\"port\",\"name\":\"Port\",\"carrier\":1,\"counter\":{\"quests\":[0]}}]}",
        "{\"towns\":[{\"key\":\"port\",\"name\":\"Port\",\"carrier\":1,\"counter\":{\"quests\":[3,1,3]}}]}"
    };
    int before_towns = hooks;
    for (size_t i = 0; i < sizeof invalid_counters / sizeof *invalid_counters; ++i)
        assert(send(c, invalid_counters[i], strlen(invalid_counters[i])) == 2 && hooks == before_towns);
    assert(send(c, duplicate_town, sizeof duplicate_town - 1) == 2);
    assert(send(c, bad_carrier, sizeof bad_carrier - 1) == 2);
    assert(send(c, missing, sizeof missing - 1) == 2 && hooks == before_towns);
    assert(!send(c, restricted, sizeof restricted - 1) && hooks > before_towns);
    int after_towns = hooks;
    assert(send(c, town, sizeof town - 1) == 2);
    town_owner = "two";
    assert(!send(c, town, sizeof town - 1) && hooks == after_towns);
    // An actual GU batch crossing both the previous count and byte limits.
    int size = sprintf(batch, "{\"resources\":[");
    for (unsigned i=0; i<513; ++i) {
        if (i == 512) {
            memcpy(batch + size, "]}", 2);
            memset(batch + size + 2, ' ', sizeof batch - size - 2);
            assert(send(c, batch, sizeof batch) == 1);
            assert(send(c, batch, RM_CONTENT_BATCH_MAX) == 0);
        }
        size += sprintf(batch + size, "%s{\"kind\":\"arc\",\"path\":\"demo%u\"}", i ? "," : "", i);
    }
    memcpy(batch + size, "]}", 2);
    assert(send(c, batch, size + 2) == 2);
}
unsigned test_interp_mark_calls;

// Synthetic guest addresses below the game. Include partial chunks and a gap within one chunk.
static void test_interp_ranges(void) {
    const uint32_t b = MAIN_BASE / 2;
    unsigned before = test_interp_mark_calls;
    interp_add_range(b + 4, b + 0x208);
    assert(test_interp_mark_calls > before);
    // Re-marking a whole allocation on every callback leaves interp_owns unchanged.
    unsigned marked = test_interp_mark_calls;
    interp_add_range(b + 4, b + 0x208);  // same range
    interp_add_range(b + 8, b + 0x204);  // strictly contained
    assert(test_interp_mark_calls == marked);
    assert(!interp_owns(b + 3) && interp_owns(b + 4) && interp_owns(b + 0x207));
    interp_add_range(b + 0x20c, b + 0x210);
    assert(!interp_owns(b + 0x208) && interp_owns(b + 0x20c));
    interp_add_range(b + 0x208, b + 0x20c);  // touching
    interp_add_range(b, b + 8);              // overlapping
    for (uint32_t p = b; p < b + 0x210; p++) assert(interp_owns(p));
    assert(!interp_owns(b - 1) && !interp_owns(b + 0x210));
}
static unsigned counter_query(Cpu cpu, unsigned record, unsigned lr) {
    unsigned previous = count_calls;
    cpu.r[0] = record;
    cpu.r[14] = MAIN_BASE + lr;
    cpu.pc = art_count;
    rt_dispatch(&cpu);
    assert(count_calls == previous + 1);
    return cpu.r[0];
}

static void test_style_motion(Cpu *cpu, uint32_t manager, uint32_t actor, uint32_t eq) {
    const uint32_t vt = aux+0x4000, resources = aux+1024, last = actor+3844+4*15;
    ST32(manager+28, actor);
    ST32(actor, vt); ST32(vt+20, MAIN_BASE+0x1070); // uPlayerQuest
    ST32(actor+240, aux+64);
    ST32(MAIN_BASE+0x2126a64, resources);
    ST32(resources, vt); ST32(vt+48, MAIN_BASE+0x100c); ST32(aux+1780, 1);
    assert(invoke(cpu, style_motion, actor, 59273, 7, 127, 0) == UINT32_MAX); // other style
    ST8(eq+1236, 7);
    Cpu saved = *cpu;
    assert(gu_actor_style(cpu, 0) == 0 && gu_actor_style(cpu, actor+4) == 0);
    assert(gu_actor_style(cpu, actor) == 59273);
    ST8(eq+1236, 2);
    assert(gu_actor_style(cpu, actor) == 0);
    ST8(eq+1236, 7);
    assert(!memcmp(cpu, &saved, sizeof saved));
    assert(invoke(cpu, style_motion, actor+4, 59273, 7, 127, 0) == UINT32_MAX); // off roster
    assert(invoke(cpu, style_motion, actor, 59273, 8, 127, 0) == UINT32_MAX);
    assert(invoke(cpu, style_motion, actor, 59273, 7, 128, 0) == UINT32_MAX);
    assert(invoke(cpu, style_motion, actor, 59273, 7, 127, 0) == UINT32_MAX && !LD32(last));
    bind_motion = true;
    assert(invoke(cpu, style_motion, actor, 59273, 7, 127, 0) == 0xf7f && LD32(last) == aux+1700);
    ST8(eq+1240, 1);
    assert(invoke(cpu, style_motion, actor, 59273, 7, 127, 0) == 0xfff); // female variant
    assert(invoke(cpu, style_motion, actor, 59273, 7, 126, 0) == UINT32_MAX); // missing clip
    ST32(MAIN_BASE+0x2126a64, 0);
}

// Run the real adapter with the same preference file used by a local hunter.
// The game still owns both the query result and the three equipment slots.
static void test_quest_arts(Cpu cpu) {
    assert(art_count && art_previous && save_update && save_previous && style_registry);
    // A legacy non-independent style uses zero to inherit the retail capacity.
    uint32_t passive = HEAP_BASE + 0xe70000;
    memset(G2H(passive), 0, 256);
    ST32(passive, 60004);
    ST32(passive+4, 3);
    assert(!invoke(&cpu, LD32(style_registry), passive, 0, 0, 0, 0));
    uint32_t manager = HEAP_BASE + 0xe50000, eq = manager + 124, record = eq + 4;
    uint32_t save = manager + 0x10000, actor = aux + 2048;
    ST32(MAIN_BASE + 0x1885b58, manager);
    ST32(actor + 5060, eq);
    ST8(actor + 0x13cc, 1);
    ST8(eq + 1236, 10);
    ST32(MAIN_BASE + 0x1628430, 2);
    const uint32_t prompt = 0x77f6f0, pending = 0x7824f4;
    memcpy(G2H(MAIN_BASE + prompt - 8), (uint32_t[]){0xe2870004, 0xebe5a0bd, 0xe3500000, 0x1a000013}, 16);
    memcpy(G2H(MAIN_BASE + pending - 8), (uint32_t[]){0xe2850004, 0xebe5953c, 0xe3500000, 0x1a000023}, 16);
    assert(!counter_query(cpu, record, prompt));  // no character yet
    FILE *f = sidecar(current, "wb");
    assert(fputs("{\"version\":2,\"slot\":0,\"data\":{\"weapon_styles\":{"
                 "\"10\":{\"selected\":60003},\"0\":{\"selected\":60001},\"1\":{\"selected\":61000},"
                 "\"3\":{\"selected\":60004},\"7\":{\"selected\":59273}}}}", f) >= 0);
    assert(!fclose(f));
    ST32(save+56, 1); ST32(save+60, 14);
    assert(invoke(&cpu, save_update, save, 0, 0, 0, 0) == 1);
    assert(counter_query(cpu, record, prompt) == 1);
    assert(counter_query(cpu, record, pending) == 1);
    assert(!counter_query(cpu, record, 0x4d10b8));  // other count consumer
    assert(!counter_query(cpu, record+4, prompt));  // not the local loadout
    assert(!LD32(eq+576) && !LD16(eq+580));
    equipped_arts = 2;
    assert(counter_query(cpu, record, pending) == 2);
    equipped_arts = 0;
    ST16(eq+578, 1);
    assert(!counter_query(cpu, record, pending));  // predecessor returned zero for a populated record
    ST16(eq+578, 0);
    ST8(manager+40028, 1);
    assert(!counter_query(cpu, record, prompt));  // Prowler
    ST8(manager+40028, 0);
    for (int w = 0; w < 3; ++w) {   // two slots, unavailable style, retail
        ST8(eq+1236, w);
        assert(!counter_query(cpu, record, prompt));
    }
    ST8(eq+1236, 3);
    assert(invoke(&cpu, LD32(style_registry+4), 3, 0, 0, 0, 0) == 60004);
    assert(!counter_query(cpu, record, pending));
    ST8(eq+1236, 10);
    ST32(actor+5060, eq+4);
    assert(!counter_query(cpu, record, prompt)); // temporary equipment
    ST32(actor+5060, eq);
    ST8(actor+0x13cc, 5);
    assert(!counter_query(cpu, record, prompt)); // other hunter
    ST8(actor+0x13cc, 1);
    assert(counter_query(cpu, record, prompt) == 1);
    ST32(MAIN_BASE + prompt, 0);
    assert(!counter_query(cpu, record, prompt)); // patched caller
    test_style_motion(&cpu, manager, actor, eq);
    ST32(MAIN_BASE + 0x1885b58, 0);
}

// A walkable outdoor village is required even for the same-carrier case. These
// probes exercise the guest API, with no direct writes to a real game or save.
static void test_town_guards(Cpu *cpu) {
    const uint32_t main = HEAP_BASE + 0xe80000, game = main + 0x4000, lobby = game + 0x1000;
    const uint32_t selector = lobby + 0x1000, area = selector + 0x1000;
    ST32(MAIN_BASE + 0x2126498, main);
    ST32(MAIN_BASE + 0x188ca48, game);
    ST32(MAIN_BASE + 0x18979f0, lobby);
    ST32(MAIN_BASE + 0x188ae38, selector);
    ST32(MAIN_BASE + 0x18843f0, area + 0x1000);
    ST32(main + 14368, 1);
    ST32(main + 14376, area);
    ST32(game + 28, 2);
    ST8(game + 76, 1);
    ST32(area + 0xb8, 1);
    RmTownV1 row = {0};
    assert(gu_town_call(cpu, 0, 0, &row) == -1); // unrelated top of stack
    ST32(area, MAIN_BASE + 0x17301fc);
    assert(!gu_town_call(cpu, 0, 0, &row) && !row.slot && row.retail == 1 && !row.key[0]);
    assert(gu_town_call(cpu, 0, 1, NULL) == -1); // already in retail Bherna
    assert(gu_town_call(cpu, 0, 8, NULL) == -1);
    assert(gu_town_call(cpu, 1, 1, NULL) == -1);
    assert(gu_town_call(cpu, 3, 0, NULL) == -1);
    online = 1;
    assert(gu_town_call(cpu, 1, 0, NULL) == -1);
    online = 0;
    ST8(game + 77, 1);
    assert(gu_town_call(cpu, 1, 0, NULL) == -1);
    ST8(game + 77, 0);
    ST32(lobby + 920, 13);
    assert(gu_town_call(cpu, 1, 0, NULL) == -1 && LD32(lobby + 920) == 13);
    ST32(lobby + 920, 0);
    ST8(selector + 0xd65, 1);
    assert(gu_town_call(cpu, 1, 0, NULL) == -1);
    ST8(selector + 0xd65, 0);
    ST32(selector + 0xd68, 229);
    assert(gu_town_call(cpu, 1, 0, NULL) == -1);
    ST32(selector + 0xd68, 0);
    assert(!gu_town_call(cpu, 1, 0, NULL) && !LD32(lobby + 920));
    assert(gu_town_call(cpu, 2, 0, NULL) == -1);
    // A world-map selection between the request and the next tick has priority.
    ST32(lobby + 920, 13);
    invoke(cpu, handler[TOWN_WALK], area, 0, 0, 0, 0);
    assert(LD32(lobby + 920) == 13 && LD32(area + 0xb8) == 1);
    ST32(lobby + 920, 0);

    // Start on retail Bherna, enter one/port, return via the original Bherna row.
    // The physical village stays 1. The route switches only on a committed move.
    const uint32_t out = area + 0x300;
    assert(!gu_town_call(cpu, 1, 0, NULL));
    invoke(cpu, handler[ARC_PATH], 0, out, 63, 1, 0);
    assert(!LD32(out));
    for (unsigned step = 0; step < 2; ++step) {
        if (step) ST32(lobby + 920, 5);
        invoke(cpu, handler[TOWN_WALK], area, 0, 0, 0, 0);
        assert(LD32(lobby + 920) == 5 && LD32(area + 0xb8) == 4);
        assert(gu_town_call(cpu, 0, 0, &row) == -1);
        ST32(area + 0xcc, 1);
        ST32(area + 0xc8, 1);
        invoke(cpu, handler[TOWN_CHANGE], area, 0, 0, 0, 0);
        ST32(lobby + 920, 0);
        ST32(area + 0xb8, 1);
        invoke(cpu, handler[TOWN_ENTER], area, 0, 0, 0, 0);
        assert(!gu_town_call(cpu, 0, 0, &row) && row.generation == step + 1);
        assert(row.retail == 1 && row.slot == 1 - step);
        const uint32_t answer = area + 0x380;
        ST8(answer, 1);
        assert(invoke(cpu, handler[QUEST_OPEN], 1, answer, 101, 0, 0) == 1);
        assert(invoke(cpu, handler[QUEST_OPEN], 1, answer, 102, 0, 0) == step);
        assert(LD8(answer) == step);
        invoke(cpu, handler[ARC_PATH], 0, out, 63, 2, 0); // unrelated village
        invoke(cpu, handler[ARC_PATH], 0, out, 63, 1, 1); // home
        assert(!LD32(out));
        invoke(cpu, handler[ARC_PATH], 0, out, 63, 1, 0);
        if (!step) assert(LD32(out) && !strcmp(G2H(LD32(out)), "rtown\\one\\port\\a00"));
        else assert(!LD32(out));
        ST32(out, 0);
    }
    assert(!gu_town_call(cpu, 1, 0, NULL));
    invoke(cpu, handler[TOWN_WALK], area, 0, 0, 0, 0);
    ST32(area + 0xcc, 1);
    invoke(cpu, handler[TOWN_CHANGE], area, 0, 0, 0, 0);
    ST32(lobby + 920, 0);
    ST32(area + 0xb8, 1);
    invoke(cpu, handler[TOWN_ENTER], area, 0, 0, 0, 0);
    ST32(area + 0xcc, 2);
    invoke(cpu, handler[TOWN_CHANGE], area, 0, 0, 0, 0);
    assert(invoke(cpu, handler[QUEST_OPEN], 1, area + 0x380, 102, 0, 0) == 1);
    invoke(cpu, handler[TOWN_ENTER], area, 0, 0, 0, 0);
    assert(!gu_town_call(cpu, 0, 0, &row) && row.slot == 1);
    invoke(cpu, handler[TOWN_ENTER], area, 0, 0, 0, 0);
    assert(!gu_town_call(cpu, 0, 0, &row) && row.slot == 0);
    ST32(MAIN_BASE + 0x2126498, 0);
    ST32(MAIN_BASE + 0x188ca48, 0);
    ST32(MAIN_BASE + 0x18979f0, 0);
    ST32(MAIN_BASE + 0x188ae38, 0);
    ST32(MAIN_BASE + 0x18843f0, 0);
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
    assert(gu_quest_class(10301) == 10301 && gu_quest_class(12000407) == 12000407);
    assert(gu_quest_class(12000408) == (invalid || full ? 12000408 : 10301));
    assert(gu_quest_class(12110409) == (invalid || full ? 12110409 : 100201));
    assert(gu_quest_class(10000123) == (invalid || full ? 10000123 : 101));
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
    RmTownV1 town = {.size = sizeof town};
    if (!full) {
        assert(!gu_town_call(&cpu, 1, 0, &town) && town.version == 1 && town.slot == 1);
        assert(town.retail == 1 && !strcmp(town.key, "one/port") && !strcmp(town.name, "Port"));
        assert(!gu_town_call(&cpu, 2, 0, &town) && !strcmp(town.key, "two/port"));
    }
    assert(gu_town_call(&cpu, 3, 0, &town) == -1);
    assert(gu_town_call(&cpu, 0, 0, &town) == -1);
    assert(gu_town_call(&cpu, 1, 0, NULL) == -1);
    if (!full) test_town_guards(&cpu);
    assert(!memcmp(&cpu, &saved, sizeof cpu));
    if (!full) monster_drive(&cpu);
    if (shared) {
        if (argc == 3) {
            test_slots(argv[2]);
            test_quest_arts(cpu);
        }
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
    test_interp_ranges();
    printf("Embedded GU adapter OK (%d hooks, %d originals)\n", hooks, prev);
}
