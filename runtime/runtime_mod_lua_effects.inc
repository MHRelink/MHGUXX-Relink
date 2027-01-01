// Lua front end only. No Lua object, raw backend address or callback crosses
// the playback lock. Numbers are checked before narrowing for LuaJIT and 5.4.
#include "runtime_mod_effects.h"

static int l_fx_available(lua_State *L) {
    lua_pushboolean(L, rm_script_fx_available());
    return 1;
}

static int fx_uint(lua_State *L, int i, uint32_t *out) {
    if (lua_type(L, i) != LUA_TNUMBER) return 0;
    lua_Number v = lua_tonumber(L, i);
    if (!(v >= 0 && v <= UINT32_MAX) || v != (uint32_t)v) return 0;
    *out = (uint32_t)v;
    return 1;
}

static int fx_float(lua_State *L, int i, float *out) {
    if (lua_type(L, i) != LUA_TNUMBER) return 0;
    lua_Number v = lua_tonumber(L, i);
    if (!(v >= -FLT_MAX && v <= FLT_MAX)) return 0;
    *out = (float)v;
    return 1;
}

static int fx_vector(lua_State *L, int i, float *v, int n) {
    if (!lua_istable(L, i) || lua_rawlen(L, i) != (size_t)n) return 0;
    if (i < 0) i += lua_gettop(L) + 1;
    for (int j = 0; j < n; ++j) {
        lua_rawgeti(L, i, j + 1);
        int ok = fx_float(L, -1, &v[j]);
        lua_pop(L, 1);
        if (!ok) return 0;
    }
    return 1;
}

static int fx_options(lua_State *L, RmFxCommandV1 *c) {
    if (lua_isnoneornil(L, 3)) return 1;
    if (!lua_istable(L, 3)) return 0;
    lua_pushnil(L);
    while (lua_next(L, 3)) {
        if (lua_type(L, -2) != LUA_TSTRING) return 0;
        size_t n;
        const char *k = lua_tolstring(L, -2, &n);
        if (strlen(k) != n) return 0;
        int ok;
        if (!strcmp(k, "scale")) ok = fx_float(L, -1, &c->scale);
        else if (!strcmp(k, "gain")) ok = fx_float(L, -1, &c->gain);
        else if (!strcmp(k, "speed")) ok = fx_float(L, -1, &c->speed);
        else if (!strcmp(k, "yaw")) ok = fx_float(L, -1, &c->yaw);
        else if (!strcmp(k, "seed")) ok = fx_uint(L, -1, &c->seed);
        else if (!strcmp(k, "inputs")) {
            c->flags |= RM_FX_WITH_INPUTS;
            ok = fx_vector(L, -1, c->inputs, 4);
        } else if (!strcmp(k, "tint")) {
            c->flags |= RM_FX_WITH_TINT;
            ok = fx_vector(L, -1, c->rgb, 3);
        } else return 0;
        lua_pop(L, 1);
        if (!ok) return 0;
    }
    return 1;
}

static int l_fx_load(lua_State *L) {
    RmMod *mod = lua_mod(L);
    RmModLua *p = mod->lua_priv;
    if (!p || !p->fx_register) return api_err(L, "fx.load: registration only");
    if (!rm_script_fx_available()) return api_err(L, "fx.load: unavailable");
    if (lua_type(L, 1) != LUA_TSTRING || (!lua_isnoneornil(L, 2) && !lua_istable(L, 2)))
        return api_err(L, "fx.load: expected path and optional texture list");
    size_t len;
    const char *path = lua_tolstring(L, 1, &len);
    if (len <= 8 || len >= 8 + 160 || strlen(path) != len || strncmp(path, "effects/", 8))
        return api_err(L, "fx.load: expected effects/<name>.efkefc");
    path += 8;
    const char *base = strrchr(path, '/');
    base = base ? base + 1 : path;
    char dir[160] = {0};
    memcpy(dir, path, (size_t)(base - path));
    size_t count = lua_istable(L, 2) ? lua_rawlen(L, 2) : 0;
    if (count >= RM_FX_FILES) return api_err(L, "fx.load: too many textures");
    // Keep the temporary array under the Lua allocator and its normal limits.
    int have_list = lua_istable(L, 2);
    RmFxFileV1 *files = lua_newuserdata(L, (1 + count) * sizeof *files);
    memset(files, 0, (1 + count) * sizeof *files);
    memcpy(files[0].name, base, strlen(base) + 1);
    if (have_list) {
        size_t seen = 0;
        lua_pushnil(L);
        while (lua_next(L, 2)) {
            uint32_t i;
            if (!fx_uint(L, -2, &i) || !i || i > count || lua_type(L, -1) != LUA_TSTRING)
                return api_err(L, "fx.load: expected a dense texture list");
            const char *name = lua_tolstring(L, -1, &len);
            if (!len || len >= sizeof files[i].name || strlen(name) != len)
                return api_err(L, "fx.load: invalid texture name");
            memcpy(files[i].name, name, len + 1);
            lua_pop(L, 1);
            ++seen;
        }
        if (seen != count) return api_err(L, "fx.load: missing texture name");
    }
    int port = rm_script_fx_load(mod, files, (uint32_t)count + 1, dir, NULL);
    if (port <= 0) return api_err(L, "fx.load: invalid or unavailable resource group");
    lua_pushinteger(L, port);
    return 1;
}

static const char *fx_reason(int rc) {
    switch (rc) {
    case RM_FX_INVALID: return "invalid";
    case RM_FX_NOT_READY: return "not ready";
    case RM_FX_STALE: return "stale";
    case RM_FX_BUSY: return "busy";
    default: return "declined";
    }
}

static int l_fx_ready(lua_State *L) {
    uint32_t effect;
    int rc = fx_uint(L, 1, &effect) ? rm_script_fx_ready(lua_mod(L), effect) : RM_FX_INVALID;
    lua_pushboolean(L, rc == RM_FX_ACCEPTED);
    if (rc == RM_FX_ACCEPTED) return 1;
    lua_pushstring(L, fx_reason(rc));
    return 2;
}

static int l_fx_command(lua_State *L) {
    RmFxCommandV1 c = {.op = (uint32_t)lua_tointeger(L, lua_upvalueindex(1)), .scale = 1, .gain = 1, .speed = 1};
    uint32_t id;
    if (!fx_uint(L, 1, &id) || !id) return api_err(L, "invalid");
    if (c.op == RM_FX_PLAY || c.op == RM_FX_MOVE) {
        float xyz[3];
        if (!fx_vector(L, 2, xyz, 3)) return api_err(L, "invalid position");
        c.x = xyz[0]; c.y = xyz[1]; c.z = xyz[2];
        if (c.op == RM_FX_PLAY) {
            if (!fx_options(L, &c)) return api_err(L, "invalid options");
        } else if (lua_isnoneornil(L, 3)) c.yaw = NAN;  // preserve previous yaw
        else if (!fx_float(L, 3, &c.yaw)) return api_err(L, "invalid yaw");
    } else if (c.op == RM_FX_INPUTS && !fx_vector(L, 2, c.inputs, 4)) return api_err(L, "invalid inputs");
    else if (c.op == RM_FX_TRIGGER && (!fx_uint(L, 2, &c.index) || c.index >= 4)) return api_err(L, "invalid trigger");
    int rc = rm_script_fx_op(lua_mod(L), id, c.op ? &c : NULL);
    if (!c.op) lua_pushboolean(L, rc > 0);
    else if (rc <= 0) return api_err(L, "%s", fx_reason(rc));
    else if (c.op == RM_FX_PLAY) lua_pushinteger(L, rc);
    else lua_pushboolean(L, 1);
    return 1;
}

static void fx_lib(lua_State *L) {
    static const struct {const char *name; int op;} ops[] = {
        {"play", RM_FX_PLAY}, {"move", RM_FX_MOVE}, {"inputs", RM_FX_INPUTS}, {"trigger", RM_FX_TRIGGER},
        {"pause", RM_FX_PAUSE}, {"resume", RM_FX_RESUME}, {"tail", RM_FX_TAIL}, {"stop", RM_FX_STOP}, {"alive", 0}
    };
    lua_newtable(L);
    lua_pushinteger(L, 1); lua_setfield(L, -2, "version");
    lua_pushcfunction(L, l_fx_available); lua_setfield(L, -2, "available");
    lua_pushcfunction(L, l_fx_load); lua_setfield(L, -2, "load");
    lua_pushcfunction(L, l_fx_ready); lua_setfield(L, -2, "ready");
    for (size_t i = 0; i < sizeof ops / sizeof ops[0]; ++i) {
        lua_pushinteger(L, ops[i].op);
        lua_pushcclosure(L, l_fx_command, 1);
        lua_setfield(L, -2, ops[i].name);
    }
    lua_setfield(L, -2, "fx");
}
