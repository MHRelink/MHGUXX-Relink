#!/usr/bin/env python3
"""Static checker for MHGUXX-Relink Runtime Mods (Phase 1.5: trust model, dependencies, Lua + native).

Checks manifest fields, `[mod] provides` aliases, v18 capability requirements (`requires_capabilities` /
`optional_capabilities`), the six dependency/conflict sections (required/optional/conflicts/recommends/
suggests/soft_conflicts), load order and load-order/alias cycles.
Advisory-tier findings ([recommends], [suggests], [soft_conflicts]) and capability advisory findings (unknown
IDs, reserved or version-mismatched capabilities) are reported as warnings; only hard manifest/dependency/
conflict/cycle/capability-syntax problems are errors.

Usage: rmod_check.py [-q] MOD_DIR [MOD_DIR...]
Exit status: 0 no errors (warnings allowed), 1 errors, 2 usage/I/O.
"""
from __future__ import annotations
import re
import sys
from pathlib import Path

LANGS = ("en", "es", "zh", "ko", "ja", "fr", "de", "ru")
KNOWN_API = {
    "camera_watch", "camera",
    "fx",
    "api_version", "log", "notify", "setting_bool", "setting_int", "setting_choice", "setting_text",
    "scene_nr_status",  # Optional Win64 SCENE_NR=033 build
    "setting_float", "setting_action", "reset_settings", "config_get_bool", "config_get_int", "config_get_choice",
    "config_get_text", "config_get_float", "hook", "style_query", "style_filter", "hook_remove", "hook_insn", "insn_remove", "insn_skip", "event", "event_remove", "call_arg",
    "ui_panel", "ui_page", "ui_remove", "ui_text", "ui_button", "ui_checkbox", "ui_slider", "ui_input", "ui_select",
    "ui_table", "ui_tree", "ui_tree_end",
    "call_set_arg", "call_result", "call_set_result", "call_next", "call_skip", "guest_read_u32",
    "call_arg_vfp", "call_set_arg_vfp", "call_result_vfp", "call_set_result_vfp",
    "guest_write_u32", "guest_read_bytes", "guest_write_bytes", "guest_call", "guest_call_fp", "guest_call_raw", "call_point_raw", "hit_context", "guest_alloc", "guest_free", "guest_exec", "guest_scan", "point_addr",
    "asset_read", "asset_list", "shared_set", "shared_get", "shared_delete", "shared_exists", "shared_keys", "data_list", "romfs_list", "save_read", "save_write", "save_delete", "save_exists",
    "save_tx_begin", "save_tx_write", "save_tx_delete", "save_tx_commit", "save_tx_discard", "save_tx_status", "save_tx_recover",
    "data_read", "data_write", "data_delete", "data_exists", "romfs_read", "romfs_exists", "ui_font", "ui_font_raw", "ui_font_use", "ui_texture", "ui_texture_raw", "ui_texture_destroy", "ui_image", "ui_image_at", "ui_space",
    "ui_rect", "ui_line", "ui_text_at", "ui_progress", "ui_content_w", "ui_content_h",
    "patch_add", "patch_remove", "game_base",
    "HOOK_SPAWN", "HOOK_AREA", "HOOK_PART", "HOOK_REQUEST", "HOOK_TICK",
    "HOOK_DESTROY", "HOOK_PREDICATE", "HOOK_EFFECT", "HOOK_QUERY", "HOOK_BUILDUP",
    "HOOK_REACTION", "HOOK_DEATH", "HOOK_FLINCH", "HOOK_SECONDARY", "HOOK_PAINT",
    "HOOK_COMPLETE", "HOOK_MAP_JOINT", "HOOK_BGM", "HOOK_PACK", "HOOK_UNPACK",
    "HOOK_PUBLISH", "HOOK_RECEIVE", "HOOK_DAMAGE", "HOOK_AUTHORITY",
    "HOOK_HUNTER_HIT", "HOOK_CREDIT", "HOOK_ATTACK_BONUS",
    "HOOK_BEFORE_AILMENTS", "HOOK_RESOLVE_REACTION", "HOOK_BEFORE_LOOK",
    "HOOK_EMC", "HOOK_AI_BEFORE", "HOOK_AI_AFTER",
    "HOOK_PART_STATE", "HOOK_COLLISION", "HOOK_CHECK_ACTION",
    "HOOK_SNAPSHOT", "HOOK_CHECK_SNAPSHOT", "HOOK_AI_SET",
    "HOOK_PAINT_APPLY", "HOOK_AILMENT_METER", "register_controller_v1", "monster_op_v1",
    "HOOK_CREATE", "HOOK_THINK", "HOOK_DRIVE", "HOOK_CODEC_PACK",
    "HOOK_CODEC_CHECK", "HOOK_CODEC_UNPACK", "HOOK_CODEC_PUBLISH", "HOOK_CODEC_VALIDATE",
    "HOOK_CODEC_RECEIVE",
    "HOOK_MODEL_READY", "HOOK_BEFORE_DAMAGE", "HOOK_DAMAGE_RESULT",
    "HOOK_CAPTURE_CHECK", "HOOK_HUNT_RESULT", "HOOK_RIDE",
    "HOOK_METER_CHANGE", "HOOK_GROUP_CHANGE", "HOOK_WAVE_RESULT",
    "HOOK_BATCH_RESULT", "HOOK_EXCHANGE", "HOOK_EXCHANGE_RESULT", "HOOK_HIT_ACCEPTED", "MOP_ACTION", "MOP_TARGET", "MOP_SIGHT",
    "MOP_RECOGNITION", "MOP_PITFALL", "MOP_HIT", "MOP_EMC",
    "MOP_SPECIES", "MOP_RECORD", "MOP_RAGE", "MOP_RESTART_AILMENT",
    "MOP_SET_RAGE", "MOP_EXTEND_RAGE", "MOP_RESTORE_DETECTION", "MOP_OPEN_CHANNEL",
    "MOP_EXTEND_CHANNEL", "MOP_CLOSE_CHANNEL", "MOP_CHANNEL_HIT", "MOP_FOLLOW_JOINT",
    "MOP_RELEASE_PARENT", "MOP_COLLISION_ADD", "MOP_COLLISION_ENABLE", "MOP_COLLISION_MATRIX",
    "MOP_COLLISION_REMOVE", "MOP_MOTION_POSE", "MOP_MOTION_SEQUENCE", "MOP_RESTART_SEQUENCE",
    "MOP_FINISH_SLAIN", "MOP_CARVE_VOLUME", "MOP_PROFILE", "MOP_PROGRAM",
    "MOP_OVERLAY",
    "MOP_CONTEXT", "MOP_MOTION", "MOP_JOINT",
    "MOP_FOCUS", "MOP_MEMBER", "MOP_ROSTER",
    "MOP_TRACE", "MOP_GROUND", "MOP_DRAW",
    "MOP_MATERIAL", "MOP_TRANSITION", "MOP_PLAY",
    "MOP_SPEED", "MOP_WORLD_CREATE", "MOP_WORLD_UPDATE",
    "MOP_WORLD_STATE", "MOP_WORLD_CANCEL", "MOP_INITIALIZE",
    "MOP_HOOK_GATE", "MOP_CONTROL", "MOP_METER",
    "MOP_RIDING", "MOP_NODE", "MOP_NODE_STATE",
    "MOP_NODE_CLOSE", "MOP_GROUP", "MOP_GROUP_STATE",
    "MOP_WAVE", "MOP_RESOURCE", "MOP_EXCHANGE", "MOP_CARRY",
    "hud_text", "hud_measure", "hud_rect", "hud_circle", "hud_triangle",
    "hud_image",
    "register_content", "register_style_module_v1", "forge_content", "content_claim", "content_alloc", "content_meta", "content_meta_get", "content_list",
    "instance_create", "instance_get", "instance_list", "instance_update", "instance_delete",
    "guest_arena_stats", "input_down", "input_key_pressed", "input_mouse", "input_mouse_free", "input_pressed",
    "input_released", "input_sticks", "input_touch", "keybind_get", "keybind_mod", "keybind_rows", "keybind_set",
    "net_accept", "net_close", "net_recv", "net_recvfrom", "net_resolve", "net_send", "net_sendto",
    "net_tcp_connect", "net_tcp_listen", "net_udp_open", "quest_party", "net_ldn_status", "net_ldn_open", "net_ldn_send", "net_ldn_sendto", "net_ldn_recv", "net_ldn_close", "proxy_create", "proxy_ready", "proxy_model", "proxy_draw", "proxy_destroy", "call_point", "shader_override", "shader_patch", "shader_clear", "touch_button_add", "touch_button_set", "touch_button_remove", "touch_button_state", "touch_points", "touch_events", "nvn_draw", "nvn_draws", "pcm_v1",
    "register_monsters_v2", "scene_atlas_v1", "scene_submit_v1", "scene_bake_status", "scene_environment_version", "scene_bake_refresh", "setting_locale", "ui_panel_focus",
    "monster_observation_v1", "monster_cue_v1", "monster_spatial_v1",
    "monster_action_v1", "monster_action_state_v1", "monster_trace_v1", "monster_world_v1", "monster_combat_v1", "monster_pose_v1",
    "OBS_PREVIOUS", "OBS_MOTION_END", "OBS_LIMIT", "OBS_REPLACED", "OBS_LOOP", "OBS_RELEASE",
    "OBS_REWIND", "OBS_POSE_ENTRY", "OBS_LISTENER", "OBS_CAMERA", "OBS_LOCAL_HIT", "OBS_EXTRA_JOINTS",
    "CUE_NONE", "CUE_CROSSED", "CUE_TAIL",
    "TARGET_PALICO", "ACTION_JOINT", "ACTION_FOLLOW",
    "EVENT_SETTLEMENT", "WORLD_ROSTER", "WORLD_EVENTS",
    "AILMENT_CURE_POISON", "AILMENT_FLASH", "AILMENT_TRAP",
    "AILMENT_TIMER", "AILMENT_POISON", "AILMENT_SLEEP",
    "AILMENT_PARALYSIS", "AILMENT_STUN", "AILMENT_EXHAUST",
    "ACTION_REINFORCE", "WORLD_REINFORCE_QUEUED", "ACTION_RELOCATE", "WORLD_RELOCATE_REQUESTED",
    "ACTION_WITHDRAW", "WORLD_WITHDRAW_REQUESTED",
    "ACTION_SYNC", "WORLD_SYNC", "EVENT_REPLICA", "MONSTER_REPLICA",
    "ACTION_CAMERA", "ACTION_STAGE_BREAK", "ACTION_HURT_BONE", "WORLD_STAGE_TRIGGERED",
    "ACTION_FLIGHT", "ACTION_PROBE", "ACTION_TARGET", "ACTION_THREAT", "ACTION_VITALS", "ACTION_PART",
    "ACTION_ZONE", "ACTION_AILMENT", "ACTION_IMPACT", "FLIGHT_TAKEOFF", "FLIGHT_MOVE", "FLIGHT_HOVER",
    "FLIGHT_LAND", "TARGET_AUTO", "TARGET_LOCK", "TARGET_CLEAR", "WORLD_FLYING", "WORLD_BLOCKED",
    "WORLD_FLOOR", "WORLD_PROBED", "WORLD_HIT", "WORLD_PROBE_FLOOR", "EVENT_DAMAGE", "EVENT_HUNTER_HIT",
    "EVENT_PROJECTILE_HIT",
    "WORLD_EXTENDED_MOVES",
    "ACTION_LAUNCH", "ACTION_ATTACK", "ACTION_RESHAPE", "ACTION_CANCEL", "ACTION_BONE", "ACTION_MATERIAL",
    "ACTION_BREAK_HP", "ACTION_HIT_ZONE", "ACTION_TRAP_BONUS", "ACTION_POSE_PAIR",
    "ACTION_REACTION_GUARD", "GUARD_FLINCH", "GUARD_SECONDARY", "COMBAT_GUARDED", "COMBAT_REACTION", "POSE_CAMERA",
    "ACTION_GRIP_JOINT", "ACTION_GRIP_TRACK", "HUNTER_SLAMMED",
    "ACTION_REACTION_TRACK", "HUNTER_SOLO", "HUNTER_REACTION_READY", "HUNTER_REACTION_ACTIVE",
    "HUNTER_STRUGGLE", "HUNTER_COLD_IMMUNE", "HUNTER_HOT_DRINK",
    "ACTION_AIR_STEP", "MONSTER_IN_FLIGHT", "MONSTER_LANDED",
    "ACTION_LIMIT", "ACTION_SLOTS", "ACTION_OVERRIDE", "ACTION_PIERCE", "ACTION_IGNORE_TERRAIN",
    "ACTION_CLIP_TERRAIN", "TRACE_HIT", "TRACE_INITIAL", "TRACE_NORMAL", "TRACE_SURFACE",
    "TRACE_DEFAULT_LAYERS", "TRACE_BUDGET",
    "MATERIAL_COLOR", "MATERIAL_LIGHT", "MATERIAL_BASE_MAP", "MATERIAL_NORMAL_MAP", "MATERIAL_SPECULAR_MAP",
    "ACTION_IDLE", "ACTION_ACTIVE", "ACTION_HIT", "ACTION_TERRAIN",
    "ACTION_EXPIRED", "ACTION_CANCELLED", "ACTION_REJECTED",
    "MONSTER_ENTRY", "MONSTER_END", "MONSTER_TARGET", "MONSTER_DAMAGE", "MONSTER_ENRAGED", "MONSTER_REACTION",
    "MONSTER_SLAIN", "MONSTER_RETIRED", "MONSTER_AREA_CHANGED", "MONSTER_SPAWN", "MONSTER_SUSPEND",
    "MONSTER_SEEK", "MONSTER_CAPTURED", "MONSTER_RIDING", "MONSTER_DEFAULT", "CONTROL_SPEED", "CONTROL_TURN",
    "CONTROL_RAGE", "CONTROL_ZONES", "CONTROL_DETACH", "CONTROL_REACTION", "CONTROL_SPAWN_HP", "CONTROL_TRAVEL",
    "CONTROL_DROP", "CONTROL_SHAKE", "CONTROL_GRIP", "CONTROL_GRIP_TUMBLE", "HUNTER_ACTIVE", "HUNTER_AIRBORNE", "MONSTER_BLIND",
    "MONSTER_ASLEEP", "MONSTER_PARALYZED", "MONSTER_STUNNED", "HUNTER_RESTRAINED", "MONSTER_SHOCK_TRAP",
    "CONTROL_CARRY", "CARRY_ACTIVE", "CARRY_RELEASING", "CARRY_RELEASED",
    "CONTROL_GATHER", "CONTROL_PLATFORM", "HUNTER_HIT", "HUNTER_GUIDED", "HUNTER_STUNNED", "GATHER_ACTIVE", "GATHER_SPENT", "PCM_STORE", "PCM_PLAY",
    "PCM_STOP", "PCM_QUERY_SPATIAL", "PCM_PLAY_SPATIAL", "PCM_UPDATE_SPATIAL", "PCM_QUERY_MIX", "PCM_SET_MIX",
    "PCM_PLAY_MIX", "PCM_UPDATE_MIX", "PCM_SET_MIX_GUARDED", "PCM_MIX_V1", "PCM_MIX_GUARDED_V1",
    "SCENE_VERSION_V1", "SCENE_ADDITIVE_V1", "SCENE_RADIAL_V1",
    "SCENE_TEXTURED_V1", "SCENE_MAX_SIDE_V1", "SCENE_MAX_VERTICES_V1", "SCENE_DEPTH_FADE_V1",
    "SCENE_SOFT_EDGE_V1",
    "mod_loaded", "mod_version", "capability", "capability_flags", "stage", "mod_ready", "mod_state", "on_stage",
    "stage_hook_remove", "BEFORE", "AROUND", "AFTER", "REPLACE", "OVERRIDE",
}
EVENTS = {"host.frame", "host.settings_save", "game.update", "game.hit", "game.monster.apply", "game.monster.aggro",
          "game.reaction.rank", "game.net.action", "game.equip.lookup", "game.hit.damage", "game.hit.settle",
          "game.equip.icon_rect", "game.equip.icon_set"}
PAGES = {"display", "graphics", "controls", "multiplayer", "network", "friends", "misc", "mods", "cheats", "menu"}
DEP_SECTIONS = ("dependencies", "optional_dependencies", "conflicts", "recommends", "suggests", "soft_conflicts")
DEP_SECTIONS_SET = set(DEP_SECTIONS)
KNOWN_SECTIONS = {"mod", "load_order"} | DEP_SECTIONS_SET
MOD_ID_RE = re.compile(r"[A-Za-z0-9._-]{1,48}")


def valid_mod_id(s: str) -> bool:
    """Match runtime/runtime_mod.c name_ok(): <=48 UTF-8 bytes, no '..', ASCII [A-Za-z0-9._-] or non-ASCII UTF-8."""
    if not s or s in (".", "..") or ".." in s:
        return False
    raw = s.encode("utf-8")
    if len(raw) > 48:
        return False
    for ch in s:
        o = ord(ch)
        if o < 0x80:
            if not (ch.isalnum() or ch in "-_."):
                return False
        elif o == 0x7F or (0x80 <= o <= 0x9F):
            return False
    return True
MAX_DEPS = 32
MAX_PROVIDES = 16
MAX_ORDER = 16
MAX_CAPABILITIES = 16
# v18 capability table (runtime/mod_capabilities.h): id -> (name, capability_version provided by this host;
# 0 = reserved/proposed placeholder, not supported). 0x0006 content32.catalog is provided since U28a (8
# catalog-only kinds, host-side u32 IDs; v1); 0x0004 icon16 is provided since U29 (u16 icon slots 128..65535;
# v1). Only render.effects is dynamic at runtime (v1/experimental on hosts that export rm_native_effects_v1;
# 0/0 otherwise).
CAPABILITIES = {
    0x0001: ("lifecycle", 1),
    0x0002: ("environment", 1),
    0x0003: ("content32", 0),
    0x0004: ("icon16", 1),
    0x0005: ("render.effects", 1),
    0x0006: ("content32.catalog", 1),
}
CAPABILITY_NAMES = ", ".join(f"0x{cid:04x} {name}" for cid, (name, _v) in CAPABILITIES.items())
REQUIRED = ("id", "name", "version", "kind", "api", "game")


class SemVer:
    __slots__ = ("major", "minor", "patch", "pre", "parts")

    def __init__(self, major=0, minor=0, patch=0, pre="", parts=3):
        self.major, self.minor, self.patch, self.pre, self.parts = major, minor, patch, pre, parts

    def __repr__(self):
        s = f"{self.major}.{self.minor}.{self.patch}"
        return s + (f"-{self.pre}" if self.pre else "")


def parse_version(s: str) -> SemVer | None:
    if not isinstance(s, str):
        return None
    s = s.strip()
    if s[:1] in ("v", "V"):
        s = s[1:]
    m = re.match(r"^(\d+)(?:\.(\d+))?(?:\.(\d+))?(?:-([0-9A-Za-z.-]+))?(?:\+[0-9A-Za-z.-]+)?$", s)
    if not m:
        return None
    parts = 1 + (m.group(2) is not None) + (m.group(3) is not None)
    vals = [int(m.group(1)), int(m.group(2) or 0), int(m.group(3) or 0)]
    if any(v > 999999 for v in vals):
        return None
    return SemVer(vals[0], vals[1], vals[2], m.group(4) or "", parts)


def _pre_id_cmp(a: str, b: str) -> int:
    an, bn = a.isdigit(), b.isdigit()
    if an and bn:
        ai, bi = int(a), int(b)
        return (ai > bi) - (ai < bi)
    if an != bn:
        return -1 if an else 1
    return (a > b) - (a < b)


def _pre_cmp(a: str, b: str) -> int:
    aa, bb = a.split("."), b.split(".")
    for x, y in zip(aa, bb):
        c = _pre_id_cmp(x, y)
        if c:
            return c
    return (len(aa) > len(bb)) - (len(aa) < len(bb))


def ver_cmp(a: SemVer, b: SemVer) -> int:
    for x, y in ((a.major, b.major), (a.minor, b.minor), (a.patch, b.patch)):
        if x != y:
            return -1 if x < y else 1
    if not a.pre and not b.pre:
        return 0
    if not a.pre:
        return 1
    if not b.pre:
        return -1
    return _pre_cmp(a.pre, b.pre)


def _range_token(v: SemVer, tok: str) -> bool:
    tok = tok.strip()
    if not tok or tok == "*":
        return True
    if tok[0] in "[(":
        if tok[-1] not in "])":
            raise ValueError(f"unterminated interval '{tok}'")
        lo_inc, hi_inc = tok[0] == "[", tok[-1] == "]"
        inside = tok[1:-1]
        if "," not in inside:
            if not (lo_inc and hi_inc):
                raise ValueError(f"single-version interval needs [x]: '{tok}'")
            a = parse_version(inside)
            if a is None:
                raise ValueError(f"invalid version in '{tok}'")
            return ver_cmp(v, a) == 0
        lo_s, hi_s = (x.strip() for x in inside.split(",", 1))
        if lo_s:
            a = parse_version(lo_s)
            if a is None:
                raise ValueError(f"invalid lower bound in '{tok}'")
            c = ver_cmp(v, a)
            if c < 0 or (c == 0 and not lo_inc):
                return False
        if hi_s:
            b = parse_version(hi_s)
            if b is None:
                raise ValueError(f"invalid upper bound in '{tok}'")
            c = ver_cmp(v, b)
            if c > 0 or (c == 0 and not hi_inc):
                return False
        return True
    m = re.match(r"^(>=|<=|==|=|>|<|\^|~)?\s*(.+)$", tok)
    if not m:
        raise ValueError(f"invalid range token '{tok}'")
    op, rest = m.group(1) or "", m.group(2).strip()
    if not op and ("x" in rest.lower() or "*" in rest):
        want = []
        for part in rest.split("."):
            if part.lower() in ("x", "*"):
                break
            if not part.isdigit():
                raise ValueError(f"invalid wildcard version '{tok}'")
            want.append(int(part))
        got = [v.major, v.minor, v.patch]
        return got[:len(want)] == want
    a = parse_version(rest)
    if a is None:
        raise ValueError(f"invalid version '{rest}' in '{tok}'")
    c = ver_cmp(v, a)
    if op == ">=":
        return c >= 0
    if op == "<=":
        return c <= 0
    if op in ("=", "=="):
        return c == 0
    if op == ">":
        return c > 0
    if op == "<":
        return c < 0
    if op == "^":
        if a.major > 0:
            hi = SemVer(a.major + 1, 0, 0)
        elif a.parts == 1:
            hi = SemVer(1, 0, 0)
        elif a.minor > 0:
            hi = SemVer(0, a.minor + 1, 0)
        elif a.parts == 2:
            hi = SemVer(0, 1, 0)
        else:
            hi = SemVer(0, 0, a.patch + 1)
        return c >= 0 and ver_cmp(v, hi) < 0
    if op == "~":
        hi = SemVer(a.major + 1, 0, 0) if a.parts == 1 else SemVer(a.major, a.minor + 1, 0)
        return c >= 0 and ver_cmp(v, hi) < 0
    raise ValueError(f"invalid range operator in '{tok}'")


def range_matches(version: str, rng: str) -> bool:
    v = parse_version(version)
    if v is None:
        raise ValueError(f"invalid version '{version}'")
    if rng is None or rng.strip() in ("", "*"):
        return True
    for alt in rng.split("||"):
        alt = alt.strip()
        if not alt:
            continue
        toks = [t for t in re.split(r"[,\s]+", alt) if t]
        if all(_range_token(v, t) for t in toks):
            return True
    return False


def range_valid(rng: str) -> tuple[bool, str]:
    try:
        range_matches("0.0.0", rng)
        return True, ""
    except ValueError as e:
        return False, str(e)


def _version_in_range(version: str, rng: str) -> bool:
    """range_matches that treats an invalid/missing version as a non-match instead of raising."""
    try:
        return range_matches(version, rng)
    except ValueError:
        return False


def parse_provides(value: str) -> list[str]:
    """Split a `[mod] provides = a, b` value the same way the loader does (comma/space/tab separated)."""
    return [tok for tok in re.split(r"[\s,]+", (value or "").strip()) if tok]


_CAP_ID_PREFIX_RE = re.compile(r"0[xX][0-9a-fA-F]+|0[0-7]*|[1-9][0-9]*")
_CAP_VER_RE = re.compile(r"[0-9]+\Z")


def parse_capability_token(tok: str) -> tuple[int, int, str | None]:
    """Parse one capability token `ID[@MIN_VERSION]` the way the C loader does.

    ID follows the loader's `strtoul(token, &end, 0)`: `0x`/`0X` hex, leading-zero octal, or decimal, in
    1..0xffffffff (0 is invalid). A numeric prefix followed by anything other than `@...` is a bad token.
    `@MIN_VERSION` is decimal 1..0xffffffff, default 1. Returns (capability_id, min_version, error).
    """
    m = _CAP_ID_PREFIX_RE.match(tok)
    if not m:
        return 0, 0, f"bad capability id '{tok}' (expected 0x.... or decimal)"
    body, rest = m.group(0), tok[m.end():]
    if body[:2] in ("0x", "0X"):
        base = 16
    elif len(body) > 1 and body[0] == "0":
        base = 8
    else:
        base = 10
    cap_id = int(body, base)
    if cap_id == 0 or cap_id > 0xFFFFFFFF:
        return 0, 0, f"bad capability id '{tok}' (expected 0x.... or decimal)"
    min_version = 1
    if rest.startswith("@"):
        ver_text = rest[1:]
        if not _CAP_VER_RE.fullmatch(ver_text) or not 1 <= int(ver_text) <= 0xFFFFFFFF:
            return 0, 0, f"bad capability version in '{tok}' (expected id@N)"
        min_version = int(ver_text)
    elif rest:
        return 0, 0, f"bad capability token '{tok}'"
    return cap_id, min_version, None


def _check_capability_list(mf: dict[str, str], key: str, errors: list[str], warnings: list[str]) -> list[tuple[int, int]]:
    """Validate one `[mod] requires_capabilities` / `optional_capabilities` list (loader-aligned).

    Structure problems are errors (empty list, >16 entries, bad token/version, duplicate ID); unknown IDs,
    reserved placeholders (0x0003) and @min_version above this host's capability version are warnings.
    """
    if key not in mf:
        return []
    tokens = parse_provides(mf.get(key, ""))
    entries: list[tuple[int, int]] = []
    if not tokens:
        errors.append(f"mod.ini: [mod] {key} is empty")
        return entries
    if len(tokens) > MAX_CAPABILITIES:
        errors.append(f"mod.ini: too many [mod] {key} entries ({len(tokens)}; max {MAX_CAPABILITIES})")
    required = key == "requires_capabilities"
    seen: set[int] = set()
    for tok in tokens:
        cap_id, min_version, why = parse_capability_token(tok)
        if why:
            errors.append(f"mod.ini: [mod] {key} has {why}")
            continue
        if cap_id in seen:
            errors.append(f"mod.ini: [mod] {key} has duplicate capability id 0x{cap_id:04x}")
            continue
        seen.add(cap_id)
        entries.append((cap_id, min_version))
        info = CAPABILITIES.get(cap_id)
        if info is None:
            if required:
                warnings.append(f"mod.ini: [mod] {key} references unknown capability id 0x{cap_id:04x} "
                                f"(loads only on hosts that provide it; known: {CAPABILITY_NAMES})")
            else:
                warnings.append(f"mod.ini: [mod] {key} references unknown capability id 0x{cap_id:04x} "
                                f"(ignored on hosts that do not provide it; known: {CAPABILITY_NAMES})")
        elif min_version > info[1]:
            what = (f"reserved capability 0x{cap_id:04x} ({info[0]})" if info[1] == 0
                    else f"capability 0x{cap_id:04x} ({info[0]})")
            if required:
                warnings.append(f"mod.ini: [mod] {key} needs {what} @{min_version}, "
                                f"this host provides v{info[1]} (mod fails to load here)")
            else:
                warnings.append(f"mod.ini: [mod] {key} needs {what} @{min_version}, "
                                f"this host provides v{info[1]} (unavailable here; optional, the mod should degrade)")
    return entries


def _split_order(value: str) -> list[str]:
    """Split a `[load_order] after/before = a, b` value the same way the loader does."""
    return [tok for tok in re.split(r"[\s,]+", (value or "").strip()) if tok]


def strip_lua(src: str) -> str:
    """Blank out Lua comments and string literals so identifier/API checks do not see prose."""
    out = []
    i, n = 0, len(src)
    while i < n:
        c = src[i]
        if c in "'\"":
            q = c
            out.append(c)
            i += 1
            while i < n:
                if src[i] == "\\":
                    out.append("  ")
                    i += 2
                    continue
                out.append(" ")
                if src[i] == q:
                    i += 1
                    break
                i += 1
            continue
        if c == "[" and i + 1 < n and src[i + 1] in "[=":
            j = i + 1
            eqs = 0
            while j < n and src[j] == "=":
                eqs += 1
                j += 1
            if j < n and src[j] == "[":
                close = "]" + "=" * eqs + "]"
                end = src.find(close, j + 1)
                end = n if end < 0 else end + len(close)
                out.append(" " * (end - i))
                i = end
                continue
        if c == "-" and i + 1 < n and src[i + 1] == "-":
            j = src.find("\n", i)
            j = n if j < 0 else j
            out.append(" " * (j - i))
            i = j
            continue
        out.append(c)
        i += 1
    return "".join(out)


def parse_ini_sections(text: str) -> tuple[dict[str, dict[str, str]], list[str]]:
    sections: dict[str, dict[str, str]] = {"mod": {}}
    problems: list[str] = []
    cur = "mod"
    for lineno, raw in enumerate(text.splitlines(), 1):
        line = raw.strip()
        if not line or line.startswith("#") or line.startswith(";"):
            continue
        if line.startswith("["):
            if not line.endswith("]") or len(line) < 3:
                problems.append(f"line {lineno}: bad section header")
                continue
            cur = line[1:-1].strip()
            sections.setdefault(cur, {})
            continue
        if "=" not in line:
            problems.append(f"line {lineno}: expected key = value")
            continue
        k, v = line.split("=", 1)
        k, v = k.strip(), v.strip()
        v = re.split(r"\s[#;]", v, maxsplit=1)[0].strip()
        if not k:
            problems.append(f"line {lineno}: empty key")
            continue
        # The runtime rejects a second entry for the same target name even inside the same dependency section.
        if cur in DEP_SECTIONS_SET and k in sections.setdefault(cur, {}):
            problems.append(f"line {lineno}: duplicate dependency entry '{k}' in [{cur}]")
        sections.setdefault(cur, {})[k] = v
    return sections, problems


def parse_ini(text: str) -> tuple[dict[str, str], list[str]]:
    """Flattened view (all sections; later keys win) for simple callers."""
    sections, probs = parse_ini_sections(text)
    out: dict[str, str] = {}
    for sec in sections.values():
        out.update(sec)
    return out, probs


def setting_blocks(src: str, name: str) -> list[str]:
    out = []
    for m in re.finditer(r"\b" + re.escape(name) + r"\s*\{", src):
        i = m.end() - 1
        depth = 0
        j = i
        while j < len(src):
            c = src[j]
            if c in "'\"":
                q = c
                j += 1
                while j < len(src):
                    if src[j] == "\\":
                        j += 2
                        continue
                    if src[j] == q:
                        break
                    j += 1
            elif c == "{" and j == i:
                depth += 1
            elif c == "{":
                depth += 1
            elif c == "}":
                depth -= 1
                if depth == 0:
                    out.append(src[i + 1:j])
                    break
            j += 1
    return out


def _common_manifest(mod_dir: Path) -> tuple[dict[str, dict[str, str]], list[str]]:
    mf = mod_dir / "mod.ini"
    if not mf.is_file():
        return {}, ["missing mod.ini"]
    try:
        return parse_ini_sections(mf.read_text(encoding="utf-8"))
    except UnicodeDecodeError:
        return {}, ["mod.ini: not valid UTF-8"]


def _valid_provides(mf: dict[str, str], self_id: str) -> list[str]:
    """Valid, de-duplicated, non-self `[mod] provides` aliases from a manifest section."""
    out: list[str] = []
    for tok in parse_provides(mf.get("provides", "")):
        if valid_mod_id(tok) and tok != self_id and tok not in out:
            out.append(tok)
    return out


def _scanned_mod(d: Path) -> tuple[dict[str, dict[str, str]], dict[str, str]] | None:
    mf = d / "mod.ini"
    if not mf.is_file():
        return None
    try:
        secs, _ = parse_ini_sections(mf.read_text(encoding="utf-8"))
    except (UnicodeDecodeError, OSError):
        return None
    return secs, secs.get("mod", {})


def _sibling_info(mod_dir: Path) -> list[dict]:
    """Sibling mods (excluding mod_dir) with a readable manifest and a valid semver version.

    Only these count as installed targets when resolving dependencies/aliases, mirroring the old
    `_sibling_versions` behavior (a sibling whose version cannot be parsed is not a usable target).
    """
    out: list[dict] = []
    parent = mod_dir.parent
    if not parent.is_dir():
        return out
    for d in sorted(parent.iterdir(), key=lambda p: p.name):
        if not d.is_dir() or d == mod_dir:
            continue
        scanned = _scanned_mod(d)
        if scanned is None:
            continue
        _secs, m = scanned
        mid = m.get("id") or d.name
        v = m.get("version", "")
        if not mid or parse_version(v) is None:
            continue
        out.append({"dir": d, "id": mid, "version": v, "provides": _valid_provides(m, mid)})
    return out


def _sibling_versions(mod_dir: Path) -> dict[str, str]:
    return {s["id"]: s["version"] for s in _sibling_info(mod_dir)}


def _resident_info(mod_dir: Path) -> dict[str, dict]:
    """All sibling dirs (including mod_dir) with a readable manifest, keyed by mod id, for cycle analysis.

    Unlike `_sibling_info`, this keeps mods whose version is invalid/missing so the dependency graph
    matches the previous static graph (which read every parseable sibling mod.ini); edges are still
    range-filtered so broken-version nodes never satisfy a dependency.
    """
    out: dict[str, dict] = {}
    parent = mod_dir.parent
    if not parent.is_dir():
        return out
    for d in sorted(parent.iterdir(), key=lambda p: p.name):
        if not d.is_dir():
            continue
        scanned = _scanned_mod(d)
        if scanned is None:
            continue
        secs, m = scanned
        mid = m.get("id") or d.name
        if not mid:
            continue
        lo = secs.get("load_order", {})
        out[mid] = {
            "dir": d,
            "version": m.get("version", ""),
            "provides": _valid_provides(m, mid),
            "sections": {sec: dict(secs.get(sec, {})) for sec in DEP_SECTIONS},
            "after": _split_order(lo.get("after", "")),
            "before": _split_order(lo.get("before", "")),
        }
    return out


def check_mod(path: str | Path) -> tuple[list[str], list[str]]:
    mod = Path(path)
    errors: list[str] = []
    warnings: list[str] = []
    if not mod.is_dir():
        return [f"{mod}: not a directory"], []
    mf_path = mod / "mod.ini"
    if not mf_path.is_file():
        return [f"{mod}: missing mod.ini"], []
    try:
        text = mf_path.read_text(encoding="utf-8")
    except UnicodeDecodeError:
        return [f"{mod}/mod.ini: not valid UTF-8"], []
    secs, probs = parse_ini_sections(text)
    for p in probs:
        errors.append(f"mod.ini: {p}")
    for sec in secs:
        if sec not in KNOWN_SECTIONS:
            errors.append(f"mod.ini: unknown section [{sec}]")
    mf = secs.get("mod", {})
    for k in REQUIRED:
        if not mf.get(k):
            errors.append(f"mod.ini: missing required field '{k}'")
    if mf.get("id") and mf["id"] != mod.name:
        errors.append(f"mod.ini: id '{mf['id']}' does not match folder name '{mod.name}'")
    if mf.get("id") and not valid_mod_id(mf["id"]):
        errors.append("mod.ini: id may only use [A-Za-z0-9._-] or valid UTF-8, up to 48 UTF-8 bytes")
    kind = mf.get("kind", "lua")
    if kind not in ("lua", "native", "wasm"):
        errors.append(f"mod.ini: unknown kind '{kind}' (lua|native|wasm)")
    if mf.get("api") and mf["api"] != "1":
        errors.append(f"mod.ini: api '{mf['api']}' is not supported (host supports api = 1)")
    if mf.get("game") and mf["game"] != "1.4.0":
        errors.append(f"mod.ini: game '{mf['game']}' is not 1.4.0")
    if mf.get("version") and parse_version(mf["version"]) is None:
        errors.append(f"mod.ini: invalid version '{mf['version']}' (use MAJOR.MINOR.PATCH[-pre])")
    if mf.get("engine", "auto") not in ("auto", "luajit", "lua54"):
        errors.append(f"mod.ini: engine '{mf.get('engine')}' must be auto, luajit or lua54")
    if mf.get("jit", "auto") not in ("auto", "on", "off", "0", "1"):
        errors.append(f"mod.ini: jit '{mf.get('jit')}' must be auto, on or off")
    for k in ("memory_max", "instruction_limit", "timeout_ms"):
        if k in mf and not re.fullmatch(r"\d+\s*([KkMm][iI]?[bB])?", mf[k]):
            errors.append(f"mod.ini: {k} must be a number (optional KiB/MiB suffix)")
    if "permissions" in mf:
        warnings.append("mod.ini: 'permissions' is ignored under the trust model (no permission gating); it can be removed")
    # Optional manifest metadata displayed in the unified Runtime Mods panel / rmod_list; the host stores fixed-size
    # buffers, so reject values that would be truncated there.
    for key, limit in (("author", 63), ("description", 255), ("homepage", 127), ("license", 47)):
        if key in mf:
            value = mf[key]
            if len(value) > limit:
                errors.append(f"mod.ini: {key} is {len(value)} chars (limit {limit})")
            if any(ord(ch) < 32 for ch in value):
                errors.append(f"mod.ini: {key} contains control characters")

    # [mod] provides aliases: comma/space/tab separated names [A-Za-z0-9._-]{1,48}; up to 16, unique, not the mod's
    # own id. Aliases are usable in all six dependency/conflict/advisory sections and [load_order].
    self_id = mf.get("id") or mod.name
    self_provides: list[str] = []
    if "provides" in mf:
        tokens = parse_provides(mf.get("provides", ""))
        if not tokens:
            errors.append("mod.ini: [mod] provides is empty")
        if len(tokens) > MAX_PROVIDES:
            errors.append(f"mod.ini: too many [mod] provides aliases ({len(tokens)}; max {MAX_PROVIDES})")
        seen_provides: set[str] = set()
        for tok in tokens:
            if not valid_mod_id(tok):
                errors.append(f"mod.ini: [mod] provides has bad alias '{tok}' (use [A-Za-z0-9._-] or valid UTF-8, up to 48 UTF-8 bytes)")
                continue
            if tok in seen_provides:
                errors.append(f"mod.ini: [mod] provides has duplicate alias '{tok}'")
                continue
            seen_provides.add(tok)
            if tok == self_id:
                errors.append(f"mod.ini: [mod] provides alias '{tok}' duplicates mod id")
                continue
            self_provides.append(tok)

    # v18 U30 Stage 1: optional `[mod] environment = client|server|both` (default client).
    if "environment" in mf:
        env_val = mf.get("environment", "")
        if env_val not in ("client", "server", "both"):
            errors.append(f"mod.ini: [mod] environment has bad value '{env_val}' (expected client, server, or both)")
        elif env_val == "server":
            warnings.append("mod.ini: [mod] environment = server targets server hosts; current client hosts will reject it until U30 headless server exists")

    # v18 capability requirements: `[mod] requires_capabilities` / `optional_capabilities`, comma/space/tab
    # separated `ID[@MIN_VERSION]` tokens (hex 0x.... or decimal), max 16 each. The runtime checks these before
    # instantiation; here we only validate syntax/structure (errors) and warn about IDs this host cannot satisfy.
    req_caps = _check_capability_list(mf, "requires_capabilities", errors, warnings)
    opt_caps = _check_capability_list(mf, "optional_capabilities", errors, warnings)
    for cap_id, _min_ver in req_caps:
        if any(cid == cap_id for cid, _v in opt_caps):
            warnings.append(f"mod.ini: [mod] capability 0x{cap_id:04x} is listed in both requires_capabilities "
                            "and optional_capabilities (required wins; drop it from optional)")

    # entry files
    if kind == "lua":
        entry = mf.get("lua") or "main.lua"
        if "/" in entry or "\\" in entry or ".." in entry:
            errors.append(f"mod.ini: lua entry '{entry}' must be a plain file name inside the mod folder")
        elif not (mod / entry).is_file():
            errors.append(f"missing Lua entry '{entry}'")
    elif kind == "wasm":
        entries = [(k, mf.get(k, "")) for k in ("wasm", "aot", "aot_x86_64", "aot_aarch64") if mf.get(k, "")]
        if not entries:
            errors.append("mod.ini: kind=wasm needs wasm = <module>.wasm and/or aot/ aot_x86_64/ aot_aarch64 = <module>.aot")
        for key, rel in entries:
            if "/" in rel or "\\" in rel or ".." in rel:
                errors.append(f"mod.ini: {key} entry '{rel}' must be a plain file name inside the mod folder")
            elif not (mod / rel).is_file():
                errors.append(f"missing {key} module '{rel}'")
            else:
                try:
                    magic = (mod / rel).read_bytes()[:4]
                    want = b"\0aot" if key != "wasm" else b"\0asm"
                    if magic != want:
                        errors.append(f"{rel}: bad magic (expected {'\\0aot for AOT' if key != 'wasm' else '\\0asm for wasm'})")
                except OSError:
                    errors.append(f"{rel}: cannot read")
    elif kind == "native":
        keys = ["native"] + [f"native_{os_name}_{arch}"
                             for os_name in ("windows", "android", "linux", "macos")
                             for arch in ("x86_64", "aarch64")]
        if not any(k in mf for k in keys):
            errors.append("mod.ini: kind=native needs native = <library> or native_<os>_<arch> = <library>")
        for key in keys:
            if key not in mf:
                continue
            lib = mf[key]
            if not lib or len(lib.encode("utf-8")) >= 128 or "/" in lib or "\\" in lib or ".." in lib:
                errors.append(f"mod.ini: {key} entry '{lib}' must be a plain file name of 1-127 bytes inside the mod folder")
            elif not (mod / lib).is_file():
                errors.append(f"missing native library '{lib}'")

    # Lua source checks (Lua mods only)
    src = ""
    if kind == "lua":
        entry = mf.get("lua") or "main.lua"
        lua_path = mod / entry
        if lua_path.is_file():
            try:
                src = lua_path.read_text(encoding="utf-8")
            except UnicodeDecodeError:
                errors.append(f"{entry}: not valid UTF-8")
                src = ""
            if len(src.encode("utf-8")) > 1024 * 1024:
                errors.append(f"{entry}: larger than 1 MiB")
            clean = strip_lua(src)
            calls = re.findall(r"\brm\.([A-Za-z_]\w*)", clean)
            for api in sorted(set(calls)):
                if api not in KNOWN_API:
                    warnings.append(f"{entry}: rm.{api} is not a known rm.* API")
            ev_calls = re.findall(r"\brm\.event\s*\(\s*['\"]([^'\"]+)['\"]", src)
            for ev in ev_calls:
                if ev not in EVENTS:
                    errors.append(f"{entry}: unknown event '{ev}' (allowed: {', '.join(sorted(EVENTS))})")
            for page in re.findall(r"\bpage\s*=\s*['\"]([^'\"]+)['\"]", src):
                if page not in PAGES:
                    errors.append(f"{entry}: unknown F1 page '{page}' (allowed: {', '.join(sorted(PAGES))})")
            for block in setting_blocks(src, "setting_choice"):
                cm = re.search(r"\bchoices\s*=\s*\{([^}]*)\}", block, re.S)
                if not cm:
                    errors.append(f"{entry}: setting_choice without choices={{...}}")
                else:
                    names = re.findall(r"['\"]([^'\"]*)['\"]", cm.group(1))
                    if not 1 <= len(names) <= 8:
                        errors.append(f"{entry}: choice setting must have 1..8 choices (has {len(names)})")
                    dm = re.search(r"\bdefault\s*=\s*['\"]([^'\"]+)['\"]", block)
                    if dm and dm.group(1) not in names:
                        errors.append(f"{entry}: default choice '{dm.group(1)}' is not in choices")
            ids = re.findall(r"\bsetting_(?:bool|int|choice)\s*\{\s*id\s*=\s*['\"]([^'\"]+)['\"]", src)
            seen: set[str] = set()
            for sid in ids:
                if sid in seen:
                    errors.append(f"{entry}: duplicate setting id '{sid}'")
                seen.add(sid)
            keys: set[str] = set()
            for m in re.finditer(r"\b(label_key|help_key)\s*=\s*['\"]([^'\"]+)['\"]", src):
                keys.add(m.group(2))
            for m in re.finditer(r"\bchoice_keys\s*=\s*\{([^}]*)\}", src):
                keys.update(re.findall(r"['\"]([^'\"]+)['\"]", m.group(1)))
            loc_dir = mod / "locales"
            loc_problems: dict[tuple[str, str], str] = {}
            if loc_dir.is_dir():
                for f in sorted(loc_dir.glob("*.ini")):
                    if f.stem not in LANGS:
                        errors.append(f"locales/{f.name}: unknown language (allowed: {', '.join(LANGS)})")
                        continue
                    try:
                        lt = f.read_text(encoding="utf-8")
                    except UnicodeDecodeError:
                        errors.append(f"locales/{f.name}: not valid UTF-8")
                        continue
                    vals, lprobs = parse_ini_sections(lt)
                    for p in lprobs:
                        errors.append(f"locales/{f.name}: {p}")
                    for k, v in vals.get("mod", {}).items():
                        if (f.stem, k) in loc_problems:
                            errors.append(f"locales/{f.name}: duplicate key '{k}'")
                        loc_problems[(f.stem, k)] = v
            if keys:
                present_langs = sorted(loc_problems_langs(loc_problems)) if loc_problems else []
                for key in sorted(keys):
                    if not any(k == key for (_l, k) in loc_problems):
                        warnings.append(f"locale key '{key}' is not defined in any locales/*.ini (falls back to the English label/help)")
                    else:
                        for lang in present_langs:
                            if (lang, key) not in loc_problems:
                                warnings.append(f"locale key '{key}' is missing in locales/{lang}.ini")

    # dependencies / conflicts / advisories / load order
    order = secs.get("load_order", {})
    for k in order:
        if k not in ("after", "before"):
            errors.append(f"mod.ini: unknown [load_order] key '{k}' (after|before)")
    sib_list = _sibling_info(mod)
    sib_by_id = {s["id"]: s for s in sib_list}
    providers: dict[str, list[dict]] = {}
    for s in sib_list:
        for alias in s["provides"]:
            providers.setdefault(alias, []).append(s)

    def fmt_targets(ts: list[dict]) -> str:
        return ", ".join(f"{t['id']} {t['version'] or '?'}" for t in ts)

    dep_total = sum(len(secs.get(sec, {})) for sec in DEP_SECTIONS)
    if dep_total > MAX_DEPS:
        errors.append(f"mod.ini: too many dependency entries ({dep_total}; max {MAX_DEPS})")
    seen_targets: dict[str, str] = {}
    for secname, tier in (("dependencies", "required"), ("optional_dependencies", "optional"),
                          ("conflicts", "conflict"), ("recommends", "recommends"),
                          ("suggests", "suggests"), ("soft_conflicts", "soft_conflicts")):
        table = secs.get(secname, {})
        for dep_id, rng_raw in table.items():
            if not valid_mod_id(dep_id):
                errors.append(f"mod.ini: [{secname}] bad mod id '{dep_id}'")
                continue
            if dep_id in seen_targets:
                errors.append(f"mod.ini: duplicate dependency entry '{dep_id}' (in [{seen_targets[dep_id]}] and [{secname}])")
                continue
            seen_targets[dep_id] = secname
            rng = rng_raw or "*"
            ok, why = range_valid(rng)
            if not ok:
                errors.append(f"mod.ini: [{secname}] bad version range for '{dep_id}' ('{rng}'): {why}")
                continue
            hard = tier in ("required", "optional", "conflict")
            # Self-reference by exact id: error for hard tiers, warning for advisory tiers.
            if dep_id == self_id:
                msg = f"mod.ini: [{secname}] '{dep_id}' refers to this mod itself"
                if hard:
                    errors.append(msg)
                else:
                    warnings.append(msg + " (advisory only)")
                continue
            # Self-reference via an alias this mod provides. An exact sibling id always wins over aliases.
            self_alias = dep_id in self_provides and dep_id not in sib_by_id
            if self_alias and (tier == "conflict" or not hard):
                if hard:
                    errors.append(f"mod.ini: [{secname}] '{dep_id}' refers to this mod itself (alias)")
                else:
                    warnings.append(f"mod.ini: [{secname}] '{dep_id}' refers to this mod itself (alias; advisory only)")
                continue
            exact = sib_by_id.get(dep_id)
            targets = [exact] if exact is not None else list(providers.get(dep_id, []))
            if tier == "conflict":
                if not targets:
                    continue
                matching = [t for t in targets if _version_in_range(t["version"], rng)]
                if exact is not None:
                    if matching:
                        errors.append(f"mod.ini: conflicts with sibling '{dep_id}' version {exact['version']} (range {rng})")
                elif matching:
                    errors.append(f"mod.ini: conflicts with alias '{dep_id}' (provider {fmt_targets(matching)}, range {rng})")
                continue
            if tier in ("required", "optional"):
                if not targets:
                    if self_alias:
                        errors.append(f"mod.ini: [{secname}] '{dep_id}' refers to this mod itself (alias)")
                    elif tier == "required":
                        warnings.append(f"required dependency '{dep_id}' is not in a sibling mod folder or provided as an alias (it must be installed; runtime refuses to load without it)")
                    continue
                if any(_version_in_range(t["version"], rng) for t in targets):
                    continue
                if exact is not None:
                    errors.append(f"mod.ini: {tier} dependency '{dep_id}' needs {rng}, sibling is {exact['version']}")
                else:
                    errors.append(f"mod.ini: {tier} dependency alias '{dep_id}' needs {rng}, providers: {fmt_targets(targets)}")
                continue
            if tier == "soft_conflicts":
                if not targets:
                    continue
                matching = [t for t in targets if _version_in_range(t["version"], rng)]
                if exact is not None:
                    if matching:
                        warnings.append(f"mod.ini: [soft_conflicts] conflicts with sibling '{dep_id}' version {exact['version']} (range {rng}); advisory only, runtime warns and continues")
                elif matching:
                    warnings.append(f"mod.ini: [soft_conflicts] conflicts with alias '{dep_id}' (provider {fmt_targets(matching)}, range {rng}); advisory only, runtime warns and continues")
                continue
            # recommends / suggests: warnings only, never errors.
            suffix = "(hint; advisory only)" if tier == "suggests" else "(advisory only)"
            if not targets:
                warnings.append(f"mod.ini: [{secname}] '{dep_id}' {rng} is not in a sibling mod folder or provided as an alias {suffix}")
                continue
            if any(_version_in_range(t["version"], rng) for t in targets):
                continue
            if exact is not None:
                warnings.append(f"mod.ini: [{secname}] '{dep_id}' needs {rng}, sibling is {exact['version']} {suffix}")
            else:
                warnings.append(f"mod.ini: [{secname}] alias '{dep_id}' needs {rng}, providers: {fmt_targets(targets)} {suffix}")

    for k in ("after", "before"):
        tokens = _split_order(order.get(k, ""))
        if len(tokens) > MAX_ORDER:
            errors.append(f"mod.ini: too many [load_order] {k} entries ({len(tokens)}; max {MAX_ORDER})")
        for dep_id in tokens:
            if not valid_mod_id(dep_id):
                errors.append(f"mod.ini: [load_order] {k} has bad mod id '{dep_id}'")

    # Dependency/load-order cycle check among this mod and its sibling mods (static view only). The wait graph
    # mirrors the loader: required/optional edges only to matching versions, [load_order] after/before edges to
    # every resolved target (exact id wins over alias providers), and `before` makes the target wait for the
    # declaring mod. A cycle reachable from this mod (including cycles blocking it) is reported with IDs and edges.
    residents = _resident_info(mod)
    alias_providers: dict[str, list[str]] = {}
    for rid, info in residents.items():
        for alias in info["provides"]:
            alias_providers.setdefault(alias, []).append(rid)

    def resolve_names(name: str, owner: str) -> list[tuple[str, bool]]:
        """(target id, is_alias) for a dependency/order name; exact sibling id wins, self excluded."""
        if name in residents:
            return [] if name == owner else [(name, False)]
        return [(pid, True) for pid in alias_providers.get(name, []) if pid != owner]

    waits: dict[str, list[tuple[str, str]]] = {rid: [] for rid in residents}
    and_wait: dict[str, set[str]] = {rid: set() for rid in residents}  # after targets + `before` declarers
    or_wait: dict[str, list[set[str]]] = {rid: [] for rid in residents}  # one group per required/optional entry
    for rid, info in residents.items():
        own = info["sections"]
        for sec, verb in (("dependencies", "requires"), ("optional_dependencies", "optional")):
            for name, raw_rng in own.get(sec, {}).items():
                if name == rid or not valid_mod_id(name):
                    continue
                rng = raw_rng or "*"
                ok, _why = range_valid(rng)
                if not ok:
                    continue
                matching = [(tid, is_alias) for tid, is_alias in resolve_names(name, rid)
                            if _version_in_range(residents[tid]["version"], rng)]
                if matching:
                    or_wait[rid].append({tid for tid, _ in matching})
                for tid, is_alias in matching:
                    desc = f"{rid} {verb} alias '{name}' -> {tid}" if is_alias else f"{rid} {verb} {tid}"
                    waits[rid].append((tid, desc))
        for name in info["after"]:
            if not valid_mod_id(name):
                continue
            for tid, is_alias in resolve_names(name, rid):
                and_wait[rid].add(tid)
                desc = f"{rid} after alias '{name}' -> {tid}" if is_alias else f"{rid} after {tid}"
                waits[rid].append((tid, desc))
        for name in info["before"]:
            if not valid_mod_id(name):
                continue
            for tid, is_alias in resolve_names(name, rid):
                and_wait[tid].add(rid)
                desc = f"{rid} before alias '{name}' -> {tid}" if is_alias else f"{rid} before {tid}"
                waits[tid].append((rid, desc))

    # Nodes that can be ordered/started, mirroring the loader: an entry waits for every after/before target, and
    # for each required/optional entry it waits until at least one matching provider is ready (exact id or any
    # matching alias provider) -- so a second matching provider that depends back on the dependent does not create
    # a false cycle while another matching provider can load first.
    ready: set[str] = set()
    changed = True
    while changed:
        changed = False
        for rid in residents:
            if rid in ready:
                continue
            if and_wait[rid] - ready:
                continue
            if any(not (grp & ready) for grp in or_wait[rid]):
                continue
            ready.add(rid)
            changed = True
    pending = set(residents) - ready

    if self_id in pending:
        seen_cycle: set[str] = set()
        explored: set[str] = set()
        stack: list[str] = []

        def edge_desc(u: str, v: str) -> str | None:
            for nxt, desc in waits.get(u, []):
                if nxt == v:
                    return desc
            return None

        def dfs(node: str) -> None:
            stack.append(node)
            for nxt, _desc in waits.get(node, []):
                if nxt == node:
                    continue
                if nxt in stack:
                    idx = stack.index(nxt)
                    cyc_nodes = stack[idx:]
                    rot = min(range(len(cyc_nodes)), key=lambda i: cyc_nodes[i])
                    key = " -> ".join(cyc_nodes[rot:] + cyc_nodes[:rot])
                    if key in seen_cycle:
                        continue
                    seen_cycle.add(key)
                    if idx == 0:
                        path = " -> ".join(cyc_nodes + [cyc_nodes[0]])
                        edges: list[str] = []
                    else:
                        path = " -> ".join(stack + [nxt])
                        edges = []
                        for u, v in zip(stack[:idx + 1], stack[1:idx + 1]):
                            desc = edge_desc(u, v)
                            if desc and desc not in edges:
                                edges.append(desc)
                    cset = set(cyc_nodes)
                    for u in cyc_nodes:
                        for v, desc in waits.get(u, []):
                            if v in cset and desc not in edges:
                                edges.append(desc)
                    detail = f" ({'; '.join(edges)})" if edges else ""
                    errors.append(f"mod.ini: dependency cycle: {path}{detail}")
                elif nxt in pending and nxt not in explored:
                    dfs(nxt)
            stack.pop()
            explored.add(node)

        dfs(self_id)

    return errors, warnings


def loc_problems_langs(problems: dict[tuple[str, str], str]) -> set[str]:
    return {lang for (lang, _k) in problems}


def main(argv: list[str]) -> int:
    quiet = False
    args = []
    for a in argv[1:]:
        if a in ("-q", "--quiet"):
            quiet = True
        elif a in ("-h", "--help"):
            print(__doc__.strip())
            return 0
        else:
            args.append(a)
    if not args:
        print(__doc__.strip(), file=sys.stderr)
        return 2
    total_e = total_w = 0
    for a in args:
        errors, warnings = check_mod(a)
        total_e += len(errors)
        total_w += len(warnings)
        if not quiet or errors or warnings:
            print(f"{a}: {len(errors)} error(s), {len(warnings)} warning(s)")
            for e in errors:
                print(f"  error: {e}")
            for w in warnings:
                print(f"  warning: {w}")
    if not quiet:
        print(f"rmod_check: {total_e} error(s), {total_w} warning(s)")
    return 1 if total_e else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
