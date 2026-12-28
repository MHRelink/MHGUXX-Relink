#!/usr/bin/env python3
"""Static checker for MHGUXX-Relink Runtime Mods (Phase 1.5: trust model, dependencies, Lua + native).

Usage: rmod_check.py [-q] MOD_DIR [MOD_DIR...]
Exit status: 0 no errors (warnings allowed), 1 errors, 2 usage/I/O.
"""
from __future__ import annotations
import re
import sys
from pathlib import Path

LANGS = ("en", "es", "zh", "ko", "ja", "fr", "de", "ru")
KNOWN_API = {
    "api_version", "log", "notify", "setting_bool", "setting_int", "setting_choice", "setting_text",
    "setting_float", "setting_action", "config_get_bool", "config_get_int", "config_get_choice",
    "config_get_text", "config_get_float", "hook", "hook_remove", "hook_insn", "insn_remove", "insn_skip", "event", "event_remove", "call_arg",
    "ui_panel", "ui_page", "ui_remove", "ui_text", "ui_button", "ui_checkbox", "ui_slider", "ui_input", "ui_select",
    "ui_table", "ui_tree", "ui_tree_end",
    "call_set_arg", "call_result", "call_set_result", "call_next", "call_skip", "guest_read_u32",
    "guest_write_u32", "guest_read_bytes", "guest_write_bytes", "guest_call", "guest_call_fp", "hit_context", "guest_alloc", "guest_free", "guest_exec", "guest_scan", "point_addr",
    "asset_read", "asset_list", "shared_set", "shared_get", "shared_delete", "shared_exists", "shared_keys", "data_list", "romfs_list", "save_read", "save_write", "save_delete", "save_exists",
    "save_tx_begin", "save_tx_write", "save_tx_delete", "save_tx_commit", "save_tx_discard", "save_tx_status", "save_tx_recover",
    "data_read", "data_write", "data_delete", "data_exists", "romfs_read", "romfs_exists", "ui_font", "ui_font_raw", "ui_font_use", "ui_texture", "ui_texture_raw", "ui_texture_destroy", "ui_image", "ui_image_at", "ui_space",
    "ui_rect", "ui_line", "ui_text_at", "ui_progress", "ui_content_w", "ui_content_h",
    "patch_add", "patch_remove", "game_base",
    "register_content", "register_style_module_v1", "forge_content", "content_claim", "content_alloc", "content_meta", "content_meta_get", "content_list",
    "instance_create", "instance_get", "instance_list", "instance_update", "instance_delete",
    "guest_arena_stats", "input_down", "input_key_pressed", "input_mouse", "input_mouse_free", "input_pressed",
    "input_released", "input_sticks", "input_touch", "keybind_get", "keybind_mod", "keybind_rows", "keybind_set",
    "net_accept", "net_close", "net_recv", "net_recvfrom", "net_resolve", "net_send", "net_sendto",
    "net_tcp_connect", "net_tcp_listen", "net_udp_open", "net_ldn_open", "net_ldn_send", "net_ldn_sendto", "net_ldn_recv", "net_ldn_close", "proxy_create", "proxy_ready", "proxy_model", "proxy_draw", "proxy_destroy", "call_point", "shader_override", "shader_patch", "shader_clear", "touch_button_add", "touch_button_set", "touch_button_remove", "touch_button_state", "touch_points", "touch_events", "nvn_draw", "nvn_draws", "pcm_v1",
    "register_monsters_v2", "scene_atlas_v1", "scene_submit_v1", "setting_locale", "ui_panel_focus",
    "monster_observation_v1", "monster_cue_v1", "monster_spatial_v1",
    "magnet_spike_v1", "magnet_spike_command_v1",
    "MS_DRAWN", "MS_SOLO", "MS_EVADED", "MS_CHARGED", "MS_MARKED",
    "MS_EVADE", "MS_X", "MS_A", "MS_CHORD", "MS_CHANGE_MODE", "MS_STEP_FORWARD",
    "MS_STEP_RIGHT", "MS_MAGNET_ATTACK", "MS_STEP_BACK", "MS_BOOST", "MS_GUARD",
    "MS_STEP_LEFT", "MS_SHOT", "MS_REPEL", "MS_ATTRACT",
    "monster_action_v1", "monster_action_state_v1", "monster_trace_v1", "monster_world_v1", "monster_combat_v1",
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
    "ACTION_LAUNCH", "ACTION_ATTACK", "ACTION_RESHAPE", "ACTION_CANCEL", "ACTION_BONE", "ACTION_MATERIAL",
    "ACTION_BREAK_HP", "ACTION_HIT_ZONE", "ACTION_TRAP_BONUS", "ACTION_POSE_PAIR",
    "ACTION_REACTION_GUARD", "GUARD_FLINCH", "GUARD_SECONDARY", "COMBAT_GUARDED", "COMBAT_REACTION",
    "ACTION_GRIP_JOINT", "HUNTER_SLAMMED",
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
    "PCM_PLAY_MIX", "PCM_UPDATE_MIX", "PCM_MIX_V1", "SCENE_VERSION_V1", "SCENE_ADDITIVE_V1", "SCENE_RADIAL_V1",
    "SCENE_TEXTURED_V1", "SCENE_MAX_SIDE_V1", "SCENE_MAX_VERTICES_V1", "SCENE_DEPTH_FADE_V1",
    "SCENE_SOFT_EDGE_V1",
    "mod_loaded", "mod_version", "BEFORE", "AROUND", "AFTER", "REPLACE", "OVERRIDE",
}
EVENTS = {"host.frame", "host.settings_save", "game.update", "game.hit", "game.monster.apply", "game.monster.aggro",
          "game.reaction.rank", "game.net.action", "game.equip.lookup", "game.hit.damage", "game.hit.settle",
          "game.equip.icon_rect", "game.equip.icon_set", "game.magnet_spike"}
PAGES = {"display", "graphics", "controls", "multiplayer", "network", "friends", "misc", "mods", "cheats", "menu"}
KNOWN_SECTIONS = {"mod", "dependencies", "optional_dependencies", "conflicts", "load_order"}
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


def _sibling_versions(mod_dir: Path) -> dict[str, str]:
    out: dict[str, str] = {}
    parent = mod_dir.parent
    if not parent.is_dir():
        return out
    for d in parent.iterdir():
        if not d.is_dir() or d == mod_dir:
            continue
        mf = d / "mod.ini"
        if not mf.is_file():
            continue
        try:
            secs, _ = parse_ini_sections(mf.read_text(encoding="utf-8"))
            m = secs.get("mod", {})
            mid = m.get("id") or d.name
            v = m.get("version", "")
            if mid and parse_version(v) is not None:
                out[mid] = v
        except (UnicodeDecodeError, OSError):
            pass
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
    if mf.get("id") and not re.fullmatch(r"[A-Za-z0-9._-]{1,48}", mf["id"]):
        errors.append("mod.ini: id may only use [A-Za-z0-9._-], up to 48 chars")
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

    # dependencies / conflicts / load order
    deps = secs.get("dependencies", {})
    optdeps = secs.get("optional_dependencies", {})
    conflicts = secs.get("conflicts", {})
    order = secs.get("load_order", {})
    for k in order:
        if k not in ("after", "before"):
            errors.append(f"mod.ini: unknown [load_order] key '{k}' (after|before)")
    siblings = _sibling_versions(mod)
    self_id = mf.get("id") or mod.name
    for secname, table, kindname in (("dependencies", deps, "required"), ("optional_dependencies", optdeps, "optional"),
                                     ("conflicts", conflicts, "conflict")):
        for dep_id, rng in table.items():
            if not re.fullmatch(r"[A-Za-z0-9._-]{1,48}", dep_id):
                errors.append(f"mod.ini: [{secname}] bad mod id '{dep_id}'")
                continue
            rng = rng or "*"
            ok, why = range_valid(rng)
            if not ok:
                errors.append(f"mod.ini: [{secname}] bad version range for '{dep_id}' ('{rng}'): {why}")
                continue
            if dep_id == self_id:
                errors.append(f"mod.ini: [{secname}] '{dep_id}' refers to this mod itself")
                continue
            if dep_id not in siblings:
                if kindname == "required":
                    warnings.append(f"required dependency '{dep_id}' is not in a sibling mod folder (it must be installed; runtime refuses to load without it)")
                continue
            if kindname == "conflict":
                try:
                    if range_matches(siblings[dep_id], rng):
                        errors.append(f"mod.ini: conflicts with sibling '{dep_id}' version {siblings[dep_id]} (range {rng})")
                except ValueError:
                    pass
            else:
                try:
                    if not range_matches(siblings[dep_id], rng):
                        errors.append(f"mod.ini: {kindname} dependency '{dep_id}' needs {rng}, sibling is {siblings[dep_id]}")
                except ValueError:
                    pass
    for k in ("after", "before"):
        for dep_id in re.split(r"[,\s]+", order.get(k, "")):
            if dep_id and not re.fullmatch(r"[A-Za-z0-9._-]{1,48}", dep_id):
                errors.append(f"mod.ini: [load_order] {k} has bad mod id '{dep_id}'")

    # required-dependency cycle among this mod and its sibling mods (static view only)
    def reqs_of(d: Path) -> list[str]:
        try:
            s, _ = parse_ini_sections((d / "mod.ini").read_text(encoding="utf-8"))
            return list(s.get("dependencies", {}).keys())
        except (OSError, UnicodeDecodeError):
            return []

    graph: dict[str, list[str]] = {}
    parent = mod.parent
    if parent.is_dir():
        for d in parent.iterdir():
            if d.is_dir() and (d / "mod.ini").is_file():
                try:
                    s, _ = parse_ini_sections((d / "mod.ini").read_text(encoding="utf-8"))
                    mid = s.get("mod", {}).get("id") or d.name
                    graph[mid] = list(s.get("dependencies", {}).keys())
                except (OSError, UnicodeDecodeError):
                    pass
    if self_id in graph:
        seen_cycle: set[str] = set()
        stack: list[str] = []

        def dfs(node: str) -> None:
            stack.append(node)
            for nxt in graph.get(node, []):
                if nxt == node:
                    continue
                if nxt in stack:
                    cyc = stack[stack.index(nxt):] + [nxt]
                    key = " -> ".join(cyc)
                    if key not in seen_cycle and self_id in cyc:
                        seen_cycle.add(key)
                        errors.append(f"mod.ini: dependency cycle: {key}")
                elif nxt in graph:
                    dfs(nxt)
            stack.pop()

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
