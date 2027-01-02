// WAMR-backed `kind=wasm` runtime (Phase 2 MVP): one module instance per mod; host imports under module "rm";
// callbacks are exported WASM functions looked up by name (hooks: fn(i32 call_id); events: fn(i32 kind)).
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <pthread.h>
#include <math.h>

#include "runtime_mod_internal.h"
#include "touch_track.h"
#include "runtime_mod_wasm.h"
#include "runtime_mod_effects.h"

#ifdef RM_USE_WAMR
#include "wasm_export.h"
#include "mod_native.h"
#include "mod_native_proxy.h"

typedef struct {
    wasm_module_t mod;
    wasm_module_inst_t inst;
    wasm_function_inst_t think;
    uint32_t exchange, hook_exchange;
    wasm_function_inst_t update, hud, monster_hook;
    wasm_exec_env_t env;
    uint8_t *raw;  // WASM loader keeps pointers into the input buffer (export names): keep until unload
    RmMod *owner;
    uint32_t camera_offset;
    uint32_t fx_offset;
    wasm_function_inst_t fx_complete;
    pthread_t init_thread;
    uint64_t gen;
} RmWasm;

static __thread RmWasm *g_wasm;  // the wasm module whose import/callback is running (game thread)
static void fx_init(RmWasm *w);
static __thread const RmHudFrame *g_hud;
static __thread RmErrorCapture *g_registration_error;
static uint64_t g_wasm_gen;
// Per-thread exec env cache keyed by module generation: callbacks from several WASM mods can interleave on the game
// thread; a single cached env thrashed between modules and created a fresh env per callback (RSS grew ~8 MB/s).
typedef struct { wasm_exec_env_t env; uint64_t gen; } RmTlsEnv;
static __thread RmTlsEnv *t_envs;
static __thread int t_nenvs, t_capenvs;
static int g_wamr_ready;
static int g_natives_ready;

static int wasm_err(char *err, size_t n, const char *msg) {
    snprintf(err, n, "%.280s", msg ? msg : "wasm error");
    return -1;
}

static char *wasm_str(RmWasm *w, uint32_t ptr, uint32_t len) {
    if (!w || !w->inst || len > 400 || !wasm_runtime_validate_app_addr(w->inst, ptr, len)) return NULL;
    char *s = malloc((size_t)len + 1);
    if (!s) return NULL;
    memcpy(s, wasm_runtime_addr_app_to_native(w->inst, ptr), len);
    s[len] = 0;
    return s;
}

static uint32_t wasm_setting(int kind, uint32_t ip, uint32_t il, uint32_t pp, uint32_t pl, uint32_t kp, uint32_t kl,
                             uint32_t lp, uint32_t ll, uint32_t hp, uint32_t hl, int def) {
    if (!g_wasm || !g_wasm->owner) return (uint32_t)-1;
    char *id = wasm_str(g_wasm, ip, il), *page = wasm_str(g_wasm, pp, pl), *key = wasm_str(g_wasm, kp, kl);
    char *label = wasm_str(g_wasm, lp, ll), *help = wasm_str(g_wasm, hp, hl);
    uint32_t rc = (uint32_t)-1;
    if (id && page && key && label && help) {
        RmSettingSpec s;
        memset(&s, 0, sizeof s);
        s.kind = kind;
        snprintf(s.id, sizeof s.id, "%.39s", id);
        snprintf(s.page, sizeof s.page, "%.23s", page);
        snprintf(s.key, sizeof s.key, "%.63s", key);
        snprintf(s.label, sizeof s.label, "%.199s", label);
        snprintf(s.help, sizeof s.help, "%.511s", help);
        if (kind == RM_SET_BOOL) s.def_bool = def ? 1 : 0;
        else s.def_int = def;
        int slot = 0;
        if (rm_host_setting_add(g_wasm->owner, &s, &slot) == 0) rc = (uint32_t)(slot + 1);
    }
    free(id); free(page); free(key); free(label); free(help);
    return rc;
}

// ---- raw native imports (module "rm"): args are the wasm argument slots, args[0] receives an i32 return.
static void n_log(wasm_exec_env_t env, uint64_t *args) {
    (void)env;
    native_raw_return_type(uint32_t, args);
    native_raw_get_arg(uint32_t, level, args);
    native_raw_get_arg(uint32_t, ptr, args);
    native_raw_get_arg(uint32_t, len, args);
    char *s = wasm_str(g_wasm, ptr, len);
    if (s) { rm_host_log(g_wasm->owner, (int)level, s); free(s); }
    native_raw_set_return(0);
}
static void n_notify(wasm_exec_env_t env, uint64_t *args) {
    (void)env;
    native_raw_return_type(uint32_t, args);
    native_raw_get_arg(uint32_t, tp, args);
    native_raw_get_arg(uint32_t, tl, args);
    native_raw_get_arg(uint32_t, xp, args);
    native_raw_get_arg(uint32_t, xl, args);
    char *t = wasm_str(g_wasm, tp, tl), *x = wasm_str(g_wasm, xp, xl);
    if (t && x) rm_host_notify(g_wasm->owner, t, x);
    free(t); free(x);
    native_raw_set_return(0);
}
#define WSTR_ARGS() \
    native_raw_get_arg(uint32_t, ip, args); native_raw_get_arg(uint32_t, il, args); \
    native_raw_get_arg(uint32_t, pp, args); native_raw_get_arg(uint32_t, pl, args); \
    native_raw_get_arg(uint32_t, kp, args); native_raw_get_arg(uint32_t, kl, args); \
    native_raw_get_arg(uint32_t, lp, args); native_raw_get_arg(uint32_t, ll, args); \
    native_raw_get_arg(uint32_t, hp, args); native_raw_get_arg(uint32_t, hl, args); \
    native_raw_get_arg(uint32_t, def, args)
static void n_setting_bool(wasm_exec_env_t env, uint64_t *args) {
    (void)env; native_raw_return_type(uint32_t, args); WSTR_ARGS();
    native_raw_set_return(wasm_setting(RM_SET_BOOL, ip, il, pp, pl, kp, kl, lp, ll, hp, hl, (int)def));
}
static void n_setting_int(wasm_exec_env_t env, uint64_t *args) {
    (void)env; native_raw_return_type(uint32_t, args); WSTR_ARGS();
    native_raw_set_return(wasm_setting(RM_SET_INT, ip, il, pp, pl, kp, kl, lp, ll, hp, hl, (int)def));
}
#undef WSTR_ARGS
static void n_config_get_bool(wasm_exec_env_t env, uint64_t *args) {
    (void)env; native_raw_return_type(uint32_t, args);
    native_raw_get_arg(uint32_t, kp, args); native_raw_get_arg(uint32_t, kl, args);
    char *k = wasm_str(g_wasm, kp, kl);
    int kind = 0, b = 0;
    long i = 0;
    uint32_t rc = (uint32_t)-1;
    if (k && rm_host_config_get(g_wasm->owner, k, &kind, &b, &i, NULL, NULL, 0) == 0 && kind == RM_SET_BOOL) rc = b ? 1 : 0;
    free(k);
    native_raw_set_return(rc);
}
static void n_config_get_int(wasm_exec_env_t env, uint64_t *args) {
    (void)env; native_raw_return_type(uint32_t, args);
    native_raw_get_arg(uint32_t, kp, args); native_raw_get_arg(uint32_t, kl, args);
    char *k = wasm_str(g_wasm, kp, kl);
    int kind = 0; long i = 0;
    uint32_t rc = (uint32_t)-1;
    if (k && rm_host_config_get(g_wasm->owner, k, &kind, NULL, &i, NULL, NULL, 0) == 0 && kind == RM_SET_INT) rc = (uint32_t)i;
    free(k);
    native_raw_set_return(rc);
}
static void raw_hook_add(wasm_exec_env_t env, uint64_t *args) {
    (void)env; native_raw_return_type(uint32_t, args);
    native_raw_get_arg(uint32_t, pp, args); native_raw_get_arg(uint32_t, pl, args);
    native_raw_get_arg(uint32_t, phase, args); native_raw_get_arg(uint32_t, prio, args);
    native_raw_get_arg(uint32_t, fp, args); native_raw_get_arg(uint32_t, fl, args);
    native_raw_get_arg(uint32_t, flags, args);
    char *point = wasm_str(g_wasm, pp, pl), *fn = wasm_str(g_wasm, fp, fl);
    uint32_t rc = (uint32_t)-1;
    if (point && fn) {
        void *wfn = rm_wasm_lookup(g_wasm->owner, fn);
        int h = 0;
        if (wfn && rm_host_wasm_hook_add(g_wasm->owner, point, (int)phase, (int)prio, wfn, (int)flags, &h) == 0) rc = (uint32_t)h;
    }
    free(point); free(fn);
    native_raw_set_return(rc);
}
static void raw_hook_add_addr(wasm_exec_env_t env, uint64_t *args) {
    (void)env; native_raw_return_type(uint32_t, args);
    native_raw_get_arg(uint32_t, addr, args);
    native_raw_get_arg(uint32_t, phase, args); native_raw_get_arg(uint32_t, prio, args);
    native_raw_get_arg(uint32_t, fp, args); native_raw_get_arg(uint32_t, fl, args);
    native_raw_get_arg(uint32_t, flags, args);
    char *fn = wasm_str(g_wasm, fp, fl);
    uint32_t rc = (uint32_t)-1;
    if (fn) {
        void *wfn = rm_wasm_lookup(g_wasm->owner, fn);
        int h = 0;
        if (wfn && rm_host_wasm_hook_add_addr(g_wasm->owner, addr, (int)phase, (int)prio, wfn, (int)flags, &h) == 0) rc = (uint32_t)h;
    }
    free(fn);
    native_raw_set_return(rc);
}
static void n_style_query(wasm_exec_env_t env, uint64_t *args) {
    (void)env; native_raw_return_type(uint32_t, args);
    native_raw_get_arg(uint32_t, actor, args);
    native_raw_set_return(rm_host_style_query(actor));
}
static void n_style_filter(wasm_exec_env_t env, uint64_t *args) {
    (void)env; native_raw_return_type(uint32_t, args);
    native_raw_get_arg(uint32_t, h, args);
    native_raw_get_arg(uint32_t, id, args);
    native_raw_get_arg(uint32_t, arg, args);
    native_raw_set_return((uint32_t)rm_host_style_filter(g_wasm->owner, (int)h, id, arg));
}
static void n_hook_remove(wasm_exec_env_t env, uint64_t *args) {
    (void)env; native_raw_return_type(uint32_t, args);
    native_raw_get_arg(uint32_t, h, args);
    native_raw_set_return(rm_host_hook_remove(g_wasm->owner, (int)h) == 0 ? 0 : (uint32_t)-1);
}
static void raw_event_add(wasm_exec_env_t env, uint64_t *args) {
    (void)env; native_raw_return_type(uint32_t, args);
    native_raw_get_arg(uint32_t, np, args); native_raw_get_arg(uint32_t, nl, args);
    native_raw_get_arg(uint32_t, prio, args);
    native_raw_get_arg(uint32_t, fp, args); native_raw_get_arg(uint32_t, fl, args);
    char *name = wasm_str(g_wasm, np, nl), *fn = wasm_str(g_wasm, fp, fl);
    uint32_t rc = (uint32_t)-1;
    if (name && fn) {
        void *wfn = rm_wasm_lookup(g_wasm->owner, fn);
        int h = 0;
        if (wfn && rm_host_wasm_event_add(g_wasm->owner, name, (int)prio, wfn, &h) == 0) rc = (uint32_t)h;
    }
    free(name); free(fn);
    native_raw_set_return(rc);
}
static void n_event_remove(wasm_exec_env_t env, uint64_t *args) {
    (void)env; native_raw_return_type(uint32_t, args);
    native_raw_get_arg(uint32_t, h, args);
    native_raw_set_return(rm_host_event_remove(g_wasm->owner, (int)h) == 0 ? 0 : (uint32_t)-1);
}
static void n_call_arg(wasm_exec_env_t env, uint64_t *args) {
    (void)env; native_raw_return_type(uint32_t, args);
    native_raw_get_arg(uint32_t, id, args); native_raw_get_arg(uint32_t, idx, args);
    uint32_t v = 0;
    native_raw_set_return(rm_host_wasm_call_arg(g_wasm->owner, id, (int)idx, &v) == 0 ? v : (uint32_t)-1);
}
static void n_call_set_arg(wasm_exec_env_t env, uint64_t *args) {
    (void)env; native_raw_return_type(uint32_t, args);
    native_raw_get_arg(uint32_t, id, args); native_raw_get_arg(uint32_t, idx, args); native_raw_get_arg(uint32_t, val, args);
    native_raw_set_return(rm_host_wasm_call_set_arg(g_wasm->owner, id, (int)idx, val) == 0 ? 0 : (uint32_t)-1);
}
static void n_call_result(wasm_exec_env_t env, uint64_t *args) {
    (void)env; native_raw_return_type(uint32_t, args);
    native_raw_get_arg(uint32_t, id, args);
    uint32_t v = 0;
    native_raw_set_return(rm_host_wasm_call_result(g_wasm->owner, id, &v) == 0 ? v : (uint32_t)-1);
}
static void n_call_set_result(wasm_exec_env_t env, uint64_t *args) {
    (void)env; native_raw_return_type(uint32_t, args);
    native_raw_get_arg(uint32_t, id, args); native_raw_get_arg(uint32_t, val, args);
    native_raw_set_return(rm_host_wasm_call_set_result(g_wasm->owner, id, val) == 0 ? 0 : (uint32_t)-1);
}
static void n_call_next(wasm_exec_env_t env, uint64_t *args) {
    (void)env; native_raw_return_type(uint32_t, args);
    native_raw_get_arg(uint32_t, id, args);
    native_raw_set_return(rm_host_wasm_call_next(g_wasm->owner, id) == 0 ? 0 : (uint32_t)-1);
}
static void n_call_skip(wasm_exec_env_t env, uint64_t *args) {
    (void)env; native_raw_return_type(uint32_t, args);
    native_raw_get_arg(uint32_t, id, args); native_raw_get_arg(uint32_t, val, args);
    native_raw_set_return(rm_host_wasm_call_skip(g_wasm->owner, id, val) == 0 ? 0 : (uint32_t)-1);
}
static void n_mod_loaded(wasm_exec_env_t env, uint64_t *args) {
    (void)env; native_raw_return_type(uint32_t, args);
    native_raw_get_arg(uint32_t, ip, args); native_raw_get_arg(uint32_t, il, args);
    char *id = wasm_str(g_wasm, ip, il);
    uint32_t rc = id && rm_host_mod_loaded(g_wasm->owner, id) ? 1 : 0;
    free(id);
    native_raw_set_return(rc);
}
// v18 query imports: capabilities, lifecycle stage, readiness/state. Unknown/invalid ids answer 0.
static void n_capability_version(wasm_exec_env_t env, uint64_t *args) {
    (void)env; native_raw_return_type(uint32_t, args);
    native_raw_get_arg(uint32_t, cap, args);
    uint32_t supported = 0, version = 0, flags = 0;
    rm_host_capability_query(cap, &supported, &version, &flags);
    native_raw_set_return(supported ? version : 0);
}
static void n_capability_flags(wasm_exec_env_t env, uint64_t *args) {
    (void)env; native_raw_return_type(uint32_t, args);
    native_raw_get_arg(uint32_t, cap, args);
    uint32_t supported = 0, version = 0, flags = 0;
    rm_host_capability_query(cap, &supported, &version, &flags);
    native_raw_set_return(supported ? flags : 0);
}
static void n_stage(wasm_exec_env_t env, uint64_t *args) {
    (void)env; native_raw_return_type(uint32_t, args);
    native_raw_set_return((uint32_t)rm_host_stage());
}
static void n_mod_ready(wasm_exec_env_t env, uint64_t *args) {
    (void)env; native_raw_return_type(uint32_t, args);
    native_raw_get_arg(uint32_t, ip, args); native_raw_get_arg(uint32_t, il, args);
    char *id = wasm_str(g_wasm, ip, il);
    uint32_t rc = id && rm_host_mod_ready(id) ? 1 : 0;
    free(id);
    native_raw_set_return(rc);
}
static void n_mod_state(wasm_exec_env_t env, uint64_t *args) {
    (void)env; native_raw_return_type(uint32_t, args);
    native_raw_get_arg(uint32_t, ip, args); native_raw_get_arg(uint32_t, il, args);
    char *id = wasm_str(g_wasm, ip, il);
    int state = RM_MOD_STATE_ABSENT, stage = 0;
    if (id && rm_host_mod_state(id, &state, &stage, NULL, 0) != 0) state = RM_MOD_STATE_ABSENT;
    free(id);
    native_raw_set_return((uint32_t)state);
}
static void n_point_addr(wasm_exec_env_t env, uint64_t *args) {
    (void)env; native_raw_return_type(uint32_t, args);
    native_raw_get_arg(uint32_t, np, args); native_raw_get_arg(uint32_t, nl, args);
    char *name = wasm_str(g_wasm, np, nl);
    uint32_t a = name ? rm_host_point_addr(name) : 0;
    free(name);
    native_raw_set_return(a);
}
static uint32_t wasm_setting_text(uint32_t ip, uint32_t il, uint32_t pp, uint32_t pl, uint32_t kp, uint32_t kl,
                                  uint32_t lp, uint32_t ll, uint32_t hp, uint32_t hl, uint32_t dp, uint32_t dl) {
    if (!g_wasm || !g_wasm->owner) return (uint32_t)-1;
    char *id = wasm_str(g_wasm, ip, il), *page = wasm_str(g_wasm, pp, pl), *key = wasm_str(g_wasm, kp, kl);
    char *label = wasm_str(g_wasm, lp, ll), *help = wasm_str(g_wasm, hp, hl), *def = wasm_str(g_wasm, dp, dl);
    uint32_t rc = (uint32_t)-1;
    if (id && page && key && label && help && def) {
        RmSettingSpec s; memset(&s, 0, sizeof s); s.kind = RM_SET_TEXT;
        snprintf(s.id, sizeof s.id, "%.39s", id); snprintf(s.page, sizeof s.page, "%.23s", page);
        snprintf(s.key, sizeof s.key, "%.63s", key); snprintf(s.label, sizeof s.label, "%.199s", label);
        snprintf(s.help, sizeof s.help, "%.511s", help); snprintf(s.def_text, sizeof s.def_text, "%.127s", def);
        int slot = 0;
        if (rm_host_setting_add(g_wasm->owner, &s, &slot) == 0) rc = (uint32_t)(slot + 1);
    }
    free(id); free(page); free(key); free(label); free(help); free(def);
    return rc;
}
static uint32_t wasm_setting_float(uint32_t ip, uint32_t il, uint32_t pp, uint32_t pl, uint32_t kp, uint32_t kl,
                                   uint32_t lp, uint32_t ll, uint32_t hp, uint32_t hl, double def, double min, double max, double step) {
    if (!g_wasm || !g_wasm->owner) return (uint32_t)-1;
    char *id = wasm_str(g_wasm, ip, il), *page = wasm_str(g_wasm, pp, pl), *key = wasm_str(g_wasm, kp, kl);
    char *label = wasm_str(g_wasm, lp, ll), *help = wasm_str(g_wasm, hp, hl);
    uint32_t rc = (uint32_t)-1;
    if (id && page && key && label && help) {
        RmSettingSpec s; memset(&s, 0, sizeof s); s.kind = RM_SET_FLOAT;
        snprintf(s.id, sizeof s.id, "%.39s", id); snprintf(s.page, sizeof s.page, "%.23s", page);
        snprintf(s.key, sizeof s.key, "%.63s", key); snprintf(s.label, sizeof s.label, "%.199s", label);
        snprintf(s.help, sizeof s.help, "%.511s", help);
        s.def_float = def; s.fmin = min; s.fmax = max; s.fstep = step;
        int slot = 0;
        if (rm_host_setting_add(g_wasm->owner, &s, &slot) == 0) rc = (uint32_t)(slot + 1);
    }
    free(id); free(page); free(key); free(label); free(help);
    return rc;
}
static uint32_t wasm_setting_choice(uint32_t ip, uint32_t il, uint32_t pp, uint32_t pl, uint32_t kp, uint32_t kl,
                                    uint32_t lp, uint32_t ll, uint32_t hp, uint32_t hl, uint32_t cp, uint32_t cl, int defidx) {
    if (!g_wasm || !g_wasm->owner) return (uint32_t)-1;
    char *id = wasm_str(g_wasm, ip, il), *page = wasm_str(g_wasm, pp, pl), *key = wasm_str(g_wasm, kp, kl);
    char *label = wasm_str(g_wasm, lp, ll), *help = wasm_str(g_wasm, hp, hl), *ch = wasm_str(g_wasm, cp, cl);
    uint32_t rc = (uint32_t)-1;
    if (id && page && key && label && help && ch) {
        RmSettingSpec s; memset(&s, 0, sizeof s); s.kind = RM_SET_CHOICE;
        snprintf(s.id, sizeof s.id, "%.39s", id); snprintf(s.page, sizeof s.page, "%.23s", page);
        snprintf(s.key, sizeof s.key, "%.63s", key); snprintf(s.label, sizeof s.label, "%.199s", label);
        snprintf(s.help, sizeof s.help, "%.511s", help);
        char *p = ch;
        while (p && *p && s.nchoices < 8) {
            char *bar = strchr(p, '|');
            if (bar) *bar = 0;
            if (*p) snprintf(s.choices[s.nchoices++], 64, "%.63s", p);
            p = bar ? bar + 1 : NULL;
        }
        if (s.nchoices >= 2) {
            if (defidx < 0 || defidx >= s.nchoices) defidx = 0;
            snprintf(s.def_choice, sizeof s.def_choice, "%s", s.choices[defidx]);
            int slot = 0;
            if (rm_host_setting_add(g_wasm->owner, &s, &slot) == 0) rc = (uint32_t)(slot + 1);
        }
    }
    free(id); free(page); free(key); free(label); free(help); free(ch);
    return rc;
}
static void n_setting_text(wasm_exec_env_t env, uint64_t *args) {
    (void)env; native_raw_return_type(uint32_t, args);
    native_raw_get_arg(uint32_t, ip, args); native_raw_get_arg(uint32_t, il, args);
    native_raw_get_arg(uint32_t, pp, args); native_raw_get_arg(uint32_t, pl, args);
    native_raw_get_arg(uint32_t, kp, args); native_raw_get_arg(uint32_t, kl, args);
    native_raw_get_arg(uint32_t, lp, args); native_raw_get_arg(uint32_t, ll, args);
    native_raw_get_arg(uint32_t, hp, args); native_raw_get_arg(uint32_t, hl, args);
    native_raw_get_arg(uint32_t, dp, args); native_raw_get_arg(uint32_t, dl, args);
    native_raw_set_return(wasm_setting_text(ip, il, pp, pl, kp, kl, lp, ll, hp, hl, dp, dl));
}
static void n_setting_float(wasm_exec_env_t env, uint64_t *args) {
    (void)env; native_raw_return_type(uint32_t, args);
    native_raw_get_arg(uint32_t, ip, args); native_raw_get_arg(uint32_t, il, args);
    native_raw_get_arg(uint32_t, pp, args); native_raw_get_arg(uint32_t, pl, args);
    native_raw_get_arg(uint32_t, kp, args); native_raw_get_arg(uint32_t, kl, args);
    native_raw_get_arg(uint32_t, lp, args); native_raw_get_arg(uint32_t, ll, args);
    native_raw_get_arg(uint32_t, hp, args); native_raw_get_arg(uint32_t, hl, args);
    native_raw_get_arg(double, def, args); native_raw_get_arg(double, min, args);
    native_raw_get_arg(double, max, args); native_raw_get_arg(double, step, args);
    native_raw_set_return(wasm_setting_float(ip, il, pp, pl, kp, kl, lp, ll, hp, hl, def, min, max, step));
}
static void n_setting_choice(wasm_exec_env_t env, uint64_t *args) {
    (void)env; native_raw_return_type(uint32_t, args);
    native_raw_get_arg(uint32_t, ip, args); native_raw_get_arg(uint32_t, il, args);
    native_raw_get_arg(uint32_t, pp, args); native_raw_get_arg(uint32_t, pl, args);
    native_raw_get_arg(uint32_t, kp, args); native_raw_get_arg(uint32_t, kl, args);
    native_raw_get_arg(uint32_t, lp, args); native_raw_get_arg(uint32_t, ll, args);
    native_raw_get_arg(uint32_t, hp, args); native_raw_get_arg(uint32_t, hl, args);
    native_raw_get_arg(uint32_t, cp, args); native_raw_get_arg(uint32_t, cl, args);
    native_raw_get_arg(uint32_t, di, args);
    native_raw_set_return(wasm_setting_choice(ip, il, pp, pl, kp, kl, lp, ll, hp, hl, cp, cl, (int)di));
}
static void n_config_get_string(wasm_exec_env_t env, uint64_t *args, int wanted) {
    (void)env; native_raw_return_type(uint32_t, args);
    native_raw_get_arg(uint32_t, kp, args); native_raw_get_arg(uint32_t, kl, args);
    native_raw_get_arg(uint32_t, op, args); native_raw_get_arg(uint32_t, ol, args);
    char *k = wasm_str(g_wasm, kp, kl);
    uint32_t rc = (uint32_t)-1;
    if (k && g_wasm->inst && wasm_runtime_validate_app_addr(g_wasm->inst, op, ol) && ol > 0) {
        char tmp[128] = "";
        int kind = 0;
        if (rm_host_config_get(g_wasm->owner, k, &kind, NULL, NULL, NULL, tmp, sizeof tmp) == 0 && kind == wanted) {
            snprintf((char *)wasm_runtime_addr_app_to_native(g_wasm->inst, op), ol, "%s", tmp);
            rc = (uint32_t)strlen(tmp);
        }
    }
    free(k);
    native_raw_set_return(rc);
}
static void n_config_get_text(wasm_exec_env_t env, uint64_t *args) { n_config_get_string(env, args, RM_SET_TEXT); }
static void n_config_get_choice(wasm_exec_env_t env, uint64_t *args) { n_config_get_string(env, args, RM_SET_CHOICE); }
static void n_config_get_float(wasm_exec_env_t env, uint64_t *args) {
    (void)env; native_raw_return_type(double, args);
    native_raw_get_arg(uint32_t, kp, args); native_raw_get_arg(uint32_t, kl, args);
    char *k = wasm_str(g_wasm, kp, kl);
    double f = 0;
    uint32_t ok = 0;
    if (k) {
        int kind = 0;
        if (rm_host_config_get(g_wasm->owner, k, &kind, NULL, NULL, &f, NULL, 0) == 0 && kind == RM_SET_FLOAT) ok = 1;
    }
    free(k);
    native_raw_set_return(ok ? f : 0.0);
}
static void n_guest_read_bytes(wasm_exec_env_t env, uint64_t *args) {
    (void)env; native_raw_return_type(uint32_t, args);
    native_raw_get_arg(uint32_t, addr, args); native_raw_get_arg(uint32_t, op, args); native_raw_get_arg(uint32_t, len, args);
    uint32_t rc = (uint32_t)-1;
    if (g_wasm->inst && wasm_runtime_validate_app_addr(g_wasm->inst, op, len) && rm_host_guest_read_bytes(g_wasm->owner, addr, wasm_runtime_addr_app_to_native(g_wasm->inst, op), (int)len) == 0) rc = 0;
    native_raw_set_return(rc);
}
static void n_guest_write_bytes(wasm_exec_env_t env, uint64_t *args) {
    (void)env; native_raw_return_type(uint32_t, args);
    native_raw_get_arg(uint32_t, addr, args); native_raw_get_arg(uint32_t, ip, args); native_raw_get_arg(uint32_t, len, args);
    uint32_t rc = (uint32_t)-1;
    if (g_wasm->inst && wasm_runtime_validate_app_addr(g_wasm->inst, ip, len) && rm_host_guest_write_bytes(g_wasm->owner, addr, wasm_runtime_addr_app_to_native(g_wasm->inst, ip), (int)len) == 0) rc = 0;
    native_raw_set_return(rc);
}
static void n_patch_add(wasm_exec_env_t env, uint64_t *args) {
    (void)env; native_raw_return_type(uint32_t, args);
    native_raw_get_arg(uint32_t, addr, args); native_raw_get_arg(uint32_t, bp, args); native_raw_get_arg(uint32_t, bl, args);
    native_raw_get_arg(uint32_t, lp, args); native_raw_get_arg(uint32_t, ll, args);
    char *label = wasm_str(g_wasm, lp, ll);
    uint32_t rc = (uint32_t)-1;
    if (label && g_wasm->inst && bl >= 1 && bl <= 64 && wasm_runtime_validate_app_addr(g_wasm->inst, bp, bl)) {
        const void *bytes = wasm_runtime_addr_app_to_native(g_wasm->inst, bp);
        int h = 0;
        if (rm_host_patch_add(g_wasm->owner, addr, bytes, (int)bl, label, &h) == 0) rc = (uint32_t)h;
    }
    free(label);
    native_raw_set_return(rc);
}
static void n_patch_remove(wasm_exec_env_t env, uint64_t *args) {
    (void)env; native_raw_return_type(uint32_t, args);
    native_raw_get_arg(uint32_t, h, args);
    native_raw_set_return(rm_host_patch_remove(g_wasm->owner, (int)h) == 0 ? 0 : (uint32_t)-1);
}

static void n_setting_action(wasm_exec_env_t env, uint64_t *args) {
    (void)env; native_raw_return_type(uint32_t, args);
    native_raw_get_arg(uint32_t, ip, args); native_raw_get_arg(uint32_t, il, args);
    native_raw_get_arg(uint32_t, pp, args); native_raw_get_arg(uint32_t, pl, args);
    native_raw_get_arg(uint32_t, lp, args); native_raw_get_arg(uint32_t, ll, args);
    native_raw_get_arg(uint32_t, hp, args); native_raw_get_arg(uint32_t, hl, args);
    native_raw_get_arg(uint32_t, fp, args); native_raw_get_arg(uint32_t, fl, args);
    char *id = wasm_str(g_wasm, ip, il), *page = wasm_str(g_wasm, pp, pl), *label = wasm_str(g_wasm, lp, ll);
    char *help = wasm_str(g_wasm, hp, hl), *fn = wasm_str(g_wasm, fp, fl);
    uint32_t rc = (uint32_t)-1;
    if (id && page && label && help && fn) {
        void *wfn = rm_wasm_lookup(g_wasm->owner, fn);
        if (wfn) {
            RmSettingSpec s; memset(&s, 0, sizeof s); s.kind = RM_SET_ACTION;
            snprintf(s.id, sizeof s.id, "%.39s", id); snprintf(s.page, sizeof s.page, "%.23s", page);
            snprintf(s.key, sizeof s.key, "%.63s", id); snprintf(s.label, sizeof s.label, "%.199s", label);
            snprintf(s.help, sizeof s.help, "%.511s", help);
            s.is_wasm_action = 1; s.wfn = wfn;
            int slot = 0;
            if (rm_host_setting_add(g_wasm->owner, &s, &slot) == 0) rc = (uint32_t)(slot + 1);
        }
    }
    free(id); free(page); free(label); free(help); free(fn);
    native_raw_set_return(rc);
}
// ---- P4.3 WASM parity: input / keybind / net / HUD panel (imports mirror the Lua/native APIs) ------------------
static void *wasm_out(uint32_t p, uint32_t len) {
    return (g_wasm && g_wasm->inst && p && len && wasm_runtime_validate_app_addr(g_wasm->inst, p, len))
               ? wasm_runtime_addr_app_to_native(g_wasm->inst, p) : NULL;
}
static const char *const WASM_BIND_ROWS[] = {"MoveUp", "MoveDown", "MoveLeft", "MoveRight", "Walk", "A", "B", "X", "Y",
    "L", "R", "ZL", "ZR", "Plus", "Minus", "DpadUp", "DpadDown", "DpadLeft", "DpadRight", "LStick", "RStick", "ItemLeft", "ItemRight"};
static void n_input_down(wasm_exec_env_t env, uint64_t *args) {
    (void)env; native_raw_return_type(uint32_t, args); native_raw_get_arg(uint32_t, c, args);
    native_raw_set_return(rm_host_input_down((int)c) ? 1u : 0u);
}
static void n_input_pressed(wasm_exec_env_t env, uint64_t *args) {
    (void)env; native_raw_return_type(uint32_t, args); native_raw_get_arg(uint32_t, c, args);
    native_raw_set_return(rm_host_input_pressed((int)c) ? 1u : 0u);
}
static void n_input_released(wasm_exec_env_t env, uint64_t *args) {
    (void)env; native_raw_return_type(uint32_t, args); native_raw_get_arg(uint32_t, c, args);
    native_raw_set_return(rm_host_input_released((int)c) ? 1u : 0u);
}
static void n_input_key_pressed(wasm_exec_env_t env, uint64_t *args) {
    (void)env; native_raw_return_type(uint32_t, args);
    native_raw_get_arg(uint32_t, bp, args); native_raw_get_arg(uint32_t, bl, args);
    char buf[64]; void *out = wasm_out(bp, bl);
    uint32_t rc = 0;
    if (out && bl >= 2 && rm_host_input_key_pressed(buf, (int)sizeof buf)) { snprintf((char *)out, bl, "%s", buf); rc = 1; }
    native_raw_set_return(rc);
}
static void n_input_mouse(wasm_exec_env_t env, uint64_t *args) {
    (void)env; native_raw_return_type(uint32_t, args);
    native_raw_get_arg(uint32_t, xp, args); native_raw_get_arg(uint32_t, yp, args);
    native_raw_get_arg(uint32_t, bp, args); native_raw_get_arg(uint32_t, ip, args);
    native_raw_get_arg(uint32_t, dxp, args); native_raw_get_arg(uint32_t, dyp, args);
    float x = 0, y = 0, dx = 0, dy = 0; uint32_t buttons = 0; int inside = 0;
    rm_host_input_mouse(&x, &y, &buttons, &inside, &dx, &dy);
    double gx = (double)x, gy = (double)y, gdx = (double)dx, gdy = (double)dy;
    double *ox = wasm_out(xp, 8), *oy = wasm_out(yp, 8), *odx = wasm_out(dxp, 8), *ody = wasm_out(dyp, 8);
    uint32_t *ob = wasm_out(bp, 4); int *oi = wasm_out(ip, 4);
    if (ox) *ox = gx; if (oy) *oy = gy; if (odx) *odx = gdx; if (ody) *ody = gdy;
    if (ob) *ob = buttons; if (oi) *oi = inside;
    native_raw_set_return(0);
}
static void n_input_sticks(wasm_exec_env_t env, uint64_t *args) {
    (void)env; native_raw_return_type(uint32_t, args);
    native_raw_get_arg(uint32_t, lxp, args); native_raw_get_arg(uint32_t, lyp, args);
    native_raw_get_arg(uint32_t, rxp, args); native_raw_get_arg(uint32_t, ryp, args);
    float lx = 0, ly = 0, rx = 0, ry = 0;
    rm_host_input_sticks(&lx, &ly, &rx, &ry);
    double *ox = wasm_out(lxp, 8), *oy = wasm_out(lyp, 8), *orx = wasm_out(rxp, 8), *ory = wasm_out(ryp, 8);
    if (ox) *ox = lx; if (oy) *oy = ly; if (orx) *orx = rx; if (ory) *ory = ry;
    native_raw_set_return(0);
}
static void n_input_touch(wasm_exec_env_t env, uint64_t *args) {
    (void)env; native_raw_return_type(uint32_t, args);
    native_raw_get_arg(uint32_t, xp, args); native_raw_get_arg(uint32_t, yp, args);
    float x = 0, y = 0; int down = rm_host_input_touch(&x, &y);
    double *ox = wasm_out(xp, 8), *oy = wasm_out(yp, 8);
    if (down && ox) *ox = x; if (down && oy) *oy = y;
    native_raw_set_return(down ? 1u : 0u);
}
static void n_input_mouse_free(wasm_exec_env_t env, uint64_t *args) {
    (void)env; native_raw_return_type(uint32_t, args); native_raw_get_arg(uint32_t, v, args);
    rm_host_input_mouse_free((int)v); native_raw_set_return(0);
}
static void n_keybind_rows_count(wasm_exec_env_t env, uint64_t *args) {
    (void)env; native_raw_return_type(uint32_t, args);
    native_raw_set_return((uint32_t)(sizeof WASM_BIND_ROWS / sizeof *WASM_BIND_ROWS));
}
static void n_keybind_row(wasm_exec_env_t env, uint64_t *args) {
    (void)env; native_raw_return_type(uint32_t, args);
    native_raw_get_arg(uint32_t, i, args); native_raw_get_arg(uint32_t, bp, args); native_raw_get_arg(uint32_t, bl, args);
    void *out = wasm_out(bp, bl);
    uint32_t rc = 0;
    if (out && bl >= 2 && i < sizeof WASM_BIND_ROWS / sizeof *WASM_BIND_ROWS) { snprintf((char *)out, bl, "%s", WASM_BIND_ROWS[i]); rc = 1; }
    native_raw_set_return(rc);
}
static void n_keybind_get(wasm_exec_env_t env, uint64_t *args) {
    (void)env; native_raw_return_type(uint32_t, args);
    native_raw_get_arg(uint32_t, rp, args); native_raw_get_arg(uint32_t, rl, args);
    native_raw_get_arg(uint32_t, bp, args); native_raw_get_arg(uint32_t, bl, args);
    char *row = wasm_str(g_wasm, rp, rl); void *out = wasm_out(bp, bl);
    int rc = -1;
    if (row && out && bl >= 2) rc = rm_host_keybind_get(row, (char *)out, (int)bl);
    free(row);
    native_raw_set_return((uint32_t)rc);
}
static void n_keybind_mod(wasm_exec_env_t env, uint64_t *args) {
    (void)env; native_raw_return_type(uint32_t, args);
    native_raw_get_arg(uint32_t, rp, args); native_raw_get_arg(uint32_t, rl, args);
    native_raw_get_arg(uint32_t, bp, args); native_raw_get_arg(uint32_t, bl, args);
    char *row = wasm_str(g_wasm, rp, rl); void *out = wasm_out(bp, bl);
    int rc = -1;
    if (row && out && bl >= 2) rc = rm_host_keybind_mod(row, (char *)out, (int)bl);
    free(row);
    native_raw_set_return((uint32_t)rc);
}
static void n_keybind_set(wasm_exec_env_t env, uint64_t *args) {
    (void)env; native_raw_return_type(uint32_t, args);
    native_raw_get_arg(uint32_t, rp, args); native_raw_get_arg(uint32_t, rl, args);
    native_raw_get_arg(uint32_t, kp, args); native_raw_get_arg(uint32_t, kl, args);
    char *row = wasm_str(g_wasm, rp, rl), *keys = (kp && kl) ? wasm_str(g_wasm, kp, kl) : NULL;
    int rc = -1;
    if (row) rc = rm_host_keybind_set(row, keys);
    free(row); free(keys);
    native_raw_set_return((uint32_t)rc);
}
static void n_net_tcp_connect(wasm_exec_env_t env, uint64_t *args) {
    (void)env; native_raw_return_type(uint32_t, args);
    native_raw_get_arg(uint32_t, hp, args); native_raw_get_arg(uint32_t, hl, args);
    native_raw_get_arg(uint32_t, port, args); native_raw_get_arg(uint32_t, to, args);
    char *host = wasm_str(g_wasm, hp, hl);
    int h = host ? rm_host_net_tcp_connect(host, (int)port, (int)to) : 0;
    free(host);
    native_raw_set_return((uint32_t)h);
}
static void n_net_tcp_listen(wasm_exec_env_t env, uint64_t *args) {
    (void)env; native_raw_return_type(uint32_t, args);
    native_raw_get_arg(uint32_t, port, args); native_raw_get_arg(uint32_t, op, args);
    int bound = 0, h = rm_host_net_tcp_listen((int)port, &bound);
    int *o = wasm_out(op, 4); if (o) *o = bound;
    native_raw_set_return((uint32_t)h);
}
static void n_net_accept(wasm_exec_env_t env, uint64_t *args) {
    (void)env; native_raw_return_type(uint32_t, args);
    native_raw_get_arg(uint32_t, h, args); native_raw_get_arg(uint32_t, to, args);
    native_raw_set_return((uint32_t)rm_host_net_accept((int)h, (int)to));
}
static void n_net_send(wasm_exec_env_t env, uint64_t *args) {
    (void)env; native_raw_return_type(uint32_t, args);
    native_raw_get_arg(uint32_t, h, args); native_raw_get_arg(uint32_t, dp, args); native_raw_get_arg(uint32_t, dl, args);
    void *d = wasm_out(dp, dl);
    int n = d ? rm_host_net_send((int)h, d, (int)dl) : -2;
    native_raw_set_return((uint32_t)n);
}
static void n_net_recv(wasm_exec_env_t env, uint64_t *args) {
    (void)env; native_raw_return_type(uint32_t, args);
    native_raw_get_arg(uint32_t, h, args); native_raw_get_arg(uint32_t, bp, args);
    native_raw_get_arg(uint32_t, bl, args); native_raw_get_arg(uint32_t, to, args);
    void *b = wasm_out(bp, bl);
    int n = b ? rm_host_net_recv((int)h, b, (int)bl, (int)to) : -2;
    native_raw_set_return((uint32_t)n);
}
static void n_net_udp_open(wasm_exec_env_t env, uint64_t *args) {
    (void)env; native_raw_return_type(uint32_t, args);
    native_raw_get_arg(uint32_t, port, args); native_raw_get_arg(uint32_t, op, args);
    int bound = 0, h = rm_host_net_udp_open((int)port, &bound);
    int *o = wasm_out(op, 4); if (o) *o = bound;
    native_raw_set_return((uint32_t)h);
}
static void n_net_sendto(wasm_exec_env_t env, uint64_t *args) {
    (void)env; native_raw_return_type(uint32_t, args);
    native_raw_get_arg(uint32_t, h, args); native_raw_get_arg(uint32_t, hp, args); native_raw_get_arg(uint32_t, hl, args);
    native_raw_get_arg(uint32_t, port, args); native_raw_get_arg(uint32_t, dp, args); native_raw_get_arg(uint32_t, dl, args);
    char *host = wasm_str(g_wasm, hp, hl); void *d = wasm_out(dp, dl);
    int n = (host && d) ? rm_host_net_sendto((int)h, host, (int)port, d, (int)dl) : -2;
    free(host);
    native_raw_set_return((uint32_t)n);
}
static void n_net_recvfrom(wasm_exec_env_t env, uint64_t *args) {
    (void)env; native_raw_return_type(uint32_t, args);
    native_raw_get_arg(uint32_t, h, args); native_raw_get_arg(uint32_t, bp, args);
    native_raw_get_arg(uint32_t, bl, args); native_raw_get_arg(uint32_t, to, args);
    native_raw_get_arg(uint32_t, hp, args); native_raw_get_arg(uint32_t, hl, args); native_raw_get_arg(uint32_t, pp, args);
    void *b = wasm_out(bp, bl); char host[64] = ""; int port = 0;
    int n = b ? rm_host_net_recvfrom((int)h, b, (int)bl, (int)to, host, (int)sizeof host, &port) : -2;
    if (n >= 0) {
        char *ho = wasm_out(hp, hl); if (ho && hl) snprintf(ho, hl, "%s", host);
        int *po = wasm_out(pp, 4); if (po) *po = port;
    }
    native_raw_set_return((uint32_t)n);
}
static void n_net_close(wasm_exec_env_t env, uint64_t *args) {
    (void)env; native_raw_return_type(uint32_t, args); native_raw_get_arg(uint32_t, h, args);
    rm_host_net_close((int)h); native_raw_set_return(0);
}
static char *wasm_tb_text(uint32_t ptr, uint32_t len) {
    if (len == 0) { char *s = malloc(1); if (s) s[0] = 0; return s; }
    return wasm_str(g_wasm, ptr, len);
}
static void n_touch_button_add(wasm_exec_env_t env, uint64_t *args) {
    (void)env; native_raw_return_type(uint32_t, args);
    native_raw_get_arg(uint32_t, lp, args); native_raw_get_arg(uint32_t, ll, args);
    native_raw_get_arg(uint32_t, bp, args); native_raw_get_arg(uint32_t, bl, args);
    native_raw_get_arg(double, x, args); native_raw_get_arg(double, y, args);
    native_raw_get_arg(double, sz, args); native_raw_get_arg(double, op, args);
    native_raw_get_arg(uint32_t, vis, args); native_raw_get_arg(uint32_t, hit, args);
    char *label = wasm_tb_text(lp, ll), *buttons = wasm_tb_text(bp, bl);
    int h = -1;
    if (label && buttons) h = rm_host_touch_button_add(g_wasm->owner, label, buttons, (float)x, (float)y, (float)sz, (float)op, vis ? 1 : 0, hit ? 1 : 0);
    free(label); free(buttons);
    native_raw_set_return(h > 0 ? (uint32_t)h : (uint32_t)-1);
}
static void n_touch_button_set(wasm_exec_env_t env, uint64_t *args) {
    (void)env; native_raw_return_type(uint32_t, args);
    native_raw_get_arg(uint32_t, handle, args);
    native_raw_get_arg(uint32_t, lp, args); native_raw_get_arg(uint32_t, ll, args);
    native_raw_get_arg(uint32_t, bp, args); native_raw_get_arg(uint32_t, bl, args);
    native_raw_get_arg(double, x, args); native_raw_get_arg(double, y, args);
    native_raw_get_arg(double, sz, args); native_raw_get_arg(double, op, args);
    native_raw_get_arg(uint32_t, vis, args); native_raw_get_arg(uint32_t, hit, args);
    char *label = wasm_tb_text(lp, ll), *buttons = wasm_tb_text(bp, bl);
    int r = -1;
    if (label && buttons)
        r = rm_host_touch_button_set(g_wasm->owner, (int)handle, 1, label, 1, buttons, 1, (float)x, 1, (float)y, 1, (float)sz, 1,
                                     (float)op, 1, vis ? 1 : 0, 1, hit ? 1 : 0);
    free(label); free(buttons);
    native_raw_set_return(r == 0 ? 0u : (uint32_t)-1);
}
static void n_touch_button_remove(wasm_exec_env_t env, uint64_t *args) {
    (void)env; native_raw_return_type(uint32_t, args);
    native_raw_get_arg(uint32_t, handle, args);
    native_raw_set_return(rm_host_touch_button_remove(g_wasm->owner, (int)handle) == 0 ? 0u : (uint32_t)-1);
}
static uint32_t tb_state_bits(const RmTouchButtonView *v) {
    uint32_t f = 0;
    if (v->down) f |= 1u;
    if (v->pressed) f |= 2u;
    if (v->released) f |= 4u;
    if (v->canceled) f |= 8u;
    if (v->visible) f |= 16u;
    if (v->hit) f |= 32u;
    if (v->inside) f |= 64u;
    return f;
}
static void n_touch_button_state(wasm_exec_env_t env, uint64_t *args) {
    (void)env; native_raw_return_type(uint32_t, args);
    native_raw_get_arg(uint32_t, handle, args);
    RmTouchButtonView v;
    if (rm_host_touch_button_state(g_wasm->owner, (int)handle, &v) != 0) { native_raw_set_return((uint32_t)-1); return; }
    native_raw_set_return(tb_state_bits(&v));
}
static void n_touch_button_state2(wasm_exec_env_t env, uint64_t *args) {
    (void)env; native_raw_return_type(uint32_t, args);
    native_raw_get_arg(uint32_t, handle, args);
    native_raw_get_arg(uint32_t, gp, args); native_raw_get_arg(uint32_t, pp, args);
    RmTouchButtonView v;
    if (rm_host_touch_button_state(g_wasm->owner, (int)handle, &v) != 0) { native_raw_set_return((uint32_t)-1); return; }
    double *g = gp ? wasm_out(gp, 6 * sizeof(double)) : NULL;
    uint32_t *pc = pp ? wasm_out(pp, sizeof(uint32_t)) : NULL;
    if ((gp && !g) || (pp && !pc)) { native_raw_set_return((uint32_t)-1); return; }
    if (g) { g[0] = v.cur_x; g[1] = v.cur_y; g[2] = v.start_x; g[3] = v.start_y; g[4] = v.dx; g[5] = v.dy; }
    if (pc) *pc = (uint32_t)v.pointers;
    native_raw_set_return(tb_state_bits(&v));
}
static void n_touch_points(wasm_exec_env_t env, uint64_t *args) {
    (void)env; native_raw_return_type(uint32_t, args);
    native_raw_get_arg(uint32_t, op, args); native_raw_get_arg(uint32_t, mx, args);
    if (mx > TOUCH_TRACK_MAX) { native_raw_set_return((uint32_t)-1); return; }
    double *o = mx ? wasm_out(op, mx * 8 * sizeof(double)) : NULL;
    if (mx && !o) { native_raw_set_return((uint32_t)-1); return; }
    RmTouchPoint pts[TOUCH_TRACK_MAX];
    int n = touch_track_points(pts, (int)mx);
    for (int i = 0; i < n; i++) {
        double *r = o + i * 8;
        r[0] = (double)pts[i].id; r[1] = (double)pts[i].source;
        r[2] = pts[i].x; r[3] = pts[i].y; r[4] = pts[i].start_x; r[5] = pts[i].start_y;
        r[6] = pts[i].dx; r[7] = pts[i].dy;
    }
    native_raw_set_return((uint32_t)n);
}
static void n_touch_events(wasm_exec_env_t env, uint64_t *args) {
    (void)env; native_raw_return_type(uint32_t, args);
    native_raw_get_arg(uint32_t, op, args); native_raw_get_arg(uint32_t, mx, args);
    if (mx > TOUCH_TRACK_EVENT_MAX) { native_raw_set_return((uint32_t)-1); return; }
    double *o = mx ? wasm_out(op, mx * 9 * sizeof(double)) : NULL;
    if (mx && !o) { native_raw_set_return((uint32_t)-1); return; }
    RmTouchEvent ev[TOUCH_TRACK_EVENT_MAX];
    int n = touch_track_events(ev, (int)mx);
    for (int i = 0; i < n; i++) {
        double *r = o + i * 9;
        r[0] = (double)ev[i].id; r[1] = (double)ev[i].source; r[2] = (double)ev[i].phase;
        r[3] = ev[i].x; r[4] = ev[i].y; r[5] = ev[i].start_x; r[6] = ev[i].start_y;
        r[7] = ev[i].dx; r[8] = ev[i].dy;
    }
    native_raw_set_return((uint32_t)n);
}
static void n_shader_override(wasm_exec_env_t env, uint64_t *args) {
    (void)env; native_raw_return_type(uint32_t, args);
    native_raw_get_arg(uint32_t, stage, args); native_raw_get_arg(uint32_t, code, args);
    native_raw_get_arg(uint32_t, sp, args); native_raw_get_arg(uint32_t, sl, args);
    if (sl < 1 || sl >= 1048576 || !wasm_runtime_validate_app_addr(g_wasm->inst, sp, sl)) { native_raw_set_return((uint32_t)-1); return; }
    const void *src = wasm_runtime_addr_app_to_native(g_wasm->inst, sp);
    int h = rm_host_shader_override(g_wasm->owner, (int)stage, (uint32_t)code, src, (int)sl);
    native_raw_set_return(h > 0 ? (uint32_t)h : (uint32_t)-1);
}
static void n_shader_patch(wasm_exec_env_t env, uint64_t *args) {
    (void)env; native_raw_return_type(uint32_t, args);
    native_raw_get_arg(uint32_t, stage, args); native_raw_get_arg(uint32_t, code, args);
    native_raw_get_arg(uint32_t, op, args); native_raw_get_arg(uint32_t, ol, args);
    native_raw_get_arg(uint32_t, np, args); native_raw_get_arg(uint32_t, nl, args);
    native_raw_get_arg(uint32_t, all, args);
    if (ol < 1 || ol > 65536 || nl > 65536) { native_raw_set_return((uint32_t)-1); return; }
    if (!wasm_runtime_validate_app_addr(g_wasm->inst, op, ol)) { native_raw_set_return((uint32_t)-1); return; }
    if (nl && !wasm_runtime_validate_app_addr(g_wasm->inst, np, nl)) { native_raw_set_return((uint32_t)-1); return; }
    const void *old_text = wasm_runtime_addr_app_to_native(g_wasm->inst, op);
    const void *new_text = nl ? wasm_runtime_addr_app_to_native(g_wasm->inst, np) : NULL;
    int h = rm_host_shader_patch(g_wasm->owner, (int)stage, (uint32_t)code, old_text, (int)ol, new_text, (int)nl, all ? 1 : 0);
    native_raw_set_return(h > 0 ? (uint32_t)h : (uint32_t)-1);
}
static void n_shader_clear(wasm_exec_env_t env, uint64_t *args) {
    (void)env; native_raw_return_type(uint32_t, args);
    native_raw_get_arg(uint32_t, h, args);
    native_raw_set_return(rm_host_shader_clear(g_wasm->owner, (int)h) == 0 ? 0u : (uint32_t)-1);
}
static void n_call_point(wasm_exec_env_t env, uint64_t *args) {
    (void)env; native_raw_return_type(uint32_t, args);
    native_raw_get_arg(uint32_t, np, args); native_raw_get_arg(uint32_t, nl, args);
    native_raw_get_arg(uint32_t, ap, args); native_raw_get_arg(uint32_t, ac, args);
    native_raw_get_arg(uint32_t, orig, args); native_raw_get_arg(uint32_t, op, args);
    if (ac > 8) { native_raw_set_return((uint32_t)-1); return; }
    uint32_t av[8] = {0};
    if (ac) {
        if (!ap || !wasm_runtime_validate_app_addr(g_wasm->inst, ap, ac * sizeof(uint32_t))) { native_raw_set_return((uint32_t)-1); return; }
        memcpy(av, wasm_runtime_addr_app_to_native(g_wasm->inst, ap), ac * sizeof(uint32_t));
    }
    char *name = wasm_str(g_wasm, np, nl);
    if (!name) { native_raw_set_return((uint32_t)-1); return; }
    uint32_t out = 0;
    int r = rm_host_call_point(g_wasm->owner, name, av, (int)ac, (int)orig, &out);
    free(name);
    if (r == 0 && op) {
        if (!wasm_runtime_validate_app_addr(g_wasm->inst, op, sizeof(uint32_t))) { native_raw_set_return((uint32_t)-1); return; }
        *(uint32_t *)wasm_runtime_addr_app_to_native(g_wasm->inst, op) = out;
    }
    native_raw_set_return(r == 0 ? 0u : (uint32_t)-1);
}
static void n_proxy_create(wasm_exec_env_t env, uint64_t *args) {
    (void)env; native_raw_return_type(uint32_t, args);
    native_raw_get_arg(uint32_t, np, args); native_raw_get_arg(uint32_t, nl, args);
    native_raw_get_arg(uint32_t, type, args); native_raw_get_arg(uint32_t, dp, args); native_raw_get_arg(uint32_t, dl, args);
    char *name = wasm_str(g_wasm, np, nl);
    RmProxyDepSpec deps[RM_PROXY_MAX_DEPS];
    char names[RM_PROXY_MAX_DEPS][RM_PROXY_NAME_MAX + 1];
    int ndeps = 0, bad = 0;
    memset(deps, 0, sizeof deps);
    if (name && dp && dl > 0) {
        const uint8_t *blob = dp ? wasm_runtime_addr_app_to_native(g_wasm->inst, dp) : NULL;
        int off = 0;
        while (off < (int)dl && ndeps < RM_PROXY_MAX_DEPS) {
            if (off + 5 > (int)dl) { bad = 1; break; }
            uint32_t t = (uint32_t)blob[off] | ((uint32_t)blob[off + 1] << 8) | ((uint32_t)blob[off + 2] << 16) | ((uint32_t)blob[off + 3] << 24);
            uint8_t ln = blob[off + 4];
            off += 5;
            if (ln > RM_PROXY_NAME_MAX || off + ln > (int)dl) { bad = 1; break; }
            memcpy(names[ndeps], blob + off, ln);
            names[ndeps][ln] = 0;
            deps[ndeps].type = t;
            deps[ndeps].name = names[ndeps];
            ndeps++;
            off += ln;
        }
        if (off != (int)dl) bad = 1;
    } else if (dl > 0) bad = 1;
    int h = (name && !bad) ? rm_host_proxy_create(g_wasm->owner, name, (uint32_t)type, deps, ndeps) : -1;
    free(name);
    native_raw_set_return(h > 0 ? (uint32_t)h : (uint32_t)-1);
}
static void n_proxy_ready(wasm_exec_env_t env, uint64_t *args) {
    (void)env; native_raw_return_type(uint32_t, args);
    native_raw_get_arg(uint32_t, h, args);
    native_raw_set_return((uint32_t)rm_host_proxy_ready(g_wasm->owner, (int)h));
}
static void n_proxy_model(wasm_exec_env_t env, uint64_t *args) {
    (void)env; native_raw_return_type(uint32_t, args);
    native_raw_get_arg(uint32_t, h, args);
    native_raw_set_return(rm_host_proxy_model(g_wasm->owner, (int)h));
}
static void n_proxy_draw(wasm_exec_env_t env, uint64_t *args) {
    (void)env; native_raw_return_type(uint32_t, args);
    native_raw_get_arg(uint32_t, h, args); native_raw_get_arg(uint32_t, ctx, args); native_raw_get_arg(uint32_t, mp, args);
    uint32_t masks[3];
    const uint32_t *m = NULL;
    if (mp) {
        if (!wasm_runtime_validate_app_addr(g_wasm->inst, mp, sizeof masks)) { native_raw_set_return((uint32_t)-1); return; }
        memcpy(masks, wasm_runtime_addr_app_to_native(g_wasm->inst, mp), sizeof masks);
        m = masks;
    }
    native_raw_set_return((uint32_t)rm_host_proxy_draw(g_wasm->owner, (int)h, (uint32_t)ctx, m));
}
static void n_proxy_destroy(wasm_exec_env_t env, uint64_t *args) {
    (void)env; native_raw_return_type(uint32_t, args);
    native_raw_get_arg(uint32_t, h, args);
    native_raw_set_return((uint32_t)rm_host_proxy_destroy(g_wasm->owner, (int)h));
}
static RmWasm *wasm_caller(wasm_exec_env_t env);
static void *wasm_buffer(RmWasm *w, uint32_t p, size_t n);

static void n_net_ldn_open_bound(wasm_exec_env_t env, uint64_t *args) {
    native_raw_return_type(int32_t, args);
    native_raw_get_arg(uint32_t, port, args); native_raw_get_arg(uint32_t, op, args);
    RmWasm *w = wasm_caller(env);
    int bound = 0;
    void *out = wasm_buffer(w, op, sizeof bound);
    int h = out ? rm_host_net_ldn_open(w->owner, (int)port, &bound) : 0;
    if (h > 0) memcpy(out, &bound, sizeof bound);
    native_raw_set_return(h > 0 ? h : -1);
}
static void n_net_ldn_open(wasm_exec_env_t env, uint64_t *args) {
    (void)env; native_raw_return_type(uint32_t, args);
    native_raw_get_arg(uint32_t, port, args);
    int bound = 0;
    int h = rm_host_net_ldn_open(g_wasm->owner, (int)port, &bound);
    native_raw_set_return(h > 0 ? (uint32_t)h : (uint32_t)-1);
}
static void n_net_ldn_send(wasm_exec_env_t env, uint64_t *args) {
    (void)env; native_raw_return_type(uint32_t, args);
    native_raw_get_arg(uint32_t, h, args); native_raw_get_arg(uint32_t, dp, args); native_raw_get_arg(uint32_t, dl, args);
    void *d = wasm_out(dp, dl);
    int n = d ? rm_host_net_ldn_send(g_wasm->owner, (int)h, d, (int)dl) : -1;
    native_raw_set_return((uint32_t)n);
}
static void n_net_ldn_sendto(wasm_exec_env_t env, uint64_t *args) {
    (void)env; native_raw_return_type(uint32_t, args);
    native_raw_get_arg(uint32_t, h, args); native_raw_get_arg(uint32_t, hp, args); native_raw_get_arg(uint32_t, hl, args);
    native_raw_get_arg(uint32_t, port, args); native_raw_get_arg(uint32_t, dp, args); native_raw_get_arg(uint32_t, dl, args);
    char *ip = wasm_str(g_wasm, hp, hl); void *d = wasm_out(dp, dl);
    int n = (ip && d) ? rm_host_net_ldn_sendto(g_wasm->owner, (int)h, ip, (int)port, d, (int)dl) : -1;
    free(ip);
    native_raw_set_return((uint32_t)n);
}
static void n_net_ldn_recv(wasm_exec_env_t env, uint64_t *args) {
    (void)env; native_raw_return_type(uint32_t, args);
    native_raw_get_arg(uint32_t, h, args); native_raw_get_arg(uint32_t, bp, args); native_raw_get_arg(uint32_t, bl, args);
    void *b = wasm_out(bp, bl);
    int n = b ? rm_host_net_ldn_recv(g_wasm->owner, (int)h, b, (int)bl, NULL, 0, NULL) : -2;
    native_raw_set_return((uint32_t)n);
}
static int ldn_overlap(uint32_t a, uint32_t an, uint32_t b, uint32_t bn) {
    return (uint64_t)a + an > b && (uint64_t)b + bn > a;
}
static void n_net_ldn_recvfrom(wasm_exec_env_t env, uint64_t *args) {
    native_raw_return_type(int32_t, args);
    native_raw_get_arg(uint32_t, h, args); native_raw_get_arg(uint32_t, bp, args); native_raw_get_arg(uint32_t, bl, args);
    native_raw_get_arg(uint32_t, ip, args); native_raw_get_arg(uint32_t, il, args); native_raw_get_arg(uint32_t, pp, args);
    native_raw_set_return(-2);
    // Validate every output before dequeuing. Leave the endpoint untouched on error or an empty queue.
    RmWasm *w = wasm_caller(env);
    int port = 0;
    void *buf = wasm_buffer(w, bp, bl);
    char *addr = wasm_buffer(w, ip, il);
    void *out = wasm_buffer(w, pp, sizeof port);
    if (!buf || !addr || !out || il < 16 || bl > 65535 ||
        ldn_overlap(bp, bl, ip, il) || ldn_overlap(bp, bl, pp, sizeof port) ||
        ldn_overlap(ip, il, pp, sizeof port)) return;
    int n = rm_host_net_ldn_recv(w->owner, (int)h, buf, (int)bl, addr, 16, &port);
    if (n >= 0) memcpy(out, &port, sizeof port);
    native_raw_set_return(n);
}
static void n_net_ldn_close(wasm_exec_env_t env, uint64_t *args) {
    (void)env; native_raw_return_type(uint32_t, args);
    native_raw_get_arg(uint32_t, h, args);
    native_raw_set_return(rm_host_net_ldn_close(g_wasm->owner, (int)h) == 0 ? 0u : (uint32_t)-1);
}
static void n_net_resolve(wasm_exec_env_t env, uint64_t *args) {
    (void)env; native_raw_return_type(uint32_t, args);
    native_raw_get_arg(uint32_t, hp, args); native_raw_get_arg(uint32_t, hl, args);
    native_raw_get_arg(uint32_t, op, args); native_raw_get_arg(uint32_t, ol, args);
    char *host = wasm_str(g_wasm, hp, hl); char ip[64] = ""; void *o = wasm_out(op, ol);
    int rc = -1;
    if (host && o && ol >= 8 && rm_host_net_resolve(host, ip, (int)sizeof ip) == 0) { snprintf((char *)o, ol, "%s", ip); rc = 0; }
    free(host);
    native_raw_set_return((uint32_t)rc);
}
static void n_ui_panel_ex(wasm_exec_env_t env, uint64_t *args) {
    (void)env; native_raw_return_type(uint32_t, args);
    native_raw_get_arg(uint32_t, tp, args); native_raw_get_arg(uint32_t, tl, args);
    native_raw_get_arg(uint32_t, fp, args); native_raw_get_arg(uint32_t, fl, args);
    native_raw_get_arg(uint32_t, input, args); native_raw_get_arg(uint32_t, has_pos, args);
    native_raw_get_arg(double, x, args); native_raw_get_arg(double, y, args);
    native_raw_get_arg(uint32_t, has_size, args); native_raw_get_arg(double, w, args); native_raw_get_arg(double, h, args);
    char *title = wasm_str(g_wasm, tp, tl), *fn = wasm_str(g_wasm, fp, fl);
    uint32_t rc = (uint32_t)-1;
    if (title && fn) {
        void *wfn = rm_wasm_lookup(g_wasm->owner, fn);
        int hh = 0;
        if (wfn && rm_host_ui_panel_add_ex(g_wasm->owner, title, 0, 0, NULL, NULL, 1, wfn, (int)input, (int)has_pos,
                                           (float)x, (float)y, (int)has_size, (float)w, (float)h, &hh) == 0) rc = (uint32_t)hh;
    }
    free(title); free(fn);
    native_raw_set_return(rc);
}
static void n_ui_page(wasm_exec_env_t env, uint64_t *args) {
    (void)env; native_raw_return_type(uint32_t, args);
    native_raw_get_arg(uint32_t, tp, args); native_raw_get_arg(uint32_t, tl, args);
    native_raw_get_arg(uint32_t, fp, args); native_raw_get_arg(uint32_t, fl, args);
    char *title = wasm_str(g_wasm, tp, tl), *fn = wasm_str(g_wasm, fp, fl);
    uint32_t rc = (uint32_t)-1;
    if (title && fn) {
        void *wfn = rm_wasm_lookup(g_wasm->owner, fn);
        int h = 0;
        if (wfn && rm_host_ui_page_add(g_wasm->owner, title, 0, 0, NULL, NULL, 1, wfn, &h) == 0) rc = (uint32_t)h;
    }
    free(title); free(fn);
    native_raw_set_return(rc);
}
static void n_save_tx_begin(wasm_exec_env_t env, uint64_t *args) {
    (void)env; native_raw_return_type(uint32_t, args);
    native_raw_set_return(rm_host_save_tx_begin() == 0 ? 1u : 0u);
}
static void n_save_tx_write(wasm_exec_env_t env, uint64_t *args) {
    (void)env; native_raw_return_type(uint32_t, args);
    native_raw_get_arg(uint32_t, pp, args); native_raw_get_arg(uint32_t, pl, args);
    native_raw_get_arg(uint32_t, dp, args); native_raw_get_arg(uint32_t, dl, args);
    char *rel = wasm_str(g_wasm, pp, pl); void *d = wasm_out(dp, dl);
    uint32_t rc = (rel && d && rm_host_save_tx_write(rel, d, (int)dl) == 0) ? 1u : 0u;
    free(rel); native_raw_set_return(rc);
}
static void n_save_tx_delete(wasm_exec_env_t env, uint64_t *args) {
    (void)env; native_raw_return_type(uint32_t, args);
    native_raw_get_arg(uint32_t, pp, args); native_raw_get_arg(uint32_t, pl, args);
    char *rel = wasm_str(g_wasm, pp, pl);
    uint32_t rc = (rel && rm_host_save_tx_delete(rel) == 0) ? 1u : 0u;
    free(rel); native_raw_set_return(rc);
}
static void n_save_tx_commit(wasm_exec_env_t env, uint64_t *args) {
    (void)env; native_raw_return_type(uint32_t, args);
    native_raw_set_return(rm_host_save_tx_commit() == 0 ? 1u : 0u);
}
static void n_save_tx_discard(wasm_exec_env_t env, uint64_t *args) {
    (void)env; native_raw_return_type(uint32_t, args);
    native_raw_set_return(rm_host_save_tx_discard() == 0 ? 1u : 0u);
}
static void n_save_tx_status(wasm_exec_env_t env, uint64_t *args) {
    (void)env; native_raw_return_type(uint32_t, args);
    native_raw_set_return((uint32_t)rm_host_save_tx_status());
}
static void n_save_tx_recover(wasm_exec_env_t env, uint64_t *args) {
    (void)env; native_raw_return_type(uint32_t, args);
    native_raw_set_return(rm_host_save_tx_recover() == 0 ? 1u : 0u);
}
static void n_ui_panel(wasm_exec_env_t env, uint64_t *args) {
    (void)env; native_raw_return_type(uint32_t, args);
    native_raw_get_arg(uint32_t, tp, args); native_raw_get_arg(uint32_t, tl, args);
    native_raw_get_arg(uint32_t, fp, args); native_raw_get_arg(uint32_t, fl, args);
    char *title = wasm_str(g_wasm, tp, tl), *fn = wasm_str(g_wasm, fp, fl);
    uint32_t rc = (uint32_t)-1;
    if (title && fn) {
        void *wfn = rm_wasm_lookup(g_wasm->owner, fn);
        int h = 0;
        if (wfn && rm_host_ui_panel_add(g_wasm->owner, title, 0, 0, NULL, NULL, 1, wfn, &h) == 0) rc = (uint32_t)h;
    }
    free(title); free(fn);
    native_raw_set_return(rc);
}
static void n_ui_panel_remove(wasm_exec_env_t env, uint64_t *args) {
    (void)env; native_raw_return_type(uint32_t, args);
    native_raw_get_arg(uint32_t, h, args);
    native_raw_set_return(rm_host_ui_panel_remove(g_wasm->owner, (int)h) == 0 ? 0 : (uint32_t)-1);
}
static void n_ui_text(wasm_exec_env_t env, uint64_t *args) {
    (void)env; native_raw_return_type(uint32_t, args);
    native_raw_get_arg(uint32_t, tp, args); native_raw_get_arg(uint32_t, tl, args);
    char *s = wasm_str(g_wasm, tp, tl);
    if (s) rm_host_ui_text(s);
    free(s);
    native_raw_set_return(0);
}
static void n_ui_table(wasm_exec_env_t env, uint64_t *args) {
    (void)env; native_raw_return_type(uint32_t, args);
    native_raw_get_arg(uint32_t, lp, args); native_raw_get_arg(uint32_t, ll, args);
    native_raw_get_arg(uint32_t, dp, args); native_raw_get_arg(uint32_t, dl, args);
    char *label = wasm_str(g_wasm, lp, ll), *data = wasm_str(g_wasm, dp, dl);
    int rc = (label && data) ? rm_host_ui_table(label, data) : -1;
    free(label); free(data);
    native_raw_set_return((uint32_t)rc);
}
static void n_ui_tree(wasm_exec_env_t env, uint64_t *args) {
    (void)env; native_raw_return_type(uint32_t, args);
    native_raw_get_arg(uint32_t, lp, args); native_raw_get_arg(uint32_t, ll, args);
    char *label = wasm_str(g_wasm, lp, ll);
    uint32_t rc = label ? (uint32_t)rm_host_ui_tree(label) : 0;
    free(label);
    native_raw_set_return(rc);
}
static void n_ui_tree_end(wasm_exec_env_t env, uint64_t *args) {
    (void)env; (void)args;
    rm_host_ui_tree_end();
}
static void n_ui_input(wasm_exec_env_t env, uint64_t *args) {
    (void)env; native_raw_return_type(uint32_t, args);
    native_raw_get_arg(uint32_t, lp, args); native_raw_get_arg(uint32_t, ll, args);
    native_raw_get_arg(uint32_t, bp, args); native_raw_get_arg(uint32_t, bl, args);
    char *label = wasm_str(g_wasm, lp, ll);
    uint32_t rc = 0;
    if (label && g_wasm->inst && bl >= 2 && bl <= 256 && wasm_runtime_validate_app_addr(g_wasm->inst, bp, bl)) {
        char *buf = (char *)wasm_runtime_addr_app_to_native(g_wasm->inst, bp);
        rc = rm_host_ui_input(label, buf, (int)bl) ? 1 : 0;
    }
    free(label);
    native_raw_set_return(rc);
}
static void n_ui_select(wasm_exec_env_t env, uint64_t *args) {
    (void)env; native_raw_return_type(uint32_t, args);
    native_raw_get_arg(uint32_t, lp, args); native_raw_get_arg(uint32_t, ll, args);
    native_raw_get_arg(uint32_t, op, args); native_raw_get_arg(uint32_t, ol, args);
    native_raw_get_arg(uint32_t, idx, args);
    char *label = wasm_str(g_wasm, lp, ll), *opts = wasm_str(g_wasm, op, ol);
    uint32_t rc = (uint32_t)idx;
    if (label && opts) rc = (uint32_t)rm_host_ui_select(label, opts, (int)idx);
    free(label); free(opts);
    native_raw_set_return(rc);
}
static void n_ui_checkbox(wasm_exec_env_t env, uint64_t *args) {
    (void)env; native_raw_return_type(uint32_t, args);
    native_raw_get_arg(uint32_t, tp, args); native_raw_get_arg(uint32_t, tl, args);
    native_raw_get_arg(uint32_t, val, args);
    char *s = wasm_str(g_wasm, tp, tl);
    uint32_t rc = val ? 1 : 0;
    if (s) rc = rm_host_ui_checkbox(s, (int)val) ? 1 : 0;
    free(s);
    native_raw_set_return(rc);
}
static void n_ui_slider(wasm_exec_env_t env, uint64_t *args) {
    (void)env; native_raw_return_type(double, args);
    native_raw_get_arg(uint32_t, tp, args); native_raw_get_arg(uint32_t, tl, args);
    native_raw_get_arg(double, val, args); native_raw_get_arg(double, mn, args);
    native_raw_get_arg(double, mx, args); native_raw_get_arg(double, st, args);
    char *s = wasm_str(g_wasm, tp, tl);
    double rc = val;
    if (s) rc = rm_host_ui_slider(s, val, mn, mx, st);
    free(s);
    native_raw_set_return(rc);
}
static void n_ui_button(wasm_exec_env_t env, uint64_t *args) {
    (void)env; native_raw_return_type(uint32_t, args);
    native_raw_get_arg(uint32_t, tp, args); native_raw_get_arg(uint32_t, tl, args);
    char *s = wasm_str(g_wasm, tp, tl);
    uint32_t rc = 0;
    if (s) rc = rm_host_ui_button(s) ? 1 : 0;
    free(s);
    native_raw_set_return(rc);
}
static void raw_insn_add(wasm_exec_env_t env, uint64_t *args) {
    (void)env; native_raw_return_type(uint32_t, args);
    native_raw_get_arg(uint32_t, addr, args); native_raw_get_arg(uint32_t, phase, args);
    native_raw_get_arg(uint32_t, prio, args);
    native_raw_get_arg(uint32_t, fp, args); native_raw_get_arg(uint32_t, fl, args);
    char *fn = wasm_str(g_wasm, fp, fl);
    uint32_t rc = (uint32_t)-1;
    if (fn) {
        void *wfn = rm_wasm_lookup(g_wasm->owner, fn);
        int h = 0;
        if (wfn && rm_host_insn_add(g_wasm->owner, addr, (int)phase, (int)prio, 0, 0, NULL, NULL, 1, wfn, &h) == 0) rc = (uint32_t)h;
    }
    free(fn);
    native_raw_set_return(rc);
}
static void n_insn_skip(wasm_exec_env_t env, uint64_t *args) {
    (void)env; native_raw_return_type(uint32_t, args);
    native_raw_get_arg(uint32_t, call, args); native_raw_get_arg(uint32_t, npc, args);
    native_raw_set_return(rm_host_insn_skip(g_wasm->owner, (long long)call, npc) == 0 ? 0 : (uint32_t)-1);
}
static void n_insn_remove(wasm_exec_env_t env, uint64_t *args) {
    (void)env; native_raw_return_type(uint32_t, args);
    native_raw_get_arg(uint32_t, h, args);
    native_raw_set_return(rm_host_insn_remove(g_wasm->owner, (int)h) == 0 ? 0 : (uint32_t)-1);
}
static void n_setting_locale(wasm_exec_env_t env, uint64_t *args) {
    (void)env; native_raw_return_type(uint32_t, args);
    native_raw_get_arg(uint32_t, ip, args); native_raw_get_arg(uint32_t, il, args);
    native_raw_get_arg(uint32_t, kp, args); native_raw_get_arg(uint32_t, kl, args);
    native_raw_get_arg(uint32_t, hp, args); native_raw_get_arg(uint32_t, hl, args);
    char *id = wasm_str(g_wasm, ip, il), *lk = wasm_str(g_wasm, kp, kl), *hk = wasm_str(g_wasm, hp, hl);
    uint32_t rc = (uint32_t)-1;
    if (id) {
        if (rm_host_setting_locale(g_wasm->owner, id, lk ? lk : "", hk ? hk : "") == 0) rc = 0;
    }
    free(id); free(lk); free(hk);
    native_raw_set_return(rc);
}
static void n_guest_call(wasm_exec_env_t env, uint64_t *args) {
    (void)env; native_raw_return_type(uint32_t, args);
    native_raw_get_arg(uint32_t, addr, args);
    native_raw_get_arg(uint32_t, a0, args); native_raw_get_arg(uint32_t, a1, args);
    native_raw_get_arg(uint32_t, a2, args); native_raw_get_arg(uint32_t, a3, args);
    uint32_t in[4] = {a0, a1, a2, a3}, out = 0;
    native_raw_set_return(rm_host_guest_call(g_wasm->owner, addr, in, 4, &out) == 0 ? out : (uint32_t)-1);
}
// P5: structured hit settlement context (same field order/size as RmHitInfo: 31 x 32-bit = 124 bytes).
static void n_hit_context(wasm_exec_env_t env, uint64_t *args) {
    (void)env; native_raw_return_type(uint32_t, args);
    native_raw_get_arg(uint32_t, call_id, args);
    native_raw_get_arg(uint32_t, outp, args);
    RmHitInfo h;
    if (rm_host_hit_context(g_wasm->owner, (long long)call_id, &h, NULL) != 0) { native_raw_set_return((uint32_t)-1); return; }
    uint32_t *o = wasm_out(outp, (uint32_t)sizeof h);
    if (!o) { native_raw_set_return((uint32_t)-1); return; }
    o[0] = h.attacker; o[1] = h.attacker_is_player; o[2] = h.is_local; o[3] = h.target;
    o[4] = h.target_id; o[5] = h.part; o[6] = h.damage; o[7] = h.kind;
    o[8] = h.hp_before; o[9] = h.hp_after; o[10] = h.hp_loss; o[11] = h.hp_known;
    o[12] = h.attack; o[13] = h.attack_number; o[14] = h.attack_kind; o[15] = h.attack_type; o[16] = h.attack_shooter;
    o[17] = h.settle_id; o[18] = h.attack_instance_id; o[19] = h.hit_index; o[20] = h.contact_tick; o[21] = h.settle_tick;
    o[22] = (uint32_t)h.attacker_slot; o[23] = (uint32_t)h.motion_value; o[24] = (uint32_t)h.attribution;
    o[25] = h.hp_confirmed; o[26] = h.settled; o[27] = h.positive; o[28] = h.aggregate;
    o[29] = h.pending_count; o[30] = h.pending;
    native_raw_set_return(1u);
}

static void n_guest_call_fp(wasm_exec_env_t env, uint64_t *args) {
    (void)env; native_raw_return_type(uint32_t, args);
    native_raw_get_arg(uint32_t, addr, args);
    native_raw_get_arg(uint32_t, ip, args); native_raw_get_arg(uint32_t, ni, args);
    native_raw_get_arg(uint32_t, fp, args); native_raw_get_arg(uint32_t, nf, args);
    native_raw_get_arg(uint32_t, dp, args); native_raw_get_arg(uint32_t, nd, args);
    native_raw_get_arg(uint32_t, rp, args); native_raw_get_arg(uint32_t, fop, args); native_raw_get_arg(uint32_t, dop, args);
    if (ni > 8 || nf > 16 || nd > 8 || (nf && nd)) { native_raw_set_return((uint32_t)-1); return; }
    uint32_t ints[8]; float fl[16]; double db[8];
    uint32_t *gi = ni ? (uint32_t *)wasm_out(ip, ni * 4) : NULL;
    float *gf = nf ? (float *)wasm_out(fp, nf * 4) : NULL;
    double *gd = nd ? (double *)wasm_out(dp, nd * 8) : NULL;
    if ((ni && !gi) || (nf && !gf) || (nd && !gd)) { native_raw_set_return((uint32_t)-1); return; }
    for (uint32_t i = 0; i < ni; i++) ints[i] = gi[i];
    for (uint32_t i = 0; i < nf; i++) fl[i] = gf[i];
    for (uint32_t i = 0; i < nd; i++) db[i] = gd[i];
    uint32_t r0 = 0; float f0 = 0; double d0 = 0;
    int rc = rm_host_guest_call_fp(g_wasm->owner, addr, ints, (int)ni, fl, (int)nf, db, (int)nd, &r0, &f0, &d0);
    uint32_t *or0 = wasm_out(rp, 4); float *of0 = wasm_out(fop, 4); double *od0 = wasm_out(dop, 8);
    if (rc == 0) { if (or0) *or0 = r0; if (of0) *of0 = f0; if (od0) *od0 = d0; }
    native_raw_set_return(rc == 0 ? 1u : (uint32_t)-1);
}
static void n_guest_call8(wasm_exec_env_t env, uint64_t *args) {
    (void)env; native_raw_return_type(uint32_t, args);
    native_raw_get_arg(uint32_t, addr, args);
    uint32_t in[8];
    native_raw_get_arg(uint32_t, a0, args); native_raw_get_arg(uint32_t, a1, args);
    native_raw_get_arg(uint32_t, a2, args); native_raw_get_arg(uint32_t, a3, args);
    native_raw_get_arg(uint32_t, a4, args); native_raw_get_arg(uint32_t, a5, args);
    native_raw_get_arg(uint32_t, a6, args); native_raw_get_arg(uint32_t, a7, args);
    in[0] = a0; in[1] = a1; in[2] = a2; in[3] = a3; in[4] = a4; in[5] = a5; in[6] = a6; in[7] = a7;
    uint32_t out = 0;
    native_raw_set_return(rm_host_guest_call(g_wasm->owner, addr, in, 8, &out) == 0 ? out : (uint32_t)-1);
}
// Raw full-frame guest call (rm_guest_call_raw / rm_call_point_raw). Output buffer: 70 words = r0-r3 (0..3),
// r12 (4), fpscr (5), VFP words s0-s63 (6..69). Inputs: r 4 words, stack stack_words words, v 64 words; pointer
// arguments are WASM linear-memory addresses and are bounds-checked before use; NULL r/v mean all zeros.
#define RM_WASM_RAW_OUT_WORDS (6u + RM_GUEST_RAW_VFP_WORDS)
static void *wasm_buffer(RmWasm *w, uint32_t p, size_t n);
static int wasm_raw_call(RmWasm *w, uint32_t addr, uint32_t rp, uint32_t sp, uint32_t sw, uint32_t vp,
                         uint32_t flags, uint32_t op) {
    if (!w || !w->inst || !w->owner || !op || sw > RM_GUEST_RAW_MAX_STACK_WORDS) return -1;
    if (sw && !sp) return -1;
    RmGuestCallRawV1 in;
    RmGuestResultRawV1 out;
    memset(&in, 0, sizeof in);
    memset(&out, 0, sizeof out);
    in.size = (uint32_t)sizeof in;
    in.version = RM_GUEST_RAW_VERSION;
    in.flags = flags;
    in.addr = addr;
    in.stack_words = sw;
    // wasm_buffer() rejects bad optional buffers without setting a pending WAMR exception (unlike
    // validate_app_addr, which would poison the calling instance after we return -1).
    if (rp) {
        const uint32_t *r = wasm_buffer(w, rp, sizeof in.r);
        if (!r) return -1;
        memcpy(in.r, r, sizeof in.r);
    }
    if (sw) {
        const uint32_t *s = wasm_buffer(w, sp, (size_t)sw * 4u);
        if (!s) return -1;
        in.stack = s;
    }
    if (vp) {
        const uint32_t *v = wasm_buffer(w, vp, sizeof in.v);
        if (!v) return -1;
        memcpy(in.v, v, sizeof in.v);
    }
    uint32_t *o = wasm_buffer(w, op, RM_WASM_RAW_OUT_WORDS * sizeof(uint32_t));
    if (!o) return -1;
    out.size = (uint32_t)sizeof out;
    out.version = RM_GUEST_RAW_VERSION;
    if (rm_host_guest_call_raw(w->owner, &in, &out) != 0) return -1;
    for (int i = 0; i < 4; i++) o[i] = out.r[i];
    o[4] = out.r12;
    o[5] = out.fpscr;
    memcpy(o + 6, out.v, sizeof out.v);
    return 0;
}
static void n_guest_call_raw(wasm_exec_env_t env, uint64_t *args) {
    (void)env; native_raw_return_type(uint32_t, args);
    native_raw_get_arg(uint32_t, addr, args);
    native_raw_get_arg(uint32_t, rp, args);
    native_raw_get_arg(uint32_t, sp, args);
    native_raw_get_arg(uint32_t, sw, args);
    native_raw_get_arg(uint32_t, vp, args);
    native_raw_get_arg(uint32_t, flags, args);
    native_raw_get_arg(uint32_t, op, args);
    native_raw_set_return(wasm_raw_call(g_wasm, addr, rp, sp, sw, vp, flags, op) == 0 ? 0u : (uint32_t)-1);
}
static void n_call_point_raw(wasm_exec_env_t env, uint64_t *args) {
    (void)env; native_raw_return_type(uint32_t, args);
    native_raw_get_arg(uint32_t, np, args);
    native_raw_get_arg(uint32_t, nl, args);
    native_raw_get_arg(uint32_t, rp, args);
    native_raw_get_arg(uint32_t, sp, args);
    native_raw_get_arg(uint32_t, sw, args);
    native_raw_get_arg(uint32_t, vp, args);
    native_raw_get_arg(uint32_t, flags, args);
    native_raw_get_arg(uint32_t, op, args);
    char *name = wasm_str(g_wasm, np, nl);
    uint32_t addr = name ? rm_host_point_addr(name) : 0;
    free(name);
    native_raw_set_return(addr && wasm_raw_call(g_wasm, addr, rp, sp, sw, vp, flags, op) == 0 ? 0u : (uint32_t)-1);
}
static void n_call_result_r(wasm_exec_env_t env, uint64_t *args) {
    (void)env; native_raw_return_type(uint32_t, args);
    native_raw_get_arg(uint32_t, id, args); native_raw_get_arg(uint32_t, idx, args);
    uint32_t v = 0;
    native_raw_set_return(rm_host_wasm_call_result_at(g_wasm->owner, id, (int)idx, &v) == 0 ? v : (uint32_t)-1);
}
static void n_call_set_result_r(wasm_exec_env_t env, uint64_t *args) {
    (void)env; native_raw_return_type(uint32_t, args);
    native_raw_get_arg(uint32_t, id, args); native_raw_get_arg(uint32_t, idx, args); native_raw_get_arg(uint32_t, val, args);
    native_raw_set_return(rm_host_wasm_call_set_result_at(g_wasm->owner, id, (int)idx, val) == 0 ? 0u : (uint32_t)-1);
}
static void n_call_arg_vfp(wasm_exec_env_t env, uint64_t *args) {
    (void)env; native_raw_return_type(uint32_t, args);
    native_raw_get_arg(uint32_t, id, args); native_raw_get_arg(uint32_t, idx, args);
    uint32_t v = 0;
    native_raw_set_return(rm_host_wasm_call_arg_vfp(g_wasm->owner, id, (int)idx, &v) == 0 ? v : (uint32_t)-1);
}
static void n_call_set_arg_vfp(wasm_exec_env_t env, uint64_t *args) {
    (void)env; native_raw_return_type(uint32_t, args);
    native_raw_get_arg(uint32_t, id, args); native_raw_get_arg(uint32_t, idx, args); native_raw_get_arg(uint32_t, val, args);
    native_raw_set_return(rm_host_wasm_call_set_arg_vfp(g_wasm->owner, id, (int)idx, val) == 0 ? 0u : (uint32_t)-1);
}
static void n_call_result_vfp(wasm_exec_env_t env, uint64_t *args) {
    (void)env; native_raw_return_type(uint32_t, args);
    native_raw_get_arg(uint32_t, id, args); native_raw_get_arg(uint32_t, idx, args);
    uint32_t v = 0;
    native_raw_set_return(rm_host_wasm_call_result_vfp(g_wasm->owner, id, (int)idx, &v) == 0 ? v : (uint32_t)-1);
}
static void n_call_set_result_vfp(wasm_exec_env_t env, uint64_t *args) {
    (void)env; native_raw_return_type(uint32_t, args);
    native_raw_get_arg(uint32_t, id, args); native_raw_get_arg(uint32_t, idx, args); native_raw_get_arg(uint32_t, val, args);
    native_raw_set_return(rm_host_wasm_call_set_result_vfp(g_wasm->owner, id, (int)idx, val) == 0 ? 0u : (uint32_t)-1);
}
static void n_guest_alloc(wasm_exec_env_t env, uint64_t *args) {
    (void)env; native_raw_return_type(uint32_t, args);
    native_raw_get_arg(uint32_t, size, args);
    uint32_t a = rm_host_guest_alloc(g_wasm->owner, size);
    native_raw_set_return(a);
}
static void n_guest_free(wasm_exec_env_t env, uint64_t *args) {
    (void)env; native_raw_return_type(uint32_t, args);
    native_raw_get_arg(uint32_t, addr, args);
    native_raw_set_return(rm_host_guest_free(g_wasm->owner, addr) == 0 ? 1u : 0u);
}
static void n_guest_exec(wasm_exec_env_t env, uint64_t *args) {
    (void)env; native_raw_return_type(uint32_t, args);
    native_raw_get_arg(uint32_t, addr, args);
    uint32_t in[8];
    native_raw_get_arg(uint32_t, a0, args); native_raw_get_arg(uint32_t, a1, args);
    native_raw_get_arg(uint32_t, a2, args); native_raw_get_arg(uint32_t, a3, args);
    native_raw_get_arg(uint32_t, a4, args); native_raw_get_arg(uint32_t, a5, args);
    native_raw_get_arg(uint32_t, a6, args); native_raw_get_arg(uint32_t, a7, args);
    in[0] = a0; in[1] = a1; in[2] = a2; in[3] = a3; in[4] = a4; in[5] = a5; in[6] = a6; in[7] = a7;
    uint32_t out = 0;
    native_raw_set_return(rm_host_guest_exec(g_wasm->owner, addr, in, 8, &out) == 0 ? out : (uint32_t)-1);
}
static void n_list_count(wasm_exec_env_t env, uint64_t *args, int which) {
    (void)env; native_raw_return_type(uint32_t, args);
    native_raw_get_arg(uint32_t, dp, args); native_raw_get_arg(uint32_t, dl, args);
    char *dir = wasm_str(g_wasm, dp, dl);
    int n = 0;
    if (dir) {
        if (which == 0) n = rm_host_romfs_list_count(dir);
        else if (which == 1) n = rm_host_asset_list_count(g_wasm->owner, dir);
        else n = rm_host_data_list_count(g_wasm->owner, dir);
    }
    free(dir);
    native_raw_set_return((uint32_t)n);
}
static void n_romfs_list_count(wasm_exec_env_t env, uint64_t *args) { n_list_count(env, args, 0); }
static void n_asset_list_count(wasm_exec_env_t env, uint64_t *args) { n_list_count(env, args, 1); }
static void n_data_list_count(wasm_exec_env_t env, uint64_t *args) { n_list_count(env, args, 2); }
static void n_list_at(wasm_exec_env_t env, uint64_t *args, int which) {
    (void)env; native_raw_return_type(uint32_t, args);
    native_raw_get_arg(uint32_t, dp, args); native_raw_get_arg(uint32_t, dl, args);
    native_raw_get_arg(uint32_t, idx, args); native_raw_get_arg(uint32_t, bp, args); native_raw_get_arg(uint32_t, bl, args);
    char *dir = wasm_str(g_wasm, dp, dl); void *out = wasm_out(bp, bl);
    int rc = 0;
    if (dir && out && bl >= 2) {
        if (which == 0) rc = rm_host_romfs_list_at(dir, (int)idx, (char *)out, (int)bl);
        else if (which == 1) rc = rm_host_asset_list_at(g_wasm->owner, dir, (int)idx, (char *)out, (int)bl);
        else rc = rm_host_data_list_at(g_wasm->owner, dir, (int)idx, (char *)out, (int)bl);
    }
    free(dir);
    native_raw_set_return((uint32_t)rc);
}
static void n_romfs_list_at(wasm_exec_env_t env, uint64_t *args) { n_list_at(env, args, 0); }
static void n_asset_list_at(wasm_exec_env_t env, uint64_t *args) { n_list_at(env, args, 1); }
static void n_data_list_at(wasm_exec_env_t env, uint64_t *args) { n_list_at(env, args, 2); }
static void n_save_exists(wasm_exec_env_t env, uint64_t *args) {
    (void)env; native_raw_return_type(uint32_t, args);
    native_raw_get_arg(uint32_t, pp, args); native_raw_get_arg(uint32_t, pl, args);
    char *rel = wasm_str(g_wasm, pp, pl);
    uint32_t rc = rel ? (uint32_t)rm_host_save_exists(rel) : 0;
    free(rel); native_raw_set_return(rc);
}
static void n_save_read(wasm_exec_env_t env, uint64_t *args) {
    (void)env; native_raw_return_type(uint32_t, args);
    native_raw_get_arg(uint32_t, pp, args); native_raw_get_arg(uint32_t, pl, args);
    native_raw_get_arg(uint32_t, bp, args); native_raw_get_arg(uint32_t, bl, args);
    char *rel = wasm_str(g_wasm, pp, pl); void *b = wasm_out(bp, bl);
    uint32_t rc = (uint32_t)-1;
    if (rel && b) {
        void *buf = NULL; int len = 0;
        if (rm_host_save_read(rel, &buf, &len, (int)bl) == 0) { uint32_t n = (uint32_t)len < bl ? (uint32_t)len : bl; memcpy(b, buf, n); rm_host_asset_free(buf); rc = n; }
    }
    free(rel); native_raw_set_return(rc);
}
static void n_save_write(wasm_exec_env_t env, uint64_t *args) {
    (void)env; native_raw_return_type(uint32_t, args);
    native_raw_get_arg(uint32_t, pp, args); native_raw_get_arg(uint32_t, pl, args);
    native_raw_get_arg(uint32_t, dp, args); native_raw_get_arg(uint32_t, dl, args);
    char *rel = wasm_str(g_wasm, pp, pl); void *d = wasm_out(dp, dl);
    uint32_t rc = (rel && d && rm_host_save_write(rel, d, (int)dl) == 0) ? 1u : 0u;
    free(rel); native_raw_set_return(rc);
}
static void n_save_delete(wasm_exec_env_t env, uint64_t *args) {
    (void)env; native_raw_return_type(uint32_t, args);
    native_raw_get_arg(uint32_t, pp, args); native_raw_get_arg(uint32_t, pl, args);
    char *rel = wasm_str(g_wasm, pp, pl);
    uint32_t rc = (rel && rm_host_save_delete(rel) == 0) ? 1u : 0u;
    free(rel); native_raw_set_return(rc);
}
static void n_data_exists(wasm_exec_env_t env, uint64_t *args) {
    (void)env; native_raw_return_type(uint32_t, args);
    native_raw_get_arg(uint32_t, pp, args); native_raw_get_arg(uint32_t, pl, args);
    char *rel = wasm_str(g_wasm, pp, pl);
    uint32_t rc = rel ? (uint32_t)rm_host_data_exists(g_wasm->owner, rel) : 0;
    free(rel); native_raw_set_return(rc);
}
static void n_data_read(wasm_exec_env_t env, uint64_t *args) {
    (void)env; native_raw_return_type(uint32_t, args);
    native_raw_get_arg(uint32_t, pp, args); native_raw_get_arg(uint32_t, pl, args);
    native_raw_get_arg(uint32_t, bp, args); native_raw_get_arg(uint32_t, bl, args);
    char *rel = wasm_str(g_wasm, pp, pl); void *b = wasm_out(bp, bl);
    uint32_t rc = (uint32_t)-1;
    if (rel && b) {
        void *buf = NULL; int len = 0;
        if (rm_host_data_read(g_wasm->owner, rel, &buf, &len, (int)bl) == 0) { uint32_t n = (uint32_t)len < bl ? (uint32_t)len : bl; memcpy(b, buf, n); rm_host_asset_free(buf); rc = n; }
    }
    free(rel); native_raw_set_return(rc);
}
static void n_data_write(wasm_exec_env_t env, uint64_t *args) {
    (void)env; native_raw_return_type(uint32_t, args);
    native_raw_get_arg(uint32_t, pp, args); native_raw_get_arg(uint32_t, pl, args);
    native_raw_get_arg(uint32_t, dp, args); native_raw_get_arg(uint32_t, dl, args);
    char *rel = wasm_str(g_wasm, pp, pl); void *d = wasm_out(dp, dl);
    uint32_t rc = (rel && d && rm_host_data_write(g_wasm->owner, rel, d, (int)dl) == 0) ? 1u : 0u;
    free(rel); native_raw_set_return(rc);
}
static RmWasm *wasm_caller(wasm_exec_env_t env) {
    return g_wasm && wasm_runtime_get_module_inst(env) == g_wasm->inst ? g_wasm : NULL;
}

// Unlike validate_app_addr, reject a bad optional buffer without poisoning the calling instance.
static void *wasm_buffer(RmWasm *w, uint32_t p, size_t n) {
    uint64_t end;
    if (!w || !p || !n || !wasm_runtime_get_app_addr_range(w->inst, p, NULL, &end) ||
        (uint64_t)p + n > end) return NULL;
    return wasm_runtime_addr_app_to_native(w->inst, p);
}

static void n_quest_party_v1(wasm_exec_env_t env, uint64_t *args) {
    native_raw_return_type(int32_t, args);
    native_raw_get_arg(uint32_t, ptr, args);
    native_raw_set_return(-1);
    RmWasm *w = wasm_caller(env);
    RmQuestPartyV1 party;
    void *out = (ptr & 3) ? NULL : wasm_buffer(w, ptr, sizeof party);
    if (!out) return;
    memcpy(&party.size, out, sizeof party.size);
    int rc = rm_host_quest_party(w->owner, &party);
    if (rc == 0) memcpy(out, &party, sizeof party);
    native_raw_set_return(rc);
}

static void n_net_ldn_status_v1(wasm_exec_env_t env, uint64_t *args) {
    native_raw_return_type(int32_t, args);
    native_raw_get_arg(uint32_t, ptr, args);
    native_raw_set_return(-1);
    RmWasm *w = wasm_caller(env);
    RmNetLdnStatusV1 s;
    void *out = (ptr & 3) ? NULL : wasm_buffer(w, ptr, sizeof s);
    if (!out) return;
    memcpy(&s.size, out, sizeof s.size);
    if (rm_host_net_ldn_status(w->owner, &s)) return;
    memcpy(out, &s, sizeof s);
    native_raw_set_return(0);
}

static void n_registration_error_v1(wasm_exec_env_t env, uint64_t *args) {
    native_raw_return_type(int32_t, args);
    native_raw_get_arg(uint32_t, ptr, args);
    native_raw_get_arg(uint32_t, cap, args);
    native_raw_set_return(-1);
    RmWasm *w = wasm_caller(env);
    if (!w || !g_registration_error) return;
    const char *s = g_registration_error->text;
    size_t len = strlen(s);
    if (ptr || cap) {
        char *out = wasm_buffer(w, ptr, cap);
        if (!out || cap <= len) return;
        memcpy(out, s, len + 1);
    }
    native_raw_set_return((int32_t)len);
}

static int wasm_think(RmMod *, const RmMonsterViewV2 *, RmMonsterControlV2 *, uint32_t *, char *, size_t);
static void raw_register_monsters_v2(wasm_exec_env_t env, uint64_t *args) {
    native_raw_return_type(int32_t, args);
    native_raw_get_arg(uint32_t, ptr, args);
    native_raw_get_arg(uint32_t, len, args);
    native_raw_get_arg(uint32_t, buf, args);
    RmWasm *w = wasm_caller(env);
    const char *json = len <= RM_CONTENT_BATCH_MAX ? wasm_buffer(w, ptr, len) : NULL;
    native_raw_set_return(-1);
    if (!json || (buf & 3) || !wasm_buffer(w, buf, sizeof(RmMonsterExchangeV2))) return;
    wasm_function_inst_t fn = wasm_runtime_lookup_function(w->inst, "rmod_monster_think_v2");
    if (!fn || wasm_func_get_param_count(fn, w->inst) != 1 || wasm_func_get_result_count(fn, w->inst) != 1) return;
    wasm_valkind_t param, result;
    wasm_func_get_param_types(fn, w->inst, &param);
    wasm_func_get_result_types(fn, w->inst, &result);
    if (param != WASM_I32 || result != WASM_I32 || rm_host_register_think(w->owner, json, len)) return;
    w->exchange = buf;
    w->think = fn;
    w->owner->script_think = wasm_think;
    native_raw_set_return(0);
}

// Never cache a pointer into module memory: the controller may have grown
// memory since registration or even since its last observation this tick.
static void n_monster_op_v1(wasm_exec_env_t env, uint64_t *args) {
    native_raw_return_type(int32_t, args);
    native_raw_get_arg(uint32_t, ptr, args);
    native_raw_get_arg(uint32_t, text, args);
    native_raw_get_arg(uint32_t, len, args);
    RmWasm *w = wasm_caller(env);
    RmMonsterOpV1 *op = !w || (ptr & 3) ? NULL : wasm_buffer(w, ptr, sizeof *op);
    const char *json = !op || !len || len > RM_MONSTER_OP_JSON_MAX ? NULL : wasm_buffer(w, text, len);
    native_raw_set_return(op ? rm_script_monster_op(w->owner, op, json, len) : -1);
}
static void n_monster_action_v1(wasm_exec_env_t env, uint64_t *args) {
    native_raw_return_type(int32_t, args);
    native_raw_get_arg(uint32_t, ptr, args);
    RmWasm *w = wasm_caller(env);
    const RmMonsterActionV1 *cmd = !w || (ptr & 3) ? NULL : wasm_buffer(w, ptr, sizeof *cmd);
    native_raw_set_return(cmd ? rm_script_monster_action(w->owner, cmd) : -1);
}
static void n_monster_action_state_v1(wasm_exec_env_t env, uint64_t *args) {
    native_raw_return_type(int32_t, args);
    native_raw_get_arg(uint32_t, slot, args);
    native_raw_get_arg(uint32_t, ptr, args);
    RmWasm *w = wasm_caller(env);
    RmMonsterActionStateV1 *out = !w || (ptr & 3) ? NULL : wasm_buffer(w, ptr, sizeof *out);
    native_raw_set_return(out ? rm_script_monster_action_state(w->owner, slot, out) : -1);
}
static void n_monster_pose_v1(wasm_exec_env_t env, uint64_t *args) {
    native_raw_return_type(int32_t, args);
    native_raw_get_arg(uint32_t, ptr, args);
    RmWasm *w = wasm_caller(env);
    RmMonsterPoseV1 *out = !w || (ptr & 3) ? NULL : wasm_buffer(w, ptr, sizeof *out);
    native_raw_set_return(out ? rm_script_monster_pose(w->owner, out) : -1);
}
static void n_monster_combat_v1(wasm_exec_env_t env, uint64_t *args) {
    native_raw_return_type(int32_t, args);
    native_raw_get_arg(uint32_t, ptr, args);
    RmWasm *w = wasm_caller(env);
    RmMonsterCombatV1 *out = !w || (ptr & 3) ? NULL : wasm_buffer(w, ptr, sizeof *out);
    native_raw_set_return(out ? rm_script_monster_combat(w->owner, out) : -1);
}
static void n_monster_trace_v1(wasm_exec_env_t env, uint64_t *args) {
    native_raw_return_type(int32_t, args);
    native_raw_get_arg(uint32_t, query, args);
    native_raw_get_arg(uint32_t, dest, args);
    RmWasm *w = wasm_caller(env);
    const RmMonsterTraceV1 *q = !w || (query & 3) ? NULL : wasm_buffer(w, query, sizeof *q);
    RmMonsterTraceResultV1 *out = !w || (dest & 3) ? NULL : wasm_buffer(w, dest, sizeof *out);
    native_raw_set_return(q && out ? rm_script_monster_trace(w->owner, q, out) : -1);
}
static void n_hit_detail_v1(wasm_exec_env_t env, uint64_t *args) {
    native_raw_return_type(int32_t, args);
    native_raw_get_arg(uint32_t, id, args);
    native_raw_get_arg(uint32_t, ptr, args);
    RmWasm *w = wasm_caller(env);
    RmHitDetailV1 *out = !w || (ptr & 3) ? NULL : wasm_buffer(w, ptr, sizeof *out);
    RmHitInfo info;
    native_raw_set_return(out ? rm_host_hit_context(w->owner, id, &info, out) : -1);
}
static void n_monster_world_v1(wasm_exec_env_t env, uint64_t *args) {
    native_raw_return_type(int32_t, args);
    native_raw_get_arg(uint32_t, ptr, args);
    RmWasm *w = wasm_caller(env);
    const RmMonsterWorldV1 *world = w ? rm_script_monster_world(w->owner) : NULL;
    RmMonsterWorldV1 *out = !world || (ptr & 3) ? NULL : wasm_buffer(w, ptr, sizeof *out);
    native_raw_set_return(-1);
    if (!out || out->size != sizeof *out || out->version != 1) return;
    *out = *world;
    native_raw_set_return(0);
}
static void n_monster_observation_v1(wasm_exec_env_t env, uint64_t *args) {
    native_raw_return_type(int32_t, args);
    native_raw_get_arg(uint32_t, ptr, args);
    RmWasm *w = wasm_caller(env);
    const RmMonsterObservationV1 *obs = w ? rm_script_monster_observation(w->owner, NULL) : NULL;
    RmMonsterObservationV1 *out = (ptr & 3) ? NULL : wasm_buffer(w, ptr, sizeof *out);
    native_raw_set_return(-1);
    if (!obs || !out || out->size != sizeof *out || out->version != 1) return;
    *out = *obs;
    native_raw_set_return(0);
}
static void n_monster_cue_v1(wasm_exec_env_t env, uint64_t *args) {
    native_raw_return_type(int32_t, args);
    native_raw_get_arg(float, at, args);
    native_raw_get_arg(float, tail, args);
    RmWasm *w = wasm_caller(env);
    const RmMonsterFrameV1 *f = NULL;
    const RmMonsterObservationV1 *obs = w ? rm_script_monster_observation(w->owner, &f) : NULL;
    native_raw_set_return(rm_monster_cue_v1(f, obs, at, tail));
}
static void n_monster_spatial_v1(wasm_exec_env_t env, uint64_t *args) {
    native_raw_return_type(int32_t, args);
    native_raw_get_arg(uint32_t, src, args);
    native_raw_get_arg(float, height, args);
    native_raw_get_arg(uint32_t, dst, args);
    RmWasm *w = wasm_caller(env);
    const RmMonsterObservationV1 *obs = w ? rm_script_monster_observation(w->owner, NULL) : NULL;
    const float *source = (src & 3) ? NULL : wasm_buffer(w, src, 3 * sizeof(float));
    RmMonsterSpatialV1 *out = (dst & 3) ? NULL : wasm_buffer(w, dst, sizeof *out);
    native_raw_set_return(rm_monster_spatial_v1(obs, source, height, out));
}

static void n_guest_arena_stats(wasm_exec_env_t env, uint64_t *args) {
    native_raw_return_type(int32_t, args);
    native_raw_get_arg(uint32_t, ptr, args);
    RmGuestArenaStats *out = wasm_buffer(wasm_caller(env), ptr, sizeof *out);
    native_raw_set_return(out && !(ptr & 3) ? rm_host_guest_arena_stats(out) : -1);
}
static void n_catalog_v1(wasm_exec_env_t env, uint64_t *args) {
    native_raw_return_type(int32_t, args);
    native_raw_get_arg(uint32_t, ptr, args);
    RmWasm *w = wasm_caller(env);
    RmCatalogV1 *row = wasm_buffer(w, ptr, sizeof *row);
    native_raw_set_return(row && !(ptr & 3) ? rm_host_catalog(w->owner, row) : -1);
}

// WASM32 puts a four-byte offset at byte 48. Copy the scalar prefix and the typed
// extension separately so neither a host pointer nor its padding crosses the ABI.
static int wasm_pcm(RmWasm *w, uint32_t ptr) {
    enum { prefix = offsetof(RmPcmV1, samples), base32 = prefix + 4 };
    _Static_assert(base32 == 52, "PCM V1 layout");
    union { RmPcmV1 base; RmPcmSpatialV1 spatial; RmPcmMixConfigV1 bus; RmPcmMixedV1 mix; } cmd = {0};
    uint8_t *src = wasm_buffer(w, ptr, base32);
    if (!src) return -1;
    memcpy(&cmd, src, prefix);
    uint32_t size = sizeof cmd.base, samples;
    memcpy(&samples, src + prefix, sizeof samples);
    switch (cmd.base.op) {
    case RM_PCM_PLAY_SPATIAL: case RM_PCM_UPDATE_SPATIAL: size = sizeof cmd.spatial; break;
    case RM_PCM_SET_MIX: case RM_PCM_SET_MIX_GUARDED: size = sizeof cmd.bus; break;
    case RM_PCM_PLAY_MIX: case RM_PCM_UPDATE_MIX: size = sizeof cmd.mix; break;
    }
    // The native bus ends in four bytes of tail padding on 64-bit hosts.
    uint32_t extra = size == sizeof cmd.bus
        ? offsetof(RmPcmMixConfigV1, room) + sizeof cmd.bus.room - sizeof cmd.base
        : size - sizeof cmd.base;
    if (cmd.base.size != base32 + extra || !wasm_buffer(w, ptr, base32 + extra)) return -1;
    cmd.base.size = size;
    if (extra) memcpy((uint8_t *)&cmd + sizeof cmd.base, src + base32, extra);
    if (cmd.base.op == RM_PCM_STORE) {
        if (cmd.base.count > UINT32_MAX / 2 || (samples & 1)) return -1;
        cmd.base.samples = wasm_buffer(w, samples, cmd.base.count * 2);
        if (!cmd.base.samples) return -1;
    } else if (samples) return -1;
    return rm_host_pcm(w->owner, &cmd.base);
}
static void n_pcm_v1(wasm_exec_env_t env, uint64_t *args) {
    native_raw_return_type(int32_t, args);
    native_raw_get_arg(uint32_t, ptr, args);
    native_raw_set_return(wasm_pcm(wasm_caller(env), ptr));
}
static void n_scene_atlas_v1(wasm_exec_env_t env, uint64_t *args) {
    native_raw_return_type(int32_t, args);
    native_raw_get_arg(uint32_t, width, args); native_raw_get_arg(uint32_t, height, args);
    native_raw_get_arg(uint32_t, ptr, args); native_raw_get_arg(uint32_t, bytes, args);
    RmWasm *w = wasm_caller(env);
    RmSceneAtlasV1 atlas = {sizeof atlas, 1, width, height, bytes, wasm_buffer(w, ptr, bytes)};
    native_raw_set_return(atlas.rgba ? rm_host_scene_atlas(w->owner, &atlas) : -1);
}
static const RmSceneVertexV1 *wasm_scene_vertices(RmWasm *w, uint32_t ptr, uint32_t count) {
    if (count > RM_SCENE_MAX_VERTICES_V1 || (ptr & 3)) return NULL;
    return wasm_buffer(w, ptr, count * sizeof(RmSceneVertexV1));
}
static void n_scene_submit_v1(wasm_exec_env_t env, uint64_t *args) {
    native_raw_return_type(int32_t, args);
    native_raw_get_arg(uint32_t, flags, args); native_raw_get_arg(uint32_t, ptr, args);
    native_raw_get_arg(uint32_t, count, args); native_raw_get_arg(float, span, args);
    RmWasm *w = wasm_caller(env);
    const RmSceneVertexV1 *v = wasm_scene_vertices(w, ptr, count);
    RmSceneDepthFadeV1 b = {{sizeof b, 1, flags, count, v}, span};
    native_raw_set_return(v ? rm_host_scene_submit(w->owner, &b.batch) : -1);
}
static void n_scene_submit_indexed_v1(wasm_exec_env_t env, uint64_t *args) {
    native_raw_return_type(int32_t, args);
    native_raw_get_arg(uint32_t, flags, args); native_raw_get_arg(uint32_t, ptr, args);
    native_raw_get_arg(uint32_t, count, args); native_raw_get_arg(uint32_t, ip, args);
    native_raw_get_arg(uint32_t, n, args); native_raw_get_arg(float, span, args);
    RmWasm *w = wasm_caller(env);
    const RmSceneVertexV1 *v = wasm_scene_vertices(w, ptr, count);
    const uint16_t *indices = n <= RM_SCENE_MAX_INDICES_V1 && !(ip & 1)
        ? wasm_buffer(w, ip, n * sizeof *indices) : NULL;
    // The shared scene queue validates every index and copies the draw before returning.
    RmSceneIndexedV1 b = {{sizeof b, 1, flags | RM_SCENE_INDEXED_V1, count, v}, span, n, indices};
    native_raw_set_return(v && indices ? rm_host_scene_submit(w->owner, &b.batch) : -1);
}
// The callback borrows the same foreground draw list as a native HUD. Keep
// host pointers on the host, including for nested hook and event dispatch.
static const RmHudFrame *hud_frame(wasm_exec_env_t env) {
    return wasm_caller(env) ? g_hud : NULL;
}

static int hud_string(RmWasm *w, uint32_t p, uint32_t n, char out[401]) {
    const char *s = n <= 400 ? wasm_buffer(w, p, n) : NULL;
    if (!s || memchr(s, 0, n)) return 0;
    memcpy(out, s, n);
    out[n] = 0;
    return 1;
}

static void wasm_update(const RmHostApi *api, void *user, float dt);
static void wasm_hud(const RmHostApi *api, void *user, const RmHudFrame *frame);
static int wasm_monster_hook(const RmHostApi *api, void *user, RmMonsterHookV1 *event);

static wasm_function_inst_t controller_fn(RmWasm *w, const char *name, int flag) {
    wasm_function_inst_t fn = wasm_runtime_lookup_function(w->inst, name);
    if (!fn || wasm_func_get_param_count(fn, w->inst) != (flag == 2 ? 3 : 1) ||
        wasm_func_get_result_count(fn, w->inst) != (flag == 4)) return NULL;
    wasm_valkind_t params[3], ret;
    wasm_func_get_param_types(fn, w->inst, params);
    if (flag == 4) {
        wasm_func_get_result_types(fn, w->inst, &ret);
        return params[0] == WASM_I32 && ret == WASM_I32 ? fn : NULL;
    }
    return params[0] == WASM_F32 && (flag == 1 || (params[1] == WASM_F32 && params[2] == WASM_I32)) ? fn : NULL;
}

static void raw_register_controller(wasm_exec_env_t env, uint64_t *args) {
    native_raw_return_type(int32_t, args);
    native_raw_get_arg(uint32_t, flags, args);
    native_raw_get_arg(uint32_t, buf, args);
    native_raw_set_return(-1);
    RmWasm *w = wasm_caller(env);
    if (!w || !flags || flags > 7 || (flags & 4 ? (buf & 3) || !wasm_buffer(w, buf, sizeof(RmMonsterHookV1)) : buf)) return;
    wasm_function_inst_t update = NULL, hud = NULL, hook = NULL;
    if ((flags & 1) && !(update = controller_fn(w, "rmod_update_v1", 1))) return;
    if ((flags & 2) && !(hud = controller_fn(w, "rmod_hud_v1", 2))) return;
    if ((flags & 4) && !(hook = controller_fn(w, "rmod_monster_hook_v1", 4))) return;
    RmControllerV1 spec = {sizeof spec, 1, w, update ? wasm_update : NULL, hud ? wasm_hud : NULL,
                           hook ? wasm_monster_hook : NULL};
    if (rm_host_register_controller(w->owner, &spec)) return;
    w->update = update;
    w->hud = hud;
    w->monster_hook = hook;
    w->hook_exchange = buf;
    native_raw_set_return(0);
}

static void raw_hud_add(wasm_exec_env_t env, uint64_t *args) {
    native_raw_return_type(int32_t, args);
    native_raw_get_arg(uint32_t, ptr, args);
    native_raw_get_arg(uint32_t, len, args);
    native_raw_set_return(-1);
    RmWasm *w = wasm_caller(env);
    char name[401];
    if (!hud_string(w, ptr, len, name)) return;
    wasm_function_inst_t fn = controller_fn(w, name, 2);
    if (!fn) return;
    native_raw_set_return(rm_host_wasm_hud_add(w->owner, fn));
}

static void n_hud_image(wasm_exec_env_t env, uint64_t *args) {
    native_raw_return_type(int32_t, args);
    native_raw_get_arg(int32_t, tex, args);
    native_raw_get_arg(float, x, args); native_raw_get_arg(float, y, args);
    native_raw_get_arg(float, x2, args); native_raw_get_arg(float, y2, args);
    native_raw_get_arg(float, u, args); native_raw_get_arg(float, v, args);
    native_raw_get_arg(float, u2, args); native_raw_get_arg(float, v2, args);
    native_raw_get_arg(uint32_t, color, args);
    const RmHudFrame *f = hud_frame(env);
    native_raw_set_return(-1);
    if (!f || !f->image || tex <= 0 || !isfinite(x) || !isfinite(y) || !isfinite(x2) || !isfinite(y2) ||
        !(u >= 0 && u <= 1 && v >= 0 && v <= 1 && u2 >= 0 && u2 <= 1 && v2 >= 0 && v2 <= 1)) return;
    f->image(tex, x, y, x2, y2, u, v, u2, v2, color);
    native_raw_set_return(0);
}

static void n_hud_rect(wasm_exec_env_t env, uint64_t *args) {
    native_raw_return_type(int32_t, args);
    native_raw_get_arg(float, x, args); native_raw_get_arg(float, y, args);
    native_raw_get_arg(float, x2, args); native_raw_get_arg(float, y2, args);
    native_raw_get_arg(uint32_t, color, args); native_raw_get_arg(float, rounding, args);
    const RmHudFrame *f = hud_frame(env);
    native_raw_set_return(-1);
    if (!f || !f->rect || !isfinite(x) || !isfinite(y) || !isfinite(x2) || !isfinite(y2) ||
        !isfinite(rounding) || rounding < 0) return;
    f->rect(x, y, x2, y2, color, rounding);
    native_raw_set_return(0);
}

static void n_hud_circle(wasm_exec_env_t env, uint64_t *args) {
    native_raw_return_type(int32_t, args);
    native_raw_get_arg(float, x, args); native_raw_get_arg(float, y, args);
    native_raw_get_arg(float, r, args); native_raw_get_arg(uint32_t, color, args);
    const RmHudFrame *f = hud_frame(env);
    native_raw_set_return(-1);
    if (!f || !f->circle || !isfinite(x) || !isfinite(y) || !isfinite(r) || r <= 0) return;
    f->circle(x, y, r, color);
    native_raw_set_return(0);
}

static void n_hud_triangle(wasm_exec_env_t env, uint64_t *args) {
    native_raw_return_type(int32_t, args);
    native_raw_get_arg(float, x, args); native_raw_get_arg(float, y, args);
    native_raw_get_arg(float, x2, args); native_raw_get_arg(float, y2, args);
    native_raw_get_arg(float, x3, args); native_raw_get_arg(float, y3, args);
    native_raw_get_arg(uint32_t, color, args);
    const RmHudFrame *f = hud_frame(env);
    native_raw_set_return(-1);
    if (!f || !f->triangle || !isfinite(x) || !isfinite(y) || !isfinite(x2) || !isfinite(y2) ||
        !isfinite(x3) || !isfinite(y3)) return;
    f->triangle(x, y, x2, y2, x3, y3, color);
    native_raw_set_return(0);
}

static void n_hud_text(wasm_exec_env_t env, uint64_t *args) {
    native_raw_return_type(int32_t, args);
    native_raw_get_arg(float, x, args); native_raw_get_arg(float, y, args);
    native_raw_get_arg(float, px, args); native_raw_get_arg(uint32_t, color, args);
    native_raw_get_arg(uint32_t, ptr, args); native_raw_get_arg(uint32_t, len, args);
    const RmHudFrame *f = hud_frame(env);
    char s[401];
    native_raw_set_return(-1);
    if (!f || !f->text || !isfinite(x) || !isfinite(y) || !(px > 0 && px <= 512) ||
        !hud_string(g_wasm, ptr, len, s)) return;
    f->text(x, y, px, color, s);
    native_raw_set_return(0);
}

static void n_hud_measure(wasm_exec_env_t env, uint64_t *args) {
    native_raw_return_type(int32_t, args);
    native_raw_get_arg(float, px, args);
    native_raw_get_arg(uint32_t, ptr, args); native_raw_get_arg(uint32_t, len, args);
    native_raw_get_arg(uint32_t, pw, args); native_raw_get_arg(uint32_t, ph, args);
    const RmHudFrame *f = hud_frame(env);
    char s[401];
    native_raw_set_return(-1);
    if (!f || !f->measure || !(px > 0 && px <= 512) || !hud_string(g_wasm, ptr, len, s)) return;
    float w = 0, h = 0;
    void *width = wasm_buffer(g_wasm, pw, sizeof w), *height = wasm_buffer(g_wasm, ph, sizeof h);
    if (!width || !height) return;
    f->measure(px, s, &w, &h);
    memcpy(width, &w, sizeof w);
    memcpy(height, &h, sizeof h);
    native_raw_set_return(0);
}

static void n_ui_panel_focus(wasm_exec_env_t env, uint64_t *args) {
    native_raw_return_type(int32_t, args);
    native_raw_get_arg(int32_t, handle, args); native_raw_get_arg(int32_t, focus, args);
    RmWasm *w = wasm_caller(env);
    native_raw_set_return(w && rm_host_panel_focus(w->owner, handle, focus));
}
static void n_api_version(wasm_exec_env_t env, uint64_t *args) {
    (void)env; native_raw_return_type(int32_t, args);
    native_raw_set_return(RM_API_VERSION);
}
static void n_shared_list_count(wasm_exec_env_t env, uint64_t *args) {
    native_raw_return_type(int32_t, args);
    RmWasm *w = wasm_caller(env);
    native_raw_set_return(w ? rm_host_shared_list_count(w->owner) : -1);
}
static void n_shared_list_at(wasm_exec_env_t env, uint64_t *args) {
    native_raw_return_type(int32_t, args);
    native_raw_get_arg(int32_t, i, args);
    native_raw_get_arg(uint32_t, ptr, args); native_raw_get_arg(uint32_t, cap, args);
    RmWasm *w = wasm_caller(env);
    char *out = wasm_buffer(w, ptr, cap);
    const char *s = out ? rm_host_shared_list_at(w->owner, i) : NULL;
    int n = s ? (int)strlen(s) : -1;
    if (n >= 0 && (uint32_t)n < cap) memcpy(out, s, n + 1);
    else n = -1;
    native_raw_set_return(n);
}
static void raw_register_style_module(wasm_exec_env_t env, uint64_t *args) {
    native_raw_return_type(int32_t, args);
    native_raw_get_arg(uint32_t, ptr, args); native_raw_get_arg(uint32_t, len, args);
    native_raw_get_arg(uint32_t, addr, args); native_raw_get_arg(uint32_t, bytes, args);
    native_raw_set_return(-1);
    if (!g_wasm || wasm_runtime_get_module_inst(env) != g_wasm->inst || !len || len > RM_CONTENT_BATCH_MAX ||
        !bytes || bytes > RM_STYLE_MAX) return;
    const char *json = wasm_out(ptr, len);
    const void *image = wasm_out(addr, bytes);
    if (json && image) native_raw_set_return(rm_host_register_style_module(g_wasm->owner, json, len, image, bytes));
}
static void raw_register_content(wasm_exec_env_t env, uint64_t *args) {
    native_raw_return_type(int32_t, args);
    native_raw_get_arg(uint32_t, ptr, args); native_raw_get_arg(uint32_t, len, args);
    const char *json = g_wasm && wasm_runtime_get_module_inst(env) == g_wasm->inst && len <= RM_CONTENT_BATCH_MAX
        ? wasm_out(ptr, len) : NULL;
    native_raw_set_return(json ? rm_host_register_content(g_wasm->owner, json, len) : -1);
}
static void n_shared_set(wasm_exec_env_t env, uint64_t *args) {
    (void)env; native_raw_return_type(uint32_t, args);
    native_raw_get_arg(uint32_t, kp, args); native_raw_get_arg(uint32_t, kl, args);
    native_raw_get_arg(uint32_t, dp, args); native_raw_get_arg(uint32_t, dl, args);
    char *k = wasm_str(g_wasm, kp, kl); void *d = dl ? wasm_out(dp, dl) : (void *)"";
    uint32_t rc = (k && d && rm_host_shared_set(g_wasm->owner, k, d, (int)dl) == 0) ? 1u : 0u;
    free(k); native_raw_set_return(rc);
}
static void n_shared_get(wasm_exec_env_t env, uint64_t *args) {
    (void)env; native_raw_return_type(uint32_t, args);
    native_raw_get_arg(uint32_t, kp, args); native_raw_get_arg(uint32_t, kl, args);
    native_raw_get_arg(uint32_t, bp, args); native_raw_get_arg(uint32_t, bl, args);
    char *k = wasm_str(g_wasm, kp, kl); void *b = wasm_out(bp, bl);
    uint32_t rc = (uint32_t)-1;
    if (k && b) {
        void *buf = NULL; int len = 0;
        if (rm_host_shared_get(g_wasm->owner, k, &buf, &len) == 0) {
            if ((uint32_t)len <= bl) { memcpy(b, buf, (size_t)len); rc = (uint32_t)len; }
            rm_host_asset_free(buf);
        }
    }
    free(k); native_raw_set_return(rc);
}
static void n_shared_delete(wasm_exec_env_t env, uint64_t *args) {
    (void)env; native_raw_return_type(uint32_t, args);
    native_raw_get_arg(uint32_t, kp, args); native_raw_get_arg(uint32_t, kl, args);
    char *k = wasm_str(g_wasm, kp, kl);
    uint32_t rc = (k && rm_host_shared_delete(g_wasm->owner, k) == 0) ? 1u : 0u;
    free(k); native_raw_set_return(rc);
}
static void n_shared_exists(wasm_exec_env_t env, uint64_t *args) {
    (void)env; native_raw_return_type(uint32_t, args);
    native_raw_get_arg(uint32_t, kp, args); native_raw_get_arg(uint32_t, kl, args);
    char *k = wasm_str(g_wasm, kp, kl);
    uint32_t rc = (k && rm_host_shared_exists(g_wasm->owner, k)) ? 1u : 0u;
    free(k); native_raw_set_return(rc);
}
static void n_data_delete(wasm_exec_env_t env, uint64_t *args) {
    (void)env; native_raw_return_type(uint32_t, args);
    native_raw_get_arg(uint32_t, pp, args); native_raw_get_arg(uint32_t, pl, args);
    char *rel = wasm_str(g_wasm, pp, pl);
    uint32_t rc = (rel && rm_host_data_delete(g_wasm->owner, rel) == 0) ? 1u : 0u;
    free(rel); native_raw_set_return(rc);
}
static void n_romfs_exists(wasm_exec_env_t env, uint64_t *args) {
    (void)env; native_raw_return_type(uint32_t, args);
    native_raw_get_arg(uint32_t, pp, args); native_raw_get_arg(uint32_t, pl, args);
    char *path = wasm_str(g_wasm, pp, pl);
    uint32_t rc = path ? (uint32_t)rm_host_romfs_exists(path) : 0;
    free(path);
    native_raw_set_return(rc);
}
static void n_romfs_size(wasm_exec_env_t env, uint64_t *args) {
    (void)env; native_raw_return_type(uint32_t, args);
    native_raw_get_arg(uint32_t, pp, args); native_raw_get_arg(uint32_t, pl, args);
    char *path = wasm_str(g_wasm, pp, pl);
    uint32_t rc = (uint32_t)-1;
    if (path) {
        void *buf = NULL; int len = 0;
        if (rm_host_romfs_read(path, &buf, &len, 8 * 1024 * 1024) == 0) { rc = (uint32_t)len; rm_host_asset_free(buf); }
    }
    free(path);
    native_raw_set_return(rc);
}
static void n_romfs_read(wasm_exec_env_t env, uint64_t *args) {
    (void)env; native_raw_return_type(uint32_t, args);
    native_raw_get_arg(uint32_t, pp, args); native_raw_get_arg(uint32_t, pl, args);
    native_raw_get_arg(uint32_t, bp, args); native_raw_get_arg(uint32_t, bl, args);
    char *path = wasm_str(g_wasm, pp, pl);
    uint32_t rc = (uint32_t)-1;
    if (path && g_wasm->inst && bl > 0 && wasm_runtime_validate_app_addr(g_wasm->inst, bp, bl)) {
        void *buf = NULL; int len = 0;
        if (rm_host_romfs_read(path, &buf, &len, (int)bl) == 0) {
            uint32_t n = (uint32_t)len < bl ? (uint32_t)len : bl;
            memcpy(wasm_runtime_addr_app_to_native(g_wasm->inst, bp), buf, n);
            rm_host_asset_free(buf);
            rc = n;
        }
    }
    free(path);
    native_raw_set_return(rc);
}
static void n_asset_size(wasm_exec_env_t env, uint64_t *args) {
    (void)env; native_raw_return_type(uint32_t, args);
    native_raw_get_arg(uint32_t, pp, args); native_raw_get_arg(uint32_t, pl, args);
    char *path = wasm_str(g_wasm, pp, pl);
    uint32_t rc = (uint32_t)-1;
    if (path) {
        void *buf = NULL; int len = 0;
        if (rm_host_asset_read(g_wasm->owner, path, &buf, &len) == 0) { rc = (uint32_t)len; rm_host_asset_free(buf); }
    }
    free(path);
    native_raw_set_return(rc);
}
static void n_asset_read(wasm_exec_env_t env, uint64_t *args) {
    (void)env; native_raw_return_type(uint32_t, args);
    native_raw_get_arg(uint32_t, pp, args); native_raw_get_arg(uint32_t, pl, args);
    native_raw_get_arg(uint32_t, bp, args); native_raw_get_arg(uint32_t, bl, args);
    char *path = wasm_str(g_wasm, pp, pl);
    uint32_t rc = (uint32_t)-1;
    if (path && g_wasm->inst && bl > 0 && wasm_runtime_validate_app_addr(g_wasm->inst, bp, bl)) {
        void *buf = NULL; int len = 0;
        if (rm_host_asset_read(g_wasm->owner, path, &buf, &len) == 0) {
            uint32_t n = (uint32_t)len < bl ? (uint32_t)len : bl;
            memcpy(wasm_runtime_addr_app_to_native(g_wasm->inst, bp), buf, n);
            rm_host_asset_free(buf);
            rc = n;
        }
    }
    free(path);
    native_raw_set_return(rc);
}
static void n_ui_texture_file(wasm_exec_env_t env, uint64_t *args) {
    (void)env; native_raw_return_type(uint32_t, args);
    native_raw_get_arg(uint32_t, pp, args); native_raw_get_arg(uint32_t, pl, args);
    char *path = wasm_str(g_wasm, pp, pl);
    uint32_t rc = path ? (uint32_t)rm_host_ui_texture_file(g_wasm->owner, path) : 0;
    free(path);
    native_raw_set_return(rc);
}
static void n_ui_texture_raw(wasm_exec_env_t env, uint64_t *args) {
    (void)env; native_raw_return_type(uint32_t, args);
    native_raw_get_arg(uint32_t, pp, args); native_raw_get_arg(uint32_t, pl, args);
    native_raw_get_arg(uint32_t, w, args); native_raw_get_arg(uint32_t, h, args);
    uint32_t rc = 0;
    if (g_wasm->inst && w >= 1 && h >= 1 && w <= 2048 && h <= 2048 && pl == (uint64_t)w * h * 4 &&
        wasm_runtime_validate_app_addr(g_wasm->inst, pp, pl)) {
        rc = (uint32_t)rm_host_ui_texture_raw(wasm_runtime_addr_app_to_native(g_wasm->inst, pp), (int)w, (int)h);
    }
    native_raw_set_return(rc);
}
static void n_ui_texture_destroy(wasm_exec_env_t env, uint64_t *args) {
    (void)env; native_raw_return_type(uint32_t, args);
    native_raw_get_arg(uint32_t, h, args);
    rm_host_ui_texture_destroy((int)h);
    native_raw_set_return(0);
}
static void n_ui_font(wasm_exec_env_t env, uint64_t *args) {
    (void)env; native_raw_return_type(uint32_t, args);
    native_raw_get_arg(uint32_t, pp, args); native_raw_get_arg(uint32_t, pl, args);
    native_raw_get_arg(double, size, args);
    char *path = wasm_str(g_wasm, pp, pl);
    uint32_t rc = path ? (uint32_t)rm_host_ui_font_load_file(g_wasm->owner, path, (float)size) : 0;
    free(path);
    native_raw_set_return(rc);
}
static void n_ui_font_builtin(wasm_exec_env_t env, uint64_t *args) {
    (void)env; native_raw_return_type(uint32_t, args);
    native_raw_get_arg(uint32_t, np, args); native_raw_get_arg(uint32_t, nl, args);
    native_raw_get_arg(double, size, args);
    char *name = wasm_str(g_wasm, np, nl);
    uint32_t rc = name ? (uint32_t)rm_host_ui_font_load_builtin(g_wasm->owner, name, (float)size) : 0;
    free(name);
    native_raw_set_return(rc);
}
static void n_ui_font_memory(wasm_exec_env_t env, uint64_t *args) {
    (void)env; native_raw_return_type(uint32_t, args);
    native_raw_get_arg(uint32_t, pp, args); native_raw_get_arg(uint32_t, pl, args);
    native_raw_get_arg(double, size, args);
    uint32_t rc = 0;
    if (g_wasm->inst && pl >= 128 && wasm_runtime_validate_app_addr(g_wasm->inst, pp, pl))
        rc = (uint32_t)rm_host_ui_font_load_mem(g_wasm->owner, wasm_runtime_addr_app_to_native(g_wasm->inst, pp), pl,
                                                (float)size);
    native_raw_set_return(rc);
}
static void n_ui_font_use(wasm_exec_env_t env, uint64_t *args) {
    (void)env; native_raw_return_type(uint32_t, args);
    native_raw_get_arg(uint32_t, h, args);
    native_raw_set_return(rm_host_ui_font_use(g_wasm->owner, (int)h) == 0 ? 0 : (uint32_t)-1);
}
static void n_ui_space(wasm_exec_env_t env, uint64_t *args) {
    (void)env; native_raw_return_type(uint32_t, args);
    native_raw_get_arg(double, h, args);
    rm_host_ui_space((float)h);
    native_raw_set_return(0);
}
static void n_ui_rect(wasm_exec_env_t env, uint64_t *args) {
    (void)env; native_raw_return_type(uint32_t, args);
    native_raw_get_arg(double, x, args); native_raw_get_arg(double, y, args);
    native_raw_get_arg(double, w, args); native_raw_get_arg(double, h, args);
    native_raw_get_arg(uint32_t, c, args);
    rm_host_ui_rect((float)x, (float)y, (float)w, (float)h, c);
    native_raw_set_return(0);
}
static void n_ui_line(wasm_exec_env_t env, uint64_t *args) {
    (void)env; native_raw_return_type(uint32_t, args);
    native_raw_get_arg(double, x1, args); native_raw_get_arg(double, y1, args);
    native_raw_get_arg(double, x2, args); native_raw_get_arg(double, y2, args);
    native_raw_get_arg(double, th, args); native_raw_get_arg(uint32_t, c, args);
    rm_host_ui_line((float)x1, (float)y1, (float)x2, (float)y2, (float)th, c);
    native_raw_set_return(0);
}
static void n_ui_text_at(wasm_exec_env_t env, uint64_t *args) {
    (void)env; native_raw_return_type(uint32_t, args);
    native_raw_get_arg(double, x, args); native_raw_get_arg(double, y, args);
    native_raw_get_arg(uint32_t, sp, args); native_raw_get_arg(uint32_t, sl, args);
    native_raw_get_arg(uint32_t, c, args);
    char *s = wasm_str(g_wasm, sp, sl);
    if (s) rm_host_ui_text_at((float)x, (float)y, s, c);
    free(s);
    native_raw_set_return(0);
}
static void n_ui_image(wasm_exec_env_t env, uint64_t *args) {
    (void)env; native_raw_return_type(uint32_t, args);
    native_raw_get_arg(uint32_t, handle, args);
    native_raw_get_arg(double, w, args); native_raw_get_arg(double, h, args);
    rm_host_ui_image((int)handle, (float)w, (float)h);
    native_raw_set_return(0);
}
static void n_ui_image_at(wasm_exec_env_t env, uint64_t *args) {
    (void)env; native_raw_return_type(uint32_t, args);
    native_raw_get_arg(uint32_t, handle, args);
    native_raw_get_arg(double, x, args); native_raw_get_arg(double, y, args);
    native_raw_get_arg(double, w, args); native_raw_get_arg(double, h, args);
    rm_host_ui_image_at((int)handle, (float)x, (float)y, (float)w, (float)h);
    native_raw_set_return(0);
}
static void n_ui_progress(wasm_exec_env_t env, uint64_t *args) {
    (void)env; native_raw_return_type(uint32_t, args);
    native_raw_get_arg(double, x, args); native_raw_get_arg(double, y, args);
    native_raw_get_arg(double, w, args); native_raw_get_arg(double, h, args);
    native_raw_get_arg(double, frac, args);
    native_raw_get_arg(uint32_t, fg, args); native_raw_get_arg(uint32_t, bg, args);
    rm_host_ui_progress((float)x, (float)y, (float)w, (float)h, (float)frac, fg, bg);
    native_raw_set_return(0);
}
static void n_ui_content_w(wasm_exec_env_t env, uint64_t *args) {
    (void)env; native_raw_return_type(double, args);
    native_raw_set_return((double)rm_host_ui_content_w());
}
static void n_ui_content_h(wasm_exec_env_t env, uint64_t *args) {
    (void)env; native_raw_return_type(double, args);
    native_raw_set_return((double)rm_host_ui_content_h());
}
static void n_guest_scan(wasm_exec_env_t env, uint64_t *args) {
    (void)env; native_raw_return_type(uint32_t, args);
    native_raw_get_arg(uint32_t, pp, args); native_raw_get_arg(uint32_t, pl, args);
    native_raw_get_arg(uint32_t, start, args); native_raw_get_arg(uint32_t, size, args);
    native_raw_get_arg(uint32_t, op, args); native_raw_get_arg(uint32_t, max, args);
    uint32_t rc = (uint32_t)-1;
    if (pl >= 1 && pl <= 64 && max >= 1 && max <= 128 && g_wasm->inst &&
        wasm_runtime_validate_app_addr(g_wasm->inst, pp, pl) && wasm_runtime_validate_app_addr(g_wasm->inst, op, max * 4u)) {
        uint32_t found[128];
        const void *pat = wasm_runtime_addr_app_to_native(g_wasm->inst, pp);
        int n = rm_host_guest_scan(g_wasm->owner, pat, (int)pl, start, size, found, (int)max);
        if (n >= 0) {
            memcpy(wasm_runtime_addr_app_to_native(g_wasm->inst, op), found, (size_t)n * 4u);
            rc = (uint32_t)n;
        }
    }
    native_raw_set_return(rc);
}
static void n_game_base(wasm_exec_env_t env, uint64_t *args) {
    (void)env; native_raw_return_type(uint32_t, args);
    native_raw_set_return(rm_host_game_base());
}
static void n_mod_version(wasm_exec_env_t env, uint64_t *args) {
    (void)env; native_raw_return_type(uint32_t, args);
    native_raw_get_arg(uint32_t, ip, args); native_raw_get_arg(uint32_t, il, args);
    native_raw_get_arg(uint32_t, op, args); native_raw_get_arg(uint32_t, ol, args);
    char *id = wasm_str(g_wasm, ip, il);
    uint32_t rc = (uint32_t)-1;
    if (id && g_wasm->inst && ol > 0 && wasm_runtime_validate_app_addr(g_wasm->inst, op, ol)) {
        const char *v = rm_host_mod_version(g_wasm->owner, id);
        if (v) {
            char *o = (char *)wasm_runtime_addr_app_to_native(g_wasm->inst, op);
            snprintf(o, ol, "%s", v);
            rc = (uint32_t)strlen(o);
        }
    }
    free(id);
    native_raw_set_return(rc);
}
// Only wrap synchronous registration imports returning an i32 handle/status. Never
// sample the shared last_error, which may describe another mod or an earlier call.
static void registration_import(wasm_exec_env_t env, uint64_t *args,
                                void (*fn)(wasm_exec_env_t, uint64_t *), const char *fallback) {
    RmErrorCapture *err = g_registration_error;
    if (!err || !wasm_caller(env)) {
        native_raw_return_type(int32_t, args);
        native_raw_set_return(-1);
        return;
    }
    err->text[0] = 0;
    RmErrorCapture *prev = rm_host_capture_error(err);
    fn(env, args);
    rm_host_capture_error(prev);
    int32_t result;
    memcpy(&result, args, sizeof result);
    if (result >= 0) err->text[0] = 0;
    else if (!err->text[0]) snprintf(err->text, sizeof err->text, "%s", fallback);
}

#define REGISTRATION(name, message) \
    static void n_##name(wasm_exec_env_t env, uint64_t *args) { \
        registration_import(env, args, raw_##name, #name ": " message); \
    }
REGISTRATION(hook_add, "invalid name or missing callback export")
REGISTRATION(hook_add_addr, "invalid name or missing callback export")
REGISTRATION(insn_add, "invalid name or missing callback export")
REGISTRATION(event_add, "invalid name or missing callback export")
REGISTRATION(hud_add, "expected HUD callback export (f32, f32, i32) -> void")
REGISTRATION(register_content, "invalid content buffer or length")
REGISTRATION(register_style_module, "invalid content or image buffer")
REGISTRATION(register_controller, "invalid flags, exchange buffer or callback signature")
REGISTRATION(register_monsters_v2, "check buffers and rmod_monster_think_v2(i32) -> i32")
#undef REGISTRATION

static NativeSymbol g_rm_natives[] = {
    {"rm_log", (void *)n_log, NULL, NULL},
    {"rm_registration_error_v1", (void *)n_registration_error_v1, "(ii)i", NULL},
    {"rm_notify", (void *)n_notify, NULL, NULL},
    {"rm_setting_bool", (void *)n_setting_bool, NULL, NULL},
    {"rm_setting_int", (void *)n_setting_int, NULL, NULL},
    {"rm_setting_text", (void *)n_setting_text, NULL, NULL},
    {"rm_setting_float", (void *)n_setting_float, NULL, NULL},
    {"rm_setting_choice", (void *)n_setting_choice, NULL, NULL},
    {"rm_setting_action", (void *)n_setting_action, NULL, NULL},
    {"rm_setting_locale", (void *)n_setting_locale, NULL, NULL},
    {"rm_insn_add", (void *)n_insn_add, NULL, NULL},
    {"rm_insn_skip", (void *)n_insn_skip, NULL, NULL},
    {"rm_ui_panel", (void *)n_ui_panel, NULL, NULL},
    {"rm_ui_page", (void *)n_ui_page, NULL, NULL},
    {"rm_save_tx_begin", (void *)n_save_tx_begin, NULL, NULL},
    {"rm_save_tx_write", (void *)n_save_tx_write, NULL, NULL},
    {"rm_save_tx_delete", (void *)n_save_tx_delete, NULL, NULL},
    {"rm_save_tx_commit", (void *)n_save_tx_commit, NULL, NULL},
    {"rm_save_tx_discard", (void *)n_save_tx_discard, NULL, NULL},
    {"rm_save_tx_status", (void *)n_save_tx_status, NULL, NULL},
    {"rm_save_tx_recover", (void *)n_save_tx_recover, NULL, NULL},
    {"rm_ui_panel_ex", (void *)n_ui_panel_ex, NULL, NULL},
    {"rm_input_down", (void *)n_input_down, NULL, NULL},
    {"rm_input_pressed", (void *)n_input_pressed, NULL, NULL},
    {"rm_input_released", (void *)n_input_released, NULL, NULL},
    {"rm_input_key_pressed", (void *)n_input_key_pressed, NULL, NULL},
    {"rm_input_mouse", (void *)n_input_mouse, NULL, NULL},
    {"rm_input_mouse_free", (void *)n_input_mouse_free, NULL, NULL},
    {"rm_input_sticks", (void *)n_input_sticks, NULL, NULL},
    {"rm_input_touch", (void *)n_input_touch, NULL, NULL},
    {"rm_keybind_rows_count", (void *)n_keybind_rows_count, NULL, NULL},
    {"rm_keybind_row", (void *)n_keybind_row, NULL, NULL},
    {"rm_keybind_get", (void *)n_keybind_get, NULL, NULL},
    {"rm_keybind_mod", (void *)n_keybind_mod, NULL, NULL},
    {"rm_keybind_set", (void *)n_keybind_set, NULL, NULL},
    {"rm_net_tcp_connect", (void *)n_net_tcp_connect, NULL, NULL},
    {"rm_net_tcp_listen", (void *)n_net_tcp_listen, NULL, NULL},
    {"rm_net_accept", (void *)n_net_accept, NULL, NULL},
    {"rm_net_send", (void *)n_net_send, NULL, NULL},
    {"rm_net_recv", (void *)n_net_recv, NULL, NULL},
    {"rm_net_udp_open", (void *)n_net_udp_open, NULL, NULL},
    {"rm_net_sendto", (void *)n_net_sendto, NULL, NULL},
    {"rm_net_recvfrom", (void *)n_net_recvfrom, NULL, NULL},
    {"rm_net_close", (void *)n_net_close, NULL, NULL},
    {"rm_net_resolve", (void *)n_net_resolve, NULL, NULL},
    {"rm_net_ldn_open", (void *)n_net_ldn_open, NULL, NULL},
    {"rm_net_ldn_open_bound", (void *)n_net_ldn_open_bound, "(ii)i", NULL},
    {"rm_net_ldn_send", (void *)n_net_ldn_send, NULL, NULL},
    {"rm_net_ldn_sendto", (void *)n_net_ldn_sendto, NULL, NULL},
    {"rm_net_ldn_recv", (void *)n_net_ldn_recv, NULL, NULL},
    {"rm_net_ldn_recvfrom", (void *)n_net_ldn_recvfrom, "(iiiiii)i", NULL},
    {"rm_net_ldn_close", (void *)n_net_ldn_close, NULL, NULL},
    {"rm_quest_party_v1", (void *)n_quest_party_v1, "(i)i", NULL},
    {"rm_net_ldn_status_v1", (void *)n_net_ldn_status_v1, "(i)i", NULL},
    {"rm_proxy_create", (void *)n_proxy_create, NULL, NULL},
    {"rm_proxy_ready", (void *)n_proxy_ready, NULL, NULL},
    {"rm_proxy_model", (void *)n_proxy_model, NULL, NULL},
    {"rm_proxy_draw", (void *)n_proxy_draw, NULL, NULL},
    {"rm_proxy_destroy", (void *)n_proxy_destroy, NULL, NULL},
    {"rm_call_point", (void *)n_call_point, NULL, NULL},
    {"rm_shader_override", (void *)n_shader_override, NULL, NULL},
    {"rm_shader_patch", (void *)n_shader_patch, NULL, NULL},
    {"rm_shader_clear", (void *)n_shader_clear, NULL, NULL},
    {"rm_touch_button_add", (void *)n_touch_button_add, NULL, NULL},
    {"rm_touch_button_set", (void *)n_touch_button_set, NULL, NULL},
    {"rm_touch_button_remove", (void *)n_touch_button_remove, NULL, NULL},
    {"rm_touch_button_state", (void *)n_touch_button_state, NULL, NULL},
    {"rm_touch_button_state2", (void *)n_touch_button_state2, NULL, NULL},
    {"rm_touch_points", (void *)n_touch_points, NULL, NULL},
    {"rm_touch_events", (void *)n_touch_events, NULL, NULL},
    {"rm_ui_panel_remove", (void *)n_ui_panel_remove, NULL, NULL},
    {"rm_ui_text", (void *)n_ui_text, NULL, NULL},
    {"rm_ui_button", (void *)n_ui_button, NULL, NULL},
    {"rm_ui_checkbox", (void *)n_ui_checkbox, NULL, NULL},
    {"rm_ui_slider", (void *)n_ui_slider, NULL, NULL},
    {"rm_ui_table", (void *)n_ui_table, NULL, NULL},
    {"rm_ui_tree", (void *)n_ui_tree, NULL, NULL},
    {"rm_ui_tree_end", (void *)n_ui_tree_end, NULL, NULL},
    {"rm_romfs_list_count", (void *)n_romfs_list_count, NULL, NULL},
    {"rm_romfs_list_at", (void *)n_romfs_list_at, NULL, NULL},
    {"rm_asset_list_count", (void *)n_asset_list_count, NULL, NULL},
    {"rm_asset_list_at", (void *)n_asset_list_at, NULL, NULL},
    {"rm_data_list_count", (void *)n_data_list_count, NULL, NULL},
    {"rm_data_list_at", (void *)n_data_list_at, NULL, NULL},
    {"rm_save_exists", (void *)n_save_exists, NULL, NULL},
    {"rm_save_read", (void *)n_save_read, NULL, NULL},
    {"rm_save_write", (void *)n_save_write, NULL, NULL},
    {"rm_save_delete", (void *)n_save_delete, NULL, NULL},
    {"rm_data_exists", (void *)n_data_exists, NULL, NULL},
    {"rm_data_read", (void *)n_data_read, NULL, NULL},
    {"rm_data_write", (void *)n_data_write, NULL, NULL},
    {"rm_data_delete", (void *)n_data_delete, NULL, NULL},
    {"rm_register_monsters_v2", (void *)n_register_monsters_v2, "(iii)i", NULL},
    {"rm_monster_world_v1", (void *)n_monster_world_v1, "(i)i", NULL},
    {"rm_monster_observation_v1", (void *)n_monster_observation_v1, "(i)i", NULL},
    {"rm_monster_op_v1", (void *)n_monster_op_v1, "(iii)i", NULL},
    {"rm_monster_action_v1", (void *)n_monster_action_v1, "(i)i", NULL},
    {"rm_monster_action_state_v1", (void *)n_monster_action_state_v1, "(ii)i", NULL},
    {"rm_monster_pose_v1", (void *)n_monster_pose_v1, "(i)i", NULL},
    {"rm_monster_combat_v1", (void *)n_monster_combat_v1, "(i)i", NULL},
    {"rm_monster_trace_v1", (void *)n_monster_trace_v1, "(ii)i", NULL},
    {"rm_monster_cue_v1", (void *)n_monster_cue_v1, "(ff)i", NULL},
    {"rm_monster_spatial_v1", (void *)n_monster_spatial_v1, "(ifi)i", NULL},
    {"rm_guest_arena_stats", (void *)n_guest_arena_stats, "(i)i", NULL},
    {"rm_catalog_v1", (void *)n_catalog_v1, "(i)i", NULL},
    {"rm_pcm_v1", (void *)n_pcm_v1, "(i)i", NULL},
    {"rm_scene_atlas_v1", (void *)n_scene_atlas_v1, "(iiii)i", NULL},
    {"rm_scene_submit_v1", (void *)n_scene_submit_v1, "(iiif)i", NULL},
    {"rm_scene_submit_indexed_v1", (void *)n_scene_submit_indexed_v1, "(iiiiif)i", NULL},
    {"rm_ui_panel_focus", (void *)n_ui_panel_focus, "(ii)i", NULL},
    {"rm_register_controller_v1", (void *)n_register_controller, "(ii)i", NULL},
    {"rm_hud_add", (void *)n_hud_add, "(ii)i", NULL},
    {"rm_hud_image", (void *)n_hud_image, "(iffffffffi)i", NULL},
    {"rm_hud_rect", (void *)n_hud_rect, "(ffffif)i", NULL},
    {"rm_hud_circle", (void *)n_hud_circle, "(fffi)i", NULL},
    {"rm_hud_triangle", (void *)n_hud_triangle, "(ffffffi)i", NULL},
    {"rm_hud_text", (void *)n_hud_text, "(fffiii)i", NULL},
    {"rm_hud_measure", (void *)n_hud_measure, "(fiiii)i", NULL},
    {"rm_config_get_choice", (void *)n_config_get_choice, "(iiii)i", NULL},
    {"rm_api_version", (void *)n_api_version, "()i", NULL},
    {"rm_shared_list_count", (void *)n_shared_list_count, "()i", NULL},
    {"rm_shared_list_at", (void *)n_shared_list_at, "(iii)i", NULL},
    {"rm_register_content", (void *)n_register_content, "(ii)i", NULL},
    {"rm_register_style_module_v1", (void *)n_register_style_module, "(iiii)i", NULL},
    {"rm_forge_content", (void *)n_register_content, "(ii)i", NULL},
    {"rm_shared_set", (void *)n_shared_set, NULL, NULL},
    {"rm_shared_get", (void *)n_shared_get, NULL, NULL},
    {"rm_shared_delete", (void *)n_shared_delete, NULL, NULL},
    {"rm_shared_exists", (void *)n_shared_exists, NULL, NULL},
    {"rm_romfs_exists", (void *)n_romfs_exists, NULL, NULL},
    {"rm_romfs_size", (void *)n_romfs_size, NULL, NULL},
    {"rm_romfs_read", (void *)n_romfs_read, NULL, NULL},
    {"rm_asset_size", (void *)n_asset_size, NULL, NULL},
    {"rm_asset_read", (void *)n_asset_read, NULL, NULL},
    {"rm_ui_texture_file", (void *)n_ui_texture_file, NULL, NULL},
    {"rm_ui_texture_raw", (void *)n_ui_texture_raw, NULL, NULL},
    {"rm_ui_texture_destroy", (void *)n_ui_texture_destroy, NULL, NULL},
    {"rm_ui_font", (void *)n_ui_font, NULL, NULL},
    {"rm_ui_font_builtin", (void *)n_ui_font_builtin, NULL, NULL},
    {"rm_ui_font_memory", (void *)n_ui_font_memory, NULL, NULL},
    {"rm_ui_font_use", (void *)n_ui_font_use, NULL, NULL},
    {"rm_ui_space", (void *)n_ui_space, NULL, NULL},
    {"rm_ui_rect", (void *)n_ui_rect, NULL, NULL},
    {"rm_ui_line", (void *)n_ui_line, NULL, NULL},
    {"rm_ui_text_at", (void *)n_ui_text_at, NULL, NULL},
    {"rm_ui_image", (void *)n_ui_image, NULL, NULL},
    {"rm_ui_image_at", (void *)n_ui_image_at, NULL, NULL},
    {"rm_ui_progress", (void *)n_ui_progress, NULL, NULL},
    {"rm_ui_content_w", (void *)n_ui_content_w, NULL, NULL},
    {"rm_ui_content_h", (void *)n_ui_content_h, NULL, NULL},
    {"rm_ui_input", (void *)n_ui_input, NULL, NULL},
    {"rm_ui_select", (void *)n_ui_select, NULL, NULL},
    {"rm_insn_remove", (void *)n_insn_remove, NULL, NULL},
    {"rm_config_get_bool", (void *)n_config_get_bool, NULL, NULL},
    {"rm_config_get_int", (void *)n_config_get_int, NULL, NULL},
    {"rm_config_get_text", (void *)n_config_get_text, NULL, NULL},
    {"rm_config_get_float", (void *)n_config_get_float, NULL, NULL},
    {"rm_hook_add", (void *)n_hook_add, NULL, NULL},
    {"rm_hook_add_addr", (void *)n_hook_add_addr, NULL, NULL},
    {"rm_style_query_v1", (void *)n_style_query, "(i)i", NULL},
    {"rm_style_filter_v1", (void *)n_style_filter, "(iii)i", NULL},
    {"rm_hook_remove", (void *)n_hook_remove, NULL, NULL},
    {"rm_event_add", (void *)n_event_add, NULL, NULL},
    {"rm_event_remove", (void *)n_event_remove, NULL, NULL},
    {"rm_guest_read_bytes", (void *)n_guest_read_bytes, NULL, NULL},
    {"rm_guest_write_bytes", (void *)n_guest_write_bytes, NULL, NULL},
    {"rm_patch_add", (void *)n_patch_add, NULL, NULL},
    {"rm_patch_remove", (void *)n_patch_remove, NULL, NULL},
    {"rm_call_arg", (void *)n_call_arg, NULL, NULL},
    {"rm_call_set_arg", (void *)n_call_set_arg, NULL, NULL},
    {"rm_call_result", (void *)n_call_result, NULL, NULL},
    {"rm_call_set_result", (void *)n_call_set_result, NULL, NULL},
    {"rm_call_result_r", (void *)n_call_result_r, NULL, NULL},
    {"rm_call_set_result_r", (void *)n_call_set_result_r, NULL, NULL},
    {"rm_call_arg_vfp", (void *)n_call_arg_vfp, NULL, NULL},
    {"rm_call_set_arg_vfp", (void *)n_call_set_arg_vfp, NULL, NULL},
    {"rm_call_result_vfp", (void *)n_call_result_vfp, NULL, NULL},
    {"rm_call_set_result_vfp", (void *)n_call_set_result_vfp, NULL, NULL},
    {"rm_call_next", (void *)n_call_next, NULL, NULL},
    {"rm_call_skip", (void *)n_call_skip, NULL, NULL},
    {"rm_guest_call", (void *)n_guest_call, NULL, NULL},
    {"rm_guest_call8", (void *)n_guest_call8, NULL, NULL},
    {"rm_guest_call_raw", (void *)n_guest_call_raw, NULL, NULL},
    {"rm_call_point_raw", (void *)n_call_point_raw, NULL, NULL},
    {"rm_guest_call_fp", (void *)n_guest_call_fp, NULL, NULL},
    {"rm_hit_detail_v1", (void *)n_hit_detail_v1, "(ii)i", NULL},
    {"rm_hit_context", (void *)n_hit_context, NULL, NULL},
    {"rm_guest_alloc", (void *)n_guest_alloc, NULL, NULL},
    {"rm_guest_free", (void *)n_guest_free, NULL, NULL},
    {"rm_guest_exec", (void *)n_guest_exec, NULL, NULL},
    {"rm_guest_scan", (void *)n_guest_scan, NULL, NULL},
    {"rm_game_base", (void *)n_game_base, NULL, NULL},
    {"rm_mod_version", (void *)n_mod_version, NULL, NULL},
    {"rm_mod_loaded", (void *)n_mod_loaded, NULL, NULL},
    {"rm_capability_version", (void *)n_capability_version, "(i)i", NULL},
    {"rm_capability_flags", (void *)n_capability_flags, "(i)i", NULL},
    {"rm_stage", (void *)n_stage, "()i", NULL},
    {"rm_mod_ready", (void *)n_mod_ready, "(ii)i", NULL},
    {"rm_mod_state", (void *)n_mod_state, "(ii)i", NULL},
    {"rm_point_addr", (void *)n_point_addr, NULL, NULL},
};

int rm_wasm_available(void) { return 1; }

static int wamr_ensure(char *err, size_t errsz) {
    if (g_wamr_ready) return 0;
    RuntimeInitArgs ia;
    memset(&ia, 0, sizeof ia);
    ia.mem_alloc_type = Alloc_With_System_Allocator;
    ia.running_mode = Mode_Interp;
    if (!wasm_runtime_full_init(&ia)) return wasm_err(err, errsz, "WAMR full_init failed");
    // Fast-jit by default when compiled in (eager JIT: WAMR_BUILD_LAZY_JIT=0; the lazy compile threads failed in the
    // game). WAMR is built with HW bound checks off: its SIGSEGV handler replaced the game's own bounds-check handler
    // and hung the game on the first hooked game.update. RM_WASM_INTERP=1 forces the interpreter.
    if (!getenv("RM_WASM_INTERP") && wasm_runtime_is_running_mode_supported(Mode_Fast_JIT))
        wasm_runtime_set_default_running_mode(Mode_Fast_JIT);
    wasm_runtime_init_thread_env();
    g_wamr_ready = 1;
    if (!g_natives_ready) {
        if (!wasm_runtime_register_natives_raw("rm", g_rm_natives, (uint32_t)(sizeof g_rm_natives / sizeof g_rm_natives[0])))
            return wasm_err(err, errsz, "WAMR native registration failed");
        g_natives_ready = 1;
    }
    return 0;
}

// A nested export (including a callback into the same module) has its own diagnostic.
static int wasm_enter(RmWasm *w, wasm_exec_env_t env, wasm_function_inst_t fn,
                      uint32_t argc, uint32_t *argv, const RmHudFrame *hud) {
    RmWasm *prev = g_wasm;
    const RmHudFrame *saved_hud = g_hud;
    RmErrorCapture error, *saved_error = g_registration_error;
    error.text[0] = 0;
    g_wasm = w;
    g_hud = hud;
    g_registration_error = &error;
    int ok = wasm_runtime_call_wasm(env, fn, argc, argv);
    g_registration_error = saved_error;
    g_hud = saved_hud;
    g_wasm = prev;
    return ok;
}

// Optional () -> i32 export. Keep only the offset across guest calls and
// memory.grow. Old hosts need no matching import to load the same module.
static void wasm_camera_init(RmWasm *w) {
    wasm_function_inst_t fn = wasm_runtime_lookup_function(w->inst, "rmod_camera_v1");
    if (!fn || wasm_func_get_param_count(fn, w->inst) ||
        wasm_func_get_result_count(fn, w->inst) != 1) return;
    wasm_valkind_t type;
    wasm_func_get_result_types(fn, w->inst, &type);
    if (type != WASM_I32) return;
    uint32_t argv[4] = {0};
    if (!wasm_enter(w, w->env, fn, 0, argv, NULL)) {
        wasm_runtime_clear_exception(w->inst);
        return;
    }
    if (argv[0] & 7) return;
    const RmCameraV1 *p = wasm_buffer(w, argv[0], sizeof *p);
    if (p && p->size == sizeof *p && p->version == 1 && !rm_host_camera_watch(w->owner))
        w->camera_offset = argv[0];
}

static void wasm_camera_frame(RmWasm *w) {
    RmCameraV1 *p = wasm_buffer(w, w->camera_offset, sizeof *p);
    if (!p || p->size != sizeof *p || p->version != 1) {
        w->camera_offset = 0;
        return;
    }
    RmCameraV1 copy = {.size = sizeof copy, .version = 1};
    rm_host_camera_read(w->owner, &copy);
    memcpy(p, &copy, sizeof copy);
}

int rm_wasm_init(RmMod *mod, char *err, size_t errsz) {
    if (wamr_ensure(err, errsz) != 0) return -1;
    FILE *f = fopen(mod->wasm_path, "rb");
    if (!f) { snprintf(err, errsz, "cannot read %s", mod->wasm_path); return -1; }
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (n <= 0 || n > 8 * 1024 * 1024) { fclose(f); snprintf(err, errsz, "wasm file missing or larger than 8MiB"); return -1; }
    uint8_t *buf = malloc((size_t)n);
    if (!buf || fread(buf, 1, (size_t)n, f) != (size_t)n) { fclose(f); free(buf); snprintf(err, errsz, "cannot read wasm file"); return -1; }
    fclose(f);
    RmWasm *w = calloc(1, sizeof *w);
    if (!w) { free(buf); snprintf(err, errsz, "out of memory"); return -1; }
    w->owner = mod;
    w->init_thread = pthread_self();
    w->gen = ++g_wasm_gen;
    w->raw = buf;
    char e[256] = "";
    w->mod = wasm_runtime_load(buf, (uint32_t)n, e, sizeof e);
    if (!w->mod) { snprintf(err, errsz, "load: %.200s", e); free(buf); free(w); return -1; }
    w->inst = wasm_runtime_instantiate(w->mod, 64 * 1024, 64 * 1024, e, sizeof e);
    if (!w->inst) { wasm_runtime_unload(w->mod); free(buf); snprintf(err, errsz, "instantiate: %.200s", e); free(w); return -1; }
    w->env = wasm_runtime_create_exec_env(w->inst, 64 * 1024);
    if (!w->env) { wasm_runtime_deinstantiate(w->inst); wasm_runtime_unload(w->mod); free(buf); snprintf(err, errsz, "exec env failed"); free(w); return -1; }
    mod->wasm_priv = w;
    wasm_function_inst_t init = wasm_runtime_lookup_function(w->inst, "rmod_init");
    if (!init) { snprintf(err, errsz, "missing export rmod_init"); rm_wasm_close(mod); return -1; }
    uint32_t argv[4] = {0, 0, 0, 0};
    int ok = wasm_enter(w, w->env, init, 0, argv, NULL);
    if (!ok) {
        const char *ex = wasm_runtime_get_exception(w->inst);
        snprintf(err, errsz, "rmod_init trap: %.200s", ex ? ex : "?");
        rm_wasm_close(mod);
        return -1;
    }
    if (argv[0] != 0) { snprintf(err, errsz, "rmod_init returned %u", argv[0]); rm_wasm_close(mod); return -1; }
    return 0;
}

// Optional manifests can select assets (or opt out) based on persisted
// settings. Probe once after apply_config, before the first event.
void rm_wasm_start_services(RmMod *mod) {
    RmWasm *w = mod->wasm_priv;
    if (!w) return;
    fx_init(w);
    wasm_camera_init(w);
}

void rm_wasm_close(RmMod *mod) {
    RmWasm *w = (RmWasm *)mod->wasm_priv;
    if (!w) return;
    rm_script_fx_close(mod);
    if (g_wasm == w) g_wasm = NULL;
    if (w->env) wasm_runtime_destroy_exec_env(w->env);
    if (w->inst) wasm_runtime_deinstantiate(w->inst);
    if (w->mod) wasm_runtime_unload(w->mod);
    free(w->raw);
    free(w);
    mod->wasm_priv = NULL;
}

void *rm_wasm_lookup(RmMod *mod, const char *export_name) {
    RmWasm *w = (RmWasm *)mod->wasm_priv;
    if (!w || !w->inst || !export_name) return NULL;
    return (void *)wasm_runtime_lookup_function(w->inst, export_name);
}

// Exec envs are per thread; cache one per (thread, module instance) instead of creating/destroying on every callback
// (that cost ~1.2 us/call on the game thread). Old envs are left to the thread's lifetime (tiny; modules rarely unload).
static wasm_exec_env_t wasm_env_for(RmWasm *w, char *err, size_t errsz) {
    wasm_runtime_init_thread_env();
    if (pthread_equal(pthread_self(), w->init_thread)) return w->env;
    for (int i = 0; i < t_nenvs; i++)
        if (t_envs[i].gen == w->gen) return t_envs[i].env;
    wasm_exec_env_t env = wasm_runtime_create_exec_env(w->inst, 64 * 1024);
    if (!env) { snprintf(err, errsz, "cannot create per-thread wasm exec env"); return NULL; }
    if (t_nenvs >= t_capenvs) {
        int nc = t_capenvs ? t_capenvs * 2 : 8;
        RmTlsEnv *na = realloc(t_envs, (size_t)nc * sizeof *na);
        if (!na) { snprintf(err, errsz, "out of memory for wasm env cache"); return NULL; }
        t_envs = na;
        t_capenvs = nc;
    }
    t_envs[t_nenvs].env = env;
    t_envs[t_nenvs].gen = w->gen;
    t_nenvs++;
    return env;
}

static int wasm_invoke(RmWasm *w, void *fn, uint32_t argc, uint32_t argv[4], const RmHudFrame *hud,
                       char *err, size_t errsz) {
    if (!w || !fn) return wasm_err(err, errsz, "wasm function missing");
    wasm_exec_env_t env = wasm_env_for(w, err, errsz);
    if (!env) return -1;
    int ok = wasm_enter(w, env, (wasm_function_inst_t)fn, argc, argv, hud);
    if (!ok) {
        const char *ex = wasm_runtime_get_exception(w->inst);
        snprintf(err, errsz, "%.240s", ex ? ex : "trap");
        wasm_runtime_clear_exception(w->inst);
        return -1;
    }
    return 0;
}

static int wasm_call(RmWasm *w, void *fn, uint32_t arg, uint32_t *ret, char *err, size_t errsz) {
    uint32_t argv[4] = {arg};
    if (wasm_invoke(w, fn, 1, argv, NULL, err, errsz)) return -1;
    if (ret) *ret = argv[0];
    return 0;
}

#include "runtime_mod_wasm_effects.inc"

static void wasm_update(const RmHostApi *api, void *user, float dt) {
    (void)api;
    RmWasm *w = user;
    char err[300];
    uint32_t arg;
    memcpy(&arg, &dt, sizeof arg);
    if (wasm_call(w, w->update, arg, NULL, err, sizeof err)) rm_controller_error(w->owner, err);
}
static void wasm_hud(const RmHostApi *api, void *user, const RmHudFrame *frame) {
    (void)api;
    RmWasm *w = user;
    char err[300];
    if (rm_wasm_call_hud(w->owner, w->hud, frame, err, sizeof err)) rm_controller_error(w->owner, err);
}
static int wasm_monster_hook(const RmHostApi *api, void *user, RmMonsterHookV1 *event) {
    (void)api;
    RmWasm *w = user;
    char err[300];
    RmMonsterHookV1 *x = wasm_buffer(w, w->hook_exchange, sizeof *x);
    if (!x) return 0;
    *x = *event;
    uint32_t reply;
    if (wasm_call(w, w->monster_hook, w->hook_exchange, &reply, err, sizeof err)) {
        rm_controller_error(w->owner, err);
        return 0;
    }
    x = wasm_buffer(w, w->hook_exchange, sizeof *x);
    if (!x || reply != 1) return 0;
    memcpy(event->result, x->result, sizeof x->result);
    return 1;
}

static int wasm_think(RmMod *m, const RmMonsterViewV2 *v, RmMonsterControlV2 *out,
                      uint32_t *move, char *err, size_t cap) {
    RmWasm *w = m->wasm_priv;
    RmMonsterExchangeV2 *x = wasm_buffer(w, w->exchange, sizeof *x);
    if (!x) return wasm_err(err, cap, "missing exchange");
    *x = (RmMonsterExchangeV2){.view = *v};
    if (wasm_call(w, w->think, w->exchange, move, err, cap)) return -1;
    // memory.grow can relocate the module during the callback.
    x = wasm_buffer(w, w->exchange, sizeof *x);
    if (!x) return wasm_err(err, cap, "invalid exchange");
    *out = x->control;
    return 0;
}

int rm_wasm_call_hook(RmMod *mod, void *fn, uint32_t call_id, int point_id, char *err, size_t errsz) {
    (void)point_id;
    RmWasm *w = (RmWasm *)mod->wasm_priv;
    if (!w || !fn) { snprintf(err, errsz, "wasm function missing"); return -1; }
    return wasm_call(w, fn, call_id, NULL, err, errsz);
}

int rm_wasm_call_action(RmMod *mod, void *fn, char *err, size_t errsz) {
    uint32_t argv[4] = {0};
    return wasm_invoke(mod->wasm_priv, fn, 0, argv, NULL, err, errsz);
}

int rm_wasm_call_hud(RmMod *mod, void *fn, const RmHudFrame *frame, char *err, size_t errsz) {
    uint32_t argv[4] = {0, 0, frame->menu_open != 0, 0};
    memcpy(&argv[0], &frame->width, sizeof(float));
    memcpy(&argv[1], &frame->height, sizeof(float));
    return wasm_invoke(mod->wasm_priv, fn, 3, argv, frame, err, errsz);
}

int rm_wasm_call_event(RmMod *mod, void *fn, int kind, char *err, size_t errsz) {
    RmWasm *w = (RmWasm *)mod->wasm_priv;
    if (!w || !fn) { snprintf(err, errsz, "wasm function missing"); return -1; }
    if (kind == 1 && w->camera_offset) wasm_camera_frame(w);
    int rc = wasm_call(w, fn, (uint32_t)kind, NULL, err, errsz);
    if (kind != 1 || !w->fx_offset) return rc;
    if (rc) { fx_trap(w); return rc; }
    return fx_flush(w, err, errsz);
}

#else  // !RM_USE_WAMR

int rm_wasm_available(void) { return 0; }
int rm_wasm_init(RmMod *mod, char *err, size_t errsz) { (void)mod; snprintf(err, errsz, "WASM backend not built on this platform (Linux desktop only for now)"); return -1; }
void rm_wasm_start_services(RmMod *mod) { (void)mod; }
void rm_wasm_close(RmMod *mod) { (void)mod; }
void *rm_wasm_lookup(RmMod *mod, const char *n) { (void)mod; (void)n; return NULL; }
int rm_wasm_call_hook(RmMod *mod, void *fn, uint32_t c, int p, char *err, size_t n) { (void)mod; (void)fn; (void)c; (void)p; snprintf(err, n, "WASM backend not built"); return -1; }
int rm_wasm_call_event(RmMod *mod, void *fn, int k, char *err, size_t n) { (void)mod; (void)fn; (void)k; snprintf(err, n, "WASM backend not built"); return -1; }
int rm_wasm_call_action(RmMod *mod, void *fn, char *err, size_t n) { (void)mod; (void)fn; snprintf(err, n, "WASM backend not built"); return -1; }
int rm_wasm_call_hud(RmMod *mod, void *fn, const struct RmHudFrame *frame, char *err, size_t n) {
    (void)frame;
    return rm_wasm_call_action(mod, fn, err, n);
}

#endif
