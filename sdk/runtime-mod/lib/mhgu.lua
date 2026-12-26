-- Layer: L1 MHGU Gameplay Framework (mhgu.*). Depends only on the L0 rm.* host API; MHGU content/weapon/style/arts/obtain semantics live here.
-- Runtime Mods MHGU registration facade (weapon / style / common registrations).
--
-- Author workflow (declarative registration, modelled after Minecraft's DeferredRegister/Registry):
--
--   local mhgu = assert(load(rm.asset_read('lib/mhgu.lua')))()
--   mhgu.style("mymod:valor_gs", { name = "勇气大剑", base = "valor", kinds = {7},
--       gauge = { x = 900, y = 80, w = 160, h = 10, segments = 3, get = function() return gauge, 3 end } })
--   mhgu.weapon("mymod:fang", { name = "铁牙", kind = 7, data_id = 0x7f20,
--       stats = { attack = 777, defense = 88, affinity = 25, slots = 2, kire_type = 135, kire_level = 10 },
--       icon = "icon", style = "mymod:valor_gs", obtain = { box = true } })
--   mhgu.finalize()   -- validates cross-refs / allocates IDs / applies host hooks and settings
--
-- This file depends on lib/content.lua and lib/registry.lua in the same lib/ directory. See
-- docs/RUNTIME-MODS-REGISTRY.md for the registry catalogue, ID ranges, lifecycle and native-roadmap items.
local Registry = assert(load(rm.asset_read('lib/registry.lua')))()
local content = assert(load(rm.asset_read('lib/content.lua')))()

local M = {
    version = "1.0.0",
    content = content,
    locale = "zh",
    -- Native GU hunting style indexes (record+0x4d9, 0..5; readback verified in real game run99).
    STYLE_IDS = { guild = 0, striker = 1, alchemy = 2, aerial = 3, adept = 4, valor = 5 },
    -- GU weapon kinds are 7..21 (class 0..14, class 5 unused); these aliases are verified against the game/SDK docs.
    KIND_ALIASES = { gs = 7, ls = 14, hbg = 11, lbg = 13, gl = 16, bow = 17, cb = 21 },
    -- Custom weapon row IDs allocate from this range unless data_id is explicit. Keep it stable across versions
    -- (save files store the piece ID); see docs/RUNTIME-MODS-REGISTRY.md "ID allocation".
    WEAPON_ID_RANGE = { 0x7f00, 0x7fff },
}

local KINDS = {
    weapon = { required = { "name" } },
    weapon_type = { required = { "name" } },
    style = { required = { "name" } },
    setting = { required = { "type" } },
    hud = { required = { "draw" } },
    recipe = { required = { "kind" } },
    item = { required = { "name" } },
    equipment = { required = { "name" } },
    effect = {}, trait = {}, monster = {}, quest = {}, map = {}, locale = {}, asset = {}, command = { required = { "handler" } },
    -- Declarative audio/voice resource pack manifest (e.g. MHGU_Voice_Tools voice slots). Runtime Mods does not encode
    -- MCA/ARC itself; this registry validates the slot/preserve table so build tools or native resource registries can
    -- consume one stable declaration.
    audio = { required = { "target_arc", "slots" } },
}
local registry = Registry.new({ kinds = KINDS, log = function(level, msg) rm.log(level, "mhgu: " .. msg) end })
-- P2.3 content catalog IDs: metadata kinds with global numeric IDs + cross-mod content_meta (auto range 0x7000..0x7fff;
-- explicit content_id 0x100..0xffff). `trait`/`effect` share the trait namespace.
local METADATA_ID_KIND = { item = "item", equipment = "equipment", effect = "trait", trait = "trait",
    monster = "monster", quest = "quest", map = "map", recipe = "recipe" }
local METADATA_AUTO_RANGE = { 0x7000, 0x7fff }
M.registry = registry

local finalized = false
local pending = { types = {}, styles = {}, weapons = {}, settings = {}, huds = {}, extras = {} }
local type_by_id, style_by_id, weapon_by_piece, weapon_by_id = {}, {}, {}, {}
local hooks_installed = false
local frame_hook, hit_hook
local damage_hook, settle_hook, art_capacity_hook, art_compat_hook, art_ready_hook
local state = { frame = 0, active_style = nil, active_weapon = nil, active_rec = nil, active_patch = nil, saved_style = nil }

--------------------------------------------------------------------------------------------------------------------
-- helpers
--------------------------------------------------------------------------------------------------------------------
-- Host-level content ID claims (runtime_mod.c): cross-mod numeric ID allocator + collision check. When absent (older
-- host / standalone mock) mhgu falls back to its local registry allocator.
local host_ids = type(rm.content_claim) == "function" and type(rm.content_alloc) == "function"
local function claim_id(kind, id)
    if not host_ids then return true end
    local ok, err = rm.content_claim(kind, id)
    if ok then return true end
    return nil, err or ("content id " .. kind .. " 0x" .. string.format("%x", id) .. " already claimed")
end
local function alloc_id(kind, first, last)
    if host_ids then
        local id, err = rm.content_alloc(kind, first, last)
        if not id then return nil, err or "content id range exhausted" end
        return id
    end
    return registry:alloc_numeric(kind, first, last)
end

local function is_table(v) return type(v) == "table" end
local function is_fn(v) return type(v) == "function" end
local function is_str(v) return type(v) == "string" and #v > 0 end
local function is_num(v) return type(v) == "number" and v == v and v ~= math.huge and v ~= -math.huge end

local function text(v)
    if type(v) == "string" then return v end
    if is_table(v) then
        local name = M.locale
        if name and is_str(v[name]) then return v[name] end
        for _, k in ipairs({ "zh", "en", "ja", "zhT", "ko" }) do
            if is_str(v[k]) then return v[k] end
        end
        for _, val in pairs(v) do if is_str(val) then return val end end
    end
    return nil
end
function M.text(v) return text(v) end

local function perr(fmt, ...)
    registry:error(fmt, ...)
end

local function check_fields(kind, entry, allowed)
    for k in pairs(entry.def) do
        if not allowed[k] then perr("%s: unknown field '%s'", entry.id, tostring(k)) end
    end
end

local function check_text_field(entry, field, required)
    local v = entry.def[field]
    if v == nil then
        if required then perr("%s: missing required field '%s'", entry.id, field) end
        return
    end
    if not is_str(v) and not (is_table(v) and text(v)) then
        perr("%s: field '%s' must be a string or locale table {zh=..., en=...}", entry.id, field)
    end
end

local function check_kind_value(entry, v, field)
    if is_num(v) then
        v = math.floor(v)
        if v < 7 or v > 21 then perr("%s: %s=%s is outside hunter weapon kinds 7..21 (kind = 7 + class)", entry.id, field, tostring(v)) end
        return v
    end
    if is_str(v) then
        local k = M.KIND_ALIASES[v]
        if not k then
            perr("%s: unknown weapon class alias '%s' (use kind=7..21 or one of verified aliases: gs, ls, hbg, lbg, gl, bow, cb)", entry.id, v)
            return nil
        end
        return k
    end
    perr("%s: %s must be a numeric kind 7..21 or class alias", entry.id, field)
    return nil
end

local function resolve_kind(entry, def)
    def = def or entry.def
    local kind
    if def.kind ~= nil then kind = check_kind_value(entry, def.kind, "kind")
    elseif def.class ~= nil then
        if is_str(def.class) then kind = check_kind_value(entry, def.class, "class")
        elseif is_num(def.class) then
            local c = math.floor(def.class)
            if c < 0 or c > 14 or c == 5 then perr("%s: class must be 0..14 (class 5 is unused)", entry.id); return nil end
            kind = 7 + c
        else perr("%s: class must be a number 0..14 or a verified alias string", entry.id); return nil end
    else
        perr("%s: missing required field 'kind' (7..21) or 'class' (0..14 or alias)", entry.id)
        return nil
    end
    if kind then entry.values.kind = kind end
    return kind
end

local function normalize_icon(ns, v)
    if not is_str(v) then return nil end
    if v:find("%.%.") then return nil end
    local p = v:gsub("^romfs/nativeNX/", ""):gsub("%.tex$", "")
    if p:find("\\") then return p end
    if p:find("/") then return (p:gsub("/", "\\")) end
    return "GUI\\" .. ns .. "\\" .. p
end

local STAT_KEYS = {
    attack = { -32768, 32767 }, defense = { 0, 255 }, affinity = { -100, 100 }, slots = { 0, 3 },
    kire_type = { 0, 255 }, kire_level = { 0, 255 }, element_value = { -32768, 32767 },
    element_value2 = { -32768, 32767 }, arc_shot = { 0, 255 },
}
local function check_stat_row(entry, row, what)
    if not is_table(row) then perr("%s: %s must be a table", entry.id, what); return end
    for k, v in pairs(row) do
        local range = STAT_KEYS[k]
        if not range then perr("%s: %s has unknown stat '%s' (known: attack, defense, affinity, slots, kire_type, kire_level, element_value, element_value2, arc_shot)", entry.id, what, tostring(k))
        elseif not is_num(v) then perr("%s: %s.%s must be a number", entry.id, what, k)
        elseif v < range[1] or v > range[2] then perr("%s: %s.%s=%s out of range %d..%d", entry.id, what, k, tostring(v), range[1], range[2]) end
    end
end

--------------------------------------------------------------------------------------------------------------------
-- define API
--------------------------------------------------------------------------------------------------------------------
local function add(kind, id, def, list)
    if finalized then error("mhgu: registry is finalized; define all entries before mhgu.finalize()", 0) end
    local entry = registry:define(kind, id, def)
    list[#list + 1] = entry
    return entry
end

function M.weapon(id, def) return add("weapon", id, def, pending.weapons) end
function M.weapon_type(id, def) return add("weapon_type", id, def, pending.types) end
function M.style(id, def) return add("style", id, def, pending.styles) end
function M.setting(id, def) return add("setting", id, def, pending.settings) end
function M.hud(id, def) return add("hud", id, def, pending.huds) end
function M.define(kind, id, def)
    if kind == "weapon" then return M.weapon(id, def) end
    if kind == "weapon_type" then return M.weapon_type(id, def) end
    if kind == "style" then return M.style(id, def) end
    if kind == "setting" then return M.setting(id, def) end
    if kind == "hud" then return M.hud(id, def) end
    return add(kind, id, def, pending.extras)
end

-- Metadata remains the default; explicit native rows are registered by Relink at startup.
for _, kind in ipairs({ "recipe", "item", "equipment", "effect", "trait", "monster", "quest", "map", "locale", "asset", "command", "audio" }) do
    local fname = ({ recipe = "recipe", item = "item", equipment = "equipment", effect = "effect", trait = "trait",
        monster = "monster", quest = "quest", map = "map", locale = "locale", asset = "asset", command = "command", audio = "audio" })[kind]
    M[fname] = function(id, def) return M.define(kind, id, def) end
end

--------------------------------------------------------------------------------------------------------------------
-- validators (resolve phase; pure checks, no host mutations)
--------------------------------------------------------------------------------------------------------------------
local STYLE_FIELDS = {
    name = true, description = true, manual = true, base = true, apply = true, kinds = true, weapons = true,
    art_slots = true, arts = true, gauge = true, commands = true, on_frame = true, on_hit = true, on_equip = true,
    on_unequip = true, rules = true, notes = true, locale = true, custom = true, controller = true, controller_input = true, label = true, style_id = true,
    moves = true, hunter_arts = true, motion_banks = true, sync = true,
    on_damage = true, on_settle = true,
}
local WEAPON_FIELDS = {
    name = true, description = true, type = true, kind = true, class = true, base_id = true, base_kind = true, data_id = true,
    piece_id = true, levels = true, stats = true, icon = true, model_id = true, patches = true, layout = true,
    slot_size = true, size = true, style = true, obtain = true, locale = true, rarity = true, price = true,
    sort_id = true, element = true, element2 = true, slots = true, max_level = true, notes = true, hooks = true,
    icon_slot = true, native = true, smithy = true,
}
-- A weapon type is the first-class registration layer above weapons (super-wzk Weapon::id style): it owns the
-- carrier GU kind/class, base weapon, shared icon (one private descriptor for every weapon under the type), optional
-- model_id/default style/default stats, and a global numeric type_id (16..65535, GU 0..15 reserved for native types).
-- Weapons reference it with `type = "<mod>:<id>"` and inherit kind/base_id/icon/icon_slot/model_id/style/stats/levels.
local WEAPON_TYPE_FIELDS = {
    name = true, description = true, kind = true, class = true, base_id = true, base_kind = true, icon = true,
    icon_slot = true, model_id = true, stats = true, levels = true, layout = true, slot_size = true, size = true,
    style = true, type_id = true, locale = true, rarity = true, price = true, sort_id = true, element = true,
    element2 = true, slots = true, max_level = true, notes = true,
}

local SETTING_FIELDS = {
    type = true, page = true, key = true, label = true, help = true, default = true, min = true, max = true,
    step = true, choices = true, fn = true, label_key = true, help_key = true,
}
local HUD_FIELDS = { label = true, x = true, y = true, w = true, h = true, draw = true, visible = true }

local function check_materials(entry, list, what)
    if not is_table(list) then perr("%s: %s must be an array of {item,qty}", entry.id, what); return end
    for i, m in ipairs(list) do
        if not is_table(m) then perr("%s: %s[%d] must be a table", entry.id, what, i)
        else
            if m.item == nil or (not is_str(m.item) and not is_num(m.item)) then perr("%s: %s[%d].item must be a namespaced id or numeric item id", entry.id, what, i) end
            if m.qty ~= nil and (not is_num(m.qty) or m.qty < 1) then perr("%s: %s[%d].qty must be >= 1", entry.id, what, i) end
        end
    end
end

local function validate_type(entry)
    local def = entry.def
    check_fields("weapon_type", entry, WEAPON_TYPE_FIELDS)
    check_text_field(entry, "name", true)
    check_text_field(entry, "description", false)
    local kind = resolve_kind(entry, def)
    if not kind then return end
    local base_id = 1
    if def.base_id ~= nil then
        if not is_num(def.base_id) then perr("%s: base_id must be a number 0..65535", entry.id)
        else
            base_id = math.floor(def.base_id)
            if base_id < 0 or base_id > 0xffff then perr("%s: base_id %d outside 0..65535", entry.id, base_id) end
        end
    end
    entry.values.base_id = base_id
    local base_kind = kind
    if def.base_kind ~= nil then base_kind = check_kind_value(entry, def.base_kind, "base_kind") or kind end
    entry.values.base_kind = base_kind
    if def.icon ~= nil then
        local p = normalize_icon(entry.namespace, def.icon)
        if not p then perr("%s: invalid icon path %s", entry.id, tostring(def.icon)) else entry.values.icon = p end
    end
    if def.icon_slot ~= nil then
        if not is_num(def.icon_slot) or def.icon_slot < 128 or def.icon_slot > 255 then
            perr("%s: icon_slot must be 128..255 (private 64x64 TEX slots)", entry.id)
        else entry.values.want_icon_slot = math.floor(def.icon_slot) end
    end
    if def.type_id ~= nil then
        if not is_num(def.type_id) or def.type_id < 16 or def.type_id > 0xffff then
            perr("%s: type_id must be 16..65535 (0..15 are GU native weapon types; custom types start at 16)", entry.id)
        else entry.values.want_type_id = math.floor(def.type_id) end
    end
    if def.model_id ~= nil then
        if not is_num(def.model_id) or def.model_id < 0 or def.model_id > 0xffff then perr("%s: model_id must be 0..65535", entry.id) end
    end
    if def.layout ~= nil and def.layout ~= "auto" and def.layout ~= "direct" and def.layout ~= "slot" then
        perr("%s: layout must be 'auto', 'direct' or 'slot'", entry.id)
    end
    if def.stats ~= nil and def.levels ~= nil then perr("%s: use either stats (one row repeated) or levels (explicit rows), not both", entry.id) end
    if def.stats ~= nil then check_stat_row(entry, def.stats, "stats") end
    if def.levels ~= nil then
        if not is_table(def.levels) or #def.levels == 0 then perr("%s: levels must be a non-empty array", entry.id)
        else for i, row in ipairs(def.levels) do check_stat_row(entry, row, "levels[" .. i .. "]") end end
    end
    entry.values.style_ref = def.style
end

local function validate_style(entry)
    local def = entry.def
    check_fields("style", entry, STYLE_FIELDS)
    check_text_field(entry, "name", true)
    check_text_field(entry, "description", false)
    check_text_field(entry, "manual", false)
    if def.custom then
        if def.custom ~= true or (def.controller ~= "swap_x_a" and def.controller ~= "stock" and def.controller ~= "registered") then
            perr("%s: custom=true requires a Relink controller (swap_x_a, stock or registered)", entry.id)
        end
        for _, key in ipairs({"base","apply","weapons","commands","gauge","rules","on_frame","on_equip","on_unequip","on_hit","on_damage","on_settle"}) do
            if def[key] ~= nil then perr("%s: native style cannot use Lua %s", entry.id, key) end
        end
        if def.controller == "registered" then
            if def.controller_input ~= "stock" and def.controller_input ~= "swap_x_a" then
                perr("%s: registered requires a local controller_input (stock or swap_x_a)", entry.id)
            end
        elseif def.controller_input ~= nil then perr("%s: controller_input requires registered", entry.id) end
    elseif def.controller or def.controller_input then perr("%s: controller requires custom=true", entry.id)
    elseif def.moves ~= nil or def.hunter_arts ~= nil or def.motion_banks ~= nil or def.sync ~= nil then
        perr("%s: moves, hunter_arts, motion_banks and sync require custom=true", entry.id)
    end
    if def.style_id ~= nil then
        if not is_num(def.style_id) or def.style_id < 10 or def.style_id > 65535 then
            perr("%s: style_id must be 10..65535 (GU native styles 0..5; custom style IDs start at 10)", entry.id)
        else
            entry.values.want_style_id = math.floor(def.style_id)
        end
    end
    local base = def.base
    if base ~= nil then
        if is_num(base) then
            base = math.floor(base)
            if base < 0 or base > 5 then perr("%s: base style index must be 0..5", entry.id); base = nil end
        elseif is_str(base) then
            local b = M.STYLE_IDS[base:lower()]
            if b == nil then
                perr("%s: unknown base style '%s' (native GU styles: guild=0, striker=1, alchemy=2, aerial=3, adept=4, valor=5)", entry.id, base)
            end
            base = b
        else
            perr("%s: base must be a native style name or index 0..5", entry.id); base = nil
        end
        entry.values.base_index = base
    end
    entry.values.apply_style = def.apply ~= false and entry.values.base_index ~= nil
    local kinds, type_kinds = {}, {}
    if def.kinds ~= nil then
        if not is_table(def.kinds) then perr("%s: kinds must be an array of weapon kinds/aliases or weapon_type IDs", entry.id)
        else
            for _, v in ipairs(def.kinds) do
                if is_str(v) and type_by_id[v] then
                    -- A style can be bound to a registered weapon_type ID (allows new types even when they share a
                    -- carrier GU kind with other weapons; the type's own carrier kind is separate from the style list).
                    type_kinds[v] = true
                else
                    local k = check_kind_value(entry, v, "kinds")
                    if k then kinds[#kinds + 1] = k end
                end
            end
        end
    end
    entry.values.kinds = kinds
    entry.values.type_kinds = type_kinds
    if def.weapons ~= nil then
        if not is_table(def.weapons) then perr("%s: weapons must be an array of weapon IDs", entry.id)
        else
            entry.values.weapons = {}
            for _, wid in ipairs(def.weapons) do
                if not is_str(wid) then perr("%s: weapons entries must be weapon IDs", entry.id)
                else entry.values.weapons[wid] = true end
            end
        end
    end
    if def.art_slots ~= nil then
        if not is_num(def.art_slots) or def.art_slots < 0 or def.art_slots > 3 then perr("%s: art_slots must be 0..3", entry.id)
        else entry.values.want_art_slots = math.floor(def.art_slots) end
    end
    if def.arts ~= nil then
        if not is_table(def.arts) then perr("%s: arts must be an array of Hunter Art IDs", entry.id)
        else
            entry.values.arts = {}
            for i, a in ipairs(def.arts) do
                if not is_num(a) or a < 0 or a > 65535 then
                    perr("%s: arts[%d] must be a numeric Hunter Art ID 0..65535", entry.id, i)
                else entry.values.arts[#entry.values.arts + 1] = math.floor(a) end
            end
        end
    end
    if def.gauge ~= nil then
        local g = def.gauge
        if not is_table(g) then perr("%s: gauge must be a table", entry.id)
        elseif not is_fn(g.get) then perr("%s: gauge.get must be a function returning current, maximum [, segments]", entry.id)
        else
            for _, k in ipairs({ "x", "y", "w", "h", "segments", "gap" }) do
                if g[k] ~= nil and not is_num(g[k]) then perr("%s: gauge.%s must be a number", entry.id, k) end
            end
            if g.segments ~= nil and (g.segments < 1 or g.segments > 8) then perr("%s: gauge.segments must be 1..8", entry.id) end
        end
    end
    if def.commands ~= nil then
        if not is_table(def.commands) then perr("%s: commands must be an array", entry.id)
        else
            for i, c in ipairs(def.commands) do
                if not is_table(c) or not is_table(c.buttons) or #c.buttons == 0 or not is_fn(c.handler) then
                    perr("%s: commands[%d] needs buttons = {...} and handler = function(ctx)", entry.id, i)
                else
                    for _, b in ipairs(c.buttons) do
                        if not is_str(b) then perr("%s: commands[%d].buttons entries must be input names (e.g. 'Pad X')", entry.id, i) end
                    end
                    if c.when ~= nil and not is_fn(c.when) then perr("%s: commands[%d].when must be a function", entry.id, i) end
                end
            end
        end
    end
    for _, f in ipairs({ "on_frame", "on_hit", "on_equip", "on_unequip", "on_damage", "on_settle" }) do
        if def[f] ~= nil and not is_fn(def[f]) then perr("%s: %s must be a function", entry.id, f) end
    end
end

local function validate_weapon(entry)
    local raw = entry.def
    check_fields("weapon", entry, WEAPON_FIELDS)
    if raw.smithy ~= nil and (raw.native ~= true or not is_table(raw.smithy)) then
        perr("%s: smithy requires native=true and a table", entry.id)
    end
    check_text_field(entry, "name", true)
    check_text_field(entry, "description", false)
    local def, te = raw, nil
    if raw.type ~= nil then
        if not is_str(raw.type) then perr("%s: type must be a weapon_type ID string", entry.id); return end
        te = type_by_id[raw.type]
        if not te then perr("%s: weapon_type '%s' is not registered (define it before/with this mod)", entry.id, raw.type); return end
        entry.values.type_ref = raw.type
        entry.values.type_id = te.values.type_id
        entry.values.type_name = text(te.def.name)
        -- Inherit the type's carrier/base/icon/model/default style/stats; explicit weapon fields win.
        local merged = {}
        for k, v in pairs(raw) do merged[k] = v end
        if merged.kind == nil and merged.class == nil then merged.kind = te.values.kind end
        for _, f in ipairs({ "base_id", "base_kind", "model_id", "layout", "slot_size", "size", "style", "stats", "levels" }) do
            if merged[f] == nil then
                if f == "base_id" then merged[f] = te.def.base_id or 1
                elseif f == "base_kind" then merged[f] = te.values.base_kind
                else merged[f] = te.def[f] end
            end
        end
        def = merged
    end
    local kind = resolve_kind(entry, def)
    if not kind then return end
    if te and kind ~= te.values.kind then
        perr("%s: weapon kind %d does not match weapon_type '%s' carrier kind %d", entry.id, kind, raw.type, te.values.kind)
        return
    end
    entry.values.style_ref = def.style
    local base_id = 1
    if def.base_id ~= nil then
        if not is_num(def.base_id) then perr("%s: base_id must be a number 0..65535", entry.id)
        else
            base_id = math.floor(def.base_id)
            if base_id < 0 or base_id > 0xffff then perr("%s: base_id %d outside 0..65535", entry.id, base_id) end
        end
    end
    entry.values.base_id = base_id
    local base_kind = kind
    if def.base_kind ~= nil then base_kind = check_kind_value(entry, def.base_kind, "base_kind") or kind end
    entry.values.base_kind = base_kind
    local want_id = def.data_id or def.piece_id
    if want_id ~= nil then
        if not is_num(want_id) then perr("%s: data_id must be a number 0x100..0xffff", entry.id); want_id = nil
        else
            want_id = math.floor(want_id)
            if want_id < 0x100 or want_id > 0xffff then
                perr("%s: data_id 0x%x outside 0x100..0xffff (0..255 are GU native rows; custom IDs start at 0x100)", entry.id, want_id)
                want_id = nil
            end
        end
        if want_id ~= nil and want_id == base_id then perr("%s: data_id must differ from base_id (%d)", entry.id, base_id); want_id = nil end
    end
    entry.values.want_id = want_id
    if want_id ~= nil and not host_ids then entry.values.piece_id = registry:alloc_numeric("weapon_piece", M.WEAPON_ID_RANGE[1], M.WEAPON_ID_RANGE[2], want_id) end
    if raw.icon ~= nil then
        local p = normalize_icon(entry.namespace, raw.icon)
        if not p then perr("%s: invalid icon path %s", entry.id, tostring(raw.icon)) else entry.values.icon = p end
    elseif te and te.values.icon ~= nil then
        entry.values.icon = te.values.icon
        entry.values.icon_from_type = true
    end
    if raw.icon_slot ~= nil then
        if not is_num(raw.icon_slot) or raw.icon_slot < 128 or raw.icon_slot > 255 then
            perr("%s: icon_slot must be 128..255 (private 64x64 TEX slots)", entry.id)
        else entry.values.want_icon_slot = math.floor(raw.icon_slot) end
    elseif te and te.values.icon_slot ~= nil and raw.icon == nil then
        entry.values.icon_slot = te.values.icon_slot
        entry.values.icon_slot_from_type = true
    end
    if def.model_id ~= nil then
        if not is_num(def.model_id) or def.model_id < 0 or def.model_id > 0xffff then perr("%s: model_id must be 0..65535", entry.id) end
    end
    if def.layout ~= nil and def.layout ~= "auto" and def.layout ~= "direct" and def.layout ~= "slot" then
        perr("%s: layout must be 'auto', 'direct' or 'slot'", entry.id)
    end
    if def.patches ~= nil then
        if not is_table(def.patches) then perr("%s: patches must be an array", entry.id)
        else for i, p in ipairs(def.patches) do
            if not is_table(p) or not is_num(p.offset) then perr("%s: patches[%d] needs offset (and u32/u16/u8/bytes)", entry.id, i) end
        end end
    end
    if def.stats ~= nil and def.levels ~= nil then perr("%s: use either stats (one row repeated) or levels (explicit rows), not both", entry.id) end
    if def.stats ~= nil then check_stat_row(entry, def.stats, "stats") end
    if def.levels ~= nil then
        if not is_table(def.levels) or #def.levels == 0 then perr("%s: levels must be a non-empty array", entry.id)
        else for i, row in ipairs(def.levels) do check_stat_row(entry, row, "levels[" .. i .. "]") end end
    end
    if def.obtain ~= nil then
        if not is_table(def.obtain) then perr("%s: obtain must be a table (box/shop/forge/upgrade/derive)", entry.id)
        else
            for _, k in ipairs({ "box", "shop", "forge", "upgrade", "derive", "notes" }) do
                if def.obtain[k] ~= nil and k ~= "notes" and k ~= "box" and type(def.obtain[k]) ~= "table" and type(def.obtain[k]) ~= "boolean" then
                    perr("%s: obtain.%s must be a table or boolean", entry.id, k)
                end
            end
            if def.obtain.box ~= nil and type(def.obtain.box) ~= "boolean" and def.obtain.box ~= 1 and not is_table(def.obtain.box) then
                perr("%s: obtain.box must be boolean or {level=1..32}", entry.id)
            elseif is_table(def.obtain.box) then
                local lv = def.obtain.box.level
                if lv ~= nil and (not is_num(lv) or lv < 1 or lv > 32) then perr("%s: obtain.box.level must be 1..32", entry.id) end
            end
            if is_table(def.obtain.shop) then
                for _, k in ipairs({ "price", "rank", "stock" }) do
                    local v = def.obtain.shop[k]
                    if v ~= nil and (not is_num(v) or v < 0) then perr("%s: obtain.shop.%s must be >= 0", entry.id, k) end
                end
            end
            if is_table(def.obtain.forge) then
                if def.obtain.forge.materials ~= nil then check_materials(entry, def.obtain.forge.materials, "obtain.forge.materials") end
                if def.obtain.forge.price ~= nil and (not is_num(def.obtain.forge.price) or def.obtain.forge.price < 0) then
                    perr("%s: obtain.forge.price must be >= 0", entry.id)
                end
            end
        end
    end
    if def.hooks ~= nil then
        if not is_table(def.hooks) then perr("%s: hooks must be a table", entry.id)
        else
            for _, f in ipairs({ "on_equip", "on_unequip" }) do
                if def.hooks[f] ~= nil and not is_fn(def.hooks[f]) then perr("%s: hooks.%s must be a function", entry.id, f) end
            end
        end
    end
end

-- Does a style accept a weapon entry? A style with no kinds accepts all; otherwise match either the GU kind or the
-- weapon's registered weapon_type ID. Shared by finalize validation and apply_weapons.
local function style_allows(style_entry, weapon_entry)
    local sv, wv = style_entry.values, weapon_entry.values
    local has = (#sv.kinds > 0) or (sv.type_kinds ~= nil and next(sv.type_kinds) ~= nil)
    if not has then return true end
    for _, k in ipairs(sv.kinds) do if k == wv.kind then return true end end
    local tref = wv.type_ref or (weapon_entry.kind == "weapon_type" and weapon_entry.id or nil)
    if tref and sv.type_kinds and sv.type_kinds[tref] then return true end
    return false
end

local function validate_setting(entry)
    local def = entry.def
    check_fields("setting", entry, SETTING_FIELDS)
    local t = def.type
    if not ({ bool = true, int = true, float = true, text = true, choice = true, action = true })[t] then
        perr("%s: setting.type must be bool/int/float/text/choice/action", entry.id)
    end
    if def.label == nil and def.label_key == nil then perr("%s: setting needs label or label_key", entry.id) end
    if t == "action" and not is_fn(def.fn) then perr("%s: action setting needs fn = function()", entry.id) end
    if t == "choice" and (not is_table(def.choices) or #def.choices == 0) then perr("%s: choice setting needs choices = {...}", entry.id) end
    entry.values.page = is_str(def.page) and def.page or "mods"
    entry.values.key = is_str(def.key) and def.key or entry.path
end

local function validate_hud(entry)
    local def = entry.def
    check_fields("hud", entry, HUD_FIELDS)
    if not is_fn(def.draw) then perr("%s: hud.draw must be a function", entry.id) end
    if def.visible ~= nil and not is_fn(def.visible) then perr("%s: hud.visible must be a function", entry.id) end
    for _, k in ipairs({ "x", "y", "w", "h" }) do
        if def[k] ~= nil and not is_num(def[k]) then perr("%s: hud.%s must be a number", entry.id, k) end
    end
end

local META_NUM = { base_id = { 0, 65535 }, rarity = { 0, 10 }, price = { 0, 99999999 }, slots = { 0, 3 },
    level = { 0, 32 }, defense = { 0, 9999 }, attack = { 0, 9999 }, duration = { 0, 999999 }, count = { 1, 9999 },
    grade = { 0, 10 }, rank = { 0, 10 }, stack = { 1, 9999 } }
local META_STR = { category = true, slot = true, kind = true, size = true }
local function validate_meta_fields(entry, def)
    for k, r in pairs(META_NUM) do
        if def[k] ~= nil then
            if not is_num(def[k]) or def[k] < r[1] or def[k] > r[2] then
                perr("%s: %s must be a number %d..%d", entry.id, k, r[1], r[2])
            end
        end
    end
    for k in pairs(META_STR) do
        if def[k] ~= nil and not is_str(def[k]) then perr("%s: %s must be a string", entry.id, k) end
    end
end

local function validate_extras(entry)
    local def = entry.def
    if METADATA_ID_KIND[entry.kind] then validate_meta_fields(entry, def) end
    if METADATA_ID_KIND[entry.kind] and def.content_id ~= nil then
        if not is_num(def.content_id) or def.content_id < 0x100 or def.content_id > 0xffff then
            perr("%s: content_id must be 0x100..0xffff (0..255 are GU native IDs)", entry.id)
        else entry.values.want_content_id = math.floor(def.content_id) end
    end
    if entry.kind == "recipe" then
        if type(def.kind) ~= "string" then perr("%s: recipe.kind must be 'shop'|'forge'|'upgrade'|'derive'", entry.id) end
        if not ({ shop = true, forge = true, upgrade = true, derive = true })[def.kind] then
            perr("%s: recipe.kind must be 'shop'|'forge'|'upgrade'|'derive'", entry.id)
        end
        if def.target ~= nil and not is_str(def.target) then perr("%s: recipe.target must be a namespaced content id", entry.id) end
        if def.item ~= nil and not is_str(def.item) and not is_num(def.item) then perr("%s: recipe.item must be a namespaced id or numeric item id", entry.id) end
        if def.price ~= nil and (not is_num(def.price) or def.price < 0) then perr("%s: recipe.price must be >= 0", entry.id) end
        if def.materials ~= nil then check_materials(entry, def.materials, "recipe.materials") end
    elseif entry.kind == "command" then
        if not is_fn(def.handler) then perr("%s: command.handler must be a function", entry.id) end
        if def.buttons ~= nil and (not is_table(def.buttons) or #def.buttons == 0) then perr("%s: command.buttons must be a non-empty array", entry.id) end
    elseif entry.kind == "audio" then
        -- Audio/voice pack manifest: slot table + preserve patterns (mirrors MHGU_Voice_Tools slots_def/manifest checks).
        if not is_str(def.target_arc) or def.target_arc:find("%.%.") then perr("%s: audio.target_arc must be a relative ARC path", entry.id) end
        if def.mod_folder ~= nil and (not is_str(def.mod_folder) or def.mod_folder:find("[/\\]") or def.mod_folder:find("%.%.")) then
            perr("%s: audio.mod_folder must be a single folder name", entry.id)
        end
        if def.name ~= nil and not is_str(def.name) and not (is_table(def.name) and text(def.name)) then perr("%s: audio.name must be a string or locale table", entry.id) end
        if not is_table(def.slots) or #def.slots == 0 then perr("%s: audio.slots must be a non-empty array", entry.id)
        else
            local ids, targets = {}, {}
            for i, s in ipairs(def.slots) do
                if not is_table(s) then perr("%s: audio.slots[%d] must be a table", entry.id, i)
                else
                    if not is_str(s.id) then perr("%s: audio.slots[%d].id is required", entry.id, i) end
                    if s.id and ids[s.id] then perr("%s: audio slot id '%s' duplicated", entry.id, s.id) end
                    if s.id then ids[s.id] = true end
                    if not is_str(s.target) or s.target:find("%.%.") or s.target:sub(1, 1) == "/" then
                        perr("%s: audio.slots[%d].target must be an ARC entry path", entry.id, i)
                    elseif targets[s.target] then perr("%s: audio target '%s' duplicated", entry.id, s.target)
                    else targets[s.target] = true end
                    if s.file ~= nil and not is_str(s.file) then perr("%s: audio.slots[%d].file must be a string", entry.id, i) end
                    for _, f in ipairs({ "gain_factor", "gain" }) do
                        if s[f] ~= nil and (not is_num(s[f]) or s[f] <= 0) then perr("%s: audio.slots[%d].%s must be > 0", entry.id, i, f) end
                    end
                    if s.reverb_tail_ms ~= nil and (not is_num(s.reverb_tail_ms) or s.reverb_tail_ms < 0) then perr("%s: audio.slots[%d].reverb_tail_ms must be >= 0", entry.id, i) end
                end
            end
            for _, list in ipairs({ "preserve", "preserve_patterns" }) do
                if def[list] ~= nil then
                    if not is_table(def[list]) then perr("%s: audio.%s must be an array", entry.id, list)
                    else for _, v in ipairs(def[list]) do
                        if not is_str(v) then perr("%s: audio.%s entries must be strings", entry.id, list)
                        elseif list == "preserve" and targets[v] then perr("%s: audio preserve overlaps slot target '%s'", entry.id, v) end
                    end end
                end
            end
        end
        if def.audio_spec ~= nil then
            if not is_table(def.audio_spec) then perr("%s: audio.audio_spec must be a table", entry.id)
            else
                for _, k in ipairs({ "sample_rate", "channels", "bit_depth" }) do
                    if def.audio_spec[k] ~= nil and (not is_num(def.audio_spec[k]) or def.audio_spec[k] <= 0) then perr("%s: audio.audio_spec.%s must be > 0", entry.id, k) end
                end
            end
        end
    elseif entry.kind == "item" or entry.kind == "equipment" then
        if not is_str(def.name) and not (is_table(def.name) and text(def.name)) then perr("%s: name must be a string or locale table", entry.id) end
    end
end

--------------------------------------------------------------------------------------------------------------------
-- appliers (host side, after validation)
--------------------------------------------------------------------------------------------------------------------
local function make_ctx(p, w, s)
    p = p or content.local_player()
    return {
        frame = state.frame, player = p, weapon = w, style = s, content = content,
        pressed = function(name) return rm.input_pressed(name) end,
        down = function(name) return rm.input_down(name) end,
        sticks = function() return rm.input_sticks() end,
        frame_name = function() return rm.input_key_pressed() end,
        style_id = s and s.id or nil,
        weapon_id = w and w.id or nil,
    }
end

local function log_once(tag, err)
    rm.log("error", "mhgu: " .. tag .. ": " .. tostring(err))
end

local function pcall_cb(tag, fn, ...)
    local ok, err = pcall(fn, ...)
    if not ok then log_once(tag, err) end
    return ok
end

local function apply_types()
    for _, entry in ipairs(pending.types) do
        local v = entry.values
        if host_ids then
            if v.want_type_id ~= nil then
                local ok, err = claim_id("weapon_type", v.want_type_id)
                if not ok then error(string.format("%s: type_id %d: %s", entry.id, v.want_type_id, tostring(err)), 0) end
                v.type_id = v.want_type_id
            else
                local tid, err = alloc_id("weapon_type", 16, 0xffff)
                if not tid then error(string.format("%s: cannot allocate weapon_type id: %s", entry.id, tostring(err)), 0) end
                v.type_id = tid
            end
        else
            v.type_id = v.want_type_id or registry:alloc_numeric("weapon_type", 16, 0xffff)
        end
        if v.icon_slot == nil and (v.icon ~= nil or v.want_icon_slot ~= nil) then
            if v.want_icon_slot ~= nil then
                if host_ids then
                    local ok, cerr = claim_id("icon_slot", v.want_icon_slot)
                    if not ok then error(string.format("%s: icon_slot %d: %s", entry.id, v.want_icon_slot, tostring(cerr)), 0) end
                    v.icon_slot = v.want_icon_slot
                else v.icon_slot = registry:alloc_numeric("icon_slot", 128, 255, v.want_icon_slot) end
            else
                local slot, err = alloc_id("icon_slot", 128, 255)
                if not slot then error(string.format("%s: cannot allocate icon slot: %s", entry.id, tostring(err)), 0) end
                v.icon_slot = slot
            end
        end
        rm.log("info", string.format("mhgu: weapon_type %s (type_id=%d, carrier kind=%d, base_id=%d%s)", entry.id,
            v.type_id, v.kind, v.base_id, v.icon and (", icon=" .. v.icon) or ""))
    end
end

local function apply_styles()
    for _, entry in ipairs(pending.styles) do
        local def = entry.def
        local v = entry.values
        -- P2 global style IDs: numeric identity (10..65535) for cross-mod/native style registries & metadata; GU native
        -- base styles remain 0..5. Explicit style_id is claimed globally; omitted values are auto-allocated.
        if host_ids then
            if v.want_style_id ~= nil then
                local ok, err = claim_id("style_id", v.want_style_id)
                if not ok then error(string.format("%s: style_id %d: %s", entry.id, v.want_style_id, tostring(err)), 0) end
                v.style_id = v.want_style_id
            else
                local sid, err = alloc_id("style_id", 10, 65535)
                if not sid then error(string.format("%s: cannot allocate style_id: %s", entry.id, tostring(err)), 0) end
                v.style_id = sid
            end
        elseif v.want_style_id ~= nil then
            v.style_id = registry:alloc_numeric("style_id", 10, 65535, v.want_style_id)
        else
            v.style_id = registry:alloc_numeric("style_id", 10, 65535)
        end
        style_by_id[entry.id] = entry
        entry.active = false
        if def.gauge then
            local g = def.gauge
            local label = text(g.label) or text(def.name) or entry.id
            local function draw()
                if not entry.active then return end
                if g.visible and not pcall(g.visible) then return end
                local ok, cur, max, segs = pcall(g.get)
                if not ok or not is_num(cur) or not is_num(max) or max <= 0 then return end
                local n = math.floor((is_num(segs) and segs or g.segments or 1))
                if n < 1 then n = 1 elseif n > 8 then n = 8 end
                local w, h = g.w or 120, g.h or 8
                local gap = g.gap or 2
                local sw = (w - gap * (n - 1)) / n
                local fg, bg = g.color or 0x50D070FF, g.bg or 0x223344FF
                if g.label ~= false then
                    rm.ui_text_at(g.x or 0, (g.y or 0) - 14, label, g.text_color or 0xFFFFFFFF)
                end
                for i = 0, n - 1 do
                    local frac = math.max(0, math.min(1, (cur - i * (max / n)) / (max / n)))
                    rm.ui_progress((g.x or 0) + i * (sw + gap), g.y or 0, sw, h, frac, fg, bg)
                end
            end
            local ph, pe = rm.ui_panel(label, draw, { hud = true, x = g.x or 0, y = g.y or 0, w = g.w or 120, h = g.h or 8 })
            if not ph then registry:error("%s: cannot create gauge HUD panel: %s", entry.id, tostring(pe))
            else entry.gauge_panel = ph; rm.log("info", "mhgu: gauge HUD panel for " .. entry.id .. " handle=" .. tostring(ph)) end
        end
    end
end

local function apply_weapons()
    for _, entry in ipairs(pending.weapons) do
        local def = entry.def
        local v = entry.values
        -- Global numeric IDs: claim/allocate through the host so two mods cannot share a custom piece ID or icon slot.
        if host_ids then
            if v.want_id ~= nil then
                local ok, err = claim_id("weapon_piece", v.want_id)
                if not ok then error(string.format("%s: data_id 0x%x: %s", entry.id, v.want_id, tostring(err)), 0) end
                v.piece_id = v.want_id
            else
                local id, err = alloc_id("weapon_piece", M.WEAPON_ID_RANGE[1], M.WEAPON_ID_RANGE[2])
                if not id then error(string.format("%s: cannot allocate weapon piece id: %s", entry.id, tostring(err)), 0) end
                v.piece_id = id
            end
        elseif v.piece_id == nil then
            v.piece_id = alloc_id("weapon_piece", M.WEAPON_ID_RANGE[1], M.WEAPON_ID_RANGE[2])
        end
        -- Icons inherited from a weapon_type share the type's private icon slot (allocated in apply_types).
        if v.icon_slot == nil and v.icon_from_type and v.type_ref and type_by_id[v.type_ref] then
            v.icon_slot = type_by_id[v.type_ref].values.icon_slot
        end
        if v.icon_slot == nil and (v.icon ~= nil or v.want_icon_slot ~= nil) then
            local slot, err
            if v.want_icon_slot ~= nil then
                if host_ids then
                    local ok, cerr = claim_id("icon_slot", v.want_icon_slot)
                    if not ok then error(string.format("%s: icon_slot %d: %s", entry.id, v.want_icon_slot, tostring(cerr)), 0) end
                    slot = v.want_icon_slot
                else slot = registry:alloc_numeric("icon_slot", 128, 255, v.want_icon_slot) end
            else
                slot, err = alloc_id("icon_slot", 128, 255)
                if not slot then error(string.format("%s: cannot allocate icon slot: %s", entry.id, tostring(err)), 0) end
            end
            v.icon_slot = slot
        end
        local sref = v.style_ref
        local style_entry
        if sref ~= nil then
            if not is_str(sref) then perr("%s: style must be a style ID string", entry.id)
            else
                style_entry = style_by_id[sref]
                if not style_entry then perr("%s: style '%s' is not registered (define it before/with this mod)", entry.id, sref)
                elseif not style_allows(style_entry, entry) then
                    perr("%s: style '%s' does not allow this weapon (kind %d%s)", entry.id, sref, v.kind,
                        v.type_ref and (", type " .. v.type_ref) or "")
                end
            end
        end
        if def.native then
            weapon_by_id[entry.id] = entry  -- the Relink backend owns inventory, lookups and save records
        else
            local reg, err = content.register_weapon({
                id = v.piece_id, kind = v.kind, base_id = v.base_id, name = text(def.name),
                stats = def.stats, levels = def.levels, model_id = def.model_id, patches = def.patches,
                icon = v.icon, layout = def.layout, slot_size = def.slot_size, size = def.size,
            })
            if not reg then
                perr("%s: content.register_weapon failed: %s", entry.id, tostring(err))
            else
                entry.reg = reg
                entry.reg.style_entry = style_entry
                weapon_by_piece[v.piece_id] = entry
                weapon_by_id[entry.id] = entry
            end
        end
    end
    -- style.weapons is additive: a style can bind weapons that omit `style = ...` on the weapon definition.
    for _, s in ipairs(pending.styles) do
        for wid in pairs(s.values.weapons or {}) do
            local we = weapon_by_id[wid]
            if not we or not we.reg then perr("%s: style.weapons references unknown weapon '%s'", s.id, wid)
            elseif we.reg.style_entry == nil then we.reg.style_entry = s
            elseif we.reg.style_entry ~= s then perr("%s: weapon '%s' is bound to style '%s' and also listed in style '%s'", wid, we.reg.style_entry.id, s.id) end
        end
    end
end

local function apply_settings()
    for _, entry in ipairs(pending.settings) do
        local def = entry.def
        local args = {
            id = entry.path, page = entry.values.page, key = entry.values.key,
            label = def.label_key and def.label or text(def.label), help = def.help_key and def.help or text(def.help),
            label_key = def.label_key, help_key = def.help_key,
            default = def.default, min = def.min, max = def.max, step = def.step,
            choices = def.choices, fn = def.fn,
        }
        local fn = rm["setting_" .. def.type]
        local ok, h, err = pcall(fn, args)
        if not ok then perr("%s: setting_%s failed: %s", entry.id, def.type, tostring(h))
        elseif h == nil then perr("%s: setting_%s rejected: %s", entry.id, def.type, tostring(err))
        else entry.handle = h end
    end
end

local function apply_huds()
    for _, entry in ipairs(pending.huds) do
        local def = entry.def
        local label = text(def.label) or entry.id
        local function draw()
            if def.visible and not pcall(def.visible) then return end
            pcall_cb(entry.id .. ".draw", def.draw, { id = entry.id, w = def.w or 0, h = def.h or 0 })
        end
        local ph, pe = rm.ui_panel(label, draw, { hud = true, x = def.x or 0, y = def.y or 0, w = def.w, h = def.h })
        if not ph then perr("%s: cannot create HUD panel: %s", entry.id, tostring(pe))
        else entry.handle = ph end
    end
end

local function deactivate_style(p)
    local s = state.active_style
    local w = state.active_weapon
    if s then
        if state.active_patch then rm.patch_remove(state.active_patch); state.active_patch = nil end
        s.active = false
        if p and s.def.on_unequip then pcall_cb(s.id .. ".on_unequip", s.def.on_unequip, make_ctx(p, w, s)) end
        rm.log("info", string.format("mhgu: style %s deactivated (base style %s restored)", s.id,
            s.values.apply_style and tostring(s.values.base_index) or "unchanged"))
    end
    if w and w.def.hooks and w.def.hooks.on_unequip then
        pcall_cb(w.id .. ".on_unequip", w.def.hooks.on_unequip, make_ctx(p, w, s))
    end
    state.active_style, state.active_weapon, state.active_rec, state.saved_style = nil, nil, nil, nil
end

local function activate_style(p, w, s)
    state.active_weapon = w
    state.active_rec = p.record
    if w and w.def.hooks and w.def.hooks.on_equip then
        pcall_cb(w.id .. ".on_equip", w.def.hooks.on_equip, make_ctx(p, w, nil))
    end
    if s then
        state.active_style = s
        s.active = true
        if s.values.apply_style then
            local old = rm.guest_read_u8 and rm.guest_read_u8(p.record + 0x4d9)
            if old == nil then
                local b = rm.guest_read_bytes(p.record + 0x4d9, 1)
                old = b and #b >= 1 and b:byte(1) or 0
            end
            state.saved_style = old
            local h, e = rm.patch_add(p.record + 0x4d9, string.char(s.values.base_index % 256), "mhgu style " .. s.id)
            if not h then rm.log("error", "mhgu: style patch failed: " .. tostring(e))
            else state.active_patch = h end
            rm.log("info", string.format("mhgu: style %s activated on weapon %s (record=0x%x base style %d -> %d)",
                s.id, w and w.id or "?", p.record, old, s.values.base_index))
        else
            rm.log("info", string.format("mhgu: style %s activated on weapon %s (metadata/hooks only; base style unchanged)", s.id, w and w.id or "?"))
        end
        if s.def.on_equip then pcall_cb(s.id .. ".on_equip", s.def.on_equip, make_ctx(p, w, s)) end
    end
end

local function tick_style(p)
    local w = weapon_by_piece[p.id]
    local s = w and w.reg and w.reg.style_entry or nil
    if s ~= state.active_style or w ~= state.active_weapon or (p.record ~= state.active_rec and state.active_style ~= nil) then
        -- A record change (new quest/character) also invalidates a pending style patch; deactivate then re-activate.
        deactivate_style(p)
        if w then activate_style(p, w, s) end
    end
    if s then
        local ctx = make_ctx(p, w, s)
        if s.def.on_frame then pcall_cb(s.id .. ".on_frame", s.def.on_frame, ctx) end
        for _, c in ipairs(s.def.commands or {}) do
            local fired = true
            for _, b in ipairs(c.buttons) do
                local down = c.hold and rm.input_down(b) or rm.input_pressed(b)
                if not down then fired = false; break end
            end
            if fired and c.when then
                local ok, when = pcall(c.when, ctx)
                if not ok or not when then fired = false end
            end
            if fired then pcall_cb((c.id or s.id) .. ".command", c.handler, ctx) end
        end
    end
end

-- Save-obtain manifest for scripts/real/save_custom_weapon.py: one JSON row per weapon with obtain.box, written to the
-- mod data store (<runtime_mods>/<mod-id>/data/obtain.json). The Python tool patches a save copy's box entry; no runtime
-- memory patch is then needed for the weapon to load from the equipment box (see docs/RUNTIME-MODS-SAVE-OBTAINABLE.md).
local function json_str(s)
    s = tostring(s or ""):gsub("\\", "\\\\"):gsub('"', '\\"'):gsub("[%z\1-\31]", function(ch)
        return string.format("\\u%04x", ch:byte())
    end)
    return '"' .. s .. '"'
end
-- Strict encoder for the native content batch; no functions, sparse/mixed arrays or raw JSON fragments.
local function native_json(value, depth)
    if is_num(value) and math.abs(value) <= 4294967295 then
        if value == math.floor(value) then return string.format("%.0f", value) end
        return (string.format("%.17g", value):gsub(",", "."))
    end
    if type(value) == "boolean" then return tostring(value) end
    if type(value) == "string" and not value:find("%z") then return json_str(value) end
    assert(is_table(value) and depth < 16, "invalid native value or table depth")
    local out, keys = {}, {}
    for k in pairs(value) do keys[#keys+1] = k end
    if #value > 0 or #keys == 0 then
        assert(#keys == #value, "native array contains holes or named fields")
        for i=1,#keys do out[i] = native_json(value[i], depth+1) end
        return "[" .. table.concat(out, ",") .. "]"
    end
    for _, k in ipairs(keys) do assert(is_str(k), "native object needs string keys") end
    table.sort(keys)
    for _, k in ipairs(keys) do out[#out+1] = json_str(k) .. ":" .. native_json(value[k], depth+1) end
    return "{" .. table.concat(out, ",") .. "}"
end

-- Supply the same typed rows as Native/WASM alongside the higher-level helpers.
local extra_rows, monster_think = {}, nil
function M.native_rows(rows, think)
    assert(not finalized and is_table(rows), "expected native rows before finalize")
    if think ~= nil then
        assert(is_table(rows.monsters) and #rows.monsters > 0, "expected monster rows with callback")
        assert(is_fn(think) and not monster_think, "expected one monster callback per batch")
        monster_think = think
    end
    extra_rows[#extra_rows+1] = rows
end

local function native_batch()
    local batch, items, weapons, by_kind = {}, {}, {}, {}
    local function push(key, row)
        batch[key] = batch[key] or {}
        table.insert(batch[key], row)
    end
    local function integer(n, lo, hi, field)
        assert(is_num(n) and n == math.floor(n) and n >= lo and n <= hi, "invalid native " .. field)
        return n
    end
    local function array(t, field)
        assert(is_table(t), "expected native array: " .. field)
        local count = 0
        for k in pairs(t) do
            count = count + 1
            integer(k,1,#t,field)
        end
        assert(count == #t, "invalid native array: " .. field)
        return t
    end
    local function copy(t)
        local row = {}
        for k,v in pairs(t) do row[k] = v end
        return row
    end
    for _, e in ipairs(pending.styles) do
        local d, v = e.def, e.values
        if d.custom then
            assert(#array(d.kinds,"kinds") == 1 and #v.kinds == 1 and v.kinds[1] ~= 12, e.id .. ": custom style needs one hunter kind")
            for _, a in ipairs(array(d.arts or {},"arts")) do integer(a, 1, 190, "art") end
            if d.controller == "registered" then
                push("controllers", {id=d.style_id, weapon=v.kinds[1]-7, art_slots=d.art_slots, input=d.controller_input})
            end
            push("styles", {id=integer(d.style_id,10,65535,"style_id"), weapon=v.kinds[1]-7,
                name=text(d.name), details=text(d.description) or "", controller=d.controller,
                art_slots=integer(d.art_slots,0,3,"art_slots"), arts=d.arts,
                moves=d.moves ~= nil and array(d.moves,"moves") or nil,
                sync=d.sync ~= nil and integer(d.sync,1,3,"sync") or nil,
                hunter_arts=d.hunter_arts ~= nil and array(d.hunter_arts,"hunter_arts") or nil,
                motion_banks=d.motion_banks ~= nil and array(d.motion_banks,"motion_banks") or nil})
        end
    end
    local tables = {item="items",equipment="armor",map="maps",monster="monsters",quest="quests"}
    for _, e in ipairs(pending.extras) do
        local d = e.def
        if d.native and e.kind ~= "recipe" then
            assert(tables[e.kind] and is_table(d.native), e.id .. ": expected a native row")
            local row = copy(d.native)
            if e.kind ~= "quest" then row.name = row.name or text(d.name) end
            if e.kind == "item" then
                items[e.id] = integer(row.id,2991,65534,"item id")
                row.description = row.description or text(d.description) or text(d.name)
            elseif e.kind == "equipment" then
                integer(row.id,1287,65535,"armor id"); integer(row.part,0,4,"armor part")
                row.details = row.details or text(d.description) or text(d.name)
            elseif e.kind == "quest" then integer(row.quest_id,10000000,4294967295,"quest_id")
            elseif e.kind == "map" then integer(row.id,28,99,"map id"); integer(row.areas,1,13,"map areas")
            elseif e.kind == "monster" then
                integer(row.id,1,4095,"species")
                if row.template ~= nil then integer(row.template,1,4095,"template") end
                assert(row.id%256 ~= 0 and (not row.template or row.template%256 ~= 0), "invalid species base")
            end
            push(tables[e.kind], row)
        end
    end
    for _, e in ipairs(pending.weapons) do
        local d, v = e.def, e.values
        if d.native then
            assert(d.native == true and v.kind ~= 12 and not (d.type or d.base_id or d.base_kind or d.style or d.hooks or d.patches
                or d.layout or d.slot_size or d.size or (d.obtain and d.obtain.box)), e.id .. ": cannot mix native and temporary equipment")
            local id = integer(d.data_id or d.piece_id,256,65535,"weapon id")
            assert((not d.icon and not d.icon_slot) or (v.icon and integer(d.icon_slot,128,255,"icon_slot")), "native icon needs an explicit slot")
            local class = v.kind-7
            local group = by_kind[class]
            if not group then group = {weapon=class,equipments={}}; by_kind[class]=group; push("weapons",group) end
            local row = {id=id, name=text(d.name), details=text(d.description) or text(d.name), price=d.price,
                model_id=d.model_id, rarity=d.rarity, sort_id=d.sort_id, element=d.element, element2=d.element2,
                icon=v.icon, icon_slot=d.icon_slot, levels={}, smithy=d.smithy}
            if d.smithy and d.smithy.ashes ~= nil then array(d.smithy.ashes,"smithy.ashes") end
            for _, stat in ipairs(array(d.levels or {d.stats},"levels")) do
                assert(stat.attack ~= nil, e.id .. ": native levels require attack")
                local level = copy(stat)
                if level.slots == nil then level.slots = d.slots end
                level.sharpness_type, level.sharpness_level = level.kire_type, level.kire_level
                level.kire_type, level.kire_level = nil, nil
                table.insert(row.levels,level)
            end
            assert(#row.levels > 0, e.id .. ": native weapon needs stats or levels")
            assert(d.max_level == nil or d.max_level == #row.levels, e.id .. ": max_level must match levels")
            table.insert(group.equipments,row)
            weapons[e.id] = row
        end
    end
    local function recipe(row, kind, r)
        assert(row, "recipe target must be a native weapon in this mod")
        if kind == "shop" then
            assert(not row.shop and (r == true or is_table(r)), "invalid or duplicate shop")
            if is_table(r) then
                assert(not (r.rank or r.stock or r.materials), "unsupported native shop conditions")
                if r.price then assert(not row.price or row.price == r.price, "conflicting price"); row.price=r.price end
            end
            row.shop = true
            return
        end
        assert(is_table(r) and not r.price and is_table(r.materials) and #r.materials > 0, "native recipe needs materials; price comes from weapon")
        local cost = {materials={}}
        for _, m in ipairs(array(r.materials,"materials")) do
            local id = items[m.item] or m.item
            table.insert(cost.materials,{integer(id,1,65534,"material item"),integer(m.qty or 1,1,255,"quantity")})
        end
        if kind == "forge" then
            assert(not row.forge_recipe, "duplicate forge recipe"); row.forge_recipe = cost
        elseif kind == "upgrade" then
            local level = row.levels[integer(r.level,1,#row.levels-1,"upgrade source level")]
            assert(not level.upgrade_recipe, "duplicate upgrade"); level.upgrade_recipe = cost
        elseif kind == "derive" then
            local target = assert(weapons[r.to], "derive.to must be a native weapon in this mod")
            row.derivations = row.derivations or {}
            table.insert(row.derivations, {level=integer(r.level,1,#row.levels,"derive source level"), target=target.id,recipe=cost})
        else error("invalid native recipe kind") end
    end
    for _, e in ipairs(pending.weapons) do
        local ob = e.def.native and e.def.obtain
        if ob then
            if ob.shop then recipe(weapons[e.id],"shop",ob.shop) end
            if ob.forge then recipe(weapons[e.id],"forge",ob.forge) end
            for _, k in ipairs({"upgrade", "derive"}) do
                if ob[k] then
                    assert(is_table(ob[k]) and #ob[k]>0, "native obtain."..k.." must be an array")
                    for _, r in ipairs(array(ob[k],k)) do recipe(weapons[e.id],k,r) end
                end
            end
        end
    end
    for _, e in ipairs(pending.extras) do
        local d=e.def
        if e.kind == "recipe" and d.native then
            assert(d.native == true, "expected native=true on recipe")
            recipe(weapons[d.target],d.kind,d)
        end
    end
    for _, rows in ipairs(extra_rows) do
        for key, list in pairs(rows) do
            if key == "amulets" or key == "effect_presets" or key == "trait_presets" then
                assert(not batch[key] and is_table(list), "invalid or duplicate native " .. key)
                batch[key] = list
            else
                for _, row in ipairs(array(list, key)) do push(key, row) end
            end
        end
    end
    if next(batch) then
        assert(is_fn(rm.register_content), "need a Relink host with register_content")
        assert(not monster_think or is_fn(rm.register_monsters_v2), "need a Relink host with register_monsters_v2")
        return native_json(batch,0)
    end
end

local function materials_json(list)
    if not is_table(list) then return nil end
    local out = {}
    for _, m in ipairs(list) do
        if is_table(m) then
            local item = m.item
            local its = is_num(item) and tostring(math.floor(item)) or json_str(item)
            local qty = is_num(m.qty) and math.floor(m.qty) or 1
            out[#out + 1] = string.format('{"item":%s,"qty":%d}', its, qty)
        end
    end
    return "[" .. table.concat(out, ",") .. "]"
end
local function obtain_json(ob)
    if not is_table(ob) then return "null" end
    local parts = {}
    local function add(k, v) parts[#parts + 1] = json_str(k) .. ":" .. v end
    if ob.box then
        local lv = 1
        if is_table(ob.box) and ob.box.level then lv = math.floor(ob.box.level) end
        add("box", string.format('{"level":%d}', lv))
    end
    if ob.shop then
        if is_table(ob.shop) then
            local sp = {}
            for _, k in ipairs({ "price", "rank", "stock" }) do
                if is_num(ob.shop[k]) then sp[#sp + 1] = string.format('"%s":%d', k, math.floor(ob.shop[k])) end
            end
            add("shop", "{" .. table.concat(sp, ",") .. "}")
        else add("shop", "true") end
    end
    if ob.forge then
        if is_table(ob.forge) then
            local fp = {}
            local ms = materials_json(ob.forge.materials)
            if ms then fp[#fp + 1] = '"materials":' .. ms end
            if is_num(ob.forge.price) then fp[#fp + 1] = string.format('"price":%d', math.floor(ob.forge.price)) end
            add("forge", "{" .. table.concat(fp, ",") .. "}")
        else add("forge", "true") end
    end
    if ob.upgrade ~= nil then add("upgrade", is_table(ob.upgrade) and "{}" or "true") end
    if ob.derive ~= nil then add("derive", is_table(ob.derive) and "{}" or "true") end
    if is_str(ob.notes) then add("notes", json_str(ob.notes)) end
    return "{" .. table.concat(parts, ",") .. "}"
end
-- P2.3: allocate/claim global numeric IDs for metadata content kinds (item/equipment/trait/effect/monster/quest/map/recipe).
local function apply_metadata()
    for _, entry in ipairs(pending.extras) do
        local idk = METADATA_ID_KIND[entry.kind]
        if idk then
            local want = entry.values.want_content_id
            if host_ids then
                if want ~= nil then
                    local ok, err = claim_id(idk, want)
                    if not ok then error(string.format("%s: content_id 0x%x: %s", entry.id, want, tostring(err)), 0) end
                    entry.values.content_id = want
                else
                    local id, err = alloc_id(idk, METADATA_AUTO_RANGE[1], METADATA_AUTO_RANGE[2])
                    if not id then error(string.format("%s: cannot allocate %s id: %s", entry.id, idk, tostring(err)), 0) end
                    entry.values.content_id = id
                end
            else
                entry.values.content_id = registry:alloc_numeric(idk, METADATA_AUTO_RANGE[1], METADATA_AUTO_RANGE[2], want)
            end
        end
    end
end

-- P2 global content metadata (host store): attach a JSON descriptor to each claimed weapon piece ID so other mods /
-- native or trade/UI registries can enumerate them without sharing Lua states. rm.content_list("weapon_piece") returns
-- { {id, owner, meta}, ... }; rm.content_meta_get(kind,id) returns the JSON + owner mod id.
local function export_content_meta()
    if type(rm.content_meta) ~= "function" then return end
    for _, entry in ipairs(pending.weapons) do
        local v = entry.values
        if v.piece_id and v.kind then
            local s = entry.reg and entry.reg.style_entry or nil
            local ob = entry.def.obtain
            local box_lv = 1
            if is_table(ob) and is_table(ob.box) and ob.box.level then box_lv = math.floor(ob.box.level) end
            -- P2.1: obtain.box weapons get one default global instance (level = box level) so the instance table and the
            -- save-obtain manifest describe the same equipment; more instances can be added with mhgu.give().
            local inst = nil
            if is_table(ob) and ob.box and type(rm.instance_create) == "function" then
                local iid = rm.instance_create("weapon_piece", v.piece_id, box_lv, string.format('{"weapon":%s,"level":%d,"source":"obtain.box"}', json_str(entry.id), box_lv))
                if iid then inst = string.format('{"id":%d,"level":%d}', iid, box_lv) end
            end
            local meta = string.format(
                '{"id":%s,"name":%s,"piece_id":%d,"kind":%d,"base_id":%d,"icon_slot":%s,"style":%s,"obtain_box":%s,"box_level":%d,"obtain":%s,"instance":%s}',
                json_str(entry.id), json_str(text(entry.def.name)), v.piece_id, v.kind, v.base_id,
                v.icon_slot and tostring(v.icon_slot) or "null",
                s and json_str(s.id) or "null", (is_table(ob) and ob.box) and "true" or "false", box_lv,
                obtain_json(ob), inst or "null")
            local ok, err = rm.content_meta("weapon_piece", v.piece_id, meta)
            if ok then
                rm.log("info", string.format("mhgu: content meta set for weapon_piece 0x%x", v.piece_id))
            else
                rm.log("error", "mhgu: content meta failed: " .. tostring(err))
            end
        end
    end
    for _, entry in ipairs(pending.styles) do
        local v = entry.values
        if v.style_id and type(rm.content_meta) == "function" then
            local arts = {}
            if is_table(entry.def.arts) then
                for _, a in ipairs(entry.def.arts) do
                    if is_str(a) then arts[#arts + 1] = json_str(a)
                    elseif is_num(a) then arts[#arts + 1] = tostring(math.floor(a)) end
                end
            end
            local kinds = {}
            for _, k in ipairs(v.kinds or {}) do kinds[#kinds + 1] = tostring(k) end
            for tk in pairs(v.type_kinds or {}) do kinds[#kinds + 1] = json_str(tk) end
            local meta = string.format(
                '{"id":%s,"name":%s,"style_id":%d,"base":%s,"art_slots":%s,"arts":[%s],"kinds":[%s],"custom":%s}',
                json_str(entry.id), json_str(text(entry.def.name)), v.style_id,
                v.base_index and tostring(v.base_index) or "null",
                entry.def.art_slots and tostring(math.floor(entry.def.art_slots)) or "null",
                table.concat(arts, ","), table.concat(kinds, ","), entry.def.custom and "true" or "false")
            local ok, err = rm.content_meta("style_id", v.style_id, meta)
            if ok then
                rm.log("info", string.format("mhgu: content meta set for style_id %d", v.style_id))
            else
                rm.log("error", "mhgu: style content meta failed: " .. tostring(err))
            end
        end
    end
    for _, entry in ipairs(pending.extras) do
        local idk = METADATA_ID_KIND[entry.kind]
        local cid = entry.values.content_id
        if idk and cid and type(rm.content_meta) == "function" then
            local name = entry.def.name and text(entry.def.name) or entry.id
            local extra = ""
            if entry.kind == "recipe" then
                if is_str(entry.def.kind) then extra = extra .. string.format(',"recipe_kind":%s', json_str(entry.def.kind)) end
                if is_str(entry.def.item) then extra = extra .. string.format(',"item":%s', json_str(entry.def.item))
                elseif is_num(entry.def.item) then extra = extra .. string.format(',"item":%d', math.floor(entry.def.item)) end
                if is_str(entry.def.target) then extra = extra .. string.format(',"target":%s', json_str(entry.def.target)) end
                local ms = materials_json(entry.def.materials)
                if ms then extra = extra .. ',"materials":' .. ms end
            end
            -- P2.3 catalog fields (validated in validate_meta_fields): copy scalar metadata so trade/UI/other mods can read it.
            for k in pairs(META_NUM) do
                local v = entry.def[k]
                if v ~= nil and is_num(v) then extra = extra .. string.format(',"%s":%d', k, math.floor(v)) end
            end
            for k in pairs(META_STR) do
                local v = entry.def[k]
                if v ~= nil and is_str(v) then extra = extra .. string.format(',"%s":%s', k, json_str(v)) end
            end
            local meta = string.format('{"id":%s,"name":%s,"kind":%s,"content_id":%d%s}',
                json_str(entry.id), json_str(name), json_str(entry.kind), cid, extra)
            local ok, err = rm.content_meta(idk, cid, meta)
            if ok then
                rm.log("info", string.format("mhgu: content meta set for %s 0x%x (entry %s)", idk, cid, entry.id))
            else
                rm.log("error", "mhgu: content meta failed for " .. entry.id .. ": " .. tostring(err))
            end
        end
    end
end

-- P2.4: export each audio/voice pack manifest to the mod data store (<runtime_mods>/<id>/data/audio.json) so the
-- offline builder (tools/audio_pack.py) can validate WAV slots and deterministically package a prebuilt ARC overlay;
-- Runtime Mods itself does not encode MCA/ARC.
local function export_audio_manifest()
    if type(rm.data_write) ~= "function" then return end
    for _, entry in ipairs(pending.extras) do
        if entry.kind == "audio" then
            local def = entry.def
            local slots = {}
            for _, s in ipairs(def.slots or {}) do
                local parts = {
                    '"id":' .. json_str(s.id),
                    '"file":' .. json_str(s.file or (tostring(s.id) .. ".wav")),
                    '"target":' .. json_str(s.target),
                }
                local gain = s.gain_factor or s.gain
                if gain then parts[#parts + 1] = string.format('"gain_factor":%s', tostring(gain)) end
                if s.reverb_tail_ms then parts[#parts + 1] = string.format('"reverb_tail_ms":%s', tostring(s.reverb_tail_ms)) end
                slots[#slots + 1] = "{" .. table.concat(parts, ",") .. "}"
            end
            local function arr(list)
                local out = {}
                for _, v in ipairs(list or {}) do out[#out + 1] = json_str(v) end
                return "[" .. table.concat(out, ",") .. "]"
            end
            local spec = def.audio_spec or { sample_rate = 48000, channels = 1, bit_depth = 16 }
            local mf = tostring(def.mod_folder or entry.id):gsub("[^%w_%-%.]", "_")
            local row = string.format(
                '{"id":%s,"name":%s,"target_arc":%s,"mod_folder":%s,"slots":[%s],"preserve":%s,"preserve_patterns":%s,' ..
                '"audio_spec":{"sample_rate":%s,"channels":%s,"bit_depth":%s},"gain_authority":"gain_factor",' ..
                '"target_peak_ceiling_dbfs":-1.0}',
                json_str(entry.id), json_str(text(def.name or entry.id)), json_str(def.target_arc),
                json_str(mf),
                table.concat(slots, ","), arr(def.preserve), arr(def.preserve_patterns),
                tostring(math.floor(spec.sample_rate or 48000)), tostring(math.floor(spec.channels or 1)),
                tostring(math.floor(spec.bit_depth or 16)))
            local ok, err = rm.data_write("audio.json", "[" .. row .. "]\n")
            if ok then rm.log("info", "mhgu: wrote audio manifest to data/audio.json (entry " .. entry.id .. ")")
            else rm.log("error", "mhgu: audio manifest write failed: " .. tostring(err)) end
        end
    end
end

local function export_obtain_manifest()
    if type(rm.data_write) ~= "function" then return end
    local rows = {}
    for _, entry in ipairs(pending.weapons) do
        local ob = entry.def.obtain
        if is_table(ob) and ob.box then
            local level = 1
            if is_table(ob.box) and ob.box.level then level = math.floor(ob.box.level) end
            local v = entry.values
            local inst = nil
            if type(rm.instance_list) == "function" then
                for _, row in ipairs(rm.instance_list("weapon_piece")) do
                    if row.content_id == v.piece_id then
                        inst = string.format('{"id":%d,"level":%d}', row.id, row.level)
                        break
                    end
                end
            end
            rows[#rows + 1] = string.format(
                '{"id":%s,"name":%s,"piece_id":%d,"kind":%d,"base_id":%d,"level":%d,"icon_slot":%s,"instances":[%s]}',
                json_str(entry.id), json_str(text(entry.def.name)), v.piece_id, v.kind, v.base_id, level,
                v.icon_slot and tostring(v.icon_slot) or "null", inst or "")
        end
    end
    if #rows == 0 then return end
    local body = "[" .. table.concat(rows, ",") .. "]\n"
    local ok, err = rm.data_write("obtain.json", body)
    if ok then
        rm.log("info", string.format("mhgu: wrote obtain manifest for %d weapon(s) to data/obtain.json", #rows))
    else
        rm.log("error", "mhgu: obtain manifest write failed: " .. tostring(err))
    end
end

local function install_runtime_hooks()
    if hooks_installed then return end
    hooks_installed = true
    if not next(weapon_by_piece) then return end
    frame_hook, _ = rm.hook("game.update", rm.AROUND, 0, function(call)
        rm.call_next(call)
        state.frame = state.frame + 1
        local p = content.local_player()
        if not p then
            if state.active_style or state.active_weapon then deactivate_style(nil) end
            return
        end
        tick_style(p)
    end)
    local any_hit = false
    for _, s in ipairs(pending.styles) do if s.def.on_hit then any_hit = true end end
    if any_hit then
        hit_hook, _ = rm.hook("game.hit", rm.AFTER, 0, function(call)
            local s = state.active_style
            if s and s.def.on_hit then
                local p = content.local_player()
                pcall_cb(s.id .. ".on_hit", s.def.on_hit, make_ctx(p, state.active_weapon, s), call)
            end
        end)
    end
    -- P2.2 settlement hooks: on_damage runs BEFORE game.hit.damage (args: enemy, part, damage, kind; modify arg 2 before
    -- the game accumulates it); on_settle runs AFTER game.hit.settle (HP already applied; inspect rm.hit_context()).
    local any_damage, any_settle = false, false
    for _, s in ipairs(pending.styles) do
        if s.def.on_damage then any_damage = true end
        if s.def.on_settle then any_settle = true end
    end
    if any_damage then
        damage_hook, _ = rm.hook("game.hit.damage", rm.BEFORE, 0, function(call)
            local s = state.active_style
            if s and s.def.on_damage then
                local p = content.local_player()
                pcall_cb(s.id .. ".on_damage", s.def.on_damage, make_ctx(p, state.active_weapon, s), call)
            end
        end)
    end
    if any_settle then
        settle_hook, _ = rm.hook("game.hit.settle", rm.AFTER, 0, function(call)
            local s = state.active_style
            if s and s.def.on_settle then
                local p = content.local_player()
                pcall_cb(s.id .. ".on_settle", s.def.on_settle, make_ctx(p, state.active_weapon, s), call)
            end
        end)
    end
    -- P2.2: art capacity. GU's art_capacity(manager, style) (text offset 0x2778AC, absolute 0x4778AC; same function
    -- super-wzk hooks for its StyleRegistry) decides how many Hunter Art slots the current loadout exposes. When a
    -- registered style with explicit art_slots is active, return its value (0..3); otherwise leave the original result.
    local any_arts = false
    for _, s in ipairs(pending.styles) do if not s.def.custom and s.def.art_slots ~= nil then any_arts = true end end
    if any_arts then
        art_capacity_hook, _ = rm.hook(0x4778AC, rm.AFTER, 0, function(call)
            local s = state.active_style
            if s and s.def.art_slots ~= nil then rm.call_set_result(call, math.floor(s.def.art_slots)) end
        end)
    end
    -- P2.2 arts list application: GU art_compatible(manager, weapon, art) (offset 0x277848, abs 0x477848) -> nonzero if
    -- the Hunter Art can be equipped. When the active style declares `arts = {id,...}`, only those art IDs are compatible.
    -- GU art_ready(actor, slot) (offset 0x2a26c8, abs 0x4a26c8) -> nonzero if the slot is usable; art_slots=0 disables it.
    local any_art_list, any_zero = false, false
    for _, s in ipairs(pending.styles) do
        local v = s.values
        if not s.def.custom and v.arts and #v.arts > 0 then any_art_list = true end
        if not s.def.custom and v.want_art_slots == 0 then any_zero = true end
    end
    if any_art_list then
        art_compat_hook, _ = rm.hook(0x477848, rm.AFTER, 0, function(call)
            local s = state.active_style
            local list = s and s.values.arts
            if list and #list > 0 then
                local art = rm.call_arg(call, 2)
                local ok = false
                for _, a in ipairs(list) do if a == art then ok = true; break end end
                rm.call_set_result(call, ok and 1 or 0)
            end
        end)
    end
    if any_zero then
        art_ready_hook, _ = rm.hook(0x4A26C8, rm.AFTER, 0, function(call)
            local s = state.active_style
            if s and s.def.art_slots == 0 then
                local p = content.local_player()
                if p and p.player == rm.call_arg(call, 0) then rm.call_set_result(call, 0) end
            end
        end)
    end
end

--------------------------------------------------------------------------------------------------------------------
-- public lifecycle / helpers
--------------------------------------------------------------------------------------------------------------------
function M.finalize()
    if finalized then return M end
    local function run(phase, fn)
        local ok, err = pcall(fn)
        if not ok then error("mhgu (" .. phase .. "): " .. tostring(err), 0) end
    end
    run("validate", function()
        registry:resolve({
            function()
                for _, e in ipairs(pending.types) do validate_type(e); type_by_id[e.id] = e end
                for _, e in ipairs(pending.styles) do validate_style(e) end
                for _, e in ipairs(pending.weapons) do validate_weapon(e) end
                -- Cross-reference: a weapon_type's default style must exist and allow its carrier kind.
                for _, e in ipairs(pending.types) do
                    local sref = e.values.style_ref
                    if sref ~= nil then
                        local s = nil
                        for _, se in ipairs(pending.styles) do if se.id == sref then s = se end end
                        if not s then perr("%s: style '%s' is not registered", e.id, tostring(sref))
                        elseif s.def.custom then perr("%s: select custom styles in the equipment box", e.id)
                        elseif not style_allows(s, e) then perr("%s: style '%s' does not allow weapon_type (kind %d)", e.id, sref, e.values.kind) end
                    end
                end
                -- Cross-reference: every weapon's style must exist (and be kind/type-compatible).
                local weapon_ids = {}
                for _, e in ipairs(pending.weapons) do weapon_ids[e.id] = e end
                for _, e in ipairs(pending.weapons) do
                    local sref = e.values.style_ref
                    if sref ~= nil then
                        local s = nil
                        for _, se in ipairs(pending.styles) do if se.id == sref then s = se end end
                        if not s then perr("%s: style '%s' is not registered", e.id, tostring(sref))
                        elseif s.def.custom then perr("%s: select custom styles in the equipment box", e.id)
                        elseif not style_allows(s, e) then
                            perr("%s: style '%s' does not allow this weapon (kind %d%s)", e.id, sref, e.values.kind,
                                e.values.type_ref and (", type " .. e.values.type_ref) or "")
                        end
                    end
                end
                for _, s in ipairs(pending.styles) do
                    for wid in pairs(s.values.weapons or {}) do
                        local we = weapon_ids[wid]
                        if not we then perr("%s: style.weapons references unknown weapon '%s'", s.id, tostring(wid))
                        elseif we.def.native then perr("%s: cannot bind a Lua style to native equipment", s.id)
                        elseif (we.values.style_ref or we.def.style) ~= nil and we.values.style_ref ~= s.id then
                            perr("%s: style.weapons lists '%s', which declares style '%s'", s.id, wid, tostring(we.values.style_ref))
                        elseif not style_allows(s, we) then
                            perr("%s: style.weapons includes '%s' (kind %d) but style kinds are [%s]", s.id, wid, we.values.kind, table.concat(s.values.kinds, ","))
                        end
                    end
                end
                for _, e in ipairs(pending.settings) do validate_setting(e) end
                for _, e in ipairs(pending.huds) do validate_hud(e) end
                for _, e in ipairs(pending.extras) do validate_extras(e) end
                -- P2.3 catalog cross-references: a recipe's target/item/materials that use the recipe's own namespace must
                -- point at entries registered in this mod (numeric/vanilla IDs and other namespaces are left to runtime).
                local catalog = {}
                for _, e in ipairs(pending.weapons) do catalog[e.id] = "weapon" end
                for _, e in ipairs(pending.styles) do catalog[e.id] = "style" end
                for _, e in ipairs(pending.extras) do catalog[e.id] = e.kind end
                for _, e in ipairs(pending.extras) do
                    if e.kind == "recipe" then
                        local ns = tostring(e.id):match("^([^:]+):")
                        local function check_ref(field, ref, kinds, what)
                            if not is_str(ref) then return end
                            local k = catalog[ref]
                            if k then
                                if kinds and not kinds[k] then
                                    perr("%s: %s '%s' must be %s (got %s)", e.id, field, ref, what, k)
                                end
                            elseif ns and tostring(ref):match("^([^:]+):") == ns then
                                perr("%s: %s '%s' is not registered in this mod", e.id, field, ref)
                            end
                        end
                        check_ref("recipe.target", e.def.target, { weapon = true, equipment = true, item = true }, "a weapon/equipment/item")
                        check_ref("recipe.item", e.def.item, { item = true }, "an item")
                        for i, m in ipairs(e.def.materials or {}) do
                            check_ref(string.format("recipe.materials[%d].item", i), m.item, { item = true }, "an item")
                        end
                    end
                end
            end,
        })
    end)
    local batch = native_batch()
    run("apply-types", apply_types)
    run("apply-styles", apply_styles)
    run("apply-weapons", apply_weapons)
    run("apply-settings", apply_settings)
    run("apply-huds", apply_huds)
    run("apply-metadata", apply_metadata)
    run("export-content-meta", export_content_meta)
    run("export-obtain", export_obtain_manifest)
    run("export-audio", export_audio_manifest)
    run("install-hooks", install_runtime_hooks)
    registry:run_ready()
    if batch then
        local ok, err
        if monster_think then ok, err = rm.register_monsters_v2(batch, monster_think)
        else ok, err = rm.register_content(batch) end
        if not ok then error("mhgu (content): " .. tostring(err), 0) end
        rm.log("info", "mhgu: native rows queued for GU startup; check register_content result")
    end
    finalized = true
    rm.log("info", string.format("mhgu: finalized: %d weapon(s), %d weapon_type(s), %d style(s), %d setting(s), %d hud(s), %d metadata entries",
        #pending.weapons, #pending.types, #pending.styles, #pending.settings, #pending.huds, #pending.extras))
    return M
end

-- P2.1 equipment/content instances: give(weapon_id, {level=1..32, meta=json}) creates a host global instance bound to the
-- weapon's piece ID (catalog metadata must already be exported, i.e. after finalize) and returns its instance id. Instances
-- are visible to other mods via rm.instance_list("weapon_piece") and released automatically when this mod unloads.
function M.give(weapon_id, opts)
    if not finalized then return nil, "mhgu.give: call mhgu.finalize() first" end
    local e = weapon_by_id[weapon_id]
    if not e or not e.values.piece_id then return nil, "mhgu.give: unknown weapon '" .. tostring(weapon_id) .. "'" end
    if e.def.native then return nil, "native equipment belongs to the Relink inventory" end
    if type(rm.instance_create) ~= "function" then return nil, "mhgu.give: host has no instance registry" end
    opts = is_table(opts) and opts or {}
    local level = opts.level or 1
    if not is_num(level) or level < 0 or level > 32 then return nil, "mhgu.give: level must be 0..32" end
    local meta = opts.meta
    if meta == nil then
        meta = string.format('{"weapon":%s,"level":%d}', json_str(weapon_id), math.floor(level))
    elseif not is_str(meta) then
        return nil, "mhgu.give: meta must be a JSON string"
    end
    local id, err = rm.instance_create("weapon_piece", e.values.piece_id, math.floor(level), meta)
    if not id then return nil, err end
    return id
end

function M.is_finalized() return finalized end

function M.get(kind, id) return registry:get(kind, id) end
function M.entries(kind) return registry:entries_of(kind) end

function M.weapon_entry(id) return weapon_by_id[id] end
function M.style_entry(id) return style_by_id[id] end

function M.equip(id, opts)
    if not finalized then return nil, "mhgu.equip: call mhgu.finalize() first" end
    local e = weapon_by_id[id] or (type(id) == "table" and id)
    if not e then return nil, "mhgu.equip: unknown weapon id " .. tostring(id) end
    if e.def and e.def.native then return nil, "native equipment belongs to the Relink inventory" end
    if not e.reg then return nil, "mhgu.equip: weapon was not applied" end
    -- Only one custom weapon of this mod can own the managed piece-id/level/look patches at a time. Release any other
    -- registered weapon's patches before applying the new one, otherwise switching A -> B fails with a patch conflict
    -- ("another mod already wrote ...; first writer kept") when A's id patch is still active.
    for _, we in pairs(weapon_by_id) do
        if we ~= e and we.reg and (we.reg.equip_patch or we.reg.look_patch or we.reg.level_patch) then
            content.weapon_unequip(we.reg)
        end
    end
    local ok, info = content.weapon_equip(e.reg, opts)
    if ok then
        -- Apply the bound style synchronously so callbacks/HUD reflect the equip before the next game.update.
        local p2 = content.local_player()
        if p2 and p2.id == e.values.piece_id then tick_style(p2) end
    end
    return ok, info
end

function M.unequip(id)
    if not finalized then return nil, "mhgu.unequip: call mhgu.finalize() first" end
    local e = weapon_by_id[id] or (type(id) == "table" and id)
    if not e then
        for _, we in pairs(weapon_by_id) do if we.reg and we.reg.equip_patch then content.weapon_unequip(we.reg) end end
        local p0 = content.local_player(); if p0 then tick_style(p0) end
        return true
    end
    if not e.reg then return false end
    local ok = content.weapon_unequip(e.reg)
    local p2 = content.local_player(); if p2 then tick_style(p2) end
    return ok
end

function M.equipped()
    local p = content.local_player()
    if not p then return nil end
    return weapon_by_piece[p.id]
end

function M.description(id)
    local e = weapon_by_id[id] or style_by_id[id]
    return e and text(e.def.description) or ""
end

function M.manual(id)
    local e = style_by_id[id]
    if not e then return nil, "unknown style " .. tostring(id) end
    local out = { text(e.def.manual) or text(e.def.description) or "" }
    for _, c in ipairs(e.def.commands or {}) do
        out[#out + 1] = string.format("- %s: %s", c.id or table.concat(c.buttons, "+"), c.help or "")
    end
    return table.concat(out, "\n")
end

function M.set_locale(lang)
    M.locale = lang
    return M
end

return M
