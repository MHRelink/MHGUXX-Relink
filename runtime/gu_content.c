// Relink's GU 1.4 adapter runs in the same ARM address space as the tables it extends.
// No module loader, plugin enumeration, dynamic exports or external service lookups.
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
static struct { uint32_t magic, start, apply, end, text_end, test, compat; } image;
static bool shared_sdk, committed;
static uint32_t text, scratch;
#define APP_RUN (text + 0xb8692cu)
#define FILE_LIMIT (2u << 20)

static void gu_log(Cpu *c) {
    uint32_t p = c->r[0], n = c->r[1];
    if (n <= 4096 && kernel_mapped(p, n)) LOG("[gu] %.*s\n", (int)n, (const char *)G2H(p));
    if (c->r[2]) FATAL("GU content adapter stopped\n");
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

// The guest prepares the private registries first. Do not expose menu/save hooks for
// rejected batches. Hold only the current startup requests, never mod-supplied addresses.
typedef struct { uint32_t target, detour, out, old[2]; bool entry; } Hook;
#define HOOK_LIMIT 2048  // dispatch.c MAX_HOOKS
static Hook *pending;
static int count;

static bool attach(Hook *h) {
    static uint32_t tramp = GU_CONTENT_TRAMP;
    uint32_t target = h->target, out = h->out;
    if (target < text || target >= text + g_modules[0].text_size || (target & 3) || !in_text(h->detour)) return false;
    if (out && (out < image.text_end || out > image.end - 4 || (out & 3))) return false;
    uint32_t next, entry = dispatch_function_at(target, &next);
    if (!entry || !dispatch_lookup(entry)) return false;
    h->entry = target == entry;
    if (h->entry) {
        if (!fnhook_room(target, out != 0)) return false;
        uint32_t prev = h->old[0] = fnhook_get(target);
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
    if (out || target + 8 > next || dispatch_interpret(entry, next) < 0) return false;
    memcpy(h->old, G2H(target), 8);
    ST32(target, 0xe51ff004u);
    ST32(target + 4, h->detour);
    interp_code_changed();
    return true;
}

static void gu_attach(Cpu *c) {
    Hook h = {.target=c->r[0], .detour=c->r[1], .out=c->r[2]};
    if (!pending) {  // lazy hooks after startup
        c->r[0] = attach(&h);
        return;
    }
    if (count == HOOK_LIMIT) count = -1;
    if (count >= 0) pending[count++] = h;
    c->r[0] = 1;
}

_Static_assert(sizeof(RmMonsterFrameV1) == 104, "monster frame ABI");
static void gu_monster(Cpu *c) {
    uint32_t owner = c->r[0], src = c->r[1];
    c->r[0] = RM_MONSTER_DEFAULT;
    RmMonsterViewV2 view;
    RmMonsterControlV2 out = {0};
    _Static_assert(sizeof view == 436 && sizeof out == 64, "monster exchange ABI");
    if (!owner || c->r[2] != sizeof view + sizeof out || !kernel_mapped(src, c->r[2])) return;
    memcpy(&view, G2H(src), sizeof view);
    c->r[0] = rm_monster_think(owner, &view, &out);
    memcpy(G2H(src + sizeof view), &out, sizeof out);
}

static uint32_t apply(Cpu *c, const char *json, uint32_t size) {
    if (count < 0 || !size || size > RM_CONTENT_BATCH_MAX) return 1;
    memcpy(G2H(scratch), json, size);
    c->r[0] = scratch;
    c->r[1] = size;
    c->r[2] = rm_monster_batch_owner();
    int before = count;
    guest_call(c, image.apply);
    if (count < 0) return 1;
    if (c->r[0]) {
        // Do not let the next mod publish hooks staged by a partially applied batch.
        if (count != before) count = -1;
        return c->r[0];
    }
    for (int i = 0; i < count; ++i) {
        if (attach(&pending[i])) continue;
        LOG("[gu] cannot attach at main+%x; reverting this batch's hooks\n", pending[i].target - text);
        while (i > 0) {
            Hook *h = &pending[--i];
            if (h->entry) fnhook_set(h->target, h->old[0]);
            else memcpy(G2H(h->target), h->old, 8);
        }
        interp_code_changed();
        count = -1;
        return 1;
    }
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
        !in_text(image.start) || !in_text(image.apply) || !in_text(image.compat)) FATAL("invalid GU content adapter\n");
    uint32_t services[] = {loader_find_symbol("memalign"), loader_find_symbol("free"),
        hle_register("gu:attach", gu_attach), hle_register("gu:log", gu_log),
        hle_register("gu:load", gu_load), hle_register("gu:store", gu_store),
        hle_register("gu:monster", gu_monster)};
    scratch = hle_try_alloc(RM_CONTENT_BATCH_MAX + sizeof services);
    if (!services[0] || !services[1] || !scratch || !fnhook_set_outer(APP_RUN, hle_register("gu:run", app_run))) {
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
