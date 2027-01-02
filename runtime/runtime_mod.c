// Relink Runtime Mods — Phase 1 host core (loader, Lua settings bridge, events, managed hooks).
// Forge is untouched and unbridged: this file never calls Forge APIs, and Forge does not call it.
#define _GNU_SOURCE
#include <ctype.h>
#include "effects_owner.h"
#include <dirent.h>
#include <errno.h>
#include <stdarg.h>
#include <stdbool.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "cpu.h"
#include "camera_jitter.h"
#include "overlay.h"
#include "rt.h"
#include "runtime_mod.h"
#include "runtime_mod_exit.h"
#include "runtime_mod_internal.h"
#include "runtime_mod_identity.h"
#include "mod_handshake_deps.h"
#include "effects_owner.h"
#include "runtime_mod_pcm.h"
#include "runtime_mod_lua.h"
#include "runtime_mod_wasm.h"
#include "interp.h"
#include "romfs.h"
#include "runtime_mod_ui.h"
#include "mod_handshake_host.h"
#include "mod_native.h"
#include "mod_native_camera.h"
#include "mod_native_content.h"
#include "mod_native_render.h"
#include "mod_native_net.h"
#include "mod_native_proxy.h"
#include "mod_native_call.h"
#include "mod_native_touch.h"
#include "mod_native_touch_stream.h"
#include "touch_track.h"
#include "touch_buttons.h"
#include "runtime_render_hooks.h"
#include "runtime_mod_scene.h"
#include "runtime_mod_gameplay.h"
#include "settings_locale.h"
#include "../updater/updater.h"  // sha256: content_hash (raw content_meta) and mapping digest

#ifdef _WIN32
#include <direct.h>
#include <windows.h>
#define rm_mkdir(p) _mkdir(p)
#define rm_strcasecmp _stricmp
#define strtok_r strtok_s
#else
#include <dlfcn.h>
#include <unistd.h>
#define rm_mkdir(p) mkdir((p), 0755)
#define rm_strcasecmp strcasecmp
#endif

#if defined(MHGU_OHOS)
#define RM_NATIVE_DESKTOP 0  // OHOS: no native B layer yet (dlopen from the HAP's data folder isn't wired)
#else
#define RM_NATIVE_DESKTOP 1  // desktop + Android (`.so` built for the device ABI; dlopen from the app's runtime_mods/)
#endif

// Replace an existing file with a staged one: POSIX rename() overwrites atomically; Windows rename() fails when the
// destination exists, so use MoveFileEx(REPLACE_EXISTING) (atomic replace on the same volume).
static int rm_replace_file(const char *from, const char *to) {
#if defined(_WIN32)
    return MoveFileExA(from, to, MOVEFILE_REPLACE_EXISTING) ? 0 : -1;
#else
    return rename(from, to);
#endif
}

#define RM_MAX_CALL_DEPTH 64
#define RM_MAX_AROUND 128
#define RM_MAX_FILE (1024 * 1024)
#define RM_ERROR_LIMIT 3

typedef struct {
    int active;
    int slot;
    RmMod *mod;
    uint32_t addr;
    int point_id;
    int phase;
    int priority;
    uint64_t seq;
    int fn_ref;
    int flags;
    int is_native;
    int is_wasm;
    void *nfn;
    void *nuser;
    void *wfn;
    int reported_short;
    uint32_t style_filter;  // optional (registered style id << 2) | entry actor register
    struct RmHookStats *stats;
} RmHook;

// One per traced registration, retained through removal until host shutdown.
// F1 walks a published snapshot instead of the growing hooks vector. Dispatch
// only updates relaxed counters, never strings or lists.
typedef struct RmHookStats {
    struct RmHookStats *prev;
    RmHook *hook, *last_blocker;
    uint64_t calls, next, skip, no_next, errors, missed;
} RmHookStats;

typedef struct {
    int active;
    RmMod *mod;
    char name[40];
    int priority;
    uint64_t seq;
    int fn_ref;
    int is_native;
    int is_wasm;
    void *nfn;
    void *nuser;
    void *wfn;
} RmEvent;

typedef struct RmConflict {
    int active;
    int kind;
    char detail[320];  // B1.2b: room for a full logical key in identity/reserved diagnostics
    // Structured attribution for the report. Never export the raw detail, byte values or pointers.
    // For HOOK_WRITE keep the first sample even when values change every frame.
    uint32_t addr;
    int slot;
    const RmMod *earlier, *later;
    uint64_t occurrences;
    // B1.2b attribution for mapping-reserved numeric conflicts and logical-key identity conflicts: owner names are
    // copied (the mapping owner may be disabled/uninstalled, so RmMod pointers can be absent); identity_key is the
    // reserved/requested key ("" for other conflict kinds). owner_ids = existing/reserved owners, then acting mod.
    char owner_ids[4][64];
    int nowner_ids;
    char identity_key[RM_IDENTITY_KEY_MAX + 1];
    struct RmConflict *next_write;
} RmConflict;

typedef struct RmCallTrack {
    RmMod *writer;
    RmMod *reader;
    uint32_t value;
} RmCallTrack;

struct RmCall {
    int active;
    uint64_t id;
    int point_id;
    uint32_t addr;
    Cpu *cpu;
    uint32_t entry_sp, entry_lr, origin_flags;
    uint32_t args[4];
    uint32_t result;
    uint32_t result_r[3];  // result r1-r3 (r0 stays in `result`)
    RmMod *cur_mod;
    int cur_phase;
    RmHook **around;  // points at runtime_mod_hook_enter's stack list (only used while that call is active)
    int naround;
    RmHook *replace;
    // Hook write merge/conflict slots: 0..3 = r0-r3, 4..7 = stack args 4..7 (entry_sp+0..12), 8 = result r0,
    // 9..11 = result r1-r3. Stack args 8..71 (index) are tracked in xtrack[]; deeper stack words and VFP stay
    // last-write-wins without conflict rows.
    RmCallTrack track[12];
    RmCallTrack xtrack[64];
    int terminal_done;
    int instruction_hook;
    int insn_skip;
    uint32_t insn_next_pc;
    int replace_run;
    int short_recorded;
    RmMod *short_by;
    int nframes;
    // Keep last. Each AROUND frame is initialized on push, including error recovery.
    struct {
        int idx;
        int next_called;
        uint32_t cached;
        uint32_t cached_r[3];  // cached result r1-r3 for repeated call_next (r0 in cached)
        int skip_requested;
        uint64_t cached_d0;
    } frames[RM_MAX_AROUND];
};
_Static_assert(offsetof(RmCall, frames) + sizeof(((RmCall *)0)->frames) == sizeof(RmCall),
               "RmCall fields must precede the lazily initialized frames");

typedef struct {
    char name[48];  // owned copy of the name passed to rm_host_point_register (static strings from L1 are fine)
    uint32_t off;
    uint32_t addr;
    int id;
} RmPoint;

#define RM_MAX_DEPS 32
#define RM_MAX_ORDER 16
#define RM_MAX_PROVIDES 16
#define RM_MAX_ADVISORIES 8
#define RM_MAX_F1_ADVISORY_ROWS 64
#define RM_MAX_LOGGED_SKIPPED 8

enum {
    RM_DEP_REQUIRED = 1,
    RM_DEP_OPTIONAL = 2,
    RM_DEP_CONFLICT = 3,
    RM_DEP_RECOMMENDS = 4,    // advisory only: never fails a load
    RM_DEP_SUGGESTS = 5,      // hint only: never fails a load
    RM_DEP_SOFT_CONFLICT = 6, // warning only: never fails a load
};
enum { BATCH_NONE, BATCH_PENDING, BATCH_REGISTERED, BATCH_REJECTED, BATCH_UNAVAILABLE };
typedef struct {
    char id[64];
    char range[128];
    int kind;
} RmDep;

// One non-failing advisory recorded for a loaded mod (recommends / suggests / soft conflict).
typedef struct {
    char kind[16];      // recommends | suggests | soft-conflicts
    char target[64];    // dependency/conflict name as written (mod id or provides alias)
    char range[128];
    char reason[192];
    char fix[112];      // suggested fix shown in logs and F1 rows
} RmAdvisory;

// Capability requirement declared in mod.ini ([mod] requires_capabilities / optional_capabilities).
// Declared before RmKnown so the compatibility report can keep declarations after the manifest is freed.
#define RM_MAX_CAPABILITY_REQS 16
typedef struct {
    uint32_t id;          // RM_CAP_* (numeric; stable, never reused)
    uint32_t min_version; // 1 unless "0x....@N" was declared
} RmCapabilityReq;

typedef struct {
    char id[64];
    char folder[256];      // on-disk folder name under H->dir (OS native path encoding; may differ from id)
    char name[64];
    char version[16];      // manifest version (management/list view; not the loaded mod's copy)
    int enabled;           // requested for next startup
    int boot_enabled;      // selection at this startup
    int boot_planned;      // enabled and manifest parsed OK: this mod entered the loader plan
    int failed;
    char diagnostic[352];  // init failure OR final content rejection, never another mod's last error
    char native_file[128];
    atomic_int batch;      // publish the game thread's rejection text to the management panel
    uint32_t batch_rc;
    // Written only during GU registration. Published by the final atomic batch state.
    struct RmContentNote *notes;
    unsigned nnotes, cap_notes, accepted_batches;
    bool notes_incomplete;
    char kind[16];         // lua|native|wasm (management view)
    char deps[220];        // required/optional/conflict declarations, for the management view
    char author[64];       // optional manifest metadata (unified panel / mod list)
    char description[256];
    char homepage[128];
    char license[48];
    RmDep dep_list[RM_MAX_DEPS];  // structured dependencies for status reporting
    int ndeps;
    char provides[RM_MAX_PROVIDES][64];  // [mod] provides aliases (validated manifest names)
    int nprovides;
    RmAdvisory advisories[RM_MAX_ADVISORIES];  // non-failing advisories (recommends/suggests/soft conflicts)
    int nadvisories;
    char advisory[512];    // joined advisory summary for the management panel help
    // Declared manifest metadata retained for compatibility.json schema 2 (copied by known_manifest while
    // the manifest is alive; zero when the manifest did not parse). Never used for dispatch decisions.
    uint32_t declared_abi_min, declared_abi_max;  // manifest native_abi_min/max (0 = unspecified)
    RmCapabilityReq requires_caps[RM_MAX_CAPABILITY_REQS];
    int nrequires_caps;
    RmCapabilityReq optional_caps[RM_MAX_CAPABILITY_REQS];
    int noptional_caps;
} RmKnown;

#define RM_MAX_PATCH_LEN 64

typedef struct {
    int active;
    RmMod *mod;
    uint32_t addr;
    int len;
    uint8_t bytes[RM_MAX_PATCH_LEN];
    char label[48];
    uint64_t seq;
} RmPatch;

typedef struct {
    uint32_t addr;
    uint8_t orig;
} RmPatchOrig;

typedef struct {
    int active;
    RmMod *mod;
    uint32_t addr;
    uint32_t fn_lo, fn_hi;  // the containing function (forced-interpret range / per-function JIT bypass)
    int phase;
    int priority;
    uint64_t seq;
    int fn_ref, is_native, is_wasm;
    void *nfn, *nuser, *wfn;
} RmInsnHook;

typedef struct {
    int active;
    int input;      // default 1; 0 = HUD: no input capture, NoInputs window
    int has_pos;    // HUD fixed position (logical 1280x720 space)
    float pos_x, pos_y;
    int has_size;   // optional explicit size (HUD: content is raw draw list, so auto-resize cannot see it)
    float w, h;
    RmHudFn hud;
    int wasm_hud;   // non-interactive foreground, wfn instead of a native pointer
    uint64_t focus_seq;  // opt-in, suspend the settings page while editing
    int page;       // 1 = full-page view (rm.ui_page): fills the overlay, title bar with close, captures input
    RmMod *mod;
    char title[96];
    int fn_ref, is_native, is_wasm;
    void *nfn, *nuser, *wfn;
    uint64_t seq;
} RmUiPanel;

typedef struct { uint32_t addr, size; int used; } RmGuestBlock;
// Host-level content ID claims (cross-mod collision guard for custom piece IDs / icon slots / reserved IDs).
// A mod's claims are released when it is rolled back or when Runtime Mods shut down; no claim survives a mod.
// U28a: id is u32 so the 8 catalog-only kinds (item/equipment/trait/monster/quest/map/recipe/custom) can use
// 0x100..0xffffffff (custom 1..0xffffffff) host-side IDs; guest-bound kinds keep their u16/u8 ranges.
typedef struct { RmMod *owner; uint8_t kind; uint32_t id; char *json; } RmClaim;
// P2.1 global equipment/content instances: per-save/item instances referencing a catalog (kind, content_id) with a level and
// optional JSON properties; owned by the creating mod, visible to all loaded mods, released on unload/shutdown.
typedef struct { uint32_t id; RmMod *owner; uint8_t kind; uint32_t content_id; uint32_t level; char *json; } RmInstance;

struct RmHost {
    int initialized;
    int active;
    int shutting_down;
    char dir[PATH_MAX];
    char port_version[64];
#define RM_MAX_POINTS 32
    RmPoint points[RM_MAX_POINTS];
    int npoints;  // registered by gameplay layer via rm_host_point_register (generic point table)
    // Dynamic vectors (Phase 3): no fixed mod/hook/event/setting/... caps; grow on demand (memory-bound).
    RmMod **mods; int nmods, cap_mods;
    RmSetting **settings; int nsettings, cap_settings;
    RmHook **hooks; int nhooks, cap_hooks;
    int trace_hooks;
    int report_result;
    RmHookStats *hook_stats;
    RmInsnHook **insns; int ninsns, cap_insns;
    RmUiPanel **panels; int npanels, cap_panels;
    RmEvent **events; int nevents, cap_events;
    RmKnown **known; int nknown, cap_known;
    struct { int draft, saved; } *ui_order;  // positions for next startup, indexing the immutable discovery order
    int auto_enable;
    struct RmManifest *plans; int nplans;
    RmPatch **patches; int npatches, cap_patches;
    RmPatchOrig *patch_orig; int npatch_orig, cap_patch_orig;
    RmConflict **conflicts; int nconflicts, cap_conflicts;
    RmConflict *write_conflicts[64];  // non-owning buckets into conflicts, reset with the host
    RmGuestBlock *guest_blocks; int nguest_blocks, cap_guest_blocks;  // guest_alloc arena (HLE heap + reuse)
    RmClaim *claims; int nclaims, cap_claims;
    RmInstance *instances; int ninstances, cap_instances; uint32_t next_instance_id;                       // content ID claims (see rm_host_content_claim)
    // B1.2b identity mapping (<dir>/.identity/mapping.json), loaded at runtime_mods_init before any mod runs.
    // identity_ok=1: mapping loaded/valid (an absent file is the empty mapping, version 0, digest of "[]");
    // identity_ok=0: unavailable (load/validation failure; the file is never overwritten, keyed meta fails).
    int identity_ok;
    int64_t identity_version;
    char identity_digest[RM_IDENTITY_HASH_LEN + 1];
    char identity_unavailable[192];
    RmIdentityEntry *identity_entries;
    int nidentity, cap_identity;
    // P4.3 input snapshots (polled once in runtime_mods_frame; independent of Forge's takes)
    int input_key;
    int input_codes[96], input_prev[96], ninput, nprev;
    float mouse_x, mouse_y, mouse_dx, mouse_dy;
    uint32_t mouse_buttons, mouse_prev;
    int mouse_inside;
    float stick_lx, stick_ly, stick_rx, stick_ry;
    int touch_down;
    float touch_x, touch_y;
    uint64_t next_seq;
    uint64_t next_call_id;
    RmMod *lua_mod;
    int lua_phase;
    int nfailed;
    char identity_action_msg[192];
    char last_init_error[512];
    char last_error[400];
    char event_q[64][40];
    double event_dt[64];
    int q_head, q_tail, q_count;
    uint64_t originals_total;
    uint64_t hook_calls_total;
};

static RmHost g_host;
static RmHost *H = &g_host;
static pthread_mutex_t conflict_mu = PTHREAD_MUTEX_INITIALIZER;
static pthread_mutex_t identity_mu = PTHREAD_MUTEX_INITIALIZER;
// F1 may run while a mod registers or withdraws a handler. Only protect
// structural publication and the on-demand copy. Dispatch never takes this lock.
static pthread_mutex_t report_mu = PTHREAD_MUTEX_INITIALIZER;
static void report_deactivate(int *flag) {
    pthread_mutex_lock(&report_mu);
    *flag = 0;
    pthread_mutex_unlock(&report_mu);
}

#define RM_COMPAT_ACTION "rm.manage:export-compat"
#define RM_COMPAT_FILE "compatibility.json"
#define RM_IDENTITY_BACKUP_ACTION "rm.manage:identity-backup"
#define RM_IDENTITY_PRUNE_ACTION "rm.manage:identity-prune-orphans"
#define RM_IDENTITY_RESTORE_ACTION "rm.manage:identity-restore-backup"
static int export_compat_report(void);

typedef struct {
    int ok;
    int has_backup;
    int64_t version;
    int total, active, disabled, orphan;
    char digest[RM_IDENTITY_HASH_LEN + 1];
    char unavailable[192];
} RmIdentityUiSummary;

static void identity_ui_summary(RmIdentityUiSummary *out);
static int identity_backup_save(char *msg, size_t msgsz);
static int identity_prune_orphans(int *pruned_out, char *msg, size_t msgsz);
static int identity_restore_backup(char *msg, size_t msgsz);

static void set_error(const char *fmt, ...);
void rm_host_set_error(const char *fmt, ...);

// Append a zeroed element to a pointer vector (arr is T**; n/cap are its count/capacity); NULL on OOM.
static void *vec_new(void ***arr, int *n, int *cap, size_t sz) {
    if (*n >= *cap) {
        int nc = *cap ? *cap * 2 : 16;
        void **na = realloc(*arr, (size_t)nc * sizeof *na);
        if (!na) { set_error("out of memory"); return NULL; }
        *arr = na;
        *cap = nc;
    }
    void *p = calloc(1, sz);
    if (!p) { set_error("out of memory"); return NULL; }
    (*arr)[(*n)++] = p;
    return p;
}
static void *vec_grow_contig(void **arr, int *n, int *cap, size_t elem_sz) {
    if (*n >= *cap) {
        int nc = *cap ? *cap * 2 : 64;
        void *na = realloc(*arr, (size_t)nc * elem_sz);
        if (!na) { set_error("out of memory"); return NULL; }
        *arr = na;
        *cap = nc;
    }
    return (char *)*arr + (size_t)(*n) * elem_sz;  // caller increments n
}
extern uint32_t (*g_interp_insn_hook)(Cpu *c, uint32_t pc);                // in interp.c: BEFORE
extern uint32_t (*g_interp_insn_after)(Cpu *c, uint32_t pc, uint32_t next);  // in interp.c: AFTER (next override)
extern int (*g_interp_insn_need_interp)(uint32_t entry);                     // in interp.c: per-function JIT bypass
static int patch_addr_in_code(uint32_t addr);
static int mod_skip(RmMod *m);
#include "runtime_mod_effects.inc"
static RmCall *active_call_by_id(long long call_id);
// Game, audio and draw threads can enter unrelated hooks concurrently.
static __thread RmCall *t_call_stack[RM_MAX_CALL_DEPTH];
static __thread int t_call_depth, t_next_depth;
static __thread RmCall *t_lua_call;
// A callback from guest_exec or a guest_call may re-enter the guest.
// Descend from the actual executing stack, not the suspended game CPU.
static __thread Cpu *t_guest_cpu;
static Cpu *guest_current(void) { return t_guest_cpu ? t_guest_cpu : kernel_current_cpu(); }
static void guest_run(Cpu *cpu, int interpreted) {
    Cpu *prev = t_guest_cpu;
    t_guest_cpu = cpu;
    if (interpreted) interp_run(cpu);
    else rt_dispatch(cpu);
    t_guest_cpu = prev;
}
static __thread RmMod *g_native_running;  // native (B layer) callback currently on this thread, for crash attribution

const char *runtime_mods_native_crash(void) {
    RmMod *m = (RmMod *)g_native_running;
    return m ? m->id : NULL;
}

static uint64_t now_ns(void) { return plat_now_ns(); }

void runtime_mods_events_emit(const char *name, double dt);

// ----------------------------------------------------------------------------- logging / messages

static __thread RmErrorCapture *t_error_sink;
RmErrorCapture *rm_host_capture_error(RmErrorCapture *dst) {
    RmErrorCapture *prev = t_error_sink;
    t_error_sink = dst;
    return prev;
}

static void set_error(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    if (t_error_sink) {
        va_list copy;
        va_copy(copy, ap);
        vsnprintf(t_error_sink->text, sizeof t_error_sink->text, fmt, copy);
        va_end(copy);
    }
    vsnprintf(H->last_error, sizeof H->last_error, fmt, ap);
    va_end(ap);
    LOG("[rm] %s\n", H->last_error);
}

void rm_host_set_error(const char *fmt, ...) {
    va_list ap;
    char msg[300];
    va_start(ap, fmt);
    vsnprintf(msg, sizeof msg, fmt, ap);
    va_end(ap);
    set_error("%s", msg);
}

static RmKnown *known_find(const char *id);

static void set_init_error(const char *id, const char *fmt, ...) {
    char reason[512];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(reason, sizeof reason, fmt, ap);
    va_end(ap);
    RmKnown *k = id ? known_find(id) : NULL;
    if (k) snprintf(k->diagnostic, sizeof k->diagnostic, "%.351s", reason);
    snprintf(H->last_init_error, sizeof H->last_init_error, "%s%s%s", id ? id : "", id ? ": " : "", reason);
    H->nfailed++;
    LOG("[rm] load error: %s\n", H->last_init_error);
}

const char *rm_host_last_error(void) { return H->last_error; }
const char *runtime_mods_last_error(void) { return H->last_error; }
const char *runtime_mods_last_init_error(void) { return H->last_init_error; }

// ----------------------------------------------------------------------------- small helpers

static char *read_file_alloc(const char *path, size_t *len_out) {
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    if (fseek(f, 0, SEEK_END) != 0) { fclose(f); return NULL; }
    long n = ftell(f);
    if (n < 0 || n > RM_MAX_FILE) { fclose(f); return NULL; }
    if (fseek(f, 0, SEEK_SET) != 0) { fclose(f); return NULL; }
    char *b = malloc((size_t)n + 1);
    if (!b) { fclose(f); return NULL; }
    size_t rd = fread(b, 1, (size_t)n, f);
    fclose(f);
    if (rd != (size_t)n) { free(b); return NULL; }
    b[n] = 0;
    if (len_out) *len_out = (size_t)n;
    return b;
}

static char *trim(char *s) {
    while (*s && isspace((unsigned char)*s)) s++;
    char *e = s + strlen(s);
    while (e > s && isspace((unsigned char)e[-1])) *--e = 0;
    return s;
}

// Append formatted text to a bounded string builder, truncating on overflow.
static void str_appendf(char *buf, size_t cap, const char *fmt, ...) {
    if (!buf || !cap) return;
    size_t len = strlen(buf);
    if (len + 1 >= cap) return;
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf + len, cap - len, fmt, ap);
    va_end(ap);
}

// Validate one multi-byte UTF-8 sequence starting at p (returns 2..4 on valid non-ASCII UTF-8, 0 otherwise).
static int utf8_multibyte_len(const unsigned char *p) {
    unsigned char b0 = p[0];
    if (b0 >= 0xC2 && b0 <= 0xDF) {
        return (p[1] & 0xC0) == 0x80 ? 2 : 0;
    }
    if (b0 >= 0xE0 && b0 <= 0xEF) {
        unsigned char b1 = p[1], b2 = p[2];
        if ((b1 & 0xC0) != 0x80 || (b2 & 0xC0) != 0x80) return 0;
        if (b0 == 0xE0 && b1 < 0xA0) return 0;  // overlong
        if (b0 == 0xED && b1 >= 0xA0) return 0; // UTF-16 surrogate
        return 3;
    }
    if (b0 >= 0xF0 && b0 <= 0xF4) {
        unsigned char b1 = p[1], b2 = p[2], b3 = p[3];
        if ((b1 & 0xC0) != 0x80 || (b2 & 0xC0) != 0x80 || (b3 & 0xC0) != 0x80) return 0;
        if (b0 == 0xF0 && b1 < 0x90) return 0;  // overlong
        if (b0 == 0xF4 && b1 >= 0x90) return 0; // > U+10FFFF
        return 4;
    }
    return 0;
}

static int name_ok(const char *s) {
    if (!s || !*s || strlen(s) > 48) return 0;
    if (!strcmp(s, ".") || !strcmp(s, "..") || strstr(s, "..")) return 0;
    for (const unsigned char *p = (const unsigned char *)s; *p;) {
        if (*p < 0x80) {
            if (!(isalnum(*p) || *p == '-' || *p == '_' || *p == '.')) return 0;
            p++;
        } else {
            int n = utf8_multibyte_len(p);
            if (!n) return 0;
            p += n;
        }
    }
    return 1;
}

// Single subdirectory name under runtime_mods/ (OS native encoding: UTF-8 on POSIX, CP_ACP/GBK on Windows).
static int folder_ok(const char *s) {
    if (!s || !*s || *s == '.' || strlen(s) >= 256) return 0;
    if (!strcmp(s, "shared") || strstr(s, "..")) return 0;
    for (const unsigned char *p = (const unsigned char *)s; *p; p++) {
        if (*p < 0x20 || *p == 0x7f) return 0;
#ifdef _WIN32
        // Skip DBCS lead+trail pair so GBK characters with 0x5C trail byte are not mistaken for '\\'.
        if (*p >= 0x80 && p[1]) { p++; continue; }
        if (*p == '/') return 0;
#else
        if (*p == '/' || *p == '\\') return 0;
#endif
    }
    return 1;
}

static void folder_to_utf8(const char *folder, char *out, size_t outsz) {
    if (!out || !outsz) return;
    out[0] = 0;
    if (!folder || !*folder) return;
#ifdef _WIN32
    wchar_t w[256];
    int wn = MultiByteToWideChar(CP_ACP, 0, folder, -1, w, (int)(sizeof w / sizeof w[0]));
    if (wn > 0 && WideCharToMultiByte(CP_UTF8, 0, w, -1, out, (int)outsz, NULL, NULL) > 0) return;
#endif
    snprintf(out, outsz, "%s", folder);
}

// UI metadata is optional and lives beside mod.ini so older hosts can still load the mod.
typedef struct {
    const char *id, *title;
    struct { const char *id; size_t length; bool prefix; } members[48];
    int count;
} RmSettingGroup;

struct RmSettingGroups {
    char *source;
    RmSettingGroup groups[32];
    int count;
};

static bool parse_setting_groups(RmSettingGroups *layout, size_t size) {
    char *text = layout->source;
    if (size >= 3 && !memcmp(text, "\xef\xbb\xbf", 3)) text += 3;
    for (char *next = NULL, *line = strtok_r(text, "\r\n", &next); line; line = strtok_r(NULL, "\r\n", &next)) {
        line = trim(line);
        if (!*line || *line == '#' || *line == ';') continue;
        char *title = strchr(line, '=');
        if (!title || layout->count >= (int)(sizeof layout->groups / sizeof *layout->groups)) return false;
        *title++ = 0;
        const char *id = trim(line);
        char *members = strchr(title, '|');
        if (!members || !name_ok(id) || strlen(id) > 31) return false;
        *members++ = 0;
        title = trim(title);
        if (!*title || strlen(title) >= 160) return false;
        for (int i = 0; i < layout->count; i++)
            if (!strcmp(layout->groups[i].id, id)) return false;
        RmSettingGroup *group = &layout->groups[layout->count++];
        group->id = id;
        group->title = title;
        for (char *rest = NULL, *member = strtok_r(members, ", \t", &rest); member; member = strtok_r(NULL, ", \t", &rest)) {
            size_t n = strlen(member);
            bool prefix = member[n - 1] == '*';
            if (prefix) member[--n] = 0;
            if (!name_ok(member) || n > 39 || group->count >= (int)(sizeof group->members / sizeof *group->members)) return false;
            group->members[group->count].id = member;
            group->members[group->count].length = n;
            group->members[group->count++].prefix = prefix;
        }
        if (!group->count) return false;
    }
    return true;
}

static void load_setting_groups(RmMod *mod) {
    char path[PATH_MAX];
    if ((size_t)snprintf(path, sizeof path, "%s/settings_groups.ini", mod->dir) >= sizeof path) return;
    size_t size;
    char *text = read_file_alloc(path, &size);
    if (!text) return;
    RmSettingGroups *layout = size <= 16384 ? calloc(1, sizeof *layout) : NULL;
    if (layout) {
        layout->source = text;
        if (parse_setting_groups(layout, size)) {
            mod->setting_groups = layout;
            return;
        }
    }
    LOG("[rm] %s: ignoring invalid settings_groups.ini; showing ungrouped settings\n", mod->id);
    free(layout);
    free(text);
}

static int setting_group(const RmMod *mod, const char *id) {
    const RmSettingGroups *layout = mod->setting_groups;
    if (!layout) return 0;
    for (int i = 0; i < layout->count; i++) {
        const RmSettingGroup *group = &layout->groups[i];
        for (int j = 0; j < group->count; j++) {
            const char *member = group->members[j].id;
            if (group->members[j].prefix ? !strncmp(id, member, group->members[j].length) : !strcmp(id, member))
                return i + 1;
        }
    }
    return 0;
}

static int parse_size(const char *s, uint64_t *out) {
    char *end = NULL;
    errno = 0;
    unsigned long long v = strtoull(s, &end, 10);
    if (errno || end == s) return -1;
    while (*end && isspace((unsigned char)*end)) end++;
    uint64_t mul = 1;
    if (!rm_strcasecmp(end, "kib") || !rm_strcasecmp(end, "k")) mul = 1024;
    else if (!rm_strcasecmp(end, "mib") || !rm_strcasecmp(end, "m")) mul = 1024 * 1024;
    else if (*end) return -1;
    if (v > UINT64_MAX / mul) return -1;
    *out = (uint64_t)v * mul;
    return 0;
}

static int locale_slot(int language) {
    if (language == 8 || language == 9 || language == 11) return 2;  // zh-Hant / Meme / Classical -> zh mod locales
    if (language < 0 || language > 7) return 0;
    return language;
}

static const char *lang_code(int language) {
    static const char *const codes[8] = {"en", "es", "zh", "ko", "ja", "fr", "de", "ru"};
    return codes[locale_slot(language)];
}

static const char *locale_text(RmMod *mod, int language, const char *key, const char *fallback) {
    if (!key || !*key || !mod) return fallback;
    language = locale_slot(language);
    const char *buf = mod->locales[language];
    if (!buf) return fallback;
    size_t klen = strlen(key);
    for (const char *p = buf; *p;) {
        const char *eol = strchr(p, '\n');
        const char *end = eol ? eol : p + strlen(p);
        const char *q = p;
        while (q < end && isspace((unsigned char)*q)) q++;
        if (q < end && *q != '#' && *q != ';') {
            const char *eq = q;
            while (eq < end && *eq != '=') eq++;
            const char *ke = eq;
            while (ke > q && isspace((unsigned char)ke[-1])) ke--;
            if (eq < end && ke > q && (size_t)(ke - q) == klen && !strncmp(q, key, klen)) {
                const char *v = eq + 1;
                while (v < end && isspace((unsigned char)*v)) v++;
                const char *ve = end;
                while (ve > v && isspace((unsigned char)ve[-1])) ve--;
                static __thread char value[512];
                size_t n = (size_t)(ve - v);
                if (n >= sizeof value) n = sizeof value - 1;
                memcpy(value, v, n);
                value[n] = 0;
                return value;
            }
        }
        if (!eol) break;
        p = eol + 1;
    }
    return fallback;
}

static void load_locales(RmMod *mod) {
    for (int i = 0; i < 8; i++) {
        char path[PATH_MAX];
        snprintf(path, sizeof path, "%s/locales/%s.ini", mod->dir, lang_code(i));
        mod->locales[i] = read_file_alloc(path, NULL);
    }
}

static void free_locales(RmMod *mod) {
    for (int i = 0; i < 8; i++) {
        free(mod->locales[i]);
        mod->locales[i] = NULL;
    }
}

// ----------------------------------------------------------------------------- named points

// Generic named-point registration service for the gameplay layer (L1): L0 stores/dispatches, L1 owns the MHGU
// names/offsets/IDs. Resolves main_text + off through dispatch_lookup; returns the address or 0 when not recompiled.
uint32_t rm_host_point_register(const char *name, uint32_t off, int id) {
    if (!name || !*name || H->npoints >= RM_MAX_POINTS) return 0;
    uint32_t main_text = 0x200000u;
    if (g_modules[0].base) main_text = g_modules[0].base + g_modules[0].text_off;
    uint32_t a = main_text + off;
    RmPoint *p = &H->points[H->npoints++];
    memset(p, 0, sizeof *p);
    snprintf(p->name, sizeof p->name, "%s", name);
    p->off = off;
    p->id = id;
    if (dispatch_lookup(a)) {
        p->addr = a;
    } else {
        p->addr = 0;
        LOG("[rm] warning: named point %s is not a recompiled function at %08x in this build\n", name, a);
    }
    return p->addr;
}

// Opt a point into tracking-only interception/fnhook updates (used by the gameplay layer's P5 hit tracking).
void rm_host_enable_tracking(uint32_t addr) {
    if (addr) fnhook_rm_update(addr);
}

static RmPoint *point_by_name(const char *name) {
    for (int i = 0; i < H->npoints; i++)
        if (H->points[i].addr && !strcmp(H->points[i].name, name)) return &H->points[i];
    return NULL;
}

static RmPoint *point_by_addr(uint32_t addr) {
    for (int i = 0; i < H->npoints; i++)
        if (H->points[i].addr == addr && addr) return &H->points[i];
    return NULL;
}

static const char *hook_name(uint32_t addr) {
    RmPoint *p = point_by_addr(addr);
    if (p) return p->name;
    static __thread char buf[24];
    snprintf(buf, sizeof buf, "%08x", addr);
    return buf;
}

// ----------------------------------------------------------------------------- settings / config / F1 rows

// A colon in the mod-ID position cannot collide with a mod's "rm.<mod>.<setting>" row.
#define RM_ORDER_PREFIX "rm.manage:priority:"

static int find_setting_idx(const char *row_id) {
    for (int i = 0; i < H->nsettings; i++) {
        RmSetting *s = H->settings[i];
        if (!s->active) continue;
        char id[128];
        snprintf(id, sizeof id, "rm.%s.%s", s->mod->id, s->spec.id);
        if (!strcmp(id, row_id)) return i;
    }
    return -1;
}

static RmSetting *find_setting_key(RmMod *mod, const char *key) {
    for (int i = 0; i < H->nsettings; i++) {
        RmSetting *s = H->settings[i];
        if (s->active && s->mod == mod && !strcmp(s->spec.key, key)) return s;
    }
    return NULL;
}

static void choice_set(RmSetting *s, int idx) {
    if (idx < 0 || idx >= s->spec.nchoices) return;
    s->choice_index = idx;
    snprintf(s->sval, sizeof s->sval, "%s", s->spec.choices[idx]);
}

static void snapshot_mod_settings(RmMod *mod) {
    for (int i = 0; i < H->nsettings; i++) {
        RmSetting *s = H->settings[i];
        if (!s->active || s->mod != mod) continue;
        s->bsaved = s->bval;
        s->isaved = s->ival;
        s->fsaved = s->fval;
        s->choice_saved = s->choice_index;
        snprintf(s->ssaved, sizeof s->ssaved, "%s", s->sval);
    }
}

static void apply_config(RmMod *mod) {
    char path[PATH_MAX];
    snprintf(path, sizeof path, "%s/config.ini", mod->dir);
    char *buf = read_file_alloc(path, NULL);
    if (buf) {
        for (char *save = NULL, *line = strtok_r(buf, "\r\n", &save); line; line = strtok_r(NULL, "\r\n", &save)) {
            char *t = trim(line);
            if (!*t || *t == '#' || *t == ';') continue;
            char *eq = strchr(t, '=');
            if (!eq) continue;
            *eq = 0;
            char *k = trim(t), *v = trim(eq + 1);
            RmSetting *s = find_setting_key(mod, k);
            if (!s) continue;
            if (s->spec.kind == RM_SET_BOOL) s->bval = (!rm_strcasecmp(v, "true") || !strcmp(v, "1") || !rm_strcasecmp(v, "on"));
            else if (s->spec.kind == RM_SET_INT) s->ival = strtol(v, NULL, 10);
            else if (s->spec.kind == RM_SET_FLOAT) s->fval = strtod(v, NULL);
            else if (s->spec.kind == RM_SET_TEXT) snprintf(s->sval, sizeof s->sval, "%s", v);
            else if (s->spec.kind == RM_SET_CHOICE) {
                for (int i = 0; i < s->spec.nchoices; i++)
                    if (!strcmp(s->spec.choices[i], v)) { choice_set(s, i); break; }
            }
        }
        free(buf);
    }
    snapshot_mod_settings(mod);
}

static int save_mod_config(RmMod *mod) {
    int count = 0;
    for (int i = 0; i < H->nsettings; i++)
        if (H->settings[i]->active && H->settings[i]->mod == mod) count++;
    if (!count) return 0;
    char path[PATH_MAX], tmp[PATH_MAX];
    snprintf(path, sizeof path, "%s/config.ini", mod->dir);
    snprintf(tmp, sizeof tmp, "%s/config.ini.tmp", mod->dir);
    FILE *f = fopen(tmp, "wb");
    if (!f) {
        set_error("cannot write %s: %s", path, strerror(errno));
        return -1;
    }
    for (int i = 0; i < H->nsettings; i++) {
        RmSetting *s = H->settings[i];
        if (!s->active || s->mod != mod || s->spec.kind == RM_SET_ACTION) continue;
        if (s->spec.kind == RM_SET_BOOL) fprintf(f, "%s=%s\n", s->spec.key, s->bval ? "true" : "false");
        else if (s->spec.kind == RM_SET_INT) fprintf(f, "%s=%ld\n", s->spec.key, s->ival);
        else if (s->spec.kind == RM_SET_FLOAT) fprintf(f, "%s=%.6g\n", s->spec.key, s->fval);
        else fprintf(f, "%s=%s\n", s->spec.key, s->sval);
    }
    if (fflush(f) != 0 || fclose(f) != 0) {
        remove(tmp);
        set_error("cannot write %s", path);
        return -1;
    }
    if (rm_replace_file(tmp, path) != 0) {
        remove(tmp);
        set_error("cannot replace %s", path);
        return -1;
    }
    return 0;
}

static int config_dirty(void) {
    for (int i = 0; i < H->nsettings; i++) {
        RmSetting *s = H->settings[i];
        if (!s->active || s->spec.kind == RM_SET_ACTION) continue;
        if (s->spec.kind == RM_SET_BOOL) { if (s->bval != s->bsaved) return 1; }
        else if (s->spec.kind == RM_SET_INT) { if (s->ival != s->isaved) return 1; }
        else if (s->spec.kind == RM_SET_FLOAT) { if (s->fval != s->fsaved) return 1; }
        else if (s->spec.kind == RM_SET_TEXT) { if (strcmp(s->sval, s->ssaved)) return 1; }
        else if (s->choice_index != s->choice_saved || strcmp(s->sval, s->ssaved)) return 1;
    }
    return 0;
}

static int order_dirty(void) {
    if (H->ui_order)
        for (int i = 0; i < H->nknown; i++)
            if (H->ui_order[i].draft != H->ui_order[i].saved) return 1;
    return 0;
}

static int settings_dirty(void) { return order_dirty() || config_dirty(); }

static int write_enabled(RmKnown *toggle);

static int settings_save(void) {
    // Saving only the startup order should never rewrite individual mods' config.ini files.
    if (config_dirty()) {
        for (int i = 0; i < H->nmods; i++) {
            RmMod *m = H->mods[i];
            if (!m->active) continue;
            if (save_mod_config(m) != 0) return -1;
            snapshot_mod_settings(m);
        }
    }
    if (order_dirty()) {
        if (write_enabled(NULL) != 0) return -1;
        for (int i = 0; i < H->nknown; i++) H->ui_order[i].saved = H->ui_order[i].draft;
    }
    runtime_mods_events_emit("host.settings_save", 0);
    return 0;
}

static void settings_reset(RmMod *owner, int page) {
    for (int i = 0; i < H->nsettings; i++) {
        RmSetting *s = H->settings[i];
        if (!s->active || s->spec.kind == RM_SET_ACTION) continue;
        if (owner ? s->mod != owner : s->page_index != page) continue;
        s->bval = s->bdef;
        s->ival = s->idef;
        s->fval = s->fdef;
        snprintf(s->sval, sizeof s->sval, "%s", s->sdef);
        if (s->spec.kind == RM_SET_CHOICE) choice_set(s, s->choice_def);
    }
}

void rm_host_reset_settings(RmMod *mod) {
    if (mod) settings_reset(mod, -1);
}

static int settings_reset_page(int page) {
    settings_reset(NULL, page);
    return 0;
}

static void settings_discard(void) {
    if (H->ui_order)
        for (int i = 0; i < H->nknown; i++) H->ui_order[i].draft = H->ui_order[i].saved;
    for (int i = 0; i < H->nsettings; i++) {
        RmSetting *s = H->settings[i];
        if (!s->active || s->spec.kind == RM_SET_ACTION) continue;
        s->bval = s->bsaved;
        s->ival = s->isaved;
        s->fval = s->fsaved;
        s->choice_index = s->choice_saved;
        snprintf(s->sval, sizeof s->sval, "%s", s->ssaved);
    }
}

static int settings_find_row(const char *row_id) { return find_setting_idx(row_id); }

static void rm_manage_toggle(const char *id);

static void adjust_order(const char *id, int delta) {
    if (!H->ui_order || !delta) return;
    for (int from = 0; from < H->nknown; from++) {
        int index = H->ui_order[from].draft;
        if (strcmp(H->known[index]->id, id)) continue;
        int last = H->nknown - 1;
        int to = delta < -from ? 0 : delta > last - from ? last : from + delta;
        int step = delta < 0 ? -1 : 1;
        for (int i = from; i != to; i += step) H->ui_order[i].draft = H->ui_order[i + step].draft;
        H->ui_order[to].draft = index;
        return;
    }
}

static void settings_adjust(const char *row_id, int delta) {
    if (!strncmp(row_id, RM_ORDER_PREFIX, sizeof RM_ORDER_PREFIX - 1)) {
        adjust_order(row_id + sizeof RM_ORDER_PREFIX - 1, delta);
        return;
    }
    int i = settings_find_row(row_id);
    if (i < 0) return;
    RmSetting *s = H->settings[i];
    if (s->spec.kind == RM_SET_BOOL) s->bval = delta > 0 ? 1 : 0;
    else if (s->spec.kind == RM_SET_INT) s->ival += delta;
    else if (s->spec.kind == RM_SET_CHOICE) {
        int n = s->spec.nchoices;
        if (n > 0) choice_set(s, ((s->choice_index + delta) % n + n) % n);
    }
}

static void callback_error(RmMod *m) {
    if (++m->error_count < RM_ERROR_LIMIT || m->hooks_disabled) return;
    pthread_mutex_lock(&report_mu);
    m->hooks_disabled = 1;
    pthread_mutex_unlock(&report_mu);
    rm_script_fx_disable(m);
    rm_pcm_drop_owner(m);
    LOG("[rm] disabled hooks/events for %s after %d errors\n", m->id, m->error_count);
}

static void settings_activate(const char *row_id) {
    if (!strcmp(row_id, RM_COMPAT_ACTION)) {
        H->report_result = export_compat_report() ? 1 : -1;
        return;
    }
    if (!strcmp(row_id, RM_IDENTITY_BACKUP_ACTION)) {
        char msg[192] = "";
        int ok = identity_backup_save(msg, sizeof msg) == 0;
        snprintf(H->identity_action_msg, sizeof H->identity_action_msg, "%s", msg);
        LOG("[rm] identity: %s\n", msg);
        overlay_notice(ok ? "Identity backup saved" : "Identity backup failed", msg);
        return;
    }
    if (!strcmp(row_id, RM_IDENTITY_PRUNE_ACTION)) {
        char msg[192] = "";
        int pruned = 0;
        int ok = identity_prune_orphans(&pruned, msg, sizeof msg) == 0;
        snprintf(H->identity_action_msg, sizeof H->identity_action_msg, "%s", msg);
        LOG("[rm] identity: %s\n", msg);
        overlay_notice(ok ? "Identity orphans cleaned" : "Identity cleanup failed", msg);
        return;
    }
    if (!strcmp(row_id, RM_IDENTITY_RESTORE_ACTION)) {
        char msg[192] = "";
        int ok = identity_restore_backup(msg, sizeof msg) == 0;
        snprintf(H->identity_action_msg, sizeof H->identity_action_msg, "%s", msg);
        LOG("[rm] identity: %s\n", msg);
        overlay_notice(ok ? "Identity backup restored" : "Identity restore failed", msg);
        return;
    }
    if (!strncmp(row_id, RM_ORDER_PREFIX, sizeof RM_ORDER_PREFIX - 1)) {
        rm_manage_toggle(row_id + sizeof RM_ORDER_PREFIX - 1);
        return;
    }
    int i = settings_find_row(row_id);
    if (i < 0) return;
    RmSetting *s = H->settings[i];
    if (s->spec.kind == RM_SET_BOOL) s->bval = !s->bval;
    else if (s->spec.kind == RM_SET_ACTION && s->spec.is_wasm_action && s->spec.wfn) {
        char err[300] = "";
        if (rm_wasm_call_action(s->mod, s->spec.wfn, err, sizeof err) != 0) {
            H->last_error[0] = 0;
            snprintf(H->last_error, sizeof H->last_error, "[rm:%s] wasm action '%s' error: %.220s", s->mod->id, s->spec.id, err);
            LOG("[rm] %s\n", H->last_error);
            callback_error(s->mod);
        }
    } else if (s->spec.kind == RM_SET_ACTION && s->spec.is_native_action && s->spec.nfn) {
        RmMod *prev_run = (RmMod *)g_native_running;
        g_native_running = s->mod;
        ((RmActionFn)s->spec.nfn)((const RmHostApi *)s->mod->native_api, s->spec.nuser);
        g_native_running = prev_run;
    } else if (s->spec.kind == RM_SET_ACTION && s->spec.fn_ref) {
        char err[300] = "";
        if (rm_lua_call_event(s->mod, s->spec.fn_ref, "action", 0, err, sizeof err) != 0) {
            H->last_error[0] = 0;
            snprintf(H->last_error, sizeof H->last_error, "[rm:%s] action '%s' error: %.220s", s->mod->id, s->spec.id, err);
            LOG("[rm] %s\n", H->last_error);
            callback_error(s->mod);
        }
    }
}

static RmSetting *setting_by_row(const char *row_id) {
    int i = settings_find_row(row_id);
    return i >= 0 ? H->settings[i] : NULL;
}
static double settings_get_float(const char *row_id) {
    RmSetting *s = setting_by_row(row_id);
    return s && s->spec.kind == RM_SET_FLOAT ? s->fval : 0;
}
static void settings_set_float(const char *row_id, double value) {
    RmSetting *s = setting_by_row(row_id);
    if (s && s->spec.kind == RM_SET_FLOAT) s->fval = value;
}
static const char *settings_get_text(const char *row_id) {
    RmSetting *s = setting_by_row(row_id);
    return s && s->spec.kind == RM_SET_TEXT ? s->sval : "";
}
static int settings_set_text(const char *row_id, const char *text) {
    RmSetting *s = setting_by_row(row_id);
    if (!s || s->spec.kind != RM_SET_TEXT) return -1;
    if (!text || strlen(text) >= RM_UI_TEXT_MAX || strchr(text, '\n') || strchr(text, '\r')) {
        set_error("text value is too long or contains a newline (max %d bytes)", RM_UI_TEXT_MAX - 1);
        return -1;
    }
    snprintf(s->sval, sizeof s->sval, "%s", text);
    return 0;
}

static void settings_set_choice(const char *row_id, int index) {
    int i = settings_find_row(row_id);
    if (i < 0) return;
    RmSetting *s = H->settings[i];
    if (s->spec.kind == RM_SET_CHOICE) choice_set(s, index);
}

static int known_index(const char *id) {
    for (int i = 0; i < H->nknown; i++)
        if (!strcmp(H->known[i]->id, id)) return i;
    return -1;
}

static RmKnown *known_find(const char *id) {
    int i = known_index(id);
    return i < 0 ? NULL : H->known[i];
}

static int known_has_provide(const RmKnown *k, const char *alias) {
    if (!k || !alias) return 0;
    for (int i = 0; i < k->nprovides; i++)
        if (!strcmp(k->provides[i], alias)) return 1;
    return 0;
}

// Post-init alias resolution mirrors the loader: an exact mod id among enabled+parsed mods wins; otherwise
// every enabled+parsed mod whose [mod] provides lists the name is a target. Disabled/broken exact-id mods do not
// shadow enabled providers, but are reported by missing-target diagnostics when no provider exists.
static int known_exact_planned_index(const char *name) {
    for (int i = 0; i < H->nknown; i++)
        if (H->known[i]->boot_planned && !strcmp(H->known[i]->id, name)) return i;
    return -1;
}

// Disabled installed mods whose valid manifest provides `name`, formatted "id version, ...".
static void disabled_known_providers(const char *name, char *out, size_t cap) {
    if (!out || !cap) return;
    out[0] = 0;
    for (int i = 0; i < H->nknown; i++) {
        RmKnown *k = H->known[i];
        if (k->boot_enabled || !known_has_provide(k, name)) continue;
        str_appendf(out, cap, "%s%s %s", out[0] ? ", " : "", k->id, k->version[0] ? k->version : "?");
    }
}

static int known_skipped_count(void) {
    int n = 0;
    for (int i = 0; i < H->nknown; i++)
        if (!H->known[i]->boot_enabled) n++;
    return n;
}

// Defined below with the manifest/range code; the management panel reports dependency status before that point.
static int range_satisfies(const char *version, const char *range, char *err, size_t errsz);

static int known_any_pending(void) {
    for (int i = 0; i < H->nknown; i++)
        if (H->known[i]->enabled != H->known[i]->boot_enabled || (H->ui_order && H->ui_order[i].saved != i)) return 1;
    return 0;
}

// Only a missing file means no preferences. An unreadable list could contain explicit opt-outs.
static char *read_enabled(const char *path) {
    struct stat st;
    if (stat(path, &st) != 0) return errno == ENOENT ? strdup("") : NULL;
    if (!S_ISREG(st.st_mode)) return NULL;
    size_t n;
    char *buf = read_file_alloc(path, &n);
    if (buf && memchr(buf, 0, n)) { free(buf); return NULL; }
    if (buf && !strncmp(buf, "\xef\xbb\xbf", 3)) memmove(buf, buf + 3, n - 3 + 1);
    return buf;
}

// Same '# off: id' convention as mods/load_order.txt. Return the entry including any inline comment.
static char *enabled_entry(char *line, char id[64], int *off) {
    char *s = trim(line);
    *off = !strncmp(s, "# off: ", 7);
    if (*off) s = trim(s + 7);
    size_t n = 0;
    while (s[n] && !((s[n] == '#' || s[n] == ';') && (!n || isspace((unsigned char)s[n - 1])))) n++;
    while (n && isspace((unsigned char)s[n - 1])) n--;
    snprintf(id, 64, "%.*s", (int)n, s);
    return s;
}

// Toggles take effect on disk immediately, using the saved order. Only Save commits the order draft.
static int write_enabled(RmKnown *toggle) {
    char path[PATH_MAX], tmp[PATH_MAX];
    snprintf(path, sizeof path, "%s/enabled.txt", H->dir);
    snprintf(tmp, sizeof tmp, "%s/enabled.txt.tmp", H->dir);
    char *buf = read_enabled(path);
    if (!buf) { set_error("cannot read %s", path); return -1; }
    char *lines = strdup(buf);
    struct { const char *text; int off, seen; } *entries = calloc((size_t)H->nknown, sizeof *entries);
    int result = -1;
    if (!lines || !entries) { set_error("out of memory"); goto done; }
    // Keep inline comments attached to IDs. As in discovery, an explicit opt-out wins over duplicates.
    for (char *save = NULL, *line = strtok_r(buf, "\r\n", &save); line; line = strtok_r(NULL, "\r\n", &save)) {
        char name[64]; int off;
        char *entry = enabled_entry(line, name, &off);
        int i = known_index(name);
        if (i < 0) continue;
        if (!entries[i].text) entries[i].text = entry;
        if (off) entries[i].off = 1;
    }
    for (int i = 0; i < H->nknown; i++) {
        RmKnown *k = H->known[i];
        if (!entries[i].text) {
            entries[i].text = k->id;
            entries[i].off = !k->enabled;
        }
        if (k == toggle) entries[i].off = k->enabled;
    }
    FILE *f = fopen(tmp, "wbx");
    if (!f && errno == EEXIST && remove(tmp) == 0) f = fopen(tmp, "wbx");
    if (!f) { set_error("cannot write %s", path); goto done; }
    // Replace occupied slots in place, retaining standalone comments and dropping stale IDs.
    // Include unlisted folders too, so toggling a drop-in never moves it ahead of its peers.
    char *save = NULL, *line = strtok_r(lines, "\r\n", &save);
    for (int pos = 0; line || pos < H->nknown;) {
        if (line) {
            char name[64]; int off;
            char *current = line;
            line = strtok_r(NULL, "\r\n", &save);
            enabled_entry(current, name, &off);
            if (!*name) { fprintf(f, "%s\n", current); continue; }
            int i = known_index(name);
            if (i < 0 || entries[i].seen) continue;
            entries[i].seen = 1;
        }
        int idx = pos;
        if (H->ui_order) idx = toggle ? H->ui_order[pos].saved : H->ui_order[pos].draft;
        fprintf(f, "%s%s\n", entries[idx].off ? "# off: " : "", entries[idx].text);
        pos++;
    }
    long size = ftell(f);
    int ok = !ferror(f) && size >= 0 && size <= RM_MAX_FILE;
    if (fclose(f) != 0 || !ok) {
        remove(tmp);
        set_error("cannot write %s", path);
        goto done;
    }
    if (rm_replace_file(tmp, path) != 0) {
        remove(tmp);
        set_error("cannot replace %s", path);
        goto done;
    }
    for (int i = 0; i < H->nknown; i++) H->known[i]->enabled = !entries[i].off;
    result = 0;
done:
    free(entries);
    free(lines);
    free(buf);
    return result;
}

static void rm_manage_toggle(const char *id) {
    RmKnown *k = known_find(id);
    if (k && write_enabled(k) == 0)
        LOG("[rm] %s %s (restart required)\n", k->enabled ? "enabled" : "disabled", id);
}

static void emit_manage_row(RmUiEmit emit, void *ctx, const char *id, const char *title, const char *help) {
    RmUiRow row;
    memset(&row, 0, sizeof row);
    snprintf(row.id, sizeof row.id, "%s", id);
    snprintf(row.title, sizeof row.title, "%.199s", title ? title : "");
    snprintf(row.help, sizeof row.help, "%.511s", help ? help : "");
    row.kind = RM_UI_HEADER;
    row.header = 1;
    emit(ctx, &row);
}

static void report_hooks(RmUiEmit emit, void *ctx) {
    RmHookStats *s = __atomic_load_n(&H->hook_stats, __ATOMIC_ACQUIRE);
    if (!s) return;
    if (emit) emit_manage_row(emit, ctx, "rm.manage:hooks", "Hook statistics", "");
    for (; s; s = s->prev) {
        const RmHook *hk = s->hook;
        const char *phase = hk->phase == RM_HOOK_BEFORE ? "BEFORE" : hk->phase == RM_HOOK_AFTER ? "AFTER" :
                            hk->phase == RM_HOOK_AROUND ? "AROUND" : "REPLACE";
        const RmHook *by = __atomic_load_n(&s->last_blocker, __ATOMIC_RELAXED);
        char id[64], title[200], detail[512], last[96] = "";
#define READ_COUNT(key) ((unsigned long long)__atomic_load_n(&s->key, __ATOMIC_RELAXED))
        unsigned long long calls = READ_COUNT(calls), missed = READ_COUNT(missed);
        if (!calls && !missed) continue;
        if (by) snprintf(last, sizeof last, " last=%s#%d", by->mod->id, by->slot+1);
        snprintf(title, sizeof title, "%s#%d %s %s calls=%llu missed=%llu",
                 hk->mod->id, hk->slot+1, phase, hook_name(hk->addr), calls, missed);
        snprintf(detail, sizeof detail, "%08x priority=%d next=%llu skip=%llu no_next=%llu errors=%llu%s",
                 hk->addr, hk->priority, READ_COUNT(next), READ_COUNT(skip), READ_COUNT(no_next), READ_COUNT(errors), last);
#undef READ_COUNT
        if (emit) {
            snprintf(id, sizeof id, "rm.manage:hook:%d", hk->slot+1);
            emit_manage_row(emit, ctx, id, title, detail);
        } else LOG("[rm:hook-stats] %s %s\n", title, detail);
    }
}

// Manifest section/label for a dependency tier. Existing required/optional/conflicts labels stay unchanged.
static const char *dep_kind_word(int kind) {
    switch (kind) {
    case RM_DEP_REQUIRED: return "requires";
    case RM_DEP_OPTIONAL: return "optional";
    case RM_DEP_CONFLICT: return "conflicts";
    case RM_DEP_RECOMMENDS: return "recommends";
    case RM_DEP_SUGGESTS: return "suggests";
    default: return "soft-conflicts";
    }
}

// Post-init (F1) dependency status collection. Mirrors the loader's alias resolution and tier semantics:
//  - exact mod id first among enabled+parsed mods, else every enabled+parsed mod providing the alias;
//  - required: all targets missing/disabled/failed/mismatch -> failure; any loaded match -> ok;
//  - optional: absent/disabled OK; present must have a matching provider;
//  - conflicts: any matching target (loaded or planned) is active;
//  - recommends/suggests: advisory only; soft-conflicts: warning only.
typedef struct {
    int exact;                  // 1: exact boot-planned mod id; 0: alias resolution
    int ntargets, nloaded;
    int nmatch_loaded, nmatch_planned;
    char first_id[64], first_ver[16];
    char match_id[64], match_ver[16];    // first planned target matching the range (loaded or failed)
    char lmatch_id[64], lmatch_ver[16];  // first loaded target matching the range
    char target_list[220];               // planned targets: "id ver, ..."
    char loaded_list[220];
    char failed_list[160];
    int exact_known_state;               // exact mod id exists but was not planned: 1 disabled, 2 manifest failed
    char exact_known_id[64], exact_known_ver[16];
    char disabled_list[160];             // disabled alias providers: "id ver, ..."
} RmDepStatus;

static void dep_status_collect(const RmDep *d, RmDepStatus *s) {
    memset(s, 0, sizeof *s);
    int ei = known_exact_planned_index(d->id);
    s->exact = ei >= 0;
    for (int ki = 0; ki < H->nknown; ki++) {
        RmKnown *k = H->known[ki];
        if (!k->boot_planned) continue;
        int target = s->exact ? ki == ei : known_has_provide(k, d->id);
        if (!target) continue;
        const char *ver = k->version[0] ? k->version : "?";
        char rerr[160];
        int match = range_satisfies(ver, d->range, rerr, sizeof rerr) == 1;
        s->ntargets++;
        if (!s->first_id[0]) {
            snprintf(s->first_id, sizeof s->first_id, "%s", k->id);
            snprintf(s->first_ver, sizeof s->first_ver, "%s", ver);
        }
        str_appendf(s->target_list, sizeof s->target_list, "%s%s %s", s->target_list[0] ? ", " : "", k->id, ver);
                if (k->failed) {
                    str_appendf(s->failed_list, sizeof s->failed_list, "%s%s %s", s->failed_list[0] ? ", " : "", k->id, ver);
                } else {
                    s->nloaded++;
                    str_appendf(s->loaded_list, sizeof s->loaded_list, "%s%s %s", s->loaded_list[0] ? ", " : "", k->id, ver);
                    if (match) {
                        s->nmatch_loaded++;
                        if (!s->lmatch_id[0]) {
                            snprintf(s->lmatch_id, sizeof s->lmatch_id, "%s", k->id);
                            snprintf(s->lmatch_ver, sizeof s->lmatch_ver, "%s", ver);
                        }
                    }
                }
                if (match) {
                    s->nmatch_planned++;
                    if (!s->match_id[0]) {
                        snprintf(s->match_id, sizeof s->match_id, "%s", k->id);
                        snprintf(s->match_ver, sizeof s->match_ver, "%s", ver);
                    }
                }
    }
    RmKnown *ek = known_find(d->id);
    if (ek && !ek->boot_planned) {
        s->exact_known_state = ek->boot_enabled ? 2 : 1;
        snprintf(s->exact_known_id, sizeof s->exact_known_id, "%s", ek->id);
        snprintf(s->exact_known_ver, sizeof s->exact_known_ver, "%s", ek->version[0] ? ek->version : "?");
    }
    if (s->ntargets == 0) disabled_known_providers(d->id, s->disabled_list, sizeof s->disabled_list);
}

// Dependency status shown in the unified Runtime Mods panel/list.
static void dep_status_text(const RmDep *d, char *out, size_t cap) {
    RmDepStatus s;
    dep_status_collect(d, &s);
    const char *name = d->id;
    const char *exact_ver = s.exact_known_ver[0] ? s.exact_known_ver : "?";
    if (s.exact) {
        switch (d->kind) {
        case RM_DEP_REQUIRED:
            if (s.nloaded && s.nmatch_loaded) snprintf(out, cap, "ok %s", s.lmatch_ver);
            else if (s.nloaded) snprintf(out, cap, "needs %s, found %s", d->range, s.first_ver);
            else snprintf(out, cap, "dependency failed to load");
            return;
        case RM_DEP_OPTIONAL:
            if (s.nloaded && s.nmatch_loaded) snprintf(out, cap, "ok %s", s.lmatch_ver);
            else if (s.nloaded) snprintf(out, cap, "needs %s, found %s", d->range, s.first_ver);
            else snprintf(out, cap, "dependency failed to load");
            return;
        case RM_DEP_CONFLICT:
            if (s.nmatch_planned) snprintf(out, cap, "CONFLICT ACTIVE with %s %s", s.match_id, s.match_ver);
            else if (s.nloaded) snprintf(out, cap, "clear (%s %s does not match)", s.first_id, s.first_ver);
            else snprintf(out, cap, "clear (%s failed to load)", s.first_id);
            return;
        case RM_DEP_RECOMMENDS:
            if (s.nmatch_loaded) snprintf(out, cap, "ok %s", s.lmatch_ver);
            else if (s.nloaded) snprintf(out, cap, "version mismatch (advisory): needs %s, found %s", d->range, s.first_ver);
            else snprintf(out, cap, "failed to load (advisory)");
            return;
        case RM_DEP_SUGGESTS:
            if (s.nmatch_loaded) snprintf(out, cap, "ok %s", s.lmatch_ver);
            else if (s.nloaded) snprintf(out, cap, "version mismatch (hint): needs %s, found %s", d->range, s.first_ver);
            else snprintf(out, cap, "failed to load (hint)");
            return;
        default:  // soft conflict
            if (s.nmatch_loaded) snprintf(out, cap, "SOFT CONFLICT with %s %s (warning)", s.lmatch_id, s.lmatch_ver);
            else if (s.nloaded) snprintf(out, cap, "clear (%s %s does not match)", s.first_id, s.first_ver);
            else snprintf(out, cap, "clear (%s failed to load)", s.first_id);
            return;
        }
    }
    // Alias resolution (no enabled+parsed exact mod id with that name).
    if (s.ntargets == 0) {
        int disabled_exact = s.exact_known_state == 1, failed_exact = s.exact_known_state == 2;
        switch (d->kind) {
        case RM_DEP_REQUIRED:
            if (disabled_exact) snprintf(out, cap, "disabled");
            else if (failed_exact) snprintf(out, cap, "dependency failed to load");
            else if (s.disabled_list[0]) snprintf(out, cap, "disabled (alias '%s'; provider disabled: %s)", name, s.disabled_list);
            else snprintf(out, cap, "missing (alias '%s': no provider)", name);
            return;
        case RM_DEP_OPTIONAL:
            if (disabled_exact) snprintf(out, cap, "not enabled");
            else if (failed_exact) snprintf(out, cap, "dependency failed to load");
            else if (s.disabled_list[0]) snprintf(out, cap, "not enabled (alias '%s'; provider disabled: %s)", name, s.disabled_list);
            else snprintf(out, cap, "not installed (no provider)");
            return;
        case RM_DEP_CONFLICT:
            if (disabled_exact) snprintf(out, cap, "clear (%s %s is disabled)", s.exact_known_id, exact_ver);
            else if (failed_exact) snprintf(out, cap, "clear (%s failed to load)", s.exact_known_id);
            else if (s.disabled_list[0]) snprintf(out, cap, "clear (alias '%s'; provider disabled: %s)", name, s.disabled_list);
            else snprintf(out, cap, "clear (alias '%s': no provider)", name);
            return;
        case RM_DEP_RECOMMENDS:
            if (disabled_exact) snprintf(out, cap, "not enabled (advisory)");
            else if (failed_exact) snprintf(out, cap, "failed to load (advisory)");
            else if (s.disabled_list[0]) snprintf(out, cap, "not enabled (advisory; alias '%s' provider disabled: %s)", name, s.disabled_list);
            else snprintf(out, cap, "not installed (advisory)");
            return;
        case RM_DEP_SUGGESTS:
            if (disabled_exact) snprintf(out, cap, "not enabled (hint)");
            else if (failed_exact) snprintf(out, cap, "failed to load (hint)");
            else if (s.disabled_list[0]) snprintf(out, cap, "not enabled (hint; alias '%s' provider disabled: %s)", name, s.disabled_list);
            else snprintf(out, cap, "not installed (hint)");
            return;
        default:  // soft conflict
            if (disabled_exact) snprintf(out, cap, "clear (%s %s is disabled)", s.exact_known_id, exact_ver);
            else if (failed_exact) snprintf(out, cap, "clear (%s failed to load)", s.exact_known_id);
            else if (s.disabled_list[0]) snprintf(out, cap, "clear (alias '%s'; provider disabled: %s)", name, s.disabled_list);
            else snprintf(out, cap, "clear (alias '%s': no provider)", name);
            return;
        }
    }
    switch (d->kind) {
    case RM_DEP_REQUIRED:
        if (s.nmatch_loaded) snprintf(out, cap, "ok %s (provider %s)", s.lmatch_ver, s.lmatch_id);
        else if (s.nloaded > 0) snprintf(out, cap, "needs %s, no provider matches (%s)", d->range, s.target_list);
        else snprintf(out, cap, "dependency failed to load (provider failed: %s)", s.failed_list[0] ? s.failed_list : s.target_list);
        return;
    case RM_DEP_OPTIONAL:
        if (s.nmatch_loaded) snprintf(out, cap, "ok %s (provider %s)", s.lmatch_ver, s.lmatch_id);
        else if (s.nloaded > 0) snprintf(out, cap, "needs %s, no provider matches (%s)", d->range, s.target_list);
        else snprintf(out, cap, "dependency failed to load (provider failed: %s)", s.failed_list[0] ? s.failed_list : s.target_list);
        return;
    case RM_DEP_CONFLICT:
        if (s.nmatch_planned) snprintf(out, cap, "CONFLICT ACTIVE with alias '%s' (provider %s %s)", name, s.match_id, s.match_ver);
        else if (s.nloaded > 0) snprintf(out, cap, "clear (alias '%s' providers do not match: %s)", name, s.target_list);
        else snprintf(out, cap, "clear (alias '%s' provider failed to load: %s)", name, s.failed_list[0] ? s.failed_list : s.target_list);
        return;
    case RM_DEP_RECOMMENDS:
        if (s.nmatch_loaded) snprintf(out, cap, "ok %s (provider %s)", s.lmatch_ver, s.lmatch_id);
        else if (s.nloaded > 0) snprintf(out, cap, "version mismatch (advisory): needs %s, found %s", d->range, s.loaded_list);
        else snprintf(out, cap, "failed to load (advisory; provider: %s)", s.failed_list[0] ? s.failed_list : s.target_list);
        return;
    case RM_DEP_SUGGESTS:
        if (s.nmatch_loaded) snprintf(out, cap, "ok %s (provider %s)", s.lmatch_ver, s.lmatch_id);
        else if (s.nloaded > 0) snprintf(out, cap, "version mismatch (hint): needs %s, found %s", d->range, s.loaded_list);
        else snprintf(out, cap, "failed to load (hint; provider: %s)", s.failed_list[0] ? s.failed_list : s.target_list);
        return;
    default:  // soft conflict
        if (s.nmatch_loaded) snprintf(out, cap, "SOFT CONFLICT with alias '%s' (provider %s %s) (warning)", name, s.lmatch_id, s.lmatch_ver);
        else if (s.nloaded > 0) snprintf(out, cap, "clear (alias '%s' providers do not match: %s)", name, s.target_list);
        else snprintf(out, cap, "clear (alias '%s' provider failed to load: %s)", name, s.failed_list[0] ? s.failed_list : s.target_list);
        return;
    }
}

static int advisory_count(void) {
    int n = 0;
    for (int i = 0; i < H->nknown; i++) n += H->known[i]->nadvisories;
    return n;
}

// Suggested fix for a failed mod, derived from its loader diagnostic. Shown in F1 rows and startup log lines.
static const char *failure_fix_hint(const char *diag) {
    if (!diag || !*diag) return "check the Runtime Mods log";
    if (strstr(diag, "cycle")) return "break the dependency/load-order cycle (remove or adjust [load_order] after/before or dependency entries)";
    if (strstr(diag, "init error")) return "check the mod's init/Lua error in the log, fix it and restart";
    if (strstr(diag, "conflicts with")) return "disable or remove the conflicting mod, or narrow the [conflicts] range";
    if (strstr(diag, "depends on itself") || strstr(diag, "conflicts with itself")) return "remove the self-reference from mod.ini";
    if (strstr(diag, "failed to load")) return "fix the dependency/provider mod named in the reason, then restart";
    if (strstr(diag, "is not enabled") || strstr(diag, "no provider") || strstr(diag, "disabled"))
        return "enable the missing dependency/provider in enabled.txt or the F1 Runtime Mods page, or remove the dependency entry";
    if (strstr(diag, "requires ") || strstr(diag, "optional dependency") || strstr(diag, "needs "))
        return "install a version matching the range, or adjust the version range in mod.ini";
    if (strstr(diag, "provides") || strstr(diag, "duplicate dependency") || strstr(diag, "bad version range") ||
        strstr(diag, "unknown [load_order]") || strstr(diag, "bad mod id") || strstr(diag, "unknown section"))
        return "fix the manifest entry named in the reason in mod.ini, then restart";
    if (strstr(diag, "missing") || strstr(diag, "bad ") || strstr(diag, "unknown ") || strstr(diag, "invalid") ||
        strstr(diag, "does not match") || strstr(diag, "api ") || strstr(diag, "game version") || strstr(diag, "manifest") ||
        strstr(diag, "wasm or aot"))
        return "fix mod.ini (see the reason above), then restart";
    return "fix the cause shown in the reason, then restart";
}

// One F1 row for a mod setting; shared by the per-page rows and the unified Runtime Mods panel so the row id,
// localized label/help, value and choice list are identical in both places.
static void emit_setting_row(RmMod *m, RmSetting *s, int language, RmUiEmit emit, void *ctx) {
    RmUiRow row;
    memset(&row, 0, sizeof row);
    snprintf(row.id, sizeof row.id, "rm.%s.%s", m->id, s->spec.id);
    snprintf(row.title, sizeof row.title, "%s",
             s->spec.label_key[0] ? locale_text(m, language, s->spec.label_key, s->spec.label) : s->spec.label);
    if (!row.title[0]) snprintf(row.title, sizeof row.title, "%s", s->spec.id);
    snprintf(row.help, sizeof row.help, "%s",
             s->spec.help_key[0] ? locale_text(m, language, s->spec.help_key, s->spec.help) : s->spec.help);
    row.enabled = 1;
    if (s->spec.kind == RM_SET_BOOL) {
        row.kind = RM_UI_BOOL;
        snprintf(row.value, sizeof row.value, "%s", settings_text(language, s->bval ? "On" : "Off"));
    } else if (s->spec.kind == RM_SET_INT) {
        row.kind = RM_UI_INT;
        snprintf(row.value, sizeof row.value, "%ld", s->ival);
    } else if (s->spec.kind == RM_SET_FLOAT) {
        row.kind = RM_UI_FLOAT;
        row.fmin = s->spec.fmin;
        row.fmax = s->spec.fmax;
        row.fstep = s->spec.fstep;
        row.fdefault = s->fdef;
        snprintf(row.value, sizeof row.value, "%.2f", s->fval);
    } else if (s->spec.kind == RM_SET_TEXT) {
        row.kind = RM_UI_TEXT;
        snprintf(row.value, sizeof row.value, "%s", s->sval);
    } else if (s->spec.kind == RM_SET_ACTION) {
        row.kind = RM_UI_ACTION;
        row.action = 1;
    } else {
        row.kind = RM_UI_CHOICE;
        row.menu = 1;
        row.nchoices = s->spec.nchoices;
        row.selected = s->choice_index;
        for (int k = 0; k < s->spec.nchoices && k < 8; k++)
            snprintf(row.choices[k], sizeof row.choices[k], "%s",
                     s->spec.choice_keys[k][0] ? locale_text(m, language, s->spec.choice_keys[k], s->spec.choices[k])
                                               : s->spec.choices[k]);
        snprintf(row.value, sizeof row.value, "%s",
                 s->choice_index >= 0 && s->choice_index < s->spec.nchoices
                     ? (s->spec.choice_keys[s->choice_index][0]
                            ? locale_text(m, language, s->spec.choice_keys[s->choice_index], s->spec.choices[s->choice_index])
                            : s->spec.choices[s->choice_index])
                     : "");
    }
    emit(ctx, &row);
}

static int known_setting_count(RmMod *m) {
    int n = 0;
    for (int i = 0; i < H->nsettings; i++)
        if (H->settings[i]->active && H->settings[i]->mod == m) n++;
    return n;
}

static void mod_diagnostic(RmKnown *k, int language, char *detail, size_t cap) {
    int batch = atomic_load(&k->batch);
    if (k->failed || batch != BATCH_NONE) {
        if (k->failed) {
            snprintf(detail, cap, "%s: %s", k->id, k->diagnostic);
        } else {
            const char *status = settings_text(language, batch == BATCH_PENDING ? "pending" :
                batch == BATCH_REGISTERED ? "registered" : batch == BATCH_UNAVAILABLE ? "adapter unavailable" : "rejected");
            if (batch == BATCH_REJECTED)
                snprintf(detail, cap, "register_content: %s (rc=%u) %s", status, k->batch_rc, k->diagnostic);
            else snprintf(detail, cap, "register_content: %s", status);
        }
    }
}

// The installed list also includes disabled and failed mods. Only live settings get a Settings action.
static void emit_mod_list(int language, RmUiEmit emit, void *ctx) {
    for (int i = 0; i < H->nknown; i++) {
        RmKnown *k = H->known[H->ui_order ? H->ui_order[i].draft : i];
        RmUiRow row = {0};
        const char *name = k->name[0] ? k->name : k->id;
        for (int j = 0; j < H->nmods; j++) {
            RmMod *m = H->mods[j];
            if (!m->active || strcmp(m->id, k->id)) continue;
            name = locale_text(m, language, "name", name);
            if (known_setting_count(m)) row.settings_page = RM_UI_PAGE_SETTINGS + j;
            break;
        }
        snprintf(row.id, sizeof row.id, RM_ORDER_PREFIX "%s", k->id);
        snprintf(row.title, sizeof row.title, "%d. %s", i + 1, name);
        snprintf(row.value, sizeof row.value, "%s", settings_text(language, k->enabled ? "On" : "Off"));
        char detail[512] = "";
        mod_diagnostic(k, language, detail, sizeof detail);
        snprintf(row.help, sizeof row.help, "%s%s%s%s%s", settings_text(language, "* Restart required"),
                 k->native_file[0] ? "\nnative=" : "", k->native_file, detail[0] ? "\n" : "", detail);
        row.kind = RM_UI_ORDER;
        row.enabled = row.cold = 1;
        row.on = k->enabled;
        row.movable = H->ui_order != NULL;
        emit(ctx, &row);
    }
}

static void emit_manage_rows(int language, RmUiEmit emit, void *ctx) {
    char title[260], help[1024], id[96];
    int loaded = runtime_mods_loaded_count(), failed = runtime_mods_failed_count();
    snprintf(help, sizeof help, "%d installed, %d loaded, %d failed", H->nknown, loaded, failed);
    emit_manage_row(emit, ctx, "rm.manage.header", settings_text(language, "Runtime Mods"), help);
    if (known_any_pending()) emit_manage_row(emit, ctx, "rm.manage.pending", settings_text(language, "* Restart required"), "");

    RmUiRow report = {.kind = RM_UI_ACTION, .enabled = 1, .action = 1};
    snprintf(report.id, sizeof report.id, "%s", RM_COMPAT_ACTION);
    snprintf(report.title, sizeof report.title, "%s", settings_text(language, "Export compatibility report"));
    snprintf(report.help, sizeof report.help, "%s", settings_text(language,
             "Save registration metadata to runtime_mods/compatibility.json. Replaces the last report. No upload."));
    if (H->report_result)
        snprintf(report.value, sizeof report.value, "%s", settings_text(language,
                 H->report_result > 0 ? "Report saved" : "Report export failed"));
    emit(ctx, &report);

    // Startup diagnostics summary + per-failure and per-advisory rows. Existing header/mod/diagnostic rows stay
    // unchanged; these rows add fix hints and the non-failing advisory tiers (recommends/suggests/soft conflicts).
    {
        int skipped = known_skipped_count(), advisories = advisory_count();
        snprintf(help, sizeof help, "loaded=%d failed=%d skipped=%d advisories=%d", loaded, failed, skipped, advisories);
        emit_manage_row(emit, ctx, "rm.manage.diag.summary", settings_text(language, "Startup diagnostics"), help);
        for (int i = 0; i < H->nknown; i++) {
            RmKnown *k = H->known[i];
            if (!k->failed) continue;
            const char *reason = k->diagnostic[0] ? k->diagnostic : "failed to load";
            snprintf(title, sizeof title, "%s: %s", k->id, reason);
            snprintf(help, sizeof help, "fix: %s; reason: %s", failure_fix_hint(k->diagnostic), reason);
            snprintf(id, sizeof id, "rm.manage.diag.fail.%s", k->id);
            emit_manage_row(emit, ctx, id, title, help);
        }
        int warn_rows = 0;
        for (int i = 0; i < H->nknown && warn_rows < RM_MAX_F1_ADVISORY_ROWS; i++) {
            RmKnown *k = H->known[i];
            for (int a = 0; a < k->nadvisories && warn_rows < RM_MAX_F1_ADVISORY_ROWS; a++, warn_rows++) {
                RmAdvisory *ad = &k->advisories[a];
                snprintf(title, sizeof title, "%s: %s %s %s - %s", k->id, ad->kind, ad->target, ad->range, ad->reason);
                snprintf(help, sizeof help, "fix: %s; advisory: %s", ad->fix, ad->reason);
                snprintf(id, sizeof id, "rm.manage.diag.warn.%s.%d", k->id, a);
                emit_manage_row(emit, ctx, id, title, help);
            }
        }
    }

    // W2: Mod Handshake live status & last gate per-item breakdown (only emitted when a handshake host is bound).
    {
        RmHsUiSnapshot hs;
        if (rm_hs_host_ui_snapshot(&hs)) {
            if (!hs.enabled) {
                snprintf(help, sizeof help, "disabled (MHGU_RM_HANDSHAKE=0); drops=%llu",
                         (unsigned long long)hs.stats.drops);
            } else {
                snprintf(help, sizeof help,
                         "enabled; peers=%u; detail_log=%s; hello=%llu/%llu; query=%llu; answer=%llu/%llu; drops=%llu",
                         (unsigned)hs.peer_count, hs.detail_log ? "on" : "off",
                         (unsigned long long)hs.stats.hello_tx, (unsigned long long)hs.stats.hello_rx,
                         (unsigned long long)hs.stats.query_tx, (unsigned long long)hs.stats.answer_tx,
                         (unsigned long long)hs.stats.answer_rx, (unsigned long long)hs.stats.drops);
            }
            emit_manage_row(emit, ctx, "rm.manage.handshake.status", "Mod handshake", help);
            for (unsigned i = 0; i < hs.peer_count; i++) {
                const RmHsUiPeer *p = &hs.peers[i];
                const char *lag = p->lag_comp == RMHS_LAG_ON ? "on" : p->lag_comp == RMHS_LAG_OFF ? "off" : "unknown";
                snprintf(id, sizeof id, "rm.manage.handshake.peer.%u", i);
                snprintf(title, sizeof title, "  Peer %u.%u.%u.%u (ABI v%u, fmt v%u, lag=%s)",
                         (unsigned)((p->ip >> 24) & 255u), (unsigned)((p->ip >> 16) & 255u),
                         (unsigned)((p->ip >> 8) & 255u), (unsigned)(p->ip & 255u),
                         (unsigned)p->abi_actual, (unsigned)p->content_fmt, lag);
                snprintf(help, sizeof help,
                         "mapping=v%u; abi=%u..%u; formats=content:%u/wid:%u/save:%u/icon:%u; age=%ums",
                         (unsigned)p->mapping_version, (unsigned)p->abi_min, (unsigned)p->abi_max,
                         (unsigned)p->content_fmt, (unsigned)p->wid_ver, (unsigned)p->save_ver,
                         (unsigned)p->icon_bits, (unsigned)p->age_ms);
                emit_manage_row(emit, ctx, id, title, help);
            }
            if (hs.has_last_gate) {
                const RmHsGateResult *lg = &hs.last_gate;
                const char *mode = lg->mode == RMHS_MODE_JOIN ? "join" : lg->mode == RMHS_MODE_MIDJOIN ? "midjoin" : "depart";
                const char *ghelp = lg->detail[0] ? lg->detail : lg->summary;
                snprintf(title, sizeof title, "  Last gate: %s quest #%u -> %s",
                         mode, (unsigned)lg->quest_id, rm_hs_verdict_name(lg->verdict));
                emit_manage_row(emit, ctx, "rm.manage.handshake.last_gate", title, ghelp);
                for (unsigned j = 0; j < lg->issue_count; j++) {
                    const RmHsGateIssue *it = &lg->issues[j];
                    const char *cat = it->category == RMHS_CAT_QUEST ? "quest"
                                    : it->category == RMHS_CAT_MAP ? "map"
                                    : it->category == RMHS_CAT_SPECIES ? "species"
                                    : it->category == RMHS_CAT_EQUIPMENT ? "equipment"
                                    : it->category == RMHS_CAT_REWARD ? "reward"
                                    : it->category == RMHS_CAT_BEHAVIOR ? "behavior" : "item";
                    char who[24];
                    if (it->peer_ip != 0)
                        snprintf(who, sizeof who, "%u.%u.%u.%u",
                                 (unsigned)((it->peer_ip >> 24) & 255u), (unsigned)((it->peer_ip >> 16) & 255u),
                                 (unsigned)((it->peer_ip >> 8) & 255u), (unsigned)(it->peer_ip & 255u));
                    else
                        snprintf(who, sizeof who, "local");
                    snprintf(id, sizeof id, "rm.manage.handshake.issue.%u", j);
                    if (it->key[0])
                        snprintf(title, sizeof title, "    [%s] %s %s: %s",
                                 who, cat, it->key, rm_hs_reason_name(it->reason));
                    else if (it->id != 0)
                        snprintf(title, sizeof title, "    [%s] %s #%u: %s",
                                 who, cat, (unsigned)it->id, rm_hs_reason_name(it->reason));
                    else
                        snprintf(title, sizeof title, "    [%s] %s", who, rm_hs_reason_name(it->reason));
                    snprintf(help, sizeof help, "%s", ghelp);
                    emit_manage_row(emit, ctx, id, title, help);
                }
            }
        }
    }

    // W8: B1.2b Content Identity status, explicit backup/restore, and explicit orphan cleanup (emitted only when
    // identity mapping is unavailable, has entries, or has a backup file on disk).
    {
        RmIdentityUiSummary ids;
        identity_ui_summary(&ids);
        if (!ids.ok || ids.total > 0 || ids.has_backup) {
            if (!ids.ok) {
                snprintf(help, sizeof help, "unavailable (%s); keyed claims disabled; mapping.json preserved%s%s",
                         ids.unavailable[0] ? ids.unavailable : "load error",
                         H->identity_action_msg[0] ? "; " : "", H->identity_action_msg);
            } else {
                snprintf(help, sizeof help,
                         "mapping v%lld; entries=%d (active=%d, disabled=%d, orphan=%d); digest=%s%s%s",
                         (long long)ids.version, ids.total, ids.active, ids.disabled, ids.orphan, ids.digest,
                         H->identity_action_msg[0] ? "; " : "", H->identity_action_msg);
            }
            emit_manage_row(emit, ctx, "rm.manage.identity.status", "Content identity", help);
            if (ids.ok && ids.total > 0) {
                RmUiRow act = {.kind = RM_UI_ACTION, .enabled = 1, .action = 1};
                snprintf(act.id, sizeof act.id, "%s", RM_IDENTITY_BACKUP_ACTION);
                snprintf(act.title, sizeof act.title, "  Back up identity mapping");
                snprintf(act.help, sizeof act.help,
                         "Save a validated snapshot to runtime_mods/.identity/mapping.json.bak before modifying mods.");
                emit(ctx, &act);
            }
            if (ids.ok && ids.orphan > 0) {
                RmUiRow act = {.kind = RM_UI_ACTION, .enabled = 1, .action = 1};
                snprintf(act.id, sizeof act.id, "%s", RM_IDENTITY_PRUNE_ACTION);
                snprintf(act.title, sizeof act.title, "  Clean orphan identity entries (%d)", ids.orphan);
                snprintf(act.help, sizeof act.help,
                         "Automatically backs up mapping.json to mapping.json.bak, then removes %d orphan entry(s). Active and disabled mods are kept.",
                         ids.orphan);
                emit(ctx, &act);
            }
            if (ids.has_backup) {
                RmUiRow act = {.kind = RM_UI_ACTION, .enabled = 1, .action = 1};
                snprintf(act.id, sizeof act.id, "%s", RM_IDENTITY_RESTORE_ACTION);
                snprintf(act.title, sizeof act.title, "  Restore identity mapping backup");
                snprintf(act.help, sizeof act.help,
                         "Strictly validate runtime_mods/.identity/mapping.json.bak and atomically replace mapping.json. Restart recommended.");
                emit(ctx, &act);
            }
        }
    }

    emit_manage_row(emit, ctx, "rm.manage.section.mods", settings_text(language, "Installed mods"), "");
    for (int i = 0; i < H->nknown; i++) {
        RmKnown *k = H->known[i];
        int batch = atomic_load(&k->batch);
        const char *failure = k->failed ? "Failed" : batch >= BATCH_REJECTED ? "Content registration failed" : NULL;
        snprintf(title, sizeof title, "%s%s%s", k->name, failure ? " - " : "", failure ? settings_text(language, failure) : "");
        // Keep the historical prefix ("kind=...; <deps>") for compatibility; append manifest metadata and live dependency
        // status after it. Do not mention [load_order] here (the load-order section below owns that).
        int n = snprintf(help, sizeof help, "kind=%s%s%s", k->kind[0] ? k->kind : "?", k->deps[0] ? "; " : "", k->deps);
        if (k->failed && n > 0 && (size_t)n < sizeof help)
            n += snprintf(help + n, sizeof help - (size_t)n, "; %s", k->diagnostic);
        if (k->native_file[0] && n > 0 && (size_t)n < sizeof help)
            n += snprintf(help + n, sizeof help - (size_t)n, "; native=%s", k->native_file);
        if (k->version[0] && n > 0 && (size_t)n < sizeof help)
            n += snprintf(help + n, sizeof help - (size_t)n, "; version=%s", k->version);
        if (k->author[0] && n > 0 && (size_t)n < sizeof help)
            n += snprintf(help + n, sizeof help - (size_t)n, "; author=%s", k->author);
        if (k->description[0] && n > 0 && (size_t)n < sizeof help)
            n += snprintf(help + n, sizeof help - (size_t)n, "; %s", k->description);
        if (k->homepage[0] && n > 0 && (size_t)n < sizeof help)
            n += snprintf(help + n, sizeof help - (size_t)n, "; homepage=%s", k->homepage);
        if (k->license[0] && n > 0 && (size_t)n < sizeof help)
            n += snprintf(help + n, sizeof help - (size_t)n, "; license=%s", k->license);
        if (!k->boot_enabled && n > 0 && (size_t)n < sizeof help)
            n += snprintf(help + n, sizeof help - (size_t)n, "; disabled");
        if (k->nprovides && n > 0 && (size_t)n < sizeof help) {
            n += snprintf(help + n, sizeof help - (size_t)n, "; provides=");
            for (int p = 0; p < k->nprovides && n > 0 && (size_t)n < sizeof help; p++)
                n += snprintf(help + n, sizeof help - (size_t)n, "%s%s", p ? ", " : "", k->provides[p]);
        }
        for (int d = 0; d < k->ndeps && n > 0 && (size_t)n < sizeof help; d++) {
            char st[160];
            dep_status_text(&k->dep_list[d], st, sizeof st);
            n += snprintf(help + n, sizeof help - (size_t)n, "; %s %s %s: %s",
                          dep_kind_word(k->dep_list[d].kind), k->dep_list[d].id, k->dep_list[d].range, st);
        }
        if (k->advisory[0] && n > 0 && (size_t)n < sizeof help)
            n += snprintf(help + n, sizeof help - (size_t)n, "; advisory: %s", k->advisory);
        snprintf(id, sizeof id, "rm.manage.hdr.%s", k->id);
        emit_manage_row(emit, ctx, id, title, help);
        char detail[512] = "";
        mod_diagnostic(k, language, detail, sizeof detail);
        if (detail[0]) {
            snprintf(id, sizeof id, "rm.manage.diagnostic.%s", k->id);
            emit_manage_row(emit, ctx, id, detail, detail);
        }
        if (k->version[0] || k->author[0] || k->description[0]) {
            snprintf(title, sizeof title, "%s%s%s%s%s",
                     k->version[0] ? k->version : "", k->version[0] && k->author[0] ? " - " : "",
                     k->author[0] ? k->author : "", k->description[0] ? ": " : "", k->description[0] ? k->description : "");
            snprintf(id, sizeof id, "rm.manage.meta.%s", k->id);
            emit_manage_row(emit, ctx, id, title, k->homepage[0] ? k->homepage : k->license);
        }
        for (int d = 0; d < k->ndeps; d++) {
            char st[160];
            dep_status_text(&k->dep_list[d], st, sizeof st);
            snprintf(title, sizeof title, "  %s %s %s -> %s",
                     dep_kind_word(k->dep_list[d].kind), k->dep_list[d].id, k->dep_list[d].range, st);
            snprintf(id, sizeof id, "rm.manage.dep.%s.%d", k->id, d);
            emit_manage_row(emit, ctx, id, title, st);
        }
    }

    emit_manage_row(emit, ctx, "rm.manage.section.order", settings_text(language, "Current load order"), "");
    if (H->nmods == 0) {
        emit_manage_row(emit, ctx, "rm.manage.order.none", "-", "");
    } else {
        for (int i = 0; i < H->nmods; i++) {
            RmMod *m = H->mods[i];
            snprintf(title, sizeof title, "%d. %s %s", i + 1, m->name[0] ? m->name : m->id, m->version);
            snprintf(id, sizeof id, "rm.manage.order.%d", i);
            emit_manage_row(emit, ctx, id, title, m->id);
        }
    }

    emit_manage_row(emit, ctx, "rm.manage.conflicts", settings_text(language, "Mod conflicts"), "");
    // Writers may grow the vector while the menu is open. Never call emit under the lock.
    pthread_mutex_lock(&conflict_mu);
    int nconflicts = H->nconflicts;
    pthread_mutex_unlock(&conflict_mu);
    RmLdnBinding sockets[RM_LDN_MAX];
    int nsockets = rm_net_ldn_bindings(sockets);
    bool shared = false;
    for (int i = 0; i < nsockets; i++) shared |= sockets[i].shared;
    if (!nconflicts && !shared)
        emit_manage_row(emit, ctx, "rm.manage.no_conflicts", settings_text(language, "No conflicts found"), "");
    for (int i = 0; i < nconflicts; i++) {
        pthread_mutex_lock(&conflict_mu);
        RmConflict *c = H->conflicts[i];
        uint64_t count = c->occurrences;
        pthread_mutex_unlock(&conflict_mu);
        if (!c->active) continue;
        snprintf(id, sizeof id, "rm.manage.conflict.%d", i);
        const char *detail = c->detail;
        if (count > 1) {
            snprintf(help, sizeof help, "x%llu | first: %s", (unsigned long long)count, detail);
            detail = help;
        }
        emit_manage_row(emit, ctx, id, detail, detail);
    }
    for (int i = 0; i < nsockets; i++) {
        const RmLdnBinding *s = &sockets[i];
        if (!s->shared) continue;
        snprintf(id, sizeof id, "rm.manage.ldn.%u.%d", (unsigned)s->port, s->handle);
        snprintf(title, sizeof title, "%s %u | %s #%d", settings_text(language, "Shared LDN port"),
                 (unsigned)s->port, s->owner, s->handle);
        emit_manage_row(emit, ctx, id, title, settings_text(language,
                        "Broadcast can reach multiple sockets. Unicast reaches at most one. Use separate ports for independent receivers."));
    }
    if (H->nfailed > 0 || runtime_mods_last_init_error()[0]) {
        snprintf(title, sizeof title, "%s: %s", settings_text(language, "Failed"), runtime_mods_last_init_error());
        emit_manage_row(emit, ctx, "rm.manage.last_error", title, runtime_mods_last_init_error());
    }
    bool header = false;
    for (int i = 0; i < nsockets; i++) {
        const RmLdnBinding *s = &sockets[i];
        if (!s->have_traffic) continue;
        if (!header) {
            emit_manage_row(emit, ctx, "rm.manage.section.ldn", settings_text(language, "LDN datagrams"),
                            settings_text(language, "Local UDP submissions and reads per open socket. TX does not confirm delivery."));
            header = true;
        }
        const RmLdnTraffic *t = &s->traffic;
        snprintf(id, sizeof id, "rm.manage.traffic.%u.%d", (unsigned)s->port, s->handle);
        snprintf(title, sizeof title, "LDN %u | %s #%d | TX %llu RX %llu", (unsigned)s->port, s->owner, s->handle,
                 (unsigned long long)t->tx, (unsigned long long)t->rx);
        snprintf(help, sizeof help, "%s %u | %s %u | %s %llu | %s %llu | TX %llu B RX %llu B",
                 settings_text(language, "Queued"), (unsigned)t->queued, settings_text(language, "Peak queued"), (unsigned)t->peak,
                 settings_text(language, "Queue full drops"), (unsigned long long)t->full,
                 settings_text(language, "Truncated reads"), (unsigned long long)t->truncated,
                 (unsigned long long)t->tx_bytes, (unsigned long long)t->rx_bytes);
        emit_manage_row(emit, ctx, id, title, help);
    }
    if (H->trace_hooks) report_hooks(emit, ctx);
}

static void ui_rows(int page, int language, RmUiEmit emit, void *ctx) {
    if (page == RM_UI_PAGE_LIST) {
        emit_mod_list(language, emit, ctx);
        return;
    }
    if (page >= RM_UI_PAGE_SETTINGS) {
        int index = page - RM_UI_PAGE_SETTINGS;
        if (index >= H->nmods || !H->mods[index]->active) return;
        RmMod *m = H->mods[index];
        for (int i = 0; i < H->nsettings; i++) {
            RmSetting *s = H->settings[i];
            if (s->active && s->mod == m && !s->group) emit_setting_row(m, s, language, emit, ctx);
        }
        const RmSettingGroups *layout = m->setting_groups;
        for (int i = 0; layout && i < layout->count; i++) {
            bool first = true;
            for (int j = 0; j < H->nsettings; j++) {
                RmSetting *s = H->settings[j];
                if (!s->active || s->mod != m || s->group != i + 1) continue;
                if (first) {
                    const RmSettingGroup *group = &layout->groups[i];
                    RmUiRow row = {0};
                    char locale_key[64];
                    snprintf(locale_key, sizeof locale_key, "settings.group.%s", group->id);
                    // Both IDs may contain dots, but name_ok excludes ':' from both.
                    snprintf(row.id, sizeof row.id, "rm-group.%s:%s", m->id, group->id);
                    snprintf(row.title, sizeof row.title, "%s", locale_text(m, language, locale_key, group->title));
                    row.kind = RM_UI_SETTING_GROUP;
                    row.enabled = 1;
                    emit(ctx, &row);
                    first = false;
                }
                emit_setting_row(m, s, language, emit, ctx);
            }
        }
        return;
    }
    if (page == RM_UI_PAGE_MANAGE) {
        emit_manage_rows(language, emit, ctx);
        return;
    }
    for (int mi = 0; mi < H->nmods; mi++) {
        RmMod *m = H->mods[mi];
        if (!m->active) continue;
        int has = 0;
        for (int i = 0; i < H->nsettings; i++)
            if (H->settings[i]->active && H->settings[i]->mod == m && H->settings[i]->page_index == page) has = 1;
        if (!has) continue;
        RmUiRow header;
        memset(&header, 0, sizeof header);
        snprintf(header.id, sizeof header.id, "rm.%s.header", m->id);
        snprintf(header.title, sizeof header.title, "%s", locale_text(m, language, "name", m->name));
        header.kind = RM_UI_HEADER;
        header.header = 1;
        header.enabled = 0;
        emit(ctx, &header);
        for (int i = 0; i < H->nsettings; i++) {
            RmSetting *s = H->settings[i];
            if (!s->active || s->mod != m || s->page_index != page) continue;
            emit_setting_row(m, s, language, emit, ctx);
        }
    }
}

static const RmUiOps g_ui_ops = {ui_rows, settings_adjust, settings_activate, settings_set_choice,
                                 settings_get_float, settings_set_float, settings_get_text, settings_set_text,
                                 settings_dirty, settings_save, settings_reset_page, settings_discard,
                                 rm_host_last_error};

// ----------------------------------------------------------------------------- settings / config API (Lua)

int rm_host_setting_add(RmMod *mod, const RmSettingSpec *spec, int *out_slot) {
    int page = rm_ui_page_index(spec->page[0] ? spec->page : "mods");
    if (page < 0) { set_error("unknown settings page '%s'", spec->page); return -1; }
    for (int i = 0; i < H->nsettings; i++) {
        RmSetting *s = H->settings[i];
        if (s->active && s->mod == mod && !strcmp(s->spec.id, spec->id)) {
            set_error("duplicate setting id: %s", spec->id);
            return -1;
        }
    }
    RmSetting *s = vec_new((void ***)&H->settings, &H->nsettings, &H->cap_settings, sizeof *s);
    if (!s) return -1;
    s->active = 1;
    s->mod = mod;
    s->spec = *spec;
    s->page_index = page;
    s->group = setting_group(mod, spec->id);
    if (spec->kind == RM_SET_BOOL) {
        s->bval = s->bdef = s->bsaved = spec->def_bool ? 1 : 0;
    } else if (spec->kind == RM_SET_INT) {
        s->ival = s->idef = s->isaved = spec->def_int;
    } else if (spec->kind == RM_SET_FLOAT) {
        double lo = spec->fmin, hi = spec->fmax;
        if (hi <= lo) { lo = -1000000.0; hi = 1000000.0; }
        s->spec.fmin = lo;
        s->spec.fmax = hi;
        if (!(s->spec.fstep > 0)) s->spec.fstep = 0.1;
        double d = spec->def_float;
        if (d < lo) d = lo;
        if (d > hi) d = hi;
        s->fval = s->fdef = s->fsaved = d;
    } else if (spec->kind == RM_SET_TEXT) {
        if (strlen(spec->def_text) >= RM_UI_TEXT_MAX || strchr(spec->def_text, '\n') || strchr(spec->def_text, '\r')) {
            s->active = 0;
            set_error("text default is too long or contains a newline");
            return -1;
        }
        snprintf(s->sval, sizeof s->sval, "%s", spec->def_text);
        snprintf(s->sdef, sizeof s->sdef, "%s", spec->def_text);
        snprintf(s->ssaved, sizeof s->ssaved, "%s", spec->def_text);
    } else if (spec->kind == RM_SET_ACTION) {
        if (!spec->fn_ref && !(spec->is_native_action && spec->nfn) && !(spec->is_wasm_action && spec->wfn)) { s->active = 0; set_error("action setting needs a callback"); return -1; }
    } else if (spec->kind == RM_SET_CHOICE) {
        if (spec->nchoices < 1 || spec->nchoices > 8) { s->active = 0; set_error("choice setting needs 1..8 choices"); return -1; }
        int def = 0;
        if (spec->def_choice[0]) {
            def = -1;
            for (int i = 0; i < spec->nchoices; i++)
                if (!strcmp(spec->choices[i], spec->def_choice)) { def = i; break; }
            if (def < 0) { s->active = 0; set_error("default choice is not in choices"); return -1; }
        }
        s->choice_def = s->choice_saved = def;
        s->choice_index = def;
        snprintf(s->sdef, sizeof s->sdef, "%s", spec->choices[def]);
        snprintf(s->ssaved, sizeof s->ssaved, "%s", s->sdef);
        snprintf(s->sval, sizeof s->sval, "%s", s->sdef);
    } else {
        s->active = 0;
        set_error("unsupported setting kind");
        return -1;
    }
    if (out_slot) *out_slot = H->nsettings - 1;
    return 0;
}

int rm_host_setting_locale(RmMod *mod, const char *id, const char *label_key, const char *help_key) {
    if (!mod || !id || !*id) { set_error("setting_locale: id required"); return -1; }
    for (int i = 0; i < H->nsettings; i++) {
        RmSetting *s = H->settings[i];
        if (!s->active || s->mod != mod || strcmp(s->spec.id, id)) continue;
        if (label_key) {
            if (strlen(label_key) >= sizeof s->spec.label_key) { set_error("setting_locale: label_key too long"); return -1; }
            snprintf(s->spec.label_key, sizeof s->spec.label_key, "%s", label_key);
        }
        if (help_key) {
            if (strlen(help_key) >= sizeof s->spec.help_key) { set_error("setting_locale: help_key too long"); return -1; }
            snprintf(s->spec.help_key, sizeof s->spec.help_key, "%s", help_key);
        }
        return 0;
    }
    set_error("setting_locale: no active setting '%s'", id);
    return -1;
}

int rm_host_config_get(RmMod *mod, const char *key, int *kind, int *bval, long *ival, double *fval, char *sval, size_t sval_size) {
    RmSetting *s = find_setting_key(mod, key);
    if (!s || s->spec.kind == RM_SET_ACTION) { set_error("config key not found: %s", key); return -1; }
    if (kind) *kind = s->spec.kind;
    if (bval) *bval = s->bval;
    if (ival) *ival = s->ival;
    if (fval) *fval = s->fval;
    if (sval && sval_size) snprintf(sval, sval_size, "%s", s->sval);
    return 0;
}

// ----------------------------------------------------------------------------- events

static const char *event_perm_name(const char *name) {
    if (!strncmp(name, "host.", 5)) return "event.host";
    if (!strncmp(name, "game.", 5)) return "event.game";
    return NULL;
}

static int event_add_core(RmMod *mod, const char *name, int priority, int fn_ref, int is_native, void *nfn, void *nuser, int is_wasm, void *wfn, int *out_handle) {
    if (!name || strlen(name) > 39 || !event_perm_name(name)) { set_error("invalid event name"); return -1; }
    if (strcmp(name, "host.frame") && strcmp(name, "host.settings_save") && !point_by_name(name)) {
        set_error("unknown or unavailable event '%s' (host.frame, host.settings_save, and the named game.* points are)", name);
        return -1;
    }
    int slot = H->nevents;
    RmEvent *ev = vec_new((void ***)&H->events, &H->nevents, &H->cap_events, sizeof *ev);
    if (!ev) return -1;
    ev->active = 1;
    ev->mod = mod;
    ev->priority = priority;
    ev->seq = H->next_seq++;
    ev->fn_ref = fn_ref;
    ev->is_native = is_native;
    ev->is_wasm = is_wasm;
    ev->nfn = nfn;
    ev->nuser = nuser;
    ev->wfn = wfn;
    snprintf(ev->name, sizeof ev->name, "%s", name);
    if (out_handle) *out_handle = slot + 1;
    return 0;
}

int rm_host_event_add(RmMod *mod, const char *name, int priority, int fn_ref, int *out_handle) {
    return event_add_core(mod, name, priority, fn_ref, 0, NULL, NULL, 0, NULL, out_handle);
}

int rm_host_event_remove(RmMod *mod, int handle) {
    if (handle < 1 || handle > H->nevents) { set_error("invalid event handle"); return -1; }
    RmEvent *ev = H->events[handle - 1];
    if (!ev->active || ev->mod != mod) { set_error("invalid event handle"); return -1; }
    ev->active = 0;
    return 0;
}

void runtime_mods_events_emit(const char *name, double dt) {
    if (!H->active || !name || strlen(name) > 39) return;
    if (H->q_count >= (int)(sizeof H->event_q / sizeof H->event_q[0])) return;
    int t = H->q_tail;
    snprintf(H->event_q[t], sizeof H->event_q[t], "%s", name);
    H->event_dt[t] = dt;
    H->q_tail = (t + 1) % (int)(sizeof H->event_q / sizeof H->event_q[0]);
    H->q_count++;
}

static void dispatch_event(const char *name, double dt) {
    RmEvent **list = __builtin_alloca((size_t)(H->nevents ? H->nevents : 1) * sizeof *list);
    int n = 0;
    for (int i = 0; i < H->nevents; i++) {
        RmEvent *ev = H->events[i];
        if (ev->active && ev->mod->active && !ev->mod->hooks_disabled && !strcmp(ev->name, name)) list[n++] = ev;
    }
    for (int i = 0; i < n; i++)
        for (int j = i + 1; j < n; j++) {
            RmEvent *a = list[i], *b = list[j];
            if (b->priority > a->priority || (b->priority == a->priority && b->seq < a->seq)) {
                list[i] = b;
                list[j] = a;
            }
        }
    RmCall *saved_call = t_lua_call;
    t_lua_call = NULL;
    for (int i = 0; i < n; i++) {
        RmEvent *ev = list[i];
        if (ev->mod->hooks_disabled) continue;
        if (ev->is_wasm) {
            int kind = !strcmp(name, "host.frame") ? 1 : !strcmp(name, "host.settings_save") ? 2
                     : rm_gameplay_event_kind(name);
            char err[300] = "";
            if (rm_wasm_call_event(ev->mod, ev->wfn, kind, err, sizeof err) != 0) {
                H->last_error[0] = 0;
                snprintf(H->last_error, sizeof H->last_error, "[rm:%s] wasm event %s error: %.220s", ev->mod->id, name, err);
                LOG("[rm] %s\n", H->last_error);
                callback_error(ev->mod);
            }
            continue;
        }
        if (ev->is_native) {
            RmMod *prev_run = (RmMod *)g_native_running;
            g_native_running = ev->mod;
            ((RmEventFn)ev->nfn)((const RmHostApi *)ev->mod->native_api, ev->nuser, name, dt);
            g_native_running = prev_run;
            continue;
        }
        char err[300] = "";
        if (rm_lua_call_event(ev->mod, ev->fn_ref, name, dt, err, sizeof err) != 0) {
            H->last_error[0] = 0;
            snprintf(H->last_error, sizeof H->last_error, "[rm:%s] event %s error: %.240s", ev->mod->id, name, err);
            LOG("[rm] %s\n", H->last_error);
            callback_error(ev->mod);
        }
    }
    t_lua_call = saved_call;
}

int runtime_mods_events_drain(void) {
    int drained = 0;
    while (H->q_count > 0) {
        char name[40];
        double dt;
        snprintf(name, sizeof name, "%s", H->event_q[H->q_head]);
        dt = H->event_dt[H->q_head];
        H->q_head = (H->q_head + 1) % (int)(sizeof H->event_q / sizeof H->event_q[0]);
        H->q_count--;
        drained++;
        dispatch_event(name, dt);
    }
    return drained;
}

void runtime_mods_notify(const char *title, const char *text) { overlay_notice(title ? title : "", text ? text : ""); }
void rm_host_notify(RmMod *mod, const char *title, const char *text) {
    (void)mod;
    overlay_notice(title ? title : "", text ? text : "");
}
void rm_host_log(RmMod *mod, int level, const char *msg) {
    (void)level;
    LOG("[rm:%s] %s\n", mod->id, msg ? msg : "");
}

// ----------------------------------------------------------------------------- hook registry / dispatch

int runtime_mod_hook_has(uint32_t addr) {
    if (!H->active) return 0;
    // Gameplay-layer tracking points are always intercepted while mods are loaded (no mod hook needed).
    if (rm_gameplay_is_tracking_addr(addr)) return 1;
    for (int i = 0; i < H->nhooks; i++)
        if (H->hooks[i]->active && H->hooks[i]->addr == addr) return 1;
    if (H->nevents) {
        for (int pi = 0; pi < H->npoints; pi++) {
            RmPoint *p = &H->points[pi];
            if (!p->addr || p->addr != addr) continue;
            for (int i = 0; i < H->nevents; i++)
                if (H->events[i]->active && H->events[i]->mod->active && !strcmp(H->events[i]->name, p->name)) return 1;
        }
    }
    return 0;
}

static RmConflict *append_conflict_locked(int kind, const char *detail) {
    RmConflict *c = vec_new((void ***)&H->conflicts, &H->nconflicts, &H->cap_conflicts, sizeof *c);
    if (!c) return NULL;
    c->active = 1;
    c->kind = kind;
    snprintf(c->detail, sizeof c->detail, "%.239s", detail ? detail : "");
    return c;
}

static void record_conflict(int kind, const char *detail, uint32_t addr, const RmMod *earlier, const RmMod *later, int slot) {
    pthread_mutex_lock(&conflict_mu);
    RmConflict *c = append_conflict_locked(kind, detail);
    if (c) {
        c->addr = addr;
        c->earlier = earlier;
        c->later = later;
        c->slot = slot;
    }
    pthread_mutex_unlock(&conflict_mu);
    if (c) LOG("[rm] conflict: %s\n", c->detail);
}

// Hook write tracking: read-modify-write composes automatically (A +10, B sees +10 then +100 => +110); identical writes
// merge; an absolute write over an earlier different writer without reading it is recorded as a conflict (last write
// wins, like an override; fix by using call_arg/call_result or priority/load order).
// Conflict slot numbering (see RmCall): 0..3 r0-r3, 4..7 stack words 4..7, 8..11 result r0-r3,
// 12..75 tracked stack words 8..71. The first 9 names/values are unchanged from the legacy frame.
static const char *call_slot_name(int slot) {
    static const char *const names[] = {
        "r0", "r1", "r2", "r3", "entry_sp+0", "entry_sp+4", "entry_sp+8", "entry_sp+12", "result",
        "result.r1", "result.r2", "result.r3"
    };
    if (slot >= 0 && slot < (int)(sizeof names / sizeof names[0])) return names[slot];
    if (slot >= 12 && slot < 12 + 64) {
        static __thread char buf[24];
        snprintf(buf, sizeof buf, "entry_sp+%u", 4u * (uint32_t)(slot - 8));
        return buf;
    }
    return "?";
}

// Only the conflict path pays for grouping. A changing pointer/value must not allocate
// and log a fresh row on every call. Mod objects have stable addresses until shutdown.
static void record_hook_write(uint32_t addr, int slot, RmMod *earlier, uint32_t old, RmMod *later, uint32_t value) {
    size_t buckets = sizeof H->write_conflicts / sizeof H->write_conflicts[0];
    size_t bucket = ((addr >> 2) ^ (unsigned)slot) % buckets;
    pthread_mutex_lock(&conflict_mu);
    for (RmConflict *c = H->write_conflicts[bucket]; c; c = c->next_write) {
        if (c->addr == addr && c->slot == slot && c->earlier == earlier && c->later == later) {
            c->occurrences++;
            pthread_mutex_unlock(&conflict_mu);
            return;
        }
    }
    char d[240];
    snprintf(d, sizeof d, "hook %s conflict at %s: %s set %u, %s writes %u without reading it [%s] "
             "(last write wins; read-modify-write to merge)",
             slot >= 8 && slot <= 11 ? "result" : "arg", hook_name(addr), earlier->id, old, later->id, value,
             call_slot_name(slot));
    RmConflict *c = append_conflict_locked(RM_CONFLICT_HOOK_WRITE, d);
    if (c) {
        c->addr = addr;
        c->slot = slot;
        c->earlier = earlier;
        c->later = later;
        c->occurrences = 1;
        c->next_write = H->write_conflicts[bucket];
        H->write_conflicts[bucket] = c;
    }
    pthread_mutex_unlock(&conflict_mu);
    if (c) LOG("[rm] conflict: %s\n", c->detail);
}

static RmCallTrack *call_track_slot(RmCall *c, int slot) {
    if (!c || slot < 0) return NULL;
    if (slot < 12) return &c->track[slot];
    if (slot < 12 + 64) return &c->xtrack[slot - 12];
    return NULL;
}
static void call_note_read(RmCall *c, RmMod *mod, int slot) {
    RmCallTrack *t = call_track_slot(c, slot);
    if (t) t->reader = mod;
}
static void call_note_write(RmCall *c, RmMod *mod, int slot, uint32_t value) {
    if (!c || !mod) return;
    RmCallTrack *t = call_track_slot(c, slot);
    if (!t) return;
    if (t->writer && t->writer != mod && t->value != value && t->reader != mod) {
        record_hook_write(c->addr, slot, t->writer, t->value, mod, value);
    }
    t->writer = mod;
    t->value = value;
    t->reader = NULL;
}

static int hook_add_common(RmMod *mod, uint32_t addr, int point_id, const char *pname, int phase, int priority,
                           int fn_ref, int flags, int is_native, void *nfn, void *nuser, int is_wasm, void *wfn, int *out_handle) {
    if (!mod || !addr) { set_error("invalid hook target"); return -1; }
    if (phase < RM_HOOK_BEFORE || phase > RM_HOOK_REPLACE) { set_error("invalid hook phase"); return -1; }
    if (priority < -1000000 || priority > 1000000) priority = priority < 0 ? -1000000 : 1000000;
    const char *name = pname ? pname : hook_name(addr);
    if (phase == RM_HOOK_REPLACE) {
        for (int i = 0; i < H->nhooks; i++) {
            RmHook *o = H->hooks[i];
            if (!o->active || o->phase != RM_HOOK_REPLACE || o->addr != addr) continue;
            char d[200];
            snprintf(d, sizeof d, "REPLACE conflict at %s: %s already replaces it; %s rejected", name, o->mod->id, mod->id);
            record_conflict(RM_CONFLICT_REPLACE_MULTIPLE, d, addr, o->mod, mod, 0);
            set_error("replace conflict: %s is already replaced by %s", name, o->mod->id);
            return -1;
        }
        uint32_t existing = fnhook_get(addr);
        if (existing && !(flags & RM_HOOK_OVERRIDE)) {
            set_error("REPLACE blocked at %s: Forge/port hook present (use BEFORE/AROUND or RM_HOOK_OVERRIDE)", name);
            return -1;
        }
        if (existing) {
            char d[200];
            snprintf(d, sizeof d, "REPLACE at %s by %s overrides an existing Forge/port detour (RM_HOOK_OVERRIDE)", name, mod->id);
            record_conflict(RM_CONFLICT_REPLACE_DETOUR, d, addr, NULL, mod, 0);
        }
    }
    pthread_mutex_lock(&report_mu);
    int slot = H->nhooks;
    RmHook *hk = vec_new((void ***)&H->hooks, &H->nhooks, &H->cap_hooks, sizeof *hk);
    if (!hk) { pthread_mutex_unlock(&report_mu); return -1; }
    hk->active = 1;
    hk->slot = slot;
    hk->mod = mod;
    hk->addr = addr;
    hk->point_id = point_id;
    hk->phase = phase;
    hk->priority = priority;
    hk->seq = H->next_seq++;
    hk->fn_ref = fn_ref;
    hk->flags = flags;
    hk->is_native = is_native;
    hk->is_wasm = is_wasm;
    hk->nfn = nfn;
    hk->nuser = nuser;
    hk->wfn = wfn;
    if (H->trace_hooks) {
        RmHookStats *s = calloc(1, sizeof *s);
        if (s) {
            hk->stats = s;
            s->hook = hk;
            s->prev = __atomic_load_n(&H->hook_stats, __ATOMIC_RELAXED);
            __atomic_store_n(&H->hook_stats, s, __ATOMIC_RELEASE);
        } else LOG("[rm] no memory for hook statistics #%d\n", slot+1);
    }
    pthread_mutex_unlock(&report_mu);
    fnhook_rm_update(hk->addr);
    if (out_handle) *out_handle = slot + 1;
    return 0;
}

int rm_host_hook_add(RmMod *mod, const char *point, int phase, int priority, int fn_ref, int flags, int *out_handle) {
    RmPoint *p = point_by_name(point);
    if (!p) { set_error("unknown or unavailable hook point: %s", point ? point : "?"); return -1; }
    return hook_add_common(mod, p->addr, p->id, p->name, phase, priority, fn_ref, flags, 0, NULL, NULL, 0, NULL, out_handle);
}

int rm_host_hook_add_addr(RmMod *mod, uint32_t addr, int phase, int priority, int fn_ref, int flags, int *out_handle) {
    if (addr >= HLE_BASE || !dispatch_lookup(addr)) { set_error("hook address %08x is not a recompiled function entry", addr); return -1; }
    return hook_add_common(mod, addr, 0, NULL, phase, priority, fn_ref, flags, 0, NULL, NULL, 0, NULL, out_handle);
}

uint32_t rm_host_style_query(uint32_t actor) {
    return gu_actor_style(guest_current(), actor);
}

// Bind once, during registration. Filtering is opt-in and never makes a REPLACE
// composable. Only an owner may narrow its own function hook.
int rm_host_style_filter(RmMod *mod, int handle, uint32_t style_id, uint32_t actor_arg) {
    RmHook *hk = mod && handle > 0 && handle <= H->nhooks ? H->hooks[handle-1] : NULL;
    if (!hk || mod->active || !hk->active || hk->mod != mod || hk->phase == RM_HOOK_REPLACE ||
        style_id < 10 || style_id > 65535 || actor_arg > 3 || hk->style_filter) {
        set_error("style_filter: during init only, expected owned, unfiltered BEFORE/AROUND/AFTER hook, style 10..65535 and actor r0..r3");
        return -1;
    }
    hk->style_filter = (style_id << 2) | actor_arg;
    return 0;
}

int rm_host_hook_remove(RmMod *mod, int handle) {
    if (handle < 1 || handle > H->nhooks) { set_error("invalid hook handle"); return -1; }
    RmHook *hk = H->hooks[handle - 1];
    if (!hk->active || hk->mod != mod) { set_error("invalid hook handle"); return -1; }
    report_deactivate(&hk->active);
    fnhook_rm_update(hk->addr);
    return 0;
}

// ---- instruction-level hooks (Phase 2): BEFORE/AFTER handlers on PC(s) inside an interpreted function.
// The containing function is switched to the interpreter (dispatch_interpret). Each instruction at a hooked PC runs
// the handlers with a call handle (r0..r3 in args 0..3; args 0..3 are copied back to the CPU after the handlers).
// A BEFORE/AFTER handler may call rm.insn_skip(call, new_pc) to skip/redirect (AFTER: override the next PC; BEFORE: do
// not execute the instruction and continue at new_pc). The function stays interpreted after the last hook is removed.
static uint32_t runtime_mod_insn_run(Cpu *c, uint32_t pc, int phase);
static uint32_t runtime_mod_insn_before(Cpu *c, uint32_t pc) { return runtime_mod_insn_run(c, pc, RM_HOOK_BEFORE); }
static uint32_t runtime_mod_insn_after(Cpu *c, uint32_t pc, uint32_t next) {
    (void)next;
    return runtime_mod_insn_run(c, pc, RM_HOOK_AFTER);
}
int runtime_mod_insn_active_at(uint32_t pc) {
    for (int i = 0; i < H->ninsns; i++) {
        RmInsnHook *ih = H->insns[i];
        if (ih->active && pc >= ih->fn_lo && pc < ih->fn_hi) return 1;
    }
    return 0;
}
int runtime_mod_force_interp(uint32_t entry) {
    for (int i = 0; i < H->ninsns; i++) {
        RmInsnHook *ih = H->insns[i];
        if (ih->active && ih->fn_lo == entry) return 1;
    }
    return 0;
}
static void insn_update_ptr(void) {
    g_interp_insn_hook = NULL;
    g_interp_insn_after = NULL;
    g_interp_insn_need_interp = NULL;
    int any = 0;
    for (int i = 0; i < H->ninsns; i++) {
        if (!H->insns[i]->active) continue;
        any = 1;
        if (H->insns[i]->phase == RM_HOOK_AFTER) g_interp_insn_after = runtime_mod_insn_after;
        else g_interp_insn_hook = runtime_mod_insn_before;
    }
    if (any) g_interp_insn_need_interp = runtime_mod_insn_active_at;
}
int rm_host_insn_add(RmMod *mod, uint32_t addr, int phase, int priority, int fn_ref, int is_native, void *nfn, void *nuser,
                     int is_wasm, void *wfn, int *out_handle) {
    if (!mod || !addr) { set_error("insn hook: invalid target"); return -1; }
    if (phase != RM_HOOK_BEFORE && phase != RM_HOOK_AFTER) { set_error("insn hook: only BEFORE (1) and AFTER (3) are supported"); return -1; }
    if (addr >= HLE_BASE || !dispatch_lookup(addr)) { set_error("insn hook: %08x is not a recompiled function address", addr); return -1; }
    if (!patch_addr_in_code(addr)) { set_error("insn hook: %08x is not game code", addr); return -1; }
    if (priority < -1000000 || priority > 1000000) priority = priority < 0 ? -1000000 : 1000000;
    uint32_t next = 0, entry = dispatch_function_at(addr, &next);
    if (!entry) { set_error("insn hook: no function entry holds %08x", addr); return -1; }
    Module *m = &g_modules[addr >= SDK_BASE ? 1 : 0];
    uint32_t end = next ? next : m->base + m->text_off + m->text_size;
    interp_add_range(entry, end);  // RM's own forced-interpret range: no dispatch_interpret slots/stubs/hook slots
    pthread_mutex_lock(&report_mu);
    int slot = H->ninsns;
    RmInsnHook *ih = vec_new((void ***)&H->insns, &H->ninsns, &H->cap_insns, sizeof *ih);
    if (!ih) { pthread_mutex_unlock(&report_mu); return -1; }
    ih->active = 1; ih->mod = mod; ih->addr = addr; ih->fn_lo = entry; ih->fn_hi = end; ih->phase = phase; ih->priority = priority; ih->seq = ++H->next_seq;
    ih->fn_ref = fn_ref; ih->is_native = is_native; ih->is_wasm = is_wasm; ih->nfn = nfn; ih->nuser = nuser; ih->wfn = wfn;
    pthread_mutex_unlock(&report_mu);
    insn_update_ptr();
    fnhook_rm_update(entry);  // g_fnhook bit so calls reach fnhook_enter -> runtime_mod_force_interp -> interp_run
    if (out_handle) *out_handle = slot + 1;
    return 0;
}
int rm_host_insn_remove(RmMod *mod, int handle) {
    if (handle < 1 || handle > H->ninsns) { set_error("invalid instruction hook handle"); return -1; }
    RmInsnHook *ih = H->insns[handle - 1];
    if (!ih->active || ih->mod != mod) { set_error("invalid instruction hook handle"); return -1; }
    report_deactivate(&ih->active);
    insn_update_ptr();
    return 0;
}
int rm_host_insn_skip(RmMod *mod, long long call_id, uint32_t next_pc) {
    RmCall *c = active_call_by_id(call_id);
    if (!c || c->cur_mod != mod) { set_error("invalid or inactive call handle"); return -1; }
    c->insn_skip = 1;
    c->insn_next_pc = next_pc;
    return 0;
}
int runtime_mods_insn_count(void) {
    int n = 0;
    for (int i = 0; i < H->ninsns; i++) if (H->insns[i]->active) n++;
    return n;
}
static void remove_mod_insns(RmMod *m) {
    int any = 0;
    uint32_t *entries = __builtin_alloca((size_t)(H->ninsns ? H->ninsns : 1) * sizeof *entries);
    int nent = 0;
    for (int i = 0; i < H->ninsns; i++)
        if (H->insns[i]->active && H->insns[i]->mod == m) {
            report_deactivate(&H->insns[i]->active);
            any = 1;
            entries[nent++] = H->insns[i]->fn_lo;
        }
    if (any) {
        insn_update_ptr();
        for (int i = 0; i < nent; i++) fnhook_rm_update(entries[i]);
    }
}
static int cmp_insn(const void *pa, const void *pb) {
    const RmInsnHook *a = *(const RmInsnHook *const *)pa, *b = *(const RmInsnHook *const *)pb;
    if (a->priority != b->priority) return a->priority > b->priority ? -1 : 1;
    return a->seq < b->seq ? -1 : (a->seq > b->seq ? 1 : 0);
}
static void insn_error(RmMod *m, uint32_t addr, const char *err) {
    H->last_error[0] = 0;
    snprintf(H->last_error, sizeof H->last_error, "[rm:%s] instruction hook at %08x error: %.200s", m->id, addr, err ? err : "?");
    LOG("[rm] %s\n", H->last_error);
    callback_error(m);
}
static uint32_t runtime_mod_insn_run(Cpu *c, uint32_t pc, int phase) {
    if (!H->active || !H->ninsns) return 0;
    RmInsnHook **list = __builtin_alloca((size_t)(H->ninsns ? H->ninsns : 1) * sizeof *list);
    int n = 0;
    for (int i = 0; i < H->ninsns; i++) {
        RmInsnHook *ih = H->insns[i];
        if (ih->active && ih->phase == phase && ih->addr == pc && !mod_skip(ih->mod)) list[n++] = ih;
    }
    if (!n) return 0;
    if (n > 1) qsort(list, (size_t)n, sizeof list[0], cmp_insn);
    RmCall call;
    memset(&call, 0, sizeof call);
    call.active = 1;
    call.id = __atomic_add_fetch(&H->next_call_id, 1, __ATOMIC_RELAXED);
    call.addr = pc;
    call.instruction_hook = 1;
    call.cpu = c;
    call.entry_sp = c->r[13];
    call.entry_lr = c->r[14];
    call.origin_flags = t_next_depth ? RM_ORIGIN_IN_CALL_NEXT : 0;
    for (int i = 0; i < 4; i++) call.args[i] = c->r[i];
    call.result = c->r[0];
    for (int i = 0; i < 3; i++) call.result_r[i] = c->r[i + 1];
    int pushed = t_call_depth < RM_MAX_CALL_DEPTH;
    if (pushed) t_call_stack[t_call_depth++] = &call;
    RmCall *saved_lua = t_lua_call;
    for (int k = 0; k < n; k++) {
        RmInsnHook *ih = list[k];
        RmMod *m = ih->mod;
        call.cur_mod = m;
        call.cur_phase = phase;
        if (ih->is_native) {
            t_lua_call = NULL;
            RmMod *prev_run = (RmMod *)g_native_running;
            g_native_running = m;
            ((RmHookFn)ih->nfn)((RmCallHandle *)&call, (const RmHostApi *)m->native_api, ih->nuser);
            g_native_running = prev_run;
            t_lua_call = saved_lua;
        } else if (ih->is_wasm) {
            t_lua_call = NULL;
            char err[300] = "";
            if (rm_wasm_call_hook(m, ih->wfn, (uint32_t)call.id, 0, err, sizeof err) != 0) insn_error(m, pc, err);
            t_lua_call = saved_lua;
        } else {
            t_lua_call = &call;
            char err[300] = "";
            if (rm_lua_call_hook(m, ih->fn_ref, (long long)call.id, 0, err, sizeof err) != 0) insn_error(m, pc, err);
            t_lua_call = saved_lua;
        }
    }
    for (int i = 0; i < 4; i++) c->r[i] = call.args[i];
    t_lua_call = saved_lua;
    if (pushed) t_call_depth--;
    call.active = 0;
    return call.insn_skip ? call.insn_next_pc : 0;
}
// ---- custom UI panels (Phase 2 MVP): mods register a titled panel with a draw callback called each ImGui frame while
// the overlay builds its frame (overlay.cpp binds text/button drawing through rm_ui_draw_bind). rm.ui_panel / text /
// button; the callback runs on the game thread inside the ImGui frame. Errors follow the 3-strike hook/event rule.
static RmUiDrawOps g_ui_draw;
void rm_ui_draw_bind(const RmUiDrawOps *ops) {
    if (ops) g_ui_draw = *ops;
    else memset(&g_ui_draw, 0, sizeof g_ui_draw);
}
void rm_host_ui_text(const char *text) {
    if (g_ui_draw.text) g_ui_draw.text(text ? text : "");
}
int rm_host_ui_button(const char *label) {
    return g_ui_draw.button ? g_ui_draw.button(label ? label : "") : 0;
}
int rm_host_ui_checkbox(const char *label, int value) {
    return g_ui_draw.checkbox ? g_ui_draw.checkbox(label ? label : "", value ? 1 : 0) : (value ? 1 : 0);
}
double rm_host_ui_slider(const char *label, double value, double min, double max, double step) {
    return g_ui_draw.slider ? g_ui_draw.slider(label ? label : "", value, min, max, step) : value;
}
int rm_host_ui_input(const char *label, char *buf, int size) {
    return g_ui_draw.input ? g_ui_draw.input(label ? label : "", buf, size) : 0;
}
int rm_host_ui_select(const char *label, const char *options, int index) {
    return g_ui_draw.select ? g_ui_draw.select(label ? label : "", options ? options : "", index) : index;
}
int rm_host_ui_table(const char *label, const char *data) {
    return g_ui_draw.table ? g_ui_draw.table(label ? label : "", data ? data : "") : -1;
}
int rm_host_ui_tree(const char *label) {
    return g_ui_draw.tree ? g_ui_draw.tree(label ? label : "") : 0;
}
void rm_host_ui_tree_end(void) {
    if (g_ui_draw.tree_end) g_ui_draw.tree_end();
}

// ---- P4 assets/textures/custom drawing ---------------------------------------------------------------------------
static int asset_rel_ok(const char *path) {
    if (!path || !*path || strlen(path) > 240) return 0;
    if (path[0] == '/' || path[0] == '\\' || strchr(path, '\\') || strstr(path, "..")) return 0;
    if (strchr(path, ':')) return 0;
    return 1;
}
int rm_host_asset_read(RmMod *mod, const char *path, void **out, int *out_len) {
    if (!mod || !out || !out_len || !asset_rel_ok(path)) { set_error("asset_read: invalid path (relative, no .., no drive/backslash)"); return -1; }
    char full[PATH_MAX];
    snprintf(full, sizeof full, "%s/%s", mod->dir, path);
    FILE *f = fopen(full, "rb");
    if (!f) { set_error("asset_read: cannot open %s", path); return -1; }
    if (fseek(f, 0, SEEK_END) != 0) { fclose(f); set_error("asset_read: seek failed"); return -1; }
    long sz = ftell(f);
    if (sz < 0 || sz > 8 * 1024 * 1024) { fclose(f); set_error("asset_read: file too large (max 8MiB)"); return -1; }
    rewind(f);
    unsigned char *buf = malloc((size_t)(sz ? sz : 1));
    if (!buf) { fclose(f); set_error("asset_read: out of memory"); return -1; }
    if (sz && fread(buf, 1, (size_t)sz, f) != (size_t)sz) { free(buf); fclose(f); set_error("asset_read: read failed"); return -1; }
    fclose(f);
    *out = buf;
    *out_len = (int)sz;
    return 0;
}
void rm_host_asset_free(void *p) { free(p); }

// P4.3 game resources (Forge forge_fs_* app:/ read parity): read files from the game's RomFS through romfs_host_path
// (which already resolves the mods' romfs overlays). Read-only; paths are relative (app:/ or rom:/ prefix accepted).
static const char *romfs_rel(const char *path) {
    if (!path || !*path || strlen(path) > 240 || strstr(path, "..") || strchr(path, '\\') || strchr(path, ':')) {
        // allow exactly one leading app:/ or rom:/ or romfs:/ prefix
        static __thread char rel[240];
        if (path) {
            const char *p = path;
            if (!strncmp(p, "app:/", 5)) p += 5;
            else if (!strncmp(p, "rom:/", 5)) p += 5;
            else if (!strncmp(p, "romfs:/", 7)) p += 7;
            else return NULL;
            if (!*p || strlen(p) > 200 || strstr(p, "..") || strchr(p, '\\') || strchr(p, ':')) return NULL;
            snprintf(rel, sizeof rel, "%s", p);
            return rel;
        }
        return NULL;
    }
    return path;
}
// P4.3 save-data read (Forge forge_fs_* savedata read-only starter): files under g_save_dir (host folder), read-only.
static int save_rel_ok(const char *path) {
    if (!path || !*path || strlen(path) > 220) return 0;
    if (path[0] == '/' || strchr(path, '\\') || strchr(path, ':') || strstr(path, "..")) return 0;
    return 1;
}
int rm_host_save_exists(const char *rel) {
    if (!save_rel_ok(rel) || !g_save_dir || !*g_save_dir) return 0;
    char full[PATH_MAX];
    snprintf(full, sizeof full, "%s/%s", g_save_dir, rel);
    struct stat st;
    return stat(full, &st) == 0 && S_ISREG(st.st_mode);
}
int rm_host_save_read(const char *rel, void **out, int *out_len, int max) {
    if (!out || !out_len) { set_error("save_read: invalid output"); return -1; }
    if (!save_rel_ok(rel) || !g_save_dir || !*g_save_dir) { set_error("save_read: invalid path or save folder"); return -1; }
    if (max <= 0) max = 8 * 1024 * 1024;
    if (max > 64 * 1024 * 1024) max = 64 * 1024 * 1024;
    char full[PATH_MAX];
    snprintf(full, sizeof full, "%s/%s", g_save_dir, rel);
    FILE *f = fopen(full, "rb");
    if (!f) { set_error("save_read: cannot open %s", rel); return -1; }
    if (fseek(f, 0, SEEK_END) != 0) { fclose(f); set_error("save_read: seek failed"); return -1; }
    long sz = ftell(f);
    if (sz < 0 || sz > max) { fclose(f); set_error("save_read: file too large (%ld > %d bytes)", sz, max); return -1; }
    rewind(f);
    unsigned char *buf = malloc((size_t)(sz ? sz : 1));
    if (!buf) { fclose(f); set_error("save_read: out of memory"); return -1; }
    if (sz && fread(buf, 1, (size_t)sz, f) != (size_t)sz) { free(buf); fclose(f); set_error("save_read: read failed"); return -1; }
    fclose(f);
    *out = buf;
    *out_len = (int)sz;
    return 0;
}

// ---- P4.3 save write / mod-private data store (atomic temp+rename; Lua first) ---------------------------------
static int write_file_atomic(const char *full, const void *data, int len) {
    char tmp[PATH_MAX + 32];
    snprintf(tmp, sizeof tmp, "%s.mhgu-rmtmp", full);
    FILE *f = fopen(tmp, "wb");
    if (!f) { set_error("write: cannot create temporary file"); return -1; }
    if (len > 0 && fwrite(data, 1, (size_t)len, f) != (size_t)len) { fclose(f); remove(tmp); set_error("write: short write"); return -1; }
    if (fclose(f) != 0) { remove(tmp); set_error("write: close failed"); return -1; }
    if (rm_replace_file(tmp, full) != 0) { remove(tmp); set_error("write: rename failed"); return -1; }
    return 0;
}
int rm_host_save_write(const char *rel, const void *data, int len) {
    if (!save_rel_ok(rel) || !g_save_dir || !*g_save_dir) { set_error("save_write: invalid path or save folder"); return -1; }
    if (len < 0 || len > 16 * 1024 * 1024) { set_error("save_write: data 0..16MiB"); return -1; }
    char full[PATH_MAX];
    snprintf(full, sizeof full, "%s/%s", g_save_dir, rel);
    return write_file_atomic(full, data, len);
}
int rm_host_save_delete(const char *rel) {
    if (!save_rel_ok(rel) || !g_save_dir || !*g_save_dir) { set_error("save_delete: invalid path or save folder"); return -1; }
    char full[PATH_MAX];
    snprintf(full, sizeof full, "%s/%s", g_save_dir, rel);
    if (remove(full) != 0) { set_error("save_delete: cannot remove %s", rel); return -1; }
    return 0;
}
// ---- P4 save transaction (Forge forge_fs_mountSaveData/openFile/commit semantics on the host save folder) ----------
// begin (mount) -> writes/deletes staged in *.mhgu-rm-tmp -> commit applies all with backup+manifest, rollback on
// failure, crash recovery (recover) from the manifest; discard drops staged changes. Direct save_write stays available.
#define RM_TX_MAX 16
static struct { int active; struct { char rel[220]; int created, deleted, had_orig; } p[RM_TX_MAX]; int n; } g_rm_tx;
static int tx_copy_file(const char *from, const char *to) {
    FILE *fi = fopen(from, "rb"); if (!fi) return -1;
    FILE *fo = fopen(to, "wb"); if (!fo) { fclose(fi); return -1; }
    char buf[8192]; size_t n; int ok = 0;
    while ((n = fread(buf, 1, sizeof buf, fi)) > 0) if (fwrite(buf, 1, n, fo) != n) { ok = -1; break; }
    fclose(fi); if (fclose(fo) != 0) ok = -1;
    return ok;
}
static int tx_path(const char *rel, const char *suffix, char *out, size_t n) {
    snprintf(out, n, "%s/%s%s", g_save_dir ? g_save_dir : "", rel, suffix ? suffix : "");
    return 0;
}
static int tx_journal_path(char *out, size_t n) { snprintf(out, n, "%s/.mhgu-rm-journal", g_save_dir ? g_save_dir : ""); return 0; }
// Roll back a commit that stopped part way (manifest + backups + new files).
int rm_host_save_tx_recover(void) {
    if (!g_save_dir || !*g_save_dir) { set_error("save_tx_recover: no save folder"); return -1; }
    char jp[PATH_MAX]; tx_journal_path(jp, sizeof jp);
    FILE *f = fopen(jp, "rb");
    if (!f) return 0;  // nothing to recover
    char line[300]; int actions[RM_TX_MAX], n = 0; char rels[RM_TX_MAX][220];
    while (fgets(line, sizeof line, f) && n < RM_TX_MAX) {
        char *e = line + strlen(line); while (e > line && (e[-1] == '\n' || e[-1] == '\r')) *--e = 0;
        if (line[0] != 'W' && line[0] != 'D') continue;
        char *r = line + 1; while (*r == ' ' || *r == '\t') r++;
        if (!*r || strlen(r) >= 220) continue;
        actions[n] = line[0]; snprintf(rels[n], sizeof rels[n], "%s", r); n++;
    }
    fclose(f);
    for (int i = 0; i < n; i++) {
        char base[PATH_MAX], bak[PATH_MAX], com[PATH_MAX], tmp[PATH_MAX];
        tx_path(rels[i], "", base, sizeof base); tx_path(rels[i], ".mhgu-rm-bak", bak, sizeof bak);
        tx_path(rels[i], ".mhgu-rm-commit", com, sizeof com); tx_path(rels[i], ".mhgu-rm-tmp", tmp, sizeof tmp);
        if (tx_copy_file(bak, base) == 0) unlink(bak);
        else if (actions[i] == 'W') unlink(base);  // a newly created file (no backup): remove the partial one
        unlink(com); unlink(tmp);
    }
    unlink(jp);
    return 0;
}
int rm_host_save_tx_status(void) { return g_rm_tx.active ? g_rm_tx.n : -1; }
int rm_host_save_tx_begin(void) {
    if (!g_save_dir || !*g_save_dir) { set_error("save_tx_begin: no save folder"); return -1; }
    if (g_rm_tx.active) { set_error("save_tx_begin: a transaction is already mounted"); return -1; }
    rm_host_save_tx_recover();
    memset(&g_rm_tx, 0, sizeof g_rm_tx);
    g_rm_tx.active = 1;
    return 0;
}
static int tx_find(const char *rel) {
    for (int i = 0; i < g_rm_tx.n; i++) if (!strcmp(g_rm_tx.p[i].rel, rel)) return i;
    return -1;
}
int rm_host_save_tx_write(const char *rel, const void *data, int len) {
    if (!g_rm_tx.active) { set_error("save_tx_write: no mounted transaction (save_tx_begin first)"); return -1; }
    if (!save_rel_ok(rel)) { set_error("save_tx_write: invalid path"); return -1; }
    if (len < 0 || len > 16 * 1024 * 1024) { set_error("save_tx_write: data 0..16MiB"); return -1; }
    int idx = tx_find(rel);
    if (idx < 0) {
        if (g_rm_tx.n >= RM_TX_MAX) { set_error("save_tx_write: too many changes before commit (%d)", RM_TX_MAX); return -1; }
        idx = g_rm_tx.n++;
        memset(&g_rm_tx.p[idx], 0, sizeof g_rm_tx.p[idx]);
        snprintf(g_rm_tx.p[idx].rel, sizeof g_rm_tx.p[idx].rel, "%s", rel);
    }
    char full[PATH_MAX], tmp[PATH_MAX];
    tx_path(rel, "", full, sizeof full); tx_path(rel, ".mhgu-rm-tmp", tmp, sizeof tmp);
    FILE *f = fopen(tmp, "wb");
    if (!f) { set_error("save_tx_write: cannot create staged file for %s", rel); return -1; }
    if (len > 0 && fwrite(data, 1, (size_t)len, f) != (size_t)len) { fclose(f); remove(tmp); set_error("save_tx_write: short write"); return -1; }
    if (fclose(f) != 0) { remove(tmp); set_error("save_tx_write: close failed"); return -1; }
    g_rm_tx.p[idx].created = 1; g_rm_tx.p[idx].deleted = 0;
    return 0;
}
int rm_host_save_tx_delete(const char *rel) {
    if (!g_rm_tx.active) { set_error("save_tx_delete: no mounted transaction"); return -1; }
    if (!save_rel_ok(rel)) { set_error("save_tx_delete: invalid path"); return -1; }
    int idx = tx_find(rel);
    if (idx < 0) {
        if (g_rm_tx.n >= RM_TX_MAX) { set_error("save_tx_delete: too many changes before commit"); return -1; }
        idx = g_rm_tx.n++;
        memset(&g_rm_tx.p[idx], 0, sizeof g_rm_tx.p[idx]);
        snprintf(g_rm_tx.p[idx].rel, sizeof g_rm_tx.p[idx].rel, "%s", rel);
    }
    char tmp[PATH_MAX]; tx_path(rel, ".mhgu-rm-tmp", tmp, sizeof tmp);
    unlink(tmp);
    g_rm_tx.p[idx].created = 0; g_rm_tx.p[idx].deleted = 1;
    return 0;
}
int rm_host_save_tx_discard(void) {
    if (!g_rm_tx.active) { set_error("save_tx_discard: no mounted transaction"); return -1; }
    for (int i = 0; i < g_rm_tx.n; i++) {
        char tmp[PATH_MAX]; tx_path(g_rm_tx.p[i].rel, ".mhgu-rm-tmp", tmp, sizeof tmp); unlink(tmp);
    }
    g_rm_tx.active = 0; g_rm_tx.n = 0;
    return 0;
}
int rm_host_save_tx_commit(void) {
    if (!g_rm_tx.active) { set_error("save_tx_commit: no mounted transaction"); return -1; }
    char jp[PATH_MAX]; tx_journal_path(jp, sizeof jp);
    if (g_rm_tx.n == 0) { unlink(jp); g_rm_tx.active = 0; return 0; }
    // manifest (W = written/created, D = deleted); a crash before this point leaves only tmp files (discarded later)
    FILE *j = fopen(jp, "wb");
    if (!j) { set_error("save_tx_commit: cannot write journal"); return -1; }
    for (int i = 0; i < g_rm_tx.n; i++) fprintf(j, "%c %s\n", g_rm_tx.p[i].created ? 'W' : 'D', g_rm_tx.p[i].rel);
    fclose(j);
    // phase 1: back up every existing original
    for (int i = 0; i < g_rm_tx.n; i++) {
        char base[PATH_MAX], bak[PATH_MAX];
        tx_path(g_rm_tx.p[i].rel, "", base, sizeof base); tx_path(g_rm_tx.p[i].rel, ".mhgu-rm-bak", bak, sizeof bak);
        struct stat st;
        if (stat(base, &st) == 0 && S_ISREG(st.st_mode)) {
            if (tx_copy_file(base, bak) != 0) {
                for (int k = 0; k <= i; k++) { char b2[PATH_MAX]; tx_path(g_rm_tx.p[k].rel, ".mhgu-rm-bak", b2, sizeof b2); if (stat(b2, &st) == 0) unlink(b2); }
                unlink(jp);
                set_error("save_tx_commit: backup of %s failed; nothing changed", g_rm_tx.p[i].rel);
                return -1;
            }
            g_rm_tx.p[i].had_orig = 1;
        }
    }
    // phase 2: apply; a failure rolls everything back from the backups
    int ok = 0;
    for (int i = 0; i < g_rm_tx.n; i++) {
        char base[PATH_MAX], tmp[PATH_MAX], bak[PATH_MAX];
        tx_path(g_rm_tx.p[i].rel, "", base, sizeof base); tx_path(g_rm_tx.p[i].rel, ".mhgu-rm-tmp", tmp, sizeof tmp);
        tx_path(g_rm_tx.p[i].rel, ".mhgu-rm-bak", bak, sizeof bak);
        if (g_rm_tx.p[i].created) {
            if (rm_replace_file(tmp, base) != 0) { ok = -1; break; }
        } else if (g_rm_tx.p[i].deleted) {
            if (unlink(base) != 0 && errno != ENOENT) { ok = -1; break; }
        }
        (void)bak;
    }
    if (ok != 0) {
        for (int i = 0; i < g_rm_tx.n; i++) {
            char base[PATH_MAX], bak[PATH_MAX], tmp[PATH_MAX];
            tx_path(g_rm_tx.p[i].rel, "", base, sizeof base); tx_path(g_rm_tx.p[i].rel, ".mhgu-rm-bak", bak, sizeof bak);
            tx_path(g_rm_tx.p[i].rel, ".mhgu-rm-tmp", tmp, sizeof tmp);
            struct stat st;
            if (g_rm_tx.p[i].had_orig && stat(bak, &st) == 0) { tx_copy_file(bak, base); unlink(bak); }
            else if (g_rm_tx.p[i].created && !g_rm_tx.p[i].had_orig) unlink(base);
            unlink(tmp);
        }
        unlink(jp);
        g_rm_tx.active = 0; g_rm_tx.n = 0;
        set_error("save_tx_commit: apply failed; rolled back");
        return -1;
    }
    for (int i = 0; i < g_rm_tx.n; i++) { char bak[PATH_MAX]; tx_path(g_rm_tx.p[i].rel, ".mhgu-rm-bak", bak, sizeof bak); unlink(bak); }
    unlink(jp);
    g_rm_tx.active = 0; g_rm_tx.n = 0;
    return 0;
}

static int data_rel_ok(const char *rel) { return save_rel_ok(rel); }
static int data_full(RmMod *mod, const char *rel, char *full, size_t n) {
    if (!mod || !data_rel_ok(rel)) { set_error("data: invalid name (relative, no ..)"); return -1; }
    char dir[PATH_MAX];
    snprintf(dir, sizeof dir, "%s/data", mod->dir);
    mkdir(dir, 0755);
    snprintf(full, n, "%s/%s", dir, rel);
    // create intermediate folders ("state/state.txt" -> data/state) so nested names work
    char *slash = full + strlen(dir) + 1;
    for (; (slash = strchr(slash, '/')) != NULL; slash++) {
        *slash = 0;
        mkdir(full, 0755);
        *slash = '/';
    }
    return 0;
}
int rm_host_data_exists(RmMod *mod, const char *rel) {
    char full[PATH_MAX];
    if (data_full(mod, rel, full, sizeof full) != 0) return 0;
    struct stat st;
    return stat(full, &st) == 0 && S_ISREG(st.st_mode);
}
int rm_host_data_read(RmMod *mod, const char *rel, void **out, int *out_len, int max) {
    if (!out || !out_len) { set_error("data_read: invalid output"); return -1; }
    char full[PATH_MAX];
    if (data_full(mod, rel, full, sizeof full) != 0) return -1;
    if (max <= 0) max = 8 * 1024 * 1024;
    if (max > 64 * 1024 * 1024) max = 64 * 1024 * 1024;
    FILE *f = fopen(full, "rb");
    if (!f) { set_error("data_read: cannot open %s", rel); return -1; }
    if (fseek(f, 0, SEEK_END) != 0) { fclose(f); set_error("data_read: seek failed"); return -1; }
    long sz = ftell(f);
    if (sz < 0 || sz > max) { fclose(f); set_error("data_read: file too large"); return -1; }
    rewind(f);
    unsigned char *buf = malloc((size_t)(sz ? sz : 1));
    if (!buf) { fclose(f); set_error("data_read: out of memory"); return -1; }
    if (sz && fread(buf, 1, (size_t)sz, f) != (size_t)sz) { free(buf); fclose(f); set_error("data_read: read failed"); return -1; }
    fclose(f);
    *out = buf; *out_len = (int)sz;
    return 0;
}
int rm_host_data_write(RmMod *mod, const char *rel, const void *data, int len) {
    if (len < 0 || len > 8 * 1024 * 1024) { set_error("data_write: data 0..8MiB"); return -1; }
    char full[PATH_MAX];
    if (data_full(mod, rel, full, sizeof full) != 0) return -1;
    return write_file_atomic(full, data, len);
}
int rm_host_data_delete(RmMod *mod, const char *rel) {
    char full[PATH_MAX];
    if (data_full(mod, rel, full, sizeof full) != 0) return -1;
    if (remove(full) != 0) { set_error("data_delete: cannot remove %s", rel); return -1; }
    return 0;
}

// P5: host-mediated shared state (opt-in): runtime_mods/shared/<key> files, atomic replace, key/value limits.
// Designed for a versioned read-only snapshot from a producer (e.g. a Forge adapter writing the same files).
static int shared_key_ok(const char *key) {
    if (!key || !*key || strlen(key) > 64) return 0;
    for (const char *p = key; *p; p++)
        if (!((*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z') || (*p >= '0' && *p <= '9') || *p == '_' || *p == '-' || *p == '.')) return 0;
    return 1;
}
static int shared_path(const char *key, char *out, size_t n) {
    char dir[PATH_MAX];
    snprintf(dir, sizeof dir, "%s/shared", H->dir);
    mkdir(dir, 0755);
    snprintf(out, n, "%s/%s", dir, key);
    return 0;
}
int rm_host_shared_set(RmMod *mod, const char *key, const void *data, int len) {
    (void)mod;
    if (!shared_key_ok(key)) { set_error("shared_set: key must be 1..64 chars [A-Za-z0-9_.-]"); return -1; }
    if (len < 0 || len > 64 * 1024) { set_error("shared_set: value 0..64KiB"); return -1; }
    char full[PATH_MAX], tmp[PATH_MAX + 16];
    shared_path(key, full, sizeof full);
    snprintf(tmp, sizeof tmp, "%s.tmp", full);
    FILE *f = fopen(tmp, "wb");
    if (!f) { set_error("shared_set: cannot write %s", key); return -1; }
    if (len > 0 && fwrite(data, 1, (size_t)len, f) != (size_t)len) { fclose(f); remove(tmp); set_error("shared_set: short write"); return -1; }
    if (fclose(f) != 0) { remove(tmp); set_error("shared_set: close failed"); return -1; }
    if (rm_replace_file(tmp, full) != 0) { remove(tmp); set_error("shared_set: replace failed"); return -1; }
    return 0;
}
int rm_host_shared_exists(RmMod *mod, const char *key) {
    (void)mod;
    if (!shared_key_ok(key)) return 0;
    char full[PATH_MAX]; shared_path(key, full, sizeof full);
    struct stat st;
    return stat(full, &st) == 0 && S_ISREG(st.st_mode);
}
int rm_host_shared_get(RmMod *mod, const char *key, void **out, int *out_len) {
    (void)mod;
    if (!out || !out_len) { set_error("shared_get: invalid output"); return -1; }
    if (!shared_key_ok(key)) { set_error("shared_get: invalid key"); return -1; }
    char full[PATH_MAX]; shared_path(key, full, sizeof full);
    FILE *f = fopen(full, "rb");
    if (!f) { set_error("shared_get: %s not found", key); return -1; }
    if (fseek(f, 0, SEEK_END) != 0) { fclose(f); set_error("shared_get: seek failed"); return -1; }
    long sz = ftell(f);
    if (sz < 0 || sz > 64 * 1024) { fclose(f); set_error("shared_get: too large"); return -1; }
    rewind(f);
    unsigned char *buf = malloc((size_t)(sz ? sz : 1));
    if (!buf) { fclose(f); set_error("shared_get: out of memory"); return -1; }
    if (sz && fread(buf, 1, (size_t)sz, f) != (size_t)sz) { free(buf); fclose(f); set_error("shared_get: read failed"); return -1; }
    fclose(f);
    *out = buf; *out_len = (int)sz;
    return 0;
}
int rm_host_shared_delete(RmMod *mod, const char *key) {
    (void)mod;
    if (!shared_key_ok(key)) { set_error("shared_delete: invalid key"); return -1; }
    char full[PATH_MAX]; shared_path(key, full, sizeof full);
    if (remove(full) != 0) { set_error("shared_delete: %s not found", key); return -1; }
    return 0;
}
static int shared_cmp(const void *a, const void *b) { return strcmp((const char *)a, (const char *)b); }
static __thread char shared_names[256][72];
static __thread int shared_n = -1;
const char *rm_host_shared_list_at(RmMod *mod, int index) {
    (void)mod;
    char (*names)[72] = shared_names;
    int *np = &shared_n;
    if (*np < 0) {
        int n = 0;
        char dir[PATH_MAX]; snprintf(dir, sizeof dir, "%s/shared", H->dir);
        DIR *d = opendir(dir);
        if (d) {
            struct dirent *e;
            while ((e = readdir(d)) && n < 256) {
                if (e->d_name[0] == '.' || !shared_key_ok(e->d_name) || strlen(e->d_name) > 64) continue;
                char full[PATH_MAX]; snprintf(full, sizeof full, "%s/%s", dir, e->d_name);
                struct stat st;
                if (stat(full, &st) == 0 && S_ISREG(st.st_mode)) snprintf(names[n++], sizeof names[0], "%s", e->d_name);
            }
            closedir(d);
            qsort(names, (size_t)n, sizeof names[0], shared_cmp);
        }
        *np = n;
    }
    return index >= 0 && index < *np ? names[index] : NULL;
}
int rm_host_shared_list_count(RmMod *mod) {
    shared_n = -1;
    rm_host_shared_list_at(mod, 0);
    return shared_n;
}

RM_NATIVE_EXPORT int rm_native_shared_key_v1(const RmHostApi *api, int index, char *out, uint32_t cap) {
    RmMod *m = g_native_running;
    if (!m || !api || m->native_api != api) return -1;
    if (index == -1) return rm_host_shared_list_count(m);
    const char *key = rm_host_shared_list_at(m, index);
    if (!key || !out || strlen(key) >= cap) return -1;
    return snprintf(out, cap, "%s", key);
}

int rm_host_romfs_list_count(const char *dir) { return romfs_list_count(dir); }
int rm_host_romfs_list_at(const char *dir, int index, char *out, int outsz) { return romfs_list_at(dir, index, out, outsz); }

// P4: recursive file listing under a host folder (mod assets / mod data store), relative paths, sorted, max 256.
#define RM_LIST_MAX 256
static int list_walk(const char *base, const char *rel, const char *want_prefix, char out[][256], int n, int max) {
    char dirp[PATH_MAX];
    if (*rel) snprintf(dirp, sizeof dirp, "%s/%s", base, rel);
    else snprintf(dirp, sizeof dirp, "%s", base);
    DIR *d = opendir(dirp);
    if (!d) return n;
    struct dirent *e;
    while ((e = readdir(d)) && n < max) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
        char child[300];
        if (*rel) snprintf(child, sizeof child, "%s/%s", rel, e->d_name);
        else snprintf(child, sizeof child, "%s", e->d_name);
        char full[PATH_MAX];
        snprintf(full, sizeof full, "%s/%s", base, child);
        struct stat st;
        if (stat(full, &st) != 0) continue;
        if (S_ISDIR(st.st_mode)) n = list_walk(base, child, want_prefix, out, n, max);
        else if (S_ISREG(st.st_mode)) {
            if (!*want_prefix || !strncmp(child, want_prefix, strlen(want_prefix))) {
                snprintf(out[n], 256, "%s", child);
                n++;
            }
        }
    }
    closedir(d);
    return n;
}
static int list_cmp(const void *a, const void *b) { return strcmp((const char *)a, (const char *)b); }
// Scans into caller-provided storage (caller frees; no static allocation kept until exit: clean valgrind at shutdown).
static int list_scan(const char *base, const char *dir, char out[][256]) {
    char pref[256] = "";
    if (dir) {
        const char *p = dir;
        while (*p == '/') p++;
        snprintf(pref, sizeof pref, "%s", p);
        if (*pref && pref[strlen(pref) - 1] != '/') snprintf(pref + strlen(pref), sizeof pref - strlen(pref), "/");
        if (strstr(pref, "..") || strchr(pref, '\\')) return 0;
    }
    int n = list_walk(base, "", pref, out, 0, RM_LIST_MAX);
    qsort(out, (size_t)n, 256, list_cmp);
    return n;
}
static char (*list_alloc(void))[256] { return malloc((size_t)RM_LIST_MAX * 256); }
int rm_host_asset_list_count(RmMod *mod, const char *dir) {
    if (!mod) return 0;
    char (*l)[256] = list_alloc();
    if (!l) return 0;
    int n = list_scan(mod->dir, dir, l);
    free(l);
    return n;
}
int rm_host_asset_list_at(RmMod *mod, const char *dir, int index, char *out, int outsz) {
    if (!mod || !out || outsz < 2 || index < 0) return 0;
    char (*l)[256] = list_alloc();
    if (!l) return 0;
    int n = list_scan(mod->dir, dir, l);
    int rc = 0;
    if (index < n) { snprintf(out, (size_t)outsz, "%s", l[index]); rc = 1; }
    free(l);
    return rc;
}
int rm_host_data_list_count(RmMod *mod, const char *dir) {
    if (!mod) return 0;
    char base[PATH_MAX];
    snprintf(base, sizeof base, "%s/data", mod->dir);
    char (*l)[256] = list_alloc();
    if (!l) return 0;
    int n = list_scan(base, dir, l);
    free(l);
    return n;
}
int rm_host_data_list_at(RmMod *mod, const char *dir, int index, char *out, int outsz) {
    if (!mod || !out || outsz < 2 || index < 0) return 0;
    char base[PATH_MAX];
    snprintf(base, sizeof base, "%s/data", mod->dir);
    char (*l)[256] = list_alloc();
    if (!l) return 0;
    int n = list_scan(base, dir, l);
    int rc = 0;
    if (index < n) { snprintf(out, (size_t)outsz, "%s", l[index]); rc = 1; }
    free(l);
    return rc;
}

int rm_host_romfs_exists(const char *path) {
    const char *rel = romfs_rel(path);
    if (!rel) return 0;
    return romfs_host_path(rel) != NULL;
}
int rm_host_romfs_read(const char *path, void **out, int *out_len, int max) {
    if (!out || !out_len) { set_error("romfs_read: invalid output"); return -1; }
    const char *rel = romfs_rel(path);
    if (!rel) { set_error("romfs_read: invalid path (relative, or app:/..., no .. / backslash)"); return -1; }
    const char *hp = romfs_host_path(rel);
    if (!hp) { set_error("romfs_read: %s not found in the game's RomFS (or mods' overlays)", path); return -1; }
    if (max <= 0) max = 8 * 1024 * 1024;
    if (max > 64 * 1024 * 1024) max = 64 * 1024 * 1024;
    FILE *f = fopen(hp, "rb");
    if (!f) { set_error("romfs_read: cannot open %s", path); return -1; }
    if (fseek(f, 0, SEEK_END) != 0) { fclose(f); set_error("romfs_read: seek failed"); return -1; }
    long sz = ftell(f);
    if (sz < 0 || sz > max) { fclose(f); set_error("romfs_read: file too large (%ld > %d bytes)", sz, max); return -1; }
    rewind(f);
    unsigned char *buf = malloc((size_t)(sz ? sz : 1));
    if (!buf) { fclose(f); set_error("romfs_read: out of memory"); return -1; }
    if (sz && fread(buf, 1, (size_t)sz, f) != (size_t)sz) { free(buf); fclose(f); set_error("romfs_read: read failed"); return -1; }
    fclose(f);
    *out = buf;
    *out_len = (int)sz;
    return 0;
}
int rm_host_ui_texture_raw(const void *rgba, int w, int h) {
    if (!rgba || w < 1 || h < 1 || w > 2048 || h > 2048 || (long long)w * h > 4ll * 1024 * 1024) {
        set_error("ui_texture_raw: RGBA8 size 1..2048 (max 4M pixels) required"); return 0;
    }
    int t = rm_ui_texture_create_raw(rgba, w, h);
    if (!t) set_error("ui_texture_raw: no texture slot or overlay unavailable");
    return t;
}
int rm_host_ui_texture_file(RmMod *mod, const char *path) {
    void *raw = NULL; int len = 0, w = 0, h = 0;
    if (rm_host_asset_read(mod, path, &raw, &len) != 0) return 0;
    unsigned char *rgba = rm_image_decode_rgba((const unsigned char *)raw, len, &w, &h);
    free(raw);
    if (!rgba) { set_error("ui_texture_file: cannot decode image %s (PNG/JPEG/BMP/GIF/PSD/TGA/HDR)", path); return 0; }
    int t = rm_ui_texture_create_raw(rgba, w, h);
    free(rgba);
    if (!t) set_error("ui_texture_file: no texture slot or overlay unavailable");
    return t;
}
void rm_host_ui_texture_destroy(int handle) {
    if (handle > 0) rm_ui_texture_destroy(handle);
}

// ---- mod custom UI fonts: the per-mod handles exposed as rm.ui_font*, rm_native_ui_font_v1 and rm_ui_font* ------
static const RmUiFontOps *g_ui_font_ops;
static RmMod *g_ui_font_owner[RM_UI_FONT_MAX + 1];
void rm_ui_font_bind(const RmUiFontOps *ops) {
    g_ui_font_ops = ops;
    if (!ops) memset(g_ui_font_owner, 0, sizeof g_ui_font_owner);
}
static int mod_font_claim(RmMod *m, int handle, const char *what) {
    if (handle <= 0 || handle > RM_UI_FONT_MAX) {
        set_error("%s: font was not loaded", what);
        return 0;
    }
    if (g_ui_font_owner[handle] && g_ui_font_owner[handle] != m) {
        set_error("%s: font handle %d belongs to another mod", what, handle);
        return 0;
    }
    g_ui_font_owner[handle] = m;
    return 1;
}
int rm_host_ui_font_load_mem(RmMod *m, const void *data, uint32_t len, float size_px) {
    if (!m || !data || len < 128) { set_error("ui_font: font data required"); return 0; }
    if (!g_ui_font_ops || !g_ui_font_ops->add) { set_error("ui_font: overlay or font support is unavailable"); return 0; }
    int h = g_ui_font_ops->add(data, len, size_px);
    if (h <= 0) {
        const char *e = g_ui_font_ops->last_error ? g_ui_font_ops->last_error() : NULL;
        set_error("ui_font: %s", e && *e ? e : "font not loaded");
        return 0;
    }
    if (!mod_font_claim(m, h, "ui_font")) return 0;
    return h;
}
int rm_host_ui_font_load_file(RmMod *m, const char *asset_path, float size_px) {
    if (!m || !asset_path || !*asset_path) { set_error("ui_font: asset path required"); return 0; }
    if (!asset_rel_ok(asset_path)) { set_error("ui_font: font path must be relative to the mod (no .., drive or backslash)"); return 0; }
    char full[PATH_MAX];
    snprintf(full, sizeof full, "%s/%s", m->dir, asset_path);
    FILE *f = fopen(full, "rb");
    if (!f) { set_error("ui_font: cannot open font asset %s", asset_path); return 0; }
    if (fseek(f, 0, SEEK_END) != 0) { fclose(f); set_error("ui_font: cannot seek font asset %s", asset_path); return 0; }
    long sz = ftell(f);
    if (sz < 128 || sz > (64L << 20)) { fclose(f); set_error("ui_font: font asset must be 128 B .. 64 MiB"); return 0; }
    rewind(f);
    unsigned char *raw = malloc((size_t)sz);
    int ok = raw && fread(raw, 1, (size_t)sz, f) == (size_t)sz;
    fclose(f);
    if (!ok) { free(raw); set_error("ui_font: cannot read font asset %s", asset_path); return 0; }
    int h = rm_host_ui_font_load_mem(m, raw, (uint32_t)sz, size_px);
    free(raw);
    return h;
}
int rm_host_ui_font_load_builtin(RmMod *m, const char *name, float size_px) {
    if (!m || !name || !*name) { set_error("ui_font: bundled font name required"); return 0; }
    if (!g_ui_font_ops || !g_ui_font_ops->add_builtin) { set_error("ui_font: overlay or font support is unavailable"); return 0; }
    int h = g_ui_font_ops->add_builtin(name, size_px);
    if (h <= 0) {
        const char *e = g_ui_font_ops->last_error ? g_ui_font_ops->last_error() : NULL;
        set_error("ui_font: %s", e && *e ? e : "bundled font not loaded");
        return 0;
    }
    if (!mod_font_claim(m, h, "ui_font")) return 0;
    return h;
}
int rm_host_ui_font_use(RmMod *m, int handle) {
    if (!m) return -1;
    if (handle == 0) { m->ui_font = 0; return 0; }
    if (handle < 1 || handle > RM_UI_FONT_MAX || !g_ui_font_owner[handle] || g_ui_font_owner[handle] != m) {
        set_error("ui_font_use: unknown font handle %d for this mod", handle);
        return -1;
    }
    m->ui_font = handle;
    return 0;
}
void rm_host_ui_space(float h) { if (g_ui_draw.space) g_ui_draw.space(h); }
void rm_host_ui_rect(float x, float y, float w, float h, uint32_t color) { if (g_ui_draw.rect) g_ui_draw.rect(x, y, w, h, color); }
void rm_host_ui_line(float x1, float y1, float x2, float y2, float th, uint32_t color) { if (g_ui_draw.line) g_ui_draw.line(x1, y1, x2, y2, th, color); }
void rm_host_ui_text_at(float x, float y, const char *text, uint32_t color) { if (g_ui_draw.text_at) g_ui_draw.text_at(x, y, text ? text : "", color); }
void rm_host_ui_image(int handle, float w, float h) { if (g_ui_draw.image) g_ui_draw.image(handle, w, h); }
void rm_host_ui_image_at(int handle, float x, float y, float w, float h) { if (g_ui_draw.image_at) g_ui_draw.image_at(handle, x, y, w, h); }
void rm_host_ui_progress(float x, float y, float w, float h, float frac, uint32_t fg, uint32_t bg) {
    if (g_ui_draw.progress) g_ui_draw.progress(x, y, w, h, frac, fg, bg);
}
float rm_host_ui_content_w(void) { return g_ui_draw.content_w ? g_ui_draw.content_w() : 0.0f; }
float rm_host_ui_content_h(void) { return g_ui_draw.content_h ? g_ui_draw.content_h() : 0.0f; }
int rm_host_ui_panel_add_ex(RmMod *mod, const char *title, int fn_ref, int is_native, void *nfn, void *nuser, int is_wasm,
                            void *wfn, int input, int has_pos, float px, float py, int has_size, float pw, float ph, int *out_handle) {
    if (!mod || !title || !*title || strlen(title) > 95) { set_error("ui_panel: title 1..95 bytes required"); return -1; }
    if (!fn_ref && !(is_native && nfn) && !(is_wasm && wfn)) { set_error("ui_panel: draw callback required"); return -1; }
    int slot = H->npanels;
    RmUiPanel *p = vec_new((void ***)&H->panels, &H->npanels, &H->cap_panels, sizeof *p);
    if (!p) return -1;
    p->active = 1; p->mod = mod; snprintf(p->title, sizeof p->title, "%s", title);
    p->fn_ref = fn_ref; p->is_native = is_native; p->is_wasm = is_wasm; p->nfn = nfn; p->nuser = nuser; p->wfn = wfn;
    p->input = input ? 1 : 0; p->has_pos = has_pos ? 1 : 0; p->pos_x = px; p->pos_y = py;
    p->has_size = has_size ? 1 : 0; p->w = pw; p->h = ph;
    p->seq = ++H->next_seq;
    if (out_handle) *out_handle = slot + 1;
    return 0;
}
int rm_host_ui_panel_add(RmMod *mod, const char *title, int fn_ref, int is_native, void *nfn, void *nuser, int is_wasm, void *wfn, int *out_handle) {
    return rm_host_ui_panel_add_ex(mod, title, fn_ref, is_native, nfn, nuser, is_wasm, wfn, 1, 0, 0, 0, 0, 0, 0, out_handle);
}
// P4: full-page view (the equivalent of a mod's own F1 page): a modal-like window filling the overlay, title bar with
// close, input captured; drawn through the same rm_host_ui_panel_add_ex machinery with page=1.
int rm_host_ui_page_add(RmMod *mod, const char *title, int fn_ref, int is_native, void *nfn, void *nuser, int is_wasm, void *wfn, int *out_handle) {
    int h = 0;
    if (rm_host_ui_panel_add_ex(mod, title, fn_ref, is_native, nfn, nuser, is_wasm, wfn, 1, 1, 0, 0, 1, 1280, 720, &h) != 0) return -1;
    if (h >= 1 && h <= H->npanels) H->panels[h - 1]->page = 1;
    if (out_handle) *out_handle = h;
    return 0;
}
// Overlay indices enumerate visible panels. Only mod-facing handles index
// the backing array directly, which may contain closed or disabled panels.
static RmUiPanel *ui_panel_at(int index);
int runtime_mods_ui_panel_focus(uint64_t *seq) {
    int index = -1, visible = 0;
    *seq = 0;
    for (int i = 0; i < H->npanels; ++i) {
        RmUiPanel *p = H->panels[i];
        if (!p->active || !p->mod->active || p->mod->hooks_disabled) continue;
        if (p->focus_seq > *seq) { *seq = p->focus_seq; index = visible; }
        ++visible;
    }
    return index;
}
int runtime_mods_ui_panel_page(int index) {
    RmUiPanel *p = ui_panel_at(index);
    return p && p->page;
}
int rm_host_ui_panel_remove(RmMod *mod, int handle) {
    if (handle < 1 || handle > H->npanels) { set_error("invalid ui panel handle"); return -1; }
    RmUiPanel *p = H->panels[handle - 1];
    if (!p->active || p->mod != mod) { set_error("invalid ui panel handle"); return -1; }
    p->active = 0;
    return 0;
}
static void remove_mod_ui(RmMod *m) {
    for (int i = 0; i < H->npanels; i++) if (H->panels[i]->mod == m) H->panels[i]->active = 0;
}
int runtime_mods_ui_panel_input(int index) {
    RmUiPanel *p = ui_panel_at(index);
    return !p || p->input;
}
int runtime_mods_ui_input_any(void) {
    for (int i = 0; i < H->npanels; i++)
        if (H->panels[i]->active && H->panels[i]->input && !mod_skip(H->panels[i]->mod)) return 1;
    return 0;
}
int runtime_mods_ui_panel_pos(int index, float *x, float *y) {
    RmUiPanel *p = ui_panel_at(index);
    if (!p || !p->has_pos) return 0;
    if (x) *x = p->pos_x;
    if (y) *y = p->pos_y;
    return 1;
}
int runtime_mods_ui_panel_size(int index, float *w, float *h) {
    RmUiPanel *p = ui_panel_at(index);
    if (!p || !p->has_size) return 0;
    if (w) *w = p->w;
    if (h) *h = p->h;
    return 1;
}
int runtime_mods_ui_panel_count(void) {
    int n = 0;
    for (int i = 0; i < H->npanels; i++) if (H->panels[i]->active && H->panels[i]->mod->active && !H->panels[i]->mod->hooks_disabled) n++;
    return n;
}
static RmUiPanel *ui_panel_at(int index) {
    int n = 0;
    for (int i = 0; i < H->npanels; i++) {
        RmUiPanel *p = H->panels[i];
        if (!p->active || !p->mod->active || p->mod->hooks_disabled) continue;
        if (n == index) return p;
        n++;
    }
    return NULL;
}
const char *runtime_mods_ui_panel_title(int index) {
    RmUiPanel *p = ui_panel_at(index);
    return p ? p->title : NULL;
}
void runtime_mods_ui_panel_close(int index) {
    RmUiPanel *p = ui_panel_at(index);
    if (p) p->active = 0;
}
int runtime_mods_ui_panel_font(int index) {
    RmUiPanel *p = ui_panel_at(index);
    return p && p->mod ? p->mod->ui_font : 0;
}
int rm_host_wasm_hud_add(RmMod *mod, void *wfn) {
    int h;
    if (!mod || !wfn || rm_host_ui_panel_add_ex(mod, mod->id, 0, 0, NULL, NULL, 1, wfn,
                                                  0, 0, 0, 0, 0, 0, 0, &h)) return -1;
    H->panels[h - 1]->wasm_hud = 1;
    return h;
}

int runtime_mods_ui_draw_hud(int index, const RmHudFrame *frame) {
    RmUiPanel *p = ui_panel_at(index);
    if (!p || (!p->hud && !p->wasm_hud)) return 0;
    if (frame && frame->version == RM_HUD_VERSION && frame->size >= sizeof *frame) {
        if (p->wasm_hud) {
            char err[300] = "";
            RmCall *saved = t_lua_call;
            t_lua_call = NULL;
            int rc = rm_wasm_call_hud(p->mod, p->wfn, frame, err, sizeof err);
            t_lua_call = saved;
            if (rc) {
                set_error("[rm:%s] HUD error: %.200s", p->mod->id, err);
                LOG("[rm] %s\n", H->last_error);
                callback_error(p->mod);
            }
            return 1;
        }
        RmMod *prev = (RmMod *)g_native_running;
        bool controller = p->mod->controller_panel && H->panels[p->mod->controller_panel - 1] == p;
        if (controller && p->mod->controller_busy) return 1;
        if (controller) p->mod->controller_busy = true;
        g_native_running = p->mod->is_native ? p->mod : NULL;
        RmCall *saved = t_lua_call;
        t_lua_call = NULL;
        p->hud((const RmHostApi *)p->mod->native_api, p->nuser, frame);
        if (controller) p->mod->controller_busy = false;
        t_lua_call = saved;
        g_native_running = prev;
    }
    return 1;
}

int runtime_mods_ui_panel_draw(int index) {
    RmUiPanel *p = ui_panel_at(index);
    if (!p || p->hud || p->wasm_hud) return -1;
    RmMod *m = p->mod;
    char err[300] = "";
    int rc = 0;
    RmCall *saved_lua = t_lua_call;
    if (p->is_native) {
        t_lua_call = NULL;
        RmMod *prev_run = (RmMod *)g_native_running;
        g_native_running = m;
        ((RmActionFn)p->nfn)((const RmHostApi *)m->native_api, p->nuser);
        g_native_running = prev_run;
        t_lua_call = saved_lua;
    } else if (p->is_wasm) {
        t_lua_call = NULL;
        rc = rm_wasm_call_action(m, p->wfn, err, sizeof err);
        t_lua_call = saved_lua;
    } else {
        t_lua_call = NULL;
        rc = rm_lua_call_ui(m, p->fn_ref, err, sizeof err);
        t_lua_call = saved_lua;
    }
    if (rc != 0) {
        H->last_error[0] = 0;
        snprintf(H->last_error, sizeof H->last_error, "[rm:%s] ui panel '%s' error: %.200s", m->id, p->title, err);
        LOG("[rm] %s\n", H->last_error);
        callback_error(m);
    }
    return rc;
}

static int cmp_before(const void *pa, const void *pb) {
    const RmHook *a = *(const RmHook *const *)pa, *b = *(const RmHook *const *)pb;
    if (a->priority != b->priority) return a->priority > b->priority ? -1 : 1;
    return a->seq < b->seq ? -1 : (a->seq > b->seq ? 1 : 0);
}
static int cmp_after(const void *pa, const void *pb) {
    const RmHook *a = *(const RmHook *const *)pa, *b = *(const RmHook *const *)pb;
    if (a->priority != b->priority) return a->priority < b->priority ? -1 : 1;
    return a->seq > b->seq ? -1 : (a->seq < b->seq ? 1 : 0);
}

static int mod_skip(RmMod *m) { return !m || !m->active || m->hooks_disabled; }

static RmCall *active_call_by_id(long long call_id) {
    for (int i = t_call_depth - 1; i >= 0; i--)
        if (t_call_stack[i] && t_call_stack[i]->active && t_call_stack[i]->id == (uint64_t)call_id) return t_call_stack[i];
    return NULL;
}

int rm_host_current_phase(RmMod *mod) {
    RmCall *c = t_lua_call;
    if (!c || c->cur_mod != mod) return 0;
    return c->cur_phase;
}

static RmCall *lua_ctx_call(RmMod *mod, long long call_id) {
    if (!t_lua_call || !t_lua_call->active) return NULL;
    if (t_lua_call->cur_mod != mod) return NULL;
    if (t_lua_call->id != (uint64_t)call_id) return NULL;
    return t_lua_call;
}

// Entry stack argument index -> guest address (idx 4..4+RM_CALL_STACK_ARG_MAX-1); kernel_mapped checked per access.
// The caller stack words are live: BEFORE/AROUND/REPLACE writes are visible to the callee, AFTER sees what the
// callee/handlers left there (the callee owns its frame, incoming argument slots are normally left untouched).
static int call_stack_arg_addr(const RmCall *c, int idx, uint32_t *out) {
    if (!c || idx < 4 || (uint32_t)(idx - 4) >= RM_CALL_STACK_ARG_MAX) return 0;
    uint64_t a = (uint64_t)c->entry_sp + 4ull * (uint32_t)(idx - 4);
    if (a > 0xffffffffull || !kernel_mapped((uint32_t)a, 4)) return 0;
    if (out) *out = (uint32_t)a;
    return 1;
}
// Conflict slot for argument index: 0..7 legacy slots; 8..71 -> 12..75 (tracked in xtrack); -1 = untracked.
static int call_arg_slot(int idx) {
    if (idx < 0) return -1;
    if (idx < 8) return idx;
    if (idx < 8 + 64) return idx + 4;
    return -1;
}
static int call_arg_common(RmCall *c, RmMod *mod, int idx, uint32_t *out) {
    if (!c || !out) { set_error("invalid or inactive call handle"); return -1; }
    uint32_t v;
    if (idx >= 0 && idx < 4) {
        v = c->args[idx];
    } else {
        uint32_t a = 0;
        if (!call_stack_arg_addr(c, idx, &a)) {
            if (idx >= 4 && (uint32_t)(idx - 4) >= RM_CALL_STACK_ARG_MAX)
                set_error("argument index out of range (0..%u)", 4u + RM_CALL_STACK_ARG_MAX - 1u);
            else
                set_error("argument stack address is not mapped (index %d)", idx);
            return -1;
        }
        v = LD32(a);
    }
    *out = v;
    call_note_read(c, mod, call_arg_slot(idx));
    return 0;
}
static int call_set_arg_common(RmCall *c, RmMod *mod, int idx, uint32_t value) {
    if (!c) { set_error("invalid or inactive call handle"); return -1; }
    if (idx >= 0 && idx < 4) {
        c->args[idx] = value;
    } else {
        uint32_t a = 0;
        if (!call_stack_arg_addr(c, idx, &a)) {
            if (idx >= 4 && (uint32_t)(idx - 4) >= RM_CALL_STACK_ARG_MAX)
                set_error("argument index out of range (0..%u)", 4u + RM_CALL_STACK_ARG_MAX - 1u);
            else
                set_error("argument stack address is not mapped (index %d)", idx);
            return -1;
        }
        ST32(a, value);
    }
    call_note_write(c, mod, call_arg_slot(idx), value);
    return 0;
}
int rm_host_call_arg(RmMod *mod, long long call_id, int idx, uint32_t *out) {
    RmCall *c = lua_ctx_call(mod, call_id);
    if (!c) { set_error("invalid or inactive call handle"); return -1; }
    return call_arg_common(c, mod, idx, out);
}
int rm_host_call_set_arg(RmMod *mod, long long call_id, int idx, uint32_t value) {
    RmCall *c = lua_ctx_call(mod, call_id);
    if (!c) { set_error("invalid or inactive call handle"); return -1; }
    return call_set_arg_common(c, mod, idx, value);
}
// Result index 0..3: 0 is the legacy r0 slot (conflict slot 8); 1..3 are r1..r3 (slots 9..11).
static uint32_t *call_result_ptr(RmCall *c, int idx, int *slot) {
    if (!c || idx < 0 || idx > 3) return NULL;
    *slot = 8 + idx;
    return idx == 0 ? &c->result : &c->result_r[idx - 1];
}
int rm_host_call_result(RmMod *mod, long long call_id, uint32_t *out) {
    return rm_host_call_result_at(mod, call_id, 0, out);
}
int rm_host_call_set_result(RmMod *mod, long long call_id, uint32_t value) {
    return rm_host_call_set_result_at(mod, call_id, 0, value);
}
int rm_host_call_result_at(RmMod *mod, long long call_id, int idx, uint32_t *out) {
    RmCall *c = lua_ctx_call(mod, call_id);
    if (!c || !out) { set_error("invalid or inactive call handle"); return -1; }
    if (idx < 0 || idx > 3) { set_error("result index out of range (0..3)"); return -1; }
    int slot = 0;
    uint32_t *p = call_result_ptr(c, idx, &slot);
    if (!p) { set_error("result index out of range (0..3)"); return -1; }
    *out = *p;
    call_note_read(c, mod, slot);
    return 0;
}
int rm_host_call_set_result_at(RmMod *mod, long long call_id, int idx, uint32_t value) {
    RmCall *c = lua_ctx_call(mod, call_id);
    if (!c) { set_error("invalid or inactive call handle"); return -1; }
    if (idx < 0 || idx > 3) { set_error("result index out of range (0..3)"); return -1; }
    int slot = 0;
    uint32_t *p = call_result_ptr(c, idx, &slot);
    if (!p) { set_error("result index out of range (0..3)"); return -1; }
    *p = value;
    call_note_write(c, mod, slot, value);
    return 0;
}
// VFP/SIMD hook frame: raw 32-bit words 0..63 of the live CPU VFP file. Argument access is live until the terminal
// runs (BEFORE, AROUND before call_next, REPLACE); result access is allowed after the terminal or when a handler
// supplies the result itself (AFTER, AROUND after next / write before next, REPLACE write). Mirrors the phase rules
// of rm_native_call_f32/f64. Instruction hooks have no function call frame and are rejected.
static int call_vfp_common(RmCall *c, int want_result, int idx, int writing, uint32_t *word) {
    if (!c || !c->cpu) { set_error("invalid or inactive call handle"); return -1; }
    if (c->instruction_hook) { set_error("VFP call frame is not available for instruction hooks"); return -1; }
    if (idx < 0 || idx >= (int)RM_GUEST_RAW_VFP_WORDS) { set_error("VFP index out of range (0..63)"); return -1; }
    int around = c->cur_phase == RM_HOOK_AROUND;
    int next = around && c->nframes && c->frames[c->nframes - 1].next_called;
    int ok;
    if (!want_result)
        ok = !next && (around || c->cur_phase == RM_HOOK_BEFORE || c->cur_phase == RM_HOOK_REPLACE);
    else
        ok = c->cur_phase == RM_HOOK_AFTER || next || (writing && (around || c->cur_phase == RM_HOOK_REPLACE));
    if (!ok) {
        set_error(want_result ? "VFP result is not accessible in this hook phase" : "VFP argument is not live in this hook phase");
        return -1;
    }
    if (writing) c->cpu->v.s[idx] = *word;
    else *word = c->cpu->v.s[idx];
    return 0;
}
int rm_host_call_arg_vfp(RmMod *mod, long long call_id, int idx, uint32_t *out) {
    RmCall *c = lua_ctx_call(mod, call_id);
    if (!c || !out) { set_error("invalid or inactive call handle"); return -1; }
    return call_vfp_common(c, 0, idx, 0, out);
}
int rm_host_call_set_arg_vfp(RmMod *mod, long long call_id, int idx, uint32_t value) {
    RmCall *c = lua_ctx_call(mod, call_id);
    if (!c) { set_error("invalid or inactive call handle"); return -1; }
    return call_vfp_common(c, 0, idx, 1, &value);
}
int rm_host_call_result_vfp(RmMod *mod, long long call_id, int idx, uint32_t *out) {
    RmCall *c = lua_ctx_call(mod, call_id);
    if (!c || !out) { set_error("invalid or inactive call handle"); return -1; }
    return call_vfp_common(c, 1, idx, 0, out);
}
int rm_host_call_set_result_vfp(RmMod *mod, long long call_id, int idx, uint32_t value) {
    RmCall *c = lua_ctx_call(mod, call_id);
    if (!c) { set_error("invalid or inactive call handle"); return -1; }
    return call_vfp_common(c, 1, idx, 1, &value);
}

static void run_original_terminal(Cpu *c, uint32_t addr, RmCall *call) {
    H->originals_total++;
    if (fnhook_get(addr)) {
        c->pc = fnhook_get(addr);
        rt_dispatch(c);
    } else {
        fnhook_call_original(c, addr);
    }
    call->result = c->r[0];
    for (int i = 0; i < 3; i++) call->result_r[i] = c->r[i + 1];
    // The original is not a mod writer: AFTER handlers conflict only with each other (r0-r3 result slots 8..11).
    for (int i = 0; i < 4; i++) {
        call->track[8 + i].writer = NULL;
        call->track[8 + i].reader = NULL;
        call->track[8 + i].value = i == 0 ? call->result : call->result_r[i - 1];
    }
    call->terminal_done = 1;
}

static void invoke_around(RmCall *call, int idx);

static inline void count_hook(uint64_t *value) {
    __atomic_fetch_add(value, 1, __ATOMIC_RELAXED);
}

// Only the eligible suffix of the sorted AROUND chain and the selected
// REPLACE lose this call. AFTER still runs. Eligibility can change mid-chain.
static void missed_hook(RmHook *hk, RmHook *by) {
    if (!hk || !hk->stats || !hk->active || mod_skip(hk->mod)) return;
    __atomic_store_n(&hk->stats->last_blocker, by, __ATOMIC_RELAXED);
    count_hook(&hk->stats->missed);
}

static void run_terminal(RmCall *call) {
    Cpu *c = call->cpu;
    RmCall *saved_call = t_lua_call;
    RmMod *saved_mod = call->cur_mod;
    int saved_phase = call->cur_phase;
    t_lua_call = NULL;
    call->cur_mod = NULL;
    call->cur_phase = 0;
    for (int i = 0; i < 4; i++) c->r[i] = call->args[i];
    // Default r1-r3 result view while a REPLACE handler runs (current live CPU state after the args copy).
    for (int i = 1; i < 4; i++) call->result_r[i - 1] = c->r[i];
    rm_gameplay_sync_call(call->addr, call->args);
    RmHook *rep = call->replace;
    if (rep && rep->active && !mod_skip(rep->mod)) {
        if (rep->stats) count_hook(&rep->stats->calls);
        call->replace_run = 1;
        if (rep->is_wasm) {
            RmMod *pm = call->cur_mod;
            int pp = call->cur_phase;
            call->cur_mod = rep->mod;
            call->cur_phase = RM_HOOK_REPLACE;
            t_lua_call = NULL;
            char err[300] = "";
            int rc = rm_wasm_call_hook(rep->mod, rep->wfn, call->id, call->point_id, err, sizeof err);
            call->cur_mod = pm;
            call->cur_phase = pp;
            if (rc != 0) {
                H->last_error[0] = 0;
                snprintf(H->last_error, sizeof H->last_error, "[rm:%s] wasm REPLACE error at %s: %.220s", rep->mod->id, hook_name(call->addr), err);
                LOG("[rm] %s\n", H->last_error);
                if (rep->stats) count_hook(&rep->stats->errors);
                callback_error(rep->mod);
                call->replace_run = 0;
                run_original_terminal(c, call->addr, call);
            } else {
                c->r[0] = call->result;
                for (int i = 0; i < 3; i++) c->r[i + 1] = call->result_r[i];
                call->terminal_done = 1;
            }
        } else if (rep->is_native) {
            RmMod *pm = call->cur_mod;
            int pp = call->cur_phase;
            call->cur_mod = rep->mod;
            call->cur_phase = RM_HOOK_REPLACE;
            t_lua_call = NULL;
            RmMod *prev_run = (RmMod *)g_native_running;
            g_native_running = rep->mod;
            ((RmHookFn)rep->nfn)((RmCallHandle *)call, (const RmHostApi *)rep->mod->native_api, rep->nuser);
            g_native_running = prev_run;
            call->cur_mod = pm;
            call->cur_phase = pp;
            c->r[0] = call->result;
            for (int i = 0; i < 3; i++) c->r[i + 1] = call->result_r[i];
            call->terminal_done = 1;
        } else {
            RmMod *pm = call->cur_mod;
            int pp = call->cur_phase;
            call->cur_mod = rep->mod;
            call->cur_phase = RM_HOOK_REPLACE;
            t_lua_call = call;
            char err[300] = "";
            int rc = rm_lua_call_hook(rep->mod, rep->fn_ref, call->id, call->point_id, err, sizeof err);
            t_lua_call = NULL;
            call->cur_mod = pm;
            call->cur_phase = pp;
            if (rc != 0) {
                H->last_error[0] = 0;
                snprintf(H->last_error, sizeof H->last_error, "[rm:%s] REPLACE error at %s: %.240s", rep->mod->id,
                         hook_name(call->addr), err);
                LOG("[rm] %s\n", H->last_error);
                if (rep->stats) count_hook(&rep->stats->errors);
                callback_error(rep->mod);
                call->replace_run = 0;
                run_original_terminal(c, call->addr, call);
            } else {
                c->r[0] = call->result;
                for (int i = 0; i < 3; i++) c->r[i + 1] = call->result_r[i];
                call->terminal_done = 1;
            }
        }
    } else {
        run_original_terminal(c, call->addr, call);
    }
    t_lua_call = saved_call;
    call->cur_mod = saved_mod;
    call->cur_phase = saved_phase;
}

static int run_hook(RmCall *call, RmHook *hk, int phase) {
    RmMod *m = hk->mod;
    if (mod_skip(m) || !hk->active) return 0;
    if (hk->stats) count_hook(&hk->stats->calls);
    RmCall *prev_lua = t_lua_call;
    RmMod *prev_mod = call->cur_mod;
    int prev_phase = call->cur_phase;
    call->cur_mod = m;
    call->cur_phase = phase;
    if (hk->is_native) {
        H->hook_calls_total++;
        t_lua_call = NULL;  // native handlers use the call handle + cur_mod, not the Lua context
        RmMod *prev_run = (RmMod *)g_native_running;
        g_native_running = m;
        ((RmHookFn)hk->nfn)((RmCallHandle *)call, (const RmHostApi *)m->native_api, hk->nuser);
        g_native_running = prev_run;
        t_lua_call = prev_lua;
        call->cur_mod = prev_mod;
        call->cur_phase = prev_phase;
        return 0;
    }
    if (hk->is_wasm) {
        H->hook_calls_total++;
        t_lua_call = NULL;
        char err[300] = "";
        int rc = rm_wasm_call_hook(m, hk->wfn, call->id, call->point_id, err, sizeof err);
        t_lua_call = prev_lua;
        call->cur_mod = prev_mod;
        call->cur_phase = prev_phase;
        if (rc != 0) {
            H->last_error[0] = 0;
            snprintf(H->last_error, sizeof H->last_error, "[rm:%s] wasm hook error at %s phase %d: %.220s", m->id, hook_name(call->addr), phase, err);
            LOG("[rm] %s\n", H->last_error);
            if (hk->stats) count_hook(&hk->stats->errors);
            callback_error(m);
            return -1;
        }
        return 0;
    }
    t_lua_call = call;
    H->hook_calls_total++;
    char err[300] = "";
    int rc = rm_lua_call_hook(m, hk->fn_ref, call->id, call->point_id, err, sizeof err);
    t_lua_call = prev_lua;
    call->cur_mod = prev_mod;
    call->cur_phase = prev_phase;
    if (rc != 0) {
        H->last_error[0] = 0;
        snprintf(H->last_error, sizeof H->last_error, "[rm:%s] hook error at %s phase %d: %.240s", m->id,
                 hook_name(call->addr), phase, err);
        LOG("[rm] %s\n", H->last_error);
        if (hk->stats) count_hook(&hk->stats->errors);
        callback_error(m);
        return -1;
    }
    return 0;
}

static void invoke_around(RmCall *call, int idx) {
    if (idx >= call->naround) {
        run_terminal(call);
        return;
    }
    RmHook *hk = call->around[idx];
    if (!hk || !hk->active || mod_skip(hk->mod)) {
        invoke_around(call, idx + 1);
        return;
    }
    if (call->nframes >= RM_MAX_AROUND) {
        set_error("around nesting too deep");
        run_terminal(call);
        return;
    }
    call->frames[call->nframes++] = (typeof(call->frames[0])){ .idx = idx };
    int err = run_hook(call, hk, RM_HOOK_AROUND);
    int next_called = call->frames[call->nframes - 1].next_called;
    call->nframes--;
    if (hk->stats && next_called) count_hook(&hk->stats->next);
    if (err) {
        if (!next_called) invoke_around(call, idx + 1);
    } else if (!next_called && !call->terminal_done) {
        if (!call->short_recorded) {
            call->short_recorded = 1;
            call->short_by = hk->mod;
            if (hk->stats) {
                count_hook(call->frames[call->nframes].skip_requested ? &hk->stats->skip : &hk->stats->no_next);
                for (int j = idx+1; j < call->naround; ++j) missed_hook(call->around[j], hk);
                missed_hook(call->replace, hk);
            }
            // A permanent replacement can skip the original hundreds of times per
            // frame. Keep one persistent diagnostic per registration, not per call.
            if (!__atomic_exchange_n(&hk->reported_short, 1, __ATOMIC_RELAXED)) {
                char d[200];
                snprintf(d, sizeof d, "AROUND short-circuit at %s by %s: remaining handlers/original skipped", hook_name(call->addr), hk->mod->id);
                record_conflict(RM_CONFLICT_SHORT_CIRCUIT, d, call->addr, NULL, hk->mod, hk->slot + 1);
            }
        }
    }
    if (call->nframes > 0) {
        call->frames[call->nframes - 1].cached = call->result;
        for (int i = 0; i < 3; i++) call->frames[call->nframes - 1].cached_r[i] = call->result_r[i];
    }
}

static int call_next_impl(RmCall *c) {
    if (c->cur_phase != RM_HOOK_AROUND) { set_error("call_next is only valid in AROUND handlers"); return -1; }
    if (c->nframes <= 0) { set_error("no active around frame"); return -1; }
    int fi = c->nframes - 1;
    if (c->frames[fi].next_called) {
        c->result = c->frames[fi].cached;
        for (int i = 0; i < 3; i++) {
            c->result_r[i] = c->frames[fi].cached_r[i];
            c->cpu->r[i + 1] = c->frames[fi].cached_r[i];
        }
        c->cpu->v.d[0] = c->frames[fi].cached_d0;
        return 0;
    }
    c->frames[fi].next_called = 1;
    RmCall *saved_lua = t_lua_call;
    RmMod *saved_mod = c->cur_mod;
    int saved_phase = c->cur_phase;
    t_lua_call = NULL;
    c->cur_mod = NULL;
    c->cur_phase = 0;
    for (int i = 0; i < 4; i++) c->cpu->r[i] = c->args[i];
    for (int i = 1; i < 4; i++) c->result_r[i - 1] = c->args[i];
    t_next_depth++;
    invoke_around(c, c->frames[fi].idx + 1);
    t_next_depth--;
    c->frames[fi].cached = c->result;
    for (int i = 0; i < 3; i++) c->frames[fi].cached_r[i] = c->result_r[i];
    c->frames[fi].cached_d0 = c->cpu->v.d[0];
    t_lua_call = saved_lua;
    c->cur_mod = saved_mod;
    c->cur_phase = saved_phase;
    return 0;
}

static int call_skip_impl(RmCall *c, uint32_t value) {
    if (c->cur_phase != RM_HOOK_AROUND) { set_error("call_skip is only valid in AROUND handlers"); return -1; }
    if (c->nframes > 0) c->frames[c->nframes-1].skip_requested = 1;
    c->result = value;
    return 0;
}

int rm_host_call_next(RmMod *mod, long long call_id) {
    RmCall *c = lua_ctx_call(mod, call_id);
    if (!c) { set_error("invalid or inactive call handle"); return -1; }
    return call_next_impl(c);
}

int rm_host_call_skip(RmMod *mod, long long call_id, uint32_t value) {
    RmCall *c = lua_ctx_call(mod, call_id);
    if (!c) { set_error("invalid or inactive call handle"); return -1; }
    return call_skip_impl(c, value);
}

static int point_has_event(const char *name) {
    for (int i = 0; i < H->nevents; i++) {
        RmEvent *ev = H->events[i];
        if (ev->active && ev->mod->active && !mod_skip(ev->mod) && !strcmp(ev->name, name)) return 1;
    }
    return 0;
}

static int hook_eligible(RmHook *hk, uint32_t addr, int is_apply, int apply_pending) {
    if (!hk->active || hk->addr != addr || mod_skip(hk->mod)) return 0;
    // Gameplay layer decides MHGU-specific eligibility (e.g. game.hit.settle only when pending hits exist).
    return rm_gameplay_hook_allowed(hk->point_id, is_apply, apply_pending);
}

// Host wrapper for the gameplay layer's structured hit context; finds the active call and forwards its fields.
int rm_host_hit_context(RmMod *mod, long long call_id, RmHitInfo *out, RmHitDetailV1 *detail) {
    RmCall *c = NULL;
    for (int i = t_call_depth - 1; i >= 0; i--)
        if (t_call_stack[i] && t_call_stack[i]->active && t_call_stack[i]->id == (uint64_t)call_id) { c = t_call_stack[i]; break; }
    if (!mod || !c || c->cur_mod != mod || !out) { set_error("hit_context: invalid call handle"); return -1; }
    if (detail && (detail->size != sizeof *detail || detail->version != 1)) return -1;
    return rm_gameplay_hit_context(c->addr, c->cur_phase == RM_HOOK_AFTER, c->args, out, detail);
}

void runtime_mod_hook_enter(Cpu *c, uint32_t addr) {
    uint32_t rargs[4] = {c->r[0], c->r[1], c->r[2], c->r[3]};
    uint32_t previous = 0;
    int scoped = H->active && addr && rm_gameplay_hook_save(addr, &previous);
    if (H->active && addr) rm_gameplay_hook_enter(rargs, addr, c->r[13]);
    int is_apply = rm_gameplay_is_apply_addr(addr);
    int apply_pending = is_apply && rm_gameplay_apply_pending();
    // Count eligible handlers during the presence check, including a lone REPLACE.
    int any = 0;
    int counts[3] = {0, 0, 0};
    for (int i = 0; i < H->nhooks; i++) {
        RmHook *hk = H->hooks[i];
        if (!hook_eligible(hk, addr, is_apply, apply_pending)) continue;
        any = 1;
        if (hk->phase == RM_HOOK_BEFORE) counts[0]++;
        else if (hk->phase == RM_HOOK_AROUND) counts[1]++;
        else if (hk->phase == RM_HOOK_AFTER) counts[2]++;
    }
    RmPoint *p = point_by_addr(addr);
    const char *ev_names[2];
    int ev_count = rm_gameplay_event_names(addr, apply_pending, ev_names, 2);
    int ev_selected[2] = {0, 0};
    int ev_any = 0;
    if (ev_count >= 0) {
        if (ev_count > 2) ev_count = 2;
        for (int i = 0; i < ev_count; i++)
            if (point_has_event(ev_names[i])) { ev_selected[i] = 1; ev_any = 1; }
    } else if (p) {
        ev_any = point_has_event(p->name);
    }
    if (!any && !ev_any) {
        // Tracking-only interception (no RM hook/event here): continue the chain exactly as if RM were not here
        // (Forge/port detour or the original function). Without this, enabling tracking would swallow the call.
        if (H->active && rm_gameplay_is_tracking_addr(addr)) {
            H->originals_total++;
            uint32_t detour = fnhook_get(addr);
            if (detour) { c->pc = detour; rt_dispatch(c); }
            else fnhook_call_original(c, addr);
        }
        if (scoped) rm_gameplay_hook_restore(previous);
        return;
    }
    RmCall call;
    // Don't clear 128 unused frames on the hot path. invoke_around initializes
    // exactly the frames it uses, whether diagnostics are enabled or not.
    memset(&call, 0, offsetof(RmCall, frames));
    call.active = 1;
    call.id = __atomic_add_fetch(&H->next_call_id, 1, __ATOMIC_RELAXED);
    call.point_id = p ? p->id : 0;
    call.addr = addr;
    call.cpu = c;
    call.entry_sp = c->r[13];
    call.entry_lr = c->r[14];
    call.origin_flags = t_next_depth ? RM_ORIGIN_IN_CALL_NEXT : 0;
    for (int i = 0; i < 4; i++) call.args[i] = c->r[i];
    call.result = c->r[0];
    for (int i = 0; i < 3; i++) call.result_r[i] = c->r[i + 1];
    size_t total = (size_t)(counts[0] + counts[1] + counts[2]);
    RmHook **all = __builtin_alloca((total ? total : 1) * sizeof *all);
    RmHook **lists[3] = {all, all + counts[0], all + counts[0] + counts[1]};
    int fill[3] = {0, 0, 0};
    bool filtered = false;
    for (int i = 0; i < H->nhooks; i++) {
        RmHook *hk = H->hooks[i];
        if (!hook_eligible(hk, addr, is_apply, apply_pending)) continue;
        filtered |= hk->style_filter != 0;
        if (hk->phase == RM_HOOK_BEFORE) lists[0][fill[0]++] = hk;
        else if (hk->phase == RM_HOOK_AROUND) lists[1][fill[1]++] = hk;
        else if (hk->phase == RM_HOOK_AFTER) lists[2][fill[2]++] = hk;
        else if (hk->phase == RM_HOOK_REPLACE && !call.replace) call.replace = hk;
    }
    if (filtered) {
        // Querying GU can re-enter RM and register hooks. Filter the completed
        // snapshot in place. Use entry arguments even for AFTER callbacks.
        uint32_t styles[4] = {UINT32_MAX, UINT32_MAX, UINT32_MAX, UINT32_MAX};
        for (int phase = 0; phase < 3; phase++) {
            int kept = 0;
            for (int i = 0; i < fill[phase]; i++) {
                RmHook *hk = lists[phase][i];
                if (hk->style_filter) {
                    if (!hk->mod->style_hooks_ready) continue;
                    unsigned arg = hk->style_filter & 3;
                    if (styles[arg] == UINT32_MAX) styles[arg] = gu_actor_style(c, rargs[arg]);
                    if (styles[arg] != (hk->style_filter >> 2)) continue;
                }
                lists[phase][kept++] = hk;
            }
            counts[phase] = kept;
        }
    }
    if (counts[0] > 1) qsort(lists[0], counts[0], sizeof(RmHook *), cmp_before);
    if (counts[1] > 1) qsort(lists[1], counts[1], sizeof(RmHook *), cmp_before);
    if (counts[2] > 1) qsort(lists[2], counts[2], sizeof(RmHook *), cmp_after);
    call.naround = counts[1];
    call.around = lists[1];
    int pushed = t_call_depth < RM_MAX_CALL_DEPTH;
    if (pushed) t_call_stack[t_call_depth++] = &call;
    RmCall *saved_lua = t_lua_call;
    t_lua_call = NULL;
    for (int i = 0; i < counts[0]; i++) run_hook(&call, lists[0][i], RM_HOOK_BEFORE);
    if (counts[1] > 0) invoke_around(&call, 0);
    else run_terminal(&call);
    for (int i = 0; i < counts[2]; i++) run_hook(&call, lists[2][i], RM_HOOK_AFTER);
    t_lua_call = saved_lua;
    c->r[0] = call.result;
    for (int i = 0; i < 3; i++) c->r[i + 1] = call.result_r[i];
    if (pushed) t_call_depth--;
    call.active = 0;
    if (scoped) rm_gameplay_hook_restore(previous);
    if (ev_count >= 0) {
        for (int i = 0; i < ev_count; i++)
            if (ev_selected[i]) runtime_mods_events_emit(ev_names[i], 0);
        if (ev_any) runtime_mods_events_drain();
    } else if (ev_any && p) {
        runtime_mods_events_emit(p->name, 0);
        runtime_mods_events_drain();
    }
}

// ----------------------------------------------------------------------------- guest memory access

int rm_host_guest_read32(RmMod *mod, uint32_t addr, uint32_t *out) {
    if (!kernel_mapped(addr, 4)) { set_error("guest address %08x is not mapped", addr); return -1; }
    *out = LD32(addr);
    return 0;
}

int rm_host_guest_write32(RmMod *mod, uint32_t addr, uint32_t value) {
    if (!kernel_mapped(addr, 4)) { set_error("guest address %08x is not mapped", addr); return -1; }
    ST32(addr, value);
    return 0;
}

int rm_host_guest_read_bytes(RmMod *mod, uint32_t addr, void *out, int len) {
    (void)mod;
    if (len <= 0 || len > 4096) { set_error("guest_read_bytes: length must be 1..4096"); return -1; }
    if (!kernel_mapped(addr, (uint32_t)len)) { set_error("guest address %08x..%08x is not mapped", addr, addr + (uint32_t)len); return -1; }
    memcpy(out, G2H(addr), (size_t)len);
    return 0;
}

int rm_host_guest_write_bytes(RmMod *mod, uint32_t addr, const void *data, int len) {
    (void)mod;
    if (len <= 0 || len > 4096) { set_error("guest_write_bytes: length must be 1..4096"); return -1; }
    if (!kernel_mapped(addr, (uint32_t)len)) { set_error("guest address %08x..%08x is not mapped", addr, addr + (uint32_t)len); return -1; }
    memcpy(G2H(addr), data, (size_t)len);
    return 0;
}

uint32_t rm_host_point_addr(const char *name) {
    RmPoint *p = point_by_name(name);
    return p ? p->addr : 0;
}

// P4: up to 8 arguments (r0-r3 + stack words at [sp], AAPCS); the caller stack is moved down 32KiB when mapped so
// the callee gets a clean frame. Shared by guest_call/guest_exec.
static int guest_prepare_call(Cpu *cur, Cpu *tmp, const uint32_t *args, int nargs) {
    if (nargs < 0) nargs = 0;
    if (nargs > 8) { set_error("guest_call/guest_exec: at most 8 arguments (r0-r3 + 4 stack words)"); return -1; }
    for (int i = 0; i < 8; i++) tmp->r[i] = i < nargs ? args[i] : 0;
    uint32_t sp = cur->r[13];
    if (sp > 0x8000u && kernel_mapped(sp - 0x8000u, 0x8000u)) sp -= 0x8000u;
    sp &= ~15u;
    if (nargs > 4) {
        if (!kernel_mapped(sp, 16)) { set_error("guest_call/guest_exec: stack is not mapped for arguments 4..7"); return -1; }
        for (int i = 4; i < nargs; i++) ST32(sp + 4u * (uint32_t)(i - 4), args[i]);
    }
    tmp->r[13] = sp;
    tmp->r[14] = 0;
    return 0;
}

int rm_host_guest_call(RmMod *mod, uint32_t addr, const uint32_t *args, int nargs, uint32_t *out) {
    (void)mod;
    if (addr >= HLE_BASE || !dispatch_lookup(addr)) { set_error("guest_call: %08x is not a recompiled function entry", addr); return -1; }
    Cpu *cur = guest_current();
    if (!cur) { set_error("guest_call: only callable from a hook/event on the game thread"); return -1; }
    Cpu tmp = *cur;
    if (guest_prepare_call(cur, &tmp, args, nargs) != 0) return -1;
    tmp.pc = addr;
    guest_run(&tmp, 0);
    if (out) *out = tmp.r[0];
    return 0;
}

// ---- rm.call_point / rm_native_call_v1: call a game function / named point; `original` bypasses every hook ----
static void guest_run_original(Cpu *cpu, uint32_t addr) {
    Cpu *prev = t_guest_cpu;
    t_guest_cpu = cpu;
    fnhook_call_original(cpu, addr);
    t_guest_cpu = prev;
}
int rm_host_guest_call_original(RmMod *mod, uint32_t addr, const uint32_t *args, int nargs, uint32_t *out) {
    (void)mod;
    if (addr >= HLE_BASE || !dispatch_lookup(addr)) { set_error("call_point: %08x is not a recompiled function entry", addr); return -1; }
    Cpu *cur = guest_current();
    if (!cur) { set_error("call_point: only callable from a hook/event on the game thread"); return -1; }
    Cpu tmp = *cur;
    if (guest_prepare_call(cur, &tmp, args, nargs) != 0) return -1;
    tmp.pc = addr;
    guest_run_original(&tmp, addr);
    if (out) *out = tmp.r[0];
    return 0;
}
int rm_host_call_point(RmMod *mod, const char *name, const uint32_t *args, int nargs, int original, uint32_t *out) {
    if (!name || !*name) { set_error("call_point: named point required"); return -1; }
    uint32_t addr = rm_host_point_addr(name);
    if (!addr) { set_error("call_point: unknown named point '%s'", name); return -1; }
    return original ? rm_host_guest_call_original(mod, addr, args, nargs, out)
                    : rm_host_guest_call(mod, addr, args, nargs, out);
}
// ---- raw full-frame guest call (mod_native_guest_raw.h; rm.guest_call_raw / rm.call_point_raw) ------------------
// Calls a recompiled entry with r0-r3, arbitrary stack words at SP+0.. and the full 256-byte VFP/SIMD file, returning
// r0-r3/r12/fpscr/v. No ABI argument-count/type cap: callers express 64-bit values, aggregates, vectors, structs in
// guest memory (including hidden sret pointers) and variadic layouts by arranging r/stack/v. `original` bypasses all
// entry hooks through fnhook_call_original (same path as call_point original/replay). See mod_native_guest_raw.h.
int rm_host_guest_call_raw(RmMod *mod, const RmGuestCallRawV1 *in, RmGuestResultRawV1 *out) {
    (void)mod;
    if (!in || !out) { set_error("guest_call_raw: input and output frames required"); return -1; }
    if (in->size < sizeof *in) { set_error("guest_call_raw: input size %u is smaller than %zu", in->size, sizeof *in); return -1; }
    if (in->version != RM_GUEST_RAW_VERSION) {
        set_error("guest_call_raw: unsupported input version %u (expected %u)", in->version, RM_GUEST_RAW_VERSION);
        return -1;
    }
    if (in->flags & ~RM_GUEST_RAW_FLAGS_MASK) {
        set_error("guest_call_raw: unsupported flags 0x%x (only RM_GUEST_RAW_ORIGINAL=1)", in->flags);
        return -1;
    }
    if (in->reserved) { set_error("guest_call_raw: reserved must be 0"); return -1; }
    if (out->size < sizeof *out) { set_error("guest_call_raw: output size %u is smaller than %zu", out->size, sizeof *out); return -1; }
    if (out->version != RM_GUEST_RAW_VERSION) {
        set_error("guest_call_raw: unsupported output version %u (expected %u)", out->version, RM_GUEST_RAW_VERSION);
        return -1;
    }
    if (in->addr >= HLE_BASE || !dispatch_lookup(in->addr)) {
        set_error("guest_call_raw: %08x is not a recompiled function entry", in->addr);
        return -1;
    }
    if (in->stack_words > RM_GUEST_RAW_MAX_STACK_WORDS) {
        set_error("guest_call_raw: stack_words %u exceeds the bound %u (4 MiB)", in->stack_words, RM_GUEST_RAW_MAX_STACK_WORDS);
        return -1;
    }
    if (in->stack_words && !in->stack) {
        set_error("guest_call_raw: stack pointer is NULL but stack_words is %u", in->stack_words);
        return -1;
    }
    Cpu *cur = guest_current();
    if (!cur) { set_error("guest_call_raw: only callable from a hook/event/action on the game thread"); return -1; }
    const uint32_t headroom = RM_GUEST_RAW_STACK_HEADROOM;
    uint32_t stack_bytes = in->stack_words * 4u;
    uint32_t sp = 0, scratch = 0;
    int from_arena = 0, save_stack = 0;
    // Small stacks use a 32 KiB region below the current guest SP when the surrounding 64 KiB is mapped: the new SP
    // leaves 32 KiB of callee headroom below it and the argument words stay inside the already-mapped 32 KiB above.
    if (cur->r[13] > 2u * headroom && in->stack_words <= RM_GUEST_RAW_STACK_INLINE_WORDS) {
        uint32_t cand = (cur->r[13] - headroom) & ~15u;
        if (cand > headroom && kernel_mapped(cand - headroom, headroom) && kernel_mapped(cand, headroom)) {
            sp = cand;
            save_stack = in->stack_words > 0;
        }
    }
    if (!sp && in->stack_words == 0) {
        // Legacy guest_call-compatible fallback when the 64 KiB region is unavailable: keep the current SP aligned.
        uint32_t cand = cur->r[13] & ~15u;
        if (cand && kernel_mapped(cand, 16)) sp = cand;
    }
    if (!sp) {
        // Large stacks (or an unavailable caller region) use a guest-arena scratch block with 32 KiB of callee headroom
        // below SP; the argument words live above SP and the block is freed after the call.
        uint32_t need = headroom + stack_bytes;
        if (need < headroom || need > 16u * 1024u * 1024u) {
            set_error("guest_call_raw: stack of %u words exceeds the scratch allocation bound", in->stack_words);
            return -1;
        }
        scratch = rm_host_guest_alloc(NULL, need);
        if (!scratch) {
            set_error("guest_call_raw: cannot allocate %u-byte stack scratch (guest arena exhausted)", need);
            return -1;
        }
        sp = scratch + headroom;
        from_arena = 1;
    }
    // Save caller stack words before overwriting; they are restored after the call (the callee's own frame below SP is
    // scratch and is not restored).
    uint32_t *saved = NULL;
    if (save_stack) {
        saved = malloc(stack_bytes);
        if (!saved) {
            if (from_arena) rm_host_guest_free(NULL, scratch);
            set_error("guest_call_raw: out of memory saving %u caller stack bytes", stack_bytes);
            return -1;
        }
        memcpy(saved, G2H(sp), stack_bytes);
    }
    Cpu tmp = *cur;
    for (int i = 0; i < 4; i++) tmp.r[i] = in->r[i];
    memcpy(tmp.v.b, in->v, sizeof tmp.v.b);
    tmp.r[13] = sp;
    tmp.r[14] = 0;  // host-call return sentinel: the recompiled function returns to its host caller
    tmp.pc = in->addr;
    if (stack_bytes) memcpy(G2H(sp), in->stack, stack_bytes);
    if (in->flags & RM_GUEST_RAW_ORIGINAL) guest_run_original(&tmp, in->addr);
    else guest_run(&tmp, 0);
    if (save_stack && saved) memcpy(G2H(sp), saved, stack_bytes);
    free(saved);
    if (from_arena) rm_host_guest_free(NULL, scratch);
    for (int i = 0; i < 4; i++) out->r[i] = tmp.r[i];
    out->r12 = tmp.r[12];
    out->fpscr = tmp.fpscr;
    memcpy(out->v, tmp.v.b, sizeof out->v);
    return 0;
}
// P5: hard-float guest calls (AAPCS VFP): integer args r0-r3 (+stack, same as guest_call), then float args in
// s0-s15 (floats array) OR double args in d0-d7 (doubles array); returns (r0, s0/f0, d0). Mixed float+double args in
// one call are rejected (s/d share the register bank; separate calls or a typed wrapper would be needed).
int rm_host_guest_call_fp(RmMod *mod, uint32_t addr, const uint32_t *ints, int nints,
                          const float *floats, int nfloats, const double *doubles, int ndoubles,
                          uint32_t *out_r0, float *out_f0, double *out_d0) {
    (void)mod;
    if (addr >= HLE_BASE || !dispatch_lookup(addr)) { set_error("guest_call_fp: %08x is not a recompiled function entry", addr); return -1; }
    if (nfloats < 0 || nfloats > 16 || ndoubles < 0 || ndoubles > 8) { set_error("guest_call_fp: up to 16 floats (s0-s15) or 8 doubles (d0-d7)"); return -1; }
    if (nfloats > 0 && ndoubles > 0) { set_error("guest_call_fp: use floats or doubles, not both (s/d share the bank)"); return -1; }
    Cpu *cur = guest_current();
    if (!cur) { set_error("guest_call_fp: only callable from a hook/event on the game thread"); return -1; }
    Cpu tmp = *cur;
    if (guest_prepare_call(cur, &tmp, ints, nints) != 0) return -1;
    for (int i = 0; i < nfloats; i++) tmp.v.f[i] = floats[i];
    for (int i = 0; i < ndoubles; i++) tmp.v.df[i] = doubles[i];
    tmp.pc = addr;
    guest_run(&tmp, 0);
    if (out_r0) *out_r0 = tmp.r[0];
    if (out_f0) *out_f0 = tmp.v.f[0];
    if (out_d0) *out_d0 = tmp.v.df[0];
    return 0;
}

// ---- P4 guest arena: guest_alloc/free (reuse inside the 64MiB HLE heap; freed blocks are reused, never returned to the bump allocator) ----
static pthread_mutex_t g_guest_arena_lock = PTHREAD_MUTEX_INITIALIZER;
static RmGuestBlock *guest_block_at(uint32_t addr) {
    for (int i = 0; i < H->nguest_blocks; i++)
        if (H->guest_blocks[i].used && addr >= H->guest_blocks[i].addr && addr + 4 <= H->guest_blocks[i].addr + H->guest_blocks[i].size)
            return &H->guest_blocks[i];
    return NULL;
}
RM_NATIVE_EXPORT int rm_native_guest_arena_stats(RmGuestArenaStats *out) {
    return rm_host_guest_arena_stats(out);
}
int rm_host_guest_arena_stats(RmGuestArenaStats *out) {
    if (!out || out->version != 1 || out->size < sizeof *out) return -1;
    RmGuestArenaStats stats = { .size = sizeof stats, .version = 1 };
    pthread_mutex_lock(&g_guest_arena_lock);
    for (int i = 0; i < H->nguest_blocks; i++) {
        const RmGuestBlock *block = &H->guest_blocks[i];
        if (block->used) {
            stats.live_bytes += block->size;
            stats.live_blocks++;
        } else {
            stats.reusable_bytes += block->size;
            stats.free_blocks++;
            if (block->size > stats.largest_free) stats.largest_free = block->size;
        }
    }
    pthread_mutex_unlock(&g_guest_arena_lock);
    *out = stats;
    return 0;
}

uint32_t rm_host_guest_alloc(RmMod *mod, uint32_t size) {
    (void)mod;
    if (!size || size > 16u * 1024u * 1024u) { set_error("guest_alloc: size must be 1..16MiB"); return 0; }
    uint32_t need = (size + 63u) & ~63u;
    pthread_mutex_lock(&g_guest_arena_lock);
    int best = -1;
    for (int i = 0; i < H->nguest_blocks; i++) {
        const RmGuestBlock *block = &H->guest_blocks[i];
        if (block->used || block->size < need) continue;
        if (best < 0 || block->size < H->guest_blocks[best].size) best = i;
        if (block->size == need) break;
    }
    // Keep spans in address order. Reserve metadata before allocating guest
    // memory, and take pointers only after the vector can no longer grow.
    if ((best < 0 || H->guest_blocks[best].size > need) &&
        !vec_grow_contig((void **)&H->guest_blocks, &H->nguest_blocks, &H->cap_guest_blocks, sizeof(RmGuestBlock))) {
        pthread_mutex_unlock(&g_guest_arena_lock);
        return 0;
    }
    RmGuestBlock *blocks = H->guest_blocks;
    uint32_t addr;
    if (best < 0) {
        addr = hle_try_alloc(need);
        if (!addr) {
            pthread_mutex_unlock(&g_guest_arena_lock);
            set_error("guest_alloc: guest heap exhausted (64MiB HLE heap shared; freed blocks are reused)");
            return 0;
        }
        best = H->nguest_blocks++;
    } else {
        RmGuestBlock block = blocks[best];
        addr = block.addr;
        if (block.size > need) {
            int tail = H->nguest_blocks - best - 1;
            if (tail) memmove(blocks + best + 2, blocks + best + 1, (size_t)tail * sizeof *blocks);
            blocks[best + 1] = (RmGuestBlock){addr + need, block.size - need, 0};
            H->nguest_blocks++;
        }
        memset(G2H(addr), 0, need);
    }
    blocks[best] = (RmGuestBlock){addr, need, 1};
    pthread_mutex_unlock(&g_guest_arena_lock);
    return addr;
}
int rm_host_guest_free(RmMod *mod, uint32_t addr) {
    (void)mod;
    if (!addr) { set_error("guest_free: null address"); return -1; }
    pthread_mutex_lock(&g_guest_arena_lock);
    RmGuestBlock *blocks = H->guest_blocks;
    for (int i = 0; i < H->nguest_blocks; i++) {
        if (!blocks[i].used || blocks[i].addr != addr) continue;
        int first = i, last = i;
        // Allocations by other HLE users can leave gaps in our address list.
        if (i > 0 && !blocks[i - 1].used && blocks[i - 1].addr + blocks[i - 1].size == addr) first--;
        if (i + 1 < H->nguest_blocks && !blocks[i + 1].used && addr + blocks[i].size == blocks[i + 1].addr) last++;
        blocks[first].used = 0;
        blocks[first].size = blocks[last].addr + blocks[last].size - blocks[first].addr;
        if (first != last) {
            int tail = H->nguest_blocks - last - 1;
            if (tail) memmove(blocks + first + 1, blocks + last + 1, (size_t)tail * sizeof *blocks);
            H->nguest_blocks -= last - first;
        }
        pthread_mutex_unlock(&g_guest_arena_lock);
        return 0;
    }
    pthread_mutex_unlock(&g_guest_arena_lock);
    set_error("guest_free: %08x is not a live guest_alloc block", addr);
    return -1;
}

// ---- content ID claims (P1 registry): cross-mod numeric ID allocation / collision checks --------------------------
// Guest-bound kinds keep their u16 ranges: weapon_piece 0x100..0xffff (0..255 are GU native rows), style_id
// 10..65535 (native style engine reserved), model_id 0..65535, weapon_type 16..65535. U29 raises icon_slot to
// 128..65535 (private 64x64 TEX slots; the GU icon registry/draw/weapon-type/native-weapon chain is u16, capability
// 0x0004 = 1/1; native atlas slots 0..127 and WPN9 register_icon(u8) are unchanged; icons are not saved/sent).
// U28a (catalog-only 32-bit, host-internal only; not guest table/save/network IDs): item/equipment/trait/monster/
// quest/map/recipe use 0x100..0xffffffff and custom uses 1..0xffffffff. 0xffff stays a valid legacy/explicit ID
// (no remap, no truncation); catalog IDs above 0xffff must be explicit (mhgu auto ranges stay 0x7000..0xffff and
// 0x7f00..0xfffe). No public ABI layout changed: RmNativeContentClaimV1.id / RmCatalogV1 / RmNativeContentQueryV1 /
// RmNativeInstanceV1 already carry u32 IDs.
// IDs are process-global until the owning mod unloads; the same ID cannot be claimed twice, even by the same mod.
// Lua: rm.content_claim(kind, id) / rm.content_alloc(kind, first, last).
static int content_kind(const char *kind, uint32_t *lo, uint32_t *hi) {
    if (!kind) return 0;
    if (!strcmp(kind, "weapon_piece") || !strcmp(kind, "weapon")) { *lo = 0x100; *hi = 0xffff; return 1; }
    if (!strcmp(kind, "icon_slot") || !strcmp(kind, "icon")) { *lo = 128; *hi = 65535; return 2; }
    if (!strcmp(kind, "style_id") || !strcmp(kind, "style")) { *lo = 10; *hi = 65535; return 3; }
    if (!strcmp(kind, "model_id") || !strcmp(kind, "model")) { *lo = 0; *hi = 65535; return 4; }
    // P2.3 content catalog IDs: separate namespaces per content class. U28a raises the 8 catalog-only kinds to the
    // full u32 ID space (0x100..0xffffffff; custom 1..0xffffffff). 0..255 stays reserved for GU native IDs, and
    // 0xffff remains accepted for legacy definitions.
    if (!strcmp(kind, "item") || !strcmp(kind, "item_id")) { *lo = 0x100; *hi = 0xffffffffu; return 5; }
    if (!strcmp(kind, "equipment") || !strcmp(kind, "equip_id")) { *lo = 0x100; *hi = 0xffffffffu; return 6; }
    if (!strcmp(kind, "trait") || !strcmp(kind, "effect") || !strcmp(kind, "trait_id")) { *lo = 0x100; *hi = 0xffffffffu; return 7; }
    if (!strcmp(kind, "monster") || !strcmp(kind, "monster_id")) { *lo = 0x100; *hi = 0xffffffffu; return 8; }
    if (!strcmp(kind, "quest") || !strcmp(kind, "quest_id")) { *lo = 0x100; *hi = 0xffffffffu; return 9; }
    if (!strcmp(kind, "map") || !strcmp(kind, "map_id")) { *lo = 0x100; *hi = 0xffffffffu; return 10; }
    if (!strcmp(kind, "recipe") || !strcmp(kind, "recipe_id")) { *lo = 0x100; *hi = 0xffffffffu; return 11; }
    if (!strcmp(kind, "custom")) { *lo = 1; *hi = 0xffffffffu; return 13; }
    // Custom weapon-type IDs: 0..15 reserved for GU's native weapon types, 16..65535 for independent types
    // (same reservation as super-wzk WeaponId::FIRST_CUSTOM); cross-mod unique via the host claim table.
    if (!strcmp(kind, "weapon_type") || !strcmp(kind, "weapon_type_id")) { *lo = 16; *hi = 0xffff; return 12; }
    return 0;
}
static int content_claim_used(uint8_t k, uint32_t id, RmMod **owner) {
    for (int i = 0; i < H->nclaims; i++)
        if (H->claims[i].kind == k && H->claims[i].id == id) { if (owner) *owner = H->claims[i].owner; return 1; }
    return 0;
}
static int content_claim_add(RmMod *mod, uint8_t k, uint32_t id) {
    pthread_mutex_lock(&report_mu);
    if (H->nclaims == H->cap_claims) {
        int nc = H->cap_claims ? H->cap_claims * 2 : 16;
        RmClaim *p = realloc(H->claims, (size_t)nc * sizeof *p);
        if (!p) { pthread_mutex_unlock(&report_mu); set_error("content id: out of memory"); return -1; }
        H->claims = p; H->cap_claims = nc;
    }
    H->claims[H->nclaims++] = (RmClaim){ mod, k, id, NULL };
    pthread_mutex_unlock(&report_mu);
    return 0;
}
static RmClaim *content_claim_find(uint8_t k, uint32_t id);
// B1.2b identity mapping entry points (runtime/runtime_mod_identity.inc, included near the end of this file).
static int identity_id_reserved(uint8_t k, uint32_t id);
static int identity_reserved(uint8_t k, uint32_t id, char owner[RM_IDENTITY_OWNER_LEN], char key[RM_IDENTITY_KEY_MAX + 1],
                             int *legacy);
static int identity_parse_decl(RmMod *mod, uint8_t k, const char *json, size_t len, RmIdentityDecl *decl);
static int identity_apply_meta(RmMod *mod, uint8_t k, uint32_t id, const RmIdentityDecl *decl);
static void identity_load(void);
static void record_attributed_conflict(int ckind, const char *detail, uint32_t addr, int slot, const char *existing_owner,
                                       RmMod *acting, const char *key);
int rm_host_content_claim_auto(RmMod *mod, const char *kind, uint32_t *out) {
    uint32_t lo = 0, hi = 0;
    int k = content_kind(kind, &lo, &hi);
    if (!mod || !k || !out) { set_error("content_claim: invalid args"); return -1; }
    // hi may be UINT32_MAX: stop at hi before incrementing so the loop cannot wrap.
    for (uint32_t id = lo;; id++) {
        // Auto-allocation skips mapping-reserved IDs even for the entry's own owner (explicit claim is required).
        if (!content_claim_find((uint8_t)k, id) && !identity_id_reserved((uint8_t)k, id)) {
            if (rm_host_content_claim(mod, kind, id) == 1) { *out = id; return 0; }
            return -1;
        }
        if (id == hi) break;
    }
    set_error("content_claim: no free id for %s", kind);
    return -1;
}

// P2 global content metadata: each claimed ID may carry a JSON descriptor (owned by the claiming mod, freed on release).
// Set by mhgu.weapon for weapon_piece (id/name/kind/base_id/level/icon_slot/...) so other mods / native registries /
// trade/UI modules can enumerate and resolve cross-mod content without sharing Lua states.
static RmClaim *content_claim_find(uint8_t k, uint32_t id) {
    for (int i = 0; i < H->nclaims; i++)
        if (H->claims[i].kind == k && H->claims[i].id == id) return &H->claims[i];
    return NULL;
}
int rm_host_content_meta_set(RmMod *mod, const char *kind, uint32_t id, const char *json) {
    uint32_t lo = 0, hi = 0;
    int k = content_kind(kind, &lo, &hi);
    if (!mod || !k || !json || id < lo || id > hi) { set_error("content_meta: invalid args"); return -1; }
    if (strlen(json) > 8192) { set_error("content_meta: metadata must be <= 8192 bytes"); return -1; }
    RmClaim *c = content_claim_find((uint8_t)k, id);
    if (!c || c->owner != mod) { set_error("content_meta: %s 0x%x is not claimed by this mod", kind, id); return -1; }
    // B1.2b: this is the only binding path. Unkeyed/private meta keeps the old behavior (plus, when a mapping entry
    // for this (kind,id) already exists for the same owner, a content_hash/aliases update); keyed meta must validate
    // and win its mapping entry before the claim's JSON is replaced.
    RmIdentityDecl decl;
    if (identity_parse_decl(mod, (uint8_t)k, json, strlen(json), &decl) != 0) return -1;
    char *copy = strdup(json);
    if (!copy) { set_error("content_meta: out of memory"); return -1; }
    if (identity_apply_meta(mod, (uint8_t)k, id, &decl) != 0) {
        free(copy);
        return -1;
    }
    free(c->json);
    c->json = copy;
    return 0;
}
const char *rm_host_content_meta_get(const char *kind, uint32_t id, const char **owner) {
    uint32_t lo = 0, hi = 0;
    int k = content_kind(kind, &lo, &hi);
    if (!k || id < lo || id > hi) { set_error("content_meta: invalid ID or kind '%s'", kind ? kind : "?"); return NULL; }
    RmClaim *c = content_claim_find((uint8_t)k, id);
    if (!c || !c->json) return NULL;
    if (owner) *owner = c->owner ? c->owner->id : "?";
    return c->json;
}
int rm_host_content_meta_count(const char *kind) {
    uint32_t lo = 0, hi = 0;
    int k = content_kind(kind, &lo, &hi);
    if (!k) return 0;
    int n = 0;
    for (int i = 0; i < H->nclaims; i++) if (H->claims[i].kind == k && H->claims[i].json) n++;
    return n;
}
int rm_host_content_meta_at(const char *kind, int index, uint32_t *id, const char **owner, const char **json) {
    uint32_t lo = 0, hi = 0;
    int k = content_kind(kind, &lo, &hi);
    if (!k || index < 0) return 0;
    int n = 0;
    for (int i = 0; i < H->nclaims; i++) {
        RmClaim *c = &H->claims[i];
        if (c->kind != k || !c->json) continue;
        if (n++ != index) continue;
        if (id) *id = c->id;
        if (owner) *owner = c->owner ? c->owner->id : "?";
        if (json) *json = c->json;
        return 1;
    }
    return 0;
}
static const char *kind_name_of_claim(int k) {
    switch (k) {
    case 1: return "weapon_piece";
    case 2: return "icon_slot";
    case 3: return "style_id";
    case 4: return "model_id";
    case 5: return "item";
    case 6: return "equipment";
    case 7: return "trait";
    case 8: return "monster";
    case 9: return "quest";
    case 10: return "map";
    case 11: return "recipe";
    case 12: return "weapon_type";
    case 13: return "custom";
    default: return "?";
    }
}
// ---- P2.1 global equipment/content instances (RmInstance) ----
static RmInstance *instance_find(uint32_t id) {
    for (int i = 0; i < H->ninstances; i++) if (H->instances[i].id == id) return &H->instances[i];
    return NULL;
}
int rm_host_instance_create(RmMod *mod, const char *kind, uint32_t content_id, uint32_t level, const char *json, uint32_t *out_id) {
    uint32_t lo = 0, hi = 0;
    int k = content_kind(kind, &lo, &hi);
    if (!mod || !k || content_id < lo || content_id > hi || level > 32 || !out_id) {
        set_error("instance_create: invalid kind/content/level (%s 0x%x level %u)", kind ? kind : "?", content_id, level);
        return -1;
    }
    RmClaim *c = content_claim_find((uint8_t)k, content_id);
    if (!c) { set_error("instance_create: content %s 0x%x is not registered", kind, content_id); return -1; }
    if (json && strlen(json) > 4096) { set_error("instance_create: metadata must be <= 4096 bytes"); return -1; }
    uint32_t id = H->next_instance_id ? H->next_instance_id : 1;
    // IDs are monotonic and never reused while the host is alive. Only the wraparound
    // case (next id 0) can collide with a live instance, so skip the O(n) scan normally.
    if (H->next_instance_id == 0 && H->ninstances) {
        while (id == 0 || instance_find(id)) id++;
    }
    RmInstance *inst = vec_grow_contig((void **)&H->instances, &H->ninstances, &H->cap_instances, sizeof *inst);
    if (!inst) { set_error("instance_create: out of memory"); return -1; }
    inst->id = id; inst->owner = mod; inst->kind = (uint8_t)k; inst->content_id = content_id;
    inst->level = level; inst->json = json && *json ? strdup(json) : NULL;
    if (json && *json && !inst->json) { set_error("instance_create: out of memory"); return -1; }
    H->ninstances++;
    H->next_instance_id = id + 1;
    *out_id = id;
    return 0;
}
int rm_host_instance_get(uint32_t id, const char **kind, uint32_t *content_id, uint32_t *level, const char **owner, const char **json) {
    RmInstance *inst = instance_find(id);
    if (!inst) return 0;
    if (kind) *kind = kind_name_of_claim(inst->kind);
    if (content_id) *content_id = inst->content_id;
    if (level) *level = inst->level;
    if (owner) *owner = inst->owner ? inst->owner->id : "?";
    if (json) *json = inst->json ? inst->json : "";
    return 1;
}
int rm_host_instance_count(const char *kind) {
    int k = kind ? content_kind(kind, &(uint32_t){0}, &(uint32_t){0}) : 0;
    if (kind && !k) return 0;
    int n = 0;
    for (int i = 0; i < H->ninstances; i++) if (!kind || H->instances[i].kind == k) n++;
    return n;
}
int rm_host_instance_at(int index, const char *kind, uint32_t *id, const char **out_kind, uint32_t *content_id, uint32_t *level, const char **owner, const char **json) {
    int k = kind ? content_kind(kind, &(uint32_t){0}, &(uint32_t){0}) : 0;
    if (index < 0 || (kind && !k)) return 0;
    int n = 0;
    for (int i = 0; i < H->ninstances; i++) {
        RmInstance *inst = &H->instances[i];
        if (kind && inst->kind != k) continue;
        if (n++ != index) continue;
        if (id) *id = inst->id;
        if (out_kind) *out_kind = kind_name_of_claim(inst->kind);
        if (content_id) *content_id = inst->content_id;
        if (level) *level = inst->level;
        if (owner) *owner = inst->owner ? inst->owner->id : "?";
        if (json) *json = inst->json ? inst->json : "";
        return 1;
    }
    return 0;
}
int rm_host_instance_update(RmMod *mod, uint32_t id, uint32_t level, const char *json) {
    RmInstance *inst = instance_find(id);
    if (!mod || !inst || inst->owner != mod || level > 32 || (json && strlen(json) > 4096)) {
        set_error("instance_update: not owned by this mod or invalid args");
        return -1;
    }
    char *copy = json && *json ? strdup(json) : NULL;
    if (json && *json && !copy) { set_error("instance_update: out of memory"); return -1; }
    free(inst->json);
    inst->json = copy;
    inst->level = level;
    return 0;
}
int rm_host_instance_delete(RmMod *mod, uint32_t id) {
    for (int i = 0; i < H->ninstances; i++) {
        if (H->instances[i].id != id) continue;
        if (!mod || H->instances[i].owner != mod) { set_error("instance_delete: not owned by this mod"); return -1; }
        free(H->instances[i].json);
        for (int j = i + 1; j < H->ninstances; j++) H->instances[j - 1] = H->instances[j];
        H->ninstances--;
        return 0;
    }
    set_error("instance_delete: no such instance %u", id);
    return -1;
}
void rm_host_instances_release(RmMod *mod) {
    int w = 0;
    for (int i = 0; i < H->ninstances; i++) {
        if (H->instances[i].owner == mod) { free(H->instances[i].json); continue; }
        H->instances[w++] = H->instances[i];
    }
    H->ninstances = w;
}
// 1 = claimed by this mod, 0 = conflict/invalid (error set).
int rm_host_content_claim(RmMod *mod, const char *kind, uint32_t id) {
    uint32_t lo = 0, hi = 0;
    int k = content_kind(kind, &lo, &hi);
    if (!mod || !k) { set_error("content id: unknown kind '%s'", kind ? kind : "?"); return 0; }
    if (id < lo || id > hi) {
        set_error("content id %s: %u (0x%x) outside %u..%u", kind, id, id, lo, hi);
        return 0;
    }
    RmMod *owner = NULL;
    if (content_claim_used((uint8_t)k, id, &owner)) {
        char d[240];
        snprintf(d, sizeof d, "content claim conflict: %s 0x%x already claimed by %s; %s cannot claim it (first claim wins)",
                 kind, id, owner ? owner->id : "?", mod->id);
        record_conflict(RM_CONFLICT_CONTENT_CLAIM, d, id, owner, mod, k);
        set_error("content id %s 0x%x already claimed by mod %s", kind, id, owner ? owner->id : "?");
        return 0;
    }
    // B1.2b: mapping-reserved IDs (primary or legacy, any entry status) belong to the mapping entry's owner.
    // The same owner may claim its reserved IDs explicitly; other owners get a reserved numeric conflict.
    char rowner[RM_IDENTITY_OWNER_LEN], rkey[RM_IDENTITY_KEY_MAX + 1];
    int rlegacy = 0;
    if (identity_reserved((uint8_t)k, id, rowner, rkey, &rlegacy) && strcmp(rowner, mod->id) != 0) {
        char d[320];
        snprintf(d, sizeof d, "content claim conflict (reserved by mapping%s): %s 0x%x owner %s key %s; rejected mod %s",
                 rlegacy ? " legacy_ids" : "", kind, id, rowner, rkey, mod->id);
        record_attributed_conflict(RM_CONFLICT_CONTENT_CLAIM, d, id, k, rowner, mod, rkey);
        set_error("content id %s 0x%x is reserved by mapping%s for owner %s (key %s)", kind, id,
                  rlegacy ? " legacy_ids" : "", rowner, rkey);
        return 0;
    }
    if (content_claim_add(mod, (uint8_t)k, id) != 0) return 0;
    return 1;
}
// 0 = allocated (written to *out), -1 = invalid/exhausted (error set).
int rm_host_content_alloc(RmMod *mod, const char *kind, uint32_t first, uint32_t last, uint32_t *out) {
    uint32_t lo = 0, hi = 0;
    int k = content_kind(kind, &lo, &hi);
    if (!mod || !k || !out) { set_error("content alloc: %s", !k ? "unknown kind" : "invalid args"); return -1; }
    if (first < lo) first = lo;
    if (last > hi) last = hi;
    if (first > last) { set_error("content alloc %s: empty range %u..%u", kind, first, last); return -1; }
    // last may be UINT32_MAX: stop at last before incrementing so the loop cannot wrap.
    for (uint32_t id = first;; id++) {
        // Auto-allocation skips live claims and mapping-reserved IDs (even the entry's own reserved IDs).
        if (!content_claim_used((uint8_t)k, id, NULL) && !identity_id_reserved((uint8_t)k, id)) {
            if (content_claim_add(mod, (uint8_t)k, id) != 0) return -1;
            *out = id;
            return 0;
        }
        if (id == last) break;
    }
    set_error("content alloc %s: range 0x%x..0x%x exhausted", kind, first, last);
    return -1;
}
// Release all claims owned by a mod (rollback / unload).
void rm_host_claims_release(RmMod *mod) {
    pthread_mutex_lock(&report_mu);
    int w = 0;
    for (int i = 0; i < H->nclaims; i++) {
        if (H->claims[i].owner == mod) { free(H->claims[i].json); continue; }
        H->claims[w++] = H->claims[i];
    }
    H->nclaims = w;
    pthread_mutex_unlock(&report_mu);
}
int rm_host_guest_exec(RmMod *mod, uint32_t addr, const uint32_t *args, int nargs, uint32_t *out) {
    (void)mod;
    Cpu *cur = guest_current();
    if (!cur) { set_error("guest_exec: only callable from a hook/event/action on the game thread"); return -1; }
    pthread_mutex_lock(&g_guest_arena_lock);
    RmGuestBlock *b = guest_block_at(addr);
    uint32_t lo = b ? b->addr : 0, hi = b ? b->addr + b->size : 0;
    pthread_mutex_unlock(&g_guest_arena_lock);
    if (!b) { set_error("guest_exec: %08x is not inside a guest_alloc block (use guest_alloc + guest_write_bytes)", addr); return -1; }
    if (!kernel_mapped(lo, hi - lo)) { set_error("guest_exec: guest block is not mapped"); return -1; }
    Cpu tmp = *cur;
    if (guest_prepare_call(cur, &tmp, args, nargs) != 0) return -1;
    tmp.r[14] = 0xFFFFFFFEu;  // even return sentinel: the interpreter stops when bx lr reaches it
    tmp.pc = addr;
    interp_add_range(lo, hi);
    guest_run(&tmp, 1);
    if (out) *out = tmp.r[0];
    return 0;
}

int rm_host_guest_scan(RmMod *mod, const void *pat, int plen, uint32_t start, uint32_t size, uint32_t *out, int max) {
    (void)mod;
    if (!pat || plen < 1 || plen > 64 || size == 0 || size > 0x10000000u || !out || max < 1) {
        set_error("guest_scan: pattern 1..64 bytes, size 1..256MiB, result buffer required");
        return -1;
    }
    uint64_t end = (uint64_t)start + size;
    if (end > 0x100000000ull) end = 0x100000000ull;
    int n = 0;
    for (uint64_t page = start & ~0xFFFull; page < end && n < max; page += 0x1000) {
        uint32_t pg = (uint32_t)page;
        if (!kernel_mapped(pg, 0x1000)) continue;
        uint32_t s = pg < start ? start : pg;
        uint32_t e = (uint32_t)(page + 0x1000 < end ? page + 0x1000 : end);
        for (uint32_t a = s; a + (uint32_t)plen <= e && n < max; a++)
            if (memcmp(G2H(a), pat, (size_t)plen) == 0) out[n++] = a;
    }
    return n;
}

// ---- managed data patches: layered three-way merge relative to the original bytes.
// A later patch may overlap an earlier one when its changes do not collide: bytes equal to the original byte in a
// later patch are "left alone" (the earlier change is kept), bytes equal to the current effective value agree, and
// only a byte changed to a third value is a real conflict (first writer kept, patch rejected as a whole, recorded as
// RM_CONFLICT_PATCH_BYTES). Non-overlap and identical bytes already merged before. Removing a layer recomputes the
// effective bytes from the original bytes + the remaining layers' changed bytes.
// Code patches are refused in Phase 2a (hooking the function entry via rm.hook(addr, ...) is the supported path).
static int patch_addr_in_code(uint32_t addr) {
    for (int i = 0; i < 2; i++) {
        Module *m = &g_modules[i];
        if (!m->base || !m->text_size) continue;
        uint32_t lo = m->base + m->text_off, hi = lo + m->text_size;
        if (addr >= lo && addr < hi) return 1;
    }
    return 0;
}

static int patch_orig_find(uint32_t addr, uint8_t *orig) {
    for (int i = 0; i < H->npatch_orig; i++)
        if (H->patch_orig[i].addr == addr) {
            if (orig) *orig = H->patch_orig[i].orig;
            return 1;
        }
    return 0;
}

// The earliest active layer whose byte actually changes the original byte; a byte equal to the original is an
// untouched byte (diff3), so an earlier layer's change on it stays visible.
static const RmPatch *patch_effective_layer(uint32_t addr, uint8_t *val) {
    const RmPatch *best = NULL;
    uint64_t best_seq = UINT64_MAX;
    uint8_t orig = 0;
    int have_orig = patch_orig_find(addr, &orig);
    for (int i = 0; i < H->npatches; i++) {
        RmPatch *p = H->patches[i];
        if (!p->active || addr < p->addr || addr >= p->addr + (uint32_t)p->len) continue;
        uint8_t b = p->bytes[addr - p->addr];
        if (have_orig && b == orig) continue;  // (layer leaves the original byte alone)
        if (p->seq < best_seq) {
            best_seq = p->seq;
            best = p;
            if (val) *val = b;
        }
    }
    return best;
}

static int patch_effective(uint32_t addr, uint8_t *val) {
    return patch_effective_layer(addr, val) != NULL;
}

static void patch_recompute(void) {
    for (int i = 0; i < H->npatch_orig; i++) {
        uint32_t a = H->patch_orig[i].addr;
        uint8_t v;
        ST8(a, patch_effective(a, &v) ? v : H->patch_orig[i].orig);
    }
}

int rm_host_patch_add(RmMod *mod, uint32_t addr, const void *bytes, int len, const char *label, int *out_handle) {
    if (!mod || !bytes || len < 1 || len > RM_MAX_PATCH_LEN) { set_error("patch_add: 1..64 bytes required"); return -1; }
    if ((uint64_t)addr + (uint64_t)len > 0x100000000ull) { set_error("patch_add: address range overflows"); return -1; }
    if (!kernel_mapped(addr, (uint32_t)len)) { set_error("patch_add: guest address %08x..%08x is not mapped", addr, addr + (uint32_t)len); return -1; }
    int is_code = patch_addr_in_code(addr);
    uint32_t code_entry = 0, code_end = 0;
    if (is_code) {
        uint32_t next = 0;
        code_entry = dispatch_function_at(addr, &next);
        if (!code_entry) { set_error("patch_add: no recompiled function entry holds %08x", addr); return -1; }
        Module *m = &g_modules[addr >= SDK_BASE ? 1 : 0];
        code_end = next ? next : m->base + m->text_off + m->text_size;
        if ((uint64_t)addr + (uint64_t)len > code_end) { set_error("patch_add: code patch spans more than one function (%08x..%08x)", addr, code_end); return -1; }
    }
    const uint8_t *nb = (const uint8_t *)bytes;
    int kept = 0;  // bytes left to an earlier layer because this patch keeps the original byte there
    for (int i = 0; i < len; i++) {
        uint32_t a = addr + (uint32_t)i;
        uint8_t eff = 0, orig = 0;
        const RmPatch *layer = patch_effective_layer(a, &eff);
        if (layer) {
            if (!patch_orig_find(a, &orig)) orig = eff;  // (every accepted layer records its original bytes)
        } else {
            orig = eff = LD8(a);  // (no earlier change here)
        }
        if (nb[i] == eff) continue;  // agrees with what is already there (or a new change where eff == orig)
        if (eff == orig) continue;   // no earlier change on this byte: this patch changes it
        if (nb[i] == orig) {         // diff3: this patch leaves the original byte here; keep the earlier change
            kept++;
            continue;
        }
        // A real conflict: this patch changes a byte that an earlier layer already changed to a third value.
        char d[240];
        const char *owner = layer && layer->mod ? layer->mod->id : "?";
        snprintf(d, sizeof d, "patch conflict at %08x: original %02x, %s has %02x, %s wants %02x; first writer kept",
                 a, orig, owner, eff, mod->id, nb[i]);
        record_conflict(RM_CONFLICT_PATCH_BYTES, d, a, layer ? layer->mod : NULL, mod, 0);
        set_error("patch conflict at %08x: original %02x, another mod has %02x (wanted %02x); first writer kept", a, orig, eff,
                  nb[i]);
        return -1;
    }
    if (kept) LOG("[rm] patch merge: %s overlaps an earlier patch at %08x..%08x and leaves %d byte(s) to it\n", mod->id, addr,
                  addr + (uint32_t)len - 1, kept);
    int slot = H->npatches;
    for (int i = 0; i < len; i++) {
        uint32_t a = addr + (uint32_t)i;
        uint8_t orig;
        if (!patch_orig_find(a, &orig)) {
            orig = LD8(a);
            RmPatchOrig *po = vec_grow_contig((void **)&H->patch_orig, &H->npatch_orig, &H->cap_patch_orig, sizeof *po);
            if (!po) return -1;
            po->addr = a;
            po->orig = orig;
            H->npatch_orig++;
        }
    }
    pthread_mutex_lock(&report_mu);
    RmPatch *p = vec_new((void ***)&H->patches, &H->npatches, &H->cap_patches, sizeof *p);
    if (!p) { pthread_mutex_unlock(&report_mu); return -1; }
    p->active = 1;
    p->mod = mod;
    p->addr = addr;
    p->len = len;
    memcpy(p->bytes, nb, (size_t)len);
    snprintf(p->label, sizeof p->label, "%.47s", label ? label : "");
    p->seq = ++H->next_seq;
    patch_recompute();  // (layered three-way merge: the new layer must not overwrite bytes another layer changed)
    if (is_code) {
        int r = dispatch_interpret(code_entry, code_end);
        if (r < 0) {
            p->active = 0;
            pthread_mutex_unlock(&report_mu);
            patch_recompute();
            set_error("patch_add: cannot switch %08x to the interpreter for this code patch", code_entry);
            return -1;
        }
    }
    pthread_mutex_unlock(&report_mu);
    if (out_handle) *out_handle = slot + 1;
    return 0;
}

int rm_host_patch_remove(RmMod *mod, int handle) {
    if (handle < 1 || handle > H->npatches) { set_error("invalid patch handle"); return -1; }
    RmPatch *p = H->patches[handle - 1];
    if (!p->active || p->mod != mod) { set_error("invalid patch handle"); return -1; }
    report_deactivate(&p->active);
    patch_recompute();
    return 0;
}

static void remove_mod_patches(RmMod *mod) {
    int any = 0;
    for (int i = 0; i < H->npatches; i++)
        if (H->patches[i]->active && H->patches[i]->mod == mod) { report_deactivate(&H->patches[i]->active); any = 1; }
    if (any) patch_recompute();
}

int runtime_mods_patch_count(void) {
    int n = 0;
    for (int i = 0; i < H->npatches; i++) if (H->patches[i]->active) n++;
    return n;
}

// ----------------------------------------------------------------------------- loaded-mod queries / B layer host API

uint32_t rm_host_game_base(void) {
    uint32_t base = 0x200000u;
    if (g_modules[0].base) base = g_modules[0].base + g_modules[0].text_off;
    return base;
}

int rm_host_mod_loaded(RmMod *mod, const char *id) {
    (void)mod;
    if (!id) return 0;
    for (int i = 0; i < H->nmods; i++)
        if (H->mods[i]->active && !strcmp(H->mods[i]->id, id)) return 1;
    return 0;
}

const char *rm_host_mod_version(RmMod *mod, const char *id) {
    (void)mod;
    for (int i = 0; i < H->nmods; i++)
        if (H->mods[i]->active && !strcmp(H->mods[i]->id, id ? id : "")) return H->mods[i]->version;
    return NULL;
}

static RmHostApi g_native_api;

static RmMod *native_api_mod(const RmHostApi *api) { return api && api->ctx ? (RmMod *)api->ctx : NULL; }

// ---- Native render/shader interface (rm_native_render_v1; runtime/mod_native_render.h) --------------------------
// GLSL transforms (renderer calls rm_render_transform_glsl from runtime/nvn/vulkan/exec.c) and NVN HLE route wrappers
// (dispatch.c hle_route_replace/restore). Handles/ownership are per mod; rollback/shutdown restores hooks and drops
// transforms in remove_mod_bits() -> rm_render_drop_owner().
typedef struct {
    RmMod *owner;
    void *user;
    RmShaderTransformFn fn;
    int handle;
    int active;
} RmRenderTransform;
typedef struct {
    RmMod *owner;
    char name[128];
    HostFn wrapper, original;
    int active;
} RmRenderRoute;
// Script shader actions (Lua/WASM): override the whole translated GLSL for a stage+code (or any code when code==0), or
// replace a byte substring (first / all). Applied in registration order before native rm_native_render_v1 callbacks.
#define RM_SHADER_MAX_SCRIPTS 16
#define RM_SHADER_PATCH_MAX (64u * 1024u)
typedef struct {
    RmMod *owner;
    int active, handle;
    uint32_t stage, code;  // code 0 = every shader of the stage
    int mode;              // 0 = override, 1 = patch
    int all;               // patch: replace every occurrence
    char *src;             // override source (NUL-terminated, src_len bytes)
    size_t src_len;
    char *old_text, *new_text;  // patch
    size_t old_len, new_len;
} RmShaderScript;
static pthread_mutex_t g_render_mu = PTHREAD_MUTEX_INITIALIZER;
static RmRenderTransform g_render_transforms[RM_RENDER_MAX_TRANSFORMS];
static RmRenderRoute g_render_routes[RM_RENDER_MAX_ROUTES];
static RmShaderScript g_shader_scripts[RM_SHADER_MAX_SCRIPTS];
static int g_render_next_handle = 1;
static int g_shader_next_handle = 1;
static RmRenderNvnArgsFn g_render_nvn_args_fn;
static RmRenderRouteHookFn g_render_route_hook_fn;
static RmRenderRouteRestoreFn g_render_route_restore_fn;
static RmRenderRouteLookupFn g_render_route_lookup_fn;
static RmRenderRouteRegisterFn g_render_route_register_fn;

void rm_render_bind_nvn_args(RmRenderNvnArgsFn fn) { __atomic_store_n(&g_render_nvn_args_fn, fn, __ATOMIC_RELEASE); }
void rm_render_bind_hooks(RmRenderRouteHookFn hook, RmRenderRouteRestoreFn restore, RmRenderRouteLookupFn lookup,
                          RmRenderRouteRegisterFn reg) {
    __atomic_store_n(&g_render_route_hook_fn, hook, __ATOMIC_RELEASE);
    __atomic_store_n(&g_render_route_restore_fn, restore, __ATOMIC_RELEASE);
    __atomic_store_n(&g_render_route_lookup_fn, lookup, __ATOMIC_RELEASE);
    __atomic_store_n(&g_render_route_register_fn, reg, __ATOMIC_RELEASE);
}

static void shader_script_free(RmShaderScript *s) {
    free(s->src); free(s->old_text); free(s->new_text);
    memset(s, 0, sizeof *s);
}

int rm_render_transform_glsl(uint32_t stage, uint32_t code_addr, uint64_t code_hash, const char *source, uint32_t len,
                             char **out, uint32_t *out_len) {
    if (!source || !out || !out_len) return -1;
    RmRenderTransform snap[RM_RENDER_MAX_TRANSFORMS];
    RmShaderScript scripts[RM_SHADER_MAX_SCRIPTS];
    int ns = 0, nn = 0;
    pthread_mutex_lock(&g_render_mu);
    for (int i = 0; i < RM_SHADER_MAX_SCRIPTS; i++)
        if (g_shader_scripts[i].active) scripts[ns++] = g_shader_scripts[i];
    for (int i = 0; i < RM_RENDER_MAX_TRANSFORMS; i++)
        if (g_render_transforms[i].active) snap[nn++] = g_render_transforms[i];
    pthread_mutex_unlock(&g_render_mu);
    if (!ns && !nn) return 0;
    uint32_t cap = RM_SHADER_TRANSFORM_CAP;
    if ((uint64_t)len + 1 > cap) return -1;
    char *a = malloc(cap), *b = malloc(cap);
    if (!a || !b) { free(a); free(b); return -1; }
    memcpy(a, source, len);
    a[len] = 0;
    char *cur = a, *next = b;
    uint32_t cur_len = len;
    int changed = 0;
    // 1) Script actions (registration order): whole-source overrides and substring patches.
    for (int i = 0; i < ns; i++) {
        RmShaderScript *s = &scripts[i];
        if (s->stage != stage) continue;
        if (s->code && s->code != code_addr) continue;
        if (s->mode == 0) {  // override
            if (s->src_len + 1 > cap) {
                LOG("[shader] script override #%d (mod %s): stage %u code %08x too large (%zu bytes)\n", s->handle,
                    s->owner ? s->owner->id : "?", stage, code_addr, s->src_len);
                continue;
            }
            memcpy(next, s->src, s->src_len);
            next[s->src_len] = 0;
            char *swap = cur; cur = next; next = swap;
            cur_len = (uint32_t)s->src_len;
            changed = 1;
            LOG("[shader] mod script override: stage %u code %08x -> %u bytes\n", stage, code_addr, cur_len);
        } else {  // patch(es)
            uint32_t o = 0;
            int count = 0;
            int truncated = 0;
            for (uint32_t p = 0; p < cur_len;) {
                if (!truncated && p + s->old_len <= cur_len && !memcmp(cur + p, s->old_text, s->old_len)) {
                    if ((uint64_t)o + s->new_len + 1 > cap) { truncated = 1; }
                    else {
                        if (s->new_len) memcpy(next + o, s->new_text, s->new_len);
                        o += (uint32_t)s->new_len;
                        p += (uint32_t)s->old_len;
                        count++;
                        if (!s->all) {
                            uint32_t rest = cur_len - p;
                            if ((uint64_t)o + rest >= cap) { truncated = 1; break; }
                            memcpy(next + o, cur + p, rest);
                            o += rest;
                            p = cur_len;
                            break;
                        }
                        continue;
                    }
                }
                if ((uint64_t)o + 1 >= cap) { truncated = 1; break; }
                next[o++] = cur[p++];
            }
            if (truncated) {
                LOG("[shader] script patch #%d (mod %s): stage %u code %08x exceeds %u bytes, ignored\n", s->handle,
                    s->owner ? s->owner->id : "?", stage, code_addr, cap);
                continue;
            }
            if (!count) continue;
            next[o] = 0;
            char *swap = cur; cur = next; next = swap;
            cur_len = o;
            changed = 1;
            LOG("[shader] mod script patch: stage %u code %08x (%d occurrence%s, %u bytes)\n", stage, code_addr, count,
                count == 1 ? "" : "s", cur_len);
        }
    }
    // 2) Native callbacks (rm_native_render_v1 shader_transform_add), in registration order.
    for (int i = 0; i < nn; i++) {
        memcpy(next, cur, (size_t)cur_len + 1);
        uint32_t r = snap[i].fn(snap[i].user, stage, code_addr, code_hash, next, cur_len, cap);
        if (r == 0) continue;
        if (r >= cap) {
            LOG("[render] shader transform #%d (mod %s) failed: stage %u code %08x returned %u (cap %u), kept previous source\n",
                snap[i].handle, snap[i].owner ? snap[i].owner->id : "?", stage, code_addr, r, cap);
            continue;
        }
        next[r] = 0;
        char *swap = cur; cur = next; next = swap;
        cur_len = r;
        changed = 1;
    }
    if (!changed) { free(a); free(b); return 0; }
    if (nn) LOG("[shader] mod GLSL transform: stage %u code %08x hash %016llx -> %u bytes\n", stage, code_addr,
                (unsigned long long)code_hash, cur_len);
    char *other = (cur == a) ? b : a;
    free(other);
    *out = cur;
    *out_len = cur_len;
    return 1;
}

static int shader_script_add(const RmHostApi *api, int stage, uint32_t code, int mode, const void *src, int src_len,
                             const void *old_text, int old_len, const void *new_text, int new_len, int all) {
    RmMod *m = native_api_mod(api);
    if (!m) { set_error("shader: script override/patch needs a mod"); return -1; }
    if (stage != RM_SHADER_VERTEX && stage != RM_SHADER_FRAGMENT && stage != RM_SHADER_COMPUTE) {
        set_error("shader: stage must be 0 (vertex), 1 (fragment) or 5 (compute)");
        return -1;
    }
    if (mode == 0) {
        if (!src || src_len < 1 || src_len >= RM_SHADER_TRANSFORM_CAP) { set_error("shader_override: source 1..%u bytes required", RM_SHADER_TRANSFORM_CAP - 1); return -1; }
    } else {
        if (!old_text || old_len < 1 || old_len > (int)RM_SHADER_PATCH_MAX) { set_error("shader_patch: old text 1..%u bytes required", RM_SHADER_PATCH_MAX); return -1; }
        if (new_len < 0 || new_len > (int)RM_SHADER_PATCH_MAX) { set_error("shader_patch: new text 0..%u bytes", RM_SHADER_PATCH_MAX); return -1; }
    }
    char *csrc = NULL, *cold = NULL, *cnew = NULL;
    if (mode == 0) { csrc = malloc((size_t)src_len + 1); if (!csrc) goto oom; memcpy(csrc, src, (size_t)src_len); csrc[src_len] = 0; }
    else {
        cold = malloc((size_t)old_len + 1); cnew = malloc((size_t)new_len + 1);
        if (!cold || !cnew) goto oom;
        memcpy(cold, old_text, (size_t)old_len); cold[old_len] = 0;
        if (new_len) memcpy(cnew, new_text, (size_t)new_len);
        cnew[new_len] = 0;
    }
    int handle = -1;
    pthread_mutex_lock(&g_render_mu);
    for (int i = 0; i < RM_SHADER_MAX_SCRIPTS; i++) {
        if (g_shader_scripts[i].active) continue;
        RmShaderScript *s = &g_shader_scripts[i];
        handle = g_shader_next_handle++;
        if (g_shader_next_handle <= 0) g_shader_next_handle = 1;
        memset(s, 0, sizeof *s);
        s->owner = m; s->active = 1; s->handle = handle; s->stage = (uint32_t)stage; s->code = code;
        s->mode = mode; s->all = all ? 1 : 0;
        s->src = csrc; s->src_len = (size_t)src_len;
        s->old_text = cold; s->old_len = (size_t)old_len;
        s->new_text = cnew; s->new_len = (size_t)new_len;
        break;
    }
    pthread_mutex_unlock(&g_render_mu);
    if (handle < 0) { free(csrc); free(cold); free(cnew); set_error("shader: too many script shader actions (max %d)", RM_SHADER_MAX_SCRIPTS); return -1; }
    return handle;
oom:
    free(csrc); free(cold); free(cnew);
    set_error("shader: out of memory");
    return -1;
}

int rm_host_shader_override(RmMod *mod, int stage, uint32_t code_addr, const void *source, int source_len) {
    (void)mod;
    // Calls through the same registry as the Lua/WASM wrappers need an api context for ownership; expose a direct path:
    // (mod passed explicitly instead of api; shader_script_add_owner below is the common implementation).
    RmMod *m = mod;
    if (!m) { set_error("shader_override: mod required"); return -1; }
    if (stage != RM_SHADER_VERTEX && stage != RM_SHADER_FRAGMENT && stage != RM_SHADER_COMPUTE) { set_error("shader: invalid stage"); return -1; }
    if (!source || source_len < 1 || source_len >= (int)RM_SHADER_TRANSFORM_CAP) { set_error("shader_override: source 1..%u bytes required", RM_SHADER_TRANSFORM_CAP - 1); return -1; }
    char *csrc = malloc((size_t)source_len + 1);
    if (!csrc) { set_error("shader_override: out of memory"); return -1; }
    memcpy(csrc, source, (size_t)source_len); csrc[source_len] = 0;
    int handle = -1;
    pthread_mutex_lock(&g_render_mu);
    for (int i = 0; i < RM_SHADER_MAX_SCRIPTS; i++) {
        if (g_shader_scripts[i].active) continue;
        handle = g_shader_next_handle++;
        if (g_shader_next_handle <= 0) g_shader_next_handle = 1;
        memset(&g_shader_scripts[i], 0, sizeof g_shader_scripts[i]);
        RmShaderScript *s = &g_shader_scripts[i];
        s->owner = m; s->active = 1; s->handle = handle; s->stage = (uint32_t)stage; s->code = code_addr; s->mode = 0;
        s->src = csrc; s->src_len = (size_t)source_len;
        break;
    }
    pthread_mutex_unlock(&g_render_mu);
    if (handle < 0) { free(csrc); set_error("shader: too many script shader actions (max %d)", RM_SHADER_MAX_SCRIPTS); return -1; }
    return handle;
}

int rm_host_shader_patch(RmMod *mod, int stage, uint32_t code_addr, const void *old_text, int old_len,
                         const void *new_text, int new_len, int all) {
    RmMod *m = mod;
    if (!m) { set_error("shader_patch: mod required"); return -1; }
    if (stage != RM_SHADER_VERTEX && stage != RM_SHADER_FRAGMENT && stage != RM_SHADER_COMPUTE) { set_error("shader: invalid stage"); return -1; }
    if (!old_text || old_len < 1 || old_len > (int)RM_SHADER_PATCH_MAX) { set_error("shader_patch: old text 1..%u bytes required", RM_SHADER_PATCH_MAX); return -1; }
    if (!new_text || new_len < 0 || new_len > (int)RM_SHADER_PATCH_MAX) { set_error("shader_patch: new text 0..%u bytes", RM_SHADER_PATCH_MAX); return -1; }
    char *cold = malloc((size_t)old_len + 1), *cnew = malloc((size_t)new_len + 1);
    if (!cold || !cnew) { free(cold); free(cnew); set_error("shader_patch: out of memory"); return -1; }
    memcpy(cold, old_text, (size_t)old_len); cold[old_len] = 0;
    memcpy(cnew, new_text, (size_t)new_len); cnew[new_len] = 0;
    int handle = -1;
    pthread_mutex_lock(&g_render_mu);
    for (int i = 0; i < RM_SHADER_MAX_SCRIPTS; i++) {
        if (g_shader_scripts[i].active) continue;
        handle = g_shader_next_handle++;
        if (g_shader_next_handle <= 0) g_shader_next_handle = 1;
        memset(&g_shader_scripts[i], 0, sizeof g_shader_scripts[i]);
        RmShaderScript *s = &g_shader_scripts[i];
        s->owner = m; s->active = 1; s->handle = handle; s->stage = (uint32_t)stage; s->code = code_addr; s->mode = 1;
        s->all = all ? 1 : 0;
        s->old_text = cold; s->old_len = (size_t)old_len;
        s->new_text = cnew; s->new_len = (size_t)new_len;
        break;
    }
    pthread_mutex_unlock(&g_render_mu);
    if (handle < 0) { free(cold); free(cnew); set_error("shader: too many script shader actions (max %d)", RM_SHADER_MAX_SCRIPTS); return -1; }
    return handle;
}

int rm_host_shader_clear(RmMod *mod, int handle) {
    RmMod *m = mod;
    if (!m || handle <= 0) return -1;
    int r = -1;
    RmShaderScript removed;
    memset(&removed, 0, sizeof removed);
    pthread_mutex_lock(&g_render_mu);
    for (int i = 0; i < RM_SHADER_MAX_SCRIPTS; i++) {
        RmShaderScript *s = &g_shader_scripts[i];
        if (!s->active || s->handle != handle) continue;
        if (s->owner != m) { set_error("shader_clear: action %d belongs to another mod", handle); break; }
        removed = *s;
        memset(s, 0, sizeof *s);
        r = 0;
        break;
    }
    pthread_mutex_unlock(&g_render_mu);
    if (r == 0) shader_script_free(&removed);
    else if (!strstr(rm_host_last_error(), "belongs")) set_error("shader_clear: unknown shader action %d", handle);
    return r;
}

void rm_shader_script_drop_owner(RmMod *m) {
    if (!m) return;
    RmShaderScript removed[RM_SHADER_MAX_SCRIPTS];
    int nr = 0;
    pthread_mutex_lock(&g_render_mu);
    for (int i = 0; i < RM_SHADER_MAX_SCRIPTS; i++) {
        if (g_shader_scripts[i].active && g_shader_scripts[i].owner == m) {
            removed[nr++] = g_shader_scripts[i];
            memset(&g_shader_scripts[i], 0, sizeof g_shader_scripts[i]);
        }
    }
    pthread_mutex_unlock(&g_render_mu);
    for (int i = 0; i < nr; i++) shader_script_free(&removed[i]);
}

static int render_transform_add(const RmHostApi *api, void *user, RmShaderTransformFn fn) {
    RmMod *m = native_api_mod(api);
    if (!m || !fn) { set_error("render: shader transform needs a native mod and callback"); return -1; }
    int handle = -1;
    pthread_mutex_lock(&g_render_mu);
    for (int i = 0; i < RM_RENDER_MAX_TRANSFORMS; i++) {
        if (g_render_transforms[i].active) continue;
        handle = g_render_next_handle++;
        if (g_render_next_handle <= 0) g_render_next_handle = 1;
        g_render_transforms[i] = (RmRenderTransform){m, user, fn, handle, 1};
        break;
    }
    pthread_mutex_unlock(&g_render_mu);
    if (handle < 0) set_error("render: too many shader transforms (max %d)", RM_RENDER_MAX_TRANSFORMS);
    return handle;
}

static int render_transform_remove(const RmHostApi *api, int handle) {
    RmMod *m = native_api_mod(api);
    if (!m || handle <= 0) return -1;
    int r = -1;
    pthread_mutex_lock(&g_render_mu);
    for (int i = 0; i < RM_RENDER_MAX_TRANSFORMS; i++) {
        if (g_render_transforms[i].active && g_render_transforms[i].handle == handle) {
            if (g_render_transforms[i].owner != m) { set_error("render: shader transform %d belongs to another mod", handle); break; }
            g_render_transforms[i].active = 0;
            r = 0;
            break;
        }
    }
    pthread_mutex_unlock(&g_render_mu);
    if (r < 0 && !strstr(rm_host_last_error(), "belongs")) set_error("render: unknown shader transform %d", handle);
    return r;
}

static int render_route_hook(const RmHostApi *api, const char *route, RmNvnWrapperFn wrapper, RmNvnWrapperFn *original) {
    RmMod *m = native_api_mod(api);
    if (!m || !route || !wrapper || !original) { set_error("render: route_hook needs a native mod, route, wrapper and original"); return -1; }
    if (strncmp(route, "nvn", 3) || strlen(route) >= sizeof g_render_routes[0].name) {
        set_error("render: route_hook only wraps existing NVN HLE routes (nvn...)");
        return -1;
    }
    pthread_mutex_lock(&g_render_mu);
    int slot = -1;
    for (int i = 0; i < RM_RENDER_MAX_ROUTES; i++) {
        if (g_render_routes[i].active && g_render_routes[i].owner == m && !strcmp(g_render_routes[i].name, route)) {
            pthread_mutex_unlock(&g_render_mu);
            set_error("render: route %s is already hooked by this mod", route);
            return -1;
        }
        if (!g_render_routes[i].active && slot < 0) slot = i;
    }
    if (slot < 0) {
        pthread_mutex_unlock(&g_render_mu);
        set_error("render: too many NVN route hooks (max %d)", RM_RENDER_MAX_ROUTES);
        return -1;
    }
    RmRenderRouteHookFn hook_fn = __atomic_load_n(&g_render_route_hook_fn, __ATOMIC_ACQUIRE);
    RmRenderRouteLookupFn lookup_fn = __atomic_load_n(&g_render_route_lookup_fn, __ATOMIC_ACQUIRE);
    RmRenderRouteRegisterFn reg_fn = __atomic_load_n(&g_render_route_register_fn, __ATOMIC_ACQUIRE);
    RmRenderFn prev = NULL;
    int hooked = hook_fn ? hook_fn(route, wrapper, &prev) : -1;
    if (hooked != 0 || !prev) {
        // NVN routes are resolved lazily by the game's nvnDeviceGetProcAddress()/nvnBootstrapLoader(), after mods
        // init. Register the route now with our wrapper; when the game resolves it, hle_register() returns this slot
        // and the wrapper receives the original host implementation directly. Otherwise reject unknown routes.
        RmRenderFn impl = lookup_fn ? lookup_fn(route) : NULL;
        if (!impl || !reg_fn || !reg_fn(route, wrapper)) {
            pthread_mutex_unlock(&g_render_mu);
            set_error("render: NVN route %s is not available on this host", route);
            return -1;
        }
        prev = impl;
    }
    g_render_routes[slot].owner = m;
    snprintf(g_render_routes[slot].name, sizeof g_render_routes[slot].name, "%s", route);
    g_render_routes[slot].wrapper = (HostFn)wrapper;
    g_render_routes[slot].original = (HostFn)prev;
    g_render_routes[slot].active = 1;
    *original = (RmNvnWrapperFn)prev;
    pthread_mutex_unlock(&g_render_mu);
    LOG("[render] mod %s hooked NVN route %s\n", m->id, route);
    return 0;
}

static int render_route_unhook(const RmHostApi *api, const char *route) {
    RmMod *m = native_api_mod(api);
    if (!m || !route) return -1;
    int r = -1;
    pthread_mutex_lock(&g_render_mu);
    for (int i = 0; i < RM_RENDER_MAX_ROUTES; i++) {
        RmRenderRoute *h = &g_render_routes[i];
        if (!h->active || h->owner != m || strcmp(h->name, route)) continue;
        RmRenderRouteRestoreFn restore_fn = __atomic_load_n(&g_render_route_restore_fn, __ATOMIC_ACQUIRE);
        if (!restore_fn || restore_fn(route, (RmRenderFn)h->wrapper, (RmRenderFn)h->original) != 0) {
            set_error("render: route %s has another hook above this mod's (unhook in reverse order)", route);
        } else {
            h->active = 0;
            r = 0;
        }
        break;
    }
    pthread_mutex_unlock(&g_render_mu);
    if (r < 0 && !rm_host_last_error()[0]) set_error("render: route %s is not hooked by this mod", route);
    return r;
}

void rm_render_drop_owner(RmMod *m) {
    if (!m) return;
    pthread_mutex_lock(&g_render_mu);
    for (int i = 0; i < RM_RENDER_MAX_TRANSFORMS; i++)
        if (g_render_transforms[i].active && g_render_transforms[i].owner == m) g_render_transforms[i].active = 0;
    RmShaderScript drop[RM_SHADER_MAX_SCRIPTS];
    int ndrop = 0;
    for (int i = 0; i < RM_SHADER_MAX_SCRIPTS; i++)
        if (g_shader_scripts[i].active && g_shader_scripts[i].owner == m) { drop[ndrop++] = g_shader_scripts[i]; memset(&g_shader_scripts[i], 0, sizeof g_shader_scripts[i]); }
    for (int i = RM_RENDER_MAX_ROUTES - 1; i >= 0; i--) {
        RmRenderRoute *h = &g_render_routes[i];
        if (!h->active || h->owner != m) continue;
        RmRenderRouteRestoreFn restore_fn = __atomic_load_n(&g_render_route_restore_fn, __ATOMIC_ACQUIRE);
        if (!restore_fn || restore_fn(h->name, (RmRenderFn)h->wrapper, (RmRenderFn)h->original) != 0)
            LOG("[render] mod %s: could not restore NVN route %s (another hook is above it)\n", m->id, h->name);
        h->active = 0;
    }
    pthread_mutex_unlock(&g_render_mu);
    for (int i = 0; i < ndrop; i++) shader_script_free(&drop[i]);
}

static int render_nvn_args(void *cpu, const char *sig, uint64_t *x, float *f) {
    RmRenderNvnArgsFn fn = __atomic_load_n(&g_render_nvn_args_fn, __ATOMIC_ACQUIRE);
    if (!fn || !cpu || !sig || !x || !f) return -1;
    struct { uint64_t x[16]; float f[8]; } a;
    memset(&a, 0, sizeof a);
    fn(cpu, sig, &a);
    memcpy(x, a.x, sizeof a.x);
    memcpy(f, a.f, sizeof a.f);
    return 0;
}
static uint32_t render_arg_u32(void *cpu, unsigned index) {
    return cpu && index < 16 ? ((Cpu *)cpu)->r[index] : 0;
}
static float render_arg_f32(void *cpu, unsigned index) {
    return cpu && index < 64 ? ((Cpu *)cpu)->v.f[index] : 0.0f;
}
static void render_ret_u32(void *cpu, uint32_t value) { if (cpu) ((Cpu *)cpu)->r[0] = value; }
static void render_ret_u64(void *cpu, uint64_t value) {
    if (!cpu) return;
    ((Cpu *)cpu)->r[0] = (uint32_t)value;
    ((Cpu *)cpu)->r[1] = (uint32_t)(value >> 32);
}
static void render_ret_f32(void *cpu, float value) { if (cpu) ((Cpu *)cpu)->v.f[0] = value; }

static const RmNativeRenderV1 g_render_api = {
    sizeof g_render_api,
    RM_RENDER_API_VERSION,
    render_transform_add,
    render_transform_remove,
    render_route_hook,
    render_route_unhook,
    render_nvn_args,
    render_arg_u32,
    render_arg_f32,
    render_ret_u32,
    render_ret_u64,
    render_ret_f32,
};
RM_NATIVE_EXPORT const RmNativeRenderV1 *rm_native_render_v1(void) { return &g_render_api; }

// ---- Native LDN/virtual-network UDP interface (rm_native_net_ldn_v1; mod_native_net.h) -------------------------
// GU 1.4.0. Match the three seat sources in hle/quest_party_identity.h
// and the active-session checks in hle/quest_live_join.h. Neither the
// network host nor a character save slot identifies the local hunter.
typedef struct {
    uint32_t quest, game, players, select, net, link, ctx;
} RmPartyRoots;

static bool party_object(uint32_t p, uint32_t bytes) {
    return p >= 0x08000000u && !(p & 3u) && p <= 0xefffffffu - bytes && kernel_mapped(p, bytes);
}

static bool party_roots(uint32_t base, RmPartyRoots *r) {
    if (base > UINT32_MAX - 0x21267d8u ||
        !kernel_mapped(base + 0x1885b58u, 4) || !kernel_mapped(base + 0x188ad90u, 4) ||
        !kernel_mapped(base + 0x188ae38u, 4) || !kernel_mapped(base + 0x188ca48u, 4) ||
        !kernel_mapped(base + 0x21267d4u, 4)) return false;
    r->quest = LD32(base + 0x188ad90u);
    r->game = LD32(base + 0x188ca48u);
    r->players = LD32(base + 0x1885b58u);
    r->select = LD32(base + 0x188ae38u);
    r->net = LD32(base + 0x21267d4u);
    if (!party_object(r->quest, 5471) || !party_object(r->game, 80) ||
        !party_object(r->players, 44) || !party_object(r->select, 3456) ||
        !party_object(r->net, 524)) return false;
    r->link = LD32(r->net + 520);
    if (!party_object(r->link, 12)) return false;
    r->ctx = LD32(r->link + 8);
    return party_object(r->ctx, 16848);
}

static bool party_session(const RmPartyRoots *r, uint32_t quest, unsigned me) {
    // Unlike constructing a live-join actor, this read-only observation
    // does not require the periodic quest timer correction (+50) to be idle.
    return me < 4 && quest && quest <= 9999999u && LD32(r->quest + 224) == quest &&
        LD8(r->quest + 80) == 2 && !LD8(r->quest + 82) && !LD8(r->quest + 85) &&
        !LD8(r->quest + 5470) && LD8(r->game + 76) == 255 &&
        LD8(r->game + 72) != 255 && LD8(r->game + 73) != 255 &&
        LD32(r->game + 48) == me && LD32(r->select + 3452) == me && LD32(r->ctx + 16844) == me;
}

int rm_host_quest_party(RmMod *mod, RmQuestPartyV1 *out) {
    if (!mod || !out || out->size != sizeof *out) {
        set_error("quest_party: expected RmQuestPartyV1");
        return -1;
    }
    if (!guest_current()) {
        set_error("quest_party: query from a game-thread callback");
        return -1;
    }
    RmPartyRoots r;
    unsigned pending;
    uint32_t base = rm_host_game_base();
    if (!rm_ldn_quest_state(&pending) || !party_roots(base, &r)) return 1;
    unsigned me = LD32(r.game + 48);
    uint32_t quest = LD32(r.quest + 224);
    if (!party_session(&r, quest, me)) return 1;

    RmQuestPartyV1 snap = {.size = sizeof snap, .quest_id = quest, .local_seat = me};
    uint32_t equipment[4] = {0};
    for (unsigned i = 0; i < 4; i++) {
        if (!LD8(r.ctx + 12336 + 296 * i)) continue;
        uint32_t id = LD32(r.ctx + 12236 + 296 * i);
        if (!id) return 1;
        for (unsigned j = 0; j < i; j++) if (id == snap.members[j].member_id) return 1;
        RmQuestMemberV1 *m = &snap.members[i];
        m->member_id = id;
        snap.connected_mask |= 1u << i;

        // During live join/area load there can be a network member but
        // no usable actor. Never publish the half-constructed guest object.
        if (pending & (1u << i)) continue;
        uint32_t a = LD32(r.players + 28 + 4 * i);
        if (!party_object(a, 0x13d8) || !LD8(a + 4) || !LD32(a + 240) ||
            LD8(a + 0x1054) == 255) continue;
        if ((LD32(a + 0x13cc) & 1) != (i == me)) return 1;
        for (unsigned j = 0; j < i; j++) if (a == snap.members[j].actor) return 1;
        uint32_t eq = LD32(a + 0x13c4);
        if (!party_object(eq, 1237) || LD8(eq + 1236) > 15) continue;
        equipment[i] = eq;
        m->actor = a;
        m->weapon = LD8(eq + 1236);
        m->area = LD8(a + 0x1054);
        m->alive = (int16_t)LD16(a + 0x13d6) > 0;
        snap.ready_mask |= 1u << i;
    }
    if (!(snap.ready_mask & (1u << me)) || snap.members[me].area != LD8(r.game + 73)) return 1;

    // Recheck connection and identity before copying anything to the
    // caller. A disconnect or a seat being repurposed invalidates the read.
    unsigned again;
    if (!rm_ldn_quest_state(&again) || pending != again ||
        LD32(base + 0x188ad90u) != r.quest || LD32(base + 0x188ca48u) != r.game ||
        LD32(base + 0x1885b58u) != r.players || LD32(base + 0x188ae38u) != r.select ||
        LD32(base + 0x21267d4u) != r.net || LD32(r.net + 520) != r.link ||
        LD32(r.link + 8) != r.ctx || !party_session(&r, quest, me)) return 1;
    for (unsigned i = 0; i < 4; i++) {
        const RmQuestMemberV1 *m = &snap.members[i];
        if (!!LD8(r.ctx + 12336 + 296 * i) != !!m->member_id ||
            (m->member_id && LD32(r.ctx + 12236 + 296 * i) != m->member_id)) return 1;
        if (m->actor && (LD32(r.players + 28 + 4 * i) != m->actor ||
            LD32(m->actor + 0x13c4) != equipment[i] || LD8(equipment[i] + 1236) != m->weapon ||
            LD8(m->actor + 0x1054) != m->area || (LD32(m->actor + 0x13cc) & 1) != (i == me))) return 1;
    }
    *out = snap;
    return 0;
}

RM_NATIVE_EXPORT int rm_native_quest_party_v1(const RmHostApi *api, RmQuestPartyV1 *out) {
    return rm_host_quest_party(native_api_mod(api), out);
}

RM_NATIVE_EXPORT int rm_native_net_ldn_status_v1(const RmHostApi *api, RmNetLdnStatusV1 *out) {
    return rm_host_net_ldn_status(native_api_mod(api), out);
}
static int nldn_open(const RmHostApi *api, int port, int *out_port) {
    RmMod *m = native_api_mod(api);
    if (!m) return -1;
    int h = rm_host_net_ldn_open(m, port, out_port);
    return h > 0 ? h : -1;
}
static int nldn_send(const RmHostApi *api, int handle, const void *data, int len) {
    RmMod *m = native_api_mod(api);
    return m ? rm_host_net_ldn_send(m, handle, data, len) : -1;
}
static int nldn_sendto(const RmHostApi *api, int handle, const char *ip, int port, const void *data, int len) {
    RmMod *m = native_api_mod(api);
    return m ? rm_host_net_ldn_sendto(m, handle, ip, port, data, len) : -1;
}
static int nldn_recv(const RmHostApi *api, int handle, void *buf, int max, char *from_ip, int ipsz, int *from_port) {
    RmMod *m = native_api_mod(api);
    return m ? rm_host_net_ldn_recv(m, handle, buf, max, from_ip, ipsz, from_port) : -2;
}
static int nldn_close(const RmHostApi *api, int handle) {
    RmMod *m = native_api_mod(api);
    return m ? rm_host_net_ldn_close(m, handle) : -1;
}
static const RmNativeNetLdnV1 g_net_ldn_api = {sizeof g_net_ldn_api, RM_NET_LDN_API_VERSION,
                                               nldn_open, nldn_send, nldn_sendto, nldn_recv, nldn_close};
RM_NATIVE_EXPORT const RmNativeNetLdnV1 *rm_native_net_ldn_v1(void) { return &g_net_ldn_api; }

// ---- Native proxy model/resource interface (rm_native_proxy_v1; mod_native_proxy.h) ---------------------------
static int nproxy_create(const RmHostApi *api, const char *name, uint32_t type, const RmProxyDepV1 *deps, int ndeps) {
    RmMod *m = native_api_mod(api);
    if (!m || ndeps < 0 || ndeps > RM_PROXY_MAX_DEPS || (ndeps && !deps)) return -1;
    RmProxyDepSpec spec[RM_PROXY_MAX_DEPS];
    for (int i = 0; i < ndeps; i++) {
        spec[i].type = deps[i].type;
        spec[i].name = deps[i].name;
    }
    int h = rm_host_proxy_create(m, name, type, spec, ndeps);
    return h > 0 ? h : -1;
}
static int nproxy_ready(const RmHostApi *api, int handle) {
    RmMod *m = native_api_mod(api);
    return m ? rm_host_proxy_ready(m, handle) : -1;
}
static uint32_t nproxy_model(const RmHostApi *api, int handle) {
    RmMod *m = native_api_mod(api);
    return m ? rm_host_proxy_model(m, handle) : 0;
}
static int nproxy_draw(const RmHostApi *api, int handle, uint32_t ctx, const uint32_t *masks) {
    RmMod *m = native_api_mod(api);
    return m ? rm_host_proxy_draw(m, handle, ctx, masks) : -1;
}
static int nproxy_destroy(const RmHostApi *api, int handle) {
    RmMod *m = native_api_mod(api);
    return m ? rm_host_proxy_destroy(m, handle) : -1;
}
static const RmNativeProxyV1 g_proxy_api = {sizeof g_proxy_api, RM_PROXY_API_VERSION, nproxy_create, nproxy_ready,
                                            nproxy_model, nproxy_draw, nproxy_destroy};
RM_NATIVE_EXPORT const RmNativeProxyV1 *rm_native_proxy_v1(void) { return &g_proxy_api; }

// ---- Virtual on-screen buttons + raw touch stream (touch_buttons.c/touch_track.c; Lua/WASM + native exports) --------
static int tb_copy_spec(RmTouchButtonSpec *s, const char *label, const char *buttons, float x, float y, float size,
                        float opacity, int visible, int hit) {
    memset(s, 0, sizeof *s);
    s->x = x, s->y = y, s->size = size, s->opacity = opacity, s->visible = visible ? 1 : 0, s->hit = hit ? 1 : 0;
    if (!label || !*label) label = "Button";
    if (strlen(label) >= sizeof s->label || strlen(buttons ? buttons : "") >= sizeof s->buttons) {
        set_error("touch_button: label/buttons too long (max 63 bytes)");
        return -1;
    }
    snprintf(s->label, sizeof s->label, "%s", label);
    snprintf(s->buttons, sizeof s->buttons, "%s", buttons ? buttons : "");
    return 0;
}
int rm_host_touch_button_add(RmMod *mod, const char *label, const char *buttons, float x, float y, float size, float opacity,
                             int visible, int hit) {
    RmTouchButtonSpec s;
    if (!mod) { set_error("touch_button_add: no mod"); return -1; }
    if (tb_copy_spec(&s, label, buttons, x, y, size, opacity, visible, hit) != 0) return -1;
    int h = touch_buttons_add(mod, &s);
    if (h <= 0) { set_error("touch_button_add: invalid button (label 1..63, buttons A/B/X/Y/L/R/ZL/ZR/Plus/Minus/Up/Down/Left/Right/L3/R3, x/y 0..1, size 0.02..0.90, opacity 0..1) or too many buttons"); return -1; }
    return h;
}
int rm_host_touch_button_set(RmMod *mod, int handle, int have_label, const char *label, int have_buttons, const char *buttons,
                             int have_x, float x, int have_y, float y, int have_size, float size,
                             int have_opacity, float opacity, int have_visible, int visible, int have_hit, int hit) {
    if (!mod) { set_error("touch_button_set: no mod"); return -1; }
    RmTouchButtonView v;
    if (touch_buttons_get(mod, handle, &v) != 0) { set_error("touch_button_set: unknown button handle %d", handle); return -1; }
    RmTouchButtonSpec s;
    if (tb_copy_spec(&s, have_label ? label : v.label, have_buttons ? buttons : v.buttons,
                     have_x ? x : v.x, have_y ? y : v.y, have_size ? size : v.size, have_opacity ? opacity : v.opacity,
                     have_visible ? visible : v.visible, have_hit ? hit : v.hit) != 0) return -1;
    if (touch_buttons_set(mod, handle, &s) != 0) { set_error("touch_button_set: invalid values or unknown handle %d", handle); return -1; }
    return 0;
}
int rm_host_touch_button_remove(RmMod *mod, int handle) {
    if (!mod || touch_buttons_remove(mod, handle) != 0) { set_error("touch_button_remove: unknown button handle %d", handle); return -1; }
    return 0;
}
int rm_host_touch_button_state(RmMod *mod, int handle, RmTouchButtonView *out) {
    if (!mod || touch_buttons_state(mod, handle, out) != 0) { set_error("touch_button_state: unknown button handle %d", handle); return -1; }
    return 0;
}
static uint32_t tb_flags_from_view(const RmTouchButtonView *v) {
    uint32_t f = 0;
    if (v->down) f |= RM_TOUCH_BUTTON_DOWN;
    if (v->pressed) f |= RM_TOUCH_BUTTON_PRESSED;
    if (v->released) f |= RM_TOUCH_BUTTON_RELEASED;
    if (v->canceled) f |= RM_TOUCH_BUTTON_CANCELED;
    if (v->visible) f |= RM_TOUCH_BUTTON_VISIBLE;
    if (v->hit) f |= RM_TOUCH_BUTTON_HIT;
    if (v->inside) f |= RM_TOUCH_BUTTON_INSIDE;
    return f;
}
static int ntb_add(const RmHostApi *api, const RmTouchButtonSpecV2 *spec, int *out_handle) {
    RmMod *m = native_api_mod(api);
    if (out_handle) *out_handle = -1;
    if (!m) { set_error("touch_button_add: no mod"); return -1; }
    if (!spec) { set_error("touch_button_add: null spec"); return -1; }
    if (spec->size < sizeof *spec || spec->version != 2) {
        set_error("touch_button_add: bad spec size %u (host %u) version %u", spec->size, (unsigned)sizeof *spec, spec->version);
        return -1;
    }
    if (spec->id && strlen(spec->id) > 63) { set_error("touch_button_add: id too long"); return -1; }
    int h = rm_host_touch_button_add(m, spec->label, spec->buttons, spec->x, spec->y, spec->size_frac, spec->opacity,
                                     (spec->flags & 1u) != 0, (spec->flags & 2u) != 0);
    if (h <= 0) return -1;
    if (out_handle) *out_handle = h;
    return 0;
}
static int ntb_set(const RmHostApi *api, int handle, const RmTouchButtonSpecV2 *spec) {
    RmMod *m = native_api_mod(api);
    if (!m || !spec || spec->size < sizeof *spec || spec->version != 2) return -1;
    return rm_host_touch_button_set(m, handle, 1, spec->label, 1, spec->buttons, 1, spec->x, 1, spec->y, 1, spec->size_frac,
                                    1, spec->opacity, 1, (spec->flags & 1u) != 0, 1, (spec->flags & 2u) != 0);
}
static int ntb_remove(const RmHostApi *api, int handle) {
    RmMod *m = native_api_mod(api);
    return m ? rm_host_touch_button_remove(m, handle) : -1;
}
static int ntb_state(const RmHostApi *api, int handle, RmTouchButtonStateV2 *out) {
    RmMod *m = native_api_mod(api);
    if (!m || !out) return -1;
    RmTouchButtonView v;
    if (rm_host_touch_button_state(m, handle, &v) != 0) return -1;
    out->size = sizeof *out;
    out->flags = tb_flags_from_view(&v);
    out->pointers = (uint32_t)v.pointers;
    out->reserved = 0;
    out->x = v.cur_x, out->y = v.cur_y, out->start_x = v.start_x, out->start_y = v.start_y, out->dx = v.dx, out->dy = v.dy;
    return 0;
}
static const RmNativeTouchButtonV2 g_touch_button_api = {sizeof g_touch_button_api, RM_TOUCH_BUTTON_API_VERSION, ntb_add,
                                                         ntb_set, ntb_remove, ntb_state};
RM_NATIVE_EXPORT const RmNativeTouchButtonV2 *rm_native_touch_button_v2(void) { return &g_touch_button_api; }
static int nts_points(const RmHostApi *api, RmTouchPointV1 *out, int max) {
    (void)api;
    if (max < 0 || max > (int)TOUCH_TRACK_MAX) return -1;
    RmTouchPoint pts[TOUCH_TRACK_MAX];
    int n = touch_track_points(max ? pts : NULL, max);
    if (out && max) {
        for (int i = 0; i < n; i++) {
            out[i].id = pts[i].id, out[i].source = pts[i].source;
            out[i].x = pts[i].x, out[i].y = pts[i].y, out[i].start_x = pts[i].start_x, out[i].start_y = pts[i].start_y;
            out[i].dx = pts[i].dx, out[i].dy = pts[i].dy;
        }
    }
    return n;
}
static int nts_events(const RmHostApi *api, RmTouchEventV1 *out, int max) {
    (void)api;
    if (max < 0 || max > (int)TOUCH_TRACK_EVENT_MAX) return -1;
    RmTouchEvent ev[TOUCH_TRACK_EVENT_MAX];
    int n = touch_track_events(max ? ev : NULL, max);
    if (out && max) {
        for (int i = 0; i < n; i++) {
            out[i].id = ev[i].id, out[i].source = ev[i].source, out[i].phase = ev[i].phase;
            out[i].x = ev[i].x, out[i].y = ev[i].y, out[i].start_x = ev[i].start_x, out[i].start_y = ev[i].start_y;
            out[i].dx = ev[i].dx, out[i].dy = ev[i].dy;
        }
    }
    return n;
}
static const RmNativeTouchStreamV1 g_touch_stream_api = {sizeof g_touch_stream_api, RM_TOUCH_STREAM_API_VERSION, nts_points,
                                                         nts_events};
RM_NATIVE_EXPORT const RmNativeTouchStreamV1 *rm_native_touch_stream_v1(void) { return &g_touch_stream_api; }

// ---- Native call/replay interface (rm_native_call_v1; mod_native_call.h) ---------------------------------------
static int ncall_point(const RmHostApi *api, const char *name, const uint32_t *args, int nargs, int original, uint32_t *out) {
    RmMod *m = native_api_mod(api);
    return m ? rm_host_call_point(m, name, args, nargs, original, out) : -1;
}
static int ncall_addr(const RmHostApi *api, uint32_t addr, const uint32_t *args, int nargs, int original, uint32_t *out) {
    RmMod *m = native_api_mod(api);
    if (!m) return -1;
    return original ? rm_host_guest_call_original(m, addr, args, nargs, out) : rm_host_guest_call(m, addr, args, nargs, out);
}
static const RmNativeCallV1 g_call_api = {sizeof g_call_api, RM_CALL_API_VERSION, ncall_point, ncall_addr};
RM_NATIVE_EXPORT const RmNativeCallV1 *rm_native_call_v1(void) { return &g_call_api; }

// ---- raw full-frame guest call export (rm_native_guest_call_raw_v1; mod_native_guest_raw.h) ---------------------
static RmMod *native_guest_owner(const RmHostApi *api) {
    if (!api) return NULL;
    // A native mod's game-thread HLE callback runs outside the RM dispatcher. Accept only a currently loaded mod's
    // exact table there; never substitute another mod's table while an RM callback is already being dispatched.
    if (g_native_running) return g_native_running->native_api == api ? g_native_running : NULL;
    for (int i = 0; i < H->nmods; i++) {
        RmMod *m = H->mods[i];
        if (m->active && m->is_native && m->native_api == api) return m;
    }
    return NULL;
}

RM_NATIVE_EXPORT int rm_native_guest_call_raw_v1(const RmHostApi *api, const RmGuestCallRawV1 *in,
                                                 RmGuestResultRawV1 *out) {
    RmMod *m = native_guest_owner(api);
    if (!m) { set_error("guest_call_raw: invalid or inactive native api"); return -1; }
    return rm_host_guest_call_raw(m, in, out);
}

// Append-only so an old guest pointer cannot call a different mod after a reload.
// As with hooks, register on the game thread and unload only after it quiesces.
typedef struct { RmMod *owner; RmGuestCallback cb; } GuestSlot;
static GuestSlot guest_slots[RM_CALLBACK_COUNT];
static unsigned guest_slot_count;
static pthread_mutex_t guest_slot_lock = PTHREAD_MUTEX_INITIALIZER;

RM_NATIVE_EXPORT int rm_native_guest_callback_add(const RmHostApi *api, const RmGuestCallback *spec, uint32_t *entry) {
    RmMod *m = native_api_mod(api);
    if (!m || !m->is_native || m->native_api != api || g_native_running != m ||
        !entry || !spec || spec->version != RM_GUEST_CALLBACK_VERSION || spec->size < sizeof *spec || !spec->fn ||
        (spec->original && (spec->original >= HLE_BASE || !dispatch_lookup(spec->original)))) return -1;
    pthread_mutex_lock(&guest_slot_lock);
    unsigned i = __atomic_load_n(&guest_slot_count, __ATOMIC_RELAXED);
    if (i >= RM_CALLBACK_COUNT) { pthread_mutex_unlock(&guest_slot_lock); return -1; }
    guest_slots[i] = (GuestSlot){m, *spec};
    __atomic_store_n(&guest_slot_count, i + 1, __ATOMIC_RELEASE);
    pthread_mutex_unlock(&guest_slot_lock);
    *entry = RM_CALLBACK_BASE + 16u * i;
    return 0;
}

static void guest_slots_close(RmMod *m) {
    for (unsigned i = 0; i < guest_slot_count; i++)
        if (guest_slots[i].owner == m) guest_slots[i] = (GuestSlot){0};
}

void runtime_mod_guest_callback(Cpu *cpu) {
    uint32_t i = (cpu->pc - RM_CALLBACK_BASE) / 16u;
    if ((cpu->pc & 15u) || i >= __atomic_load_n(&guest_slot_count, __ATOMIC_ACQUIRE)) { cpu->r[0] = 0; return; }
    GuestSlot *s = &guest_slots[i];
    RmMod *m = s->owner;
    if (mod_skip(m) || !m->native_api) { cpu->r[0] = 0; return; }
    RmGuestFrame f = {sizeof f, RM_GUEST_CALLBACK_VERSION, cpu->pc, cpu->r[13], cpu->r[14], {0}};
    memcpy(f.r, cpu->r, sizeof f.r);
    RmMod *prev = (RmMod *)g_native_running;
    g_native_running = m;
    int action = s->cb.fn(m->native_api, s->cb.user, &f);
    g_native_running = prev;
    if (action == RM_GUEST_ORIGINAL && s->cb.original) {
        cpu->pc = s->cb.original;
        fnhook_call_original(cpu, s->cb.original);
    } else cpu->r[0] = action == RM_GUEST_RETURN ? f.r[0] : 0;
}

static RmCall *native_call_ctx(const RmHostApi *api, RmCallHandle *handle) {
    RmMod *m = native_api_mod(api);
    RmCall *c = (RmCall *)handle;
    if (!m || !m->is_native || !c || !c->active) return NULL;
    int found = 0;
    for (int i = 0; i < t_call_depth; i++)
        if (t_call_stack[i] == c) { found = 1; break; }
    if (!found || c->cur_mod != m) return NULL;
    return c;
}

static int n_setting_bool(const RmHostApi *api, const char *id, const char *page, const char *key, const char *label, const char *help, int def) {
    RmMod *m = native_api_mod(api);
    if (!m) return -1;
    RmSettingSpec s;
    memset(&s, 0, sizeof s);
    s.kind = RM_SET_BOOL;
    if (!id || !*id) { set_error("setting_bool: id required"); return -1; }
    snprintf(s.id, sizeof s.id, "%.39s", id);
    snprintf(s.page, sizeof s.page, "%.23s", (page && *page) ? page : "mods");
    snprintf(s.key, sizeof s.key, "%.63s", (key && *key) ? key : id);
    snprintf(s.label, sizeof s.label, "%.199s", (label && *label) ? label : id);
    snprintf(s.help, sizeof s.help, "%.511s", help ? help : "");
    s.def_bool = def ? 1 : 0;
    int slot = 0;
    if (rm_host_setting_add(m, &s, &slot) != 0) return -1;
    return slot + 1;
}

static int n_setting_int(const RmHostApi *api, const char *id, const char *page, const char *key, const char *label, const char *help, long def) {
    RmMod *m = native_api_mod(api);
    if (!m) return -1;
    RmSettingSpec s;
    memset(&s, 0, sizeof s);
    s.kind = RM_SET_INT;
    if (!id || !*id) { set_error("setting_int: id required"); return -1; }
    snprintf(s.id, sizeof s.id, "%.39s", id);
    snprintf(s.page, sizeof s.page, "%.23s", (page && *page) ? page : "mods");
    snprintf(s.key, sizeof s.key, "%.63s", (key && *key) ? key : id);
    snprintf(s.label, sizeof s.label, "%.199s", (label && *label) ? label : id);
    snprintf(s.help, sizeof s.help, "%.511s", help ? help : "");
    s.def_int = def;
    int slot = 0;
    if (rm_host_setting_add(m, &s, &slot) != 0) return -1;
    return slot + 1;
}

static int n_setting_choice(const RmHostApi *api, const char *id, const char *page, const char *key, const char *label, const char *help,
                            const char *const *choices, int nchoices, const char *def) {
    RmMod *m = native_api_mod(api);
    if (!m) return -1;
    if (!choices || nchoices < 1 || nchoices > 8) { set_error("setting_choice: 1..8 choices required"); return -1; }
    RmSettingSpec s;
    memset(&s, 0, sizeof s);
    s.kind = RM_SET_CHOICE;
    if (!id || !*id) { set_error("setting_choice: id required"); return -1; }
    snprintf(s.id, sizeof s.id, "%.39s", id);
    snprintf(s.page, sizeof s.page, "%.23s", (page && *page) ? page : "mods");
    snprintf(s.key, sizeof s.key, "%.63s", (key && *key) ? key : id);
    snprintf(s.label, sizeof s.label, "%.199s", (label && *label) ? label : id);
    snprintf(s.help, sizeof s.help, "%.511s", help ? help : "");
    s.nchoices = nchoices;
    for (int i = 0; i < nchoices; i++) snprintf(s.choices[i], sizeof s.choices[i], "%.63s", choices[i] ? choices[i] : "");
    if (def && *def) snprintf(s.def_choice, sizeof s.def_choice, "%.63s", def);
    int slot = 0;
    if (rm_host_setting_add(m, &s, &slot) != 0) return -1;
    return slot + 1;
}

static int n_config_get_bool(const RmHostApi *api, const char *key, int *out) {
    RmMod *m = native_api_mod(api);
    if (!m || !key || !out) return -1;
    int kind = 0, b = 0;
    if (rm_host_config_get(m, key, &kind, &b, NULL, NULL, NULL, 0) != 0 || kind != RM_SET_BOOL) return -1;
    *out = b;
    return 0;
}
static int n_config_get_int(const RmHostApi *api, const char *key, long *out) {
    RmMod *m = native_api_mod(api);
    if (!m || !key || !out) return -1;
    int kind = 0;
    long v = 0;
    if (rm_host_config_get(m, key, &kind, NULL, &v, NULL, NULL, 0) != 0 || kind != RM_SET_INT) return -1;
    *out = v;
    return 0;
}
static int n_config_get_choice(const RmHostApi *api, const char *key, char *out, size_t n) {
    RmMod *m = native_api_mod(api);
    if (!m || !key || !out || !n) return -1;
    int kind = 0;
    if (rm_host_config_get(m, key, &kind, NULL, NULL, NULL, out, n) != 0 || kind != RM_SET_CHOICE) return -1;
    return 0;
}

static int n_config_get_text(const RmHostApi *api, const char *key, char *out, size_t n) {
    RmMod *m = native_api_mod(api);
    if (!m || !key || !out || !n) return -1;
    int kind = 0;
    if (rm_host_config_get(m, key, &kind, NULL, NULL, NULL, out, n) != 0 || kind != RM_SET_TEXT) return -1;
    return 0;
}
static int n_config_get_float(const RmHostApi *api, const char *key, double *out) {
    RmMod *m = native_api_mod(api);
    if (!m || !key || !out) return -1;
    int kind = 0;
    double f = 0;
    if (rm_host_config_get(m, key, &kind, NULL, NULL, &f, NULL, 0) != 0 || kind != RM_SET_FLOAT) return -1;
    *out = f;
    return 0;
}
static int n_setting_text(const RmHostApi *api, const char *id, const char *page, const char *key, const char *label, const char *help, const char *def) {
    RmMod *m = native_api_mod(api);
    if (!m) return -1;
    RmSettingSpec s;
    memset(&s, 0, sizeof s);
    s.kind = RM_SET_TEXT;
    if (!id || !*id) { set_error("setting_text: id required"); return -1; }
    snprintf(s.id, sizeof s.id, "%.39s", id);
    snprintf(s.page, sizeof s.page, "%.23s", (page && *page) ? page : "mods");
    snprintf(s.key, sizeof s.key, "%.63s", (key && *key) ? key : id);
    snprintf(s.label, sizeof s.label, "%.199s", (label && *label) ? label : id);
    snprintf(s.help, sizeof s.help, "%.511s", help ? help : "");
    snprintf(s.def_text, sizeof s.def_text, "%.127s", def ? def : "");
    int slot = 0;
    if (rm_host_setting_add(m, &s, &slot) != 0) return -1;
    return slot + 1;
}
static int n_setting_float(const RmHostApi *api, const char *id, const char *page, const char *key, const char *label, const char *help, double def, double min, double max, double step) {
    RmMod *m = native_api_mod(api);
    if (!m) return -1;
    RmSettingSpec s;
    memset(&s, 0, sizeof s);
    s.kind = RM_SET_FLOAT;
    if (!id || !*id) { set_error("setting_float: id required"); return -1; }
    snprintf(s.id, sizeof s.id, "%.39s", id);
    snprintf(s.page, sizeof s.page, "%.23s", (page && *page) ? page : "mods");
    snprintf(s.key, sizeof s.key, "%.63s", (key && *key) ? key : id);
    snprintf(s.label, sizeof s.label, "%.199s", (label && *label) ? label : id);
    snprintf(s.help, sizeof s.help, "%.511s", help ? help : "");
    s.def_float = def, s.fmin = min, s.fmax = max, s.fstep = step;
    int slot = 0;
    if (rm_host_setting_add(m, &s, &slot) != 0) return -1;
    return slot + 1;
}
static int n_setting_action(const RmHostApi *api, const char *id, const char *page, const char *label, const char *help, RmActionFn fn, void *user) {
    RmMod *m = native_api_mod(api);
    if (!m || !fn || !id || !*id) { set_error("setting_action: id and fn required"); return -1; }
    RmSettingSpec s;
    memset(&s, 0, sizeof s);
    s.kind = RM_SET_ACTION;
    snprintf(s.id, sizeof s.id, "%.39s", id);
    snprintf(s.page, sizeof s.page, "%.23s", (page && *page) ? page : "mods");
    snprintf(s.key, sizeof s.key, "%.63s", id);
    snprintf(s.label, sizeof s.label, "%.199s", (label && *label) ? label : id);
    snprintf(s.help, sizeof s.help, "%.511s", help ? help : "");
    s.is_native_action = 1;
    s.nfn = (void *)fn;
    s.nuser = user;
    int slot = 0;
    if (rm_host_setting_add(m, &s, &slot) != 0) return -1;
    return slot + 1;
}
static int n_setting_locale(const RmHostApi *api, const char *id, const char *label_key, const char *help_key) {
    RmMod *m = native_api_mod(api);
    return m ? rm_host_setting_locale(m, id, label_key, help_key) : -1;
}
static int n_ui_panel_add(const RmHostApi *api, const char *title, RmActionFn fn, void *user, int *out_handle) {
    RmMod *m = native_api_mod(api);
    return m ? rm_host_ui_panel_add(m, title, 0, 1, (void *)fn, user, 0, NULL, out_handle) : -1;
}
// P2.1 independent export: read-only native query over the global content catalog (RmClaim metadata).
static int content_copy_out(char *dst, uint32_t cap, const char *src) {
    if (!dst || cap == 0) return 0;
    int n = snprintf(dst, (size_t)cap, "%s", src ? src : "");
    return n < 0 ? 0 : n;
}
static int content_query_get(const char *kind, uint32_t id, char *owner, uint32_t owner_cap, char *json, uint32_t json_cap) {
    // No 0xffff cap here: rm_host_content_meta_get validates id against the kind's range (U28a catalog-only kinds
    // accept the full u32 space; guest-bound kinds still reject >0xffff / u8 / u16 limits).
    if (!kind) return 0;
    const char *o = NULL;
    const char *j = rm_host_content_meta_get(kind, id, &o);
    if (!j) return 0;
    content_copy_out(owner, owner_cap, o);
    return content_copy_out(json, json_cap, j);
}
static int content_query_count(const char *kind) {
    return kind ? rm_host_content_meta_count(kind) : 0;
}
static int content_query_at(const char *kind, uint32_t index, uint32_t *id, char *owner, uint32_t owner_cap, char *json, uint32_t json_cap) {
    if (!kind || !id) return 0;
    uint32_t cid = 0;
    const char *o = NULL, *j = NULL;
    if (!rm_host_content_meta_at(kind, (int)index, &cid, &o, &j)) return 0;
    *id = cid;
    content_copy_out(owner, owner_cap, o);
    return content_copy_out(json, json_cap, j);
}
RM_NATIVE_EXPORT const RmNativeContentQueryV1 *rm_native_content_query_v1(void) {
    static const RmNativeContentQueryV1 q = {
        (uint32_t)sizeof(RmNativeContentQueryV1), 1u, content_query_get, content_query_count, content_query_at
    };
    return &q;
}
RM_NATIVE_EXPORT int rm_native_register_content_v1(const RmHostApi *api, const char *json, uint32_t len) {
    RmMod *m = g_native_running;
    if (!m || !api || api != m->native_api || native_api_mod(api) != m) return -1;
    return rm_host_register_content(m, json, len);
}
RM_NATIVE_EXPORT int rm_native_town_query_v1(const RmHostApi *api, uint32_t index, RmTownV1 *out) {
    RmMod *m = native_api_mod(api);
    if (!m || !m->active || m->failed || H->shutting_down || !out || out->size < sizeof *out) return -1;
    return gu_town_call(guest_current(), index, 0, out);
}
RM_NATIVE_EXPORT int rm_native_town_request_v1(const RmHostApi *api, uint32_t slot, uint32_t retail) {
    RmMod *m = native_api_mod(api);
    if (!m || !m->active || m->failed || H->shutting_down) return -1;
    return gu_town_call(guest_current(), slot, retail, NULL);
}

#include "stage/native.inc"

RM_NATIVE_EXPORT int rm_native_register_style_module_v1(const RmHostApi *api, const char *json, uint32_t len,
                                                        const void *image, uint32_t bytes) {
    RmMod *m = g_native_running;
    if (!m || !api || api != m->native_api || native_api_mod(api) != m) return -1;
    return rm_host_register_style_module(m, json, len, image, bytes);
}
RM_NATIVE_EXPORT int rm_native_register_monsters_v1(const RmHostApi *api, const char *json,
                                                         uint32_t len, RmMonsterThinkV1 think) {
    if (!think || !api || !g_native_running || api != g_native_running->native_api ||
        native_api_mod(api) != g_native_running ||
        rm_host_register_think(g_native_running, json, len)) return -1;
    g_native_running->monster_think = think;
    return 0;
}

RM_NATIVE_EXPORT int rm_native_register_monsters_v2(const RmHostApi *api, const char *json,
                                                         uint32_t len, RmMonsterThinkV2 think) {
    if (!think || !api || !g_native_running || api != g_native_running->native_api ||
        native_api_mod(api) != g_native_running ||
        rm_host_register_think(g_native_running, json, len)) return -1;
    g_native_running->monster_think2 = think;
    return 0;
}

static __thread uint32_t monster_batch_owner;
uint32_t rm_monster_batch_owner(void) { return monster_batch_owner; }

// Only this V2 callback on its calling thread can see the optional extensions.
typedef struct {
    RmMod *owner;
    const RmMonsterViewV2 *view;
    const RmMonsterObservationV1 *data;
    RmMonsterActions *actions;
    const RmMonsterTerrain *terrain;
    uint32_t trace_budget;
    bool tracing;
    bool committed;
} RmMonsterScope;
static __thread RmMonsterScope monster_scope;

const RmMonsterObservationV1 *rm_script_monster_observation(const RmMod *mod, const RmMonsterFrameV1 **frame) {
    const RmMonsterScope *s = &monster_scope;
    if (!mod || !s->data || s->owner != mod || !mod->script_think || !mod->controller_busy) return NULL;
    if (frame) *frame = &s->view->base;
    return s->data;
}

RM_NATIVE_EXPORT int rm_native_monster_observation_v1(const RmHostApi *api, const RmMonsterViewV2 *view,
                                                     RmMonsterObservationV1 *out) {
    const RmMonsterScope *s = &monster_scope;
    if (!s->data || !api || !out || s->view != view || g_native_running != s->owner ||
        !s->owner->controller_busy || !s->owner->monster_think2 || s->owner->native_api != api ||
        out->size != sizeof *out || out->version != 1) return -1;
    *out = *s->data;
    return 0;
}

static bool monster_vector(const float *values, int n, float min, float max) {
    for (int i = 0; i < n; ++i)
        if (!(values[i] >= min && values[i] <= max)) return false;
    return true;
}

static bool valid_monster_action(const RmMonsterActions *batch, const RmMonsterActionV1 *cmd) {
    const uint32_t kind = cmd->kind, slot = cmd->slot;
    if (kind == RM_ACTION_GRIP_TRACK || kind == RM_ACTION_REACTION_TRACK)
        return !slot && cmd->data.grip_track.track <= UINT16_MAX &&
               cmd->data.grip_track.sample >= 0 && cmd->data.grip_track.sample <= 65535 &&
               cmd->data.grip_track.yaw >= -360 && cmd->data.grip_track.yaw <= 360 &&
               cmd->data.grip_track.weight > 0 && cmd->data.grip_track.weight <= 1;
    if (kind == RM_ACTION_GRIP_JOINT) {
        const float *q = cmd->data.grip.rotation;
        float norm = q[0]*q[0] + q[1]*q[1] + q[2]*q[2] + q[3]*q[3];
        float limit = slot == 0 ? 240 : 0;
        return slot < 20 && norm >= .98f && norm <= 1.02f &&
               cmd->data.grip.weight > 0 && cmd->data.grip.weight <= 1 &&
               monster_vector(cmd->data.grip.offset, 3, -limit, limit);
    }
    if (kind == RM_ACTION_REACTION_GUARD)
        return slot == 0 && batch->combat.size == sizeof batch->combat && batch->combat.version == 1 &&
               cmd->data.part.value && !(cmd->data.part.value & ~(RM_GUARD_FLINCH | RM_GUARD_SECONDARY));
    if (kind == RM_ACTION_AIR_STEP)
        return slot == 0 && cmd->data.air.dy >= -1536 && cmd->data.air.dy <= 1536 &&
               (cmd->data.air.probe == -1 || (cmd->data.air.probe >= 0 && cmd->data.air.probe <= 512));
    if (kind == RM_ACTION_POSE_PAIR)
        return slot == 0 && cmd->data.pose.move < ((batch->world.flags & RM_WORLD_EXTENDED_MOVES) ? 4096u : 1024u) &&
               cmd->data.pose.weight >= 0 && cmd->data.pose.weight <= 1;
    if (kind == RM_ACTION_TRAP_BONUS)
        return slot == 0 && cmd->data.part.value > 0 && cmd->data.part.value <= 7200;
    if (kind == RM_ACTION_HIT_ZONE)
        return slot < 8 && cmd->data.part.value < 8;
    if (kind == RM_ACTION_BREAK_HP)
        return slot < 8 && cmd->data.part.value > 0 && cmd->data.part.value <= INT16_MAX;
    if (kind == RM_ACTION_BONE || (kind == RM_ACTION_HURT_BONE && batch->world.size))
        return slot < 255 && monster_vector(cmd->data.bone.offset, 3, -4096, 4096) &&
               monster_vector(cmd->data.bone.rotation, 3, -64, 64) &&
               monster_vector(cmd->data.bone.scale, 3, 0.01f, 8);
    if (kind == RM_ACTION_MATERIAL) {
        uint32_t mask = cmd->data.material.flags;
        const uint32_t maps = RM_MATERIAL_BASE_MAP | RM_MATERIAL_NORMAL_MAP | RM_MATERIAL_SPECULAR_MAP;
        const float *rgba = cmd->data.material.color;
        return slot < 256 && mask && !(mask & ~(RM_MATERIAL_COLOR | RM_MATERIAL_LIGHT | maps)) &&
            (!(mask & maps) || cmd->data.material.source < 256) &&
            (!(mask & RM_MATERIAL_COLOR) || (monster_vector(rgba, 3, 0, 8) && rgba[3] >= 0 && rgba[3] <= 1)) &&
            (!(mask & RM_MATERIAL_LIGHT) || monster_vector(cmd->data.material.light, 3, 0, 8));
    }
    if (kind >= RM_ACTION_THREAT) {
        const RmMonsterWorldV1 *w = &batch->world;
        if (!w->size) return false;
        switch (kind) {
        case RM_ACTION_FLIGHT: {
            const float *v = cmd->data.flight.velocity;
            uint32_t mode = cmd->data.flight.mode;
            return !slot && mode >= RM_FLIGHT_TAKEOFF && mode <= RM_FLIGHT_LAND &&
                   cmd->data.flight.relative <= 1 && monster_vector(&cmd->data.flight.radius, 1, 0, 2048) &&
                   v[0]*v[0] + v[1]*v[1] + v[2]*v[2] <= 96*96 &&
                   (mode != RM_FLIGHT_TAKEOFF || v[1] > 0) && (mode != RM_FLIGHT_LAND || v[1] < 0) &&
                   (mode != RM_FLIGHT_HOVER || (!v[0] && !v[1] && !v[2]));
        }
        case RM_ACTION_SYNC:
            return (w->flags & RM_WORLD_SYNC) && (slot < 16 || slot == 255) &&
                   cmd->data.sync.phase <= 255 && cmd->data.sync.state <= 255;
        case RM_ACTION_CAMERA:
            return !slot && cmd->data.camera.weight > 0 && cmd->data.camera.weight <= 1 &&
                   monster_vector(&cmd->data.camera.height, 1, -2048, 2048) &&
                   (!cmd->data.camera.fov || monster_vector(&cmd->data.camera.fov, 1, 15, 110)) &&
                   (!cmd->data.camera.radius || monster_vector(&cmd->data.camera.radius, 1, 10, 4000));
        case RM_ACTION_PROBE:
            return !slot && monster_vector(cmd->data.probe.start, 3, -1000000, 1000000) &&
                   monster_vector(cmd->data.probe.end, 3, -1000000, 1000000);
        case RM_ACTION_TARGET:
            if (slot || cmd->data.target.mode > RM_TARGET_PALICO) return false;
            if (cmd->data.target.mode == RM_TARGET_AUTO || cmd->data.target.mode == RM_TARGET_CLEAR) return true;
            return cmd->data.target.hunter < 4 && ((cmd->data.target.mode == RM_TARGET_LOCK ? w->hunters : w->palicos)
                    & (1u << cmd->data.target.hunter));
        case RM_ACTION_THREAT:
            return slot < 4 && (w->hunters & (1u << slot)) && cmd->data.threat.delta >= -32767 &&
                   cmd->data.threat.delta <= 32767;
        case RM_ACTION_VITALS:
            return !slot && cmd->data.vitals.hp <= 1000000 && cmd->data.vitals.min_hp <= 1000000 &&
                   ((!cmd->data.vitals.attack && !cmd->data.vitals.defense) ||
                    (monster_vector(&cmd->data.vitals.attack, 1, 0.01f, 30) &&
                     monster_vector(&cmd->data.vitals.defense, 1, 0.01f, 8)));
        case RM_ACTION_PART:
            return slot < 8 && cmd->data.part.stagger <= INT16_MAX && cmd->data.part.durability <= INT16_MAX;
        case RM_ACTION_ZONE: return slot < 8 && cmd->data.zone.row < 256;
        case RM_ACTION_AILMENT:
            if (!slot) return cmd->data.ailment.frames <= 108000;
            if (slot <= RM_AILMENT_EXHAUST)
                return cmd->data.ailment.buildup <= INT16_MAX && cmd->data.ailment.threshold <= INT16_MAX;
            if (slot == RM_AILMENT_CURE_POISON) return true;
            return (slot == RM_AILMENT_FLASH || slot == RM_AILMENT_TRAP) &&
                   cmd->data.ailment.frames >= 1 && cmd->data.ailment.frames <= 7200;
        case RM_ACTION_STAGE_BREAK:
            return slot >= 1 && slot < 50 && cmd->data.stage.map <= 99;
        case RM_ACTION_REINFORCE:
            return !slot && cmd->data.reinforce.species >= 0x1001 && cmd->data.reinforce.species < 0x2000 &&
                   (cmd->data.reinforce.species & 255) && cmd->data.reinforce.set_type <= 255 &&
                   cmd->data.reinforce.limit >= 1 && cmd->data.reinforce.limit <= 3;
        case RM_ACTION_RELOCATE:
        case RM_ACTION_WITHDRAW:
        case RM_ACTION_FOLLOW:
            if (slot >= RM_WORLD_ROSTER) return false;
            if (kind == RM_ACTION_RELOCATE) {
                if (!cmd->data.relocate.area || cmd->data.relocate.area > 12 || cmd->data.relocate.set_id >= 65535 ||
                    !(cmd->data.relocate.species & 255) || cmd->data.relocate.species >= 0x1000) return false;
            } else if (kind == RM_ACTION_WITHDRAW) {
                if (cmd->data.withdraw.set_id >= 65535 || !(cmd->data.withdraw.species & 255) ||
                    cmd->data.withdraw.species < 0x1001 || cmd->data.withdraw.species >= 0x2000) return false;
            } else if (cmd->data.follow.joint > 255 || cmd->data.follow.mirror_hp > 2) return false;
            // All three union members start with the same three spawn identity fields.
            for (uint32_t i = 0; i < w->count; ++i) {
                const RmMonsterMemberV1 *m = &w->roster[i];
                if (m->slot == slot && m->local && m->species == cmd->data.follow.species &&
                    m->set_id == cmd->data.follow.set_id && m->revision == cmd->data.follow.revision) return true;
            }
            return false;
        case RM_ACTION_IMPACT:
            return !slot && cmd->data.impact.stun <= INT16_MAX && cmd->data.impact.thunder <= INT16_MAX &&
                   cmd->data.impact.reaction <= 256;
        default: return false;
        }
    }
    if (slot >= RM_ACTION_SLOTS || kind < RM_ACTION_LAUNCH || kind > RM_ACTION_CANCEL) return false;
    const RmMonsterActionStateV1 *s = &batch->slots[slot];
    bool active = s->status == RM_ACTION_ACTIVE;
    if (kind == RM_ACTION_CANCEL) return active;
    if (kind == RM_ACTION_RESHAPE ? (!active || s->kind != RM_ACTION_ATTACK) : active) return false;
    uint32_t flags = cmd->data.attack.flags;
    uint32_t allowed = RM_ACTION_OVERRIDE;
    if (kind == RM_ACTION_LAUNCH) allowed |= RM_ACTION_PIERCE | RM_ACTION_IGNORE_TERRAIN;
    else if ((flags & RM_ACTION_JOINT) && batch->world.size && cmd->data.attack.joint < 255) allowed |= RM_ACTION_JOINT;
    if (kind == RM_ACTION_ATTACK) allowed |= RM_ACTION_CLIP_TERRAIN;
    if (kind != RM_ACTION_RESHAPE) allowed |= RM_ACTION_GROUP_MASK | RM_ACTION_PRIORITY_MASK;
    float frames = cmd->data.attack.frames, radius = cmd->data.attack.radius;
    if ((flags & ~allowed) || cmd->data.attack.row > UINT16_MAX ||
        (flags & RM_ACTION_OVERRIDE && (cmd->data.attack.power > UINT16_MAX || cmd->data.attack.reaction > UINT8_MAX)) ||
        !(radius > 0 && radius <= 2048) || !(frames >= 0 && frames <= 3600) ||
        (frames == 0 && kind != RM_ACTION_RESHAPE) ||
        !monster_vector(cmd->data.attack.start, 3, -1000000, 1000000)) return false;
    return kind == RM_ACTION_LAUNCH ?
        monster_vector(cmd->data.attack.velocity, 3, -4096, 4096) &&
        monster_vector(&cmd->data.attack.gravity, 1, -256, 256) :
        monster_vector(cmd->data.attack.end, 3, -1000000, 1000000);
}

static int queue_monster_action(RmMonsterActions *batch, const RmMonsterActionV1 *cmd) {
    if (!batch || !cmd || (monster_scope.view->base.flags & (RM_MONSTER_SLAIN | RM_MONSTER_REPLICA)) ||
        cmd->size != sizeof *cmd || cmd->version != 1 ||
        batch->count >= RM_ACTION_LIMIT || !valid_monster_action(batch, cmd)) return -1;
    for (uint32_t i = 0; i < batch->count; ++i) {
        const RmMonsterActionV1 *old = &batch->commands[i];
        if ((cmd->kind == RM_ACTION_REACTION_TRACK &&
             (old->kind == RM_ACTION_GRIP_JOINT || old->kind == RM_ACTION_GRIP_TRACK)) ||
            (old->kind == RM_ACTION_REACTION_TRACK &&
             (cmd->kind == RM_ACTION_GRIP_JOINT || cmd->kind == RM_ACTION_GRIP_TRACK))) return -1;
        if ((cmd->kind == RM_ACTION_GRIP_TRACK && old->kind == RM_ACTION_GRIP_JOINT) ||
            (cmd->kind == RM_ACTION_GRIP_JOINT && old->kind == RM_ACTION_GRIP_TRACK)) return -1;
        if ((cmd->kind == RM_ACTION_SYNC || cmd->kind == RM_ACTION_RELOCATE || cmd->kind == RM_ACTION_WITHDRAW) &&
            old->kind == cmd->kind) return -1;
        if ((cmd->kind == RM_ACTION_FOLLOW || cmd->kind == RM_ACTION_FLIGHT || cmd->kind == RM_ACTION_AIR_STEP) &&
            (old->kind == RM_ACTION_FOLLOW || old->kind == RM_ACTION_FLIGHT || old->kind == RM_ACTION_AIR_STEP)) return -1;
        if (cmd->slot == old->slot && (old->kind == cmd->kind ||
            ((cmd->kind == RM_ACTION_BONE || cmd->kind == RM_ACTION_HURT_BONE) &&
             (old->kind == RM_ACTION_BONE || old->kind == RM_ACTION_HURT_BONE)) ||
            (old->kind <= RM_ACTION_CANCEL && cmd->kind <= RM_ACTION_CANCEL))) return -1;
    }
    batch->commands[batch->count++] = *cmd;
    return 0;
}

static int monster_action_state(const RmMonsterActions *batch, uint32_t slot, RmMonsterActionStateV1 *out) {
    if (!batch || slot >= RM_ACTION_SLOTS || !out || out->size != sizeof *out || out->version != 1) return -1;
    *out = batch->slots[slot];
    return 0;
}

static RmMonsterActions *native_actions(const RmHostApi *api, const RmMonsterViewV2 *view) {
    const RmMonsterScope *s = &monster_scope;
    return api && s->owner && s->view == view && g_native_running == s->owner &&
           s->owner->controller_busy && s->owner->monster_think2 && s->owner->native_api == api ? s->actions : NULL;
}

RM_NATIVE_EXPORT int rm_native_monster_action_v1(const RmHostApi *api, const RmMonsterViewV2 *view,
                                                 const RmMonsterActionV1 *cmd) {
    return queue_monster_action(native_actions(api, view), cmd);
}

RM_NATIVE_EXPORT int rm_native_monster_action_state_v1(const RmHostApi *api, const RmMonsterViewV2 *view,
                                                       uint32_t slot, RmMonsterActionStateV1 *out) {
    return monster_action_state(native_actions(api, view), slot, out);
}

static RmMonsterActions *script_actions(const RmMod *mod) {
    return mod && mod == monster_scope.owner && mod->script_think && mod->controller_busy ? monster_scope.actions : NULL;
}

const RmMonsterWorldV1 *rm_script_monster_world(const RmMod *mod) {
    const RmMonsterActions *a = script_actions(mod);
    return a && a->world.size ? &a->world : NULL;
}

RM_NATIVE_EXPORT int rm_native_monster_world_v1(const RmHostApi *api, const RmMonsterViewV2 *view,
                                                RmMonsterWorldV1 *out) {
    const RmMonsterActions *a = native_actions(api, view);
    if (!a || !a->world.size || !out || out->size != sizeof *out || out->version != 1) return -1;
    *out = a->world;
    return 0;
}

int rm_script_monster_action(const RmMod *mod, const RmMonsterActionV1 *cmd) {
    return queue_monster_action(script_actions(mod), cmd);
}

int rm_script_monster_action_state(const RmMod *mod, uint32_t slot, RmMonsterActionStateV1 *out) {
    return monster_action_state(script_actions(mod), slot, out);
}

static int monster_pose(const RmMonsterActions *batch, RmMonsterPoseV1 *out) {
    if (!batch || !out || out->size != sizeof *out || out->version != 1 ||
        batch->pose.size != sizeof *out || batch->pose.version != 1 ||
        !batch->pose.joint_count || batch->pose.joint_count > RM_POSE_JOINTS_V1 ||
        batch->pose.instance != monster_scope.view->base.instance) return -1;
    *out = batch->pose;
    return 0;
}

RM_NATIVE_EXPORT int rm_native_monster_pose_v1(const RmHostApi *api, const RmMonsterViewV2 *view,
                                               RmMonsterPoseV1 *out) {
    return monster_pose(native_actions(api, view), out);
}

int rm_script_monster_pose(const RmMod *mod, RmMonsterPoseV1 *out) {
    return monster_pose(script_actions(mod), out);
}

static int monster_combat(const RmMonsterActions *batch, RmMonsterCombatV1 *out) {
    if (!batch || !out || out->size != sizeof *out || out->version != 1 ||
        batch->combat.size != sizeof *out || batch->combat.version != 1) return -1;
    *out = batch->combat;
    return 0;
}

RM_NATIVE_EXPORT int rm_native_monster_combat_v1(const RmHostApi *api, const RmMonsterViewV2 *view,
                                                 RmMonsterCombatV1 *out) {
    return monster_combat(native_actions(api, view), out);
}

int rm_script_monster_combat(const RmMod *mod, RmMonsterCombatV1 *out) {
    return monster_combat(script_actions(mod), out);
}

static int monster_trace(RmMonsterActions *actions, const RmMonsterTraceV1 *q, RmMonsterTraceResultV1 *out) {
    RmMonsterScope *s = &monster_scope;
    if (!actions || s->tracing || !s->terrain || !s->terrain->query || !q || !out ||
        q->size != sizeof *q || q->version != 1 || out->size != sizeof *out || out->version != 1 ||
        !(q->radius >= 0 && q->radius <= 2048) ||
        !monster_vector(q->start, 3, -1000000, 1000000) || !monster_vector(q->end, 3, -1000000, 1000000))
        return -1;
    bool stationary = q->start[0] == q->end[0] && q->start[1] == q->end[1] && q->start[2] == q->end[2];
    if (stationary && !q->radius) return -1;
    uint32_t cost = q->radius && !stationary ? 4 : 1;
    if (s->trace_budget < cost) return -1;
    s->trace_budget -= cost;
    RmMonsterTraceV1 copy = *q;
    if (!copy.layers) copy.layers = RM_TRACE_DEFAULT_LAYERS;
    RmMonsterTraceResultV1 result = {.size = sizeof result, .version = 1};
    s->tracing = true;
    int rc = s->terrain->query(s->terrain->ctx, s->view->base.area, &copy, &result);
    s->tracing = false;
    if (rc || result.size != sizeof result || result.version != 1) return -1;
    *out = result;
    return 0;
}

RM_NATIVE_EXPORT int rm_native_monster_trace_v1(const RmHostApi *api, const RmMonsterViewV2 *view,
                                                const RmMonsterTraceV1 *q, RmMonsterTraceResultV1 *out) {
    return monster_trace(native_actions(api, view), q, out);
}

int rm_script_monster_trace(const RmMod *mod, const RmMonsterTraceV1 *q, RmMonsterTraceResultV1 *out) {
    return monster_trace(script_actions(mod), q, out);
}

uint32_t rm_monster_actions(uint32_t owner, const RmMonsterViewV2 *view, RmMonsterControlV2 *out,
                            const RmMonsterObservationV1 *obs, RmMonsterActions *actions,
                            const RmMonsterTerrain *terrain) {
    if (actions) actions->count = UINT32_MAX;
    if (!view || !owner || owner > (uint32_t)H->nmods || !view->base.instance || (!obs && !actions) ||
        (obs && (obs->size != sizeof *obs || obs->version != 1 || obs->joint_count > RM_OBS_EXTRA_JOINTS ||
                 obs->instance != view->base.instance)) ||
        (view->base.flags & (RM_MONSTER_RETIRED | RM_MONSTER_SUSPEND)))
        return RM_MONSTER_DEFAULT;
    if (actions) {
        const RmMonsterWorldV1 *w = &actions->world;
        if (w->size && (w->size != sizeof *w || w->version != 1 || w->instance != view->base.instance ||
                        w->count > RM_WORLD_ROSTER || w->event_count > RM_WORLD_EVENTS)) return RM_MONSTER_DEFAULT;
        actions->count = 0;
    }
    RmMonsterScope previous = monster_scope;
    monster_scope = (RmMonsterScope){.owner = H->mods[owner - 1], .view = view, .data = obs, .actions = actions,
                                     .terrain = terrain, .trace_budget = RM_TRACE_BUDGET};
    uint32_t next = rm_monster_think(owner, view, out);
    if (actions && !monster_scope.committed) actions->count = UINT32_MAX;
    monster_scope = previous;
    return next;
}

uint32_t rm_monster_observed(uint32_t owner, const RmMonsterViewV2 *view, RmMonsterControlV2 *out,
                             const RmMonsterObservationV1 *obs) {
    return rm_monster_actions(owner, view, out, obs, NULL, NULL);
}

uint32_t rm_monster_think(uint32_t owner, const RmMonsterViewV2 *view, RmMonsterControlV2 *out) {
    if (!view || !out || view->size != sizeof *view || view->version != 2) return RM_MONSTER_DEFAULT;
    const RmMonsterFrameV1 *frame = &view->base;
    if (!owner || owner > (uint32_t)H->nmods || !H->initialized || H->shutting_down ||
        frame->size != sizeof *frame || frame->version != 1) return RM_MONSTER_DEFAULT;
    RmMod *m = H->mods[owner - 1];
    if (!m || !m->monster_ready || (!m->monster_think && !m->monster_think2 && !m->script_think) || m->controller_busy ||
        !m->active || m->failed || m->rollback_done || m->hooks_disabled) return RM_MONSTER_DEFAULT;
    m->controller_busy = true;
    uint32_t next = RM_MONSTER_DEFAULT;
    if (m->script_think) {
        // Never expose an enclosing hook's call handle or commit partial output after a trap.
        RmCall *saved = t_lua_call;
        t_lua_call = NULL;
        RmMonsterControlV2 control = {0};
        char err[300] = "";
        int rc = m->script_think(m, view, &control, &next, err, sizeof err);
        t_lua_call = saved;
        if (!rc) {
            *out = control;
            if (monster_scope.view == view && monster_scope.owner == m) monster_scope.committed = true;
        } else {
            next = RM_MONSTER_DEFAULT;
            set_error("[rm:%s] monster controller: %.220s", m->id, err);
            callback_error(m);
        }
    } else {
        RmMod *prev = g_native_running;
        g_native_running = m;
        next = m->monster_think2 ? m->monster_think2(view, out) : m->monster_think(frame);
        g_native_running = prev;
        if (m->monster_think2 && monster_scope.view == view && monster_scope.owner == m) monster_scope.committed = true;
    }
    m->controller_busy = false;
    return next;
}
RM_NATIVE_EXPORT int rm_native_forge_content_v1(const RmHostApi *api, const char *json, uint32_t len) {
    return rm_native_register_content_v1(api, json, len);
}
int rm_host_catalog(RmMod *m, RmCatalogV1 *r) {
    if (!m || m->failed || m->rollback_done || H->shutting_down || !r || r->size != sizeof *r ||
        !memchr(r->kind, 0, sizeof r->kind) || !memchr(r->json, 0, sizeof r->json)) return -1;
    const char *kind = *r->kind ? r->kind : NULL, *owner = NULL, *json = NULL;
    switch (r->op) {
    case RM_CONTENT_CLAIM: return rm_host_content_claim(m, kind, r->id) ? 0 : -1;
    case RM_CONTENT_ALLOC: return rm_host_content_alloc(m, kind, r->first, r->last, &r->id);
    case RM_CONTENT_META: return rm_host_content_meta_set(m, kind, r->id, r->json);
    case RM_CONTENT_GET:
        json = rm_host_content_meta_get(kind, r->id, &owner);
        if (!json) return -1;
        break;
    case RM_CONTENT_COUNT: r->count = rm_host_content_meta_count(kind); return 0;
    case RM_CONTENT_AT:
        if (!rm_host_content_meta_at(kind, r->index, &r->id, &owner, &json)) return -1;
        break;
    case RM_INSTANCE_CREATE: return rm_host_instance_create(m, kind, r->content_id, r->level, r->json, &r->id);
    case RM_INSTANCE_UPDATE: return rm_host_instance_update(m, r->id, r->level, r->json);
    case RM_INSTANCE_DELETE: return rm_host_instance_delete(m, r->id);
    case RM_INSTANCE_COUNT: r->count = rm_host_instance_count(kind); return 0;
    case RM_INSTANCE_GET:
        if (!rm_host_instance_get(r->id, &kind, &r->content_id, &r->level, &owner, &json)) return -1;
        break;
    case RM_INSTANCE_AT:
        if (!rm_host_instance_at(r->index, kind, &r->id, &kind, &r->content_id, &r->level, &owner, &json)) return -1;
        break;
    default: return -1;
    }
    if (!kind || !owner || !json || strlen(json) >= sizeof r->json) return -1;
    if (kind != r->kind) snprintf(r->kind, sizeof r->kind, "%s", kind);
    snprintf(r->owner, sizeof r->owner, "%s", owner);
    memcpy(r->json, json, strlen(json) + 1);
    return 0;
}

RM_NATIVE_EXPORT int rm_native_catalog_v1(const RmHostApi *api, RmCatalogV1 *row) {
    RmMod *m = g_native_running;
    return m && api && m->native_api == api ? rm_host_catalog(m, row) : -1;
}

RM_NATIVE_EXPORT int rm_native_content_claim_v1(const RmHostApi *api, const RmNativeContentClaimV1 *spec) {
    RmMod *m = native_api_mod(api);
    if (!m || !spec || spec->size < sizeof(RmNativeContentClaimV1) || spec->version != 1 || !spec->kind || !spec->out_id) return -1;
    uint32_t id = spec->id;
    if (id) {
        if (rm_host_content_claim(m, spec->kind, id) != 1) return -1;
    } else {
        if (rm_host_content_claim_auto(m, spec->kind, &id) != 0) return -1;
    }
    if (spec->json && *spec->json) {
        if (rm_host_content_meta_set(m, spec->kind, id, spec->json) != 0) {
            // Only the claim appended above belongs to this failed operation.
            --H->nclaims;
            return -1;
        }
    }
    *spec->out_id = id;
    return 0;
}
RM_NATIVE_EXPORT int rm_native_content_meta_set_v1(const RmHostApi *api, const char *kind, uint32_t id, const char *json) {
    RmMod *m = native_api_mod(api);
    if (!m || !kind || !json) return -1;
    return rm_host_content_meta_set(m, kind, id, json);
}
static int inst_copy(char *dst, uint32_t cap, const char *src) {
    if (!dst || cap == 0) return 0;
    int n = snprintf(dst, (size_t)cap, "%s", src ? src : "");
    return n < 0 ? 0 : n;
}
static int n_inst_create(const RmHostApi *api, const char *kind, uint32_t content_id, uint32_t level, const char *json, uint32_t *out) {
    RmMod *m = native_api_mod(api);
    if (!m || !out) return -1;
    return rm_host_instance_create(m, kind, content_id, level, json, out);
}
static int n_inst_get(uint32_t id, char *kind, uint32_t kcap, uint32_t *content_id, uint32_t *level, char *owner, uint32_t ocap, char *json, uint32_t jcap) {
    const char *k = NULL, *o = NULL, *j = NULL;
    if (!rm_host_instance_get(id, &k, content_id, level, &o, &j)) return 0;
    inst_copy(kind, kcap, k);
    inst_copy(owner, ocap, o);
    return inst_copy(json, jcap, j);
}
static int n_inst_count(const char *kind) {
    return rm_host_instance_count(kind && *kind ? kind : NULL);
}
static int n_inst_at(uint32_t index, const char *kind, uint32_t *id, char *kind_out, uint32_t kcap, uint32_t *content_id, uint32_t *level,
                     char *owner, uint32_t ocap, char *json, uint32_t jcap) {
    const char *k = NULL, *o = NULL, *j = NULL;
    if (!id || !rm_host_instance_at((int)index, kind && *kind ? kind : NULL, id, &k, content_id, level, &o, &j)) return 0;
    inst_copy(kind_out, kcap, k);
    inst_copy(owner, ocap, o);
    return inst_copy(json, jcap, j);
}
static int n_inst_update(const RmHostApi *api, uint32_t id, uint32_t level, const char *json) {
    RmMod *m = native_api_mod(api);
    return m ? rm_host_instance_update(m, id, level, json) : -1;
}
static int n_inst_remove(const RmHostApi *api, uint32_t id) {
    RmMod *m = native_api_mod(api);
    return m ? rm_host_instance_delete(m, id) : -1;
}
RM_NATIVE_EXPORT const RmNativeInstanceV1 *rm_native_instance_v1(void) {
    static const RmNativeInstanceV1 v = {
        (uint32_t)sizeof(RmNativeInstanceV1), 1u, n_inst_create, n_inst_get, n_inst_count, n_inst_at, n_inst_update, n_inst_remove
    };
    return &v;
}
// Optional custom UI fonts for native Runtime Mods (rm_native_ui_font_v1; resolved with dlsym/GetProcAddress).
static int nf_ui_font_asset(const RmHostApi *api, const char *path, float size_px, int *out_handle) {
    RmMod *m = native_api_mod(api);
    if (!m || !out_handle) return -1;
    int h = rm_host_ui_font_load_file(m, path, size_px);
    if (h <= 0) return -1;
    *out_handle = h;
    return 0;
}
static int nf_ui_font_builtin(const RmHostApi *api, const char *name, float size_px, int *out_handle) {
    RmMod *m = native_api_mod(api);
    if (!m || !out_handle) return -1;
    int h = rm_host_ui_font_load_builtin(m, name, size_px);
    if (h <= 0) return -1;
    *out_handle = h;
    return 0;
}
static int nf_ui_font_memory(const RmHostApi *api, const void *data, uint32_t len, float size_px, int *out_handle) {
    RmMod *m = native_api_mod(api);
    if (!m || !out_handle || !data || len < 128) return -1;
    int h = rm_host_ui_font_load_mem(m, data, len, size_px);
    if (h <= 0) return -1;
    *out_handle = h;
    return 0;
}
static int nf_ui_font_use(const RmHostApi *api, int handle) {
    RmMod *m = native_api_mod(api);
    return m ? rm_host_ui_font_use(m, handle) : -1;
}
RM_NATIVE_EXPORT const RmNativeUiFontV1 *rm_native_ui_font_v1(void) {
    static const RmNativeUiFontV1 v = {sizeof v, 1, nf_ui_font_asset, nf_ui_font_builtin, nf_ui_font_memory,
                                      nf_ui_font_use};
    return &v;
}

// A handle is owned by one mod, unlike a transient overlay index.
RM_NATIVE_EXPORT int rm_native_panel_focus_v1(const RmHostApi *api, int handle, int focus) {
    return rm_host_panel_focus(native_api_mod(api), handle, focus);
}
int rm_host_panel_focus(RmMod *m, int handle, int focus) {
    if (!m || handle < 1 || handle > H->npanels) return 0;
    RmUiPanel *p = H->panels[handle - 1];
    if (!p->active || !p->input || p->mod != m || mod_skip(m)) return 0;
    if (focus) p->focus_seq = ++H->next_seq;
    return 1;
}
static int n_ui_panel_remove(const RmHostApi *api, int handle) {
    RmMod *m = native_api_mod(api);
    return m ? rm_host_ui_panel_remove(m, handle) : -1;
}
static void n_ui_text(const RmHostApi *api, const char *text) {
    (void)api; rm_host_ui_text(text);
}
static int n_ui_button(const RmHostApi *api, const char *label) {
    (void)api; return rm_host_ui_button(label);
}
static int n_ui_checkbox(const RmHostApi *api, const char *label, int value) {
    (void)api; return rm_host_ui_checkbox(label, value);
}
static double n_ui_slider(const RmHostApi *api, const char *label, double value, double min, double max, double step) {
    (void)api; return rm_host_ui_slider(label, value, min, max, step);
}
static int n_ui_input(const RmHostApi *api, const char *label, char *buf, int size) {
    (void)api; return rm_host_ui_input(label, buf, size);
}
static int n_ui_select(const RmHostApi *api, const char *label, const char *options, int index) {
    (void)api; return rm_host_ui_select(label, options, index);
}
static int n_ui_table(const RmHostApi *api, const char *label, const char *data) {
    (void)api; return rm_host_ui_table(label, data);
}
static int n_ui_tree(const RmHostApi *api, const char *label) {
    (void)api; return rm_host_ui_tree(label);
}
static void n_ui_tree_end(const RmHostApi *api) {
    (void)api; rm_host_ui_tree_end();
}
int rm_host_asset_read(RmMod *mod, const char *path, void **out, int *out_len);
static int n_input_down(const RmHostApi *api, int code) { (void)api; return rm_host_input_down(code); }
static int n_input_pressed(const RmHostApi *api, int code) { (void)api; return rm_host_input_pressed(code); }
static int n_input_released(const RmHostApi *api, int code) { (void)api; return rm_host_input_released(code); }
static int n_input_key_pressed(const RmHostApi *api, char *out, int outsz) { (void)api; return rm_host_input_key_pressed(out, outsz); }
static void n_input_mouse(const RmHostApi *api, float *x, float *y, uint32_t *buttons, int *inside, float *dx, float *dy) {
    (void)api; rm_host_input_mouse(x, y, buttons, inside, dx, dy);
}
static void n_input_mouse_free(const RmHostApi *api, int v) { (void)api; rm_host_input_mouse_free(v); }
static int n_keybind_rows(const RmHostApi *api, const char **out, int max) {
    (void)api;
    static const char *const rows[] = {"MoveUp", "MoveDown", "MoveLeft", "MoveRight", "Walk", "A", "B", "X", "Y", "L", "R",
                                       "ZL", "ZR", "Plus", "Minus", "DpadUp", "DpadDown", "DpadLeft", "DpadRight", "LStick",
                                       "RStick", "ItemLeft", "ItemRight"};
    int n = (int)(sizeof rows / sizeof *rows);
    if (out) { if (n > max) n = max; for (int i = 0; i < n; i++) out[i] = rows[i]; }
    return n;
}
static int n_keybind_get(const RmHostApi *api, const char *row, char *out, int outsz) { (void)api; return rm_host_keybind_get(row, out, outsz); }
static int n_keybind_mod(const RmHostApi *api, const char *row, char *out, int outsz) { (void)api; return rm_host_keybind_mod(row, out, outsz); }
static int n_keybind_set(const RmHostApi *api, const char *row, const char *keys) { (void)api; return rm_host_keybind_set(row, keys); }
static int n_net_tcp_connect(const RmHostApi *api, const char *host, int port, int to) { (void)api; return rm_host_net_tcp_connect(host, port, to); }
static int n_net_tcp_listen(const RmHostApi *api, int port, int *out_port) { (void)api; return rm_host_net_tcp_listen(port, out_port); }
static int n_net_accept(const RmHostApi *api, int h, int to) { (void)api; return rm_host_net_accept(h, to); }
static int n_net_send(const RmHostApi *api, int h, const void *d, int len) { (void)api; return rm_host_net_send(h, d, len); }
static int n_net_recv(const RmHostApi *api, int h, void *b, int max, int to) { (void)api; return rm_host_net_recv(h, b, max, to); }
static int n_net_udp_open(const RmHostApi *api, int port, int *out_port) { (void)api; return rm_host_net_udp_open(port, out_port); }
static int n_net_sendto(const RmHostApi *api, int h, const char *host, int port, const void *d, int len) { (void)api; return rm_host_net_sendto(h, host, port, d, len); }
static int n_net_recvfrom(const RmHostApi *api, int h, void *b, int max, int to, char *host, int hs, int *port) { (void)api; return rm_host_net_recvfrom(h, b, max, to, host, hs, port); }
static void n_net_close(const RmHostApi *api, int h) { (void)api; rm_host_net_close(h); }
static int n_net_resolve(const RmHostApi *api, const char *host, char *out, int outsz) { (void)api; return rm_host_net_resolve(host, out, outsz); }
static int n_ui_panel_add_ex(const RmHostApi *api, const char *title, RmActionFn fn, void *user, int input, int has_pos, float x,
                             float y, int has_size, float w, float h, int *out_handle) {
    RmMod *m = native_api_mod(api);
    return m ? rm_host_ui_panel_add_ex(m, title, 0, 1, (void *)fn, user, 0, NULL, input, has_pos, x, y, has_size, w, h, out_handle) : -1;
}
static int n_asset_read(const RmHostApi *api, const char *path, void **out, int *len) {
    RmMod *m = native_api_mod(api);
    return m ? rm_host_asset_read(m, path, out, len) : -1;
}
static void n_asset_free(void *p) { rm_host_asset_free(p); }
static int n_romfs_list_count(const RmHostApi *api, const char *dir) { (void)api; return rm_host_romfs_list_count(dir); }
static int n_romfs_list_at(const RmHostApi *api, const char *dir, int i, char *out, int outsz) { (void)api; return rm_host_romfs_list_at(dir, i, out, outsz); }
static int n_asset_list_count(const RmHostApi *api, const char *dir) { RmMod *m = native_api_mod(api); return m ? rm_host_asset_list_count(m, dir) : 0; }
static int n_asset_list_at(const RmHostApi *api, const char *dir, int i, char *out, int outsz) { RmMod *m = native_api_mod(api); return m ? rm_host_asset_list_at(m, dir, i, out, outsz) : 0; }
static int n_data_list_count(const RmHostApi *api, const char *dir) { RmMod *m = native_api_mod(api); return m ? rm_host_data_list_count(m, dir) : 0; }
static int n_data_list_at(const RmHostApi *api, const char *dir, int i, char *out, int outsz) { RmMod *m = native_api_mod(api); return m ? rm_host_data_list_at(m, dir, i, out, outsz) : 0; }
static void n_input_sticks(const RmHostApi *api, float *lx, float *ly, float *rx, float *ry) {
    (void)api; rm_host_input_sticks(lx, ly, rx, ry);
}
static int n_input_touch(const RmHostApi *api, float *x, float *y) { (void)api; return rm_host_input_touch(x, y); }
static int n_save_tx_begin(const RmHostApi *api) { (void)api; return rm_host_save_tx_begin(); }
static int n_save_tx_write(const RmHostApi *api, const char *rel, const void *data, int len) { (void)api; return rm_host_save_tx_write(rel, data, len); }
static int n_save_tx_delete(const RmHostApi *api, const char *rel) { (void)api; return rm_host_save_tx_delete(rel); }
static int n_save_tx_commit(const RmHostApi *api) { (void)api; return rm_host_save_tx_commit(); }
static int n_save_tx_discard(const RmHostApi *api) { (void)api; return rm_host_save_tx_discard(); }
static int n_save_tx_status(const RmHostApi *api) { (void)api; return rm_host_save_tx_status(); }
static int n_save_tx_recover(const RmHostApi *api) { (void)api; return rm_host_save_tx_recover(); }
// Optional scene submission, independent of the v17 table. A mod can submit
// during a hook or an HLE callback. Never call back into a mod from Vulkan.
static pthread_mutex_t scene_lock = PTHREAD_MUTEX_INITIALIZER;
static RmSceneFrame scene_frame;
static bool scene_enabled, scene_closed, scene_reset;
static atomic_bool scene_queued;

int rm_scene_pending(void) { return atomic_load_explicit(&scene_queued, memory_order_relaxed); }

void rm_scene_enable(void) {
    pthread_mutex_lock(&scene_lock);
    scene_enabled = true;
    pthread_mutex_unlock(&scene_lock);
}

static int scene_owner(RmMod *m) {
    if (!H->active || H->shutting_down || mod_skip(m) || m->rollback_done || m->failed) return -1;
    for (int i = 0; i < H->nmods; ++i) if (H->mods[i] == m) return i;
    return -1;
}

static RmMod *native_scene_mod(const RmHostApi *api) {
    if (!api || (g_native_running && g_native_running->native_api != api)) return NULL;
    for (int i = 0; i < H->nmods; ++i)
        if (H->mods[i]->native_api == api && H->mods[i]->is_native) return H->mods[i];
    return NULL;
}

RM_NATIVE_EXPORT int rm_native_pcm_v1(const RmHostApi *api, const RmPcmV1 *cmd) {
    RmMod *m = (RmMod *)g_native_running;
    return m && m->is_native && api && m->native_api == api ? rm_host_pcm(m, cmd) : -1;
}

int rm_host_pcm(RmMod *m, const RmPcmV1 *cmd) {
    if (!m || H->shutting_down || m->rollback_done || m->failed || !cmd || cmd->size < sizeof *cmd) return -1;
    if (cmd->op == RM_PCM_STORE ? m->active : mod_skip(m)) return -1;
    return rm_pcm_command(m, cmd);
}

RM_NATIVE_EXPORT int rm_native_scene_atlas_v1(const RmHostApi *api, const RmSceneAtlasV1 *atlas) {
    return rm_host_scene_atlas(native_scene_mod(api), atlas);
}

int rm_host_scene_atlas(RmMod *m, const RmSceneAtlasV1 *atlas) {
    int i = scene_owner(m);
    if (i < 0) return -1;
    pthread_mutex_lock(&scene_lock);
    int rc = scene_enabled && !scene_closed ? rm_scene_register(&scene_frame, (uint32_t)i, atlas) : -1;
    pthread_mutex_unlock(&scene_lock);
    return rc;
}

RM_NATIVE_EXPORT int rm_native_scene_submit_v1(const RmHostApi *api, const RmSceneBatchV1 *batch) {
    return rm_host_scene_submit(native_scene_mod(api), batch);
}

int rm_host_scene_submit(RmMod *m, const RmSceneBatchV1 *batch) {
    int i = scene_owner(m);
    if (i < 0) return -1;
    pthread_mutex_lock(&scene_lock);
    int rc = scene_enabled && !scene_closed ? rm_scene_append(&scene_frame, (uint32_t)i, batch) : -1;
    if (!rc) atomic_store_explicit(&scene_queued, true, memory_order_relaxed);
    pthread_mutex_unlock(&scene_lock);
    return rc;
}

const RmSceneFrame *rm_scene_take(void) {
    pthread_mutex_lock(&scene_lock);
    const RmSceneFrame *snapshot = !scene_closed && scene_frame.count ? &scene_frame : NULL;
    if (snapshot) scene_closed = true;
    pthread_mutex_unlock(&scene_lock);
    return snapshot;
}

// Never free an image while the render thread borrows a snapshot. Close
// submissions until present also retires the old GPU slots on a host reload.
static void scene_shutdown(void) {
    pthread_mutex_lock(&scene_lock);
    if (!scene_closed) {
        scene_frame.count = scene_frame.used = 0;
        if (scene_frame.images) {
            rm_scene_free_images(&scene_frame);
            scene_reset = true;
        }
    } else scene_reset = true;
    if (scene_reset) {
        scene_closed = true;
        atomic_store_explicit(&scene_queued, true, memory_order_relaxed);
    }
    pthread_mutex_unlock(&scene_lock);
}

int rm_scene_present(void) {
    if (!rm_scene_pending()) return 0;
    pthread_mutex_lock(&scene_lock);
    scene_frame.count = scene_frame.used = 0;
    atomic_store_explicit(&scene_queued, false, memory_order_relaxed);
    bool reset = scene_reset;
    if (reset) rm_scene_free_images(&scene_frame);
    scene_reset = scene_closed = false;
    pthread_mutex_unlock(&scene_lock);
    return reset;
}

void rm_controller_error(RmMod *m, const char *reason) {
    set_error("[rm:%s] controller: %.220s", m->id, reason);
    LOG("[rm] %s\n", H->last_error);
    callback_error(m);
}

int rm_host_register_controller(RmMod *m, const RmControllerV1 *s) {
    if (!m || m->active || m->failed || m->rollback_done || H->shutting_down || m->controller.version ||
        !s || s->size < sizeof *s || s->version != 1 || (!s->update && !s->hud && !s->monster)) {
        set_error("register_controller_v1: one nonempty controller per mod during init only"); return -1;
    }
    if (s->hud) {
        int h;
        if (rm_host_ui_panel_add_ex(m, m->id, 0, 1, (void *)s->hud, s->user, 0, NULL,
                                     0, 0, 0, 0, 0, 0, 0, &h)) return -1;
        H->panels[h - 1]->hud = s->hud;
        H->panels[h - 1]->active = 0;
        m->controller_panel = h;
    }
    m->controller = *s;
    return 0;
}

static void activate_content_callbacks(RmMod *m) {
    if (mod_skip(m) || m->rollback_done) return;
    m->style_hooks_ready = true;
    if (!m->controller.version) return;
    m->controller_ready = true;
    if (m->controller_panel) H->panels[m->controller_panel - 1]->active = 1;
}

RM_NATIVE_EXPORT int rm_native_register_controller_v1(const RmHostApi *api, const RmControllerV1 *s) {
    RmMod *m = g_native_running;
    return m && api && m->native_api == api && native_api_mod(api) == m ? rm_host_register_controller(m, s) : -1;
}

typedef struct {
    const RmMod *mod;
    RmMonsterOpFn call;
    void *ctx;
    unsigned budget;
} MonsterOpScope;
static __thread MonsterOpScope op_scope;

int rm_script_monster_op(const RmMod *m, RmMonsterOpV1 *op, const char *json, uint32_t len) {
    if (!m || op_scope.mod != m || !op_scope.call || !op_scope.budget || !op || op->size != sizeof *op ||
        op->version != 1 || !op->op || op->op > RM_MOP_CARRY || len > RM_MONSTER_OP_JSON_MAX ||
        (len && (!json || !((op->op >= RM_MOP_PROFILE && op->op <= RM_MOP_OVERLAY) || op->op == RM_MOP_MATERIAL || op->op == RM_MOP_NODE)))) return -1;
    RmMonsterOpV1 copy = *op;
    memset(copy.result, 0, sizeof copy.result);
    memset(copy.data, 0, sizeof copy.data);
    RmMonsterOpFn call = op_scope.call;
    --op_scope.budget;
    op_scope.call = NULL;
    int rc = call(op_scope.ctx, &copy, json, len);
    op_scope.call = call;
    if (rc) return -1;
    memcpy(op->result, copy.result, sizeof copy.result);
    memcpy(op->data, copy.data, sizeof copy.data);
    return 0;
}

RM_NATIVE_EXPORT int rm_native_monster_op_v1(const RmHostApi *api, RmMonsterOpV1 *op, const char *json, uint32_t len) {
    RmMod *m = g_native_running;
    return m && api && api == m->native_api ? rm_script_monster_op(m, op, json, len) : -1;
}

int rm_monster_hook(uint32_t owner, RmMonsterHookV1 *event) {
    return rm_monster_hook_scoped(owner, event, NULL, NULL);
}

int rm_monster_hook_scoped(uint32_t owner, RmMonsterHookV1 *event, RmMonsterOpFn call, void *ctx) {
    if (!owner || owner > (uint32_t)H->nmods || !H->initialized || H->shutting_down || !event ||
        event->size != sizeof *event || !event->event || event->event > RM_HOOK_HIT_ACCEPTED) return 0;
    RmMod *m = H->mods[owner - 1];
    bool registration = event->event == RM_HOOK_BATCH_RESULT;
    if (registration && ((monster_batch_owner & 0x3fffffffu) != owner || !(monster_batch_owner & 0x80000000u))) return 0;
    if (mod_skip(m) || (!registration && !m->controller_ready) || !m->controller.monster || m->controller_busy) return 0;
    if (registration) {
        // GU's startup scratch still contains the submitting batch, not an operation buffer.
        call = NULL;
        m->registration_events = true;
    }
    RmMonsterHookV1 copy = *event;
    memset(copy.result, 0, sizeof copy.result);
    RmMod *prev = g_native_running;
    RmCall *saved = t_lua_call;
    t_lua_call = NULL;
    g_native_running = m->is_native ? m : NULL;
    m->controller_busy = true;
    MonsterOpScope outer = op_scope;
    op_scope = (MonsterOpScope){m, call, ctx, 64};
    int ok = m->controller.monster(m->native_api, m->controller.user, &copy);
    op_scope = outer;
    m->controller_busy = false;
    g_native_running = prev;
    t_lua_call = saved;
    if (ok != 1) return 0;
    memcpy(event->result, copy.result, sizeof copy.result);
    return 1;
}

RM_NATIVE_EXPORT int rm_native_hud_add(const RmHostApi *api, const RmHudSpec *spec, int *handle) {
    RmMod *m = native_api_mod(api);
    if (!m || m->native_api != api || !handle || !spec || spec->version != RM_HUD_VERSION ||
        spec->size < sizeof *spec || !spec->draw) return -1;
    int h;
    if (rm_host_ui_panel_add_ex(m, m->id, 0, 1, (void *)spec->draw, spec->user, 0, NULL,
                                0, 0, 0, 0, 0, 0, 0, &h)) return -1;
    H->panels[h - 1]->hud = spec->draw;
    *handle = h;
    return 0;
}
static int n_ui_page_add(const RmHostApi *api, const char *title, RmActionFn fn, void *user, int *out_handle) {
    RmMod *m = native_api_mod(api);
    return m ? rm_host_ui_page_add(m, title, 0, 1, (void *)fn, user, 0, NULL, out_handle) : -1;
}
static int n_save_read(const RmHostApi *api, const char *rel, void **out, int *len, int max) { (void)api; return rm_host_save_read(rel, out, len, max); }
static int n_save_write(const RmHostApi *api, const char *rel, const void *data, int len) { (void)api; return rm_host_save_write(rel, data, len); }
static int n_save_delete(const RmHostApi *api, const char *rel) { (void)api; return rm_host_save_delete(rel); }
static int n_save_exists(const RmHostApi *api, const char *rel) { (void)api; return rm_host_save_exists(rel); }
static int n_data_read(const RmHostApi *api, const char *rel, void **out, int *len, int max) {
    RmMod *m = native_api_mod(api);
    return m ? rm_host_data_read(m, rel, out, len, max) : -1;
}
static int n_data_write(const RmHostApi *api, const char *rel, const void *data, int len) {
    RmMod *m = native_api_mod(api);
    return m ? rm_host_data_write(m, rel, data, len) : -1;
}
static int n_shared_set(const RmHostApi *api, const char *key, const void *data, int len) {
    RmMod *m = native_api_mod(api);
    return m ? rm_host_shared_set(m, key, data, len) : -1;
}
static int n_shared_get(const RmHostApi *api, const char *key, void **out, int *len) {
    RmMod *m = native_api_mod(api);
    return m ? rm_host_shared_get(m, key, out, len) : -1;
}
static int n_shared_delete(const RmHostApi *api, const char *key) {
    RmMod *m = native_api_mod(api);
    return m ? rm_host_shared_delete(m, key) : -1;
}
static int n_shared_exists(const RmHostApi *api, const char *key) {
    RmMod *m = native_api_mod(api);
    return m ? rm_host_shared_exists(m, key) : 0;
}
static int n_data_delete(const RmHostApi *api, const char *rel) {
    RmMod *m = native_api_mod(api);
    return m ? rm_host_data_delete(m, rel) : -1;
}
static int n_data_exists(const RmHostApi *api, const char *rel) {
    RmMod *m = native_api_mod(api);
    return m ? rm_host_data_exists(m, rel) : 0;
}
static int n_romfs_read(const RmHostApi *api, const char *path, void **out, int *len, int max) {
    (void)api; return rm_host_romfs_read(path, out, len, max);
}
static int n_romfs_exists(const RmHostApi *api, const char *path) { (void)api; return rm_host_romfs_exists(path); }
static int n_ui_texture_file(const RmHostApi *api, const char *path) {
    RmMod *m = native_api_mod(api);
    return m ? rm_host_ui_texture_file(m, path) : 0;
}
static int n_ui_texture_raw(const RmHostApi *api, const void *rgba, int w, int h) { (void)api; return rm_host_ui_texture_raw(rgba, w, h); }
static void n_ui_texture_destroy(int handle) { rm_host_ui_texture_destroy(handle); }
static void n_ui_space(float h) { rm_host_ui_space(h); }
static void n_ui_rect(float x, float y, float w, float h, uint32_t c) { rm_host_ui_rect(x, y, w, h, c); }
static void n_ui_line(float x1, float y1, float x2, float y2, float th, uint32_t c) { rm_host_ui_line(x1, y1, x2, y2, th, c); }
static void n_ui_text_at(float x, float y, const char *s, uint32_t c) { rm_host_ui_text_at(x, y, s, c); }
static void n_ui_image(int handle, float w, float h) { rm_host_ui_image(handle, w, h); }
static void n_ui_image_at(int handle, float x, float y, float w, float h) { rm_host_ui_image_at(handle, x, y, w, h); }
static void n_ui_progress(float x, float y, float w, float h, float frac, uint32_t fg, uint32_t bg) { rm_host_ui_progress(x, y, w, h, frac, fg, bg); }
static float n_ui_content_w(const RmHostApi *api) { (void)api; return rm_host_ui_content_w(); }
static float n_ui_content_h(const RmHostApi *api) { (void)api; return rm_host_ui_content_h(); }
static int n_insn_add(const RmHostApi *api, uint32_t addr, int phase, int priority, RmHookFn fn, void *user, int *out_handle) {
    RmMod *m = native_api_mod(api);
    return m ? rm_host_insn_add(m, addr, phase, priority, 0, 1, (void *)fn, user, 0, NULL, out_handle) : -1;
}
static int n_insn_skip(const RmHostApi *api, RmCallHandle *call, uint32_t next_pc) {
    RmMod *m = native_api_mod(api);
    return (m && call) ? rm_host_insn_skip(m, (long long)((RmCall *)call)->id, next_pc) : -1;
}
static int n_insn_remove(const RmHostApi *api, int handle) {
    RmMod *m = native_api_mod(api);
    return m ? rm_host_insn_remove(m, handle) : -1;
}
static int n_guest_read_bytes(const RmHostApi *api, uint32_t addr, void *out, int len) {
    RmMod *m = native_api_mod(api);
    return m ? rm_host_guest_read_bytes(m, addr, out, len) : -1;
}
static int n_guest_write_bytes(const RmHostApi *api, uint32_t addr, const void *data, int len) {
    RmMod *m = native_api_mod(api);
    return m ? rm_host_guest_write_bytes(m, addr, data, len) : -1;
}
static int n_guest_call(const RmHostApi *api, uint32_t addr, const uint32_t *args, int nargs, uint32_t *out) {
    RmMod *m = native_api_mod(api);
    return m ? rm_host_guest_call(m, addr, args, nargs, out) : -1;
}
// Keep the legacy 8-argument path untouched. Stage all spill words locally
// before writing guest memory. VFP doubles require an even pair of S slots;
// a later float may backfill a single hole until the first VFP spill.
static int native_guest_invoke(const RmHostApi *api, RmGuestCall *call, Cpu *tmp) {
    if (!api || !call ||
        call->size < sizeof *call || call->version != 1 || call->reserved ||
        call->argc > RM_GUEST_ARG_MAX || (call->argc && !call->args) ||
        call->addr >= HLE_BASE || !dispatch_lookup(call->addr)) return -1;
    Cpu *cur = guest_current();
    if (!cur || cur->r[13] < 0x8000u) return -1;
    // A native mod's game-thread HLE callback runs outside the RM dispatcher. Accept only a currently loaded mod's
    // exact table there; never substitute another mod's table while an RM callback is already being dispatched.
    if (g_native_running) {
        if (g_native_running->native_api != api) return -1;
    } else {
        int i = 0;
        for (; i < H->nmods; i++) {
            RmMod *m = H->mods[i];
            if (m->active && m->is_native && m->native_api == api) break;
        }
        if (i == H->nmods) return -1;
    }
    uint32_t sp = (cur->r[13] - 0x8000u) & ~15u;
    if (!sp || !kernel_mapped(sp, 0x8000u)) return -1;
    *tmp = *cur;
    uint32_t stack[2 * RM_GUEST_ARG_MAX] = {0}, saved[2 * RM_GUEST_ARG_MAX];
    unsigned core = 0, used = 0, words = 0;
    for (unsigned i = 0; i < call->argc; i++) {
        const RmGuestArg *arg = &call->args[i];
        if (arg->reserved) return -1;
        if (arg->kind == RM_GUEST_U32) {
            if (core < 4) tmp->r[core++] = arg->value.u32;
            else stack[words++] = arg->value.u32;
            continue;
        }
        if (arg->kind != RM_GUEST_F32 && arg->kind != RM_GUEST_F64) return -1;
        unsigned width = arg->kind == RM_GUEST_F64 ? 2 : 1;
        unsigned mask = (1u << width) - 1, slot = 0;
        while (slot < 16 && (used & (mask << slot))) slot += width;
        if (slot < 16) {
            used |= mask << slot;
            memcpy(&tmp->v.s[slot], &arg->value, 4 * width);
        } else {
            used = 0xffff;
            if (width == 2) words += words & 1;
            memcpy(stack + words, &arg->value, 4 * width);
            words += width;
        }
    }
    tmp->r[13] = sp;
    tmp->r[14] = 0;
    tmp->pc = call->addr;
    memcpy(saved, G2H(sp), words * 4);
    memcpy(G2H(sp), stack, words * 4);
    guest_run(tmp, 0);
    memcpy(G2H(sp), saved, words * 4);
    call->r0 = tmp->r[0];
    return 0;
}

RM_NATIVE_EXPORT int rm_native_guest_call_ex(const RmHostApi *api, RmGuestCall *call) {
    Cpu tmp;
    return native_guest_invoke(api, call, &tmp);
}

RM_NATIVE_EXPORT int rm_native_guest_call_fp_ex(const RmHostApi *api, RmGuestCall *call, RmGuestFpResult *out) {
    if (!out || out->size < sizeof *out || out->version != 1 || out->count < 1 || out->count > 4 ||
        (out->kind != RM_GUEST_F32 && out->kind != RM_GUEST_F64)) return -1;
    Cpu tmp;
    if (native_guest_invoke(api, call, &tmp)) return -1;
    if (out->kind == RM_GUEST_F32)
        memcpy(out->values.f32, tmp.v.f, out->count * sizeof(float));
    else
        memcpy(out->values.f64, tmp.v.df, out->count * sizeof(double));
    return 0;
}

static uint32_t n_guest_alloc(const RmHostApi *api, uint32_t size) {
    RmMod *m = native_api_mod(api);
    return m ? rm_host_guest_alloc(m, size) : 0;
}
static int n_guest_free(const RmHostApi *api, uint32_t addr) {
    RmMod *m = native_api_mod(api);
    return m ? rm_host_guest_free(m, addr) : -1;
}
static int n_guest_exec(const RmHostApi *api, uint32_t addr, const uint32_t *args, int nargs, uint32_t *out) {
    RmMod *m = native_api_mod(api);
    return m ? rm_host_guest_exec(m, addr, args, nargs, out) : -1;
}
static int n_guest_call_fp(const RmHostApi *api, uint32_t addr, const uint32_t *ints, int nints,
                           const float *floats, int nfloats, const double *doubles, int ndoubles,
                           uint32_t *out_r0, float *out_f0, double *out_d0) {
    RmMod *m = native_api_mod(api);
    return m ? rm_host_guest_call_fp(m, addr, ints, nints, floats, nfloats, doubles, ndoubles, out_r0, out_f0, out_d0) : -1;
}
static int n_guest_scan(const RmHostApi *api, const void *pat, int plen, uint32_t start, uint32_t size, uint32_t *out, int max) {
    RmMod *m = native_api_mod(api);
    return m ? rm_host_guest_scan(m, pat, plen, start, size, out, max) : -1;
}
static int n_patch_add(const RmHostApi *api, uint32_t addr, const void *bytes, int len, const char *label, int *out_handle) {
    RmMod *m = native_api_mod(api);
    return m ? rm_host_patch_add(m, addr, bytes, len, label, out_handle) : -1;
}
static int n_patch_remove(const RmHostApi *api, int handle) {
    RmMod *m = native_api_mod(api);
    return m ? rm_host_patch_remove(m, handle) : -1;
}
static uint32_t n_point_addr(const RmHostApi *api, const char *name) {
    (void)api;
    return rm_host_point_addr(name);
}
int rm_host_wasm_hook_add(RmMod *mod, const char *point, int phase, int priority, void *wfn, int flags, int *out_handle) {
    RmPoint *p = point_by_name(point);
    if (!p) { set_error("unknown or unavailable hook point: %s", point ? point : "?"); return -1; }
    if (!wfn) { set_error("wasm hook function missing"); return -1; }
    return hook_add_common(mod, p->addr, p->id, p->name, phase, priority, 0, flags, 0, NULL, NULL, 1, wfn, out_handle);
}
int rm_host_wasm_hook_add_addr(RmMod *mod, uint32_t addr, int phase, int priority, void *wfn, int flags, int *out_handle) {
    if (!wfn) { set_error("wasm hook function missing"); return -1; }
    return hook_add_common(mod, addr, 0, NULL, phase, priority, 0, flags, 0, NULL, NULL, 1, wfn, out_handle);
}
int rm_host_wasm_event_add(RmMod *mod, const char *name, int priority, void *wfn, int *out_handle) {
    if (!wfn) { set_error("wasm event function missing"); return -1; }
    return event_add_core(mod, name, priority, 0, 0, NULL, NULL, 1, wfn, out_handle);
}
static RmCall *wasm_ctx_call(RmMod *mod, long long call_id) {
    RmCall *c = active_call_by_id(call_id);
    if (!c || c->cur_mod != mod) return NULL;
    return c;
}
int rm_host_wasm_call_arg(RmMod *mod, long long call_id, int idx, uint32_t *out) {
    RmCall *c = wasm_ctx_call(mod, call_id);
    if (!c) { set_error("invalid or inactive call handle"); return -1; }
    return call_arg_common(c, mod, idx, out);
}
int rm_host_wasm_call_set_arg(RmMod *mod, long long call_id, int idx, uint32_t value) {
    RmCall *c = wasm_ctx_call(mod, call_id);
    if (!c) { set_error("invalid or inactive call handle"); return -1; }
    return call_set_arg_common(c, mod, idx, value);
}
int rm_host_wasm_call_result(RmMod *mod, long long call_id, uint32_t *out) {
    return rm_host_wasm_call_result_at(mod, call_id, 0, out);
}
int rm_host_wasm_call_set_result(RmMod *mod, long long call_id, uint32_t value) {
    return rm_host_wasm_call_set_result_at(mod, call_id, 0, value);
}
int rm_host_wasm_call_result_at(RmMod *mod, long long call_id, int idx, uint32_t *out) {
    RmCall *c = wasm_ctx_call(mod, call_id);
    if (!c || !out) { set_error("invalid or inactive call handle"); return -1; }
    if (idx < 0 || idx > 3) { set_error("result index out of range (0..3)"); return -1; }
    int slot = 0;
    uint32_t *p = call_result_ptr(c, idx, &slot);
    if (!p) { set_error("result index out of range (0..3)"); return -1; }
    *out = *p;
    call_note_read(c, mod, slot);
    return 0;
}
int rm_host_wasm_call_set_result_at(RmMod *mod, long long call_id, int idx, uint32_t value) {
    RmCall *c = wasm_ctx_call(mod, call_id);
    if (!c) { set_error("invalid or inactive call handle"); return -1; }
    if (idx < 0 || idx > 3) { set_error("result index out of range (0..3)"); return -1; }
    int slot = 0;
    uint32_t *p = call_result_ptr(c, idx, &slot);
    if (!p) { set_error("result index out of range (0..3)"); return -1; }
    *p = value;
    call_note_write(c, mod, slot, value);
    return 0;
}
int rm_host_wasm_call_arg_vfp(RmMod *mod, long long call_id, int idx, uint32_t *out) {
    RmCall *c = wasm_ctx_call(mod, call_id);
    if (!c || !out) { set_error("invalid or inactive call handle"); return -1; }
    return call_vfp_common(c, 0, idx, 0, out);
}
int rm_host_wasm_call_set_arg_vfp(RmMod *mod, long long call_id, int idx, uint32_t value) {
    RmCall *c = wasm_ctx_call(mod, call_id);
    if (!c) { set_error("invalid or inactive call handle"); return -1; }
    return call_vfp_common(c, 0, idx, 1, &value);
}
int rm_host_wasm_call_result_vfp(RmMod *mod, long long call_id, int idx, uint32_t *out) {
    RmCall *c = wasm_ctx_call(mod, call_id);
    if (!c || !out) { set_error("invalid or inactive call handle"); return -1; }
    return call_vfp_common(c, 1, idx, 0, out);
}
int rm_host_wasm_call_set_result_vfp(RmMod *mod, long long call_id, int idx, uint32_t value) {
    RmCall *c = wasm_ctx_call(mod, call_id);
    if (!c) { set_error("invalid or inactive call handle"); return -1; }
    return call_vfp_common(c, 1, idx, 1, &value);
}
int rm_host_wasm_call_next(RmMod *mod, long long call_id) {
    RmCall *c = wasm_ctx_call(mod, call_id);
    if (!c) { set_error("invalid or inactive call handle"); return -1; }
    return call_next_impl(c);
}
int rm_host_wasm_call_skip(RmMod *mod, long long call_id, uint32_t value) {
    RmCall *c = wasm_ctx_call(mod, call_id);
    if (!c) { set_error("invalid or inactive call handle"); return -1; }
    return call_skip_impl(c, value);
}

static int n_hook_add(const RmHostApi *api, const char *point, int phase, int priority, RmHookFn fn, void *user, int flags, int *out_handle) {
    RmMod *m = native_api_mod(api);
    if (!m || !fn) { set_error("hook_add: invalid arguments"); return -1; }
    RmPoint *p = point_by_name(point);
    if (!p) { set_error("unknown or unavailable hook point: %s", point ? point : "?"); return -1; }
    return hook_add_common(m, p->addr, p->id, p->name, phase, priority, 0, flags, 1, (void *)fn, user, 0, NULL, out_handle);
}
static int n_hook_add_addr(const RmHostApi *api, uint32_t addr, int phase, int priority, RmHookFn fn, void *user, int flags, int *out_handle) {
    RmMod *m = native_api_mod(api);
    if (!m || !fn) { set_error("hook_add_addr: invalid arguments"); return -1; }
    if (addr >= HLE_BASE || !dispatch_lookup(addr)) { set_error("hook address %08x is not a recompiled function entry", addr); return -1; }
    return hook_add_common(m, addr, 0, NULL, phase, priority, 0, flags, 1, (void *)fn, user, 0, NULL, out_handle);
}
RM_NATIVE_EXPORT int rm_native_style_query_v1(const RmHostApi *api, uint32_t actor) {
    return native_api_mod(api) ? (int)rm_host_style_query(actor) : 0;
}

RM_NATIVE_EXPORT int rm_native_style_filter_v1(const RmHostApi *api, int handle, uint32_t style_id, uint32_t actor_arg) {
    return rm_host_style_filter(native_api_mod(api), handle, style_id, actor_arg);
}

static int n_hook_remove(const RmHostApi *api, int handle) {
    RmMod *m = native_api_mod(api);
    return m ? rm_host_hook_remove(m, handle) : -1;
}

RM_NATIVE_EXPORT int rm_native_call_arm(const RmHostApi *api, RmCallHandle *handle, const RmArmEntry *spec) {
    if (!H || !spec || spec->version != RM_ARM_ENTRY_VERSION || spec->size < sizeof *spec ||
        !spec->entry || (spec->entry & 3u) || spec->entry > UINT32_MAX - 4u ||
        t_call_depth <= 0 || (void *)t_call_stack[t_call_depth - 1] != (void *)handle) return -1;
    RmCall *c = native_call_ctx(api, handle);
    if (!c || c->cur_mod->native_api != api || g_native_running != c->cur_mod || c->instruction_hook ||
        c->cur_phase != RM_HOOK_AROUND || !c->cpu) return -1;
    uint32_t entry = spec->entry;
    pthread_mutex_lock(&g_guest_arena_lock);
    RmGuestBlock *b = guest_block_at(entry);
    uint32_t lo = b ? b->addr : 0, size = b ? b->size : 0;
    pthread_mutex_unlock(&g_guest_arena_lock);
    if (!size || !kernel_mapped(lo, size)) return -1;
    interp_add_range(lo, lo + size);
    Cpu *cpu = c->cpu;
    uint32_t pc = cpu->pc, lr = cpu->r[14], sp = cpu->r[13];
    for (int i = 0; i < 4; i++) cpu->r[i] = c->args[i];
    cpu->pc = entry;
    guest_run(cpu, 1);
    cpu->pc = pc;
    cpu->r[14] = lr;
    cpu->r[13] = sp;
    c->result = cpu->r[0];
    return 0;
}

RM_NATIVE_EXPORT int rm_native_call_origin(const RmHostApi *api, RmCallHandle *handle, RmCallOrigin *out) {
    if (!H || !out || out->version != RM_CALL_ORIGIN_VERSION || out->size < sizeof *out ||
        t_call_depth <= 0 || (void *)t_call_stack[t_call_depth - 1] != (void *)handle) return -1;
    RmCall *c = native_call_ctx(api, handle);
    if (!c || c->cur_mod->native_api != api || g_native_running != c->cur_mod) return -1;
    out->entry_lr = c->entry_lr;
    out->entry_pc = c->addr;
    out->depth = (uint32_t)(t_call_depth - 1);
    out->flags = c->origin_flags;
    return 0;
}

static int n_call_arg(const RmHostApi *api, RmCallHandle *h, int index, uint32_t *out) {
    RmCall *c = native_call_ctx(api, h);
    RmMod *m = native_api_mod(api);
    if (!c || !m || !out) { set_error("invalid call handle"); return -1; }
    return call_arg_common(c, m, index, out);
}
static int n_call_set_arg(const RmHostApi *api, RmCallHandle *h, int index, uint32_t value) {
    RmCall *c = native_call_ctx(api, h);
    RmMod *m = native_api_mod(api);
    if (!c || !m) { set_error("invalid call handle"); return -1; }
    return call_set_arg_common(c, m, index, value);
}
static int n_call_result(const RmHostApi *api, RmCallHandle *h, uint32_t *out) {
    RmCall *c = native_call_ctx(api, h);
    RmMod *m = native_api_mod(api);
    if (!c || !out) { set_error("invalid call handle"); return -1; }
    *out = c->result;
    call_note_read(c, m, 8);
    return 0;
}
static int n_call_set_result(const RmHostApi *api, RmCallHandle *h, uint32_t value) {
    RmCall *c = native_call_ctx(api, h);
    RmMod *m = native_api_mod(api);
    if (!c) { set_error("invalid call handle"); return -1; }
    c->result = value;
    call_note_write(c, m, 8, value);
    return 0;
}
// Arguments are live until the terminal runs. AROUND may also supply a
// result directly by omitting call_next. Both views alias the same VFP bank.
static Cpu *native_fp_slot(const RmHostApi *api, RmCallHandle *h, uint32_t target, uint32_t index,
                           uint32_t limit, int writing) {
    if (t_call_depth <= 0 || (void *)t_call_stack[t_call_depth-1] != (void *)h) return NULL;
    RmCall *c = native_call_ctx(api, h);
    if (!c || c->instruction_hook || c->cur_mod->native_api != api || g_native_running != c->cur_mod) return NULL;
    int around = c->cur_phase == RM_HOOK_AROUND;
    int next = around && c->nframes && c->frames[c->nframes-1].next_called;
    if (target == RM_FP_ARGUMENT && index < limit && !next &&
        (around || c->cur_phase == RM_HOOK_BEFORE || c->cur_phase == RM_HOOK_REPLACE)) return c->cpu;
    if (target == RM_FP_RESULT && index == 0 &&
        (c->cur_phase == RM_HOOK_AFTER || next || (writing && (around || c->cur_phase == RM_HOOK_REPLACE))))
        return c->cpu;
    return NULL;
}

RM_NATIVE_EXPORT int rm_native_call_f32_get(const RmHostApi *api, RmCallHandle *h, RmF32 *v) {
    if (!v || v->size < sizeof *v || v->version != 1) return -1;
    Cpu *cpu = native_fp_slot(api, h, v->target, v->index, 16, 0);
    if (!cpu) return -1;
    memcpy(&v->value, &cpu->v.f[v->index], sizeof v->value);
    return 0;
}

RM_NATIVE_EXPORT int rm_native_call_f32_set(const RmHostApi *api, RmCallHandle *h, const RmF32 *v) {
    if (!v || v->size < sizeof *v || v->version != 1) return -1;
    Cpu *cpu = native_fp_slot(api, h, v->target, v->index, 16, 1);
    if (!cpu) return -1;
    memcpy(&cpu->v.f[v->index], &v->value, sizeof v->value);
    return 0;
}

RM_NATIVE_EXPORT int rm_native_call_f64_get(const RmHostApi *api, RmCallHandle *h, RmF64 *v) {
    if (!v || v->size < sizeof *v || v->version != 1) return -1;
    Cpu *cpu = native_fp_slot(api, h, v->target, v->index, 8, 0);
    if (!cpu) return -1;
    memcpy(&v->value, &cpu->v.df[v->index], sizeof v->value);
    return 0;
}

RM_NATIVE_EXPORT int rm_native_call_f64_set(const RmHostApi *api, RmCallHandle *h, const RmF64 *v) {
    if (!v || v->size < sizeof *v || v->version != 1) return -1;
    Cpu *cpu = native_fp_slot(api, h, v->target, v->index, 8, 1);
    if (!cpu) return -1;
    memcpy(&cpu->v.df[v->index], &v->value, sizeof v->value);
    return 0;
}

// Optional rm_native_call_frame_v1: extended hook call-frame access (Lua/WASM use the same core helpers).
static int ncf_arg(const RmHostApi *api, RmCallHandle *h, int index, uint32_t *out) {
    RmCall *c = native_call_ctx(api, h);
    RmMod *m = native_api_mod(api);
    if (!c || !m || !out) { set_error("invalid call handle"); return -1; }
    return call_arg_common(c, m, index, out);
}
static int ncf_set_arg(const RmHostApi *api, RmCallHandle *h, int index, uint32_t value) {
    RmCall *c = native_call_ctx(api, h);
    RmMod *m = native_api_mod(api);
    if (!c || !m) { set_error("invalid call handle"); return -1; }
    return call_set_arg_common(c, m, index, value);
}
static int ncf_result(const RmHostApi *api, RmCallHandle *h, int index, uint32_t *out) {
    RmCall *c = native_call_ctx(api, h);
    RmMod *m = native_api_mod(api);
    if (!c || !m || !out) { set_error("invalid call handle"); return -1; }
    if (index < 0 || index > 3) { set_error("result index out of range (0..3)"); return -1; }
    int slot = 0;
    uint32_t *p = call_result_ptr(c, index, &slot);
    if (!p) { set_error("result index out of range (0..3)"); return -1; }
    *out = *p;
    call_note_read(c, m, slot);
    return 0;
}
static int ncf_set_result(const RmHostApi *api, RmCallHandle *h, int index, uint32_t value) {
    RmCall *c = native_call_ctx(api, h);
    RmMod *m = native_api_mod(api);
    if (!c || !m) { set_error("invalid call handle"); return -1; }
    if (index < 0 || index > 3) { set_error("result index out of range (0..3)"); return -1; }
    int slot = 0;
    uint32_t *p = call_result_ptr(c, index, &slot);
    if (!p) { set_error("result index out of range (0..3)"); return -1; }
    *p = value;
    call_note_write(c, m, slot, value);
    return 0;
}
static int ncf_vfp_arg(const RmHostApi *api, RmCallHandle *h, int index, uint32_t *out) {
    RmCall *c = native_call_ctx(api, h);
    if (!c || !out) { set_error("invalid call handle"); return -1; }
    if (g_native_running != c->cur_mod || c->cur_mod->native_api != api) { set_error("invalid call handle"); return -1; }
    return call_vfp_common(c, 0, index, 0, out);
}
static int ncf_set_vfp_arg(const RmHostApi *api, RmCallHandle *h, int index, uint32_t value) {
    RmCall *c = native_call_ctx(api, h);
    if (!c) { set_error("invalid call handle"); return -1; }
    if (g_native_running != c->cur_mod || c->cur_mod->native_api != api) { set_error("invalid call handle"); return -1; }
    return call_vfp_common(c, 0, index, 1, &value);
}
static int ncf_vfp_result(const RmHostApi *api, RmCallHandle *h, int index, uint32_t *out) {
    RmCall *c = native_call_ctx(api, h);
    if (!c || !out) { set_error("invalid call handle"); return -1; }
    if (g_native_running != c->cur_mod || c->cur_mod->native_api != api) { set_error("invalid call handle"); return -1; }
    return call_vfp_common(c, 1, index, 0, out);
}
static int ncf_set_vfp_result(const RmHostApi *api, RmCallHandle *h, int index, uint32_t value) {
    RmCall *c = native_call_ctx(api, h);
    if (!c) { set_error("invalid call handle"); return -1; }
    if (g_native_running != c->cur_mod || c->cur_mod->native_api != api) { set_error("invalid call handle"); return -1; }
    return call_vfp_common(c, 1, index, 1, &value);
}
static const RmNativeCallFrameV1 g_call_frame_api = {
    sizeof g_call_frame_api, RM_CALL_FRAME_API_VERSION,
    ncf_arg, ncf_set_arg, ncf_result, ncf_set_result,
    ncf_vfp_arg, ncf_set_vfp_arg, ncf_vfp_result, ncf_set_vfp_result,
};
RM_NATIVE_EXPORT const RmNativeCallFrameV1 *rm_native_call_frame_v1(void) { return &g_call_frame_api; }

static int n_hit_context(const RmHostApi *api, RmCallHandle *h, RmHitInfo *out) {
    RmCall *c = native_call_ctx(api, h);
    RmMod *m = native_api_mod(api);
    if (!c || !out) { set_error("invalid call handle"); return -1; }
    return rm_host_hit_context(m, c->id, out, NULL);
}
RM_NATIVE_EXPORT int rm_native_hit_detail_v1(const RmHostApi *api, RmCallHandle *h, RmHitDetailV1 *out) {
    RmCall *c = native_call_ctx(api, h);
    RmHitInfo info;
    return c && out && c->cur_mod->native_api == api ? rm_host_hit_context(c->cur_mod, c->id, &info, out) : -1;
}
static int n_call_next(const RmHostApi *api, RmCallHandle *h) {
    RmCall *c = native_call_ctx(api, h);
    if (!c) { set_error("invalid or inactive call handle"); return -1; }
    return call_next_impl(c);
}
static int n_call_skip(const RmHostApi *api, RmCallHandle *h, uint32_t value) {
    RmCall *c = native_call_ctx(api, h);
    if (!c) { set_error("invalid or inactive call handle"); return -1; }
    return call_skip_impl(c, value);
}

static int n_event_add(const RmHostApi *api, const char *name, int priority, RmEventFn fn, void *user, int *out_handle) {
    RmMod *m = native_api_mod(api);
    if (!m || !fn) { set_error("event_add: invalid arguments"); return -1; }
    return event_add_core(m, name, priority, 0, 1, (void *)fn, user, 0, NULL, out_handle);
}
static int n_event_remove(const RmHostApi *api, int handle) {
    RmMod *m = native_api_mod(api);
    return m ? rm_host_event_remove(m, handle) : -1;
}
static int n_guest_read_u32(const RmHostApi *api, uint32_t addr, uint32_t *out) {
    RmMod *m = native_api_mod(api);
    return m ? rm_host_guest_read32(m, addr, out) : -1;
}
static int n_guest_write_u32(const RmHostApi *api, uint32_t addr, uint32_t value) {
    RmMod *m = native_api_mod(api);
    return m ? rm_host_guest_write32(m, addr, value) : -1;
}
static void n_log(const RmHostApi *api, int level, const char *msg) {
    RmMod *m = native_api_mod(api);
    if (m) rm_host_log(m, level, msg);
}
static void n_notify(const RmHostApi *api, const char *title, const char *text) {
    RmMod *m = native_api_mod(api);
    if (m) rm_host_notify(m, title, text);
}
static int n_mod_loaded(const RmHostApi *api, const char *id) {
    RmMod *m = native_api_mod(api);
    return rm_host_mod_loaded(m, id);
}
static const char *n_mod_version(const RmHostApi *api, const char *id) {
    RmMod *m = native_api_mod(api);
    return rm_host_mod_version(m, id);
}
static uint32_t n_game_base(const RmHostApi *api) {
    (void)api;
    return rm_host_game_base();
}
static const char *n_last_error(const RmHostApi *api) {
    (void)api;
    return rm_host_last_error();
}


// ----------------------------------------------------------------------------- v18 capabilities / lifecycle / readiness

// Stage hooks are one-shot callbacks bound to an owner mod. Native hooks use RmLifecycleFn; Lua hooks keep a
// registry reference and are invoked/released through runtime_mod_lua.c. All are cleared on rollback/shutdown.
typedef struct RmStageHook {
    RmMod *mod;
    int stage;
    int native;
    RmLifecycleFn fn;
    void *user;
    int lua_ref;
    int active;
    int handle;
} RmStageHook;

static RmStageHook *g_stage_hooks;
static int g_nstage_hooks, g_cap_stage_hooks;
static int g_next_stage_handle = 1;
static int g_stage = RM_STAGE_PRE_REGISTER;

#include "runtime_mod_camera.inc"

static const char *stage_name(int stage) {
    switch (stage) {
        case RM_STAGE_PRE_REGISTER: return "pre_register";
        case RM_STAGE_REGISTER: return "register";
        case RM_STAGE_SETUP: return "setup";
        case RM_STAGE_READY: return "ready";
        case RM_STAGE_SHUTDOWN: return "shutdown";
        default: return "?";
    }
}

// Optional Effekseer export on Windows x64 and Android. Regular builds omit it.
static int host_effects_export_available(void) {
#ifdef _WIN32
    HMODULE self = GetModuleHandleA(NULL);
    return self && GetProcAddress(self, "rm_native_effects_v1") != NULL;
#else
    return dlsym(RTLD_DEFAULT, "rm_native_effects_v1") != NULL;
#endif
}

static void capability_lookup(uint32_t capability_id, uint32_t *out_supported, uint32_t *out_version, uint32_t *out_flags) {
    uint32_t supported = 0, version = 0, flags = 0;
    switch (capability_id) {
        case RM_CAP_LIFECYCLE_V1: supported = 1; version = 1; break;
        case RM_CAP_ENVIRONMENT_V1: supported = 1; version = 1; break;
        case RM_CAP_CONTENT32_V1: break;  // reserved placeholder for U28b
        case RM_CAP_ICON16_V1: supported = 1; version = 1; break;  // U29: u16 icon slots (claim 128..65535; GU side u16)
        case RM_CAP_CONTENT32_CATALOG_V1: supported = 1; version = 1; break;  // U28a: 8 catalog-only kinds, host-side u32
        case RM_CAP_RENDER_EFFECTS_V1:
            if (host_effects_export_available()) { supported = 1; version = 1; flags = RM_CAP_FLAG_EXPERIMENTAL; }
            break;
        default: break;
    }
    if (out_supported) *out_supported = supported;
    if (out_version) *out_version = version;
    if (out_flags) *out_flags = flags;
}

int rm_host_capability_query(uint32_t capability_id, uint32_t *out_supported, uint32_t *out_version, uint32_t *out_flags) {
    capability_lookup(capability_id, out_supported, out_version, out_flags);
    return 0;
}

static int stage_hook_count(void) {
    int n = 0;
    for (int i = 0; i < g_nstage_hooks; i++)
        if (g_stage_hooks[i].active) n++;
    return n;
}

static int stage_allowed(int stage) {
    return stage == RM_STAGE_SETUP || stage == RM_STAGE_READY || stage == RM_STAGE_SHUTDOWN;
}

static int stage_hook_add(RmMod *m, int stage, int native, RmLifecycleFn fn, void *user, int lua_ref, int *out_handle) {
    if (!m || !stage_allowed(stage) || (native ? !fn : lua_ref < 0)) { set_error("lifecycle register: invalid owner/stage/callback"); return -1; }
    int owned = 0;
    for (int i = 0; i < g_nstage_hooks; i++)
        if (g_stage_hooks[i].active && g_stage_hooks[i].mod == m) owned++;
    if (owned >= 16) { set_error("lifecycle register: too many stage hooks for this mod (max 16)"); return -1; }
    if (g_nstage_hooks >= 256) { set_error("lifecycle register: too many stage hooks (max 256)"); return -1; }
    if (g_nstage_hooks >= g_cap_stage_hooks) {
        int cap = g_cap_stage_hooks ? g_cap_stage_hooks * 2 : 16;
        RmStageHook *na = realloc(g_stage_hooks, (size_t)cap * sizeof *na);
        if (!na) { set_error("out of memory"); return -1; }
        g_stage_hooks = na; g_cap_stage_hooks = cap;
    }
    RmStageHook *h = &g_stage_hooks[g_nstage_hooks++];
    memset(h, 0, sizeof *h);
    h->mod = m; h->stage = stage; h->native = native; h->fn = fn; h->user = user; h->lua_ref = lua_ref; h->active = 1;
    h->handle = g_next_stage_handle++;
    if (out_handle) *out_handle = h->handle;
    return 0;
}

static void stage_hooks_fire(int stage) {
    for (int i = 0; i < g_nstage_hooks; i++) {
        RmStageHook *h = &g_stage_hooks[i];
        if (!h->active || h->stage != stage || !h->mod) continue;
        RmMod *m = h->mod;
        h->active = 0;
        if (!m->active || m->failed || m->rollback_done) {
            if (!h->native && h->lua_ref >= 0 && m->lua_priv) { rm_lua_stage_hook_release(m, h->lua_ref); h->lua_ref = -1; }
            continue;
        }
        if (h->native) {
            RmLifecycleFn fn = h->fn;
            void *user = h->user;
            const RmHostApi *api = (const RmHostApi *)m->native_api;
            if (fn) fn(api ? api : &g_native_api, user, stage);
        } else if (h->lua_ref >= 0) {
            rm_lua_stage_hook_invoke(m, h->lua_ref, stage);
            if (m->lua_priv) rm_lua_stage_hook_release(m, h->lua_ref);
            h->lua_ref = -1;
        }
    }
}

static void stage_hooks_drop_owner(RmMod *m) {
    for (int i = 0; i < g_nstage_hooks; i++) {
        RmStageHook *h = &g_stage_hooks[i];
        if (!h->active || h->mod != m) continue;
        h->active = 0;
        if (!h->native && h->lua_ref >= 0 && m && m->lua_priv) { rm_lua_stage_hook_release(m, h->lua_ref); h->lua_ref = -1; }
    }
}

static void stage_hooks_clear_all(void) {
    for (int i = 0; i < g_nstage_hooks; i++) {
        RmStageHook *h = &g_stage_hooks[i];
        if (!h->native && h->lua_ref >= 0 && h->mod && h->mod->lua_priv) rm_lua_stage_hook_release(h->mod, h->lua_ref);
        h->lua_ref = -1; h->active = 0;
    }
    free(g_stage_hooks);
    g_stage_hooks = NULL; g_nstage_hooks = g_cap_stage_hooks = 0;
}

static void set_stage(int stage) {
    if (g_stage == stage) return;
    g_stage = stage;
    LOG("[rm] lifecycle stage: %s\n", stage_name(stage));
    stage_hooks_fire(stage);
}

int rm_host_stage(void) { return g_stage; }

static int host_mod_ready_internal(const RmMod *m) {
    if (!m || !m->active || m->failed || m->rollback_done) return 0;
    if (g_stage != RM_STAGE_READY) return 0;
    if (!m->style_hooks_ready) return 0;
    if (m->controller.version && !m->controller_ready) return 0;
    return 1;
}

int rm_host_mod_ready(const char *id) {
    if (!id || !*id) return 0;
    for (int i = 0; i < H->nmods; i++)
        if (H->mods[i] && !strcmp(H->mods[i]->id, id)) return host_mod_ready_internal(H->mods[i]);
    return 0;
}

static void copy_reason(char *dst, size_t cap, const char *src) {
    if (!dst || !cap) return;
    if (!src) { dst[0] = 0; return; }
    size_t n = strlen(src);
    if (n >= cap) {
        n = cap - 1;
        while (n && ((unsigned char)src[n] & 0xc0) == 0x80) n--;
    }
    memcpy(dst, src, n);
    dst[n] = 0;
}

static int mod_state_lookup(const char *id, int *out_state, int *out_stage, char *reason, size_t reason_cap) {
    if (!id || !*id) return -1;
    int state = RM_MOD_STATE_ABSENT;
    RmMod *m = NULL;
    for (int i = 0; i < H->nmods; i++)
        if (H->mods[i] && !strcmp(H->mods[i]->id, id)) { m = H->mods[i]; break; }
    RmKnown *k = known_find(id);
    int batch = k ? atomic_load(&k->batch) : BATCH_NONE;
    int content_failed = k && (batch == BATCH_REJECTED || batch == BATCH_UNAVAILABLE);
    if (m) {
        if (m->failed || m->rollback_done || content_failed) state = RM_MOD_STATE_FAILED;
        else if (host_mod_ready_internal(m)) state = RM_MOD_STATE_READY;
        else if (g_stage == RM_STAGE_REGISTER || !m->active) state = RM_MOD_STATE_REGISTERING;
        else state = RM_MOD_STATE_SETUP;
    } else if (k) {
        if (k->failed || content_failed) state = RM_MOD_STATE_FAILED;
        else if (!k->enabled && !k->boot_enabled) state = RM_MOD_STATE_DISABLED;
        else state = (g_stage == RM_STAGE_REGISTER) ? RM_MOD_STATE_REGISTERING : RM_MOD_STATE_SETUP;
    }
    const char *why = "";
    if (state == RM_MOD_STATE_FAILED) {
        if (k && k->diagnostic[0]) why = k->diagnostic;
        else if (H->last_init_error[0]) {
            size_t n = strlen(id);
            if (!strncmp(H->last_init_error, id, n) && H->last_init_error[n] == ':') {
                why = H->last_init_error + n;
                while (*why == ':' || *why == ' ') why++;
            }
        }
    }
    if (out_state) *out_state = state;
    if (out_stage) *out_stage = g_stage;
    copy_reason(reason, reason_cap, why);
    return 0;
}

int rm_host_mod_state(const char *id, int *out_state, int *out_stage, char *reason, size_t reason_cap) {
    return mod_state_lookup(id, out_state, out_stage, reason, reason_cap);
}

int rm_host_stage_hook_add_lua(void *owner, int stage, int lua_ref, int *out_handle) {
    RmMod *m = (RmMod *)owner;
    if (!m || !out_handle || lua_ref < 0) { set_error("on_stage: invalid arguments"); return -1; }
    if (m->active || m->failed || m->rollback_done || H->shutting_down || g_stage != RM_STAGE_REGISTER) {
        set_error("on_stage: only during mod init");
        return -1;
    }
    return stage_hook_add(m, stage, 0, NULL, NULL, lua_ref, out_handle);
}

int rm_host_stage_hook_remove_lua(void *owner, int handle) {
    RmMod *m = (RmMod *)owner;
    if (!m || handle <= 0) return -1;
    for (int i = 0; i < g_nstage_hooks; i++) {
        RmStageHook *h = &g_stage_hooks[i];
        if (h->handle != handle || h->mod != m || !h->active) continue;
        h->active = 0;
        if (!h->native && h->lua_ref >= 0 && m->lua_priv) { rm_lua_stage_hook_release(m, h->lua_ref); h->lua_ref = -1; }
        return 0;
    }
    return -1;
}

// Native v18 table entry points (only reachable through a v18 table).
static int n_capability_query(const RmHostApi *api, RmCapabilityQueryV1 *q) {
    RmMod *m = native_api_mod(api);
    if (!m || !q || q->size < sizeof *q || q->version != RM_NATIVE_CAPABILITY_V1 || q->flags != 0) {
        set_error("capability_query: invalid query (size=%zu, version=%u, flags=%u)",
                  q ? (size_t)q->size : (size_t)0, q ? q->version : 0u, q ? q->flags : 0u);
        return -1;
    }
    uint32_t supported = 0, version = 0, flags = 0;
    capability_lookup(q->capability_id, &supported, &version, &flags);
    q->supported = supported;
    q->capability_version = version;
    q->flags = flags;
    return 0;
}

static int n_lifecycle_register(const RmHostApi *api, const RmLifecycleOpsV1 *ops) {
    RmMod *m = g_native_running;
    if (!m || !api || m->native_api != api || native_api_mod(api) != m || m->active || m->failed || m->rollback_done ||
        H->shutting_down || g_stage != RM_STAGE_REGISTER) {
        set_error("lifecycle_register: only the initializing mod may register (during rmod_init)");
        return -1;
    }
    if (!ops || ops->size < sizeof *ops || ops->version != RM_NATIVE_LIFECYCLE_V1 || ops->flags != 0 || !ops->fn ||
        !stage_allowed((int)ops->stage)) {
        set_error("lifecycle_register: invalid ops (need size=%zu version=1 flags=0, stage=setup|ready|shutdown, fn)",
                  sizeof(RmLifecycleOpsV1));
        return -1;
    }
    return stage_hook_add(m, (int)ops->stage, 1, ops->fn, ops->user, -1, NULL);
}

static int n_environment_get(const RmHostApi *api, RmEnvironmentV1 *out) {
    RmMod *m = native_api_mod(api);
    if (!m || !out || out->size < sizeof *out || out->version != RM_NATIVE_ENVIRONMENT_V1) {
        set_error("environment_get: invalid out (need size=%zu version=1)", sizeof(RmEnvironmentV1));
        return -1;
    }
    out->mode = RM_ENV_CLIENT;
    out->flags = 0;
    return 0;
}

RM_NATIVE_EXPORT int rm_mod_ready_v1(const RmHostApi *api, const char *id) {
    (void)api;
    return rm_host_mod_ready(id);
}

RM_NATIVE_EXPORT int rm_mod_state_v1(const RmHostApi *api, const char *id, RmModStateV1 *out) {
    (void)api;
    if (!id || !*id || !out || out->size < sizeof *out || out->version != RM_MOD_STATE_V1) return -1;
    int state = RM_MOD_STATE_ABSENT, stage = g_stage;
    char reason[128] = "";
    if (mod_state_lookup(id, &state, &stage, reason, sizeof reason) != 0) return -1;
    out->state = (uint32_t)state;
    out->stage = (uint32_t)stage;
    memcpy(out->reason, reason, sizeof out->reason);
    out->reason[sizeof out->reason - 1] = 0;
    return 0;
}

static void init_native_api(void) {
    memset(&g_native_api, 0, sizeof g_native_api);
    g_native_api.size = (uint32_t)sizeof g_native_api;
    g_native_api.version = RM_NATIVE_API_VERSION;
    g_native_api.ctx = NULL;
    g_native_api.setting_bool = n_setting_bool;
    g_native_api.setting_int = n_setting_int;
    g_native_api.setting_choice = n_setting_choice;
    g_native_api.config_get_bool = n_config_get_bool;
    g_native_api.config_get_int = n_config_get_int;
    g_native_api.config_get_choice = n_config_get_choice;
    g_native_api.config_get_text = n_config_get_text;
    g_native_api.config_get_float = n_config_get_float;
    g_native_api.setting_text = n_setting_text;
    g_native_api.setting_float = n_setting_float;
    g_native_api.setting_action = n_setting_action;
    g_native_api.setting_locale = n_setting_locale;
    g_native_api.hook_add = n_hook_add;
    g_native_api.hook_add_addr = n_hook_add_addr;
    g_native_api.hook_remove = n_hook_remove;
    g_native_api.call_arg = n_call_arg;
    g_native_api.call_set_arg = n_call_set_arg;
    g_native_api.call_result = n_call_result;
    g_native_api.call_set_result = n_call_set_result;
    g_native_api.hit_context = n_hit_context;
    g_native_api.call_next = n_call_next;
    g_native_api.call_skip = n_call_skip;
    g_native_api.event_add = n_event_add;
    g_native_api.event_remove = n_event_remove;
    g_native_api.guest_read_u32 = n_guest_read_u32;
    g_native_api.guest_write_u32 = n_guest_write_u32;
    g_native_api.guest_read_bytes = n_guest_read_bytes;
    g_native_api.guest_write_bytes = n_guest_write_bytes;
    g_native_api.guest_call = n_guest_call;
    g_native_api.guest_alloc = n_guest_alloc;
    g_native_api.guest_free = n_guest_free;
    g_native_api.guest_exec = n_guest_exec;
    g_native_api.guest_call_fp = n_guest_call_fp;
    g_native_api.guest_scan = n_guest_scan;
    g_native_api.patch_add = n_patch_add;
    g_native_api.patch_remove = n_patch_remove;
    g_native_api.point_addr = n_point_addr;
    g_native_api.insn_add = n_insn_add;
    g_native_api.insn_remove = n_insn_remove;
    g_native_api.insn_skip = n_insn_skip;
    g_native_api.ui_panel_add = n_ui_panel_add;
    g_native_api.ui_panel_remove = n_ui_panel_remove;
    g_native_api.ui_text = n_ui_text;
    g_native_api.ui_button = n_ui_button;
    g_native_api.ui_checkbox = n_ui_checkbox;
    g_native_api.ui_slider = n_ui_slider;
    g_native_api.ui_input = n_ui_input;
    g_native_api.ui_select = n_ui_select;
    g_native_api.ui_table = n_ui_table;
    g_native_api.ui_tree = n_ui_tree;
    g_native_api.ui_tree_end = n_ui_tree_end;
    g_native_api.asset_read = n_asset_read;
    g_native_api.asset_free = n_asset_free;
    g_native_api.romfs_read = n_romfs_read;
    g_native_api.romfs_exists = n_romfs_exists;
    g_native_api.save_read = n_save_read;
    g_native_api.save_write = n_save_write;
    g_native_api.save_delete = n_save_delete;
    g_native_api.save_exists = n_save_exists;
    g_native_api.data_read = n_data_read;
    g_native_api.data_write = n_data_write;
    g_native_api.shared_set = n_shared_set;
    g_native_api.shared_get = n_shared_get;
    g_native_api.shared_delete = n_shared_delete;
    g_native_api.shared_exists = n_shared_exists;
    g_native_api.data_delete = n_data_delete;
    g_native_api.data_exists = n_data_exists;
    g_native_api.romfs_list_count = n_romfs_list_count;
    g_native_api.romfs_list_at = n_romfs_list_at;
    g_native_api.asset_list_count = n_asset_list_count;
    g_native_api.asset_list_at = n_asset_list_at;
    g_native_api.data_list_count = n_data_list_count;
    g_native_api.data_list_at = n_data_list_at;
    g_native_api.input_sticks = n_input_sticks;
    g_native_api.input_touch = n_input_touch;
    g_native_api.save_tx_begin = n_save_tx_begin;
    g_native_api.save_tx_write = n_save_tx_write;
    g_native_api.save_tx_delete = n_save_tx_delete;
    g_native_api.save_tx_commit = n_save_tx_commit;
    g_native_api.save_tx_discard = n_save_tx_discard;
    g_native_api.save_tx_status = n_save_tx_status;
    g_native_api.save_tx_recover = n_save_tx_recover;
    g_native_api.ui_page_add = n_ui_page_add;
    g_native_api.input_down = n_input_down;
    g_native_api.input_pressed = n_input_pressed;
    g_native_api.input_released = n_input_released;
    g_native_api.input_key_pressed = n_input_key_pressed;
    g_native_api.input_mouse = n_input_mouse;
    g_native_api.input_mouse_free = n_input_mouse_free;
    g_native_api.keybind_rows = n_keybind_rows;
    g_native_api.keybind_get = n_keybind_get;
    g_native_api.keybind_mod = n_keybind_mod;
    g_native_api.keybind_set = n_keybind_set;
    g_native_api.net_tcp_connect = n_net_tcp_connect;
    g_native_api.net_tcp_listen = n_net_tcp_listen;
    g_native_api.net_accept = n_net_accept;
    g_native_api.net_send = n_net_send;
    g_native_api.net_recv = n_net_recv;
    g_native_api.net_udp_open = n_net_udp_open;
    g_native_api.net_sendto = n_net_sendto;
    g_native_api.net_recvfrom = n_net_recvfrom;
    g_native_api.net_close = n_net_close;
    g_native_api.net_resolve = n_net_resolve;
    g_native_api.ui_panel_add_ex = n_ui_panel_add_ex;
    g_native_api.ui_texture_file = n_ui_texture_file;
    g_native_api.ui_texture_raw = n_ui_texture_raw;
    g_native_api.ui_texture_destroy = n_ui_texture_destroy;
    g_native_api.ui_space = n_ui_space;
    g_native_api.ui_rect = n_ui_rect;
    g_native_api.ui_line = n_ui_line;
    g_native_api.ui_text_at = n_ui_text_at;
    g_native_api.ui_image = n_ui_image;
    g_native_api.ui_image_at = n_ui_image_at;
    g_native_api.ui_progress = n_ui_progress;
    g_native_api.ui_content_w = n_ui_content_w;
    g_native_api.ui_content_h = n_ui_content_h;
    g_native_api.log = n_log;
    g_native_api.notify = n_notify;
    g_native_api.mod_loaded = n_mod_loaded;
    g_native_api.mod_version = n_mod_version;
    g_native_api.game_base = n_game_base;
    g_native_api.last_error = n_last_error;
    g_native_api.capability_query = n_capability_query;
    g_native_api.lifecycle_register = n_lifecycle_register;
    g_native_api.environment_get = n_environment_get;
}

// ----------------------------------------------------------------------------- loader / manifest

typedef struct RmManifest {
    char id[64], folder[256], name[64], version[16], kind[16], lua[128], native[128], wasm[128], aot[128], aot_x86_64[128], aot_aarch64[128], engine[16];
    char author[64], description[256], homepage[128], license[48];  // optional manifest metadata (list/panel)
    uint32_t api;
    uint32_t native_abi_min, native_abi_max;
    int manifest_ok;  // parse_manifest succeeded: declared_abi/capabilities may be trusted for the report
    int environment;  // 0=client (default), 1=server, 2=both (W6/U30 Stage 1)
    RmCapabilityReq requires_caps[RM_MAX_CAPABILITY_REQS]; int nrequires_caps;
    RmCapabilityReq optional_caps[RM_MAX_CAPABILITY_REQS]; int noptional_caps;
    uint64_t memory_max, instruction_limit;
    int timeout_ms;
    int jit;  // 2 auto, 1 on, 0 off
    float startup_aspect;  // [mod] startup_aspect (0: none): the picture shape a mod asks for at launch (config.c)
    RmDep deps[RM_MAX_DEPS];
    int ndeps;
    char provides[RM_MAX_PROVIDES][64];  // [mod] provides aliases; usable in deps/conflicts/load_order
    int nprovides;
    char after[RM_MAX_ORDER][64];
    int nafter;
    char before[RM_MAX_ORDER][64];
    int nbefore;
} RmManifest;

// ----------------------------------------------------------------------------- version / range matching (MC-style semver ranges)

typedef struct {
    int major, minor, patch;
    char pre[32];
} RmVer;

static int ver_parse_n(const char *s, RmVer *v, int *parts_out) {
    memset(v, 0, sizeof *v);
    if (!s) return -1;
    while (isspace((unsigned char)*s)) s++;
    if (*s == 'v' || *s == 'V') s++;
    int parts = 0;
    const char *p = s;
    while (parts < 3) {
        if (!isdigit((unsigned char)*p)) return -1;
        char *end = NULL;
        long n = strtol(p, &end, 10);
        if (end == p || n < 0 || n > 999999) return -1;
        if (parts == 0) v->major = (int)n;
        else if (parts == 1) v->minor = (int)n;
        else v->patch = (int)n;
        parts++;
        p = end;
        if (*p != '.') break;
        p++;
        if (!isdigit((unsigned char)*p)) return -1;
    }
    if (parts < 3 && *p == '.') return -1;
    if (*p == '-') {
        p++;
        size_t k = 0;
        while (*p && *p != '+' && !isspace((unsigned char)*p)) {
            if (k + 1 < sizeof v->pre) v->pre[k++] = *p;
            p++;
        }
        v->pre[k] = 0;
        if (!v->pre[0]) return -1;
    }
    if (*p == '+') {
        p++;
        if (!isalnum((unsigned char)*p)) return -1;
        while (*p && (isalnum((unsigned char)*p) || *p == '.' || *p == '-')) p++;
    }
    while (isspace((unsigned char)*p)) p++;
    if (*p) return -1;
    if (parts_out) *parts_out = parts;
    return 0;
}

static int ver_parse(const char *s, RmVer *v) { return ver_parse_n(s, v, NULL); }

static int pre_id_cmp(const char *a, size_t alen, const char *b, size_t blen) {
    int anum = alen > 0, bnum = blen > 0;
    for (size_t i = 0; i < alen; i++) if (!isdigit((unsigned char)a[i])) anum = 0;
    for (size_t i = 0; i < blen; i++) if (!isdigit((unsigned char)b[i])) bnum = 0;
    if (anum && bnum) {
        while (alen > 1 && *a == '0') a++, alen--;
        while (blen > 1 && *b == '0') b++, blen--;
        if (alen != blen) return alen < blen ? -1 : 1;
        int c = memcmp(a, b, alen);
        return c < 0 ? -1 : (c > 0 ? 1 : 0);
    }
    if (anum != bnum) return anum ? -1 : 1;  // numeric identifiers sort before alphanumeric
    size_t n = alen < blen ? alen : blen;
    int c = memcmp(a, b, n);
    if (c) return c < 0 ? -1 : 1;
    return alen == blen ? 0 : (alen < blen ? -1 : 1);
}

static int pre_cmp(const char *a, const char *b) {
    while (*a || *b) {
        const char *ae = strchr(a, '.'), *be = strchr(b, '.');
        size_t alen = ae ? (size_t)(ae - a) : strlen(a);
        size_t blen = be ? (size_t)(be - b) : strlen(b);
        if (!*a && !b) return 0;
        int c = pre_id_cmp(a, alen, b, blen);
        if (c) return c;
        if (!ae || !be) break;
        a = ae + 1;
        b = be + 1;
    }
    return 0;
}

static int ver_cmp(const RmVer *a, const RmVer *b) {
    if (a->major != b->major) return a->major < b->major ? -1 : 1;
    if (a->minor != b->minor) return a->minor < b->minor ? -1 : 1;
    if (a->patch != b->patch) return a->patch < b->patch ? -1 : 1;
    if (!a->pre[0] && !b->pre[0]) return 0;
    if (!a->pre[0]) return 1;   // release > pre-release
    if (!b->pre[0]) return -1;
    return pre_cmp(a->pre, b->pre);
}

static int range_check_one(const RmVer *v, const char *raw, char *err, size_t errsz);

static int range_check_alt(const RmVer *v, const char *alt, char *err, size_t errsz) {
    const char *p = alt;
    while (*p) {
        while (*p && (isspace((unsigned char)*p) || *p == ',')) p++;
        if (!*p) break;
        if (*p == '[' || *p == '(') {
            const char *close = strpbrk(p, "])");
            if (!close) { snprintf(err, errsz, "unterminated range interval"); return -1; }
            char inside[160];
            size_t n = (size_t)(close - p - 1);
            if (n >= sizeof inside) { snprintf(err, errsz, "range interval too long"); return -1; }
            memcpy(inside, p + 1, n);
            inside[n] = 0;
            int lo_inc = *p == '[', hi_inc = *close == ']';
            char *comma = strchr(inside, ',');
            if (!comma) {
                char *s = trim(inside);
                RmVer a;
                if (ver_parse(s, &a) != 0) { snprintf(err, errsz, "invalid version in interval '%s'", s); return -1; }
                if (!lo_inc || !hi_inc) { snprintf(err, errsz, "single-version interval needs [x]"); return -1; }
                if (ver_cmp(v, &a) != 0) return 0;
            } else {
                *comma = 0;
                char *lo = trim(inside), *hi = trim(comma + 1);
                if (*lo) {
                    RmVer a;
                    if (ver_parse(lo, &a) != 0) { snprintf(err, errsz, "invalid lower bound '%s'", lo); return -1; }
                    int c = ver_cmp(v, &a);
                    if (c < 0 || (c == 0 && !lo_inc)) return 0;
                }
                if (*hi) {
                    RmVer b;
                    if (ver_parse(hi, &b) != 0) { snprintf(err, errsz, "invalid upper bound '%s'", hi); return -1; }
                    int c = ver_cmp(v, &b);
                    if (c > 0 || (c == 0 && !hi_inc)) return 0;
                }
            }
            p = close + 1;
            continue;
        }
        const char *q = p;
        while (*q && *q != ',' && !isspace((unsigned char)*q)) q++;
        char tok[160];
        size_t n = (size_t)(q - p);
        if (n >= sizeof tok) { snprintf(err, errsz, "range token too long"); return -1; }
        memcpy(tok, p, n);
        tok[n] = 0;
        int r = range_check_one(v, tok, err, errsz);
        if (r <= 0) return r;
        p = q;
    }
    return 1;
}

static int range_check_one(const RmVer *v, const char *raw, char *err, size_t errsz) {
    char tok[160];
    snprintf(tok, sizeof tok, "%s", raw);
    char *t = trim(tok);
    if (!*t || !strcmp(t, "*")) return 1;
    const char *rest = t;
    if (!strncmp(t, ">=", 2) || !strncmp(t, "<=", 2) || !strncmp(t, "==", 2)) rest = t + 2;
    else if (*t == '>' || *t == '<' || *t == '=' || *t == '^' || *t == '~') rest = t + 1;
    else rest = NULL;
    if (!rest) {
        // bare version or x/* wildcard (prefix match); e.g. 1.2.3, 1.2.x, 1.*
        if (strchr(t, 'x') || strchr(t, 'X') || strchr(t, '*')) {
            int want[3] = {0, 0, 0}, have = 0;
            char copy[160];
            snprintf(copy, sizeof copy, "%s", t);
            char *save = NULL;
            for (char *part = strtok_r(copy, ".", &save); part; part = strtok_r(NULL, ".", &save)) {
                if (have >= 3) { snprintf(err, errsz, "invalid wildcard version '%s'", t); return -1; }
                if (!strcmp(part, "x") || !strcmp(part, "X") || !strcmp(part, "*")) break;
                char *end = NULL;
                long n = strtol(part, &end, 10);
                if (end == part || *end || n < 0 || n > 999999) { snprintf(err, errsz, "invalid wildcard version '%s'", t); return -1; }
                want[have++] = (int)n;
            }
            int got[3] = {v->major, v->minor, v->patch};
            for (int i = 0; i < have; i++) if (got[i] != want[i]) return 0;
            return 1;
        }
        RmVer a;
        if (ver_parse(t, &a) != 0) { snprintf(err, errsz, "invalid version '%s'", t); return -1; }
        return ver_cmp(v, &a) == 0;
    }
    int parts = 0;
    RmVer a;
    if (ver_parse_n(rest, &a, &parts) != 0) { snprintf(err, errsz, "invalid version '%s'", rest); return -1; }
    int c = ver_cmp(v, &a);
    if (!strncmp(t, ">=", 2)) return c >= 0;
    if (!strncmp(t, "<=", 2)) return c <= 0;
    if (!strncmp(t, "==", 2) || *t == '=') return c == 0;
    if (*t == '>') return c > 0;
    if (*t == '<') return c < 0;
    if (*t == '^') {
        RmVer hi = a;
        if (a.major > 0) { hi.major = a.major + 1; hi.minor = 0; hi.patch = 0; }
        else if (parts == 1) { hi.major = 1; hi.minor = 0; hi.patch = 0; }
        else if (a.minor > 0) { hi.major = 0; hi.minor = a.minor + 1; hi.patch = 0; }
        else if (parts == 2) { hi.major = 0; hi.minor = 1; hi.patch = 0; }
        else { hi.major = 0; hi.minor = 0; hi.patch = a.patch + 1; }
        hi.pre[0] = 0;
        return c >= 0 && ver_cmp(v, &hi) < 0;
    }
    if (*t == '~') {
        RmVer hi = a;
        if (parts == 1) { hi.major = a.major + 1; hi.minor = 0; hi.patch = 0; }
        else { hi.minor = a.minor + 1; hi.patch = 0; }
        hi.pre[0] = 0;
        return c >= 0 && ver_cmp(v, &hi) < 0;
    }
    snprintf(err, errsz, "invalid range operator in '%s'", t);
    return -1;
}

// 1: matches, 0: does not match, -1: invalid version/range (err filled)
static int range_satisfies(const char *version, const char *range, char *err, size_t errsz) {
    RmVer v;
    if (ver_parse(version, &v) != 0) { snprintf(err, errsz, "invalid version '%s'", version ? version : ""); return -1; }
    if (!range || !*range) return 1;
    char copy[512];
    snprintf(copy, sizeof copy, "%s", range);
    char *r = trim(copy);
    if (!*r || !strcmp(r, "*")) return 1;
    char *save = NULL;
    for (char *alt = strtok_r(r, "|", &save); alt; alt = strtok_r(NULL, "|", &save)) {
        // strtok on single '|' leaves empty tokens for "||"; skip empties
        char *a = trim(alt);
        if (!*a) continue;
        int rc = range_check_alt(&v, a, err, errsz);
        if (rc < 0) return -1;
        if (rc > 0) return 1;
    }
    return 0;
}

static int range_valid(const char *range, char *err, size_t errsz) {
    return range_satisfies("0.0.0", range, err, errsz) < 0 ? -1 : 0;
}

// ----------------------------------------------------------------------------- manifest parsing

// Match the running process, not the guest CPU or the device's hardware ISA.
static const char *native_host_key(void) {
#if defined(__ANDROID__)
    #define RM_NATIVE_OS "android"
#elif defined(_WIN32)
    #define RM_NATIVE_OS "windows"
#elif defined(__linux__) && !defined(MHGU_OHOS)
    #define RM_NATIVE_OS "linux"
#elif defined(__APPLE__)
    #define RM_NATIVE_OS "macos"
#endif
#if defined(RM_NATIVE_OS) && (defined(__aarch64__) || defined(_M_ARM64))
    return "native_" RM_NATIVE_OS "_aarch64";
#elif defined(RM_NATIVE_OS) && (defined(__x86_64__) || defined(_M_X64))
    return "native_" RM_NATIVE_OS "_x86_64";
#else
    return NULL;
#endif
#undef RM_NATIVE_OS
}

// A picture shape for [mod] startup_aspect: "Auto" (0), "4:3"/"4/3", or a ratio 0.5..10.
static int rm_parse_aspect(const char *v, float *out) {
    float n, d, a;
    char sep, *end;
    if (!v || !*v) return 0;
    if (!strcasecmp(v, "auto")) { *out = 0; return 1; }
    if (sscanf(v, "%f %c %f", &n, &sep, &d) == 3 && (sep == ':' || sep == '/') && n > 0 && d > 0) {
        a = n / d;
    } else {
        a = strtof(v, &end);
        if (end == v || *end) return 0;
    }
    if (!(a > 0.0f && a <= 10.0f) || a < 0.5f) return 0;
    *out = a;
    return 1;
}

// Manifest section -> dependency tier kind; 0 for non-dependency sections.
static int dep_section_kind(const char *section) {
    if (!strcmp(section, "dependencies")) return RM_DEP_REQUIRED;
    if (!strcmp(section, "optional_dependencies")) return RM_DEP_OPTIONAL;
    if (!strcmp(section, "conflicts")) return RM_DEP_CONFLICT;
    if (!strcmp(section, "recommends")) return RM_DEP_RECOMMENDS;
    if (!strcmp(section, "suggests")) return RM_DEP_SUGGESTS;
    if (!strcmp(section, "soft_conflicts")) return RM_DEP_SOFT_CONFLICT;
    return 0;
}

// Parse comma/space separated capability requirements: "0x0001", "0x0005@1"; max 16; duplicates rejected.
static int parse_capability_list(const char *value, RmCapabilityReq *out, int *count, char *err, size_t errsz) {
    char copy[512];
    if (!value || !*value) { snprintf(err, errsz, "empty capability list"); return -1; }
    if (strlen(value) >= sizeof copy) { snprintf(err, errsz, "capability list too long"); return -1; }
    snprintf(copy, sizeof copy, "%s", value);
    for (char *save = NULL, *tok = strtok_r(copy, ", \t ", &save); tok; tok = strtok_r(NULL, ", \t ", &save)) {
        char *end = NULL;
        errno = 0;
        unsigned long id = strtoul(tok, &end, 0);
        if (end == tok || errno || id == 0 || id > 0xfffffffful) {
            snprintf(err, errsz, "bad capability id '%s' (expected 0x.... or decimal)", tok);
            return -1;
        }
        uint32_t minver = 1;
        if (*end == '@') {
            char *vend = NULL;
            errno = 0;
            unsigned long v = strtoul(end + 1, &vend, 10);
            if (vend == end + 1 || errno || v == 0 || v > 0xfffffffful || *vend) {
                snprintf(err, errsz, "bad capability version in '%s' (expected id@N)", tok);
                return -1;
            }
            minver = (uint32_t)v;
        } else if (*end) {
            snprintf(err, errsz, "bad capability token '%s'", tok);
            return -1;
        }
        for (int i = 0; i < *count; i++)
            if (out[i].id == (uint32_t)id) { snprintf(err, errsz, "duplicate capability id 0x%04lx", id); return -1; }
        if (*count >= RM_MAX_CAPABILITY_REQS) { snprintf(err, errsz, "too many capability entries (max %d)", RM_MAX_CAPABILITY_REQS); return -1; }
        out[*count].id = (uint32_t)id;
        out[*count].min_version = minver;
        (*count)++;
    }
    if (!*count) { snprintf(err, errsz, "empty capability list"); return -1; }
    return 0;
}

static int parse_manifest(const char *path, RmManifest *mf, char *err, size_t errsz) {
    memset(mf, 0, sizeof *mf);
    mf->api = 1;
    mf->memory_max = 0;       // trust model default: unlimited (0)
    mf->instruction_limit = 0;
    mf->timeout_ms = 0;
    mf->jit = 2;
    snprintf(mf->kind, sizeof mf->kind, "lua");
    snprintf(mf->engine, sizeof mf->engine, "auto");
    int game_seen = 0, version_seen = 0;
    const char *host_key = native_host_key();
    bool host_entry = false;
    char section[32] = "mod";
    size_t buflen = 0;
    char *buf = read_file_alloc(path, &buflen);
    if (!buf) { snprintf(err, errsz, "cannot read mod.ini"); return -1; }
    char *src = buf;
    if (buflen >= 3 && !memcmp(src, "\xef\xbb\xbf", 3)) src += 3;
    for (char *save = NULL, *line = strtok_r(src, "\r\n", &save); line; line = strtok_r(NULL, "\r\n", &save)) {
        char *t = trim(line);
        if (!*t || *t == '#' || *t == ';') continue;
        if (*t == '[') {
            char *close = strchr(t, ']');
            if (!close) { snprintf(err, errsz, "bad section header: %s", t); free(buf); return -1; }
            *close = 0;
            snprintf(section, sizeof section, "%s", trim(t + 1));
            if (strcmp(section, "mod") && !dep_section_kind(section) && strcmp(section, "load_order")) {
                snprintf(err, errsz, "unknown section [%s]", section);
                free(buf);
                return -1;
            }
            continue;
        }
        char *eq = strchr(t, '=');
        if (!eq) continue;
        *eq = 0;
        char *k = trim(t), *v = trim(eq + 1);
        for (char *c = v; *c; c++)
            if ((*c == '#' || *c == ';') && (c == v || isspace((unsigned char)c[-1]))) { *c = 0; break; }
        v = trim(v);
        int dep_kind = dep_section_kind(section);
        if (dep_kind) {
            if (!name_ok(k)) { snprintf(err, errsz, "[%s] bad mod id '%s'", section, k); free(buf); return -1; }
            if (mf->ndeps >= RM_MAX_DEPS) { snprintf(err, errsz, "too many dependency entries"); free(buf); return -1; }
            // One entry per target name across all dependency/conflict tiers (required/optional/conflicts/
            // recommends/suggests/soft_conflicts); declare at most one tier for a given id or alias.
            for (int i = 0; i < mf->ndeps; i++)
                if (!strcmp(mf->deps[i].id, k)) { snprintf(err, errsz, "duplicate dependency entry '%s'", k); free(buf); return -1; }
            RmDep *d = &mf->deps[mf->ndeps++];
            memset(d, 0, sizeof *d);
            snprintf(d->id, sizeof d->id, "%s", k);
            snprintf(d->range, sizeof d->range, "%s", *v ? v : "*");
            d->kind = dep_kind;
            char rerr[160];
            if (range_valid(d->range, rerr, sizeof rerr) != 0) {
                snprintf(err, errsz, "bad version range for '%s' ('%s'): %s", k, d->range, rerr);
                free(buf);
                return -1;
            }
            continue;
        }
        if (!strcmp(section, "load_order")) {
            if (strcmp(k, "after") && strcmp(k, "before")) { snprintf(err, errsz, "unknown [load_order] key '%s'", k); free(buf); return -1; }
            char copy[256];
            snprintf(copy, sizeof copy, "%s", v);
            for (char *s2 = NULL, *tok = strtok_r(copy, ", \t", &s2); tok; tok = strtok_r(NULL, ", \t", &s2)) {
                if (!name_ok(tok)) { snprintf(err, errsz, "bad mod id '%s' in [load_order] %s", tok, k); free(buf); return -1; }
                if (!strcmp(k, "after")) {
                    if (mf->nafter >= RM_MAX_ORDER) { snprintf(err, errsz, "too many load_order after entries"); free(buf); return -1; }
                    snprintf(mf->after[mf->nafter++], sizeof mf->after[0], "%s", tok);
                } else {
                    if (mf->nbefore >= RM_MAX_ORDER) { snprintf(err, errsz, "too many load_order before entries"); free(buf); return -1; }
                    snprintf(mf->before[mf->nbefore++], sizeof mf->before[0], "%s", tok);
                }
            }
            continue;
        }
        // [mod]
        if (!strcmp(k, "id")) snprintf(mf->id, sizeof mf->id, "%s", v);
        else if (!strcmp(k, "name")) snprintf(mf->name, sizeof mf->name, "%s", v);
        else if (!strcmp(k, "version")) { snprintf(mf->version, sizeof mf->version, "%s", v); version_seen = 1; }
        else if (!strcmp(k, "author")) snprintf(mf->author, sizeof mf->author, "%s", v);
        else if (!strcmp(k, "description")) snprintf(mf->description, sizeof mf->description, "%s", v);
        else if (!strcmp(k, "homepage")) snprintf(mf->homepage, sizeof mf->homepage, "%s", v);
        else if (!strcmp(k, "license")) snprintf(mf->license, sizeof mf->license, "%s", v);
        else if (!strcmp(k, "kind")) snprintf(mf->kind, sizeof mf->kind, "%s", v);
        else if (!strcmp(k, "lua")) snprintf(mf->lua, sizeof mf->lua, "%s", v);
        else if (host_key && !strcmp(k, host_key)) {
            // An explicit override wins in either order. Never retry a broken entry with another library.
            if (!*v || strlen(v) >= sizeof mf->native) {
                snprintf(err, errsz, "empty or oversized %s", k);
                free(buf);
                return -1;
            }
            snprintf(mf->native, sizeof mf->native, "%s", v);
            host_entry = true;
        } else if (!host_entry && !strcmp(k, "native")) snprintf(mf->native, sizeof mf->native, "%s", v);
        else if (!strcmp(k, "wasm")) snprintf(mf->wasm, sizeof mf->wasm, "%s", v);
        else if (!strcmp(k, "aot")) snprintf(mf->aot, sizeof mf->aot, "%s", v);
        else if (!strcmp(k, "aot_x86_64")) snprintf(mf->aot_x86_64, sizeof mf->aot_x86_64, "%s", v);
        else if (!strcmp(k, "aot_aarch64")) snprintf(mf->aot_aarch64, sizeof mf->aot_aarch64, "%s", v);
        else if (!strcmp(k, "engine")) snprintf(mf->engine, sizeof mf->engine, "%s", v);
        else if (!strcmp(k, "api")) mf->api = (uint32_t)strtoul(v, NULL, 10);
        else if (!strcmp(k, "native_abi_min")) mf->native_abi_min = (uint32_t)strtoul(v, NULL, 10);
        else if (!strcmp(k, "native_abi_max")) mf->native_abi_max = (uint32_t)strtoul(v, NULL, 10);
        else if (!strcmp(k, "game")) { game_seen = 1; if (strcmp(v, RM_GAME_VERSION)) { snprintf(err, errsz, "game version '%s' is not %s", v, RM_GAME_VERSION); free(buf); return -1; } }
        else if (!strcmp(k, "memory_max")) { if (parse_size(v, &mf->memory_max) != 0) { snprintf(err, errsz, "bad memory_max '%s'", v); free(buf); return -1; } }
        else if (!strcmp(k, "instruction_limit")) mf->instruction_limit = strtoull(v, NULL, 10);
        else if (!strcmp(k, "timeout_ms")) { long x = strtol(v, NULL, 10); mf->timeout_ms = x > 0 ? (int)x : 0; }
        else if (!strcmp(k, "jit")) {
            if (!rm_strcasecmp(v, "off") || !strcmp(v, "0")) mf->jit = 0;
            else if (!rm_strcasecmp(v, "on") || !strcmp(v, "1")) mf->jit = 1;
            else if (!rm_strcasecmp(v, "auto")) mf->jit = 2;
            else { snprintf(err, errsz, "bad jit '%s' (auto/on/off)", v); free(buf); return -1; }
        }
        else if (!strcmp(k, "startup_aspect")) {
            if (!rm_parse_aspect(v, &mf->startup_aspect)) {
                snprintf(err, errsz, "bad startup_aspect '%s' (4:3, 16:9 or 0.5..10)", v);
                free(buf);
                return -1;
            }
        }
        else if (!strcmp(k, "environment")) {
            if (!strcmp(v, "client")) mf->environment = 0;
            else if (!strcmp(v, "server")) mf->environment = 1;
            else if (!strcmp(v, "both")) mf->environment = 2;
            else { snprintf(err, errsz, "bad environment '%s' (client/server/both)", v); free(buf); return -1; }
        }
        else if (!strcmp(k, "requires_capabilities")) {
            if (parse_capability_list(v, mf->requires_caps, &mf->nrequires_caps, err, errsz) != 0) { free(buf); return -1; }
        }
        else if (!strcmp(k, "optional_capabilities")) {
            if (parse_capability_list(v, mf->optional_caps, &mf->noptional_caps, err, errsz) != 0) { free(buf); return -1; }
        }
        else if (!strcmp(k, "provides")) {
            if (!*v) { snprintf(err, errsz, "empty [mod] provides"); free(buf); return -1; }
            char copy[256];
            snprintf(copy, sizeof copy, "%s", v);
            for (char *s2 = NULL, *tok = strtok_r(copy, ", \t", &s2); tok; tok = strtok_r(NULL, ", \t", &s2)) {
                if (!name_ok(tok)) { snprintf(err, errsz, "bad provides alias '%s' in [mod] provides", tok); free(buf); return -1; }
                for (int i = 0; i < mf->nprovides; i++)
                    if (!strcmp(mf->provides[i], tok)) { snprintf(err, errsz, "duplicate provides alias '%s'", tok); free(buf); return -1; }
                if (mf->nprovides >= RM_MAX_PROVIDES) { snprintf(err, errsz, "too many [mod] provides aliases"); free(buf); return -1; }
                snprintf(mf->provides[mf->nprovides++], sizeof mf->provides[0], "%s", tok);
            }
            if (!mf->nprovides) { snprintf(err, errsz, "empty [mod] provides"); free(buf); return -1; }
        }
        // permissions and unknown [mod] keys: accepted/ignored (trust model: no permission gating; forward-compatible metadata)
    }
    free(buf);
    if (!mf->id[0]) { snprintf(err, errsz, "missing id"); return -1; }
    if (!name_ok(mf->id)) { snprintf(err, errsz, "invalid mod id '%s'", mf->id); return -1; }
    for (int i = 0; i < mf->nprovides; i++)
        if (!strcmp(mf->provides[i], mf->id)) { snprintf(err, errsz, "provides alias '%s' duplicates mod id", mf->provides[i]); return -1; }
    if (!game_seen) { snprintf(err, errsz, "missing required field 'game'"); return -1; }
    if (!version_seen || !mf->version[0]) { snprintf(err, errsz, "missing required field 'version'"); return -1; }
    if (ver_parse(mf->version, &(RmVer){0}) != 0) { snprintf(err, errsz, "invalid version '%s' (use MAJOR.MINOR.PATCH[-pre])", mf->version); return -1; }
    if (mf->memory_max && mf->memory_max < 64 * 1024) mf->memory_max = 64 * 1024;
    if (mf->memory_max > 256ull * 1024 * 1024) mf->memory_max = 256ull * 1024 * 1024;
    return 0;
}

// AOT: an arch-specific .aot (aot_x86_64/aot_aarch64, or a single-arch generic aot) is preferred on its host arch;
// otherwise fall back to the portable .wasm. AOT is compiled by wamrc 2.3.0 for the same WAMR version/ABI.
static const char *wasm_select(const RmManifest *mf, int *is_aot) {
    if (is_aot) *is_aot = 0;
#if defined(__x86_64__) || defined(_M_X64)
    if (mf->aot_x86_64[0]) { if (is_aot) *is_aot = 1; return mf->aot_x86_64; }
#elif defined(__aarch64__) || defined(_M_ARM64)
    if (mf->aot_aarch64[0]) { if (is_aot) *is_aot = 1; return mf->aot_aarch64; }
#endif
    if (mf->aot[0]) { if (is_aot) *is_aot = 1; return mf->aot; }
    if (mf->wasm[0]) return mf->wasm;
    return NULL;
}
static int check_modfile(const char *dir, const char *rel, char *err, size_t errsz) {
    if (strchr(rel, '/') || strchr(rel, '\\') || strstr(rel, "..")) { snprintf(err, errsz, "invalid module path '%s'", rel); return -1; }
    char lp[PATH_MAX];
    snprintf(lp, sizeof lp, "%s/%s", dir, rel);
    struct stat st;
    if (stat(lp, &st) != 0 || !S_ISREG(st.st_mode)) { snprintf(err, errsz, "missing %s", rel); return -1; }
    return 0;
}

static int parse_mod(const char *id, const char *folder, RmManifest *mf, char *err, size_t errsz) {
    char dir[PATH_MAX], path[PATH_MAX];
    const char *dir_name = (folder && *folder) ? folder : id;
    snprintf(dir, sizeof dir, "%s/%s", H->dir, dir_name);
    snprintf(path, sizeof path, "%s/mod.ini", dir);
    if (parse_manifest(path, mf, err, errsz) != 0) return -1;
    snprintf(mf->folder, sizeof mf->folder, "%s", dir_name);
    mf->manifest_ok = 1;  // manifest parsed; later validation failures still leave declarations reportable
    if (strcmp(mf->id, id)) { snprintf(err, errsz, "manifest id '%s' does not match '%s'", mf->id, id); return -1; }
    if (strcmp(mf->kind, "lua") && strcmp(mf->kind, "native") && strcmp(mf->kind, "wasm")) {
        snprintf(err, errsz, "unknown kind '%s' (lua|native|wasm)", mf->kind);
        return -1;
    }
    if (mf->api != RM_API_VERSION) { snprintf(err, errsz, "api %u, host supports %u", mf->api, RM_API_VERSION); return -1; }
    if (strcmp(mf->engine, "auto") && strcmp(mf->engine, "luajit") && strcmp(mf->engine, "lua54")) { snprintf(err, errsz, "unknown engine '%s'", mf->engine); return -1; }
    if (!strcmp(mf->kind, "lua")) {
        if (!mf->lua[0] || strchr(mf->lua, '/') || strchr(mf->lua, '\\') || strstr(mf->lua, "..")) { snprintf(err, errsz, "invalid lua entry path"); return -1; }
        char lp[PATH_MAX];
        snprintf(lp, sizeof lp, "%s/%s", dir, mf->lua);
        struct stat st;
        if (stat(lp, &st) != 0 || !S_ISREG(st.st_mode)) { snprintf(err, errsz, "missing %s", mf->lua); return -1; }
    } else if (!strcmp(mf->kind, "native")) {
        if (!mf->native[0]) {
            const char *key = native_host_key();
            snprintf(err, errsz, "missing native entry (native%s%s)", key ? " or " : "", key ? key : "");
            return -1;
        }
        if (strchr(mf->native, '/') || strchr(mf->native, '\\') || strstr(mf->native, "..")) { snprintf(err, errsz, "invalid native library path"); return -1; }
        char lp[PATH_MAX];
        snprintf(lp, sizeof lp, "%s/%s", dir, mf->native);
        struct stat st;
        if (stat(lp, &st) != 0 || !S_ISREG(st.st_mode)) { snprintf(err, errsz, "missing %s", mf->native); return -1; }
    } else {
        if (!wasm_select(mf, NULL)) { snprintf(err, errsz, "wasm or aot module required (wasm= / aot= / aot_x86_64= / aot_aarch64=)"); return -1; }
        const char *rels[4] = {mf->wasm, mf->aot, mf->aot_x86_64, mf->aot_aarch64};
        for (int i = 0; i < 4; i++)
            if (rels[i][0] && check_modfile(dir, rels[i], err, errsz) != 0) return -1;
    }
    return 0;
}

// ----------------------------------------------------------------------------- native (B layer) loading

#if RM_NATIVE_DESKTOP
#ifdef _WIN32
static void *native_open_lib(const char *path) { return (void *)LoadLibraryA(path); }
static void *native_sym(void *lib, const char *name) { return lib ? (void *)GetProcAddress((HMODULE)lib, name) : NULL; }
static void native_close_lib(void *lib) { if (lib) FreeLibrary((HMODULE)lib); }
static const char *native_dl_error(void) { return "LoadLibrary failed (see GetLastError)"; }
#else
#if defined(__ANDROID__)
#include <SDL3/SDL_system.h>
#include <fcntl.h>
#include <unistd.h>
// Android cannot map code from the user-selected external files folder.
// Only stage the native entry already selected by the Runtime Mods loader.
static _Thread_local char native_error[256];
static void *native_open_lib(const char *path) {
    native_error[0] = 0;
    const char *root = SDL_GetAndroidInternalStoragePath();
    char tmp[PATH_MAX];
    if (!root || !*root || (unsigned)snprintf(tmp, sizeof tmp, "%s/rmod-XXXXXX", root) >= sizeof tmp) {
        snprintf(native_error, sizeof native_error, "no private Android files path");
        return NULL;
    }
    int src = open(path, O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK);
    struct stat st;
    if (src < 0 || fstat(src, &st) || !S_ISREG(st.st_mode) || st.st_size <= 0) {
        if (src >= 0) close(src);
        snprintf(native_error, sizeof native_error, "cannot read native mod file");
        return NULL;
    }
    void *lib = NULL;
    int fd = mkstemp(tmp);
    if (fd < 0) goto fail;
    // Mark read-only before copying. Only this already-open fd can write.
    if (fchmod(fd, S_IRUSR)) goto fail;
    char buf[16384];
    for (off_t left = st.st_size; left > 0;) {
        ssize_t n = read(src, buf, left > (off_t)sizeof buf ? sizeof buf : (size_t)left);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) { if (!n) errno = EIO; goto fail; }
        for (ssize_t i = 0; i < n;) {
            ssize_t sent = write(fd, buf + i, n - i);
            if (sent < 0 && errno == EINTR) continue;
            if (sent <= 0) { if (!sent) errno = EIO; goto fail; }
            i += sent;
        }
        left -= n;
    }
    close(src);
    if (close(fd)) {
        snprintf(native_error, sizeof native_error, "close private native file: %s", strerror(errno));
    } else {
        lib = dlopen(tmp, RTLD_NOW | RTLD_LOCAL);
        if (!lib) {
            const char *msg = dlerror();
            snprintf(native_error, sizeof native_error, "%s", msg ? msg : "dlopen failed");
        }
    }
    unlink(tmp);
    return lib;
fail:
    snprintf(native_error, sizeof native_error, "stage private native file: %s", strerror(errno));
    if (fd >= 0) { close(fd); unlink(tmp); }
    close(src);
    return NULL;
}
static const char *native_dl_error(void) { return native_error; }
#else
static void *native_open_lib(const char *path) { return dlopen(path, RTLD_NOW | RTLD_LOCAL); }
static const char *native_dl_error(void) { const char *e = dlerror(); return e ? e : "dlopen failed"; }
#endif

static void *native_sym(void *lib, const char *name) { return lib ? dlsym(lib, name) : NULL; }
static void native_close_lib(void *lib) { if (lib) dlclose(lib); }
#endif

// v13 view: exact 944-byte RmHostApi layout before v15/v16/v17 inserted 6 pointers in the middle. Built from the
// v17 table by segment copies (compile-time offset asserts below); old mods (e.g. ones that only know v13) receive it.
typedef struct { uint8_t bytes[944]; } RmHostApiV13;
typedef struct { uint8_t bytes[992]; } RmHostApiV17;
_Static_assert(sizeof(RmHostApi) == 1016, "v18 RmHostApi size changed; update views/tests");
_Static_assert(offsetof(RmHostApi, capability_query) == 992 && offsetof(RmHostApi, lifecycle_register) == 1000 &&
               offsetof(RmHostApi, environment_get) == 1008, "v18 appended fields moved");
_Static_assert(offsetof(RmHostApi, call_next) == 176 && offsetof(RmHostApi, data_delete) == 600 &&
               offsetof(RmHostApi, guest_scan) == 912, "v17 prefix layout changed; update v13/v17 views");
static void build_api_v13(const RmHostApi *src, RmHostApiV13 *out) {
    memset(out, 0, sizeof *out);
    memcpy(out->bytes + 0, (const uint8_t *)src + 0, 168);     // up to before call_next (skips hit_context at 168)
    memcpy(out->bytes + 168, (const uint8_t *)src + 176, 392); // call_next .. data_write (skips shared_* at 568)
    memcpy(out->bytes + 560, (const uint8_t *)src + 600, 304); // data_delete .. guest_exec (skips guest_call_fp at 904)
    memcpy(out->bytes + 864, (const uint8_t *)src + 912, 80);  // guest_scan .. end
    uint32_t size = 944, version = 13;
    memcpy(out->bytes + 0, &size, 4);
    memcpy(out->bytes + 4, &version, 4);
}

// Compatibility views supported by this host. v17 is the current table; v13 is the legacy view. Future append-only
// versions extend the table at the end: a vN view is the prefix of the newest table, and older views stay here.
// Host-visible state a failed rmod_init may have created. v17 -> v13 fallback is only retried when the failed
// attempt left none: otherwise a mod that registered callbacks/hooks before rejecting the ABI would get duplicate
// registrations (or guest allocations) on the second attempt. Declared ranges avoid the failed attempt entirely.
static long native_registration_count(void) {
    return (long)H->nhooks + H->ninsns + H->nsettings + H->npanels + H->nevents + H->npatches + H->nconflicts +
           H->nclaims + H->ninstances + H->nguest_blocks + guest_slot_count + stage_hook_count() +
           rm_effects_owner_state_count();
}

// U32: the opaque tag captured by effects owners opened during a native mod's init/shutdown/callback is this
// thread's running mod (g_native_running). Outside any native callback owners stay untagged (NULL).
static void *effects_owner_host_tag(void) { return (void *)g_native_running; }

// v17 view: fixed 992-byte prefix (never sizeof(RmHostApi)); v18 appends after this prefix.
static void build_api_v17(const RmHostApi *src, RmHostApiV17 *out) {
    memset(out, 0, sizeof *out);
    memcpy(out->bytes, src, 992);
    uint32_t size = 992, version = 17;
    memcpy(out->bytes + 0, &size, 4);
    memcpy(out->bytes + 4, &version, 4);
}

static void *make_native_api_view(RmMod *m, uint32_t version) {
    if (version == 18) {
        RmHostApi *api = malloc(sizeof *api);
        if (!api) return NULL;
        *api = g_native_api;
        api->version = 18, api->size = (uint32_t)sizeof *api, api->ctx = m;
        return api;
    }
    if (version == 17) {
        RmHostApiV17 *v = malloc(sizeof *v);
        if (!v) return NULL;
        build_api_v17(&g_native_api, v);
        void *ctx = m;
        memcpy(v->bytes + 8, &ctx, sizeof ctx);  // ctx is at offset 8 in v13/v17/v18
        return v;
    }
    if (version == 13) {
        RmHostApiV13 *v = malloc(sizeof *v);
        if (!v) return NULL;
        build_api_v13(&g_native_api, v);
        void *ctx = m;
        memcpy(v->bytes + 8, &ctx, sizeof ctx);  // ctx is at offset 8 in both v13 and v17
        return v;
    }
    return NULL;
}

static int init_native(RmMod *m, char *err, size_t errsz) {
    typedef int (*RmInitFn)(const RmHostApi *);
    typedef void (*RmShutdownFn)(void);
    typedef const char *(*RmErrFn)(void);
    typedef uint32_t (*RmAbiFn)(void);
    void *lib = native_open_lib(m->native_path);
    if (!lib) { snprintf(err, errsz, "cannot load %s: %s", m->native_path, native_dl_error()); return -1; }
    RmInitFn init = (RmInitFn)native_sym(lib, "rmod_init");
    if (!init) { snprintf(err, errsz, "missing export rmod_init in %s", m->native_path); native_close_lib(lib); return -1; }
    RmErrFn ef = (RmErrFn)native_sym(lib, "rmod_last_error");
    // Declared range: exports win over mod.ini; both 0 = unspecified (legacy behavior: v17 then v13 fallback).
    RmAbiFn fmin = (RmAbiFn)native_sym(lib, "rmod_abi_min"), fmax = (RmAbiFn)native_sym(lib, "rmod_abi_max");
    uint32_t req_min = 0, req_max = 0;
    if (fmin && fmax) { req_min = fmin(); req_max = fmax(); }
    else if (m->native_abi_min || m->native_abi_max) { req_min = m->native_abi_min; req_max = m->native_abi_max; }
    if (req_min && !req_max) req_max = req_min;
    if (req_max && !req_min) req_min = req_max;
    if (req_min > req_max) { snprintf(err, errsz, "bad native ABI range v%u..v%u", req_min, req_max); native_close_lib(lib); return -1; }
    uint32_t cand[3] = {0, 0, 0};
    int ncand = 0;
    if (req_min || req_max) {
        if (req_max >= 18 && req_min <= 18) cand[ncand++] = 18;
        if (req_max >= 17 && req_min <= 17) cand[ncand++] = 17;
        if (req_max >= 13 && req_min <= 13) cand[ncand++] = 13;
        if (!ncand) {
            snprintf(err, errsz, "no compatible native ABI: mod needs v%u..v%u, host supports v13, v17 and v18", req_min, req_max);
            native_close_lib(lib); return -1;
        }
    } else { cand[0] = 17, cand[1] = 13, ncand = 2; }
    const char *last = NULL;
    for (int i = 0; i < ncand; i++) {
        void *api = make_native_api_view(m, cand[i]);
        if (!api) { snprintf(err, errsz, "out of memory"); native_close_lib(lib); return -1; }
        m->native_lib = lib;
        m->native_api = api;
        RmMod *prev_run = (RmMod *)g_native_running;
        g_native_running = m;
        long effects_before = native_registration_count();
        int rc = init((const RmHostApi *)api);
        long effects_after = rc == 0 ? effects_before : native_registration_count();
        g_native_running = prev_run;
        if (rc == 0) {
            m->native_shutdown = (RmShutdownFn)native_sym(lib, "rmod_shutdown");
            m->native_query_interface = (RmProviderQueryFn)native_sym(lib, "rmod_query_interface");
            m->native_abi_version = cand[i];
            LOG("[rm] %s: native ABI v%u (size=%u%s)\n", m->id, cand[i],
                cand[i] == 18 ? 1016u : cand[i] == 17 ? 992u : 944u, req_min ? " declared" : "");
            return 0;
        }
        last = ef ? ef() : NULL;
        m->camera_watch = false; // a failed ABI attempt cannot subscribe its successor
        rm_pcm_drop_owner(m);
        guest_slots_close(m);
        rm_effects_owner_revoke_tag(m);
        free(api);
        m->native_lib = NULL;
        m->native_api = NULL;
        if (i + 1 < ncand && (effects_after != effects_before || m->batch_count || m->controller.version)) {
            snprintf(err, errsz, "init failed after registering host state; not retrying older ABI "
                                 "(declare native_abi_min/max or make failed rmod_init side-effect-free): %s",
                     (last && *last) ? last : "rmod_init returned an error");
            native_close_lib(lib);
            return -1;
        }
    }
    snprintf(err, errsz, "%s", (last && *last) ? last : "rmod_init returned an error");
    native_close_lib(lib);
    return -1;
}

static void close_native(RmMod *m) {
    if (m->native_lib && m->native_shutdown) {
        RmMod *prev_run = (RmMod *)g_native_running;
        g_native_running = m;
        m->native_shutdown();
        g_native_running = prev_run;
    }
    guest_slots_close(m);
    if (m->native_lib) native_close_lib(m->native_lib);
    free(m->native_api);
    m->native_lib = NULL;
    m->native_api = NULL;
    m->native_shutdown = NULL;
    m->native_query_interface = NULL;
}
#else
static int init_native(RmMod *m, char *err, size_t errsz) {
    (void)m;
    snprintf(err, errsz, "native mods (kind=native) are not supported on this build (OHOS; use Lua or WASM)");
    return -1;
}
static void close_native(RmMod *m) { (void)m; }
#endif

static int native_camera_watch(const RmHostApi *api) {
    RmMod *m = g_native_running;
    return api && m && m->native_api == api ? rm_host_camera_watch(m) : -1;
}

static int native_camera_read(const RmHostApi *api, RmCameraV1 *out) {
    RmMod *m = g_native_running;
    return api && m && m->native_api == api ? rm_host_camera_read(m, out) : -1;
}

RM_NATIVE_EXPORT const RmInterfaceHeader *rm_native_query_interface(const RmInterfaceQuery *query) {
    static __thread int querying;
    if (!H->initialized || H->shutting_down || querying || !query || query->size < sizeof *query ||
        query->version != 1 || !query->mod_id || !*query->mod_id || !query->name || !*query->name ||
        !query->abi || query->min_size < sizeof(RmInterfaceHeader)) return NULL;

    // '@' is not legal in a mod id. Keep provider lookup and the host ABI untouched.
    if (!strcmp(query->mod_id, "@host")) {
        static const RmCameraApiV1 camera = {{sizeof camera, 1}, native_camera_watch, native_camera_read};
        return !strcmp(query->name, RM_CAMERA_INTERFACE_V1) && query->abi == camera.header.abi &&
               query->min_size <= camera.header.size ? &camera.header : NULL;
    }

    for (int i = 0; i < H->nmods; i++) {
        RmMod *mod = H->mods[i];
        if (mod_skip(mod) || mod->failed || !mod->native_query_interface || strcmp(mod->id, query->mod_id)) continue;
        RmMod *previous = g_native_running;
        g_native_running = mod;
        querying = 1;
        const RmInterfaceHeader *table = mod->native_query_interface(query->name, query->abi);
        querying = 0;
        g_native_running = previous;
        return table && table->size >= query->min_size && table->abi == query->abi ? table : NULL;
    }
    return NULL;
}

// ----------------------------------------------------------------------------- init / rollback / resolution

static void remove_mod_bits(RmMod *m) {
    remove_mod_insns(m);
    remove_mod_ui(m);
    rm_render_drop_owner(m);
    rm_net_ldn_drop_owner(m);
    rm_proxy_drop_owner(m);
    touch_buttons_drop_owner(m);
    rm_effects_owner_revoke_tag(m);
    for (int i = 0; i < H->nhooks; i++) {
        RmHook *hk = H->hooks[i];
        if (hk->active && hk->mod == m) {
            report_deactivate(&hk->active);
            fnhook_rm_update(hk->addr);
        }
    }
}

// Free the startup content queue (JSON batches and RMS1 image) of one mod.
// Safe to call after a partial drain or on a failed/rolled-back initialization.
static void free_content_batches(RmMod *m) {
    if (!m) return;
    for (unsigned j = 0; j < m->batch_count; ++j) free(m->batches[j]);
    free(m->batches);
    m->batches = NULL;
    m->batch_count = 0;
    m->batch_cap = 0;
    m->style_batch = 0;
    m->think_batch = 0;
    free(m->style_module);
    m->style_module = NULL;
    m->style_size = 0;
}

static void rollback_mod(RmMod *m) {
    if (m->rollback_done) return;
    m->rollback_done = 1;
    rm_script_fx_disable(m);
    rm_pcm_drop_owner(m);
    for (int i = 0; i < H->nsettings; i++)
        if (H->settings[i]->mod == m) H->settings[i]->active = 0;
    remove_mod_bits(m);
    for (int i = 0; i < H->nevents; i++)
        if (H->events[i]->mod == m) H->events[i]->active = 0;
    remove_mod_patches(m);
    rm_host_claims_release(m);
    rm_host_instances_release(m);
    stage_hooks_drop_owner(m);
    free_content_batches(m);
    m->active = 0;
}

// Required capabilities must be satisfied before instantiation; optional misses are logged and the mod may degrade.
static int check_mod_capabilities(const char *id, const RmManifest *mf, char *err, size_t errsz) {
    char missing[256] = "", optional[256] = "";
    for (int i = 0; i < mf->nrequires_caps; i++) {
        uint32_t supported = 0, version = 0, flags = 0;
        capability_lookup(mf->requires_caps[i].id, &supported, &version, &flags);
        if (supported && version >= mf->requires_caps[i].min_version) continue;
        char tok[32];
        if (mf->requires_caps[i].min_version > 1)
            snprintf(tok, sizeof tok, "0x%04x@%u", mf->requires_caps[i].id, mf->requires_caps[i].min_version);
        else
            snprintf(tok, sizeof tok, "0x%04x", mf->requires_caps[i].id);
        str_appendf(missing, sizeof missing, "%s%s", missing[0] ? ", " : "", tok);
    }
    for (int i = 0; i < mf->noptional_caps; i++) {
        uint32_t supported = 0, version = 0, flags = 0;
        capability_lookup(mf->optional_caps[i].id, &supported, &version, &flags);
        if (supported && version >= mf->optional_caps[i].min_version) continue;
        char tok[32];
        if (mf->optional_caps[i].min_version > 1)
            snprintf(tok, sizeof tok, "0x%04x@%u", mf->optional_caps[i].id, mf->optional_caps[i].min_version);
        else
            snprintf(tok, sizeof tok, "0x%04x", mf->optional_caps[i].id);
        str_appendf(optional, sizeof optional, "%s%s", optional[0] ? ", " : "", tok);
    }
    if (optional[0]) LOG("[rm] %s: optional capabilities unavailable: %s\n", id, optional);
    if (missing[0]) {
        snprintf(err, errsz, "missing required capabilities: %s", missing);
        return -1;
    }
    return 0;
}

static int init_mod(const char *id, const RmManifest *mf, char *err, size_t errsz) {
    RmMod *m = vec_new((void ***)&H->mods, &H->nmods, &H->cap_mods, sizeof *m);
    if (!m) { snprintf(err, errsz, "out of memory"); return -1; }
    m->host = H;
    snprintf(m->id, sizeof m->id, "%s", id);
    snprintf(m->name, sizeof m->name, "%s", mf->name[0] ? mf->name : id);
    snprintf(m->version, sizeof m->version, "%s", mf->version);
    snprintf(m->dir, sizeof m->dir, "%s/%s", H->dir, mf->folder[0] ? mf->folder : id);
    m->is_native = !strcmp(mf->kind, "native");
    m->is_wasm = !strcmp(mf->kind, "wasm");
    if (m->is_native) {
        snprintf(m->native_path, sizeof m->native_path, "%s/%s", m->dir, mf->native);
        m->native_abi_min = mf->native_abi_min;
        m->native_abi_max = mf->native_abi_max;
    }
    else if (m->is_wasm) {
        int aot = 0;
        const char *sel = wasm_select(mf, &aot);
        m->wasm_aot = aot;
        snprintf(m->wasm_path, sizeof m->wasm_path, "%s/%s", m->dir, sel ? sel : mf->wasm);
    } else snprintf(m->lua_path, sizeof m->lua_path, "%s/%s", m->dir, mf->lua);
    snprintf(m->engine, sizeof m->engine, "%s", mf->engine);
    m->jit = mf->jit;
    m->memory_max = mf->memory_max;
    m->instruction_limit = mf->instruction_limit;
    m->timeout_ms = mf->timeout_ms;
    load_locales(m);
    load_setting_groups(m);
    if (mf->environment == 1) {
        snprintf(err, errsz, "mod requires server environment (host is client)");
        m->failed = 1;
        rollback_mod(m);
        free_locales(m);
        return -1;
    }
    {
        char cerr[320] = "";
        if (check_mod_capabilities(id, mf, cerr, sizeof cerr) != 0) {
            snprintf(err, errsz, "%s", cerr);
            m->failed = 1;
            rollback_mod(m);
            free_locales(m);
            return -1;
        }
    }
    int rc = m->is_native ? init_native(m, err, errsz) : m->is_wasm ? rm_wasm_init(m, err, errsz) : rm_lua_init(m, err, errsz);
    if (rc != 0) {
        m->failed = 1;
        rollback_mod(m);
        free_locales(m);
        return -1;
    }
    apply_config(m);
    if (m->is_wasm) rm_wasm_start_services(m);
    m->active = 1;
    if (m->is_native)
        LOG("[rm] loaded %s (%s %s) kind=native\n", m->id, m->name, m->version);
    else if (m->is_wasm)
        LOG("[rm] loaded %s (%s %s) kind=wasm backend=%s\n", m->id, m->name, m->version, m->wasm_aot ? "aot" : "wasm");
    else
        LOG("[rm] loaded %s (%s %s) kind=lua backend=%s jit=%s\n", m->id, m->name, m->version, rm_lua_backend_name(),
            !strcmp(rm_lua_backend_name(), "luajit") ? ((m->jit == 0) ? "off" : "on") : "n/a");
    return 0;
}

static int plan_exact_index(RmManifest *plans, int n, const char *name) {
    for (int i = 0; i < n; i++)
        if (!strcmp(plans[i].id, name)) return i;
    return -1;
}

static int plan_provides_alias(const RmManifest *p, const char *alias) {
    for (int i = 0; i < p->nprovides; i++)
        if (!strcmp(p->provides[i], alias)) return 1;
    return 0;
}

// Alias resolution: a name resolves to the exact mod id if an enabled+parsed plan has that id; only when no such
// exact plan exists does it resolve to every enabled+parsed plan whose [mod] provides lists the name.
static int plan_is_target(RmManifest *plans, int n, int idx, const char *name) {
    if (idx < 0 || idx >= n) return 0;
    int e = plan_exact_index(plans, n, name);
    if (e >= 0) return idx == e;
    return plan_provides_alias(&plans[idx], name);
}

// All target plans of `name` as "id version, ..." (skip_self excludes the depending plan).
static void plan_target_list(RmManifest *plans, int n, const char *name, int skip_self, char *out, size_t cap) {
    if (!out || !cap) return;
    out[0] = 0;
    for (int t = 0; t < n; t++) {
        if (t == skip_self || !plan_is_target(plans, n, t, name)) continue;
        str_appendf(out, cap, "%s%s %s", out[0] ? ", " : "", plans[t].id, plans[t].version);
    }
}

enum { PLAN_PENDING = 0, PLAN_LOADED = 1, PLAN_FAILED = 2 };

static void fail_plan(RmManifest *plans, int i, int *state, const char *fmt, ...) {
    if (state[i] == PLAN_FAILED) return;
    state[i] = PLAN_FAILED;
    char msg[512];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(msg, sizeof msg, fmt, ap);
    va_end(ap);
    set_init_error(plans[i].id, "%s", msg);
}

static int edge_present(const char *edg, const char *edge) {
    size_t elen = strlen(edge);
    for (const char *p = edg; (p = strstr(p, edge)); p += elen) {
        int start_ok = p == edg || (p >= edg + 2 && p[-2] == ';' && p[-1] == ' ');
        int end_ok = p[elen] == 0 || p[elen] == ';';
        if (start_ok && end_ok) return 1;
    }
    return 0;
}

// Append one cycle edge: "a requires b" or "a requires alias 'core' -> b" (resolved target plan id).
static void cycle_edge(char *edg, size_t cap, const char *who, const char *verb, int is_alias, const char *name, const char *target) {
    char edge[220];
    if (is_alias) snprintf(edge, sizeof edge, "%s %s alias '%s' -> %s", who, verb, name, target);
    else snprintf(edge, sizeof edge, "%s %s %s", who, verb, target);
    if (edge_present(edg, edge)) return;
    str_appendf(edg, cap, "%s%s", edg[0] ? "; " : "", edge);
}

static void load_plans(RmManifest *plans, int n) {
    int *state = calloc((size_t)(n ? n : 1), sizeof *state);
    if (!state) { set_init_error(NULL, "out of memory"); return; }
    for (int i = 0; i < n; i++) state[i] = PLAN_PENDING;

    // 1. validate hard tiers: required presence/version, optional present version, hard conflicts.
    //    recommends / suggests / soft_conflicts never fail a load; they are evaluated after init (compute_advisories).
    for (int i = 0; i < n; i++) {
        if (state[i] == PLAN_FAILED) continue;
        for (int d = 0; d < plans[i].ndeps; d++) {
            RmDep *dep = &plans[i].deps[d];
            int kind = dep->kind;
            if (kind == RM_DEP_RECOMMENDS || kind == RM_DEP_SUGGESTS || kind == RM_DEP_SOFT_CONFLICT) continue;
            int exact_idx = plan_exact_index(plans, n, dep->id);
            int self_exact = exact_idx == i;
            int self_alias = exact_idx < 0 && plan_provides_alias(&plans[i], dep->id);
            int conflict = kind == RM_DEP_CONFLICT;
            if (conflict && (self_exact || self_alias)) {
                if (self_exact) fail_plan(plans, i, state, "conflicts with itself");
                else fail_plan(plans, i, state, "conflicts with itself (alias '%s')", dep->id);
                break;
            }
            if (!conflict && self_exact) {
                fail_plan(plans, i, state, "depends on itself");
                break;
            }
            int ntargets = 0, nmatch = 0;
            for (int t = 0; t < n; t++) {
                if (t == i || !plan_is_target(plans, n, t, dep->id)) continue;
                ntargets++;
                char rerr[160];
                if (range_satisfies(plans[t].version, dep->range, rerr, sizeof rerr) == 1) nmatch++;
            }
            if (!conflict) {
                if (self_alias && ntargets == 0) {
                    fail_plan(plans, i, state, "depends on itself (alias '%s')", dep->id);
                    break;
                }
                if (kind == RM_DEP_REQUIRED && ntargets == 0) {
                    RmKnown *k = known_find(dep->id);
                    if (k && k->boot_enabled && !k->boot_planned)
                        fail_plan(plans, i, state, "required dependency '%s' failed to load (manifest error)", dep->id);
                    else if (k && !k->boot_enabled && !k->boot_planned)
                        fail_plan(plans, i, state, "required dependency '%s' is not enabled (disabled in enabled.txt)", dep->id);
                    else {
                        char prov[160] = "";
                        disabled_known_providers(dep->id, prov, sizeof prov);
                        if (prov[0])
                            fail_plan(plans, i, state,
                                      "required dependency alias '%s' is not enabled (no enabled provider; disabled provider: %s)",
                                      dep->id, prov);
                        else
                            fail_plan(plans, i, state,
                                      "required dependency '%s' is not enabled (no provider: not installed as a mod id or alias)",
                                      dep->id);
                    }
                    break;
                }
                if (kind == RM_DEP_OPTIONAL && ntargets == 0) continue;  // absent/disabled optional provider is fine
                if (nmatch > 0) continue;
                if (exact_idx >= 0) {
                    if (kind == RM_DEP_REQUIRED)
                        fail_plan(plans, i, state, "requires %s %s, found %s", dep->id, dep->range, plans[exact_idx].version);
                    else
                        fail_plan(plans, i, state, "optional dependency %s %s, found %s", dep->id, dep->range,
                                  plans[exact_idx].version);
                } else {
                    char list[220] = "";
                    plan_target_list(plans, n, dep->id, i, list, sizeof list);
                    if (kind == RM_DEP_REQUIRED)
                        fail_plan(plans, i, state, "requires alias '%s' %s, no provider matches (%s)", dep->id, dep->range, list);
                    else
                        fail_plan(plans, i, state, "optional dependency alias '%s' %s, no provider matches (%s)", dep->id, dep->range,
                                  list);
                }
                break;
            }
            // Hard conflict: any enabled+parsed matching provider active -> fail. Exact id wins over alias providers.
            if (exact_idx >= 0) {
                if (nmatch > 0) {
                    fail_plan(plans, i, state, "conflicts with %s %s", dep->id, plans[exact_idx].version);
                    break;
                }
            } else if (nmatch > 0) {
                int mt = -1;
                for (int t = 0; t < n && mt < 0; t++) {
                    if (t == i || !plan_is_target(plans, n, t, dep->id)) continue;
                    char rerr[160];
                    if (range_satisfies(plans[t].version, dep->range, rerr, sizeof rerr) == 1) mt = t;
                }
                fail_plan(plans, i, state, "conflicts with alias '%s' (provider %s %s)", dep->id, plans[mt].id, plans[mt].version);
                break;
            }
        }
    }

    // 2. dependency/load-order resolution:
    //    - propagate required failures (all matching providers must have failed before the dependent fails);
    //    - load a pending mod when a matching required/optional target is loaded (wait for a pending matching target
    //      only while none is loaded), every `after` target is loaded, and every mod whose `before` resolves to it is
    //      loaded; recommends/suggests/soft_conflicts never block or fail.
    for (;;) {
        int progress = 0;
        for (int i = 0; i < n; i++) {
            if (state[i] != PLAN_PENDING) continue;
            for (int d = 0; d < plans[i].ndeps; d++) {
                RmDep *dep = &plans[i].deps[d];
                if (dep->kind != RM_DEP_REQUIRED) continue;
                int any_loaded_match = 0, any_pending_match = 0;
                for (int t = 0; t < n; t++) {
                    if (t == i || !plan_is_target(plans, n, t, dep->id)) continue;
                    char rerr[160];
                    if (range_satisfies(plans[t].version, dep->range, rerr, sizeof rerr) != 1) continue;
                    if (state[t] == PLAN_LOADED) any_loaded_match = 1;
                    else if (state[t] == PLAN_PENDING) any_pending_match = 1;
                }
                if (any_loaded_match || any_pending_match) continue;
                if (plan_exact_index(plans, n, dep->id) >= 0) {
                    fail_plan(plans, i, state, "required dependency '%s' failed to load", dep->id);
                } else {
                    char flist[160] = "";
                    for (int t = 0; t < n; t++) {
                        if (t == i || state[t] != PLAN_FAILED || !plan_is_target(plans, n, t, dep->id)) continue;
                        char rerr[160];
                        if (range_satisfies(plans[t].version, dep->range, rerr, sizeof rerr) != 1) continue;
                        str_appendf(flist, sizeof flist, "%s%s %s", flist[0] ? ", " : "", plans[t].id, plans[t].version);
                    }
                    fail_plan(plans, i, state,
                              "required dependency alias '%s' failed to load (no matching provider loaded%s%s)", dep->id,
                              flist[0] ? "; failed: " : "", flist);
                }
                progress = 1;
                break;
            }
        }
        if (progress) continue;
        int pick = -1;
        for (int i = 0; i < n; i++) {
            if (state[i] != PLAN_PENDING) continue;
            int wait = 0;
            for (int d = 0; d < plans[i].ndeps && !wait; d++) {
                RmDep *dep = &plans[i].deps[d];
                if (dep->kind != RM_DEP_REQUIRED && dep->kind != RM_DEP_OPTIONAL) continue;
                // Required/optional: waiting is only needed until one matching target is loaded. If a matching
                // provider is already loaded the dependency is satisfied; other providers (mismatching, or not yet
                // loaded) must not create a false ordering cycle.
                int any_loaded_match = 0, any_pending_match = 0;
                for (int t = 0; t < n && !wait; t++) {
                    if (t == i || !plan_is_target(plans, n, t, dep->id)) continue;
                    char rerr[160];
                    if (range_satisfies(plans[t].version, dep->range, rerr, sizeof rerr) != 1) continue;
                    if (state[t] == PLAN_LOADED) any_loaded_match = 1;
                    else if (state[t] == PLAN_PENDING) any_pending_match = 1;
                }
                if (!any_loaded_match && any_pending_match) wait = 1;
            }
            for (int k = 0; k < plans[i].nafter && !wait; k++) {
                for (int t = 0; t < n && !wait; t++) {
                    if (t == i || state[t] != PLAN_PENDING) continue;
                    if (plan_is_target(plans, n, t, plans[i].after[k])) wait = 1;
                }
            }
            // `before = X` on another pending mod j means j must load before every target of X, so i waits for j.
            for (int j = 0; j < n && !wait; j++) {
                if (j == i || state[j] != PLAN_PENDING) continue;
                for (int k = 0; k < plans[j].nbefore; k++)
                    if (plan_is_target(plans, n, i, plans[j].before[k])) { wait = 1; break; }
            }
            if (!wait) { pick = i; break; }
        }
        if (pick < 0) {
            // No pending mod can start: report every pending participant and the blocking edges between them
            // (required/optional/after/before, with alias names and the resolved target id). Unrelated pending mods
            // blocked by the cycle fail with the same list, matching the historical behavior.
            char cyc[320] = "";
            for (int i = 0; i < n; i++)
                if (state[i] == PLAN_PENDING) str_appendf(cyc, sizeof cyc, "%s%s", cyc[0] ? ", " : "", plans[i].id);
            char edg[420] = "";
            for (int p = 0; p < n; p++) {
                if (state[p] != PLAN_PENDING) continue;
                size_t before_len = strlen(edg);
                for (int d = 0; d < plans[p].ndeps; d++) {
                    RmDep *dep = &plans[p].deps[d];
                    if (dep->kind != RM_DEP_REQUIRED && dep->kind != RM_DEP_OPTIONAL) continue;
                    int exact = plan_exact_index(plans, n, dep->id) >= 0;
                    for (int t = 0; t < n; t++) {
                        if (t == p || state[t] != PLAN_PENDING || !plan_is_target(plans, n, t, dep->id)) continue;
                        cycle_edge(edg, sizeof edg, plans[p].id, dep->kind == RM_DEP_REQUIRED ? "requires" : "optional", !exact,
                                   dep->id, plans[t].id);
                    }
                }
                for (int k = 0; k < plans[p].nafter; k++) {
                    const char *name = plans[p].after[k];
                    int exact = plan_exact_index(plans, n, name) >= 0;
                    for (int t = 0; t < n; t++) {
                        if (t == p || state[t] != PLAN_PENDING || !plan_is_target(plans, n, t, name)) continue;
                        cycle_edge(edg, sizeof edg, plans[p].id, "after", !exact, name, plans[t].id);
                    }
                }
                for (int k = 0; k < plans[p].nbefore; k++) {
                    const char *name = plans[p].before[k];
                    int exact = plan_exact_index(plans, n, name) >= 0;
                    for (int t = 0; t < n; t++) {
                        if (t == p || state[t] != PLAN_PENDING || !plan_is_target(plans, n, t, name)) continue;
                        cycle_edge(edg, sizeof edg, plans[p].id, "before", !exact, name, plans[t].id);
                    }
                }
                if (strlen(edg) == before_len) {
                    // p has no outgoing blocking edge: it is held only by another pending mod's edge into it
                    // (e.g. "j before p"). Show the first such incoming edge unless already listed.
                    int done = 0;
                    for (int j = 0; j < n && !done; j++) {
                        if (j == p || state[j] != PLAN_PENDING) continue;
                        for (int d = 0; d < plans[j].ndeps && !done; d++) {
                            RmDep *dep = &plans[j].deps[d];
                            if (dep->kind != RM_DEP_REQUIRED && dep->kind != RM_DEP_OPTIONAL) continue;
                            if (!plan_is_target(plans, n, p, dep->id)) continue;
                            int exact = plan_exact_index(plans, n, dep->id) >= 0;
                            char edge[200];
                            const char *verb = dep->kind == RM_DEP_REQUIRED ? "requires" : "optional";
                            if (exact) snprintf(edge, sizeof edge, "%s %s %s", plans[j].id, verb, plans[p].id);
                            else snprintf(edge, sizeof edge, "%s %s alias '%s' -> %s", plans[j].id, verb, dep->id, plans[p].id);
                            if (!edge_present(edg, edge)) { str_appendf(edg, sizeof edg, "%s%s", edg[0] ? "; " : "", edge); done = 1; }
                        }
                        for (int k = 0; k < plans[j].nafter && !done; k++) {
                            const char *name = plans[j].after[k];
                            if (!plan_is_target(plans, n, p, name)) continue;
                            int exact = plan_exact_index(plans, n, name) >= 0;
                            char edge[200];
                            if (exact) snprintf(edge, sizeof edge, "%s after %s", plans[j].id, plans[p].id);
                            else snprintf(edge, sizeof edge, "%s after alias '%s' -> %s", plans[j].id, name, plans[p].id);
                            if (!edge_present(edg, edge)) { str_appendf(edg, sizeof edg, "%s%s", edg[0] ? "; " : "", edge); done = 1; }
                        }
                        for (int k = 0; k < plans[j].nbefore && !done; k++) {
                            const char *name = plans[j].before[k];
                            if (!plan_is_target(plans, n, p, name)) continue;
                            int exact = plan_exact_index(plans, n, name) >= 0;
                            char edge[200];
                            if (exact) snprintf(edge, sizeof edge, "%s before %s", plans[j].id, plans[p].id);
                            else snprintf(edge, sizeof edge, "%s before alias '%s' -> %s", plans[j].id, name, plans[p].id);
                            if (!edge_present(edg, edge)) { str_appendf(edg, sizeof edg, "%s%s", edg[0] ? "; " : "", edge); done = 1; }
                        }
                    }
                }
            }
            char cmsg[480];
            if (edg[0]) snprintf(cmsg, sizeof cmsg, "dependency/load-order cycle among: %s (%s)", cyc, edg);
            else snprintf(cmsg, sizeof cmsg, "dependency/load-order cycle among: %s", cyc);
            for (int i = 0; i < n; i++)
                if (state[i] == PLAN_PENDING) fail_plan(plans, i, state, "%s", cmsg);
            break;
        }
        char ierr[400] = "";
        if (init_mod(plans[pick].id, &plans[pick], ierr, sizeof ierr) != 0) {
            state[pick] = PLAN_FAILED;
            set_init_error(plans[pick].id, "init error: %.300s", ierr);
            H->nfailed--;  // the failed RmMod itself is counted by runtime_mods_failed_count
        } else {
            state[pick] = PLAN_LOADED;
        }
    }
    free(state);
}

static int known_add(const char *id, const char *folder, int enabled) {
    RmKnown *k = vec_new((void ***)&H->known, &H->nknown, &H->cap_known, sizeof *k);
    if (!k) { set_init_error(NULL, "out of memory"); return 0; }
    atomic_init(&k->batch, BATCH_NONE);
    snprintf(k->id, sizeof k->id, "%s", id);
    snprintf(k->folder, sizeof k->folder, "%s", (folder && *folder) ? folder : id);
    snprintf(k->name, sizeof k->name, "%s", id);
    k->enabled = k->boot_enabled = enabled;
    return 1;
}

static int known_cmp(const void *a, const void *b) {
    return strcmp((*(RmKnown *const *)a)->id, (*(RmKnown *const *)b)->id);
}

static void known_manifest(RmKnown *k, RmManifest *mf) {
    char err[360] = "";
    k->boot_planned = 0;
    k->nadvisories = 0;
    k->advisory[0] = 0;
    k->nprovides = 0;
    k->declared_abi_min = k->declared_abi_max = 0;
    k->nrequires_caps = k->noptional_caps = 0;
    if (k->boot_enabled) {
        k->failed = parse_mod(k->id, k->folder, mf, err, sizeof err) != 0;
        if (k->failed) set_init_error(k->id, "%.300s", err);
        else { k->boot_planned = 1; H->nplans++; }
    } else {
        char path[PATH_MAX];
        snprintf(path, sizeof path, "%s/%s/mod.ini", H->dir, k->folder[0] ? k->folder : k->id);
        if (parse_manifest(path, mf, err, sizeof err) == 0) {
            snprintf(mf->folder, sizeof mf->folder, "%s", k->folder[0] ? k->folder : k->id);
            mf->manifest_ok = 1;
        }
    }
    if (mf->name[0]) snprintf(k->name, sizeof k->name, "%s", mf->name);
    if (!strcmp(mf->kind, "native")) snprintf(k->native_file, sizeof k->native_file, "%.127s", mf->native);
    if (mf->version[0]) snprintf(k->version, sizeof k->version, "%s", mf->version);
    snprintf(k->kind, sizeof k->kind, "%s", (mf->kind[0] && !err[0]) ? mf->kind : "?");
    // Declarations are only reported for a manifest that actually parsed; invalid manifests report null/empty.
    if (mf->manifest_ok) {
        k->declared_abi_min = mf->native_abi_min;
        k->declared_abi_max = mf->native_abi_max;
        for (int i = 0; i < mf->nrequires_caps && k->nrequires_caps < RM_MAX_CAPABILITY_REQS; i++)
            k->requires_caps[k->nrequires_caps++] = mf->requires_caps[i];
        for (int i = 0; i < mf->noptional_caps && k->noptional_caps < RM_MAX_CAPABILITY_REQS; i++)
            k->optional_caps[k->noptional_caps++] = mf->optional_caps[i];
    }
    snprintf(k->author, sizeof k->author, "%s", mf->author);
    snprintf(k->description, sizeof k->description, "%s", mf->description);
    snprintf(k->homepage, sizeof k->homepage, "%s", mf->homepage);
    snprintf(k->license, sizeof k->license, "%s", mf->license);
    // Only a fully valid manifest contributes alias targets; disabled mods keep their aliases for diagnostics.
    if (!err[0])
        for (int i = 0; i < mf->nprovides && k->nprovides < RM_MAX_PROVIDES; i++)
            snprintf(k->provides[k->nprovides++], sizeof k->provides[0], "%s", mf->provides[i]);
    k->ndeps = 0;
    for (int i = 0; i < mf->ndeps; i++) {
        size_t n = strlen(k->deps);
        if (n + 1 < sizeof k->deps)
            snprintf(k->deps + n, sizeof k->deps - n, "%s%s %s %s", n ? "; " : "", dep_kind_word(mf->deps[i].kind),
                     mf->deps[i].id, mf->deps[i].range);
        if (k->ndeps < RM_MAX_DEPS) k->dep_list[k->ndeps++] = mf->deps[i];
    }
}

static void advisory_add(RmKnown *owner, const char *kind, const RmDep *dep, const char *reason, const char *fix) {
    if (!owner || owner->nadvisories >= RM_MAX_ADVISORIES) return;
    RmAdvisory *a = &owner->advisories[owner->nadvisories++];
    snprintf(a->kind, sizeof a->kind, "%s", kind);
    snprintf(a->target, sizeof a->target, "%s", dep->id);
    snprintf(a->range, sizeof a->range, "%s", dep->range);
    snprintf(a->reason, sizeof a->reason, "%s", reason);
    snprintf(a->fix, sizeof a->fix, "%s", fix);
    str_appendf(owner->advisory, sizeof owner->advisory, "%s%s %s %s: %s", owner->advisory[0] ? "; " : "", kind, dep->id,
                dep->range, reason);
}

// Advisory for an absent/disabled/broken recommends or suggests target. Never fails a load.
static void missing_advisory(RmKnown *owner, const char *kind, const RmDep *dep, int is_hint) {
    char reason[192], fix[112];
    RmKnown *ek = known_find(dep->id);
    const char *hint = is_hint ? " (hint)" : "";
    if (ek && ek->boot_enabled && !ek->boot_planned) {
        snprintf(reason, sizeof reason, "provider failed to load (manifest error)%s", hint);
        snprintf(fix, sizeof fix, "%s", is_hint ? "optional: fix or remove the hinted mod"
                                                : "fix or remove the recommended mod, or remove its [recommends] entry");
    } else if (ek && !ek->boot_enabled) {
        snprintf(reason, sizeof reason, "not enabled (disabled in enabled.txt)%s", hint);
        snprintf(fix, sizeof fix, "%s", is_hint ? "optional: enable the hinted mod in enabled.txt or the F1 Runtime Mods page"
                                                : "enable the recommended mod in enabled.txt or the F1 Runtime Mods page");
    } else {
        char prov[160] = "";
        disabled_known_providers(dep->id, prov, sizeof prov);
        if (prov[0]) {
            snprintf(reason, sizeof reason, "not enabled (alias '%s'; provider disabled: %s)%s", dep->id, prov, hint);
            snprintf(fix, sizeof fix, "%s", is_hint ? "optional: enable the hinted provider in enabled.txt or the F1 Runtime Mods page"
                                                    : "enable the recommended provider in enabled.txt or the F1 Runtime Mods page");
        } else {
            snprintf(reason, sizeof reason, "not installed (no provider)%s", hint);
            snprintf(fix, sizeof fix, "%s", is_hint ? "optional: install or enable the hinted mod (or remove the [suggests] entry)"
                                                    : "install or enable the recommended mod (or remove the [recommends] entry)");
        }
    }
    advisory_add(owner, kind, dep, reason, fix);
}

// Evaluate recommends/suggests/soft_conflicts for loaded mods after init. Never fails a load; records advisories on
// the declaring mod for the startup log and F1 diagnostics. Resolution mirrors load_plans (exact id first, then every
// enabled+parsed provider of the alias).
static void compute_advisories(RmManifest *plans, int n) {
    for (int p = 0; p < n; p++) {
        RmKnown *owner = known_find(plans[p].id);
        if (!owner || !owner->boot_planned || owner->failed) continue;
        for (int d = 0; d < plans[p].ndeps; d++) {
            RmDep *dep = &plans[p].deps[d];
            const char *kind;
            int is_hint = 0;
            if (dep->kind == RM_DEP_RECOMMENDS) kind = "recommends";
            else if (dep->kind == RM_DEP_SUGGESTS) { kind = "suggests"; is_hint = 1; }
            else if (dep->kind == RM_DEP_SOFT_CONFLICT) kind = "soft-conflicts";
            else continue;
            int exact = known_exact_planned_index(dep->id) >= 0;
            int ntargets = 0, nloaded = 0, nmatch_loaded = 0;
            char lmatch_id[64] = "", lmatch_ver[16] = "";
            char tlist[220] = "", llist[220] = "", flist[160] = "";
            for (int ki = 0; ki < H->nknown; ki++) {
                RmKnown *k = H->known[ki];
                if (!k->boot_planned) continue;
                if (exact ? strcmp(k->id, dep->id) != 0 : !known_has_provide(k, dep->id)) continue;
                const char *ver = k->version[0] ? k->version : "?";
                ntargets++;
                str_appendf(tlist, sizeof tlist, "%s%s %s", tlist[0] ? ", " : "", k->id, ver);
                char rerr[160];
                int match = range_satisfies(ver, dep->range, rerr, sizeof rerr) == 1;
                if (k->failed) {
                    str_appendf(flist, sizeof flist, "%s%s %s", flist[0] ? ", " : "", k->id, ver);
                } else {
                    nloaded++;
                    str_appendf(llist, sizeof llist, "%s%s %s", llist[0] ? ", " : "", k->id, ver);
                    if (match) {
                        nmatch_loaded++;
                        if (!lmatch_id[0]) {
                            snprintf(lmatch_id, sizeof lmatch_id, "%s", k->id);
                            snprintf(lmatch_ver, sizeof lmatch_ver, "%s", ver);
                        }
                    }
                }
            }
            if (dep->kind == RM_DEP_SOFT_CONFLICT) {
                if (!nmatch_loaded) continue;
                char reason[192], fix[112];
                if (exact) snprintf(reason, sizeof reason, "soft conflict with %s %s", lmatch_id, lmatch_ver);
                else snprintf(reason, sizeof reason, "soft conflict with alias '%s' (provider %s %s)", dep->id, lmatch_id, lmatch_ver);
                snprintf(fix, sizeof fix, "disable or remove one of the conflicting mods if issues occur");
                advisory_add(owner, kind, dep, reason, fix);
                continue;
            }
            if (nmatch_loaded) continue;  // satisfied: no advisory
            if (ntargets == 0) {
                missing_advisory(owner, kind, dep, is_hint);
                continue;
            }
            char reason[192], fix[112];
            if (nloaded > 0) {
                snprintf(reason, sizeof reason, "version mismatch: needs %s, found %s%s", dep->range, llist,
                         is_hint ? " (hint)" : "");
                snprintf(fix, sizeof fix, "%s", is_hint ? "optional: adjust the version range or install a matching version"
                                                        : "adjust the version range or install a matching version of the recommended mod");
            } else {
                snprintf(reason, sizeof reason, "provider failed to load (%s)%s", flist[0] ? flist : tlist,
                         is_hint ? " (hint)" : "");
                snprintf(fix, sizeof fix, "%s", is_hint ? "optional: fix or remove the hinted provider"
                                                        : "fix or remove the recommended provider");
            }
            advisory_add(owner, kind, dep, reason, fix);
        }
    }
}

// Startup diagnostics after the load: one summary line, one line per failed mod with its fix hint, a compact disabled
// (skipped) list, and one line per advisory. The historical "[rm] Runtime Mods: N loaded, M failed (Lua ...)" line is
// emitted separately and stays unchanged.
static void log_startup_diagnostics(void) {
    int loaded = runtime_mods_loaded_count(), failed = runtime_mods_failed_count();
    int skipped = known_skipped_count(), advisories = advisory_count();
    LOG("[rm] Runtime Mods summary: %d loaded, %d failed, %d skipped (disabled), %d advisory\n", loaded, failed, skipped, advisories);
    for (int i = 0; i < H->nknown; i++) {
        RmKnown *k = H->known[i];
        if (!k->failed) continue;
        const char *reason = k->diagnostic[0] ? k->diagnostic : "failed to load";
        LOG("[rm] failed mod %s: %s (fix: %s)\n", k->id, reason, failure_fix_hint(k->diagnostic));
    }
    if (skipped > 0) {
        char ids[240] = "";
        int listed = 0;
        for (int i = 0; i < H->nknown; i++) {
            RmKnown *k = H->known[i];
            if (k->boot_enabled) continue;
            if (listed < RM_MAX_LOGGED_SKIPPED) {
                str_appendf(ids, sizeof ids, "%s%s", listed ? ", " : "", k->id);
                listed++;
            }
        }
        LOG("[rm] skipped mods (disabled, %d): %s%s (fix: enable in enabled.txt or the F1 Runtime Mods page)\n", skipped, ids,
            skipped > listed ? ", ..." : "");
    }
    for (int i = 0; i < H->nknown; i++) {
        RmKnown *k = H->known[i];
        for (int a = 0; a < k->nadvisories; a++) {
            RmAdvisory *ad = &k->advisories[a];
            LOG("[rm] advisory %s: %s %s %s: %s (fix: %s)\n", k->id, ad->kind, ad->target, ad->range, ad->reason, ad->fix);
        }
    }
}

const char *runtime_mods_dir(void) {
    const char *e = getenv("MHGU_RUNTIME_MODS_DIR");
    return (e && *e) ? e : "runtime_mods";
}

void runtime_mods_make_dir(void) {
    const char *d = runtime_mods_dir();
    if (rm_mkdir(d) != 0 && errno != EEXIST) LOG("[rm] cannot create %s: %s\n", d, strerror(errno));
}

// Drop-in mods: every platform auto-discovers runtime_mods/<id>/ (enabled by default). enabled.txt is now only an
// optional opt-out/order list: plain lines keep the listed order, `# off: <id>` disables a mod, and stale entries for
// deleted folders are ignored (no error, no need to edit the file after removing a mod). Android always behaved this
// way; desktop/OHOS now match it.
#define RM_AUTO_ENABLE 1

// Lightweight peek of [mod] id = ... from mod.ini (strips UTF-8 BOM). Returns 1 if a valid id was read.
static int peek_manifest_id(const char *path, char *out, size_t outsz) {
    out[0] = 0;
    size_t n = 0;
    char *buf = read_file_alloc(path, &n);
    if (!buf) return 0;
    char *src = buf;
    if (n >= 3 && !memcmp(src, "\xef\xbb\xbf", 3)) src += 3;
    int in_mod = 1;
    for (char *save = NULL, *line = strtok_r(src, "\r\n", &save); line; line = strtok_r(NULL, "\r\n", &save)) {
        char *t = trim(line);
        if (!*t || *t == '#' || *t == ';') continue;
        if (*t == '[') {
            char *close = strchr(t, ']');
            if (!close) break;
            *close = 0;
            in_mod = !strcmp(trim(t + 1), "mod");
            continue;
        }
        if (!in_mod) continue;
        char *eq = strchr(t, '=');
        if (!eq) continue;
        *eq = 0;
        if (strcmp(trim(t), "id")) continue;
        char *v = trim(eq + 1);
        for (char *c = v; *c; c++)
            if ((*c == '#' || *c == ';') && (c == v || isspace((unsigned char)c[-1]))) { *c = 0; break; }
        v = trim(v);
        if (name_ok(v)) {
            snprintf(out, outsz, "%s", v);
            free(buf);
            return 1;
        }
        break;
    }
    free(buf);
    return 0;
}

typedef struct {
    char id[64];
    char folder[256];
    int used;
} RmDiscovered;

static int discovered_cmp(const void *a, const void *b) {
    const RmDiscovered *x = (const RmDiscovered *)a, *y = (const RmDiscovered *)b;
    int c = strcmp(x->id, y->id);
    return c ? c : strcmp(x->folder, y->folder);
}

// Forge asks for RomFS layers before runtime_mods_init. Share one snapshot, but don't run mod code until init.
void runtime_mods_scan(int auto_enable) {
    if (H->dir[0]) return;
    memset(H, 0, sizeof *H);
    H->auto_enable = auto_enable;
    if (snprintf(H->dir, sizeof H->dir, "%s", runtime_mods_dir()) >= PATH_MAX - 64) {
        set_init_error(NULL, "runtime mods path too long");
        return;
    }
    char path[PATH_MAX];
    struct stat st;

    // 1) Discover every valid subfolder under runtime_mods/ that contains mod.ini.
    //    Folder names may be UTF-8/Chinese (or differ from [mod] id); logical id comes from mod.ini when valid.
    RmDiscovered *disc = NULL;
    int ndisc = 0, cap_disc = 0;
    DIR *d = opendir(H->dir);
    if (d) {
        struct dirent *e;
        while ((e = readdir(d))) {
            const char *folder = e->d_name;
            if (!folder_ok(folder)) continue;
            if ((size_t)snprintf(path, sizeof path, "%s/%s/mod.ini", H->dir, folder) >= sizeof path) continue;
            if (stat(path, &st) != 0 || !S_ISREG(st.st_mode)) continue;
            if (ndisc == cap_disc) {
                int nc = cap_disc ? cap_disc * 2 : 16;
                RmDiscovered *p = realloc(disc, (size_t)nc * sizeof *p);
                if (!p) { set_init_error(NULL, "out of memory"); break; }
                disc = p;
                cap_disc = nc;
            }
            RmDiscovered *item = &disc[ndisc];
            memset(item, 0, sizeof *item);
            snprintf(item->folder, sizeof item->folder, "%s", folder);
            if (!peek_manifest_id(path, item->id, sizeof item->id)) {
                char utf8_name[256];
                folder_to_utf8(folder, utf8_name, sizeof utf8_name);
                snprintf(item->id, sizeof item->id, "%.48s", utf8_name[0] ? utf8_name : folder);
            }
            ndisc++;
        }
        closedir(d);
    }
    if (ndisc > 1) qsort(disc, (size_t)ndisc, sizeof *disc, discovered_cmp);
    // Deduplicate identical logical IDs (keep first in deterministic order).
    int udisc = 0;
    for (int i = 0; i < ndisc; i++) {
        if (udisc > 0 && !strcmp(disc[i].id, disc[udisc - 1].id)) {
            LOG("[rm] duplicate mod id '%s' in folder '%s' (already in '%s'); ignored\n",
                disc[i].id, disc[i].folder, disc[udisc - 1].folder);
            continue;
        }
        if (udisc != i) disc[udisc] = disc[i];
        udisc++;
    }
    ndisc = udisc;

    // 2) Apply enabled.txt ordering and '# off: <id>' opt-outs (matching by logical id or folder name).
    snprintf(path, sizeof path, "%s/enabled.txt", H->dir);
    // Missing enabled.txt is normal now (drop-in): read_enabled returns an empty list, then the folder scan enables all.
    char *list = read_enabled(path);
    if (!list) { free(disc); set_init_error(NULL, "cannot read %s", path); return; }
    for (char *save = NULL, *line = strtok_r(list, "\r\n", &save); line; line = strtok_r(NULL, "\r\n", &save)) {
        char id[64]; int off;
        enabled_entry(line, id, &off);
        if (!*id) continue;
        int di = -1;
        for (int i = 0; i < ndisc; i++) {
            if (!strcmp(disc[i].id, id) || !strcmp(disc[i].folder, id)) { di = i; break; }
        }
        if (di < 0 && (!name_ok(id) || !strcmp(id, ".") || !strcmp(id, ".."))) {
            LOG("[rm] ignored invalid entry in enabled.txt: %s\n", id);
            continue;
        }
        const char *target_id = di >= 0 ? disc[di].id : id;
        RmKnown *k = known_find(target_id);
        if (k) {
            if (off) k->enabled = k->boot_enabled = 0;
            else if (k->boot_enabled) LOG("[rm] ignored duplicate entry in enabled.txt: %s\n", id);
            continue;
        }
        if (di < 0) {
            // Deleted mods (or a part-removed folder without mod.ini) leave stale lines behind: ignore them (no error,
            // no need to edit enabled.txt).
            LOG("[rm] ignored stale enabled.txt entry (no mod folder/mod.ini): %s\n", id);
            continue;
        }
        disc[di].used = 1;
        if (!known_add(disc[di].id, disc[di].folder, !off)) { free(list); free(disc); return; }
    }
    free(list);

    // 3) Append remaining drop-in folders in deterministic id order. Never rewrite enabled.txt just for discovery.
    for (int i = 0; i < ndisc; i++) {
        if (disc[i].used || known_find(disc[i].id)) continue;
        if (!known_add(disc[i].id, disc[i].folder, auto_enable)) break;
    }
    free(disc);
    if (!H->nknown) return;
    int enabled = 0;
    for (int i = 0; i < H->nknown; i++) enabled += H->known[i]->boot_enabled;
    H->plans = calloc((size_t)enabled + 1, sizeof *H->plans);  // one scratch slot for disabled entries
    if (!H->plans) { set_init_error(NULL, "out of memory"); return; }
    for (int i = 0; i < H->nknown; i++) known_manifest(H->known[i], &H->plans[H->nplans]);
}

// The picture shape the enabled mods ask for at launch ([mod] startup_aspect). Called before the window and the
// renderer exist; the last enabled mod (load order) with a value wins. config.c applies it before sizing anything.
float runtime_mods_startup_aspect(void) {
    runtime_mods_scan(RM_AUTO_ENABLE);
    float aspect = 0.0f;
    const char *from = NULL;
    for (int i = 0; i < H->nplans; i++)
        if (H->plans[i].startup_aspect > 0.0f) aspect = H->plans[i].startup_aspect, from = H->plans[i].id;
    if (aspect > 0.0f) LOG("[rm] startup_aspect %.3f requested by mod %s\n", aspect, from ? from : "?");
    return aspect;
}

int runtime_mods_romfs_layers(const char **out, int max) {
    runtime_mods_scan(RM_AUTO_ENABLE);
    if (!H->initialized && !H->plans) return 0;
    int n = 0;
    for (int i = 0; i < H->nknown && n < max; i++) {
        RmKnown *k = H->known[i];
        const char *folder = k->folder[0] ? k->folder : k->id;
        if (!k->boot_enabled || (H->auto_enable && k->failed) || strstr(folder, "..")) continue;
        char path[PATH_MAX];
        snprintf(path, sizeof path, "%s/%s/romfs", H->dir, folder);
        struct stat st;
        if (stat(path, &st) || !S_ISDIR(st.st_mode)) continue;
        out[n] = strdup(path);
        if (!out[n]) { set_error("out of memory"); break; }
        n++;
        LOG("[mods] runtime mod %s: romfs %s\n", k->id, path);
    }
    return n;
}

int runtime_mods_content_pending(void) {
    for (int i = 0; i < H->nmods; ++i) {
        RmMod *m = H->mods[i];
        if (m->batch_count && m->active && !m->failed && !m->rollback_done) return 1;
    }
    return 0;
}

int rm_host_register_content(RmMod *m, const char *json, size_t len) {
    if (!m || m->active || m->failed || m->rollback_done || H->shutting_down) {
        set_error("register_content: init only"); return -1;
    }
    if (!json || !len || len > RM_CONTENT_BATCH_MAX || memchr(json, 0, len)) {
        set_error("register_content: non-empty, no NUL, at most %u bytes per batch", (unsigned)RM_CONTENT_BATCH_MAX);
        return -1;
    }
    if (m->batch_count == m->batch_cap) {
        unsigned cap = m->batch_cap ? m->batch_cap * 2 : 8;
        if (cap <= m->batch_cap) { set_error("register_content: too many batches"); return -1; }
        char **p = realloc(m->batches, (size_t)cap * sizeof *p);
        if (!p) { set_error("register_content: out of memory"); return -1; }
        m->batches = p;
        m->batch_cap = cap;
    }
    char *copy = malloc(len + 1);
    if (!copy) { set_error("register_content: out of memory"); return -1; }
    memcpy(copy, json, len);
    copy[len] = 0;
    m->batches[m->batch_count++] = copy;
    return 0;
}

int rm_host_register_think(RmMod *m, const char *json, size_t len) {
    if (m && m->think_batch) { set_error("only one monster think batch"); return -1; }
    if (rm_host_register_content(m, json, len)) return -1;
    m->think_batch = m->batch_count;
    return 0;
}

// Code requires an explicit opt-in, never a filename or address in register_content JSON.
int rm_host_register_style_module(RmMod *m, const char *json, size_t len, const void *image, size_t bytes) {
    if (!m || m->style_module || !image || bytes < 60 || bytes > RM_STYLE_MAX || memcmp(image, "RMS1", 4)) {
        set_error("register_style_module_v1: expected RMS1 image (max 1MiB)"); return -1;
    }
    void *copy = malloc(bytes);
    if (!copy) { set_error("register_style_module_v1: out of memory"); return -1; }
    if (rm_host_register_content(m, json, len)) { free(copy); return -1; }
    memcpy(copy, image, bytes);
    m->style_batch = m->batch_count;
    m->style_module = copy;
    m->style_size = (uint32_t)bytes;
    return 0;
}

static __thread const RmMod *style_batch;
const void *rm_style_batch(uint32_t *bytes) {
    *bytes = style_batch ? style_batch->style_size : 0;
    return style_batch ? style_batch->style_module : NULL;
}

int runtime_mods_monster_ready(const char *id) {
    if (!id || !*id || !H->initialized || H->shutting_down) return 0;
    for (int i = 0; i < H->nmods; ++i) {
        const RmMod *m = H->mods[i];
        if (m && m->active && !m->failed && !m->rollback_done && !m->hooks_disabled && m->monster_ready &&
            !strcmp(m->id, id)) return 1;
    }
    return 0;
}

// One synchronous GU transaction. Do not infer errors from ordinary log output.
static __thread RmKnown *registering;
// The batch owner, never JSON or the monster controller index, supplies the namespace.
int rm_host_town_key(const char *local, uint32_t len, char key[96], bool npc) {
    if (!registering || !local || !len || len > 31) return 0;
    for (uint32_t i = 0; i < len; ++i) {
        char c = local[i];
        if (!(c >= 'a' && c <= 'z') && !(c >= '0' && c <= '9') && c != '-' && c != '_') return 0;
    }
    int n = snprintf(key, 96, "%s/%.*s", registering->id, (int)len, local);
    if (n <= 0 || n >= 96) return 0;
    const char *files[] = {"v", "a00", "npc"};
    for (int i = 0; i < (npc ? 3 : 2); ++i) {
        char path[144];
        snprintf(path, sizeof path, "nativeNX/arc/rtown/%s/%s.arc", key, files[i]);
        if (!rm_host_romfs_exists(path)) {
            LOG("[rm] town: missing %s\n", path);
            return 0;
        }
    }
    return n;
}
#include "runtime_mod_identity.inc"
#include "runtime_mod_report.inc"
void rm_host_content_error(const char *reason, size_t len) {
    if (!registering || !reason) return;
    char *out = registering->diagnostic;
    size_t cap = sizeof registering->diagnostic - 1;
    if (len > cap) {
        len = cap;
        while (len && ((unsigned char)reason[len] & 0xc0) == 0x80) --len;
    }
    for (size_t i = 0; i < len; ++i) out[i] = (unsigned char)reason[i] < 32 ? ' ' : reason[i];
    out[len] = 0;
}

void runtime_mods_content_drain(struct Cpu *cpu, uint32_t (*send)(struct Cpu *, const char *, uint32_t)) {
    for (int i = 0; i < H->nmods; ++i) {
        RmMod *m = H->mods[i];
        if (!m->batch_count) continue;
        RmKnown *k = known_find(m->id);
        registering = k;
        if (m->active && !m->failed && !m->rollback_done) {
            uint32_t rc = send ? 0 : UINT32_MAX;
            for (unsigned j = 0; !rc && j < m->batch_count; ++j) {
                style_batch = j + 1 == m->style_batch ? m : NULL;
                bool think = j + 1 == m->think_batch;
                bool hooks = !style_batch && m->controller.monster;
                monster_batch_owner = think || hooks ? (uint32_t)i + 1 : 0;
                // Private adapter bits: 31 = hook channel, 30 = no V2 decision function for this batch.
                if (hooks) monster_batch_owner |= think ? 0x80000000u : 0xc0000000u;
                unsigned before = k ? k->nnotes : 0;
                rc = send(cpu, m->batches[j], (uint32_t)strlen(m->batches[j]));
                if (k) {
                    if (!rc) k->accepted_batches++;
                    else k->nnotes = before;  // previous successful batches remain installed
                }
                if (hooks && m->registration_events) {
                    RmMonsterHookV1 result = {.size=sizeof result, .event=RM_HOOK_BATCH_RESULT,
                        .args={3,j+1,rc,m->batch_count}};
                    rm_monster_hook((uint32_t)i+1, &result);
                    m->registration_events = false;
                }
                style_batch = NULL;
                monster_batch_owner = 0;
                if (!rc && think) m->monster_ready = true;
                if (rc && j) LOG("[rm] %s: batch %u rejected; %u earlier batches remain registered\n", m->id, j+1, j);
            }
            if (!rc) activate_content_callbacks(m);
            if (k) {
                k->batch_rc = rc;
                atomic_store(&k->batch, !send ? BATCH_UNAVAILABLE : rc ? BATCH_REJECTED : BATCH_REGISTERED);
            }
            LOG("[rm] register_content %s: %s (rc=%u)%s%s\n", m->id, rc ? "rejected" : "registered", rc,
                !send ? " adapter unavailable" : rc && k && *k->diagnostic ? " " : "", rc && k ? k->diagnostic : "");
        }
        registering = NULL;
        free_content_batches(m);
    }
    if (H->initialized && g_stage == RM_STAGE_SETUP && !runtime_mods_content_pending()) set_stage(RM_STAGE_READY);
}

static RmFrameExit frame_exit;

void runtime_mods_init(const char *port_version) {
    if (H->initialized) return;
    runtime_mods_scan(RM_AUTO_ENABLE);
    identity_load();  // B1.2b: mapping must be loaded before any mod claims IDs or binds keys
    g_interp_insn_hook = NULL;
    g_interp_insn_after = NULL;
    g_interp_insn_need_interp = NULL;
    snprintf(H->port_version, sizeof H->port_version, "%s", port_version ? port_version : "");
    const char *trace = getenv("MHGU_RM_HOOK_STATS");
    H->report_result = 0;
    H->trace_hooks = trace && !strcmp(trace, "1");
    rm_gameplay_init();  // L1 registers the MHGU named points through rm_host_point_register
    rm_effects_owner_set_host_tag(effects_owner_host_tag);
    init_native_api();
    if (H->nknown > 1) {
        H->ui_order = calloc((size_t)H->nknown, sizeof *H->ui_order);
        if (!H->ui_order) set_error("out of memory");
        else for (int i = 0; i < H->nknown; i++) H->ui_order[i].draft = H->ui_order[i].saved = i;
    }
    rm_ui_bind(&g_ui_ops);
    H->initialized = 1;
    H->active = 1;
    rm_gameplay_enable_tracking();  // L1 installs fnhook tracking now that the host is active
    g_stage = RM_STAGE_PRE_REGISTER;
    set_stage(RM_STAGE_REGISTER);
    load_plans(H->plans, H->nplans);
    for (int i = 0; i < H->nknown; i++) {
        RmKnown *k = H->known[i];
        k->failed = k->boot_enabled && !rm_host_mod_loaded(NULL, k->id);
    }
    // Advisories are evaluated against the final loaded set (after init/required failures), while plans are alive.
    compute_advisories(H->plans, H->nplans);
    free(H->plans);
    H->plans = NULL;
    for (int i = 0; i < H->nmods; ++i) {
        RmMod *m = H->mods[i];
        if (m->active && !m->batch_count) activate_content_callbacks(m);
        if (!mod_skip(m) && m->effects && m->effects->auto_camera) fx_auto_camera = true;
        if (m->active && m->batch_count) {
            RmKnown *k = known_find(m->id);
            if (k) atomic_store(&k->batch, BATCH_PENDING);
        }
    }
    camera_start();
    // All mods registered: enter SETUP (setup hooks fire once). Without pending content batches the
    // runtime is immediately READY; otherwise READY is entered when content_drain finishes.
    set_stage(RM_STAGE_SETUP);
    if (!runtime_mods_content_pending()) set_stage(RM_STAGE_READY);
    atomic_store(&frame_exit.state, runtime_mods_loaded_count() ? RM_EXIT_ACTIVE : RM_EXIT_OFF);
    LOG("[rm] Runtime Mods: %d loaded, %d failed (Lua %s%s)\n", runtime_mods_loaded_count(), runtime_mods_failed_count(),
        rm_lua_backend_name(), RM_NATIVE_DESKTOP ? " + native" : "");
    log_startup_diagnostics();
}

// Resolve config keys once. Only the game thread touches the mod and setting
// records. The render thread may outlive those records during shutdown.
static RmMod *filter_owner;
static RmSetting *scene_switch, *scene_param[RM_SCENE_PARAMS];
static pthread_mutex_t scene_config_lock = PTHREAD_MUTEX_INITIALIZER;
static float scene_values[RM_SCENE_PARAMS];
static atomic_bool filter_enabled;
static atomic_uint scene_bake_revision;
static atomic_int scene_bake_state;
unsigned rm_scene_bake_revision(void) { return atomic_load(&scene_bake_revision); }
void rm_scene_bake_refresh(void) { atomic_fetch_add(&scene_bake_revision,1); }
int rm_scene_bake_status(void) { return atomic_load(&scene_bake_state); }
void rm_scene_bake_report(int status) { atomic_store(&scene_bake_state,status); }
static atomic_int nr_status;
int rm_scene_nr_status(void) { return atomic_load(&nr_status); }
void rm_scene_nr_report(int status) { atomic_store(&nr_status, status); }

static void publish_scene_options(void) {
    int on = !mod_skip(filter_owner) && (!scene_switch || scene_switch->bval);
    float values[RM_SCENE_PARAMS] = {0};
    for (int i = 0; on && i < RM_SCENE_PARAMS; i++) {
        RmSetting *s = scene_param[i];
        if (!s || !s->active) continue;
        if (s->spec.kind == RM_SET_INT) values[i] = (float)s->ival;
        if (s->spec.kind == RM_SET_BOOL) values[i] = (float)s->bval;
        if (s->spec.kind == RM_SET_FLOAT) values[i] = (float)s->fval;
        if (s->spec.kind == RM_SET_CHOICE) values[i] = (float)s->choice_index;
        if (!__builtin_isfinite(values[i])) values[i] = 0;
    }
    pthread_mutex_lock(&scene_config_lock);
    memcpy(scene_values, values, sizeof scene_values);
    atomic_store_explicit(&filter_enabled, on, memory_order_relaxed);
    pthread_mutex_unlock(&scene_config_lock);
}

void rm_render_watch_scene(const char *id) {
    filter_owner = NULL;
    for (int i = 0; id && i < H->nmods; i++) {
        RmMod *m = H->mods[i];
        if (mod_skip(m) || strcmp(m->id, id)) continue;
        filter_owner = m;
        scene_switch = find_setting_key(m, "scene_enabled");
        if (scene_switch && scene_switch->spec.kind != RM_SET_BOOL) scene_switch = NULL;
        for (int j = 0; j < RM_SCENE_PARAMS; ++j) {
            char key[24];
            snprintf(key, sizeof key, "scene_%d", j);
            scene_param[j] = find_setting_key(m, key);
        }
        break;
    }
    publish_scene_options();
}

bool rm_render_scene_enabled(void) {
    return atomic_load_explicit(&filter_enabled, memory_order_relaxed);
}

int rm_render_scene_options(float out[RM_SCENE_PARAMS]) {
    pthread_mutex_lock(&scene_config_lock);
    int on = rm_render_scene_enabled();
    memcpy(out, scene_values, sizeof scene_values);
    pthread_mutex_unlock(&scene_config_lock);
    return on;
}

void runtime_mods_visit_loaded(void (*visit)(const char *, const char *)) {
    for (int i = 0; i < H->nmods; ++i) {
        const RmMod *m = H->mods[i];
        if (m->active && !m->failed && !m->rollback_done) visit(m->id, m->dir);
    }
}

void runtime_mods_prepare_exit(void) {
    // A guest-initiated exit cannot wait on its own next update. The window
    // thread may close during loading, a pause or a device failure, so bound
    // the wait and retain the existing shutdown path if no frame arrives.
    if (kernel_current_cpu()) return;
    int status = rm_frame_exit_wait(&frame_exit, now_ns, 250000000);
    if (status > 0) LOG("[rm] exit: gameplay thread parked at frame boundary\n");
    if (status < 0) LOG("[rm] exit: no gameplay frame within 250 ms, continuing shutdown\n");
}

void runtime_mods_shutdown(void) {
    if (filter_owner) rm_render_watch_scene(NULL);
    if (!H->dir[0]) return;
    if (H->trace_hooks) report_hooks(NULL, NULL);
    if (g_stage != RM_STAGE_SHUTDOWN) set_stage(RM_STAGE_SHUTDOWN);
    stage_hooks_clear_all();
    // Close script clients before a native provider tries to release its bank.
    for (int i = 0; i < H->nmods; i++) {
        RmMod *m = H->mods[i];
        if (!m) continue;
        m->ui_font = 0;
        rm_script_fx_disable(m);
    }
    camera_reset();
    memset(g_ui_font_owner, 0, sizeof g_ui_font_owner);
    free(H->plans);
    H->plans = NULL;
    for (int i = 0; i < H->nmods; i++) {
        RmMod *m = H->mods[i];
        if (m->active || m->failed) {
            H->shutting_down = 1;
            remove_mod_bits(m);
            remove_mod_patches(m);
            if (m->is_native) close_native(m);
            else if (m->is_wasm) rm_wasm_close(m);
            else if (m->lua_priv) rm_lua_close(m);
            free_locales(m);
        }
    }
    fx_shutdown();
    // Free every dynamic vector (P3.4 leak hygiene / valgrind attribution). Handles are invalid after shutdown.
    for (int i = 0; i < H->nmods; i++) {
        RmMod *m = H->mods[i];
        if (m->active || m->failed) {
            remove_mod_bits(m);
            remove_mod_patches(m);
        }
        rm_pcm_drop_owner(m);
        if (!m->is_native || m->native_lib) close_native(m);
        if (m->is_wasm && m->wasm_priv) rm_wasm_close(m);
        if (!m->is_native && !m->is_wasm && m->lua_priv) rm_lua_close(m);
        free_locales(m);
        free_content_batches(m);
        if (m->setting_groups) {
            free(m->setting_groups->source);
            free(m->setting_groups);
        }
        free(m);
    }
    free(H->mods); H->mods = NULL; H->nmods = H->cap_mods = 0;
    for (int i = 0; i < H->nsettings; i++) free(H->settings[i]);
    free(H->settings); H->settings = NULL; H->nsettings = H->cap_settings = 0;
    for (int i = 0; i < H->nhooks; i++) {
        free(H->hooks[i]->stats);
        free(H->hooks[i]);
    }
    H->hook_stats = NULL;
    free(H->hooks); H->hooks = NULL; H->nhooks = H->cap_hooks = 0;
    for (int i = 0; i < H->ninsns; i++) free(H->insns[i]);
    free(H->insns); H->insns = NULL; H->ninsns = H->cap_insns = 0;
    for (int i = 0; i < H->npanels; i++) free(H->panels[i]);
    free(H->panels); H->panels = NULL; H->npanels = H->cap_panels = 0;
    for (int i = 0; i < H->nevents; i++) free(H->events[i]);
    free(H->events); H->events = NULL; H->nevents = H->cap_events = 0;
    free(H->ui_order); H->ui_order = NULL;
    for (int i = 0; i < H->nknown; i++) {
        free(H->known[i]->notes);
        free(H->known[i]);
    }
    free(H->known); H->known = NULL; H->nknown = H->cap_known = 0;
    for (int i = 0; i < H->npatches; i++) free(H->patches[i]);
    free(H->patches); H->patches = NULL; H->npatches = H->cap_patches = 0;
    free(H->patch_orig); H->patch_orig = NULL; H->npatch_orig = H->cap_patch_orig = 0;
    memset(H->write_conflicts, 0, sizeof H->write_conflicts);
    for (int i = 0; i < H->nconflicts; i++) {
        RmConflict *c = H->conflicts[i];
        if (c->occurrences > 1)
            LOG("[rm] conflict total: %llu | first: %s\n", (unsigned long long)c->occurrences, c->detail);
        free(c);
    }
    free(H->conflicts); H->conflicts = NULL; H->nconflicts = H->cap_conflicts = 0;
    pthread_mutex_lock(&g_guest_arena_lock);
    free(H->guest_blocks); H->guest_blocks = NULL; H->nguest_blocks = H->cap_guest_blocks = 0;
    for (int i = 0; i < H->nclaims; i++) free(H->claims[i].json);
    free(H->claims); H->claims = NULL; H->nclaims = H->cap_claims = 0;
    // Mapping entries persist on disk (only released with the host); free the in-memory copy.
    free(H->identity_entries); H->identity_entries = NULL; H->nidentity = H->cap_identity = 0;
    H->identity_ok = 0; H->identity_version = 0; H->identity_digest[0] = 0; H->identity_unavailable[0] = 0;
    for (int i = 0; i < H->ninstances; i++) free(H->instances[i].json);
    free(H->instances); H->instances = NULL; H->ninstances = H->cap_instances = 0; H->next_instance_id = 0;
    H->q_count = H->q_head = 0;
    pthread_mutex_unlock(&g_guest_arena_lock);
    rm_gameplay_reset();  // clear L1 hit tracking state (no stale context across restarts/tests)
    H->active = 0;
    H->initialized = 0;
    H->shutting_down = 0;
    g_stage = RM_STAGE_PRE_REGISTER;
    g_interp_insn_hook = NULL;
    g_interp_insn_after = NULL;
    g_interp_insn_need_interp = NULL;
    rm_ui_draw_bind(NULL);
    scene_shutdown();
    rm_ui_textures_reset();
    rm_ui_bind(NULL);
    H->dir[0] = 0;
}

int rm_host_keybind_get(const char *row, char *out, int outsz) { return host_input_bind_get(row, out, outsz); }
int rm_host_keybind_mod(const char *row, char *out, int outsz) { return host_input_bind_mod(row, out, outsz); }
int rm_host_keybind_set(const char *row, const char *text) { return host_input_bind_set(row, text); }

// ---- P4.3 input snapshot / queries (Forge forge_input_* parity starter) ------------------------------------------
static const struct { const char *name; int code; } rm_pad_names[] = {
    {"Pad A", 0x2000}, {"Pad B", 0x2001}, {"Pad X", 0x2002}, {"Pad Y", 0x2003},
    {"Pad L", 0x2009}, {"Pad R", 0x200A}, {"Pad ZL", 0x2040}, {"Pad ZR", 0x2041},
    {"Pad LStick", 0x2007}, {"Pad RStick", 0x2008}, {"Pad Plus", 0x2006}, {"Pad Minus", 0x2004},
    {"Pad Up", 0x200B}, {"Pad Down", 0x200C}, {"Pad Left", 0x200D}, {"Pad Right", 0x200E},
};
static const char *rm_pad_name(int code) {
    for (size_t i = 0; i < sizeof rm_pad_names / sizeof *rm_pad_names; i++)
        if (rm_pad_names[i].code == code) return rm_pad_names[i].name;
    return NULL;
}
int rm_host_input_code(const char *name) {
    if (!name || !*name) return 0;
    for (size_t i = 0; i < sizeof rm_pad_names / sizeof *rm_pad_names; i++)
        if (!strcmp(rm_pad_names[i].name, name)) return rm_pad_names[i].code;
    return host_input_key_code(name);
}
static int input_snap_has(const int *codes, int n, int code) {
    for (int i = 0; i < n; i++) if (codes[i] == code) return 1;
    return 0;
}
int rm_host_input_down(int code) { return input_snap_has(H->input_codes, H->ninput, code); }
int rm_host_input_pressed(int code) { return input_snap_has(H->input_codes, H->ninput, code) && !input_snap_has(H->input_prev, H->nprev, code); }
int rm_host_input_released(int code) { return !input_snap_has(H->input_codes, H->ninput, code) && input_snap_has(H->input_prev, H->nprev, code); }
int rm_host_input_key_pressed(char *out, int outsz) {
    if (!H->input_key || !out || outsz < 2) return 0;
    const char *n = rm_pad_name(H->input_key);
    if (!n) n = host_input_key_name(H->input_key);
    if (!n || !*n) return 0;
    snprintf(out, (size_t)outsz, "%s", n);
    return 1;
}
void rm_host_input_mouse(float *x, float *y, uint32_t *buttons, int *inside, float *dx, float *dy) {
    if (x) *x = H->mouse_x;
    if (y) *y = H->mouse_y;
    if (buttons) *buttons = H->mouse_buttons;
    if (inside) *inside = H->mouse_inside;
    if (dx) *dx = H->mouse_dx;
    if (dy) *dy = H->mouse_dy;
}
void rm_host_input_mouse_free(int v) { host_input_set_mouse_free(v != 0); }
int rm_host_input_mouse_free_state(void) { return host_input_mouse_free() ? 1 : 0; }
static float stick_norm(int32_t v) { float f = (float)v / 32767.0f; return f < -1.0f ? -1.0f : f > 1.0f ? 1.0f : f; }
void rm_host_input_sticks(float *lx, float *ly, float *rx, float *ry) {
    if (lx) *lx = H->stick_lx;
    if (ly) *ly = H->stick_ly;
    if (rx) *rx = H->stick_rx;
    if (ry) *ry = H->stick_ry;
}
int rm_host_input_touch(float *x, float *y) {
    if (!H->touch_down) return 0;
    if (x) *x = H->touch_x;
    if (y) *y = H->touch_y;
    return 1;
}
static void input_snapshot(void) {
    HostMouse m;
    memset(&m, 0, sizeof m);
    host_input_rm_mouse(&m);
    int32_t st[4] = {0, 0, 0, 0};
    forge_rm_input_sticks(st);
    H->stick_lx = stick_norm(st[0]); H->stick_ly = stick_norm(st[1]);
    H->stick_rx = stick_norm(st[2]); H->stick_ry = stick_norm(st[3]);
    float tx = 0, ty = 0;
    H->touch_down = forge_rm_input_touch(&tx, &ty);
    H->touch_x = tx; H->touch_y = ty;
    H->mouse_x = m.x; H->mouse_y = m.y; H->mouse_inside = m.inside ? 1 : 0;
    H->mouse_dx = m.dx; H->mouse_dy = m.dy;
    H->mouse_prev = H->mouse_buttons;
    H->mouse_buttons = m.buttons;
    H->input_key = host_input_rm_key_take();
    H->nprev = H->ninput;
    memcpy(H->input_prev, H->input_codes, sizeof H->input_codes);
    H->ninput = host_input_held(H->input_codes, (int)(sizeof H->input_codes / sizeof H->input_codes[0]));
    {   // merge scripted/control-file pad buttons so rm.input_* and style.commands see MHGU_CONTROL/MHGU_INPUT presses
        int extra[32];
        int cap = (int)(sizeof H->input_codes / sizeof H->input_codes[0]) - H->ninput;
        int en = cap > 0 ? host_input_scripted_held(extra, cap < (int)(sizeof extra / sizeof *extra) ? cap : (int)(sizeof extra / sizeof *extra)) : 0;
        for (int i = 0; i < en; i++) {
            int dup = 0;
            for (int j = 0; j < H->ninput; j++) if (H->input_codes[j] == extra[i]) { dup = 1; break; }
            if (!dup) H->input_codes[H->ninput++] = extra[i];
        }
    }
    if (H->ninput < 0) H->ninput = 0;
}

void runtime_mods_frame(float dt) {
    // The original update and its synchronous guest calls have returned.
    // Once acknowledged, never read the host or guest state again.
    if (rm_frame_exit_arrive(&frame_exit)) {
        const struct timespec delay = {1, 0};
        for (;;) nanosleep(&delay, NULL);
    }
    input_snapshot();
    if (!H->initialized || !H->active) return;
    if (camera_watched) camera_frame();
    for (int i = 0; i < H->nmods && !H->shutting_down; ++i) {
        RmMod *m = H->mods[i];
        if (mod_skip(m) || !m->controller_ready || !m->controller.update || m->controller_busy) continue;
        RmMod *prev = g_native_running;
        RmCall *saved = t_lua_call;
        t_lua_call = NULL;
        g_native_running = m->is_native ? m : NULL;
        m->controller_busy = true;
        m->controller.update(m->native_api, m->controller.user, dt);
        m->controller_busy = false;
        g_native_running = prev;
        t_lua_call = saved;
    }
    int have_frame = 0;
    for (int i = 0; i < H->nevents; i++)
        if (H->events[i]->active && H->events[i]->mod->active && !H->events[i]->mod->hooks_disabled && !strcmp(H->events[i]->name, "host.frame")) {
            have_frame = 1;
            break;
        }
    if (have_frame) runtime_mods_events_emit("host.frame", (double)dt);
    if (H->q_count > 0) runtime_mods_events_drain();
    fx_frame(dt);
    if (filter_owner) publish_scene_options();
}

// ----------------------------------------------------------------------------- introspection

// ---- M5-4: last NVN draw snapshot (cmdbuf.c draw_trace -> here; Lua rm.nvn_draw) -------------------------------
static RmNvnDrawInfo g_nvn_draw;
static RmNvnDrawInfo g_nvn_ring[RM_NVN_DRAW_RING];
static int g_nvn_ring_n, g_nvn_ring_next;
static uint32_t g_nvn_gen;
void rm_nvn_draw_note(const char *what, uint32_t lr, uint32_t count, uint64_t index_buffer,
                      const uint64_t *vb_addr, const uint64_t *vb_size, int vb_count) {
    if (vb_count < 0) vb_count = 0;
    if (vb_count > 8) vb_count = 8;
    RmNvnDrawInfo d;
    memset(&d, 0, sizeof d);
    if (what) snprintf(d.what, sizeof d.what, "%s", what);
    d.lr = lr, d.count = count, d.index_buffer = index_buffer, d.vb_count = (uint32_t)vb_count;
    for (int i = 0; i < 8; i++) {
        d.vb_addr[i] = i < vb_count ? vb_addr[i] : 0;
        d.vb_size[i] = i < vb_count ? vb_size[i] : 0;
    }
    d.generation = ++g_nvn_gen;
    g_nvn_draw = d;
    g_nvn_ring[g_nvn_ring_next] = d;
    g_nvn_ring_next = (g_nvn_ring_next + 1) % RM_NVN_DRAW_RING;
    if (g_nvn_ring_n < RM_NVN_DRAW_RING) g_nvn_ring_n++;
}
int rm_nvn_draw_get(RmNvnDrawInfo *out) {
    if (!out || !g_nvn_draw.generation) return 0;
    *out = g_nvn_draw;
    return 1;
}
int rm_nvn_draws(RmNvnDrawInfo *out, int max) {
    if (!out || max <= 0) return 0;
    if (max > RM_NVN_DRAW_RING) max = RM_NVN_DRAW_RING;
    if (max > g_nvn_ring_n) max = g_nvn_ring_n;
    for (int i = 0; i < max; i++) {
        int slot = (g_nvn_ring_next - 1 - i + RM_NVN_DRAW_RING) % RM_NVN_DRAW_RING;
        out[i] = g_nvn_ring[slot];
    }
    return max;
}
void rm_nvn_draw_clear(void) { memset(&g_nvn_draw, 0, sizeof g_nvn_draw); memset(g_nvn_ring, 0, sizeof g_nvn_ring); g_nvn_ring_n = g_nvn_ring_next = 0; g_nvn_gen = 0; }

int runtime_mods_loaded_count(void) {
    int n = 0;
    for (int i = 0; i < H->nmods; i++) if (H->mods[i]->active) n++;
    return n;
}
const char *runtime_mods_loaded_id(int index) {
    int n = 0;
    for (int i = 0; i < H->nmods; i++)
        if (H->mods[i]->active) {
            if (n == index) return H->mods[i]->id;
            n++;
        }
    return NULL;
}
int runtime_mods_failed_count(void) {
    int n = H->nfailed;
    for (int i = 0; i < H->nmods; i++) if (H->mods[i]->failed) n++;
    return n;
}
int runtime_mods_hook_count(void) {
    int n = 0;
    for (int i = 0; i < H->nhooks; i++) if (H->hooks[i]->active) n++;
    return n;
}
int runtime_mods_setting_count(void) {
    int n = 0;
    for (int i = 0; i < H->nsettings; i++) if (H->settings[i]->active) n++;
    return n;
}
int runtime_mods_event_count(void) {
    int n = 0;
    for (int i = 0; i < H->nevents; i++) if (H->events[i]->active) n++;
    return n;
}
int runtime_mods_conflicts_count(int kind) {
    int n = 0;
    pthread_mutex_lock(&conflict_mu);
    for (int i = 0; i < H->nconflicts; i++)
        if (H->conflicts[i]->active && (kind == 0 || H->conflicts[i]->kind == kind)) n++;
    pthread_mutex_unlock(&conflict_mu);
    return n;
}
int runtime_mods_error_count(const char *mod_id) {
    for (int i = 0; i < H->nmods; i++)
        if (!strcmp(H->mods[i]->id, mod_id ? mod_id : "")) return H->mods[i]->error_count;
    return -1;
}

void runtime_mods_report(void) {
    if (!H->initialized) return;
    int loaded = runtime_mods_loaded_count(), failed = runtime_mods_failed_count();
    if (!loaded && !failed) return;
    LOG("[rm] runtime mods: %d loaded, %d failed\n", loaded, failed);
    for (int i = 0; i < H->nmods; i++) {
        RmMod *m = H->mods[i];
        if (m->active) LOG("[rm]   %s %s (%s%s%s)\n", m->id, m->version, m->is_native ? "native" : m->is_wasm ? "wasm" : "lua", m->hooks_disabled ? ", hooks disabled" : "", m->jit == 0 && !m->is_native && !m->is_wasm ? ", jit off" : "");
        else if (m->failed) LOG("[rm]   %s failed to load\n", m->id);
    }
}
