// Lua backend for Runtime Mods: sandbox, limits and the rm.* API.
// Compiled once per build: desktop default uses LuaJIT (RM_USE_LUAJIT); Android/OHOS/fallback use Lua 5.4.
#define _GNU_SOURCE
#include <ctype.h>
#include <math.h>
#include <float.h>
#include "mod_native.h"
#include "mod_native_proxy.h"
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "platform.h"
#include "runtime_mod_internal.h"
#include "touch_track.h"
#include "runtime_mod_lua.h"
#include "runtime_render_hooks.h"

#ifdef RM_USE_LUAJIT
#include <luajit.h>
#else
#define LUA_USE_POSIX 1
#endif
#include <lua.h>
#include <lauxlib.h>
#include <lualib.h>

#ifdef RM_USE_LUAJIT
#define RM_BACKEND_NAME "luajit"
#ifndef lua_rawlen
#define lua_rawlen(L, i) lua_objlen((L), (i))
#endif
#else
#define RM_BACKEND_NAME "lua54"
#endif

typedef struct {
    size_t used, peak, limit;
} RmLuaAlloc;

typedef struct {
    uint64_t used;
    uint64_t limit;
    uint64_t start_ns;
    uint64_t timeout_ns;
} RmBudget;

typedef struct {
    lua_State *L;
    RmLuaAlloc alloc;
    RmBudget budgets[8];
    int bdepth;
    int jit_on;
    int fx_register;
    int monster_ref, update_ref, hud_ref, hook_ref;
    const RmHudFrame *hud;
    RmMonsterHookV1 *hook;
    const RmMonsterViewV2 *view;
    RmMonsterControlV2 *control;
} RmModLua;

static const char g_rm_mod_key = 0;

static uint64_t now_ns(void) { return plat_now_ns(); }

static RmMod *lua_mod(lua_State *L) {
    lua_pushlightuserdata(L, (void *)&g_rm_mod_key);
    lua_rawget(L, LUA_REGISTRYINDEX);
    RmMod *m = (RmMod *)lua_touserdata(L, -1);
    lua_pop(L, 1);
    return m;
}

static void *rm_alloc(void *ud, void *ptr, size_t osize, size_t nsize) {
    RmLuaAlloc *a = (RmLuaAlloc *)ud;
    size_t old = ptr ? osize : 0;
    if (nsize == 0) {
        if (ptr) {
            if (a->used >= old) a->used -= old;
            else a->used = 0;
            free(ptr);
        }
        return NULL;
    }
    if (nsize > old && a->limit) {
        size_t grow = nsize - old;
        if (grow > a->limit || a->used > a->limit - grow) return NULL;
    }
    void *np = realloc(ptr, nsize);
    if (!np) return NULL;
    a->used = a->used - old + nsize;
    if (a->used > a->peak) a->peak = a->used;
    return np;
}

static void budget_push(RmMod *m) {
    RmModLua *p = (RmModLua *)m->lua_priv;
    if (!p || p->bdepth >= (int)(sizeof p->budgets / sizeof p->budgets[0])) return;
    RmBudget *b = &p->budgets[p->bdepth++];
    b->used = 0;
    b->limit = m->instruction_limit;  // 0: no instruction limit (trust model default)
    b->start_ns = now_ns();
    b->timeout_ns = m->timeout_ms > 0 ? (uint64_t)m->timeout_ms * 1000000ull : 0;  // 0: no timeout
}

static void budget_pop(RmMod *m) {
    RmModLua *p = (RmModLua *)m->lua_priv;
    if (p && p->bdepth > 0) p->bdepth--;
}

static void limit_hook(lua_State *L, lua_Debug *ar) {
    (void)ar;
    RmMod *m = lua_mod(L);
    if (!m || !m->lua_priv) return;
    RmModLua *p = (RmModLua *)m->lua_priv;
    if (p->bdepth <= 0) return;
    RmBudget *b = &p->budgets[p->bdepth - 1];
    b->used += 500;
    if (b->limit && b->used > b->limit) luaL_error(L, "rm: instruction limit exceeded");
    if (b->timeout_ns && now_ns() - b->start_ns > b->timeout_ns) luaL_error(L, "rm: callback timeout (%d ms)", m->timeout_ms);
}

static int lua_panic(lua_State *L) {
    RmMod *m = lua_mod(L);
    const char *msg = lua_tostring(L, -1);
    fprintf(stderr, "[rm] LUA PANIC (%s): %s\n", m ? m->id : "?", msg ? msg : "?");
    fflush(stderr);
    abort();
    return 0;
}

static int api_err(lua_State *L, const char *fmt, ...) {
    char buf[320];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    lua_pushnil(L);
    lua_pushstring(L, buf);
    return 2;
}

static int arg_int(lua_State *L, int idx, lua_Integer *out) {
    int isnum = 0;
    lua_Integer v = lua_tointegerx(L, idx, &isnum);
    if (!isnum) return 0;
    *out = v;
    return 1;
}

static int field_str(lua_State *L, int table, const char *name, char *out, size_t n) {
    lua_getfield(L, table, name);
    const char *v = lua_isstring(L, -1) ? lua_tostring(L, -1) : NULL;
    if (v) snprintf(out, n, "%s", v);
    lua_pop(L, 1);
    return v ? 1 : 0;
}

static void drop_globals(lua_State *L, const char *const *names) {
    for (int i = 0; names[i]; i++) {
        lua_pushnil(L);
        lua_setglobal(L, names[i]);
    }
}

static void *new_userdata0(lua_State *L) {
#ifdef RM_USE_LUAJIT
    return lua_newuserdata(L, 0);
#else
    return lua_newuserdatauv(L, 0, 0);
#endif
}

// ----------------------------------------------------------------------------- rm.* functions

static int l_api_version(lua_State *L) { lua_pushinteger(L, RM_API_VERSION); return 1; }

static int l_log(lua_State *L) {
    RmMod *m = lua_mod(L);
    const char *level = luaL_optstring(L, 1, "info");
    const char *msg = luaL_optstring(L, 2, "");
    char b[520];
    snprintf(b, sizeof b, "%.500s", msg);
    rm_host_log(m, 0, b);
    (void)level;
    return 0;
}

static int l_notify(lua_State *L) {
    RmMod *m = lua_mod(L);
    const char *title = luaL_optstring(L, 1, "");
    const char *text = luaL_optstring(L, 2, "");
    rm_host_notify(m, title, text);
    return 0;
}

static int l_config_get(lua_State *L, int want_kind) {
    RmMod *m = lua_mod(L);
    const char *key = luaL_checkstring(L, 1);
    int kind = 0, b = 0;
    long i = 0;
    double f = 0;
    char s[200] = "";
    if (rm_host_config_get(m, key, &kind, &b, &i, &f, s, sizeof s) != 0 || kind != want_kind)
        return api_err(L, "%s", rm_host_last_error());
    if (kind == 1) lua_pushboolean(L, b);
    else if (kind == 2) lua_pushinteger(L, (lua_Integer)i);
    else if (kind == 5) lua_pushnumber(L, (lua_Number)f);
    else lua_pushstring(L, s);
    return 1;
}
static int l_config_get_bool(lua_State *L) { return l_config_get(L, 1); }
static int l_config_get_int(lua_State *L) { return l_config_get(L, 2); }
static int l_config_get_choice(lua_State *L) { return l_config_get(L, 3); }
static int l_config_get_text(lua_State *L) { return l_config_get(L, 4); }
static int l_config_get_float(lua_State *L) { return l_config_get(L, 5); }

static int nmax(int n, int max) { return n > max ? max : n; }

static int l_setting(lua_State *L, int kind) {
    RmMod *m = lua_mod(L);
    if (lua_type(L, 1) != LUA_TTABLE) return api_err(L, "setting descriptor must be a table");
    RmSettingSpec spec;
    memset(&spec, 0, sizeof spec);
    spec.kind = kind;
    if (!field_str(L, 1, "id", spec.id, sizeof spec.id) || !spec.id[0]) return api_err(L, "setting id required");
    if (strlen(spec.id) > 39 || strchr(spec.id, '=') || strchr(spec.id, '\n')) return api_err(L, "invalid setting id");
    if (!field_str(L, 1, "page", spec.page, sizeof spec.page)) snprintf(spec.page, sizeof spec.page, "mods");
    if (!field_str(L, 1, "key", spec.key, sizeof spec.key)) snprintf(spec.key, sizeof spec.key, "%s", spec.id);
    if (strlen(spec.key) > 63 || strchr(spec.key, '=') || strchr(spec.key, '\n')) return api_err(L, "invalid config key");
    if (!field_str(L, 1, "label", spec.label, sizeof spec.label)) snprintf(spec.label, sizeof spec.label, "%s", spec.id);
    field_str(L, 1, "help", spec.help, sizeof spec.help);
    field_str(L, 1, "label_key", spec.label_key, sizeof spec.label_key);
    field_str(L, 1, "help_key", spec.help_key, sizeof spec.help_key);
    if (kind == RM_SET_BOOL) {
        lua_getfield(L, 1, "default");
        spec.def_bool = lua_isnil(L, -1) ? 1 : lua_toboolean(L, -1);
        lua_pop(L, 1);
    } else if (kind == RM_SET_INT) {
        lua_getfield(L, 1, "default");
        int isnum = 0;
        lua_Integer v = lua_tointegerx(L, -1, &isnum);
        lua_pop(L, 1);
        spec.def_int = isnum ? (long)v : 0;
    } else if (kind == RM_SET_FLOAT) {
        lua_getfield(L, 1, "default");
        spec.def_float = lua_isnumber(L, -1) ? (double)lua_tonumber(L, -1) : 0.0;
        lua_pop(L, 1);
        lua_getfield(L, 1, "min");
        spec.fmin = lua_isnumber(L, -1) ? (double)lua_tonumber(L, -1) : -1000000.0;
        lua_pop(L, 1);
        lua_getfield(L, 1, "max");
        spec.fmax = lua_isnumber(L, -1) ? (double)lua_tonumber(L, -1) : 1000000.0;
        lua_pop(L, 1);
        lua_getfield(L, 1, "step");
        spec.fstep = lua_isnumber(L, -1) && lua_tonumber(L, -1) > 0 ? (double)lua_tonumber(L, -1) : 0.1;
        lua_pop(L, 1);
    } else if (kind == RM_SET_TEXT) {
        field_str(L, 1, "default", spec.def_text, sizeof spec.def_text);
    } else if (kind == RM_SET_ACTION) {
        lua_getfield(L, 1, "fn");
        if (lua_type(L, -1) != LUA_TFUNCTION) { lua_pop(L, 1); return api_err(L, "setting_action needs fn = function() ... end"); }
        lua_pop(L, 1);
        lua_getfield(L, 1, "fn");
        lua_pushvalue(L, -1);
        spec.fn_ref = luaL_ref(L, LUA_REGISTRYINDEX);
        lua_pop(L, 1);
    } else {
        lua_getfield(L, 1, "choices");
        if (!lua_istable(L, -1)) { lua_pop(L, 1); return api_err(L, "choice setting needs choices={...}"); }
        int n = (int)lua_rawlen(L, -1);
        if (n < 1 || n > 8) { lua_pop(L, 1); return api_err(L, "choice setting needs 1..8 choices"); }
        spec.nchoices = n;
        for (int i = 0; i < n; i++) {
            lua_pushinteger(L, i + 1);
            lua_gettable(L, -2);
            const char *v = lua_isstring(L, -1) ? lua_tostring(L, -1) : NULL;
            if (!v || strlen(v) > 63 || strchr(v, '\n')) { lua_pop(L, 2); return api_err(L, "choice %d must be a string", i + 1); }
            snprintf(spec.choices[i], sizeof spec.choices[i], "%s", v);
            lua_pop(L, 1);
        }
        lua_pop(L, 1);
        lua_getfield(L, 1, "choice_keys");
        if (lua_istable(L, -1)) {
            for (int i = 0; i < n; i++) {
                lua_pushinteger(L, i + 1);
                lua_gettable(L, -2);
                const char *v = lua_isstring(L, -1) ? lua_tostring(L, -1) : NULL;
                if (v) snprintf(spec.choice_keys[i], sizeof spec.choice_keys[i], "%s", v);
                lua_pop(L, 1);
            }
        }
        lua_pop(L, 1);
        lua_getfield(L, 1, "default");
        const char *def = lua_isstring(L, -1) ? lua_tostring(L, -1) : NULL;
        if (def) snprintf(spec.def_choice, sizeof spec.def_choice, "%s", def);
        lua_pop(L, 1);
    }
    int slot = 0;
    if (rm_host_setting_add(m, &spec, &slot) != 0) {
        if (spec.fn_ref) luaL_unref(L, LUA_REGISTRYINDEX, spec.fn_ref);
        return api_err(L, "%s", rm_host_last_error());
    }
    lua_pushinteger(L, slot + 1);
    return 1;
}
static int l_scene_environment_version(lua_State *L) { lua_pushinteger(L, 2); return 1; }
static int l_scene_bake_status(lua_State *L) { lua_pushinteger(L,rm_scene_bake_status()); return 1; }
static int l_scene_bake_refresh(lua_State *L) { (void)L; rm_scene_bake_refresh(); return 0; }
static int l_scene_nr_status(lua_State *L) { lua_pushinteger(L, rm_scene_nr_status()); return 1; }
static int l_reset_settings(lua_State *L) { rm_host_reset_settings(lua_mod(L)); return 0; }
static int l_setting_bool(lua_State *L) { return l_setting(L, RM_SET_BOOL); }
static int l_setting_int(lua_State *L) { return l_setting(L, RM_SET_INT); }
static int l_setting_choice(lua_State *L) { return l_setting(L, RM_SET_CHOICE); }
static int l_setting_text(lua_State *L) { return l_setting(L, RM_SET_TEXT); }
static int l_setting_float(lua_State *L) { return l_setting(L, RM_SET_FLOAT); }
static int l_setting_action(lua_State *L) { return l_setting(L, RM_SET_ACTION); }

static int l_setting_locale(lua_State *L) {
    if (rm_host_setting_locale(lua_mod(L), luaL_checkstring(L, 1), luaL_optstring(L, 2, NULL),
                               luaL_optstring(L, 3, NULL))) return api_err(L, "%s", rm_host_last_error());
    lua_pushboolean(L, 1);
    return 1;
}

static int l_hook(lua_State *L) {
    RmMod *m = lua_mod(L);
    if (lua_type(L, 1) != LUA_TSTRING && lua_type(L, 1) != LUA_TNUMBER) return api_err(L, "hook: point name or function address required");
    int is_addr = lua_type(L, 1) == LUA_TNUMBER;
    lua_Integer addr = 0;
    const char *point = NULL;
    if (is_addr) {
        if (!arg_int(L, 1, &addr) || addr < 0x1000 || addr > 0xffffffffLL) return api_err(L, "hook: invalid function address");
    } else point = lua_tostring(L, 1);
    lua_Integer phase, prio = 0, flags = 0;
    if (!arg_int(L, 2, &phase)) return api_err(L, "hook: phase integer required");
    if (!lua_isnil(L, 3) && !arg_int(L, 3, &prio)) return api_err(L, "hook: priority must be integer");
    if (lua_type(L, 4) != LUA_TFUNCTION) return api_err(L, "hook: handler function required");
    if (lua_gettop(L) >= 5 && !lua_isnil(L, 5) && !arg_int(L, 5, &flags)) return api_err(L, "hook: flags must be integer");
    lua_pushvalue(L, 4);
    int ref = luaL_ref(L, LUA_REGISTRYINDEX);
    int handle = 0;
    int rc = is_addr ? rm_host_hook_add_addr(m, (uint32_t)addr, (int)phase, (int)prio, ref, (int)flags, &handle)
                     : rm_host_hook_add(m, point, (int)phase, (int)prio, ref, (int)flags, &handle);
    if (rc != 0) {
        luaL_unref(L, LUA_REGISTRYINDEX, ref);
        return api_err(L, "%s", rm_host_last_error());
    }
    lua_pushinteger(L, handle);
    return 1;
}

static int l_hook_insn(lua_State *L) {
    RmMod *m = lua_mod(L);
    lua_Integer addr, phase = RM_HOOK_BEFORE, prio = 0;
    if (!arg_int(L, 1, &addr) || addr < 0 || addr > 0xffffffffLL) return api_err(L, "hook_insn: invalid address");
    if (lua_gettop(L) >= 2 && !lua_isnil(L, 2) && !arg_int(L, 2, &phase)) return api_err(L, "hook_insn: phase must be integer");
    if (lua_gettop(L) >= 3 && !lua_isnil(L, 3) && !arg_int(L, 3, &prio)) return api_err(L, "hook_insn: priority must be integer");
    if (phase != RM_HOOK_BEFORE && phase != RM_HOOK_AFTER) return api_err(L, "hook_insn: phase must be BEFORE (1) or AFTER (3)");
    if (lua_type(L, 4) != LUA_TFUNCTION) return api_err(L, "hook_insn: handler function required as the 4th argument");
    lua_pushvalue(L, 4);
    int ref = luaL_ref(L, LUA_REGISTRYINDEX);
    int h = 0;
    if (rm_host_insn_add(m, (uint32_t)addr, (int)phase, (int)prio, ref, 0, NULL, NULL, 0, NULL, &h) != 0) {
        luaL_unref(L, LUA_REGISTRYINDEX, ref);
        return api_err(L, "%s", rm_host_last_error());
    }
    lua_pushinteger(L, h);
    return 1;
}
static int l_ui_panel(lua_State *L) {
    RmMod *m = lua_mod(L);
    const char *title = luaL_checkstring(L, 1);
    if (lua_type(L, 2) != LUA_TFUNCTION) return api_err(L, "ui_panel: draw function required");
    lua_pushvalue(L, 2);
    int ref = luaL_ref(L, LUA_REGISTRYINDEX);
    int input = 1, has_pos = 0, has_size = 0;
    float px = 0, py = 0, pw = 0, ph = 0;
    if (lua_gettop(L) >= 3 && lua_type(L, 3) == LUA_TTABLE) {
        lua_getfield(L, 3, "input");
        if (lua_isboolean(L, -1) && !lua_toboolean(L, -1)) input = 0;
        lua_pop(L, 1);
        lua_getfield(L, 3, "hud");
        if (lua_isboolean(L, -1) && lua_toboolean(L, -1)) input = 0;
        lua_pop(L, 1);
        lua_getfield(L, 3, "x");
        if (lua_isnumber(L, -1)) { px = (float)lua_tonumber(L, -1); has_pos = 1; }
        lua_pop(L, 1);
        lua_getfield(L, 3, "y");
        if (lua_isnumber(L, -1)) { py = (float)lua_tonumber(L, -1); has_pos = 1; }
        lua_pop(L, 1);
        lua_getfield(L, 3, "w");
        if (lua_isnumber(L, -1)) { pw = (float)lua_tonumber(L, -1); has_size = 1; }
        lua_pop(L, 1);
        lua_getfield(L, 3, "h");
        if (lua_isnumber(L, -1)) { ph = (float)lua_tonumber(L, -1); has_size = 1; }
        lua_pop(L, 1);
    }
    int h = 0;
    if (rm_host_ui_panel_add_ex(m, title, ref, 0, NULL, NULL, 0, NULL, input, has_pos, px, py, has_size, pw, ph, &h) != 0) {
        luaL_unref(L, LUA_REGISTRYINDEX, ref);
        return api_err(L, "%s", rm_host_last_error());
    }
    lua_pushinteger(L, h);
    return 1;
}
static int l_ui_page(lua_State *L) {
    RmMod *m = lua_mod(L);
    const char *title = luaL_checkstring(L, 1);
    if (lua_type(L, 2) != LUA_TFUNCTION) return api_err(L, "ui_page: draw function required");
    lua_pushvalue(L, 2);
    int ref = luaL_ref(L, LUA_REGISTRYINDEX);
    int h = 0;
    if (rm_host_ui_page_add(m, title, ref, 0, NULL, NULL, 0, NULL, &h) != 0) {
        luaL_unref(L, LUA_REGISTRYINDEX, ref);
        return api_err(L, "%s", rm_host_last_error());
    }
    lua_pushinteger(L, h);
    return 1;
}

static int l_ui_remove(lua_State *L) {
    RmMod *m = lua_mod(L);
    lua_Integer h;
    if (!arg_int(L, 1, &h)) return api_err(L, "ui_remove: handle must be integer");
    if (rm_host_ui_panel_remove(m, (int)h) != 0) return api_err(L, "%s", rm_host_last_error());
    lua_pushboolean(L, 1);
    return 1;
}
static int l_ui_text(lua_State *L) {
    const char *s = luaL_checkstring(L, 1);
    rm_host_ui_text(s);
    return 0;
}
static int l_ui_button(lua_State *L) {
    const char *s = luaL_checkstring(L, 1);
    lua_pushboolean(L, rm_host_ui_button(s) ? 1 : 0);
    return 1;
}
static int l_ui_checkbox(lua_State *L) {
    const char *s = luaL_checkstring(L, 1);
    int v = lua_toboolean(L, 2);
    lua_pushboolean(L, rm_host_ui_checkbox(s, v) ? 1 : 0);
    return 1;
}
static int l_ui_slider(lua_State *L) {
    const char *s = luaL_checkstring(L, 1);
    double v = luaL_optnumber(L, 2, 0), mn = luaL_optnumber(L, 3, 0), mx = luaL_optnumber(L, 4, 1), st = luaL_optnumber(L, 5, 0.1);
    lua_pushnumber(L, (lua_Number)rm_host_ui_slider(s, v, mn, mx, st));
    return 1;
}
static int l_ui_input(lua_State *L) {
    const char *label = luaL_checkstring(L, 1);
    const char *val = luaL_optstring(L, 2, "");
    lua_Integer maxlen = luaL_optinteger(L, 3, 64);
    if (maxlen < 2) maxlen = 2;
    if (maxlen > 255) maxlen = 255;
    char buf[256];
    snprintf(buf, sizeof buf, "%s", val ? val : "");
    rm_host_ui_input(label, buf, (int)maxlen + 1);
    lua_pushstring(L, buf);
    return 1;
}
static int l_ui_select(lua_State *L) {
    const char *label = luaL_checkstring(L, 1);
    const char *opts = luaL_checkstring(L, 2);
    lua_Integer idx = luaL_optinteger(L, 3, 0);
    lua_pushinteger(L, (lua_Integer)rm_host_ui_select(label, opts, (int)idx));
    return 1;
}
static lua_Integer lua_len_compat(lua_State *L, int idx) {
#if LUA_VERSION_NUM >= 502
    return (lua_Integer)lua_rawlen(L, idx);
#else
    return (lua_Integer)lua_objlen(L, idx);
#endif
}
static int l_ui_table(lua_State *L) {
    const char *label = luaL_checkstring(L, 1);
    luaL_checktype(L, 2, LUA_TTABLE);
    luaL_checktype(L, 3, LUA_TTABLE);
    char buf[2048];
    size_t len = 0;
    buf[0] = 0;
    lua_Integer ncols = lua_len_compat(L, 2);
    if (ncols < 1) ncols = 1;
    if (ncols > 8) ncols = 8;
    for (lua_Integer c = 1; c <= ncols && len < sizeof buf - 64; c++) {
        lua_rawgeti(L, 2, c);
        const char *s = lua_tostring(L, -1);
        len += (size_t)snprintf(buf + len, sizeof buf - len, "%s%s", c > 1 ? "|" : "", s ? s : "");
        lua_pop(L, 1);
    }
    lua_Integer nrows = lua_len_compat(L, 3);
    if (nrows > 32) nrows = 32;
    for (lua_Integer r = 1; r <= nrows && len < sizeof buf - 64; r++) {
        len += (size_t)snprintf(buf + len, sizeof buf - len, "\n");
        lua_rawgeti(L, 3, r);
        if (lua_type(L, -1) == LUA_TTABLE) {
            int rt = lua_gettop(L);
            for (lua_Integer c = 1; c <= ncols && len < sizeof buf - 64; c++) {
                lua_rawgeti(L, rt, c);
                const char *s = lua_tostring(L, -1);
                len += (size_t)snprintf(buf + len, sizeof buf - len, "%s%s", c > 1 ? "|" : "", s ? s : "");
                lua_pop(L, 1);
            }
        }
        lua_pop(L, 1);
    }
    lua_pushinteger(L, (lua_Integer)rm_host_ui_table(label, buf));
    return 1;
}
static int l_ui_tree(lua_State *L) {
    const char *label = luaL_checkstring(L, 1);
    lua_pushboolean(L, rm_host_ui_tree(label) ? 1 : 0);
    return 1;
}
static int l_ui_tree_end(lua_State *L) {
    (void)L;
    rm_host_ui_tree_end();
    return 0;
}
static int l_insn_skip(lua_State *L) {
    RmMod *m = lua_mod(L);
    lua_Integer call, npc;
    if (!arg_int(L, 1, &call) || !arg_int(L, 2, &npc)) return api_err(L, "insn_skip: call id and new pc required");
    if (rm_host_insn_skip(m, (long long)call, (uint32_t)npc) != 0) return api_err(L, "%s", rm_host_last_error());
    lua_pushboolean(L, 1);
    return 1;
}
static int l_insn_remove(lua_State *L) {
    RmMod *m = lua_mod(L);
    lua_Integer h;
    if (!arg_int(L, 1, &h)) return api_err(L, "insn_remove: handle must be integer");
    if (rm_host_insn_remove(m, (int)h) != 0) return api_err(L, "%s", rm_host_last_error());
    lua_pushboolean(L, 1);
    return 1;
}
static int l_style_query(lua_State *L) {
    lua_Integer actor;
    if (!arg_int(L, 1, &actor) || actor < 0 || actor > 0xffffffffLL)
        return api_err(L, "style_query: expected guest hunter address");
    lua_pushinteger(L, rm_host_style_query((uint32_t)actor));
    return 1;
}
static int l_style_filter(lua_State *L) {
    lua_Integer handle, id, arg;
    if (!arg_int(L, 1, &handle) || handle < 1 || handle > 0x7fffffff ||
        !arg_int(L, 2, &id) || id < 10 || id > 65535 ||
        !arg_int(L, 3, &arg) || arg < 0 || arg > 3)
        return api_err(L, "style_filter: expected hook handle, style 10..65535 and actor r0..r3");
    if (rm_host_style_filter(lua_mod(L), (int)handle, (uint32_t)id, (uint32_t)arg))
        return api_err(L, "%s", rm_host_last_error());
    lua_pushboolean(L, 1);
    return 1;
}
static int l_hook_remove(lua_State *L) {
    RmMod *m = lua_mod(L);
    lua_Integer handle;
    if (!arg_int(L, 1, &handle)) return api_err(L, "invalid hook handle");
    if (rm_host_hook_remove(m, (int)handle) != 0) return api_err(L, "%s", rm_host_last_error());
    lua_pushboolean(L, 1);
    return 1;
}

static int l_event(lua_State *L) {
    RmMod *m = lua_mod(L);
    if (lua_type(L, 1) != LUA_TSTRING) return api_err(L, "event: name string required");
    const char *name = lua_tostring(L, 1);
    lua_Integer prio = 0;
    int fnidx;
    if (lua_isfunction(L, 2)) fnidx = 2;
    else {
        if (!arg_int(L, 2, &prio) || lua_type(L, 3) != LUA_TFUNCTION) return api_err(L, "event: (name, fn) or (name, priority, fn)");
        fnidx = 3;
    }
    lua_pushvalue(L, fnidx);
    int ref = luaL_ref(L, LUA_REGISTRYINDEX);
    int handle = 0;
    if (rm_host_event_add(m, name, (int)prio, ref, &handle) != 0) {
        luaL_unref(L, LUA_REGISTRYINDEX, ref);
        return api_err(L, "%s", rm_host_last_error());
    }
    lua_pushinteger(L, handle);
    return 1;
}

static int l_event_remove(lua_State *L) {
    RmMod *m = lua_mod(L);
    lua_Integer handle;
    if (!arg_int(L, 1, &handle)) return api_err(L, "invalid event handle");
    if (rm_host_event_remove(m, (int)handle) != 0) return api_err(L, "%s", rm_host_last_error());
    lua_pushboolean(L, 1);
    return 1;
}

static int l_call_arg(lua_State *L) {
    RmMod *m = lua_mod(L);
    lua_Integer id, idx;
    if (!arg_int(L, 1, &id)) return api_err(L, "invalid call handle");
    if (!arg_int(L, 2, &idx) || idx < 0 || idx >= 4 + (lua_Integer)RM_CALL_STACK_ARG_MAX)
        return api_err(L, "argument index out of range (0..%u)", 4u + RM_CALL_STACK_ARG_MAX - 1u);
    uint32_t v = 0;
    if (rm_host_call_arg(m, (long long)id, (int)idx, &v) != 0) return api_err(L, "%s", rm_host_last_error());
    lua_pushinteger(L, (lua_Integer)v);
    return 1;
}

static int l_call_set_arg(lua_State *L) {
    RmMod *m = lua_mod(L);
    lua_Integer id, idx, val;
    if (!arg_int(L, 1, &id)) return api_err(L, "invalid call handle");
    if (!arg_int(L, 2, &idx)) return api_err(L, "argument index required");
    if (!arg_int(L, 3, &val)) return api_err(L, "argument value must be integer");
    if (rm_host_call_set_arg(m, (long long)id, (int)idx, (uint32_t)val) != 0) return api_err(L, "%s", rm_host_last_error());
    lua_pushboolean(L, 1);
    return 1;
}

static int l_call_result(lua_State *L) {
    RmMod *m = lua_mod(L);
    lua_Integer id, idx = 0;
    if (!arg_int(L, 1, &id)) return api_err(L, "invalid call handle");
    if (lua_gettop(L) >= 2 && !lua_isnil(L, 2) && (!arg_int(L, 2, &idx) || idx < 0 || idx > 3))
        return api_err(L, "result index out of range (0..3)");
    uint32_t v = 0;
    if (rm_host_call_result_at(m, (long long)id, (int)idx, &v) != 0) return api_err(L, "%s", rm_host_last_error());
    lua_pushinteger(L, (lua_Integer)v);
    return 1;
}

static int l_call_set_result(lua_State *L) {
    RmMod *m = lua_mod(L);
    lua_Integer id, val, idx = 0;
    if (!arg_int(L, 1, &id)) return api_err(L, "invalid call handle");
    if (!arg_int(L, 2, &val)) return api_err(L, "result must be integer");
    if (lua_gettop(L) >= 3 && !lua_isnil(L, 3) && (!arg_int(L, 3, &idx) || idx < 0 || idx > 3))
        return api_err(L, "result index out of range (0..3)");
    if (rm_host_call_set_result_at(m, (long long)id, (int)idx, (uint32_t)val) != 0)
        return api_err(L, "%s", rm_host_last_error());
    lua_pushboolean(L, 1);
    return 1;
}

// P1 hook frame extensions: raw 32-bit VFP/SIMD words and r1-r3 result access.
static int l_call_arg_vfp(lua_State *L) {
    RmMod *m = lua_mod(L);
    lua_Integer id, idx;
    if (!arg_int(L, 1, &id)) return api_err(L, "invalid call handle");
    if (!arg_int(L, 2, &idx) || idx < 0 || idx > 63) return api_err(L, "VFP index out of range (0..63)");
    uint32_t v = 0;
    if (rm_host_call_arg_vfp(m, (long long)id, (int)idx, &v) != 0) return api_err(L, "%s", rm_host_last_error());
    lua_pushinteger(L, (lua_Integer)v);
    return 1;
}
static int l_call_set_arg_vfp(lua_State *L) {
    RmMod *m = lua_mod(L);
    lua_Integer id, idx, val;
    if (!arg_int(L, 1, &id)) return api_err(L, "invalid call handle");
    if (!arg_int(L, 2, &idx) || idx < 0 || idx > 63) return api_err(L, "VFP index out of range (0..63)");
    if (!arg_int(L, 3, &val)) return api_err(L, "VFP word must be integer");
    if (rm_host_call_set_arg_vfp(m, (long long)id, (int)idx, (uint32_t)val) != 0)
        return api_err(L, "%s", rm_host_last_error());
    lua_pushboolean(L, 1);
    return 1;
}
static int l_call_result_vfp(lua_State *L) {
    RmMod *m = lua_mod(L);
    lua_Integer id, idx;
    if (!arg_int(L, 1, &id)) return api_err(L, "invalid call handle");
    if (!arg_int(L, 2, &idx) || idx < 0 || idx > 63) return api_err(L, "VFP index out of range (0..63)");
    uint32_t v = 0;
    if (rm_host_call_result_vfp(m, (long long)id, (int)idx, &v) != 0) return api_err(L, "%s", rm_host_last_error());
    lua_pushinteger(L, (lua_Integer)v);
    return 1;
}
static int l_call_set_result_vfp(lua_State *L) {
    RmMod *m = lua_mod(L);
    lua_Integer id, idx, val;
    if (!arg_int(L, 1, &id)) return api_err(L, "invalid call handle");
    if (!arg_int(L, 2, &idx) || idx < 0 || idx > 63) return api_err(L, "VFP index out of range (0..63)");
    if (!arg_int(L, 3, &val)) return api_err(L, "VFP word must be integer");
    if (rm_host_call_set_result_vfp(m, (long long)id, (int)idx, (uint32_t)val) != 0)
        return api_err(L, "%s", rm_host_last_error());
    lua_pushboolean(L, 1);
    return 1;
}

static int l_call_next(lua_State *L) {
    RmMod *m = lua_mod(L);
    lua_Integer id;
    if (!arg_int(L, 1, &id)) return api_err(L, "invalid call handle");
    if (rm_host_call_next(m, (long long)id) != 0) return api_err(L, "%s", rm_host_last_error());
    return 0;
}

static int l_call_skip(lua_State *L) {
    RmMod *m = lua_mod(L);
    lua_Integer id, val;
    if (!arg_int(L, 1, &id)) return api_err(L, "invalid call handle");
    if (!arg_int(L, 2, &val)) return api_err(L, "result must be integer");
    if (rm_host_call_skip(m, (long long)id, (uint32_t)val) != 0) return api_err(L, "%s", rm_host_last_error());
    lua_pushboolean(L, 1);
    return 1;
}

typedef struct {
    int has_label, has_buttons, has_x, has_y, has_size, has_opacity, has_visible, has_hit;
    char id[64], label[64], buttons[64];
    float x, y, size, opacity;
    int visible, hit;
} TbFields;
static void tb_fields(lua_State *L, int table, TbFields *f) {
    memset(f, 0, sizeof *f);
    f->x = 0.5f, f->y = 0.5f, f->size = 0.10f, f->opacity = 1.0f, f->visible = 1, f->hit = 1;
    lua_getfield(L, table, "id");
    if (lua_isstring(L, -1)) snprintf(f->id, sizeof f->id, "%.63s", lua_tostring(L, -1));
    lua_pop(L, 1);
    lua_getfield(L, table, "label");
    if (lua_isstring(L, -1)) { f->has_label = 1; snprintf(f->label, sizeof f->label, "%.63s", lua_tostring(L, -1)); }
    lua_pop(L, 1);
    lua_getfield(L, table, "buttons");
    if (lua_isstring(L, -1)) { f->has_buttons = 1; snprintf(f->buttons, sizeof f->buttons, "%.63s", lua_tostring(L, -1)); }
    lua_pop(L, 1);
    lua_getfield(L, table, "x");
    if (lua_isnumber(L, -1)) { f->has_x = 1; f->x = (float)lua_tonumber(L, -1); }
    lua_pop(L, 1);
    lua_getfield(L, table, "y");
    if (lua_isnumber(L, -1)) { f->has_y = 1; f->y = (float)lua_tonumber(L, -1); }
    lua_pop(L, 1);
    lua_getfield(L, table, "size");
    if (lua_isnumber(L, -1)) { f->has_size = 1; f->size = (float)lua_tonumber(L, -1); }
    lua_pop(L, 1);
    lua_getfield(L, table, "opacity");
    if (lua_isnumber(L, -1)) { f->has_opacity = 1; f->opacity = (float)lua_tonumber(L, -1); }
    lua_pop(L, 1);
    lua_getfield(L, table, "visible");
    if (!lua_isnil(L, -1)) { f->has_visible = 1; f->visible = lua_toboolean(L, -1) ? 1 : 0; }
    lua_pop(L, 1);
    lua_getfield(L, table, "hit");
    if (!lua_isnil(L, -1)) { f->has_hit = 1; f->hit = lua_toboolean(L, -1) ? 1 : 0; }
    lua_pop(L, 1);
}
static int l_touch_button_add(lua_State *L) {
    RmMod *m = lua_mod(L);
    if (!lua_istable(L, 1)) return api_err(L, "touch_button_add: spec table required");
    TbFields f;
    tb_fields(L, 1, &f);
    const char *label = f.has_label ? f.label : (f.id[0] ? f.id : "Button");
    int h = rm_host_touch_button_add(m, label, f.buttons, f.x, f.y, f.size, f.opacity, f.visible, f.hit);
    if (h <= 0) return api_err(L, "%s", rm_host_last_error());
    lua_pushinteger(L, (lua_Integer)h);
    return 1;
}
static int l_touch_button_set(lua_State *L) {
    RmMod *m = lua_mod(L);
    lua_Integer handle = luaL_checkinteger(L, 1);
    if (!lua_istable(L, 2)) return api_err(L, "touch_button_set: spec table required");
    TbFields f;
    tb_fields(L, 2, &f);
    if (rm_host_touch_button_set(m, (int)handle, f.has_label, f.label, f.has_buttons, f.buttons, f.has_x, f.x, f.has_y, f.y,
                                 f.has_size, f.size, f.has_opacity, f.opacity, f.has_visible, f.visible, f.has_hit, f.hit) != 0)
        return api_err(L, "%s", rm_host_last_error());
    lua_pushboolean(L, 1);
    return 1;
}
static int l_touch_button_remove(lua_State *L) {
    RmMod *m = lua_mod(L);
    lua_Integer handle = luaL_checkinteger(L, 1);
    if (rm_host_touch_button_remove(m, (int)handle) != 0) return api_err(L, "%s", rm_host_last_error());
    lua_pushboolean(L, 1);
    return 1;
}
static int l_touch_button_state(lua_State *L) {
    RmMod *m = lua_mod(L);
    lua_Integer handle = luaL_checkinteger(L, 1);
    RmTouchButtonView v;
    if (rm_host_touch_button_state(m, (int)handle, &v) != 0) return api_err(L, "%s", rm_host_last_error());
    lua_newtable(L);
    lua_pushboolean(L, v.down); lua_setfield(L, -2, "down");
    lua_pushboolean(L, v.pressed); lua_setfield(L, -2, "pressed");
    lua_pushboolean(L, v.released); lua_setfield(L, -2, "released");
    lua_pushboolean(L, v.canceled); lua_setfield(L, -2, "canceled");
    lua_pushboolean(L, v.visible); lua_setfield(L, -2, "visible");
    lua_pushboolean(L, v.hit); lua_setfield(L, -2, "hit");
    lua_pushboolean(L, v.inside); lua_setfield(L, -2, "inside");
    lua_pushinteger(L, v.pointers); lua_setfield(L, -2, "pointers");
    lua_pushnumber(L, v.cur_x); lua_setfield(L, -2, "x");
    lua_pushnumber(L, v.cur_y); lua_setfield(L, -2, "y");
    lua_pushnumber(L, v.start_x); lua_setfield(L, -2, "start_x");
    lua_pushnumber(L, v.start_y); lua_setfield(L, -2, "start_y");
    lua_pushnumber(L, v.dx); lua_setfield(L, -2, "dx");
    lua_pushnumber(L, v.dy); lua_setfield(L, -2, "dy");
    return 1;
}
static int l_touch_points(lua_State *L) {
    RmTouchPoint pts[TOUCH_TRACK_MAX];
    int n = touch_track_points(pts, (int)TOUCH_TRACK_MAX);
    lua_createtable(L, n, 0);
    for (int i = 0; i < n; i++) {
        lua_createtable(L, 0, 8);
        lua_pushinteger(L, pts[i].id); lua_setfield(L, -2, "id");
        lua_pushstring(L, pts[i].source == TOUCH_SRC_MOUSE ? "mouse" : "touch"); lua_setfield(L, -2, "source");
        lua_pushnumber(L, pts[i].x); lua_setfield(L, -2, "x");
        lua_pushnumber(L, pts[i].y); lua_setfield(L, -2, "y");
        lua_pushnumber(L, pts[i].start_x); lua_setfield(L, -2, "start_x");
        lua_pushnumber(L, pts[i].start_y); lua_setfield(L, -2, "start_y");
        lua_pushnumber(L, pts[i].dx); lua_setfield(L, -2, "dx");
        lua_pushnumber(L, pts[i].dy); lua_setfield(L, -2, "dy");
        lua_rawseti(L, -2, i + 1);
    }
    return 1;
}
static int l_touch_events(lua_State *L) {
    lua_Integer max = lua_isnoneornil(L, 1) ? 32 : luaL_checkinteger(L, 1);
    if (max < 1 || max > (lua_Integer)TOUCH_TRACK_EVENT_MAX) return api_err(L, "touch_events: max must be 1..%d", (int)TOUCH_TRACK_EVENT_MAX);
    RmTouchEvent ev[TOUCH_TRACK_EVENT_MAX];
    int n = touch_track_events(ev, (int)max);
    static const char *const phases[] = {"down", "move", "up", "cancel"};
    lua_createtable(L, n, 0);
    for (int i = 0; i < n; i++) {
        lua_createtable(L, 0, 9);
        lua_pushinteger(L, ev[i].id); lua_setfield(L, -2, "id");
        lua_pushstring(L, ev[i].source == TOUCH_SRC_MOUSE ? "mouse" : "touch"); lua_setfield(L, -2, "source");
        lua_pushstring(L, phases[ev[i].phase >= 0 && ev[i].phase < 4 ? ev[i].phase : 3]); lua_setfield(L, -2, "phase");
        lua_pushnumber(L, ev[i].x); lua_setfield(L, -2, "x");
        lua_pushnumber(L, ev[i].y); lua_setfield(L, -2, "y");
        lua_pushnumber(L, ev[i].start_x); lua_setfield(L, -2, "start_x");
        lua_pushnumber(L, ev[i].start_y); lua_setfield(L, -2, "start_y");
        lua_pushnumber(L, ev[i].dx); lua_setfield(L, -2, "dx");
        lua_pushnumber(L, ev[i].dy); lua_setfield(L, -2, "dy");
        lua_rawseti(L, -2, i + 1);
    }
    return 1;
}
static int l_shader_override(lua_State *L) {
    RmMod *m = lua_mod(L);
    lua_Integer stage = luaL_checkinteger(L, 1);
    lua_Integer code = luaL_checkinteger(L, 2);
    size_t len = 0;
    const char *src = luaL_checklstring(L, 3, &len);
    if (stage < 0 || stage > 5 || code < 0 || code > 0xffffffffLL || len < 1 || len >= 1048576) {
        return api_err(L, "shader_override: stage 0/1/5, code u32, source 1..%d bytes", 1048575);
    }
    int h = rm_host_shader_override(m, (int)stage, (uint32_t)code, src, (int)len);
    if (h <= 0) return api_err(L, "%s", rm_host_last_error());
    lua_pushinteger(L, (lua_Integer)h);
    return 1;
}
static int l_shader_patch(lua_State *L) {
    RmMod *m = lua_mod(L);
    lua_Integer stage = luaL_checkinteger(L, 1);
    lua_Integer code = luaL_checkinteger(L, 2);
    size_t old_len = 0, new_len = 0;
    const char *old_text = luaL_checklstring(L, 3, &old_len);
    const char *new_text = luaL_checklstring(L, 4, &new_len);
    int all = 0;
    if (!lua_isnoneornil(L, 5)) {
        if (!lua_istable(L, 5)) return api_err(L, "shader_patch: opts must be a table");
        lua_getfield(L, 5, "all");
        if (!lua_isnil(L, -1)) all = lua_toboolean(L, -1) ? 1 : 0;
        lua_pop(L, 1);
    }
    if (stage < 0 || stage > 5 || code < 0 || code > 0xffffffffLL) {
        return api_err(L, "shader_patch: stage 0/1/5 and code u32 required");
    }
    int h = rm_host_shader_patch(m, (int)stage, (uint32_t)code, old_text, (int)old_len, new_text, (int)new_len, all);
    if (h <= 0) return api_err(L, "%s", rm_host_last_error());
    lua_pushinteger(L, (lua_Integer)h);
    return 1;
}
static int l_shader_clear(lua_State *L) {
    RmMod *m = lua_mod(L);
    lua_Integer h = luaL_checkinteger(L, 1);
    if (rm_host_shader_clear(m, (int)h) != 0) return api_err(L, "%s", rm_host_last_error());
    lua_pushboolean(L, 1);
    return 1;
}
static int l_call_point(lua_State *L) {
    RmMod *m = lua_mod(L);
    const char *name = luaL_checkstring(L, 1);
    uint32_t args[8];
    int nargs = 0;
    if (!lua_isnoneornil(L, 2)) {
        if (!lua_istable(L, 2)) return api_err(L, "call_point: args must be a table of 0..8 integers");
        lua_Integer n = (lua_Integer)lua_rawlen(L, 2);
        if (n < 0 || n > 8) return api_err(L, "call_point: at most 8 arguments");
        for (lua_Integer i = 1; i <= n; i++) {
            lua_rawgeti(L, 2, i);
            args[i - 1] = (uint32_t)luaL_checkinteger(L, -1);
            lua_pop(L, 1);
        }
        nargs = (int)n;
    }
    int original = 1;
    if (!lua_isnoneornil(L, 3)) {
        if (!lua_istable(L, 3)) return api_err(L, "call_point: opts must be a table");
        lua_getfield(L, 3, "original");
        if (!lua_isnil(L, -1)) original = lua_toboolean(L, -1) ? 1 : 0;
        lua_pop(L, 1);
    }
    uint32_t out = 0;
    if (rm_host_call_point(m, name, args, nargs, original, &out) != 0) return api_err(L, "%s", rm_host_last_error());
    lua_pushinteger(L, (lua_Integer)out);
    return 1;
}

// ---- raw full-frame guest call: rm.guest_call_raw(addr, frame[, opts]) / rm.call_point_raw(name, frame[, opts]) --
typedef struct {
    uint32_t r[4];
    uint32_t *stack;
    uint32_t stack_words;
    uint32_t v[RM_GUEST_RAW_VFP_WORDS];
    int original, have_original;
} LuaRawFrame;

static void raw_frame_free(LuaRawFrame *f) {
    free(f->stack);
    f->stack = NULL;
    f->stack_words = 0;
}

// frame = { r = {r0,r1,r2,r3}, stack = {word0,...}, v = {raw 32-bit VFP words},
//           f = {s0_float, s1_float, ...}, d = {d0_double, d1_double, ...}, original = bool }
// `v` is applied first, then `f` (s0..s63) and `d` (d0..d31) override the corresponding raw words. Tables are keyed
// by 1-based indices (r[1] = r0, stack[1] = word at SP+0, v[1] = s0, f[1] = s0, d[1] = d0); sparse tables work
// (e.g. v = {[33] = word}, d = {[3] = 8.25}), missing entries are 0. Numeric non-integer keys are rejected.
static int raw_table_max_key(lua_State *L, const char *what, lua_Integer max, char *err, size_t errsz, lua_Integer *out) {
    lua_Integer m = 0;
    lua_pushnil(L);
    while (lua_next(L, -2)) {
        lua_Integer k;
        if (!arg_int(L, -2, &k) || k < 1 || k > max) {
            lua_pop(L, 2);
            snprintf(err, errsz, "frame.%s keys must be integers 1..%lld", what, (long long)max);
            return -1;
        }
        if (k > m) m = k;
        lua_pop(L, 1);
    }
    *out = m;
    return 0;
}

static int raw_frame_parse(lua_State *L, int tidx, LuaRawFrame *f, char *err, size_t errsz) {
    memset(f, 0, sizeof *f);
    if (lua_isnoneornil(L, tidx)) return 0;
    if (!lua_istable(L, tidx)) { snprintf(err, errsz, "frame must be a table"); return -1; }
    lua_Integer k;
    // r: r0..r3 (keys 1..4)
    lua_getfield(L, tidx, "r");
    if (!lua_isnil(L, -1)) {
        if (!lua_istable(L, -1)) { lua_pop(L, 1); snprintf(err, errsz, "frame.r must be a table of 0..4 integers"); return -1; }
        lua_pushnil(L);
        while (lua_next(L, -2)) {
            if (!arg_int(L, -2, &k) || k < 1 || k > 4) {
                lua_pop(L, 3);
                snprintf(err, errsz, "frame.r keys must be integers 1..4 (r0-r3)");
                return -1;
            }
            lua_Integer v;
            if (!arg_int(L, -1, &v)) { lua_pop(L, 3); snprintf(err, errsz, "frame.r[%d] must be integer", (int)k); return -1; }
            f->r[k - 1] = (uint32_t)v;
            lua_pop(L, 1);
        }
    }
    lua_pop(L, 1);
    // stack: stack words at SP+0.. (keys 1..RM_GUEST_RAW_MAX_STACK_WORDS; sparse keys allocate up to the max key)
    lua_getfield(L, tidx, "stack");
    if (!lua_isnil(L, -1)) {
        if (!lua_istable(L, -1)) {
            lua_pop(L, 1);
            snprintf(err, errsz, "frame.stack must be a table of 0..%u integers", RM_GUEST_RAW_MAX_STACK_WORDS);
            return -1;
        }
        lua_Integer maxk = 0;
        if (raw_table_max_key(L, "stack", (lua_Integer)RM_GUEST_RAW_MAX_STACK_WORDS, err, errsz, &maxk) != 0) {
            lua_pop(L, 1);
            return -1;
        }
        if (maxk > 0) {
            f->stack = calloc((size_t)maxk, sizeof *f->stack);
            if (!f->stack) { lua_pop(L, 1); snprintf(err, errsz, "out of memory for frame.stack"); return -1; }
            f->stack_words = (uint32_t)maxk;
        }
        lua_pushnil(L);
        while (lua_next(L, -2)) {
            if (!arg_int(L, -2, &k) || k < 1) { lua_pop(L, 3); snprintf(err, errsz, "frame.stack keys must be positive integers"); return -1; }
            lua_Integer v;
            if (!arg_int(L, -1, &v)) { lua_pop(L, 3); snprintf(err, errsz, "frame.stack[%d] must be integer", (int)k); return -1; }
            f->stack[k - 1] = (uint32_t)v;
            lua_pop(L, 1);
        }
    }
    lua_pop(L, 1);
    // v: raw 32-bit VFP/SIMD words (keys 1..64 = s0..s63)
    lua_getfield(L, tidx, "v");
    if (!lua_isnil(L, -1)) {
        if (!lua_istable(L, -1)) { lua_pop(L, 1); snprintf(err, errsz, "frame.v must be a table of 0..64 raw 32-bit words"); return -1; }
        lua_pushnil(L);
        while (lua_next(L, -2)) {
            if (!arg_int(L, -2, &k) || k < 1 || k > (lua_Integer)RM_GUEST_RAW_VFP_WORDS) {
                lua_pop(L, 3);
                snprintf(err, errsz, "frame.v keys must be integers 1..%u (s0-s63)", RM_GUEST_RAW_VFP_WORDS);
                return -1;
            }
            lua_Integer v;
            if (!arg_int(L, -1, &v)) { lua_pop(L, 3); snprintf(err, errsz, "frame.v[%d] must be a 32-bit integer word", (int)k); return -1; }
            f->v[k - 1] = (uint32_t)v;
            lua_pop(L, 1);
        }
    }
    lua_pop(L, 1);
    // f: floats mapped to s0..s63 (IEEE-754 binary32 words), overriding v
    lua_getfield(L, tidx, "f");
    if (!lua_isnil(L, -1)) {
        if (!lua_istable(L, -1)) { lua_pop(L, 1); snprintf(err, errsz, "frame.f must be a table of 0..64 numbers (s0-s63)"); return -1; }
        lua_pushnil(L);
        while (lua_next(L, -2)) {
            if (!arg_int(L, -2, &k) || k < 1 || k > (lua_Integer)RM_GUEST_RAW_VFP_WORDS) {
                lua_pop(L, 3);
                snprintf(err, errsz, "frame.f keys must be integers 1..%u (s0-s63)", RM_GUEST_RAW_VFP_WORDS);
                return -1;
            }
            if (!lua_isnumber(L, -1)) { lua_pop(L, 3); snprintf(err, errsz, "frame.f[%d] must be a number", (int)k); return -1; }
            float fv = (float)lua_tonumber(L, -1);
            memcpy(&f->v[k - 1], &fv, sizeof fv);
            lua_pop(L, 1);
        }
    }
    lua_pop(L, 1);
    // d: doubles mapped to d0..d31 (two little-endian words per double), overriding v/f
    lua_getfield(L, tidx, "d");
    if (!lua_isnil(L, -1)) {
        if (!lua_istable(L, -1)) { lua_pop(L, 1); snprintf(err, errsz, "frame.d must be a table of 0..32 numbers (d0-d31)"); return -1; }
        lua_pushnil(L);
        while (lua_next(L, -2)) {
            if (!arg_int(L, -2, &k) || k < 1 || k > (lua_Integer)(RM_GUEST_RAW_VFP_WORDS / 2)) {
                lua_pop(L, 3);
                snprintf(err, errsz, "frame.d keys must be integers 1..%u (d0-d31)", RM_GUEST_RAW_VFP_WORDS / 2);
                return -1;
            }
            if (!lua_isnumber(L, -1)) { lua_pop(L, 3); snprintf(err, errsz, "frame.d[%d] must be a number", (int)k); return -1; }
            double dv = (double)lua_tonumber(L, -1);
            uint32_t w[2];
            memcpy(w, &dv, sizeof w);
            f->v[2 * (size_t)(k - 1)] = w[0];
            f->v[2 * (size_t)(k - 1) + 1] = w[1];
            lua_pop(L, 1);
        }
    }
    lua_pop(L, 1);
    lua_getfield(L, tidx, "original");
    if (!lua_isnil(L, -1)) {
        f->original = lua_toboolean(L, -1) ? 1 : 0;
        f->have_original = 1;
    }
    lua_pop(L, 1);
    return 0;
}

// Shared runner for rm.guest_call_raw / rm.call_point_raw. Returns 1 value (result table) or nil, err.
static int raw_call_exec(lua_State *L, RmMod *m, uint32_t addr, int frame_idx, int opts_idx, int default_original) {
    LuaRawFrame f;
    char err[180];
    if (raw_frame_parse(L, frame_idx, &f, err, sizeof err) != 0) { raw_frame_free(&f); return api_err(L, "%s", err); }
    int original = default_original;
    if (f.have_original) original = f.original;
    if (!lua_isnoneornil(L, opts_idx)) {
        if (!lua_istable(L, opts_idx)) { raw_frame_free(&f); return api_err(L, "opts must be a table"); }
        lua_getfield(L, opts_idx, "original");
        if (!lua_isnil(L, -1)) original = lua_toboolean(L, -1) ? 1 : 0;
        lua_pop(L, 1);
    }
    RmGuestCallRawV1 in;
    memset(&in, 0, sizeof in);
    in.size = (uint32_t)sizeof in;
    in.version = RM_GUEST_RAW_VERSION;
    in.flags = original ? RM_GUEST_RAW_ORIGINAL : 0;
    in.addr = addr;
    memcpy(in.r, f.r, sizeof in.r);
    in.stack_words = f.stack_words;
    in.stack = f.stack;
    memcpy(in.v, f.v, sizeof in.v);
    RmGuestResultRawV1 out;
    memset(&out, 0, sizeof out);
    out.size = (uint32_t)sizeof out;
    out.version = RM_GUEST_RAW_VERSION;
    int rc = rm_host_guest_call_raw(m, &in, &out);
    raw_frame_free(&f);
    if (rc != 0) return api_err(L, "%s", rm_host_last_error());
    lua_createtable(L, 0, 4);
    lua_createtable(L, 4, 0);
    for (int i = 0; i < 4; i++) { lua_pushinteger(L, (lua_Integer)out.r[i]); lua_rawseti(L, -2, i + 1); }
    lua_setfield(L, -2, "r");
    lua_pushinteger(L, (lua_Integer)out.r12);
    lua_setfield(L, -2, "r12");
    lua_pushinteger(L, (lua_Integer)out.fpscr);
    lua_setfield(L, -2, "fpscr");
    lua_createtable(L, (int)RM_GUEST_RAW_VFP_WORDS, 0);
    for (uint32_t i = 0; i < RM_GUEST_RAW_VFP_WORDS; i++) {
        lua_pushinteger(L, (lua_Integer)out.v[i]);
        lua_rawseti(L, -2, (int)i + 1);
    }
    lua_setfield(L, -2, "v");
    return 1;
}

static int l_guest_call_raw(lua_State *L) {
    RmMod *m = lua_mod(L);
    lua_Integer addr;
    if (!arg_int(L, 1, &addr) || addr < 0 || addr > 0xffffffffLL)
        return api_err(L, "guest_call_raw: invalid guest address");
    return raw_call_exec(L, m, (uint32_t)addr, 2, 3, 0);
}

static int l_call_point_raw(lua_State *L) {
    RmMod *m = lua_mod(L);
    if (lua_type(L, 1) != LUA_TSTRING) return api_err(L, "call_point_raw: named point required");
    const char *name = lua_tostring(L, 1);
    uint32_t addr = rm_host_point_addr(name);
    if (!addr) return api_err(L, "call_point_raw: unknown named point '%s'", name ? name : "?");
    return raw_call_exec(L, m, addr, 2, 3, 1);
}

static int l_guest_read_u32(lua_State *L) {
    RmMod *m = lua_mod(L);
    lua_Integer addr;
    if (!arg_int(L, 1, &addr) || addr < 0 || addr > 0xfffffffcLL) return api_err(L, "invalid guest address");
    uint32_t v = 0;
    if (rm_host_guest_read32(m, (uint32_t)addr, &v) != 0) return api_err(L, "%s", rm_host_last_error());
    lua_pushinteger(L, (lua_Integer)v);
    return 1;
}

static int l_guest_write_u32(lua_State *L) {
    RmMod *m = lua_mod(L);
    lua_Integer addr, val;
    if (!arg_int(L, 1, &addr) || addr < 0 || addr > 0xfffffffcLL) return api_err(L, "invalid guest address");
    if (!arg_int(L, 2, &val)) return api_err(L, "value must be integer");
    if (rm_host_guest_write32(m, (uint32_t)addr, (uint32_t)val) != 0) return api_err(L, "%s", rm_host_last_error());
    lua_pushboolean(L, 1);
    return 1;
}

static int l_game_base(lua_State *L) {
    lua_pushinteger(L, (lua_Integer)rm_host_game_base());
    return 1;
}

static int l_point_addr(lua_State *L) {
    const char *name = luaL_checkstring(L, 1);
    uint32_t a = rm_host_point_addr(name);
    if (!a) { lua_pushnil(L); return 1; }
    lua_pushinteger(L, (lua_Integer)a);
    return 1;
}

static int l_guest_call(lua_State *L) {
    RmMod *m = lua_mod(L);
    lua_Integer addr;
    if (!arg_int(L, 1, &addr) || addr < 0 || addr > 0xffffffffLL) return api_err(L, "guest_call: invalid guest address");
    int nargs = lua_gettop(L) - 1;
    if (nargs < 0) nargs = 0;
    if (nargs > 8) return api_err(L, "guest_call: at most 8 arguments (r0..r3 + 4 stack words)");
    uint32_t args[8] = {0};
    for (int i = 0; i < nargs; i++) {
        lua_Integer v;
        if (!arg_int(L, 2 + i, &v)) return api_err(L, "guest_call: argument %d must be integer", i);
        args[i] = (uint32_t)v;
    }
    uint32_t out = 0;
    if (rm_host_guest_call(m, (uint32_t)addr, args, nargs, &out) != 0) return api_err(L, "%s", rm_host_last_error());
    lua_pushinteger(L, (lua_Integer)out);
    return 1;
}

static int l_guest_alloc(lua_State *L) {
    RmMod *m = lua_mod(L);
    lua_Integer size = 0;
    if (!arg_int(L, 1, &size) || size < 1 || size > 16 * 1024 * 1024) return api_err(L, "guest_alloc: size 1..16MiB required");
    uint32_t a = rm_host_guest_alloc(m, (uint32_t)size);
    if (!a) return api_err(L, "%s", rm_host_last_error());
    lua_pushinteger(L, (lua_Integer)a);
    return 1;
}
static int l_guest_free(lua_State *L) {
    RmMod *m = lua_mod(L);
    lua_Integer addr = 0;
    if (!arg_int(L, 1, &addr) || addr < 0 || addr > 0xffffffffLL) return api_err(L, "guest_free: invalid guest address");
    if (rm_host_guest_free(m, (uint32_t)addr) != 0) return api_err(L, "%s", rm_host_last_error());
    lua_pushboolean(L, 1);
    return 1;
}
static int l_guest_exec(lua_State *L) {
    RmMod *m = lua_mod(L);
    lua_Integer addr = 0;
    if (!arg_int(L, 1, &addr) || addr < 0 || addr > 0xffffffffLL) return api_err(L, "guest_exec: invalid guest address");
    int nargs = lua_gettop(L) - 1;
    if (nargs > 8) return api_err(L, "guest_exec: at most 8 arguments (r0..r3 + 4 stack words)");
    uint32_t args[8] = {0};
    for (int i = 0; i < nargs; i++) {
        lua_Integer v;
        if (!arg_int(L, 2 + i, &v)) return api_err(L, "guest_exec: argument %d must be integer", i);
        args[i] = (uint32_t)v;
    }
    uint32_t out = 0;
    if (rm_host_guest_exec(m, (uint32_t)addr, args, nargs, &out) != 0) return api_err(L, "%s", rm_host_last_error());
    lua_pushinteger(L, (lua_Integer)out);
    return 1;
}

static int l_asset_read(lua_State *L) {
    RmMod *m = lua_mod(L);
    const char *path = luaL_checkstring(L, 1);
    void *buf = NULL; int len = 0;
    if (rm_host_asset_read(m, path, &buf, &len) != 0) return api_err(L, "%s", rm_host_last_error());
    lua_pushlstring(L, (const char *)buf, (size_t)len);
    rm_host_asset_free(buf);
    return 1;
}
static int l_romfs_read(lua_State *L) {
    const char *path = luaL_checkstring(L, 1);
    lua_Integer max = luaL_optinteger(L, 2, 8 * 1024 * 1024);
    void *buf = NULL; int len = 0;
    if (rm_host_romfs_read(path, &buf, &len, (int)max) != 0) return api_err(L, "%s", rm_host_last_error());
    lua_pushlstring(L, (const char *)buf, (size_t)len);
    rm_host_asset_free(buf);
    return 1;
}
static int l_romfs_exists(lua_State *L) {
    lua_pushboolean(L, rm_host_romfs_exists(luaL_checkstring(L, 1)) != 0);
    return 1;
}

static int l_save_read(lua_State *L) {
    const char *rel = luaL_checkstring(L, 1);
    lua_Integer max = luaL_optinteger(L, 2, 8 * 1024 * 1024);
    void *buf = NULL; int len = 0;
    if (rm_host_save_read(rel, &buf, &len, (int)max) != 0) return api_err(L, "%s", rm_host_last_error());
    lua_pushlstring(L, (const char *)buf, (size_t)len);
    rm_host_asset_free(buf);
    return 1;
}
static int l_save_exists(lua_State *L) {
    lua_pushboolean(L, rm_host_save_exists(luaL_checkstring(L, 1)) != 0);
    return 1;
}

static int l_save_write(lua_State *L) {
    const char *rel = luaL_checkstring(L, 1);
    size_t len = 0; const char *data = luaL_checklstring(L, 2, &len);
    if (rm_host_save_write(rel, data, (int)len) != 0) return api_err(L, "%s", rm_host_last_error());
    lua_pushboolean(L, 1); return 1;
}
static int l_save_tx_begin(lua_State *L) {
    if (rm_host_save_tx_begin() != 0) return api_err(L, "%s", rm_host_last_error());
    lua_pushboolean(L, 1); return 1;
}
static int l_save_tx_write(lua_State *L) {
    const char *rel = luaL_checkstring(L, 1);
    size_t len = 0; const char *data = luaL_checklstring(L, 2, &len);
    if (rm_host_save_tx_write(rel, data, (int)len) != 0) return api_err(L, "%s", rm_host_last_error());
    lua_pushboolean(L, 1); return 1;
}
static int l_save_tx_delete(lua_State *L) {
    if (rm_host_save_tx_delete(luaL_checkstring(L, 1)) != 0) return api_err(L, "%s", rm_host_last_error());
    lua_pushboolean(L, 1); return 1;
}
static int l_save_tx_commit(lua_State *L) {
    if (rm_host_save_tx_commit() != 0) return api_err(L, "%s", rm_host_last_error());
    lua_pushboolean(L, 1); return 1;
}
static int l_save_tx_discard(lua_State *L) {
    if (rm_host_save_tx_discard() != 0) return api_err(L, "%s", rm_host_last_error());
    lua_pushboolean(L, 1); return 1;
}
static int l_save_tx_status(lua_State *L) {
    lua_pushinteger(L, rm_host_save_tx_status()); return 1;
}
static int l_save_tx_recover(lua_State *L) {
    if (rm_host_save_tx_recover() != 0) return api_err(L, "%s", rm_host_last_error());
    lua_pushboolean(L, 1); return 1;
}

static int l_save_delete(lua_State *L) {
    if (rm_host_save_delete(luaL_checkstring(L, 1)) != 0) return api_err(L, "%s", rm_host_last_error());
    lua_pushboolean(L, 1); return 1;
}
static int l_data_read(lua_State *L) {
    RmMod *m = lua_mod(L);
    const char *rel = luaL_checkstring(L, 1);
    lua_Integer max = luaL_optinteger(L, 2, 8 * 1024 * 1024);
    void *buf = NULL; int len = 0;
    if (rm_host_data_read(m, rel, &buf, &len, (int)max) != 0) return api_err(L, "%s", rm_host_last_error());
    lua_pushlstring(L, (const char *)buf, (size_t)len);
    rm_host_asset_free(buf);
    return 1;
}
static int l_data_write(lua_State *L) {
    RmMod *m = lua_mod(L);
    const char *rel = luaL_checkstring(L, 1);
    size_t len = 0; const char *data = luaL_checklstring(L, 2, &len);
    if (rm_host_data_write(m, rel, data, (int)len) != 0) return api_err(L, "%s", rm_host_last_error());
    lua_pushboolean(L, 1); return 1;
}
static int l_data_delete(lua_State *L) {
    RmMod *m = lua_mod(L);
    if (rm_host_data_delete(m, luaL_checkstring(L, 1)) != 0) return api_err(L, "%s", rm_host_last_error());
    lua_pushboolean(L, 1); return 1;
}
static int l_data_exists(lua_State *L) {
    RmMod *m = lua_mod(L);
    lua_pushboolean(L, rm_host_data_exists(m, luaL_checkstring(L, 1)) != 0); return 1;
}

static int l_romfs_list(lua_State *L) {
    const char *dir = luaL_optstring(L, 1, "");
    int offset = (int)luaL_optinteger(L, 2, 0);
    int max = (int)luaL_optinteger(L, 3, 256);
    if (offset < 0) offset = 0;
    if (max < 0) max = 0;
    if (max > 4096) max = 4096;
    int n = rm_host_romfs_list_count(dir);
    lua_createtable(L, max, 0);
    char buf[256];
    int k = 0;
    for (int i = offset; i < n && k < max; i++)
        if (rm_host_romfs_list_at(dir, i, buf, (int)sizeof buf)) { lua_pushstring(L, buf); lua_rawseti(L, -2, ++k); }
    return 1;
}
static int l_asset_list(lua_State *L) {
    RmMod *m = lua_mod(L);
    const char *dir = luaL_optstring(L, 1, "");
    int offset = (int)luaL_optinteger(L, 2, 0);
    int max = (int)luaL_optinteger(L, 3, 256);
    if (offset < 0) offset = 0;
    if (max < 0) max = 0;
    if (max > 4096) max = 4096;
    int n = rm_host_asset_list_count(m, dir);
    lua_createtable(L, max, 0);
    char buf[256];
    int k = 0;
    for (int i = offset; i < n && k < max; i++)
        if (rm_host_asset_list_at(m, dir, i, buf, (int)sizeof buf)) { lua_pushstring(L, buf); lua_rawseti(L, -2, ++k); }
    return 1;
}
static int l_data_list(lua_State *L) {
    RmMod *m = lua_mod(L);
    const char *dir = luaL_optstring(L, 1, "");
    int offset = (int)luaL_optinteger(L, 2, 0);
    int max = (int)luaL_optinteger(L, 3, 256);
    if (offset < 0) offset = 0;
    if (max < 0) max = 0;
    if (max > 4096) max = 4096;
    int n = rm_host_data_list_count(m, dir);
    lua_createtable(L, max, 0);
    char buf[256];
    int k = 0;
    for (int i = offset; i < n && k < max; i++)
        if (rm_host_data_list_at(m, dir, i, buf, (int)sizeof buf)) { lua_pushstring(L, buf); lua_rawseti(L, -2, ++k); }
    return 1;
}

static int l_shared_set(lua_State *L) {
    RmMod *m = lua_mod(L);
    const char *key = luaL_checkstring(L, 1);
    size_t len = 0; const char *v = luaL_checklstring(L, 2, &len);
    if (rm_host_shared_set(m, key, v, (int)len) != 0) return api_err(L, "%s", rm_host_last_error());
    lua_pushboolean(L, 1); return 1;
}
static int l_shared_get(lua_State *L) {
    RmMod *m = lua_mod(L);
    const char *key = luaL_checkstring(L, 1);
    void *buf = NULL; int len = 0;
    if (rm_host_shared_get(m, key, &buf, &len) != 0) { lua_pushnil(L); lua_pushstring(L, rm_host_last_error()); return 2; }
    lua_pushlstring(L, (const char *)buf, (size_t)len);
    rm_host_asset_free(buf);
    return 1;
}
static int l_shared_delete(lua_State *L) {
    if (rm_host_shared_delete(lua_mod(L), luaL_checkstring(L, 1)) != 0) return api_err(L, "%s", rm_host_last_error());
    lua_pushboolean(L, 1); return 1;
}
static int l_shared_exists(lua_State *L) {
    lua_pushboolean(L, rm_host_shared_exists(lua_mod(L), luaL_checkstring(L, 1)) != 0); return 1;
}
static int l_shared_keys(lua_State *L) {
    RmMod *m = lua_mod(L);
    int n = rm_host_shared_list_count(m);
    lua_createtable(L, n, 0);
    for (int i = 0; i < n; i++) { lua_pushstring(L, rm_host_shared_list_at(m, i)); lua_rawseti(L, -2, i + 1); }
    return 1;
}

static int l_ui_texture(lua_State *L) {
    RmMod *m = lua_mod(L);
    const char *path = luaL_checkstring(L, 1);
    int t = rm_host_ui_texture_file(m, path);
    if (!t) return api_err(L, "%s", rm_host_last_error());
    lua_pushinteger(L, (lua_Integer)t);
    return 1;
}
static int l_ui_texture_raw(lua_State *L) {
    size_t len = 0;
    const char *rgba = luaL_checklstring(L, 1, &len);
    lua_Integer w = luaL_checkinteger(L, 2), h = luaL_checkinteger(L, 3);
    if (w < 1 || h < 1 || w > 2048 || h > 2048 || len != (size_t)w * (size_t)h * 4)
        return api_err(L, "ui_texture_raw: need w*h*4 bytes (RGBA8, 1..2048)");
    int t = rm_host_ui_texture_raw(rgba, (int)w, (int)h);
    if (!t) return api_err(L, "%s", rm_host_last_error());
    lua_pushinteger(L, (lua_Integer)t);
    return 1;
}
static int l_ui_texture_destroy(lua_State *L) {
    lua_Integer h = luaL_checkinteger(L, 1);
    rm_host_ui_texture_destroy((int)h);
    lua_pushboolean(L, 1);
    return 1;
}
static int l_ui_font(lua_State *L) {
    RmMod *m = lua_mod(L);
    const char *src = luaL_checkstring(L, 1);
    double size = luaL_optnumber(L, 2, 0);
    int h = src[0] == '@' ? rm_host_ui_font_load_builtin(m, src, (float)size)
                          : rm_host_ui_font_load_file(m, src, (float)size);
    if (h <= 0) return api_err(L, "%s", rm_host_last_error());
    lua_pushinteger(L, (lua_Integer)h);
    return 1;
}
static int l_ui_font_raw(lua_State *L) {
    RmMod *m = lua_mod(L);
    size_t len = 0;
    const char *data = luaL_checklstring(L, 1, &len);
    double size = luaL_optnumber(L, 2, 0);
    if (len > 0xffffffffu) return api_err(L, "ui_font_raw: font too large");
    int h = rm_host_ui_font_load_mem(m, data, (uint32_t)len, (float)size);
    if (h <= 0) return api_err(L, "%s", rm_host_last_error());
    lua_pushinteger(L, (lua_Integer)h);
    return 1;
}
static int l_ui_font_use(lua_State *L) {
    RmMod *m = lua_mod(L);
    lua_Integer h = luaL_optinteger(L, 1, 0);
    if (h < 0 || h > 1000000) return api_err(L, "ui_font_use: invalid font handle");
    if (rm_host_ui_font_use(m, (int)h) != 0) return api_err(L, "%s", rm_host_last_error());
    lua_pushboolean(L, 1);
    return 1;
}
static int l_ui_image(lua_State *L) {
    int handle = (int)luaL_checkinteger(L, 1);
    double w = luaL_optnumber(L, 2, 0), h = luaL_optnumber(L, 3, 0);
    rm_host_ui_image(handle, (float)w, (float)h);
    return 0;
}
static int l_ui_image_at(lua_State *L) {
    int handle = (int)luaL_checkinteger(L, 1);
    double x = luaL_optnumber(L, 2, 0), y = luaL_optnumber(L, 3, 0), w = luaL_optnumber(L, 4, 0), h = luaL_optnumber(L, 5, 0);
    rm_host_ui_image_at(handle, (float)x, (float)y, (float)w, (float)h);
    return 0;
}
static int l_ui_space(lua_State *L) {
    rm_host_ui_space((float)luaL_optnumber(L, 1, 0));
    return 0;
}
static int l_ui_rect(lua_State *L) {
    double x = luaL_optnumber(L, 1, 0), y = luaL_optnumber(L, 2, 0), w = luaL_optnumber(L, 3, 0), h = luaL_optnumber(L, 4, 0);
    lua_Integer c = luaL_optinteger(L, 5, 0xFFFFFFFFLL);
    rm_host_ui_rect((float)x, (float)y, (float)w, (float)h, (uint32_t)c);
    return 0;
}
static int l_ui_line(lua_State *L) {
    double x1 = luaL_optnumber(L, 1, 0), y1 = luaL_optnumber(L, 2, 0), x2 = luaL_optnumber(L, 3, 0), y2 = luaL_optnumber(L, 4, 0);
    double th = luaL_optnumber(L, 5, 1);
    lua_Integer c = luaL_optinteger(L, 6, 0xFFFFFFFFLL);
    rm_host_ui_line((float)x1, (float)y1, (float)x2, (float)y2, (float)th, (uint32_t)c);
    return 0;
}
static int l_ui_text_at(lua_State *L) {
    double x = luaL_optnumber(L, 1, 0), y = luaL_optnumber(L, 2, 0);
    const char *s = luaL_optstring(L, 3, "");
    lua_Integer c = luaL_optinteger(L, 4, 0xFFFFFFFFLL);
    rm_host_ui_text_at((float)x, (float)y, s, (uint32_t)c);
    return 0;
}
static int l_ui_progress(lua_State *L) {
    double x = luaL_optnumber(L, 1, 0), y = luaL_optnumber(L, 2, 0), w = luaL_optnumber(L, 3, 0), h = luaL_optnumber(L, 4, 8);
    double frac = luaL_optnumber(L, 5, 0);
    lua_Integer fg = luaL_optinteger(L, 6, 0xFFFFFFFFLL), bg = luaL_optinteger(L, 7, 0x333333FFLL);
    rm_host_ui_progress((float)x, (float)y, (float)w, (float)h, (float)frac, (uint32_t)fg, (uint32_t)bg);
    return 0;
}
static int l_ui_content_w(lua_State *L) { lua_pushnumber(L, (lua_Number)rm_host_ui_content_w()); return 1; }
static int l_ui_content_h(lua_State *L) { lua_pushnumber(L, (lua_Number)rm_host_ui_content_h()); return 1; }

// ---- P4.3 input (Forge forge_input_* parity starter) ------------------------------------------------------------
static int input_arg_code(lua_State *L, int idx, int *code) {
    if (lua_isnumber(L, idx)) {
        lua_Integer v = lua_tointeger(L, idx);
        if (v < 0 || v > 0x7fffffff) return 0;
        *code = (int)v;
        return 1;
    }
    const char *name = lua_tostring(L, idx);
    if (!name) return 0;
    *code = rm_host_input_code(name);
    return *code != 0;
}
// P5: rm.guest_call_fp(addr [, {ints={...}, floats={...}, doubles={...}}]) -> r0, f0, d0
static int l_guest_call_fp(lua_State *L) {
    RmMod *m = lua_mod(L);
    lua_Integer a = 0;
    if (!arg_int(L, 1, &a) || a < 0) return api_err(L, "guest_call_fp: address required");
    uint32_t ints[8]; float fl[16]; double db[8];
    int ni = 0, nf = 0, nd = 0;
    if (lua_gettop(L) >= 2 && lua_type(L, 2) == LUA_TTABLE) {
        lua_getfield(L, 2, "ints");
        if (lua_type(L, -1) == LUA_TTABLE) {
            for (int i = 0; i < 8; i++) {
                lua_rawgeti(L, -1, i + 1);
                if (lua_isnumber(L, -1)) ints[ni++] = (uint32_t)lua_tointeger(L, -1);
                lua_pop(L, 1);
                if (lua_isnil(L, -1)) break;
            }
            lua_pop(L, 1);
        } else lua_pop(L, 1);
        lua_getfield(L, 2, "floats");
        if (lua_type(L, -1) == LUA_TTABLE) {
            for (int i = 0; i < 16; i++) {
                lua_rawgeti(L, -1, i + 1);
                if (lua_isnumber(L, -1)) fl[nf++] = (float)lua_tonumber(L, -1);
                lua_pop(L, 1);
                if (lua_isnil(L, -1)) break;
            }
            lua_pop(L, 1);
        } else lua_pop(L, 1);
        lua_getfield(L, 2, "doubles");
        if (lua_type(L, -1) == LUA_TTABLE) {
            for (int i = 0; i < 8; i++) {
                lua_rawgeti(L, -1, i + 1);
                if (lua_isnumber(L, -1)) db[nd++] = (double)lua_tonumber(L, -1);
                lua_pop(L, 1);
                if (lua_isnil(L, -1)) break;
            }
            lua_pop(L, 1);
        } else lua_pop(L, 1);
    }
    uint32_t r0 = 0; float f0 = 0; double d0 = 0;
    if (rm_host_guest_call_fp(m, (uint32_t)a, ints, ni, fl, nf, db, nd, &r0, &f0, &d0) != 0) return api_err(L, "%s", rm_host_last_error());
    lua_pushinteger(L, (lua_Integer)r0);
    lua_pushnumber(L, (lua_Number)f0);
    lua_pushnumber(L, (lua_Number)d0);
    return 3;
}

static int l_hit_context(lua_State *L) {
    RmMod *m = lua_mod(L);
    lua_Integer id;
    if (!arg_int(L, 1, &id)) return api_err(L, "hit_context: invalid call handle");
    RmHitInfo h;
    RmHitDetailV1 d = {.size = sizeof d, .version = 1};
    if (rm_host_hit_context(m, (long long)id, &h, &d) != 0) return api_err(L, "%s", rm_host_last_error());
    lua_newtable(L);
#define RM_HF(name, val) do { lua_pushinteger(L, (lua_Integer)(val)); lua_setfield(L, -2, name); } while (0)
    RM_HF("settle_id", h.settle_id);
    RM_HF("attack_instance_id", h.attack_instance_id);
    RM_HF("hit_index", h.hit_index);
    RM_HF("contact_tick", h.contact_tick);
    RM_HF("settle_tick", h.settle_tick);
    RM_HF("attacker", h.attacker);
    lua_pushboolean(L, h.attacker_is_player != 0); lua_setfield(L, -2, "attacker_is_player");
    lua_pushboolean(L, h.is_local != 0); lua_setfield(L, -2, "is_local");
    RM_HF("attacker_slot", (lua_Integer)h.attacker_slot);
    RM_HF("target", h.target);
    RM_HF("target_id", h.target_id);
    RM_HF("part", h.part);
    RM_HF("damage", h.damage);
    RM_HF("kind", h.kind);
    lua_pushboolean(L, h.hp_known != 0); lua_setfield(L, -2, "hp_known");
    if (h.hp_known || h.hp_confirmed) { RM_HF("hp_before", h.hp_before); RM_HF("hp_after", h.hp_after); RM_HF("hp_loss", h.hp_loss); }
    else { lua_pushnil(L); lua_setfield(L, -2, "hp_before"); lua_pushnil(L); lua_setfield(L, -2, "hp_after"); lua_pushnil(L); lua_setfield(L, -2, "hp_loss"); }
    lua_pushboolean(L, h.hp_confirmed != 0); lua_setfield(L, -2, "hp_confirmed");
    lua_pushboolean(L, h.settled != 0); lua_setfield(L, -2, "settled");
    lua_pushboolean(L, h.positive != 0); lua_setfield(L, -2, "positive");
    lua_pushboolean(L, h.aggregate != 0); lua_setfield(L, -2, "aggregate");
    RM_HF("pending_count", h.pending_count);
    lua_pushboolean(L, h.pending != 0); lua_setfield(L, -2, "pending");
    RM_HF("attack", h.attack);
    RM_HF("attack_number", h.attack_number);
    RM_HF("attack_kind", h.attack_kind);
    RM_HF("attack_type", h.attack_type);
    RM_HF("attack_shooter", h.attack_shooter);
    RM_HF("motion_value", (lua_Integer)h.motion_value);
    lua_pushstring(L, h.attribution == 1 ? "matched" : h.attribution == 2 ? "ambiguous" : "unknown");
    lua_setfield(L, -2, "attribution");
    if (d.flags & RM_HIT_MOTION) {
        RM_HF("motion_id", d.motion_id);
        lua_pushnumber(L, d.motion_frame); lua_setfield(L, -2, "motion_frame");
    }
    if (d.flags & RM_HIT_ZONE) RM_HF("hitzone", d.hitzone);
    if (d.flags & RM_HIT_TARGET) RM_HF("target_kind", d.target_kind);
    if (d.flags & RM_HIT_POSITION) {
        lua_createtable(L, 3, 0);
        for (int i = 0; i < 3; i++) { lua_pushnumber(L, d.world_pos[i]); lua_rawseti(L, -2, i+1); }
        lua_setfield(L, -2, "world_pos");
    }
#undef RM_HF
    return 1;
}

static int l_input_down(lua_State *L) {
    int code = 0;
    if (!input_arg_code(L, 1, &code)) return api_err(L, "input_down: unknown input name (e.g. 'Space', 'Mouse Left', 'Pad A')");
    lua_pushboolean(L, rm_host_input_down(code) != 0);
    return 1;
}
static int l_input_pressed(lua_State *L) {
    int code = 0;
    if (!input_arg_code(L, 1, &code)) return api_err(L, "input_pressed: unknown input name");
    lua_pushboolean(L, rm_host_input_pressed(code) != 0);
    return 1;
}
static int l_input_released(lua_State *L) {
    int code = 0;
    if (!input_arg_code(L, 1, &code)) return api_err(L, "input_released: unknown input name");
    lua_pushboolean(L, rm_host_input_released(code) != 0);
    return 1;
}
static int l_input_mouse(lua_State *L) {
    float x = 0, y = 0, dx = 0, dy = 0; uint32_t buttons = 0; int inside = 0;
    rm_host_input_mouse(&x, &y, &buttons, &inside, &dx, &dy);
    lua_newtable(L);
    lua_pushnumber(L, (lua_Number)x); lua_setfield(L, -2, "x");
    lua_pushnumber(L, (lua_Number)y); lua_setfield(L, -2, "y");
    lua_pushinteger(L, (lua_Integer)buttons); lua_setfield(L, -2, "buttons");
    lua_pushboolean(L, inside); lua_setfield(L, -2, "inside");
    lua_pushnumber(L, (lua_Number)dx); lua_setfield(L, -2, "dx");
    lua_pushnumber(L, (lua_Number)dy); lua_setfield(L, -2, "dy");
    return 1;
}
static int l_input_mouse_free(lua_State *L) {
    if (lua_gettop(L) >= 1 && !lua_isnil(L, 1)) rm_host_input_mouse_free(lua_toboolean(L, 1) ? 1 : 0);
    lua_pushboolean(L, rm_host_input_mouse_free_state() != 0);
    return 1;
}
static const char *const RM_BIND_ROWS[] = {
    "MoveUp", "MoveDown", "MoveLeft", "MoveRight", "Walk",
    "A", "B", "X", "Y", "L", "R", "ZL", "ZR", "Plus", "Minus",
    "DpadUp", "DpadDown", "DpadLeft", "DpadRight", "LStick", "RStick", "ItemLeft", "ItemRight",
};
static int l_keybind_rows(lua_State *L) {
    lua_createtable(L, (int)(sizeof RM_BIND_ROWS / sizeof *RM_BIND_ROWS), 0);
    for (size_t i = 0; i < sizeof RM_BIND_ROWS / sizeof *RM_BIND_ROWS; i++) {
        lua_pushstring(L, RM_BIND_ROWS[i]);
        lua_rawseti(L, -2, (lua_Integer)(i + 1));
    }
    return 1;
}
static int l_keybind_get(lua_State *L) {
    const char *row = luaL_checkstring(L, 1);
    char buf[160];
    int rc = rm_host_keybind_get(row, buf, (int)sizeof buf);
    if (rc < 0) { lua_pushnil(L); return api_err(L, "keybind_get: unknown bind row '%s'", row); }
    lua_pushstring(L, buf);
    return 1;
}
static int l_keybind_mod(lua_State *L) {
    const char *row = luaL_checkstring(L, 1);
    char buf[160];
    int rc = rm_host_keybind_mod(row, buf, (int)sizeof buf);
    if (rc < 0) { lua_pushnil(L); return api_err(L, "keybind_mod: unknown bind row '%s'", row); }
    if (rc == 0) { lua_pushnil(L); return 1; }
    lua_pushstring(L, buf);
    return 1;
}
static int l_keybind_set(lua_State *L) {
    const char *row = luaL_checkstring(L, 1);
    const char *text = lua_isnoneornil(L, 2) ? NULL : luaL_checkstring(L, 2);
    int rc = rm_host_keybind_set(row, text);
    if (rc < 0) { lua_pushnil(L); return api_err(L, "keybind_set: unknown bind row '%s'", row); }
    if (rc == 0) { lua_pushnil(L); return api_err(L, "keybind_set: invalid keys (up to two names, e.g. 'Q, Mouse 4'; 'None'; not chat/pause/Forge keys)"); }
    lua_pushboolean(L, 1);
    return 1;
}

static int l_input_sticks(lua_State *L) {
    float lx = 0, ly = 0, rx = 0, ry = 0;
    rm_host_input_sticks(&lx, &ly, &rx, &ry);
    lua_newtable(L);
    lua_pushnumber(L, (lua_Number)lx); lua_setfield(L, -2, "lx");
    lua_pushnumber(L, (lua_Number)ly); lua_setfield(L, -2, "ly");
    lua_pushnumber(L, (lua_Number)rx); lua_setfield(L, -2, "rx");
    lua_pushnumber(L, (lua_Number)ry); lua_setfield(L, -2, "ry");
    return 1;
}
static int l_input_touch(lua_State *L) {
    float x = 0, y = 0;
    if (!rm_host_input_touch(&x, &y)) { lua_pushnil(L); return 1; }
    lua_pushnumber(L, (lua_Number)x);
    lua_pushnumber(L, (lua_Number)y);
    return 2;
}

static int l_input_key_pressed(lua_State *L) {
    char buf[64];
    if (!rm_host_input_key_pressed(buf, (int)sizeof buf)) { lua_pushnil(L); return 1; }
    lua_pushstring(L, buf);
    return 1;
}

// ---- P4.3 networking (Forge forge_socket_* parity starter; TCP + UDP; non-blocking with timeouts) --------------
static int l_net_tcp_connect(lua_State *L) {
    const char *host = luaL_checkstring(L, 1);
    lua_Integer port = luaL_checkinteger(L, 2);
    lua_Integer to = luaL_optinteger(L, 3, 3000);
    int h = rm_host_net_tcp_connect(host, (int)port, (int)to);
    if (!h) return api_err(L, "%s", rm_host_last_error());
    lua_pushinteger(L, (lua_Integer)h);
    return 1;
}
static int l_net_tcp_listen(lua_State *L) {
    lua_Integer port = luaL_optinteger(L, 1, 0);
    int bound = 0;
    int h = rm_host_net_tcp_listen((int)port, &bound);
    if (!h) return api_err(L, "%s", rm_host_last_error());
    lua_pushinteger(L, (lua_Integer)h);
    lua_pushinteger(L, (lua_Integer)bound);
    return 2;
}
static int l_net_accept(lua_State *L) {
    lua_Integer handle = luaL_checkinteger(L, 1);
    lua_Integer to = luaL_optinteger(L, 2, 0);
    int c = rm_host_net_accept((int)handle, (int)to);
    if (c > 0) { lua_pushinteger(L, (lua_Integer)c); return 1; }
    if (c == 0) { lua_pushnil(L); lua_pushliteral(L, "timeout"); return 2; }
    return api_err(L, "%s", rm_host_last_error());
}
static int l_net_send(lua_State *L) {
    lua_Integer handle = luaL_checkinteger(L, 1);
    size_t len = 0;
    const char *data = luaL_checklstring(L, 2, &len);
    int n = rm_host_net_send((int)handle, data, (int)len);
    if (n < 0) return api_err(L, "%s", rm_host_last_error());
    lua_pushinteger(L, (lua_Integer)n);
    return 1;
}
static int l_net_recv(lua_State *L) {
    lua_Integer handle = luaL_checkinteger(L, 1);
    lua_Integer max = luaL_optinteger(L, 2, 4096);
    lua_Integer to = luaL_optinteger(L, 3, 0);
    if (max < 1 || max > 1024 * 1024) return api_err(L, "net_recv: max 1..1048576 bytes");
    char stackbuf[8192];
    char *buf = max <= (lua_Integer)sizeof stackbuf ? stackbuf : malloc((size_t)max);
    if (!buf) return api_err(L, "net_recv: out of memory");
    int n = rm_host_net_recv((int)handle, buf, (int)max, (int)to);
    int nret = 1;
    if (n > 0) lua_pushlstring(L, buf, (size_t)n);
    else if (n == 0) { lua_pushnil(L); lua_pushliteral(L, "timeout"); nret = 2; }
    else if (n == -1) { lua_pushnil(L); lua_pushliteral(L, "closed"); nret = 2; }
    else { lua_pushnil(L); lua_pushstring(L, rm_host_last_error()); nret = 2; }
    if (buf != stackbuf) free(buf);
    return nret;
}
static int l_net_udp_open(lua_State *L) {
    lua_Integer port = luaL_optinteger(L, 1, 0);
    int bound = 0;
    int h = rm_host_net_udp_open((int)port, &bound);
    if (!h) return api_err(L, "%s", rm_host_last_error());
    lua_pushinteger(L, (lua_Integer)h);
    lua_pushinteger(L, (lua_Integer)bound);
    return 2;
}
static int l_net_sendto(lua_State *L) {
    lua_Integer handle = luaL_checkinteger(L, 1);
    const char *host = luaL_checkstring(L, 2);
    lua_Integer port = luaL_checkinteger(L, 3);
    size_t len = 0;
    const char *data = luaL_checklstring(L, 4, &len);
    int n = rm_host_net_sendto((int)handle, host, (int)port, data, (int)len);
    if (n < 0) return api_err(L, "%s", rm_host_last_error());
    lua_pushinteger(L, (lua_Integer)n);
    return 1;
}
static int l_net_recvfrom(lua_State *L) {
    lua_Integer handle = luaL_checkinteger(L, 1);
    lua_Integer max = luaL_optinteger(L, 2, 4096);
    lua_Integer to = luaL_optinteger(L, 3, 0);
    if (max < 1 || max > 1024 * 1024) return api_err(L, "net_recvfrom: max 1..1048576 bytes");
    char *buf = malloc((size_t)max);
    if (!buf) return api_err(L, "net_recvfrom: out of memory");
    char host[64] = "";
    int port = 0;
    int n = rm_host_net_recvfrom((int)handle, buf, (int)max, (int)to, host, (int)sizeof host, &port);
    if (n > 0) {
        lua_pushlstring(L, buf, (size_t)n);
        lua_pushstring(L, host);
        lua_pushinteger(L, (lua_Integer)port);
        free(buf);
        return 3;
    }
    free(buf);
    if (n == 0) { lua_pushnil(L); lua_pushliteral(L, "timeout"); return 2; }
    lua_pushnil(L);
    lua_pushstring(L, rm_host_last_error());
    return 2;
}
static int l_net_close(lua_State *L) {
    rm_host_net_close((int)luaL_checkinteger(L, 1));
    lua_pushboolean(L, 1);
    return 1;
}
static int l_quest_party(lua_State *L) {
    RmQuestPartyV1 s = {.size = sizeof s};
    int rc = rm_host_quest_party(lua_mod(L), &s);
    if (rc < 0) return api_err(L, "%s", rm_host_last_error());
    if (rc > 0) { lua_pushnil(L); return 1; }
    lua_createtable(L, 0, 5);
    lua_pushinteger(L, s.quest_id); lua_setfield(L, -2, "quest_id");
    lua_pushinteger(L, s.local_seat); lua_setfield(L, -2, "local_seat");
    lua_pushinteger(L, s.connected_mask); lua_setfield(L, -2, "connected_mask");
    lua_pushinteger(L, s.ready_mask); lua_setfield(L, -2, "ready_mask");
    lua_createtable(L, 4, 0);
    for (unsigned i = 0; i < 4; i++) {
        const RmQuestMemberV1 *m = &s.members[i];
        lua_createtable(L, 0, 5);
        lua_pushinteger(L, m->member_id); lua_setfield(L, -2, "member_id");
        lua_pushinteger(L, m->actor); lua_setfield(L, -2, "actor");
        lua_pushinteger(L, m->weapon); lua_setfield(L, -2, "weapon");
        lua_pushinteger(L, m->area); lua_setfield(L, -2, "area");
        lua_pushboolean(L, m->alive); lua_setfield(L, -2, "alive");
        lua_rawseti(L, -2, (int)i + 1);
    }
    lua_setfield(L, -2, "members");
    return 1;
}

static int l_net_ldn_status(lua_State *L) {
    RmNetLdnStatusV1 s = {.size = sizeof s};
    if (rm_host_net_ldn_status(lua_mod(L), &s)) return api_err(L, "%s", rm_host_last_error());
    lua_createtable(L, 0, 3);
    lua_pushboolean(L, s.connected); lua_setfield(L, -2, "connected");
    lua_pushboolean(L, s.lag_compensation); lua_setfield(L, -2, "lag_compensation");
    lua_pushstring(L, s.local_ip); lua_setfield(L, -2, "local_ip");
    return 1;
}
static int l_net_ldn_open(lua_State *L) {
    RmMod *m = lua_mod(L);
    lua_Integer port = luaL_optinteger(L, 1, 0);
    if (port < 0 || port > 65535) return api_err(L, "net_ldn_open: port 0..65535 required");
    int bound = 0;
    int h = rm_host_net_ldn_open(m, (int)port, &bound);
    if (h <= 0) return api_err(L, "%s", rm_host_last_error());
    lua_pushinteger(L, (lua_Integer)h);
    lua_pushinteger(L, (lua_Integer)bound);
    return 2;
}
static int l_net_ldn_send(lua_State *L) {
    RmMod *m = lua_mod(L);
    lua_Integer h = luaL_checkinteger(L, 1);
    size_t len = 0;
    const char *data = luaL_checklstring(L, 2, &len);
    if (len > 65504) return api_err(L, "net_ldn_send: up to 65504 bytes");
    int n = rm_host_net_ldn_send(m, (int)h, data, (int)len);
    if (n < 0) return api_err(L, "%s", rm_host_last_error());
    lua_pushinteger(L, (lua_Integer)n);
    return 1;
}
static int l_net_ldn_sendto(lua_State *L) {
    RmMod *m = lua_mod(L);
    lua_Integer h = luaL_checkinteger(L, 1);
    const char *ip = luaL_checkstring(L, 2);
    lua_Integer port = luaL_checkinteger(L, 3);
    size_t len = 0;
    const char *data = luaL_checklstring(L, 4, &len);
    if (len > 65504 || port < 1 || port > 65535) return api_err(L, "net_ldn_sendto: up to 65504 bytes and port 1..65535");
    int n = rm_host_net_ldn_sendto(m, (int)h, ip, (int)port, data, (int)len);
    if (n < 0) return api_err(L, "%s", rm_host_last_error());
    lua_pushinteger(L, (lua_Integer)n);
    return 1;
}
static int l_net_ldn_recv(lua_State *L) {
    RmMod *m = lua_mod(L);
    lua_Integer h = luaL_checkinteger(L, 1);
    lua_Integer max = luaL_optinteger(L, 2, 8192);
    if (max < 1 || max > 65535) return api_err(L, "net_ldn_recv: max 1..65535 bytes");
    char *buf = malloc((size_t)max);
    if (!buf) return api_err(L, "net_ldn_recv: out of memory");
    char ip[64] = "";
    int port = 0;
    int n = rm_host_net_ldn_recv(m, (int)h, buf, (int)max, ip, (int)sizeof ip, &port);
    if (n >= 0) {
        lua_pushlstring(L, buf, (size_t)n);
        lua_pushstring(L, ip);
        lua_pushinteger(L, (lua_Integer)port);
        free(buf);
        return 3;
    }
    free(buf);
    if (n == -1) { lua_pushnil(L); return 1; }  // no datagram queued
    lua_pushnil(L);
    lua_pushstring(L, rm_host_last_error());
    return 2;
}
static int l_net_ldn_close(lua_State *L) {
    RmMod *m = lua_mod(L);
    lua_Integer h = luaL_checkinteger(L, 1);
    if (rm_host_net_ldn_close(m, (int)h) != 0) return api_err(L, "%s", rm_host_last_error());
    lua_pushboolean(L, 1);
    return 1;
}
static int l_proxy_create(lua_State *L) {
    RmMod *m = lua_mod(L);
    const char *name = luaL_checkstring(L, 1);
    RmProxyDepSpec deps[RM_PROXY_MAX_DEPS];
    int ndeps = 0;
    uint32_t type = 0;
    if (!lua_isnoneornil(L, 2)) {
        if (!lua_istable(L, 2)) return api_err(L, "proxy_create: opts must be a table");
        lua_getfield(L, 2, "type");
        if (!lua_isnil(L, -1)) type = (uint32_t)luaL_checkinteger(L, -1);
        lua_pop(L, 1);
        lua_getfield(L, 2, "deps");
        if (!lua_isnil(L, -1)) {
            if (!lua_istable(L, -1)) { lua_pop(L, 1); return api_err(L, "proxy_create: opts.deps must be a list"); }
            lua_Integer n = (lua_Integer)lua_rawlen(L, -1);
            if (n < 0 || n > RM_PROXY_MAX_DEPS) { lua_pop(L, 1); return api_err(L, "proxy_create: 0..%d dependencies", RM_PROXY_MAX_DEPS); }
            for (lua_Integer i = 1; i <= n; i++) {
                lua_rawgeti(L, -1, i);
                if (!lua_istable(L, -1)) { lua_pop(L, 2); return api_err(L, "proxy_create: dep %d must be {type=,name=}", (int)i); }
                lua_getfield(L, -1, "type");
                deps[i - 1].type = (uint32_t)luaL_optinteger(L, -1, 0);
                lua_pop(L, 1);
                lua_getfield(L, -1, "name");
                deps[i - 1].name = luaL_checkstring(L, -1);
                lua_pop(L, 3);
            }
            ndeps = (int)n;
        }
        lua_pop(L, 1);
    }
    int h = rm_host_proxy_create(m, name, type, deps, ndeps);
    if (h <= 0) return api_err(L, "%s", rm_host_last_error());
    lua_pushinteger(L, (lua_Integer)h);
    return 1;
}
static int l_proxy_ready(lua_State *L) {
    RmMod *m = lua_mod(L);
    int h = (int)luaL_checkinteger(L, 1);
    int r = rm_host_proxy_ready(m, h);
    if (r < 0) return api_err(L, "%s", rm_host_last_error());
    lua_pushboolean(L, r == 1);
    return 1;
}
static int l_proxy_model(lua_State *L) {
    RmMod *m = lua_mod(L);
    int h = (int)luaL_checkinteger(L, 1);
    uint32_t a = rm_host_proxy_model(m, h);
    if (!a) { lua_pushnil(L); return 1; }
    lua_pushinteger(L, (lua_Integer)a);
    return 1;
}
static int l_proxy_draw(lua_State *L) {
    RmMod *m = lua_mod(L);
    int h = (int)luaL_checkinteger(L, 1);
    uint32_t ctx = (uint32_t)luaL_checkinteger(L, 2);
    uint32_t masks[3];
    const uint32_t *mp = NULL;
    if (!lua_isnoneornil(L, 3)) {
        if (!lua_istable(L, 3)) return api_err(L, "proxy_draw: masks must be {m0,m1,m2}");
        for (int i = 0; i < 3; i++) {
            lua_rawgeti(L, 3, i + 1);
            masks[i] = (uint32_t)luaL_optinteger(L, -1, 0);
            lua_pop(L, 1);
        }
        mp = masks;
    }
    if (rm_host_proxy_draw(m, h, ctx, mp) != 0) return api_err(L, "%s", rm_host_last_error());
    lua_pushboolean(L, 1);
    return 1;
}
static int l_proxy_destroy(lua_State *L) {
    RmMod *m = lua_mod(L);
    int h = (int)luaL_checkinteger(L, 1);
    if (rm_host_proxy_destroy(m, h) != 0) return api_err(L, "%s", rm_host_last_error());
    lua_pushboolean(L, 1);
    return 1;
}
static int l_net_resolve(lua_State *L) {
    const char *host = luaL_checkstring(L, 1);
    char ip[64] = "";
    if (rm_host_net_resolve(host, ip, (int)sizeof ip) != 0) return api_err(L, "%s", rm_host_last_error());
    lua_pushstring(L, ip);
    return 1;
}

static int l_guest_scan(lua_State *L) {
    RmMod *m = lua_mod(L);
    size_t plen = 0;
    const char *pat = lua_type(L, 1) == LUA_TSTRING ? lua_tolstring(L, 1, &plen) : NULL;
    if (!pat || plen < 1 || plen > 64) return api_err(L, "guest_scan: pattern string of 1..64 bytes required");
    lua_Integer start = 0x200000, size = 0x2200000;
    if (lua_gettop(L) >= 2 && !lua_isnil(L, 2) && !arg_int(L, 2, &start)) return api_err(L, "guest_scan: start must be integer");
    if (lua_gettop(L) >= 3 && !lua_isnil(L, 3) && !arg_int(L, 3, &size)) return api_err(L, "guest_scan: size must be integer");
    if (start < 0 || start > 0xffffffffLL || size < 1 || size > 0x10000000LL) return api_err(L, "guest_scan: range must be start 0..0xffffffff, size 1..256MiB");
    uint32_t found[128];
    int n = rm_host_guest_scan(m, pat, (int)plen, (uint32_t)start, (uint32_t)size, found, 128);
    if (n < 0) return api_err(L, "%s", rm_host_last_error());
    lua_newtable(L);
    for (int i = 0; i < n; i++) {
        lua_pushinteger(L, (lua_Integer)found[i]);
        lua_rawseti(L, -2, i + 1);
    }
    return 1;
}

// Copy values only. All table construction, the mod call and output conversion run inside pcall.
static double value_number(lua_State *L, int i) {
    if (lua_type(L, i) != LUA_TNUMBER) luaL_error(L, "expected a number");
    double v = lua_tonumber(L, i);
    if (!isfinite(v) || fabs(v) > FLT_MAX) luaL_error(L, "non-finite or out of range");
    return v;
}
static uint32_t value_u32(lua_State *L, int i) {
    double x = value_number(L, i);
    if (x < 0 || x > UINT32_MAX || x != floor(x)) luaL_error(L, "expected a uint32");
    return (uint32_t)x;
}
static double number_field(lua_State *L, int t, const char *k, int integer) {
    lua_getfield(L, t, k);
    double n = lua_isnil(L, -1) ? 0 : integer ? value_u32(L, -1) : value_number(L, -1);
    lua_pop(L, 1);
    return n;
}
#define UINT_FIELD(t, k) ((uint32_t)number_field(L, t, #k, 1))
#define FLOAT_FIELD(t, k) ((float)number_field(L, t, #k, 0))
#define PUSH_VECTOR(a) do { \
    int n = (int)(sizeof(a) / sizeof((a)[0])); \
    lua_createtable(L, n, 0); \
    for (int j = 0; j < n; ++j) { lua_pushnumber(L, (a)[j]); lua_rawseti(L, -2, j + 1); } \
} while (0)
#define VECTOR(a) do { PUSH_VECTOR(v->a); lua_setfield(L, -2, #a); } while (0)
#define MATRIX(a) do { \
    int rows = (int)(sizeof(v->a) / sizeof(v->a[0])); \
    lua_createtable(L, rows, 0); \
    for (int i = 0; i < rows; ++i) { PUSH_VECTOR(v->a[i]); lua_rawseti(L, -2, i + 1); } \
    lua_setfield(L, -2, #a); \
} while (0)
#define FIELD(x, k) do { lua_pushnumber(L, (x)->k); lua_setfield(L, -2, #k); } while (0)
static int l_camera_watch(lua_State *L) {
    if (rm_host_camera_watch(lua_mod(L))) return api_err(L, "camera_watch: registration only");
    lua_pushboolean(L, 1);
    return 1;
}

static int l_camera(lua_State *L) {
    RmCameraV1 s = {.size = sizeof s, .version = 1};
    int rc = rm_host_camera_read(lua_mod(L), &s);
    if (rc < 0) return api_err(L, "camera: register with camera_watch first");
    if (rc > 0) { lua_pushnil(L); return 1; }
    const RmCameraV1 *v = &s;
    lua_createtable(L, 0, 12);
    FIELD(v, size); FIELD(v, version); FIELD(v, sequence); FIELD(v, present);
    VECTOR(view); VECTOR(proj); VECTOR(eye); VECTOR(forward); VECTOR(up);
    FIELD(v, near_z); FIELD(v, far_z); FIELD(v, fovy);
    return 1;
}

static int l_guest_arena_stats(lua_State *L) {
    RmGuestArenaStats s = {.size = sizeof s, .version = 1};
    if (rm_host_guest_arena_stats(&s)) return api_err(L, "guest_arena_stats unavailable");
    lua_createtable(L, 0, 7);
    FIELD(&s, size); FIELD(&s, version); FIELD(&s, live_bytes); FIELD(&s, live_blocks);
    FIELD(&s, reusable_bytes); FIELD(&s, free_blocks); FIELD(&s, largest_free);
    return 1;
}
// Build the extra table only when the controller asks for it. Invalid
// joints are absent, and joint_count includes those holes.
static int l_monster_pose_v1(lua_State *L) {
    RmMonsterPoseV1 state = {.size = sizeof state, .version = 1};
    const RmMonsterPoseV1 *v = &state;
    if (rm_script_monster_pose(lua_mod(L), &state)) { lua_pushnil(L); return 1; }
    lua_createtable(L, 0, 14);
    FIELD(v, size); FIELD(v, version); FIELD(v, instance); FIELD(v, flags);
    FIELD(v, joint_count); VECTOR(joint_mask);
    if (v->flags & RM_POSE_CAMERA_V1) {
        FIELD(v, far_z); FIELD(v, near_z); FIELD(v, aspect); FIELD(v, fov);
        VECTOR(eye); VECTOR(up); VECTOR(target);
    }
    lua_createtable(L, (int)v->joint_count, 0);
    for (uint32_t i = 0; i < v->joint_count; ++i) {
        if (!rm_monster_pose_joint(v, i)) continue;
        lua_createtable(L, 4, 0);
        for (int axis = 0; axis < 4; ++axis) {
            PUSH_VECTOR(v->joint[i][axis]);
            lua_rawseti(L, -2, axis + 1);
        }
        lua_rawseti(L, -2, (int)i + 1);
    }
    lua_setfield(L, -2, "joint");
    return 1;
}

static int l_monster_observation_v1(lua_State *L) {
    const RmMonsterObservationV1 *v = rm_script_monster_observation(lua_mod(L), NULL);
    if (!v) { lua_pushnil(L); return 1; }
    lua_createtable(L, 0, 19);
    FIELD(v, size); FIELD(v, version); FIELD(v, instance); FIELD(v, flags);
    FIELD(v, previous_move); FIELD(v, previous_clip); FIELD(v, previous_flags);
    FIELD(v, previous_sample); FIELD(v, before_seek);
    FIELD(v, first); FIELD(v, last); FIELD(v, end_exclusive);
    VECTOR(listener); VECTOR(eye); VECTOR(forward); VECTOR(right);
    FIELD(v, joint_count); VECTOR(joint_mask);
    lua_createtable(L, (int)v->joint_count, 0);
    for (uint32_t i = 0; i < v->joint_count; ++i) {
        if (!rm_monster_extra_joint(v, i)) continue;
        PUSH_VECTOR(v->joint[i]);
        lua_rawseti(L, -2, (int)i + 1);
    }
    lua_setfield(L, -2, "joint");
    return 1;
}

static int l_monster_cue_v1(lua_State *L) {
    const RmMonsterFrameV1 *f = NULL;
    const RmMonsterObservationV1 *obs = rm_script_monster_observation(lua_mod(L), &f);
    float at = (float)value_number(L, 1);
    float tail = lua_isnoneornil(L, 2) ? 0.f : (float)value_number(L, 2);
    lua_pushinteger(L, rm_monster_cue_v1(f, obs, at, tail));
    return 1;
}

static int l_monster_spatial_v1(lua_State *L) {
    const RmMonsterObservationV1 *obs = rm_script_monster_observation(lua_mod(L), NULL);
    if (!obs) { lua_pushnil(L); return 1; }
    luaL_checktype(L, 1, LUA_TTABLE);
    float source[3];
    for (int i = 0; i < 3; ++i) {
        lua_rawgeti(L, 1, i + 1);
        source[i] = (float)value_number(L, -1);
        lua_pop(L, 1);
    }
    float height = lua_isnoneornil(L, 2) ? 0.f : (float)value_number(L, 2);
    RmMonsterSpatialV1 s;
    if (rm_monster_spatial_v1(obs, source, height, &s)) { lua_pushnil(L); return 1; }
    lua_createtable(L, 0, 4);
    PUSH_VECTOR(s.to_listener); lua_setfield(L, -2, "to_listener");
    FIELD(&s, distance); FIELD(&s, pan); FIELD(&s, azimuth);
    return 1;
}

static int l_monster_combat_v1(lua_State *L) {
    RmMonsterCombatV1 state = {.size = sizeof state, .version = 1};
    const RmMonsterCombatV1 *v = &state;
    if (rm_script_monster_combat(lua_mod(L), &state)) {
        lua_pushnil(L);
        return 1;
    }
    lua_createtable(L, 0, 11);
    FIELD(v, size); FIELD(v, version); FIELD(v, instance); FIELD(v, flags);
    FIELD(v, hits); FIELD(v, last_part); FIELD(v, reaction);
    FIELD(v, part); FIELD(v, secondary); FIELD(v, bearing);
    lua_createtable(L, 8, 0);
    for (int i = 0; i < 8; ++i) {
        lua_pushinteger(L, v->accepted[i]);
        lua_rawseti(L, -2, i + 1);
    }
    lua_setfield(L, -2, "accepted");
    return 1;
}

static int l_monster_world_v1(lua_State *L) {
    const RmMonsterWorldV1 *v = rm_script_monster_world(lua_mod(L));
    if (!v) { lua_pushnil(L); return 1; }
    lua_createtable(L, 0, 24);
    FIELD(v, size); FIELD(v, version); FIELD(v, instance); FIELD(v, flags);
    FIELD(v, set_id); FIELD(v, revision); FIELD(v, target); FIELD(v, hunters);
    FIELD(v, airborne); FIELD(v, detected); FIELD(v, terrain); FIELD(v, count);
    FIELD(v, event_count); FIELD(v, dropped); FIELD(v, ailments); FIELD(v, palicos);
    FIELD(v, target_kind); FIELD(v, ground); FIELD(v, floor); FIELD(v, probe_floor);
    FIELD(v, poison_elapsed); FIELD(v, ailment_frames);
    VECTOR(point); MATRIX(hunter); MATRIX(palico); VECTOR(buildup); VECTOR(threshold);
    lua_createtable(L, (int)v->count, 0);
    for (uint32_t i = 0; i < v->count; i++) {
        const RmMonsterMemberV1 *m = &v->roster[i];
        lua_createtable(L, 0, 10);
        FIELD(m, species); FIELD(m, set_id); FIELD(m, revision); FIELD(m, slot); FIELD(m, area);
        FIELD(m, hp); FIELD(m, max_hp); FIELD(m, action); FIELD(m, local);
        PUSH_VECTOR(m->position); lua_setfield(L, -2, "position"); lua_rawseti(L, -2, i+1);
    }
    lua_setfield(L, -2, "roster");
    lua_createtable(L, (int)v->event_count, 0);
    for (uint32_t i = 0; i < v->event_count; i++) {
        const RmMonsterContactV1 *e = &v->events[i];
        lua_createtable(L, 0, 8);
        FIELD(e, kind); FIELD(e, hunter); FIELD(e, part); FIELD(e, amount);
        FIELD(e, hitzone); FIELD(e, serial); FIELD(e, reaction);
        if (e->kind == RM_EVENT_PROJECTILE_HIT) { FIELD(e, source_row); }
        if (e->kind == RM_EVENT_REPLICA) { FIELD(e, slot); FIELD(e, phase); FIELD(e, state); }
        PUSH_VECTOR(e->position); lua_setfield(L, -2, "position"); lua_rawseti(L, -2, i+1);
    }
    lua_setfield(L, -2, "events");
    return 1;
}

static int l_monster_action_state_v1(lua_State *L) {
    RmMonsterActionStateV1 state = {.size = sizeof state, .version = 1};
    const RmMonsterActionStateV1 *v = &state;
    if (rm_script_monster_action_state(lua_mod(L), value_u32(L, 1), &state)) {
        lua_pushnil(L);
        return 1;
    }
    lua_createtable(L, 0, 10);
    FIELD(v, size); FIELD(v, version); FIELD(v, instance); FIELD(v, kind);
    FIELD(v, slot); FIELD(v, status); FIELD(v, contact); FIELD(v, remaining);
    VECTOR(start); VECTOR(end);
    return 1;
}

static void float_array(lua_State *L, int t, const char *k, float *dst, int count);
static int l_monster_trace_v1(lua_State *L) {
    luaL_checktype(L, 1, LUA_TTABLE);
    RmMonsterTraceV1 q = {.size = sizeof q, .version = 1, .layers = UINT_FIELD(1, layers),
                          .mask = UINT_FIELD(1, mask), .radius = FLOAT_FIELD(1, radius)};
    lua_getfield(L, 1, "start");
    luaL_checktype(L, -1, LUA_TTABLE);
    lua_pop(L, 1);
    float_array(L, 1, "start", q.start, 3);
    memcpy(q.end, q.start, sizeof q.end);
    float_array(L, 1, "end", q.end, 3);
    RmMonsterTraceResultV1 result = {.size = sizeof result, .version = 1};
    const RmMonsterTraceResultV1 *v = &result;
    if (rm_script_monster_trace(lua_mod(L), &q, &result)) {
        lua_pushnil(L);
        return 1;
    }
    lua_createtable(L, 0, 11);
    FIELD(v, size); FIELD(v, version); FIELD(v, flags); FIELD(v, kind); FIELD(v, object);
    FIELD(v, distance); FIELD(v, fraction); VECTOR(position); VECTOR(point); VECTOR(normal);
    lua_pushboolean(L, !!(result.flags & RM_TRACE_HIT)); lua_setfield(L, -2, "hit");
    return 1;
}

static int lua_monster_frame(lua_State *L) {
    RmModLua *p = lua_mod(L)->lua_priv;
    if (!p->view || lua_gettop(L)) return luaL_error(L, "no monster frame");
    const RmMonsterViewV2 *v = p->view;
    RmMonsterControlV2 *c = p->control;
    p->view = NULL;
    const RmMonsterFrameV1 *f = &v->base;
    lua_createtable(L, 0, 16); // output, index 1
    lua_pushvalue(L, lua_upvalueindex(1));
    lua_createtable(L, 0, 20);
    FIELD(v, size); FIELD(v, version); FIELD(v, reaction_part); FIELD(v, joint_mask);
    FIELD(v, rage_left); FIELD(v, ailment_left); FIELD(v, trap_left); FIELD(v, attack_rate);
    FIELD(v, hunter_action); FIELD(v, hunter_hp); FIELD(v, signals);
    VECTOR(staggers); VECTOR(breaks); VECTOR(remaining); VECTOR(break_remaining);
    MATRIX(lanes); MATRIX(joint);
    lua_createtable(L, 0, 22);
    FIELD(f, size); FIELD(f, version); FIELD(f, species); FIELD(f, instance); FIELD(f, flags);
    FIELD(f, area); FIELD(f, move); FIELD(f, action); FIELD(f, hp); FIELD(f, max_hp);
    FIELD(f, broken_parts); FIELD(f, clip); FIELD(f, sample); FIELD(f, delta);
    FIELD(f, distance); FIELD(f, bearing); FIELD(f, yaw); FIELD(f, markers);
    FIELD(f, open_channels); FIELD(f, damage);
    PUSH_VECTOR(f->position); lua_setfield(L, -2, "position");
    PUSH_VECTOR(f->target); lua_setfield(L, -2, "target");
    lua_setfield(L, -2, "base");
    lua_pushvalue(L, 1);
    lua_call(L, 2, 1);
    uint32_t move = lua_isnil(L, -1) ? RM_MONSTER_DEFAULT : value_u32(L, -1);
#define CONTROL(k) c->k = UINT_FIELD(1, k)
    CONTROL(flags); CONTROL(draw_mask); CONTROL(draw_visible); CONTROL(gate_mask); CONTROL(gate_set);
    CONTROL(alt_zones); CONTROL(tail_joint); CONTROL(reaction_move); CONTROL(spawn_hp);
    CONTROL(drop_watch); CONTROL(shake);
#undef CONTROL
    c->speed = FLOAT_FIELD(1, speed); c->turn_degrees = FLOAT_FIELD(1, turn_degrees);
    c->rage_frames = FLOAT_FIELD(1, rage_frames);
    c->travel_x = FLOAT_FIELD(1, travel_x); c->travel_z = FLOAT_FIELD(1, travel_z);
    lua_pushnumber(L, move);
    return 1;
}
// Keep table creation and reply parsing under the same protected call as the script.
static int lua_hook_frame(lua_State *L) {
    RmMonsterHookV1 *v = ((RmModLua *)lua_mod(L)->lua_priv)->hook;
    lua_pushvalue(L, lua_upvalueindex(1));
    lua_createtable(L, 0, 9);
    FIELD(v, size); FIELD(v, event); FIELD(v, species); FIELD(v, set_id); FIELD(v, revision);
    FIELD(v, area); FIELD(v, action); FIELD(v, hp); VECTOR(args);
    lua_call(L, 1, 4);
    if (lua_isnil(L, 1)) return 0;
    for (int i = 0; i < 4; ++i) if (!lua_isnil(L, i+1)) v->result[i] = value_u32(L, i+1);
    lua_pushboolean(L, 1);
    return 1;
}
static int l_monster_op_v1(lua_State *L) {
    luaL_checktype(L, 1, LUA_TTABLE);
    RmMonsterOpV1 op = {.size = sizeof op, .version = 1};
    lua_getfield(L, 1, "op"); op.op = value_u32(L, -1); lua_pop(L, 1);
    lua_getfield(L, 1, "slot");
    if (!lua_isnil(L, -1)) op.slot = value_u32(L, -1);
    lua_pop(L, 1);
    for (int f = 0; f < 2; f++) {
        lua_getfield(L, 1, f ? "values" : "args");
        if (!lua_isnil(L, -1)) {
            luaL_checktype(L, -1, LUA_TTABLE);
            size_t n = lua_rawlen(L, -1);
            if (n > (f ? 16u : 4u)) return api_err(L, "monster op: too many values");
            for (size_t i = 0; i < n; ++i) {
                lua_rawgeti(L, -1, (int)i + 1);
                if (f) op.values[i] = (float)value_number(L, -1);
                else op.args[i] = value_u32(L, -1);
                lua_pop(L, 1);
            }
        }
        lua_pop(L, 1);
    }
    lua_getfield(L, 1, "json");
    size_t len = 0;
    const char *json = lua_isnil(L, -1) ? NULL : luaL_checklstring(L, -1, &len);
    if (len > RM_MONSTER_OP_JSON_MAX || rm_script_monster_op(lua_mod(L), &op, json, (uint32_t)len)) {
        lua_pushnil(L);
        return 1;
    }
    const RmMonsterOpV1 *v = &op;
    lua_createtable(L, 0, 2);
    VECTOR(result); VECTOR(data);
    return 1;
}
#undef VECTOR
#undef MATRIX
#undef PUSH_VECTOR
#undef FIELD

static int lua_think(RmMod *m, const RmMonsterViewV2 *v, RmMonsterControlV2 *c,
                     uint32_t *move, char *err, size_t cap) {
    RmModLua *p = m->lua_priv;
    lua_State *L = p->L;
    lua_rawgeti(L, LUA_REGISTRYINDEX, p->monster_ref);
    p->view = v;
    p->control = c;
    budget_push(m);
    int st = lua_pcall(L, 0, 1, 0);
    budget_pop(m);
    p->view = NULL;
    p->control = NULL;
    if (st == LUA_OK) *move = (uint32_t)lua_tonumber(L, -1);
    else snprintf(err, cap, "%s", lua_type(L, -1) == LUA_TSTRING ? lua_tostring(L, -1) : "Lua error");
    lua_pop(L, 1);
    return st == LUA_OK ? 0 : -1;
}

static int l_register_monsters_v2(lua_State *L) {
    RmMod *m = lua_mod(L);
    size_t len;
    const char *json = luaL_checklstring(L, 1, &len);
    if (!lua_isfunction(L, 2)) return api_err(L, "register_monsters_v2: expected function");
    lua_pushvalue(L, 2);
    lua_pushcclosure(L, lua_monster_frame, 1);
    int ref = luaL_ref(L, LUA_REGISTRYINDEX);
    if (rm_host_register_think(m, json, len)) {
        luaL_unref(L, LUA_REGISTRYINDEX, ref);
        return api_err(L, "%s", rm_host_last_error());
    }
    ((RmModLua *)m->lua_priv)->monster_ref = ref;
    m->script_think = lua_think;
    lua_pushboolean(L, 1);
    return 1;
}

static void float_array(lua_State *L, int t, const char *k, float *dst, int count) {
    lua_getfield(L, t, k);
    if (!lua_isnil(L, -1)) {
        luaL_checktype(L, -1, LUA_TTABLE);
        if (lua_rawlen(L, -1) != (size_t)count) luaL_error(L, "invalid %s length", k);
        for (int i = 0; i < count; ++i) {
            lua_rawgeti(L, -1, i + 1);
            dst[i] = (float)value_number(L, -1);
            lua_pop(L, 1);
        }
    }
    lua_pop(L, 1);
}

static int l_monster_action_v1(lua_State *L) {
    luaL_checktype(L, 1, LUA_TTABLE);
    lua_getfield(L, 1, "slot");
    RmMonsterActionV1 a = {.size = sizeof a, .version = 1, .slot = value_u32(L, -1)};
    lua_pop(L, 1);
    a.kind = UINT_FIELD(1, kind);
    if (a.kind == RM_ACTION_HIT_ZONE || a.kind == RM_ACTION_BREAK_HP || a.kind == RM_ACTION_TRAP_BONUS ||
        a.kind == RM_ACTION_REACTION_GUARD) {
        lua_getfield(L, 1, "value");
        a.data.part.value = value_u32(L, -1);
        lua_pop(L, 1);
    } else if (a.kind == RM_ACTION_GRIP_JOINT) {
        float_array(L, 1, "rotation", a.data.grip.rotation, 4);
        float_array(L, 1, "offset", a.data.grip.offset, 3);
        a.data.grip.weight = FLOAT_FIELD(1, weight);
    } else if (a.kind == RM_ACTION_GRIP_TRACK || a.kind == RM_ACTION_REACTION_TRACK) {
        a.data.grip_track.track = UINT_FIELD(1, track);
        a.data.grip_track.sample = FLOAT_FIELD(1, sample);
        a.data.grip_track.yaw = FLOAT_FIELD(1, yaw);
        a.data.grip_track.weight = FLOAT_FIELD(1, weight);
    } else if (a.kind == RM_ACTION_AIR_STEP) {
        a.data.air.dy = FLOAT_FIELD(1, dy);
        a.data.air.probe = FLOAT_FIELD(1, probe);
    } else if (a.kind == RM_ACTION_POSE_PAIR) {
        a.data.pose.move = UINT_FIELD(1, move);
        a.data.pose.weight = FLOAT_FIELD(1, weight);
    } else if (a.kind == RM_ACTION_BONE || a.kind == RM_ACTION_HURT_BONE) {
        for (int i = 0; i < 3; i++) a.data.bone.scale[i] = 1;
        float_array(L, 1, "offset", a.data.bone.offset, 3);
        float_array(L, 1, "rotation", a.data.bone.rotation, 3);
        float_array(L, 1, "scale", a.data.bone.scale, 3);
    } else if (a.kind == RM_ACTION_MATERIAL) {
        a.data.material.flags = UINT_FIELD(1, flags);
        a.data.material.source = UINT_FIELD(1, source);
        float_array(L, 1, "color", a.data.material.color, 4);
        float_array(L, 1, "light", a.data.material.light, 3);
    } else if (a.kind == RM_ACTION_FLIGHT) {
        a.data.flight.mode = UINT_FIELD(1, mode);
        a.data.flight.relative = UINT_FIELD(1, relative);
        a.data.flight.radius = FLOAT_FIELD(1, radius);
        float_array(L, 1, "velocity", a.data.flight.velocity, 3);
    } else if (a.kind == RM_ACTION_REINFORCE) {
        a.data.reinforce.species = UINT_FIELD(1, species);
        a.data.reinforce.set_type = UINT_FIELD(1, set_type);
        a.data.reinforce.limit = UINT_FIELD(1, limit);
    } else if (a.kind == RM_ACTION_WITHDRAW) {
        a.data.withdraw.species = UINT_FIELD(1, species);
        a.data.withdraw.set_id = UINT_FIELD(1, set_id);
        a.data.withdraw.revision = UINT_FIELD(1, revision);
    } else if (a.kind == RM_ACTION_RELOCATE) {
        a.data.relocate.species = UINT_FIELD(1, species);
        a.data.relocate.set_id = UINT_FIELD(1, set_id);
        a.data.relocate.revision = UINT_FIELD(1, revision);
        a.data.relocate.area = UINT_FIELD(1, area);
    } else if (a.kind == RM_ACTION_SYNC) {
        a.data.sync.phase = UINT_FIELD(1, phase);
        a.data.sync.state = UINT_FIELD(1, state);
    } else if (a.kind == RM_ACTION_CAMERA) {
        a.data.camera.weight = FLOAT_FIELD(1, weight);
        a.data.camera.height = FLOAT_FIELD(1, height);
        a.data.camera.fov = FLOAT_FIELD(1, fov);
        a.data.camera.radius = FLOAT_FIELD(1, radius);
    } else if (a.kind == RM_ACTION_PROBE) {
        float_array(L, 1, "start", a.data.probe.start, 3);
        float_array(L, 1, "end", a.data.probe.end, 3);
    } else if (a.kind == RM_ACTION_TARGET) {
        a.data.target.mode = UINT_FIELD(1, mode);
        a.data.target.hunter = UINT_FIELD(1, hunter);
    } else if (a.kind == RM_ACTION_THREAT) {
        double d = number_field(L, 1, "delta", 0);
        if (!(d >= -32767 && d <= 32767) || (int32_t)d != d) return luaL_error(L, "invalid threat delta");
        a.data.threat.delta = (int32_t)d;
    } else if (a.kind == RM_ACTION_VITALS) {
        a.data.vitals.hp = UINT_FIELD(1, hp);
        a.data.vitals.min_hp = UINT_FIELD(1, min_hp);
        a.data.vitals.attack = FLOAT_FIELD(1, attack);
        a.data.vitals.defense = FLOAT_FIELD(1, defense);
    } else if (a.kind == RM_ACTION_PART) {
        a.data.part.stagger = UINT_FIELD(1, stagger);
        a.data.part.durability = UINT_FIELD(1, durability);
    } else if (a.kind == RM_ACTION_ZONE) {
        a.data.zone.row = UINT_FIELD(1, row);
    } else if (a.kind == RM_ACTION_AILMENT) {
        a.data.ailment.frames = UINT_FIELD(1, frames);
        a.data.ailment.buildup = UINT_FIELD(1, buildup);
        a.data.ailment.threshold = UINT_FIELD(1, threshold);
    } else if (a.kind == RM_ACTION_STAGE_BREAK) {
        a.data.stage.map = UINT_FIELD(1, map);
    } else if (a.kind == RM_ACTION_FOLLOW) {
        a.data.follow.species = UINT_FIELD(1, species);
        a.data.follow.set_id = UINT_FIELD(1, set_id);
        a.data.follow.revision = UINT_FIELD(1, revision);
        a.data.follow.joint = UINT_FIELD(1, joint);
        a.data.follow.mirror_hp = UINT_FIELD(1, mirror_hp);
    } else if (a.kind == RM_ACTION_IMPACT) {
        a.data.impact.stun = UINT_FIELD(1, stun);
        a.data.impact.thunder = UINT_FIELD(1, thunder);
        lua_getfield(L, 1, "reaction");
        a.data.impact.reaction = lua_isnil(L, -1) ? 256 : value_u32(L, -1);
        lua_pop(L, 1);
    } else if (a.kind != RM_ACTION_CANCEL) {
        a.data.attack.flags = UINT_FIELD(1, flags);
        uint32_t group = UINT_FIELD(1, group), priority = UINT_FIELD(1, priority);
        if ((group || priority) && rm_monster_hit_group(&a, group, priority)) {
            lua_pushboolean(L, 0);
            return 1;
        }
        a.data.attack.row = UINT_FIELD(1, row);
        a.data.attack.power = UINT_FIELD(1, power);
        a.data.attack.reaction = UINT_FIELD(1, reaction);
        a.data.attack.radius = FLOAT_FIELD(1, radius);
        a.data.attack.frames = FLOAT_FIELD(1, frames);
        if (a.data.attack.flags & RM_ACTION_JOINT) a.data.attack.joint = UINT_FIELD(1, joint);
        else a.data.attack.gravity = FLOAT_FIELD(1, gravity);
        float_array(L, 1, "start", a.data.attack.start, 3);
        memcpy(a.data.attack.end, a.data.attack.start, sizeof a.data.attack.end);
        float_array(L, 1, "end", a.data.attack.end, 3);
        float_array(L, 1, "velocity", a.data.attack.velocity, 3);
    }
    lua_pushboolean(L, !rm_script_monster_action(lua_mod(L), &a));
    return 1;
}

static int l_pcm_v1(lua_State *L) {
    luaL_checktype(L, 1, LUA_TTABLE);
    RmPcmV1 base = {.size = sizeof base, .op = UINT_FIELD(1, op), .actor = UINT_FIELD(1, actor),
        .tag = UINT_FIELD(1, tag), .page = UINT_FIELD(1, page), .first = UINT_FIELD(1, first),
        .count = UINT_FIELD(1, count), .rate = UINT_FIELD(1, rate), .left = FLOAT_FIELD(1, left),
        .right = FLOAT_FIELD(1, right), .delay = FLOAT_FIELD(1, delay), .reserved = UINT_FIELD(1, reserved)};
    RmPcmMixConfigV1 bus = {0};
    RmPcmMixedV1 source = {0};
    RmPcmV1 *cmd = &base;
    if (base.op == RM_PCM_STORE) {
        size_t n;
        lua_getfield(L, 1, "samples");
        luaL_checktype(L, -1, LUA_TSTRING);
        base.samples = (const int16_t *)lua_tolstring(L, -1, &n);
        if (!n || n % 2 || n / 2 > UINT32_MAX || (base.count && base.count != n / 2)) {
            lua_pushinteger(L, -1); return 1;
        }
        base.count = (uint32_t)(n / 2);
    } else if (base.op == RM_PCM_SET_MIX || base.op == RM_PCM_SET_MIX_GUARDED) {
        bus.base = base;
        cmd = &bus.base;
        cmd->size = sizeof bus;
        bus.threshold_db = FLOAT_FIELD(1, threshold_db); bus.ratio = FLOAT_FIELD(1, ratio);
        bus.lookahead_s = FLOAT_FIELD(1, lookahead_s); bus.release_s = FLOAT_FIELD(1, release_s);
        bus.output_db = FLOAT_FIELD(1, output_db);
        lua_getfield(L, 1, "room");
        if (!lua_isnil(L, -1)) {
            luaL_checktype(L, -1, LUA_TTABLE);
            if (lua_rawlen(L, -1) > 2) return luaL_error(L, "at most two rooms");
            for (int i = 0; i < 2; ++i) {
                lua_rawgeti(L, -1, i + 1);
                if (!lua_isnil(L, -1)) {
                    luaL_checktype(L, -1, LUA_TTABLE);
                    RmPcmRoomV1 *r = &bus.room[i];
                    r->decay_s = FLOAT_FIELD(-1, decay_s); r->hf_ratio = FLOAT_FIELD(-1, hf_ratio);
                    r->predelay_s = FLOAT_FIELD(-1, predelay_s); r->wet = FLOAT_FIELD(-1, wet);
                    float_array(L, -1, "delay_ms", r->delay_ms, 12);
                }
                lua_pop(L, 1);
            }
        }
    } else if (base.op == RM_PCM_PLAY_SPATIAL || base.op == RM_PCM_UPDATE_SPATIAL ||
               base.op == RM_PCM_PLAY_MIX || base.op == RM_PCM_UPDATE_MIX) {
        int mix = base.op == RM_PCM_PLAY_MIX || base.op == RM_PCM_UPDATE_MIX;
        source.sp.base = base;
        cmd = &source.sp.base;
        cmd->size = mix ? sizeof source : sizeof source.sp;
        source.sp.lowpass_hz = FLOAT_FIELD(1, lowpass_hz);
        source.sp.highpass_hz = FLOAT_FIELD(1, highpass_hz);
        if (mix) float_array(L, 1, "send", source.send, 2);
    }
    lua_pushinteger(L, rm_host_pcm(lua_mod(L), cmd));
    return 1;
}
#undef UINT_FIELD
#undef FLOAT_FIELD

static int l_scene_atlas_v1(lua_State *L) {
    size_t n;
    const uint8_t *rgba = (const uint8_t *)luaL_checklstring(L, 3, &n);
    RmSceneAtlasV1 a = {sizeof a, 1, value_u32(L, 1), value_u32(L, 2), (uint32_t)n, rgba};
    lua_pushinteger(L, n > UINT32_MAX ? -1 : rm_host_scene_atlas(lua_mod(L), &a));
    return 1;
}

static int l_scene_submit_v1(lua_State *L) {
    luaL_checktype(L, 2, LUA_TTABLE);
    size_t n = lua_rawlen(L, 2);
    if (!n || n % 3 || n > RM_SCENE_MAX_VERTICES_V1) { lua_pushinteger(L, -1); return 1; }
    float span = lua_isnoneornil(L, 3) ? 0 : (float)value_number(L, 3);
    RmSceneVertexV1 *v = lua_newuserdata(L, n * sizeof *v);
    for (size_t i = 0; i < n; ++i) {
        lua_rawgeti(L, 2, i + 1);
        luaL_checktype(L, -1, LUA_TTABLE);
        for (int j = 0; j < 7; ++j) {
            lua_rawgeti(L, -1, j + 1);
            if (j < 4) v[i].clip[j] = (float)value_number(L, -1);
            else if (j < 6) v[i].uv[j - 4] = (float)value_number(L, -1);
            else v[i].rgba = value_u32(L, -1);
            lua_pop(L, 1);
        }
        lua_pop(L, 1);
    }
    RmSceneDepthFadeV1 b = {{sizeof b, 1, value_u32(L, 1), (uint32_t)n, v}, span};
    lua_pushinteger(L, rm_host_scene_submit(lua_mod(L), &b.batch));
    return 1;
}

static int l_panel_focus(lua_State *L) {
    lua_pushboolean(L, rm_host_panel_focus(lua_mod(L), luaL_checkinteger(L, 1), lua_toboolean(L, 2)));
    return 1;
}

static int controller_call(RmMod *m, int args, int results) {
    RmModLua *p = m->lua_priv;
    budget_push(m);
    int status = lua_pcall(p->L, args, results, 0);
    budget_pop(m);
    if (status == LUA_OK) return 1;
    rm_controller_error(m, lua_type(p->L, -1) == LUA_TSTRING ? lua_tostring(p->L,-1) : "Lua error");
    lua_pop(p->L, 1);
    return 0;
}
static void lua_update(const RmHostApi *api, void *user, float dt) {
    (void)api;
    RmModLua *p = ((RmMod *)user)->lua_priv;
    lua_rawgeti(p->L, LUA_REGISTRYINDEX, p->update_ref);
    lua_pushnumber(p->L, dt);
    controller_call(user, 1, 0);
}
static void lua_hud(const RmHostApi *api, void *user, const RmHudFrame *frame) {
    (void)api;
    RmModLua *p = ((RmMod *)user)->lua_priv;
    lua_rawgeti(p->L, LUA_REGISTRYINDEX, p->hud_ref);
    lua_pushnumber(p->L, frame->width);
    lua_pushnumber(p->L, frame->height);
    lua_pushboolean(p->L, frame->menu_open);
    p->hud = frame;
    controller_call(user, 3, 0);
    p->hud = NULL;
}
static int lua_monster_hook(const RmHostApi *api, void *user, RmMonsterHookV1 *event) {
    (void)api;
    RmModLua *p = ((RmMod *)user)->lua_priv;
    lua_rawgeti(p->L, LUA_REGISTRYINDEX, p->hook_ref);
    p->hook = event;
    int ok = controller_call(user, 0, 1);
    p->hook = NULL;
    if (!ok) return 0;
    int reply = lua_toboolean(p->L, -1);
    lua_pop(p->L, 1);
    return reply;
}
static int l_register_controller(lua_State *L) {
    RmMod *m = lua_mod(L);
    RmModLua *p = m->lua_priv;
    if (lua_gettop(L) > 3) return api_err(L, "expected update, hud, monster_hook");
    for (int i = 1; i <= 3; ++i)
        if (!lua_isnoneornil(L,i) && !lua_isfunction(L,i)) return api_err(L, "expected function or nil");
    RmControllerV1 spec = {sizeof spec, 1, m, lua_isfunction(L,1) ? lua_update : NULL,
                           lua_isfunction(L,2) ? lua_hud : NULL, lua_isfunction(L,3) ? lua_monster_hook : NULL};
    int refs[3] = {LUA_NOREF, LUA_NOREF, LUA_NOREF};
    for (int i = 0; i < 3; ++i) {
        if (!lua_isfunction(L, i + 1)) continue;
        lua_pushvalue(L, i + 1);
        if (i == 2) lua_pushcclosure(L, lua_hook_frame, 1);
        refs[i] = luaL_ref(L, LUA_REGISTRYINDEX);
    }
    if (rm_host_register_controller(m, &spec)) {
        for (int i = 0; i < 3; ++i) luaL_unref(L, LUA_REGISTRYINDEX, refs[i]);
        return api_err(L, "%s", rm_host_last_error());
    }
    p->update_ref = refs[0];
    p->hud_ref = refs[1];
    p->hook_ref = refs[2];
    lua_pushboolean(L, 1);
    return 1;
}

static const RmHudFrame *lua_hud_frame(lua_State *L) {
    RmModLua *p = lua_mod(L)->lua_priv;
    return p->bdepth == 1 ? p->hud : NULL;
}
static int l_hud_rect(lua_State *L) {
    const RmHudFrame *f = lua_hud_frame(L);
    float rounding = lua_isnoneornil(L,6) ? 0 : value_number(L,6);
    if (!f || !f->rect || rounding < 0) return api_err(L, "HUD rectangle unavailable or invalid");
    f->rect(value_number(L,1), value_number(L,2), value_number(L,3), value_number(L,4), value_u32(L,5), rounding);
    lua_pushboolean(L, 1); return 1;
}
static int l_hud_circle(lua_State *L) {
    const RmHudFrame *f = lua_hud_frame(L);
    float radius = value_number(L,3);
    if (!f || !f->circle || radius <= 0) return api_err(L, "HUD circle unavailable or invalid");
    f->circle(value_number(L,1), value_number(L,2), radius, value_u32(L,4));
    lua_pushboolean(L, 1); return 1;
}
static int l_hud_triangle(lua_State *L) {
    const RmHudFrame *f = lua_hud_frame(L);
    if (!f || !f->triangle) return api_err(L, "HUD triangle unavailable");
    f->triangle(value_number(L,1), value_number(L,2), value_number(L,3), value_number(L,4),
                value_number(L,5), value_number(L,6), value_u32(L,7));
    lua_pushboolean(L, 1); return 1;
}
static int l_hud_image(lua_State *L) {
    const RmHudFrame *f = lua_hud_frame(L);
    uint32_t tex = value_u32(L,1);
    if (!f || !f->image || !tex || tex > INT_MAX) return api_err(L, "HUD image unavailable or invalid");
    float uv[4];
    for (int i=0; i<4; ++i) {
        uv[i] = value_number(L,6+i);
        if (uv[i] < 0 || uv[i] > 1) return api_err(L, "invalid HUD coordinates");
    }
    f->image(tex, value_number(L,2), value_number(L,3), value_number(L,4), value_number(L,5),
             uv[0], uv[1], uv[2], uv[3], value_u32(L,10));
    lua_pushboolean(L, 1); return 1;
}
static int hud_text(lua_State *L, int measure) {
    const RmHudFrame *f = lua_hud_frame(L);
    if (!f || (measure ? !f->measure : !f->text)) return api_err(L, "HUD text unavailable");
    size_t n;
    const char *text = luaL_checklstring(L, measure ? 2 : 5, &n);
    float px = value_number(L, measure ? 1 : 3);
    if (!n || n > 400 || memchr(text, 0, n) || px <= 0 || px > 512) return api_err(L, "invalid HUD text");
    if (measure) {
        float width = 0, height = 0;
        f->measure(px, text, &width, &height);
        lua_pushnumber(L,width); lua_pushnumber(L,height); return 2;
    }
    f->text(value_number(L,1), value_number(L,2), px, value_u32(L,4), text);
    lua_pushboolean(L, 1); return 1;
}
static int l_hud_text(lua_State *L) { return hud_text(L, 0); }
static int l_hud_measure(lua_State *L) { return hud_text(L, 1); }

static int l_register_style_module(lua_State *L) {
    size_t len, bytes;
    const char *json = luaL_checklstring(L, 1, &len);
    const char *image = luaL_checklstring(L, 2, &bytes);
    if (rm_host_register_style_module(lua_mod(L), json, len, image, bytes)) return api_err(L, "%s", rm_host_last_error());
    lua_pushboolean(L, 1); return 1;
}

static int l_register_content(lua_State *L) {
    size_t len;
    const char *json = luaL_checklstring(L, 1, &len);
    if (rm_host_register_content(lua_mod(L), json, len)) return api_err(L, "%s", rm_host_last_error());
    lua_pushboolean(L, 1); return 1;
}

// Cross-mod content ID claims: rm.content_claim(kind, id) -> true | nil, err;
// rm.content_alloc(kind, first, last) -> id | nil, err. Guest-bound kinds keep their u16 ranges:
// weapon_piece/weapon (0x100..0xffff), style_id/style (10..65535), model_id/model (0..65535),
// weapon_type (16..65535). U29 raises icon_slot/icon to 128..65535 (u16; capability 0x0004 = 1/1;
// mhgu.lua gates its own validation/auto range on that capability so old SDKs keep 128..255).
// U28a catalog-only kinds accept the full u32 space: item/equipment/trait/monster/quest/map/recipe
// (0x100..0xffffffff), custom (1..0xffffffff); the host range check is authoritative, so guest-bound kinds
// still reject >0xffff (and icon_slot >0xffff) with a range error.
static int l_content_claim(lua_State *L) {
    RmMod *m = lua_mod(L);
    const char *kind = luaL_checkstring(L, 1);
    lua_Integer id = 0;
    if (!arg_int(L, 2, &id) || id < 0 || id > 0xffffffffLL) return api_err(L, "content_claim: id must be 0..0xffffffff");
    if (rm_host_content_claim(m, kind, (uint32_t)id) != 1) {
        lua_pushnil(L); lua_pushstring(L, rm_host_last_error()); return 2;
    }
    lua_pushboolean(L, 1); return 1;
}
static int l_content_alloc(lua_State *L) {
    RmMod *m = lua_mod(L);
    const char *kind = luaL_checkstring(L, 1);
    lua_Integer first = 0, last = 0;
    if (!arg_int(L, 2, &first) || !arg_int(L, 3, &last) || first < 0 || last < 0 || first > 0xffffffffLL || last > 0xffffffffLL)
        return api_err(L, "content_alloc: first/last must be 0..0xffffffff");
    uint32_t out = 0;
    if (rm_host_content_alloc(m, kind, (uint32_t)first, (uint32_t)last, &out) != 0) {
        lua_pushnil(L); lua_pushstring(L, rm_host_last_error()); return 2;
    }
    lua_pushinteger(L, (lua_Integer)out); return 1;
}
// Global content metadata (P2): rm.content_meta(kind, id, json) attaches a descriptor to an ID claimed by this mod;
// rm.content_meta_get(kind, id) -> json, owner | nil; rm.content_list(kind) -> { {id, owner, meta}, ... }.
static int l_content_meta(lua_State *L) {
    RmMod *m = lua_mod(L);
    const char *kind = luaL_checkstring(L, 1);
    lua_Integer id = 0;
    if (!arg_int(L, 2, &id) || id < 0 || id > 0xffffffffLL) return api_err(L, "content_meta: id must be 0..0xffffffff");
    size_t len = 0; const char *json = luaL_checklstring(L, 3, &len);
    if (memchr(json, 0, len)) return api_err(L, "content_meta: embedded NUL");
    if (rm_host_content_meta_set(m, kind, (uint32_t)id, json) != 0) return api_err(L, "%s", rm_host_last_error());
    lua_pushboolean(L, 1); return 1;
}
static int l_content_meta_get(lua_State *L) {
    const char *kind = luaL_checkstring(L, 1);
    lua_Integer id = 0;
    if (!arg_int(L, 2, &id) || id < 0 || id > 0xffffffffLL) return api_err(L, "content_meta_get: id must be 0..0xffffffff");
    const char *owner = NULL;
    const char *json = rm_host_content_meta_get(kind, (uint32_t)id, &owner);
    if (!json) { lua_pushnil(L); lua_pushnil(L); return 2; }
    lua_pushstring(L, json);
    lua_pushstring(L, owner ? owner : "");
    return 2;
}
static int l_content_list(lua_State *L) {
    const char *kind = luaL_checkstring(L, 1);
    int n = rm_host_content_meta_count(kind);
    lua_createtable(L, n > 0 ? n : 0, 0);
    for (int i = 0; i < n; i++) {
        uint32_t id = 0; const char *owner = NULL, *json = NULL;
        if (!rm_host_content_meta_at(kind, i, &id, &owner, &json)) continue;
        lua_createtable(L, 0, 3);
        lua_pushinteger(L, (lua_Integer)id); lua_setfield(L, -2, "id");
        lua_pushstring(L, owner ? owner : ""); lua_setfield(L, -2, "owner");
        lua_pushstring(L, json ? json : ""); lua_setfield(L, -2, "meta");
        lua_rawseti(L, -2, i + 1);
    }
    return 1;
}
// P2.1 global equipment/content instances: rm.instance_create(kind, content_id, level, json?) -> id | nil, err;
// rm.instance_get(id) -> {id, kind, content_id, level, owner, meta} | nil; rm.instance_list([kind]) -> array;
// rm.instance_update(id, level, json?) -> true | nil, err; rm.instance_delete(id) -> true | nil, err.
// content_id follows the kind's claim range (U28a catalog-only u32; guest-bound kinds still u16/u8).
static void push_instance(lua_State *L, uint32_t id, const char *kind, uint32_t cid, uint32_t level, const char *owner, const char *json) {
    lua_createtable(L, 0, 6);
    lua_pushinteger(L, (lua_Integer)id); lua_setfield(L, -2, "id");
    lua_pushstring(L, kind ? kind : ""); lua_setfield(L, -2, "kind");
    lua_pushinteger(L, (lua_Integer)cid); lua_setfield(L, -2, "content_id");
    lua_pushinteger(L, (lua_Integer)level); lua_setfield(L, -2, "level");
    lua_pushstring(L, owner ? owner : ""); lua_setfield(L, -2, "owner");
    lua_pushstring(L, json ? json : ""); lua_setfield(L, -2, "meta");
}
static int l_instance_create(lua_State *L) {
    RmMod *m = lua_mod(L);
    const char *kind = luaL_checkstring(L, 1);
    lua_Integer cid = 0, level = 1;
    if (!arg_int(L, 2, &cid) || cid < 0 || cid > 0xffffffffLL) return api_err(L, "instance_create: content_id must be 0..0xffffffff");
    if (lua_gettop(L) >= 3 && !lua_isnil(L, 3) && (!arg_int(L, 3, &level) || level < 0 || level > 32))
        return api_err(L, "instance_create: level must be 0..32");
    const char *json = lua_gettop(L) >= 4 && !lua_isnil(L, 4) ? luaL_checkstring(L, 4) : NULL;
    uint32_t id = 0;
    if (rm_host_instance_create(m, kind, (uint32_t)cid, (uint32_t)level, json, &id) != 0) return api_err(L, "%s", rm_host_last_error());
    lua_pushinteger(L, (lua_Integer)id);
    return 1;
}
static int l_instance_get(lua_State *L) {
    lua_Integer id = 0;
    if (!arg_int(L, 1, &id) || id <= 0 || id > 0xffffffffLL) return api_err(L, "instance_get: invalid instance id");
    const char *kind = NULL, *owner = NULL, *json = NULL; uint32_t cid = 0, level = 0;
    if (!rm_host_instance_get((uint32_t)id, &kind, &cid, &level, &owner, &json)) { lua_pushnil(L); return 1; }
    push_instance(L, (uint32_t)id, kind, cid, level, owner, json);
    return 1;
}
static int l_instance_list(lua_State *L) {
    const char *kind = lua_gettop(L) >= 1 && !lua_isnil(L, 1) ? luaL_checkstring(L, 1) : NULL;
    int n = rm_host_instance_count(kind);
    lua_createtable(L, n > 0 ? n : 0, 0);
    for (int i = 0; i < n; i++) {
        uint32_t id = 0, cid = 0, level = 0; const char *k = NULL, *owner = NULL, *json = NULL;
        if (!rm_host_instance_at(i, kind, &id, &k, &cid, &level, &owner, &json)) continue;
        push_instance(L, id, k, cid, level, owner, json);
        lua_rawseti(L, -2, i + 1);
    }
    return 1;
}
static int l_instance_update(lua_State *L) {
    RmMod *m = lua_mod(L);
    lua_Integer id = 0, level = 0;
    if (!arg_int(L, 1, &id) || id <= 0 || id > 0xffffffffLL) return api_err(L, "instance_update: invalid instance id");
    if (!arg_int(L, 2, &level) || level < 0 || level > 32) return api_err(L, "instance_update: level must be 0..32");
    const char *json = lua_gettop(L) >= 3 && !lua_isnil(L, 3) ? luaL_checkstring(L, 3) : NULL;
    if (rm_host_instance_update(m, (uint32_t)id, (uint32_t)level, json) != 0) return api_err(L, "%s", rm_host_last_error());
    lua_pushboolean(L, 1);
    return 1;
}
static int l_instance_delete(lua_State *L) {
    RmMod *m = lua_mod(L);
    lua_Integer id = 0;
    if (!arg_int(L, 1, &id) || id <= 0 || id > 0xffffffffLL) return api_err(L, "instance_delete: invalid instance id");
    if (rm_host_instance_delete(m, (uint32_t)id) != 0) return api_err(L, "%s", rm_host_last_error());
    lua_pushboolean(L, 1);
    return 1;
}
static int l_patch_add(lua_State *L) {
    RmMod *m = lua_mod(L);
    lua_Integer addr;
    if (!arg_int(L, 1, &addr) || addr < 0 || addr > 0xfffffffeLL) return api_err(L, "patch_add: invalid guest address");
    uint8_t buf[64];
    int len = 0;
    if (lua_type(L, 2) == LUA_TSTRING) {
        size_t n = 0;
        const char *s = lua_tolstring(L, 2, &n);
        if (!s || n < 1 || n > sizeof buf) return api_err(L, "patch_add: byte string must be 1..64 bytes");
        memcpy(buf, s, n);
        len = (int)n;
    } else if (lua_type(L, 2) == LUA_TTABLE) {
        int n = (int)lua_rawlen(L, 2);
        if (n < 1 || n > (int)sizeof buf) return api_err(L, "patch_add: byte table must have 1..64 entries");
        for (int i = 0; i < n; i++) {
            lua_pushinteger(L, i + 1);
            lua_gettable(L, 2);
            lua_Integer v = 0;
            int ok = arg_int(L, -1, &v);
            lua_pop(L, 1);
            if (!ok || v < 0 || v > 255) return api_err(L, "patch_add: byte %d must be 0..255", i + 1);
            buf[i] = (uint8_t)v;
        }
        len = n;
    } else {
        return api_err(L, "patch_add: bytes must be a string or a table of 0..255");
    }
    const char *label = luaL_optstring(L, 3, "");
    int handle = 0;
    if (rm_host_patch_add(m, (uint32_t)addr, buf, len, label, &handle) != 0) return api_err(L, "%s", rm_host_last_error());
    lua_pushinteger(L, handle);
    return 1;
}

static int l_patch_remove(lua_State *L) {
    RmMod *m = lua_mod(L);
    lua_Integer handle;
    if (!arg_int(L, 1, &handle)) return api_err(L, "invalid patch handle");
    if (rm_host_patch_remove(m, (int)handle) != 0) return api_err(L, "%s", rm_host_last_error());
    lua_pushboolean(L, 1);
    return 1;
}

static void push_nvn_draw(lua_State *L, const RmNvnDrawInfo *d) {
    lua_newtable(L);
    lua_pushinteger(L, (lua_Integer)d->generation); lua_setfield(L, -2, "generation");
    lua_pushstring(L, d->what); lua_setfield(L, -2, "what");
    lua_pushinteger(L, (lua_Integer)d->lr); lua_setfield(L, -2, "lr");
    lua_pushinteger(L, (lua_Integer)d->count); lua_setfield(L, -2, "count");
    lua_pushinteger(L, (lua_Integer)d->index_buffer); lua_setfield(L, -2, "index_buffer");
    lua_pushinteger(L, (lua_Integer)d->vb_count); lua_setfield(L, -2, "vb_count");
    lua_newtable(L);
    for (int i = 0; i < (int)d->vb_count && i < 8; i++) {
        lua_newtable(L);
        lua_pushinteger(L, (lua_Integer)d->vb_addr[i]); lua_setfield(L, -2, "address");
        lua_pushinteger(L, (lua_Integer)d->vb_size[i]); lua_setfield(L, -2, "size");
        lua_rawseti(L, -2, i + 1);
    }
    lua_setfield(L, -2, "vb");
}
static int l_nvn_draws(lua_State *L) {
    RmNvnDrawInfo ring[RM_NVN_DRAW_RING];
    int max = 16;
    if (lua_gettop(L) >= 1) {
        lua_Integer n = luaL_checkinteger(L, 1);
        if (n < 1 || n > RM_NVN_DRAW_RING) return api_err(L, "nvn_draws: n must be 1..16");
        max = (int)n;
    }
    int n = rm_nvn_draws(ring, max);
    lua_createtable(L, n, 0);
    for (int i = 0; i < n; i++) { push_nvn_draw(L, &ring[i]); lua_rawseti(L, -2, i + 1); }
    return 1;
}

static int l_nvn_draw(lua_State *L) {
    RmNvnDrawInfo d;
    if (!rm_nvn_draw_get(&d)) { lua_pushnil(L); return 1; }
    push_nvn_draw(L, &d);
    return 1;
}

static int l_guest_read_bytes(lua_State *L) {
    RmMod *m = lua_mod(L);
    lua_Integer addr, len;
    if (!arg_int(L, 1, &addr) || addr < 0 || addr > 0xfffffffcLL) return api_err(L, "invalid guest address");
    if (!arg_int(L, 2, &len) || len < 1 || len > 4096) return api_err(L, "length must be 1..4096");
    char buf[4096];
    if (rm_host_guest_read_bytes(m, (uint32_t)addr, buf, (int)len) != 0) return api_err(L, "%s", rm_host_last_error());
    lua_pushlstring(L, buf, (size_t)len);
    return 1;
}

static int l_guest_write_bytes(lua_State *L) {
    RmMod *m = lua_mod(L);
    lua_Integer addr;
    if (!arg_int(L, 1, &addr) || addr < 0 || addr > 0xfffffffcLL) return api_err(L, "invalid guest address");
    size_t n = 0;
    const char *s = lua_type(L, 2) == LUA_TSTRING ? lua_tolstring(L, 2, &n) : NULL;
    if (!s || n < 1 || n > 4096) return api_err(L, "guest_write_bytes: byte string of 1..4096 required");
    if (rm_host_guest_write_bytes(m, (uint32_t)addr, s, (int)n) != 0) return api_err(L, "%s", rm_host_last_error());
    lua_pushboolean(L, 1);
    return 1;
}

// ----------------------------------------------------------------------------- loaded-mod queries (dependencies / interop)

static int l_mod_loaded(lua_State *L) {
    RmMod *m = lua_mod(L);
    const char *id = luaL_checkstring(L, 1);
    lua_pushboolean(L, rm_host_mod_loaded(m, id));
    return 1;
}

static int l_mod_version(lua_State *L) {
    RmMod *m = lua_mod(L);
    const char *id = luaL_checkstring(L, 1);
    const char *v = rm_host_mod_version(m, id);
    if (v) lua_pushstring(L, v);
    else lua_pushnil(L);
    return 1;
}

// ----------------------------------------------------------------------------- v18 capabilities / lifecycle / readiness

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

static const char *mod_state_name(int state) {
    switch (state) {
        case RM_MOD_STATE_ABSENT: return "absent";
        case RM_MOD_STATE_REGISTERING: return "registering";
        case RM_MOD_STATE_SETUP: return "setup";
        case RM_MOD_STATE_READY: return "ready";
        case RM_MOD_STATE_FAILED: return "failed";
        case RM_MOD_STATE_DISABLED: return "disabled";
        default: return "absent";
    }
}

// rm.capability(id) / rm.capability_flags(id): unknown, unavailable or invalid ids answer 0 (no error raised).
static int l_capability(lua_State *L) {
    lua_Integer id = 0;
    if (!arg_int(L, 1, &id) || id <= 0 || id > 0xffffffffLL) { lua_pushinteger(L, 0); return 1; }
    uint32_t supported = 0, version = 0, flags = 0;
    rm_host_capability_query((uint32_t)id, &supported, &version, &flags);
    lua_pushinteger(L, (lua_Integer)(supported ? version : 0));
    return 1;
}

static int l_capability_flags(lua_State *L) {
    lua_Integer id = 0;
    if (!arg_int(L, 1, &id) || id <= 0 || id > 0xffffffffLL) { lua_pushinteger(L, 0); return 1; }
    uint32_t supported = 0, version = 0, flags = 0;
    rm_host_capability_query((uint32_t)id, &supported, &version, &flags);
    lua_pushinteger(L, (lua_Integer)(supported ? flags : 0));
    return 1;
}

static int l_stage(lua_State *L) {
    const char *s = stage_name(rm_host_stage());
    lua_pushstring(L, s);
    return 1;
}

static int l_mod_ready(lua_State *L) {
    RmMod *m = lua_mod(L);
    const char *id = luaL_checkstring(L, 1);
    (void)m;
    lua_pushboolean(L, rm_host_mod_ready(id) ? 1 : 0);
    return 1;
}

static int l_mod_state(lua_State *L) {
    const char *id = luaL_checkstring(L, 1);
    int state = RM_MOD_STATE_ABSENT, stage = 0;
    if (rm_host_mod_state(id, &state, &stage, NULL, 0) != 0) state = RM_MOD_STATE_ABSENT;
    lua_pushstring(L, mod_state_name(state));
    return 1;
}

// rm.on_stage("setup"|"ready"|"shutdown", fn) -> handle | nil, err. Only during mod init/loading; the host
// owns the registry reference until the stage fires or the hook is removed/rolled back.
static int l_on_stage(lua_State *L) {
    RmMod *m = lua_mod(L);
    if (!m) return api_err(L, "on_stage: mod not initialized");
    if (m->active || m->failed || m->rollback_done) return api_err(L, "on_stage: only during mod init");
    const char *name = lua_type(L, 1) == LUA_TSTRING ? lua_tostring(L, 1) : NULL;
    int stage = -1;
    if (name && !strcmp(name, "setup")) stage = RM_STAGE_SETUP;
    else if (name && !strcmp(name, "ready")) stage = RM_STAGE_READY;
    else if (name && !strcmp(name, "shutdown")) stage = RM_STAGE_SHUTDOWN;
    if (stage < 0) return api_err(L, "on_stage: stage must be 'setup', 'ready' or 'shutdown'");
    if (lua_type(L, 2) != LUA_TFUNCTION) return api_err(L, "on_stage: callback function required");
    lua_pushvalue(L, 2);
    int ref = luaL_ref(L, LUA_REGISTRYINDEX);
    int handle = 0;
    if (rm_host_stage_hook_add_lua(m, stage, ref, &handle) != 0) {
        luaL_unref(L, LUA_REGISTRYINDEX, ref);
        return api_err(L, "%s", rm_host_last_error());
    }
    lua_pushinteger(L, (lua_Integer)handle);
    return 1;
}

// rm.stage_hook_remove(handle) -> bool. The host releases the Lua registry reference on success.
static int l_stage_hook_remove(lua_State *L) {
    RmMod *m = lua_mod(L);
    lua_Integer handle = 0;
    if (!m || !arg_int(L, 1, &handle) || handle <= 0 || handle > 0x7fffffffLL) { lua_pushboolean(L, 0); return 1; }
    lua_pushboolean(L, rm_host_stage_hook_remove_lua(m, (int)handle) == 0 ? 1 : 0);
    return 1;
}

// ----------------------------------------------------------------------------- sandbox setup

#include "runtime_mod_lua_effects.inc"

static void open_libs(lua_State *L, const char *mod_dir) {
    (void)mod_dir;
    static const luaL_Reg rm_funcs[] = {
        {"api_version", l_api_version},
        {"log", l_log},
        {"notify", l_notify},
        {"config_get_bool", l_config_get_bool},
        {"config_get_int", l_config_get_int},
        {"config_get_choice", l_config_get_choice},
        {"config_get_text", l_config_get_text},
        {"config_get_float", l_config_get_float},
        {"reset_settings", l_reset_settings},
        {"scene_bake_status", l_scene_bake_status},
        {"scene_bake_refresh", l_scene_bake_refresh},
        {"scene_environment_version", l_scene_environment_version},
#ifdef MHGU_SCENE_NR_033
        {"scene_nr_status", l_scene_nr_status},
#endif
        {"setting_bool", l_setting_bool},
        {"setting_int", l_setting_int},
        {"setting_choice", l_setting_choice},
        {"setting_text", l_setting_text},
        {"setting_float", l_setting_float},
        {"setting_action", l_setting_action},
        {"setting_locale", l_setting_locale},
        {"hook", l_hook},
        {"hook_insn", l_hook_insn},
        {"insn_remove", l_insn_remove},
        {"insn_skip", l_insn_skip},
        {"ui_panel", l_ui_panel},
        {"ui_page", l_ui_page},
        {"ui_remove", l_ui_remove},
        {"ui_text", l_ui_text},
        {"ui_button", l_ui_button},
        {"ui_checkbox", l_ui_checkbox},
        {"ui_slider", l_ui_slider},
        {"ui_input", l_ui_input},
        {"ui_select", l_ui_select},
        {"ui_table", l_ui_table},
        {"ui_tree", l_ui_tree},
        {"ui_tree_end", l_ui_tree_end},
        {"asset_read", l_asset_read},
        {"shared_set", l_shared_set},
        {"register_monsters_v2", l_register_monsters_v2},
        {"monster_observation_v1", l_monster_observation_v1},
        {"monster_op_v1", l_monster_op_v1},
        {"monster_action_v1", l_monster_action_v1},
        {"monster_world_v1", l_monster_world_v1},
        {"monster_combat_v1", l_monster_combat_v1},
        {"monster_pose_v1", l_monster_pose_v1},
        {"monster_action_state_v1", l_monster_action_state_v1},
        {"monster_trace_v1", l_monster_trace_v1},
        {"monster_cue_v1", l_monster_cue_v1},
        {"monster_spatial_v1", l_monster_spatial_v1},
        {"pcm_v1", l_pcm_v1},
        {"scene_atlas_v1", l_scene_atlas_v1},
        {"scene_submit_v1", l_scene_submit_v1},
        {"ui_panel_focus", l_panel_focus},
        {"register_controller_v1", l_register_controller},
        {"hud_text", l_hud_text}, {"hud_measure", l_hud_measure}, {"hud_rect", l_hud_rect},
        {"hud_circle", l_hud_circle}, {"hud_triangle", l_hud_triangle}, {"hud_image", l_hud_image},
        {"register_content", l_register_content},
        {"register_style_module_v1", l_register_style_module},
        {"forge_content", l_register_content},  // old name, same queue
        {"content_claim", l_content_claim},
        {"content_alloc", l_content_alloc},
        {"content_meta", l_content_meta},
        {"content_meta_get", l_content_meta_get},
        {"content_list", l_content_list},
        {"instance_create", l_instance_create},
        {"instance_get", l_instance_get},
        {"instance_list", l_instance_list},
        {"instance_update", l_instance_update},
        {"instance_delete", l_instance_delete},
        {"shared_get", l_shared_get},
        {"shared_delete", l_shared_delete},
        {"shared_exists", l_shared_exists},
        {"shared_keys", l_shared_keys},
        {"save_read", l_save_read},
        {"save_write", l_save_write},
        {"save_delete", l_save_delete},
        {"save_tx_begin", l_save_tx_begin},
        {"save_tx_write", l_save_tx_write},
        {"save_tx_delete", l_save_tx_delete},
        {"save_tx_commit", l_save_tx_commit},
        {"save_tx_discard", l_save_tx_discard},
        {"save_tx_status", l_save_tx_status},
        {"save_tx_recover", l_save_tx_recover},
        {"data_read", l_data_read},
        {"data_write", l_data_write},
        {"data_delete", l_data_delete},
        {"data_exists", l_data_exists},
        {"save_exists", l_save_exists},
        {"romfs_list", l_romfs_list},
        {"asset_list", l_asset_list},
        {"data_list", l_data_list},
        {"romfs_read", l_romfs_read},
        {"romfs_exists", l_romfs_exists},
        {"ui_texture", l_ui_texture},
        {"ui_texture_raw", l_ui_texture_raw},
        {"ui_texture_destroy", l_ui_texture_destroy},
        {"ui_font", l_ui_font},
        {"ui_font_raw", l_ui_font_raw},
        {"ui_font_use", l_ui_font_use},
        {"ui_image", l_ui_image},
        {"ui_image_at", l_ui_image_at},
        {"ui_space", l_ui_space},
        {"ui_rect", l_ui_rect},
        {"ui_line", l_ui_line},
        {"ui_text_at", l_ui_text_at},
        {"ui_progress", l_ui_progress},
        {"ui_content_w", l_ui_content_w},
        {"ui_content_h", l_ui_content_h},
        {"input_down", l_input_down},
        {"input_pressed", l_input_pressed},
        {"input_released", l_input_released},
        {"input_mouse", l_input_mouse},
        {"input_mouse_free", l_input_mouse_free},
        {"input_sticks", l_input_sticks},
        {"input_touch", l_input_touch},
        {"input_key_pressed", l_input_key_pressed},
        {"keybind_rows", l_keybind_rows},
        {"keybind_get", l_keybind_get},
        {"keybind_mod", l_keybind_mod},
        {"keybind_set", l_keybind_set},
        {"net_tcp_connect", l_net_tcp_connect},
        {"net_tcp_listen", l_net_tcp_listen},
        {"net_accept", l_net_accept},
        {"net_send", l_net_send},
        {"net_recv", l_net_recv},
        {"net_udp_open", l_net_udp_open},
        {"net_sendto", l_net_sendto},
        {"net_recvfrom", l_net_recvfrom},
        {"net_close", l_net_close},
        {"net_resolve", l_net_resolve},
        {"quest_party", l_quest_party},
        {"camera_watch", l_camera_watch}, {"camera", l_camera},
        {"net_ldn_status", l_net_ldn_status},
        {"net_ldn_open", l_net_ldn_open},
        {"net_ldn_send", l_net_ldn_send},
        {"net_ldn_sendto", l_net_ldn_sendto},
        {"net_ldn_recv", l_net_ldn_recv},
        {"net_ldn_close", l_net_ldn_close},
        {"proxy_create", l_proxy_create},
        {"proxy_ready", l_proxy_ready},
        {"proxy_model", l_proxy_model},
        {"proxy_draw", l_proxy_draw},
        {"proxy_destroy", l_proxy_destroy},
        {"style_query", l_style_query},
        {"style_filter", l_style_filter},
        {"hook_remove", l_hook_remove},
        {"event", l_event},
        {"event_remove", l_event_remove},
        {"call_arg", l_call_arg},
        {"call_set_arg", l_call_set_arg},
        {"call_result", l_call_result},
        {"call_set_result", l_call_set_result},
        {"call_arg_vfp", l_call_arg_vfp},
        {"call_set_arg_vfp", l_call_set_arg_vfp},
        {"call_result_vfp", l_call_result_vfp},
        {"call_set_result_vfp", l_call_set_result_vfp},
        {"call_next", l_call_next},
        {"call_skip", l_call_skip},
        {"guest_read_u32", l_guest_read_u32},
        {"guest_write_u32", l_guest_write_u32},
        {"nvn_draw", l_nvn_draw},
        {"nvn_draws", l_nvn_draws},
        {"guest_read_bytes", l_guest_read_bytes},
        {"guest_write_bytes", l_guest_write_bytes},
        {"patch_add", l_patch_add},
        {"patch_remove", l_patch_remove},
        {"guest_call", l_guest_call},
        {"call_point", l_call_point},
        {"guest_call_raw", l_guest_call_raw},
        {"call_point_raw", l_call_point_raw},
        {"shader_override", l_shader_override},
        {"touch_button_add", l_touch_button_add},
        {"touch_button_set", l_touch_button_set},
        {"touch_button_remove", l_touch_button_remove},
        {"touch_button_state", l_touch_button_state},
        {"touch_points", l_touch_points},
        {"touch_events", l_touch_events},
        {"shader_patch", l_shader_patch},
        {"shader_clear", l_shader_clear},
        {"guest_alloc", l_guest_alloc},
        {"guest_arena_stats", l_guest_arena_stats},
        {"guest_free", l_guest_free},
        {"guest_exec", l_guest_exec},
        {"guest_call_fp", l_guest_call_fp},
        {"hit_context", l_hit_context},
        {"guest_scan", l_guest_scan},
        {"point_addr", l_point_addr},
        {"game_base", l_game_base},
        {"mod_loaded", l_mod_loaded},
        {"mod_version", l_mod_version},
        {"capability", l_capability},
        {"capability_flags", l_capability_flags},
        {"stage", l_stage},
        {"mod_ready", l_mod_ready},
        {"mod_state", l_mod_state},
        {"on_stage", l_on_stage},
        {"stage_hook_remove", l_stage_hook_remove},
        {NULL, NULL},
    };
    // Trust model (user decision): no sandbox. Full Lua/LuaJIT standard libraries, including io/os/debug/
    // package/require; run a mod = trust it, as in the Minecraft Java mod scene. Keep error isolation (pcall)
    // and optional limits only as optional developer safeguards.
    luaL_openlibs(L);
    lua_newtable(L);
    for (const luaL_Reg *r = rm_funcs; r->name; r++) {
        lua_pushcfunction(L, r->func);
        lua_setfield(L, -2, r->name);
    }
    fx_lib(L);
    lua_pushinteger(L, RM_HOOK_BEFORE);
    lua_setfield(L, -2, "BEFORE");
    lua_pushinteger(L, RM_HOOK_AROUND);
    lua_setfield(L, -2, "AROUND");
    lua_pushinteger(L, RM_HOOK_AFTER);
    lua_setfield(L, -2, "AFTER");
    lua_pushinteger(L, RM_HOOK_REPLACE);
    lua_setfield(L, -2, "REPLACE");
    lua_pushinteger(L, RM_HOOK_OVERRIDE);
    lua_setfield(L, -2, "OVERRIDE");
#define CONSTANT(k) do { lua_pushnumber(L, RM_##k); lua_setfield(L, -2, #k); } while (0)
    CONSTANT(HOOK_SPAWN); CONSTANT(HOOK_AREA); CONSTANT(HOOK_PART); CONSTANT(HOOK_REQUEST);
    CONSTANT(HOOK_TICK); CONSTANT(HOOK_DESTROY); CONSTANT(HOOK_PREDICATE); CONSTANT(HOOK_EFFECT);
    CONSTANT(HOOK_QUERY); CONSTANT(HOOK_BUILDUP); CONSTANT(HOOK_REACTION); CONSTANT(HOOK_DEATH);
    CONSTANT(HOOK_FLINCH); CONSTANT(HOOK_SECONDARY); CONSTANT(HOOK_PAINT); CONSTANT(HOOK_COMPLETE);
    CONSTANT(HOOK_MAP_JOINT); CONSTANT(HOOK_BGM); CONSTANT(HOOK_PACK); CONSTANT(HOOK_UNPACK);
    CONSTANT(HOOK_PUBLISH); CONSTANT(HOOK_RECEIVE); CONSTANT(HOOK_DAMAGE); CONSTANT(HOOK_AUTHORITY);
    CONSTANT(HOOK_HUNTER_HIT); CONSTANT(HOOK_CREDIT); CONSTANT(HOOK_ATTACK_BONUS);
    CONSTANT(HOOK_BEFORE_AILMENTS); CONSTANT(HOOK_RESOLVE_REACTION); CONSTANT(HOOK_BEFORE_LOOK);
    CONSTANT(HOOK_EMC); CONSTANT(HOOK_AI_BEFORE); CONSTANT(HOOK_AI_AFTER);
    CONSTANT(HOOK_PART_STATE); CONSTANT(HOOK_COLLISION); CONSTANT(HOOK_CHECK_ACTION);
    CONSTANT(HOOK_SNAPSHOT); CONSTANT(HOOK_CHECK_SNAPSHOT); CONSTANT(HOOK_AI_SET);
    CONSTANT(HOOK_PAINT_APPLY); CONSTANT(HOOK_AILMENT_METER);
    CONSTANT(HOOK_CREATE); CONSTANT(HOOK_THINK); CONSTANT(HOOK_DRIVE);
    CONSTANT(HOOK_CODEC_PACK); CONSTANT(HOOK_CODEC_CHECK); CONSTANT(HOOK_CODEC_UNPACK);
    CONSTANT(HOOK_CODEC_PUBLISH); CONSTANT(HOOK_CODEC_VALIDATE); CONSTANT(HOOK_CODEC_RECEIVE);
    CONSTANT(HOOK_MODEL_READY); CONSTANT(HOOK_BEFORE_DAMAGE); CONSTANT(HOOK_DAMAGE_RESULT);
    CONSTANT(HOOK_CAPTURE_CHECK); CONSTANT(HOOK_HUNT_RESULT); CONSTANT(HOOK_RIDE);
    CONSTANT(HOOK_METER_CHANGE); CONSTANT(HOOK_GROUP_CHANGE); CONSTANT(HOOK_WAVE_RESULT);
    CONSTANT(HOOK_BATCH_RESULT);
    CONSTANT(HOOK_EXCHANGE); CONSTANT(HOOK_EXCHANGE_RESULT); CONSTANT(HOOK_HIT_ACCEPTED);
    CONSTANT(MOP_ACTION); CONSTANT(MOP_TARGET); CONSTANT(MOP_SIGHT);
    CONSTANT(MOP_RECOGNITION); CONSTANT(MOP_PITFALL); CONSTANT(MOP_HIT);
    CONSTANT(MOP_EMC); CONSTANT(MOP_SPECIES); CONSTANT(MOP_RECORD);
    CONSTANT(MOP_RAGE); CONSTANT(MOP_RESTART_AILMENT); CONSTANT(MOP_SET_RAGE);
    CONSTANT(MOP_EXTEND_RAGE); CONSTANT(MOP_RESTORE_DETECTION); CONSTANT(MOP_OPEN_CHANNEL);
    CONSTANT(MOP_EXTEND_CHANNEL); CONSTANT(MOP_CLOSE_CHANNEL); CONSTANT(MOP_CHANNEL_HIT);
    CONSTANT(MOP_FOLLOW_JOINT); CONSTANT(MOP_RELEASE_PARENT); CONSTANT(MOP_COLLISION_ADD);
    CONSTANT(MOP_COLLISION_ENABLE); CONSTANT(MOP_COLLISION_MATRIX); CONSTANT(MOP_COLLISION_REMOVE);
    CONSTANT(MOP_MOTION_POSE); CONSTANT(MOP_MOTION_SEQUENCE); CONSTANT(MOP_RESTART_SEQUENCE);
    CONSTANT(MOP_FINISH_SLAIN); CONSTANT(MOP_CARVE_VOLUME); CONSTANT(MOP_PROFILE);
    CONSTANT(MOP_PROGRAM); CONSTANT(MOP_OVERLAY);
    CONSTANT(MOP_CONTEXT); CONSTANT(MOP_MOTION); CONSTANT(MOP_JOINT);
    CONSTANT(MOP_FOCUS); CONSTANT(MOP_MEMBER); CONSTANT(MOP_ROSTER);
    CONSTANT(MOP_TRACE); CONSTANT(MOP_GROUND); CONSTANT(MOP_DRAW);
    CONSTANT(MOP_MATERIAL); CONSTANT(MOP_TRANSITION); CONSTANT(MOP_PLAY);
    CONSTANT(MOP_SPEED); CONSTANT(MOP_WORLD_CREATE); CONSTANT(MOP_WORLD_UPDATE);
    CONSTANT(MOP_WORLD_STATE); CONSTANT(MOP_WORLD_CANCEL); CONSTANT(MOP_INITIALIZE);
    CONSTANT(MOP_HOOK_GATE); CONSTANT(MOP_CONTROL); CONSTANT(MOP_METER);
    CONSTANT(MOP_RIDING); CONSTANT(MOP_NODE); CONSTANT(MOP_NODE_STATE);
    CONSTANT(MOP_NODE_CLOSE); CONSTANT(MOP_GROUP); CONSTANT(MOP_GROUP_STATE);
    CONSTANT(MOP_WAVE); CONSTANT(MOP_RESOURCE);
    CONSTANT(MOP_EXCHANGE); CONSTANT(MOP_CARRY);
    CONSTANT(MONSTER_ENTRY); CONSTANT(MONSTER_END); CONSTANT(MONSTER_TARGET);
    CONSTANT(MONSTER_DAMAGE); CONSTANT(MONSTER_ENRAGED); CONSTANT(MONSTER_REACTION);
    CONSTANT(MONSTER_SLAIN); CONSTANT(MONSTER_RETIRED); CONSTANT(MONSTER_AREA_CHANGED);
    CONSTANT(MONSTER_SPAWN); CONSTANT(MONSTER_SUSPEND); CONSTANT(MONSTER_SEEK);
    CONSTANT(MONSTER_CAPTURED); CONSTANT(MONSTER_RIDING); CONSTANT(MONSTER_DEFAULT);
    CONSTANT(OBS_PREVIOUS); CONSTANT(OBS_MOTION_END); CONSTANT(OBS_LIMIT); CONSTANT(OBS_REPLACED);
    CONSTANT(OBS_LOOP); CONSTANT(OBS_RELEASE); CONSTANT(OBS_REWIND); CONSTANT(OBS_POSE_ENTRY);
    CONSTANT(OBS_LISTENER); CONSTANT(OBS_CAMERA); CONSTANT(OBS_LOCAL_HIT); CONSTANT(OBS_EXTRA_JOINTS);
    CONSTANT(CUE_NONE); CONSTANT(CUE_CROSSED); CONSTANT(CUE_TAIL);
    CONSTANT(WORLD_EXTENDED_MOVES);
    CONSTANT(ACTION_LAUNCH); CONSTANT(ACTION_ATTACK); CONSTANT(ACTION_RESHAPE);
    CONSTANT(ACTION_FLIGHT); CONSTANT(ACTION_PROBE); CONSTANT(ACTION_TARGET); CONSTANT(ACTION_THREAT);
    CONSTANT(ACTION_VITALS); CONSTANT(ACTION_PART); CONSTANT(ACTION_ZONE); CONSTANT(ACTION_AILMENT);
    CONSTANT(TARGET_PALICO); CONSTANT(ACTION_JOINT); CONSTANT(ACTION_FOLLOW);
    CONSTANT(EVENT_SETTLEMENT); CONSTANT(WORLD_ROSTER); CONSTANT(WORLD_EVENTS);
    CONSTANT(AILMENT_TIMER); CONSTANT(AILMENT_POISON); CONSTANT(AILMENT_SLEEP);
    CONSTANT(AILMENT_PARALYSIS); CONSTANT(AILMENT_STUN); CONSTANT(AILMENT_EXHAUST);
    CONSTANT(AILMENT_CURE_POISON); CONSTANT(AILMENT_FLASH); CONSTANT(AILMENT_TRAP);
    CONSTANT(ACTION_REINFORCE); CONSTANT(WORLD_REINFORCE_QUEUED);
    CONSTANT(ACTION_RELOCATE); CONSTANT(WORLD_RELOCATE_REQUESTED);
    CONSTANT(ACTION_WITHDRAW); CONSTANT(WORLD_WITHDRAW_REQUESTED);
    CONSTANT(ACTION_SYNC); CONSTANT(WORLD_SYNC); CONSTANT(EVENT_REPLICA); CONSTANT(MONSTER_REPLICA);
    CONSTANT(ACTION_CAMERA); CONSTANT(ACTION_STAGE_BREAK); CONSTANT(ACTION_HURT_BONE); CONSTANT(WORLD_STAGE_TRIGGERED);
    CONSTANT(ACTION_IMPACT); CONSTANT(FLIGHT_TAKEOFF); CONSTANT(FLIGHT_MOVE); CONSTANT(FLIGHT_HOVER);
    CONSTANT(FLIGHT_LAND); CONSTANT(TARGET_AUTO); CONSTANT(TARGET_LOCK); CONSTANT(TARGET_CLEAR);
    CONSTANT(WORLD_FLYING); CONSTANT(WORLD_BLOCKED); CONSTANT(WORLD_FLOOR); CONSTANT(WORLD_PROBED);
    CONSTANT(WORLD_HIT); CONSTANT(WORLD_PROBE_FLOOR); CONSTANT(EVENT_DAMAGE); CONSTANT(EVENT_HUNTER_HIT);
    CONSTANT(EVENT_PROJECTILE_HIT);
    CONSTANT(ACTION_CANCEL); CONSTANT(ACTION_BONE); CONSTANT(ACTION_MATERIAL);
    CONSTANT(ACTION_HIT_ZONE); CONSTANT(ACTION_BREAK_HP); CONSTANT(ACTION_TRAP_BONUS); CONSTANT(ACTION_POSE_PAIR);
    CONSTANT(ACTION_REACTION_GUARD); CONSTANT(GUARD_FLINCH); CONSTANT(GUARD_SECONDARY);
    CONSTANT(COMBAT_GUARDED); CONSTANT(COMBAT_REACTION);
    lua_pushinteger(L, RM_POSE_CAMERA_V1); lua_setfield(L, -2, "POSE_CAMERA");
    CONSTANT(ACTION_GRIP_JOINT); CONSTANT(ACTION_GRIP_TRACK); CONSTANT(HUNTER_SLAMMED);
    CONSTANT(ACTION_REACTION_TRACK); CONSTANT(HUNTER_SOLO); CONSTANT(HUNTER_REACTION_READY);
    CONSTANT(HUNTER_REACTION_ACTIVE); CONSTANT(HUNTER_STRUGGLE); CONSTANT(HUNTER_COLD_IMMUNE); CONSTANT(HUNTER_HOT_DRINK);
    CONSTANT(ACTION_AIR_STEP); CONSTANT(MONSTER_IN_FLIGHT); CONSTANT(MONSTER_LANDED);
    CONSTANT(ACTION_SLOTS); CONSTANT(ACTION_LIMIT); CONSTANT(ACTION_OVERRIDE);
    CONSTANT(ACTION_PIERCE); CONSTANT(ACTION_IGNORE_TERRAIN);
    CONSTANT(ACTION_CLIP_TERRAIN);
    CONSTANT(TRACE_HIT); CONSTANT(TRACE_INITIAL); CONSTANT(TRACE_NORMAL); CONSTANT(TRACE_SURFACE);
    CONSTANT(TRACE_DEFAULT_LAYERS); CONSTANT(TRACE_BUDGET);
    CONSTANT(MATERIAL_COLOR); CONSTANT(MATERIAL_LIGHT);
    CONSTANT(MATERIAL_BASE_MAP); CONSTANT(MATERIAL_NORMAL_MAP); CONSTANT(MATERIAL_SPECULAR_MAP);
    CONSTANT(ACTION_IDLE); CONSTANT(ACTION_ACTIVE); CONSTANT(ACTION_HIT);
    CONSTANT(ACTION_TERRAIN); CONSTANT(ACTION_EXPIRED); CONSTANT(ACTION_CANCELLED); CONSTANT(ACTION_REJECTED);
    CONSTANT(CONTROL_SPEED); CONSTANT(CONTROL_TURN); CONSTANT(CONTROL_RAGE);
    CONSTANT(CONTROL_ZONES); CONSTANT(CONTROL_DETACH); CONSTANT(CONTROL_REACTION);
    CONSTANT(CONTROL_SPAWN_HP); CONSTANT(CONTROL_TRAVEL); CONSTANT(CONTROL_DROP);
    CONSTANT(CONTROL_SHAKE); CONSTANT(CONTROL_GRIP); CONSTANT(CONTROL_GRIP_TUMBLE);
    CONSTANT(HUNTER_ACTIVE);
    CONSTANT(HUNTER_AIRBORNE); CONSTANT(MONSTER_BLIND); CONSTANT(MONSTER_ASLEEP);
    CONSTANT(MONSTER_PARALYZED); CONSTANT(MONSTER_STUNNED); CONSTANT(HUNTER_RESTRAINED);
    CONSTANT(MONSTER_SHOCK_TRAP);
    CONSTANT(CONTROL_GATHER); CONSTANT(CONTROL_PLATFORM); CONSTANT(CONTROL_CARRY);
    CONSTANT(CARRY_ACTIVE); CONSTANT(CARRY_RELEASING); CONSTANT(CARRY_RELEASED);
    CONSTANT(HUNTER_HIT); CONSTANT(HUNTER_GUIDED); CONSTANT(HUNTER_STUNNED); CONSTANT(GATHER_ACTIVE); CONSTANT(GATHER_SPENT);
    CONSTANT(PCM_STORE); CONSTANT(PCM_PLAY); CONSTANT(PCM_STOP);
    CONSTANT(PCM_QUERY_SPATIAL); CONSTANT(PCM_PLAY_SPATIAL); CONSTANT(PCM_UPDATE_SPATIAL);
    CONSTANT(PCM_QUERY_MIX); CONSTANT(PCM_SET_MIX); CONSTANT(PCM_PLAY_MIX);
    CONSTANT(PCM_UPDATE_MIX); CONSTANT(PCM_SET_MIX_GUARDED);
    CONSTANT(PCM_MIX_V1); CONSTANT(PCM_MIX_GUARDED_V1);
    CONSTANT(SCENE_VERSION_V1); CONSTANT(SCENE_ADDITIVE_V1); CONSTANT(SCENE_RADIAL_V1);
    CONSTANT(SCENE_TEXTURED_V1); CONSTANT(SCENE_MAX_SIDE_V1); CONSTANT(SCENE_MAX_VERTICES_V1);
    CONSTANT(SCENE_DEPTH_FADE_V1); CONSTANT(SCENE_SOFT_EDGE_V1);
#undef CONSTANT
    lua_setglobal(L, "rm");
}

// ----------------------------------------------------------------------------- init / close / callbacks

int rm_lua_init(RmMod *mod, char *err, size_t err_size) {
    err[0] = 0;
    const int is_jit_build =
#ifdef RM_USE_LUAJIT
        1;
#else
        0;
#endif
    if (mod->engine[0] && strcmp(mod->engine, "auto") && strcmp(mod->engine, "lua54") && strcmp(mod->engine, "luajit")) {
        snprintf(err, err_size, "unknown engine '%s'", mod->engine);
        return -1;
    }
    if (is_jit_build && !strcmp(mod->engine, "lua54")) {
        snprintf(err, err_size, "this build has the LuaJIT backend; engine=lua54 needs a build with RM_LUA=lua54");
        return -1;
    }
    if (!is_jit_build && !strcmp(mod->engine, "luajit")) {
        snprintf(err, err_size, "this build has the Lua 5.4 backend; engine=luajit is desktop-only");
        return -1;
    }
    RmModLua *p = calloc(1, sizeof *p);
    if (!p) { snprintf(err, err_size, "out of memory"); return -1; }
    mod->lua_priv = p;
    p->alloc.limit = (size_t)mod->memory_max;
    p->jit_on =
#ifdef RM_USE_LUAJIT
        (mod->jit != 0);
#else
        0;
#endif
    p->L = lua_newstate(rm_alloc, &p->alloc);
    if (!p->L) { snprintf(err, err_size, "cannot create Lua state"); free(p); mod->lua_priv = NULL; return -1; }
    lua_State *L = p->L;
    lua_pushlightuserdata(L, (void *)&g_rm_mod_key);
    lua_pushlightuserdata(L, mod);
    lua_rawset(L, LUA_REGISTRYINDEX);
    lua_atpanic(L, lua_panic);
    open_libs(L, mod->dir);
    // let Lua require other files in this mod folder (<mod>/foo.lua, <mod>/foo/init.lua) plus the normal paths
    {
        lua_getglobal(L, "package");
        if (lua_istable(L, -1)) {
            lua_getfield(L, -1, "path");
            const char *old = lua_isstring(L, -1) ? lua_tostring(L, -1) : "";
            char path[4096];
            snprintf(path, sizeof path, "%s/?.lua;%s/?/init.lua;%s", mod->dir, mod->dir, old);
            lua_pop(L, 1);
            lua_pushstring(L, path);
            lua_setfield(L, -2, "path");
        }
        lua_pop(L, 1);
    }
#ifdef RM_USE_LUAJIT
    luaJIT_setmode(L, 0, LUAJIT_MODE_ENGINE | (p->jit_on ? LUAJIT_MODE_ON : LUAJIT_MODE_OFF));
#endif
    if (mod->instruction_limit || mod->timeout_ms > 0) lua_sethook(L, limit_hook, LUA_MASKCOUNT, 500);
    FILE *f = fopen(mod->lua_path, "rb");
    if (!f) { snprintf(err, err_size, "cannot read %s", mod->lua_path); rm_lua_close(mod); return -1; }
    if (fseek(f, 0, SEEK_END) != 0) { fclose(f); rm_lua_close(mod); return -1; }
    long n = ftell(f);
    if (n < 0 || n > 1024 * 1024) { fclose(f); snprintf(err, err_size, "script too large"); rm_lua_close(mod); return -1; }
    if (fseek(f, 0, SEEK_SET) != 0) { fclose(f); rm_lua_close(mod); return -1; }
    char *src = malloc((size_t)n + 1);
    if (!src) { fclose(f); rm_lua_close(mod); return -1; }
    if (fread(src, 1, (size_t)n, f) != (size_t)n) { fclose(f); free(src); rm_lua_close(mod); return -1; }
    fclose(f);
    src[n] = 0;
    int st = luaL_loadbufferx(L, src, (size_t)n, "@main.lua", "t");
    free(src);
    if (st != LUA_OK) {
        const char *msg = lua_tostring(L, -1);
        snprintf(err, err_size, "syntax error: %.280s", msg ? msg : "?");
        lua_pop(L, 1);
        rm_lua_close(mod);
        return -1;
    }
    budget_push(mod);
    p->fx_register = 1;
    st = lua_pcall(L, 0, 0, 0);
    p->fx_register = 0;
    budget_pop(mod);
    if (st != LUA_OK) {
        const char *msg = lua_tostring(L, -1);
        snprintf(err, err_size, "%.300s", msg ? msg : "(error)");
        lua_pop(L, 1);
        rm_lua_close(mod);
        return -1;
    }
    return 0;
}

void rm_lua_close(RmMod *mod) {
    RmModLua *p = (RmModLua *)mod->lua_priv;
    if (!p) return;
    rm_script_fx_close(mod);
    if (p->L) lua_close(p->L);
    free(p);
    mod->lua_priv = NULL;
}

int rm_lua_call_hook(RmMod *mod, int fn_ref, uint32_t call_id, int point_id, char *err, size_t err_size) {
    RmModLua *p = (RmModLua *)mod->lua_priv;
    if (!p || !p->L) { snprintf(err, err_size, "mod not initialized"); return -1; }
    lua_State *L = p->L;
    lua_rawgeti(L, LUA_REGISTRYINDEX, fn_ref);
    lua_pushinteger(L, (lua_Integer)call_id);
    lua_pushinteger(L, (lua_Integer)point_id);
    budget_push(mod);
    int st = lua_pcall(L, 2, 0, 0);
    budget_pop(mod);
    if (st != LUA_OK) {
        const char *msg = lua_tostring(L, -1);
        snprintf(err, err_size, "%.280s", msg ? msg : "(error)");
        lua_pop(L, 1);
        return -1;
    }
    return 0;
}

int rm_lua_call_ui(RmMod *mod, int fn_ref, char *err, size_t err_size) {
    RmModLua *p = (RmModLua *)mod->lua_priv;
    if (!p || !p->L) { snprintf(err, err_size, "mod not initialized"); return -1; }
    lua_State *L = p->L;
    lua_rawgeti(L, LUA_REGISTRYINDEX, fn_ref);
    budget_push(mod);
    int st = lua_pcall(L, 0, 0, 0);
    budget_pop(mod);
    if (st != LUA_OK) {
        const char *msg = lua_tostring(L, -1);
        snprintf(err, err_size, "%.280s", msg ? msg : "(error)");
        lua_pop(L, 1);
        return -1;
    }
    return 0;
}

int rm_lua_call_event(RmMod *mod, int fn_ref, const char *name, double dt, char *err, size_t err_size) {
    RmModLua *p = (RmModLua *)mod->lua_priv;
    if (!p || !p->L) { snprintf(err, err_size, "mod not initialized"); return -1; }
    lua_State *L = p->L;
    lua_rawgeti(L, LUA_REGISTRYINDEX, fn_ref);
    lua_newtable(L);
    lua_pushstring(L, name);
    lua_setfield(L, -2, "name");
    lua_pushnumber(L, (lua_Number)dt);
    lua_setfield(L, -2, "dt");
    budget_push(mod);
    int st = lua_pcall(L, 1, 0, 0);
    budget_pop(mod);
    if (st != LUA_OK) {
        const char *msg = lua_tostring(L, -1);
        snprintf(err, err_size, "%.280s", msg ? msg : "(error)");
        lua_pop(L, 1);
        return -1;
    }
    return 0;
}

// v18 stage hooks: the host calls this once when the stage fires, then releases the registry ref. Errors are
// contained (pcall + log) and never stop the host; stage hook failures do not disable the mod's hooks/events.
void rm_lua_stage_hook_invoke(RmMod *mod, int fn_ref, int stage) {
    RmModLua *p = mod ? (RmModLua *)mod->lua_priv : NULL;
    if (!p || !p->L || fn_ref < 0) return;
    lua_State *L = p->L;
    lua_rawgeti(L, LUA_REGISTRYINDEX, fn_ref);
    lua_pushstring(L, stage_name(stage));
    budget_push(mod);
    int st = lua_pcall(L, 1, 0, 0);
    budget_pop(mod);
    if (st != LUA_OK) {
        const char *msg = lua_tostring(L, -1);
        char b[360];
        snprintf(b, sizeof b, "stage hook '%s' error: %.280s", stage_name(stage), msg ? msg : "(error)");
        rm_host_log(mod, 0, b);
        lua_pop(L, 1);
    }
}

void rm_lua_stage_hook_release(RmMod *mod, int fn_ref) {
    RmModLua *p = mod ? (RmModLua *)mod->lua_priv : NULL;
    if (!p || !p->L || fn_ref < 0) return;
    luaL_unref(p->L, LUA_REGISTRYINDEX, fn_ref);
}

const char *rm_lua_backend_name(void) { return RM_BACKEND_NAME; }
