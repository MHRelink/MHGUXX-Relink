// Relink's GU 1.4 adapter runs in the same ARM address space as the tables it extends.
// Only explicit RM style submissions include executable code. Ordinary JSON is data only.
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include "rt.h"
#include "forge.h"
#include "interp.h"
#include "runtime_mod_internal.h"

#ifdef _WIN32
#define GU_SECTION ".section .rdata,\"dr\"\n"
#else
#define GU_SECTION ".pushsection .rodata\n"
#endif
__asm__(GU_SECTION ".balign 4\n.globl relink_gu\nrelink_gu:\n.incbin \"" GU_IMAGE "\"\n"
        ".globl relink_gu_end\nrelink_gu_end:\n"
#ifdef _WIN32
        ".text"
#else
        ".popsection"
#endif
);
extern const unsigned char relink_gu[], relink_gu_end[];

// layout.ld; code, data, bss and original-call slots are outside the heap and module ranges.
_Static_assert(GU_CONTENT_BASE >= PLUGIN2_END && GU_CONTENT_END < GUEST_SPACE, "GU content region");
static struct { uint32_t magic, start, apply, end, text_end, test, compat, trace; } image;
static bool shared_sdk, committed;
static uint32_t text, scratch;
#define APP_RUN (text + 0xb8692cu)
#define FILE_LIMIT (2u << 20)

static void gu_log(Cpu *c) {
    uint32_t p = c->r[0], n = c->r[1];
    if (n <= 4096 && kernel_mapped(p, n)) {
        LOG("[gu] %.*s\n", (int)n, (const char *)G2H(p));
        if (c->r[2] == 2) rm_host_content_error((const char *)G2H(p), n);
    }
    if (c->r[2] && c->r[2] != 2) FATAL("GU content adapter stopped\n");
}

// Sidecars have fixed names. A missing file is not the same as unreadable/empty/oversize data.
static int file_size(const char *rel) {
    char path[PATH_MAX];
    if (!g_save_dir || !*g_save_dir) return -2;
    int n = snprintf(path, sizeof path, "%s/%s", g_save_dir, rel);
    if (n < 0 || (size_t)n >= sizeof path) return -2;
    struct stat st;
    if (stat(path, &st)) return errno == ENOENT ? -1 : -2;
    if (!S_ISREG(st.st_mode) || st.st_size <= 0 || st.st_size > FILE_LIMIT) return -2;
    return (int)st.st_size;
}

static void gu_load(Cpu *c) {
    uint32_t slot = c->r[0], dest = c->r[1], size = c->r[2];
    c->r[0] = (uint32_t)-2;
    if (slot >= 3) return;
    char rel[64];
    snprintf(rel, sizeof rel, "save_0/relink-content-%u.json", slot);
    // Import a legacy character only on first use. Never overwrite the SDK file or mask a bad Relink file.
    if (shared_sdk && file_size(rel) == -1)
        snprintf(rel, sizeof rel, "save_0/mhgu-sdk-%u.json", slot);
    if (!dest) { c->r[0] = file_size(rel); return; }
    if (!size || size > FILE_LIMIT || !kernel_mapped(dest, size) || file_size(rel) != (int)size) return;
    void *bytes;
    int n;
    if (rm_host_save_read(rel, &bytes, &n, size)) return;
    if (n == (int)size) {
        memcpy(G2H(dest), bytes, size);
        c->r[0] = n;
    }
    free(bytes);
}

static void gu_store(Cpu *c) {
    uint32_t slot = c->r[0], p = c->r[1], n = c->r[2], backup = c->r[3];
    c->r[0] = 1;
    if (slot >= 3 || backup > 2 || !n || n > FILE_LIMIT || !kernel_mapped(p, n)) return;
    char rel[64];
    const char *suffix[] = {"", ".v1.bak", ".v2.bak"};
    snprintf(rel, sizeof rel, "save_0/relink-content-%u.json%s", slot, suffix[backup]);
    // Never replace a migration backup. Retrying the same migration is safe.
    int old = file_size(rel);
    if (old == -2) return;
    if (!backup || old == -1) {
        if (rm_host_save_write(rel, G2H(p), n)) return;
    }
    void *bytes;
    int len;
    if (rm_host_save_read(rel, &bytes, &len, FILE_LIMIT)) return;
    c->r[0] = len != (int)n || memcmp(bytes, G2H(p), n);
    free(bytes);
}

static bool in_text(uint32_t p) {
    return p >= GU_CONTENT_BASE + sizeof image && p < image.text_end && !(p & 3);
}

// RMS1 is trusted ARM code, not a sandbox. Never accept absolute pointers from the manifest.
typedef struct { uint32_t start, desc, end, frame, draw; } StyleImage;
static StyleImage loading;
static bool staging, refused;
static uint32_t style_bytes;
static struct { uint32_t frame, draw; } channels[64];
static unsigned nchannels;

static bool map_style(const uint32_t *data, uint32_t n) {
    // Linker header, ARM text, descriptor and data, sorted ELF32 REL pairs, then zero BSS.
    if (n < 60 || n > RM_STYLE_MAX || data[0] != 0x31534d52 || nchannels >= 64) return false;
    uint32_t code = data[1], rel = data[2], size = data[3];
    if (code <= 16 || rel > n || rel < 44 || code > rel - 44 || (code | rel) & 3 || (n - rel) & 7 ||
        size < n || size > RM_STYLE_MAX || style_bytes + size > (8u << 20)) return false;
    const uint32_t *desc = data + code / 4;
    uint32_t prev = 0, mask = 0;
    for (uint32_t i = rel / 4; i < n / 4; i += 2) {
        uint32_t offset = data[i];
        if (data[i+1] != 23 || (offset & 3) || offset <= prev || offset < code + 12 || offset > rel - 4 ||
            data[offset/4] < 16 || data[offset/4] >= size) return false;
        if (offset < code + 44) mask |= 1u << ((offset - code) / 4);
        prev = offset;
    }
    for (unsigned i = 3; i < 11; ++i) {
        if (i >= 7 && !desc[i]) continue;
        if (!(mask & (1u << i)) || desc[i] >= code || (desc[i] & 3)) return false;
    }
    uint32_t base = hle_try_alloc(size);
    if (!base) return false;
    style_bytes += size;  // HLE allocations remain resident even if a later preflight fails.
    memcpy(G2H(base), data, rel);
    for (uint32_t i = rel / 4; i < n / 4; i += 2) ST32(base + data[i], base + data[data[i]/4]);
    loading = (StyleImage){base + 16, base + code, base + size, desc[7] ? base + desc[7] : 0, desc[8] ? base + desc[8] : 0};
    interp_add_range(loading.start, loading.desc);
    return true;
}

// A failed module initialization must not publish callbacks or another owner's hooks.
typedef struct { uint32_t target, detour, out, old[2]; bool entry, external; } Hook;
#define HOOK_LIMIT 2048  // dispatch.c MAX_HOOKS
static Hook *pending;
static int count;

static bool attach(Hook *h) {
    static uint32_t tramp = GU_CONTENT_TRAMP;
    uint32_t target = h->target, out = h->out;
    if (target < text || target >= text + g_modules[0].text_size || (target & 3)) return false;
    if (!h->external && (!in_text(h->detour) ||
        (out && (out < image.text_end || out > image.end - 4 || (out & 3))))) return false;
    uint32_t next, entry = dispatch_function_at(target, &next);
    if (!entry || !dispatch_lookup(entry)) return false;
    h->entry = target == entry;
    if (h->entry) {
        if (!fnhook_room(target, out != 0)) return false;
        uint32_t prev = h->old[0] = fnhook_get(target);
        if (h->external && prev && !out) return false;  // a replacement must chain an existing owner
        if (out) {
            if (tramp >= GU_CONTENT_END || !fnhook_add_trampoline(tramp, prev ? prev : target, !prev)) return false;
            ST32(out, tramp);
            tramp += 16;
        }
        return fnhook_set(target, h->detour);
    }
    // Only the hand-written inline handlers replay the displaced instructions themselves.
    // Never relocate a function prologue into a slot (it may contain PC-relative loads).
    if (!next) next = text + g_modules[0].text_size;
    if (h->external && LD32(target) == 0xe51ff004u) return false;  // an inline site cannot chain
    if (out || target + 8 > next || dispatch_interpret(entry, next) < 0) return false;
    memcpy(h->old, G2H(target), 8);
    ST32(target, 0xe51ff004u);
    ST32(target + 4, h->detour);
    interp_code_changed();
    return true;
}

static void gu_attach(Cpu *c) {
    Hook h = {.target=c->r[0], .detour=c->r[1], .out=c->r[2]};
    if (c->r[3]) {
        c->r[0] = 0;
        if (!staging || !pending) return;
        if (count >= HOOK_LIMIT || (h.target | h.detour | h.out) & 3 ||
            h.detour < loading.start || h.detour >= loading.desc ||
            (h.out && (h.out < loading.desc + 44 || h.out > loading.end - 4))) {
            refused = true;
            return;
        }
        h.external = true;
    }
    if (!pending) {  // lazy hooks after startup
        c->r[0] = attach(&h);
        return;
    }
    if (count == HOOK_LIMIT) count = -1;
    if (count >= 0) pending[count++] = h;
    c->r[0] = 1;
}

typedef struct { Cpu *cpu; uint32_t buffer; } MonsterTraceContext;
static int gu_trace(void *opaque, uint32_t area, const RmMonsterTraceV1 *q, RmMonsterTraceResultV1 *out) {
    MonsterTraceContext *ctx = opaque;
    Cpu *c = ctx->cpu, saved = *c;
    // The checked action exchange owns these output bytes. Commands are
    // staged on the host until the callback returns. Leave no query data
    // behind, including on a failed callback or an empty command batch.
    _Static_assert(sizeof *q == 44 && sizeof *out == 64 &&
                   sizeof *q + sizeof *out <= sizeof(RmMonsterActionV1) * RM_ACTION_LIMIT, "trace ABI");
    uint8_t saved_bytes[sizeof *q + sizeof *out];
    memcpy(saved_bytes, G2H(ctx->buffer), sizeof saved_bytes);
    memcpy(G2H(ctx->buffer), q, sizeof *q);
    c->r[0] = area;
    c->r[1] = ctx->buffer;
    c->r[2] = ctx->buffer + sizeof *q;
    guest_call(c, image.trace);
    int rc = c->r[0] ? -1 : 0;
    *c = saved;
    if (!rc) memcpy(out, G2H(ctx->buffer + sizeof *q), sizeof *out);
    memcpy(G2H(ctx->buffer), saved_bytes, sizeof saved_bytes);
    return rc;
}

static void gu_magnet_spike(Cpu *c) {
    uint32_t ptr = c->r[0], len = c->r[1];
    RmMagnetSpikeV1 v;
    _Static_assert(sizeof v == 200, "magnet spike ABI");
    c->r[0] = 0;
    if (!ptr && !len) c->r[0] = rm_magnet_spike_frame(NULL);
    if (!ptr || len != sizeof v || !kernel_mapped(ptr, len)) return;
    memcpy(&v, G2H(ptr), sizeof v);
    if (v.size == sizeof v && v.version == 1) c->r[0] = rm_magnet_spike_frame(&v);
}

_Static_assert(sizeof(RmMonsterFrameV1) == 104, "monster frame ABI");
static void gu_monster(Cpu *c) {
    uint32_t owner = c->r[0], src = c->r[1];
    c->r[0] = RM_MONSTER_DEFAULT;
    RmMonsterViewV2 view;
    RmMonsterControlV2 out = {0};
    _Static_assert(sizeof view == 436 && sizeof out == 64, "monster exchange ABI");
    _Static_assert(sizeof(RmMonsterObservationV1) == 684, "monster observation ABI");
    const uint32_t prefix = sizeof view + sizeof out;
    bool extended = c->r[2] == prefix + sizeof(RmMonsterObservationV1);
    _Static_assert(sizeof(RmMonsterActionV1) == 80 && sizeof(RmMonsterActionStateV1) == 56 &&
                   offsetof(RmMonsterActionV1, data.pose.weight) == 20 &&
                   offsetof(RmMonsterActionV1, data.air.probe) == 20 &&
                   offsetof(RmMonsterActionV1, data.grip.offset) == 32 &&
                   offsetof(RmMonsterActionV1, data.grip.weight) == 44 &&
                   offsetof(RmMonsterActions, world) == 3460 && sizeof(RmMonsterWorldV1) == 1356 &&
                   offsetof(RmMonsterActions, combat) == 4816 && sizeof(RmMonsterCombatV1) == 72 &&
                   offsetof(RmMonsterCombatV1, accepted) == 16 && offsetof(RmMonsterCombatV1, bearing) == 68 &&
                   sizeof(RmMonsterActions) == 4888, "monster actions ABI");
    const uint32_t header = prefix + sizeof(RmMonsterObservationV1) + 4;
    bool combat = c->r[2] == header + sizeof(RmMonsterActions);
    bool world = combat || c->r[2] == header + offsetof(RmMonsterActions, combat);
    bool actions = world || c->r[2] == header + offsetof(RmMonsterActions, world);
    if (!owner || (!extended && !actions && c->r[2] != prefix) || !kernel_mapped(src, c->r[2])) return;
    memcpy(&view, G2H(src), sizeof view);
    if (actions) {
        uint32_t observed;
        memcpy(&observed, G2H(src + header - 4), sizeof observed);
        if (observed > 1) return;
        RmMonsterObservationV1 obs;
        if (observed) memcpy(&obs, G2H(src + prefix), sizeof obs);
        RmMonsterActions batch;
        batch.combat = (RmMonsterCombatV1){0};
        if (combat) {
            memcpy(&batch.combat, G2H(src + header + offsetof(RmMonsterActions, combat)), sizeof batch.combat);
            if (batch.combat.size != sizeof batch.combat || batch.combat.version != 1 ||
                batch.combat.instance != view.base.instance) return;
        }
        memcpy(batch.slots, G2H(src + header), sizeof batch.slots);
        batch.world.size = 0;
        if (world) memcpy(&batch.world, G2H(src + header + offsetof(RmMonsterActions, world)), sizeof batch.world);
        batch.count = UINT32_MAX;
        uint32_t dest = src + header + sizeof batch.slots;
        MonsterTraceContext ctx = {c, dest + 4};
        const RmMonsterTerrain terrain = {gu_trace, &ctx};
        c->r[0] = rm_monster_actions(owner, &view, &out, observed ? &obs : NULL, &batch, &terrain);
        memcpy(G2H(dest), &batch.count, sizeof batch.count);
        if (batch.count <= RM_ACTION_LIMIT)
            memcpy(G2H(dest + 4), batch.commands, batch.count * sizeof batch.commands[0]);
    } else if (extended) {
        RmMonsterObservationV1 obs;
        memcpy(&obs, G2H(src + prefix), sizeof obs);
        c->r[0] = rm_monster_observed(owner, &view, &out, &obs);
    } else {
        c->r[0] = rm_monster_think(owner, &view, &out);
    }
    memcpy(G2H(src + sizeof view), &out, sizeof out);
}

static uint32_t hud_entry, staged_hud;
static _Thread_local GuHudDraw hud_draw;
static _Thread_local int hud_menu;
static bool have_draw;
int gu_hud_enabled(void) { return hud_entry || have_draw; }
int gu_hud_menu_enabled(void) { return hud_entry != 0; }

// Updates do not depend on visible UI, the menu or the renderer.
void gu_styles_update(void *cpu, float dt) {
    if (!cpu || !nchannels) return;
    Cpu *c = cpu, saved = *c;
    for (unsigned i = 0; i < nchannels; ++i) if (channels[i].frame) {
        memcpy(&c->r[0], &dt, 4);
        guest_call(c, channels[i].frame);
        *c = saved;
    }
}

void gu_hud_frame(void *cpu, GuHudDraw draw, int menu, float w, float h, float dt) {
    if (!cpu || !draw || !gu_hud_enabled() || hud_draw) return;
    Cpu *c = cpu, saved = *c;
    hud_draw = draw;
    hud_menu = menu;
    if (hud_entry) {
        c->r[0] = menu;
        memcpy(&c->r[1], &w, 4);
        memcpy(&c->r[2], &h, 4);
        memcpy(&c->r[3], &dt, 4);
        guest_call(c, hud_entry);
        *c = saved;
    }
    if (!menu && w > 0 && w <= 16384 && h > 0 && h <= 16384) {
        for (unsigned i = 0; i < nchannels; ++i) if (channels[i].draw) {
            memcpy(&c->r[0], &w, 4);
            memcpy(&c->r[1], &h, 4);
            guest_call(c, channels[i].draw);
            *c = saved;
        }
    }
    hud_draw = NULL;
}

static void gu_hud(Cpu *c) {
    uint32_t op = c->r[0] >> 8, n = c->r[0] & 255, p = c->r[1];
    c->r[0] = 0;
    if (!op && !n && pending && !hud_entry && !staged_hud && in_text(p)) {
        staged_hud = p;
        c->r[0] = 1;
        return;
    }
    if (!hud_draw || !p || !op || op > 7 || (op <= 2) != !!hud_menu) return;
    if (hud_menu) {
        for (n = 0; n < 128; ++n) {
            if (p + n < p || !kernel_mapped(p + n, 1)) return;
            if (!LD8(p + n)) break;
        }
        if (!n || n == 128) return;
    } else if (op == 7) {  // one float2, then exactly n UTF-8 bytes
        if (!n || n > 120 || p > UINT32_MAX - 8 - n || !kernel_mapped(p, 8 + n)) return;
    } else if (op == 6) {
        if (n != 2 || !kernel_mapped(p, 16)) return;
    } else if (n < (op == 5 ? 3u : 2u) || n > 22 || !kernel_mapped(p, n * 8)) return;
    float width;
    memcpy(&width, &c->r[3], 4);
    c->r[0] = hud_draw(op, G2H(p), n, c->r[2], width);
}

static uint32_t submit(Cpu *c, const char *json, uint32_t size, uint32_t module) {
    memcpy(G2H(scratch), json, size);
    c->r[0] = scratch;
    c->r[1] = size;
    c->r[2] = rm_monster_batch_owner();
    c->r[3] = module;
    guest_call(c, image.apply);
    return c->r[0];
}

static uint32_t apply(Cpu *c, const char *json, uint32_t size) {
    if (count < 0 || !size || size > RM_CONTENT_BATCH_MAX) return 1;
    uint32_t bytes;
    const void *module = rm_style_batch(&bytes);
    if (module && !map_style(module, bytes)) {
        static const char error[] = "invalid RMS1 image or style module limit";
        rm_host_content_error(error, sizeof error - 1);
        return 1;
    }
    int before = count;
    staged_hud = 0;
    refused = false;
    staging = module != NULL;
    uint32_t rc = submit(c, json, size, module ? loading.desc | 1u : 0);
    staging = false;
    if (count < 0) return 1;
    if (rc || refused) {
        if (refused) LOG("[gu] invalid style hook request during initialization\n");
        if (module) count = before;
        else if (count != before) count = -1;
        return rc ? rc : 1;
    }
    int i = 0;
    for (; i < count; ++i) {
        if (attach(&pending[i])) continue;
        LOG("[gu] cannot attach at main+%x; reverting this batch's hooks\n", pending[i].target - text);
        rc = 1;
        break;
    }
    // No fallible hook operations after publishing an append-only style entry.
    if (!rc && module) rc = submit(c, json, size, loading.desc);
    if (rc) {
        while (i > 0) {
            Hook *h = &pending[--i];
            if (h->entry) fnhook_set(h->target, h->old[0]);
            else memcpy(G2H(h->target), h->old, 8);
        }
        interp_code_changed();
        count = module ? before : -1;
        return rc;
    }
    if (module) {
        channels[nchannels].frame = loading.frame;
        channels[nchannels++].draw = loading.draw;
        have_draw |= loading.draw != 0;
    }
    if (staged_hud) hud_entry = staged_hud;
    committed = true;
    count = 0;
    return 0;
}

static void app_run(Cpu *c) {
    // Single shot on the initialized game thread, before any resource tables are loaded.
    fnhook_set_outer(APP_RUN, 0);
    Cpu saved = *c;
    c->r[0] = text;
    c->r[1] = scratch + RM_CONTENT_BATCH_MAX;
    pending = calloc(HOOK_LIMIT, sizeof *pending);
    if (pending) guest_call(c, image.start);
    bool mixed = forge_has_legacy_sdk();
    if (pending && !c->r[0] && mixed) {
        guest_call(c, image.compat);  // r0 = 0: preflight only; no public descriptors yet
        if (c->r[0]) LOG("[gu] SDK service collision; keeping legacy provider\n");
    }
    runtime_mods_content_drain(c, pending && !c->r[0] ? apply : NULL);
    free(pending);
    pending = NULL;
    if (mixed && committed) {
        c->r[0] = 1;
        guest_call(c, image.compat);
        shared_sdk = true;
        forge_use_builtin_sdk();
    }
    *c = saved;
    fnhook_call_next(c, APP_RUN);
}

void gu_content_init(void) {
    text = g_modules[0].base + g_modules[0].text_off;
    size_t size = (uintptr_t)relink_gu_end - (uintptr_t)relink_gu;
    if (size < sizeof image) FATAL("missing GU content adapter\n");
    memcpy(&image, relink_gu, sizeof image);
    if (image.magic != 0x31475552 || image.end > GU_CONTENT_TRAMP || image.end <= GU_CONTENT_BASE ||
        size > image.end - GU_CONTENT_BASE || image.text_end > GU_CONTENT_BASE + size || image.test ||
        !in_text(image.start) || !in_text(image.apply) || !in_text(image.compat) || !in_text(image.trace))
        FATAL("invalid GU content adapter\n");
    uint32_t services[] = {loader_find_symbol("memalign"), loader_find_symbol("free"),
        hle_register("gu:attach", gu_attach), hle_register("gu:log", gu_log),
        hle_register("gu:load", gu_load), hle_register("gu:store", gu_store),
        hle_register("gu:monster", gu_monster), hle_register("gu:hud", gu_hud),
        hle_register("gu:magnet_spike", gu_magnet_spike)};
    scratch = hle_try_alloc(RM_CONTENT_BATCH_MAX + sizeof services);
    if (!services[0] || !services[1] || !services[8] || !scratch ||
        !fnhook_set_outer(APP_RUN, hle_register("gu:run", app_run))) {
        LOG("[gu] startup unavailable: check GU 1.4.0 and runtime limits\n");
        runtime_mods_content_drain(NULL, NULL);
        return;
    }
    memcpy(G2H(scratch + RM_CONTENT_BATCH_MAX), services, sizeof services);
    kernel_map_region(GU_CONTENT_BASE, image.end - GU_CONTENT_BASE, 4, 3);
    memcpy(G2H(GU_CONTENT_BASE), relink_gu, size);
    memset(G2H(GU_CONTENT_BASE + size), 0, image.end - GU_CONTENT_BASE - size);
    kernel_map_region(GU_CONTENT_TRAMP, GU_CONTENT_END - GU_CONTENT_TRAMP, 3, 5);
    interp_add_range(GU_CONTENT_BASE, image.text_end);
}
