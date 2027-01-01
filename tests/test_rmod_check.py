"""Tests for sdk/runtime-mod/rmod_check.py (trust model, dependencies/semver, native)."""
import importlib.util
import re
import shutil
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
spec = importlib.util.spec_from_file_location("rmod_check", ROOT / "sdk/runtime-mod/rmod_check.py")
rc = importlib.util.module_from_spec(spec)
spec.loader.exec_module(rc)

GOOD_LUA = """rm.setting_bool{ id='flag', label='Flag', default=true }
rm.setting_choice{ id='mode', label='Mode', choices={'A','B'}, default='A' }
rm.setting_text{ id='note', label='Note', default='hi' }
rm.setting_float{ id='rate', label='Rate', default=1.0, min=0, max=2, step=0.5 }
rm.setting_action{ id='run', label='Run', fn=function() end }
local h, e = rm.hook('game.hit', rm.BEFORE, 0, function(call) end)
if not h then error(e) end
local ev, e2 = rm.event('host.frame', function(ev) end)
if not ev then error(e2) end
rm.log('info', 'ok')
local submit = rm.register_content
local legacy = rm.forge_content
"""

BASE = {
    "id": None, "name": "Test Mod", "version": "1.0.0", "kind": "lua", "api": "1",
    "game": "1.4.0", "lua": "main.lua",
}


class RmodCheckTest(unittest.TestCase):
    def setUp(self):
        self.tmp = Path(tempfile.mkdtemp(prefix="rmod-check-"))

    def tearDown(self):
        shutil.rmtree(self.tmp, ignore_errors=True)

    def make(self, mod="testmod", fields=None, lua=GOOD_LUA, locales=None, extra=""):
        d = self.tmp / mod
        shutil.rmtree(d, ignore_errors=True)
        d.mkdir(parents=True)
        f = dict(BASE)
        f["id"] = mod
        if fields:
            f.update(fields)
        text = "[mod]\n" + "".join(f"{k} = {v}\n" for k, v in f.items() if v is not None)
        if extra:
            text += "\n" + extra + "\n"
        (d / "mod.ini").write_text(text, encoding="utf-8")
        if lua is not None:
            (d / "main.lua").write_text(lua, encoding="utf-8")
        for name, body in (locales or {}).items():
            (d / "locales").mkdir(exist_ok=True)
            (d / "locales" / name).write_text(body, encoding="utf-8")
        return d

    def errors(self, d):
        return rc.check_mod(d)

    def test_examples_pass(self):
        for name in ("hello-f1", "hit-logger", "dep-lib", "dep-user"):
            e, w = self.errors(ROOT / "sdk/runtime-mod/examples" / name)
            self.assertEqual(e, [], f"{name}: {e}")
            self.assertEqual(w, [], f"{name}: {w}")

    def test_bindings_match_sdk(self):
        lua = (ROOT / 'runtime/runtime_mod_lua.c').read_text(encoding='utf-8')
        host = set(re.findall(r'{"(\w+)", l_', lua) + re.findall(r'CONSTANT\(([A-Z0-9_]+)\)', lua))
        self.assertFalse(host - rc.KNOWN_API, host - rc.KNOWN_API)
        wasm = (ROOT / 'runtime/runtime_mod_wasm.c').read_text(encoding='utf-8')
        header = (ROOT / 'sdk/runtime-mod/wasm/rmod_wasm.h').read_text(encoding='utf-8')
        self.assertEqual(set(re.findall(r'{"(rm_\w+)"', wasm)), set(re.findall(r'RM_IMPORT\("(rm_\w+)"', header)))

    def test_monster_hook_ids(self):
        header = (ROOT / 'runtime/mod_native_content.h').read_text(encoding='utf-8')
        lua = (ROOT / 'runtime/runtime_mod_lua.c').read_text(encoding='utf-8')
        guest = (ROOT / 'runtime/gu/src/monster/rm.rs').read_text(encoding='utf-8')
        hooks = re.findall(r'\bRM_(HOOK_\w+)', header)
        variants = guest.split('enum Hook {', 1)[1].split('}', 1)[0]
        self.assertEqual([h[5:].replace('_', '').lower() for h in hooks],
                         re.findall(r'[a-z]+', variants.lower()))
        self.assertCountEqual(hooks, re.findall(r'CONSTANT\((HOOK_\w+)\)', lua))
        self.assertEqual(set(hooks), {name for name in rc.KNOWN_API if name.startswith('HOOK_')})

    def test_monster_op_ids(self):
        header = (ROOT / 'runtime/mod_native_content.h').read_text(encoding='utf-8')
        lua = (ROOT / 'runtime/runtime_mod_lua.c').read_text(encoding='utf-8')
        ops = re.findall(r'\bRM_(MOP_\w+)', header)
        guest = (ROOT / 'runtime/gu/src/monster/rm/ops.rs').read_text(encoding='utf-8')
        ids = re.findall(r'const (\w+): u32 = (\d+);', guest)
        self.assertEqual(ids, [(name[4:], str(i)) for i, name in enumerate(ops, 1)])
        self.assertCountEqual(ops, re.findall(r'CONSTANT\((MOP_\w+)\)', lua))
        self.assertEqual(set(ops), {name for name in rc.KNOWN_API if name.startswith('MOP_')})
        self.assertIn('monster_op_v1', rc.KNOWN_API)

    def test_valid_mod(self):
        e, w = self.errors(self.make())
        self.assertEqual(e, [])
        self.assertEqual(w, [])

    def test_trust_full_lua_no_forbidden_globals(self):
        e, w = self.errors(self.make(lua=GOOD_LUA + "os.time()\nio.open('x')\nrequire('y')\n"))
        self.assertEqual(e, [])
        self.assertEqual(w, [])

    def test_permissions_ignored_warning(self):
        e, w = self.errors(self.make(fields={"permissions": "ui.settings, nonsense.perm"}))
        self.assertEqual(e, [])
        self.assertTrue(any("permissions" in x for x in w), w)

    def test_bad_manifest(self):
        cases = [
            ({"game": "1.5.0"}, "1.4.0"),
            ({"kind": "wasm"}, "wasm"),
            ({"api": "2"}, "api"),
            ({"id": "other"}, "match folder"),
            ({"version": "not-semver"}, "invalid version"),
            ({"lua": "missing.lua"}, "missing"),
        ]
        for fields, needle in cases:
            e, _ = self.errors(self.make(fields=fields, lua=GOOD_LUA if fields.get("lua") != "missing.lua" else GOOD_LUA))
            self.assertTrue(any(needle in x for x in e), f"{fields}: {e}")

    def test_bad_range_and_section(self):
        e, _ = self.errors(self.make(extra="[dependencies]\ndep-lib = >=oops"))
        self.assertTrue(any("bad version range" in x for x in e), e)
        e, _ = self.errors(self.make(extra="[nonsense]\nx = 1"))
        self.assertTrue(any("nonsense" in x for x in e), e)
        e, _ = self.errors(self.make(extra="[load_order]\nsideways = dep-lib"))
        self.assertTrue(any("after|before" in x for x in e), e)

    def test_bad_event_and_unknown_api(self):
        lua = GOOD_LUA.replace("host.frame", "game.quest")
        e, _ = self.errors(self.make(lua=lua))
        self.assertTrue(any("game.quest" in x for x in e), e)
        lua2 = GOOD_LUA.replace("host.frame", "game.hit")
        e2, w2 = self.errors(self.make(mod="gameev", lua=lua2))
        self.assertEqual(e2, [])
        self.assertEqual(w2, [])
        e, w = self.errors(self.make(lua=GOOD_LUA + "rm.magic_api(1, 2)\n"))
        self.assertTrue(any("rm.magic_api" in x for x in w), w)

    def test_camera_api(self):
        lua = GOOD_LUA + "if rm.camera_watch and rm.camera_watch() then local v = rm.camera() end\n"
        self.assertEqual(self.errors(self.make(lua=lua)), ([], []))

    def test_lua_effects_api(self):
        lua = GOOD_LUA + "local fx = rm.fx\nif fx and fx.available() then rm.fx.load('effects/demo.efkefc') end\n"
        self.assertEqual(self.errors(self.make(lua=lua)), ([], []))

    def test_quest_party_api(self):
        errors, warnings = self.errors(self.make(lua=GOOD_LUA + "local party, err = rm.quest_party()\n"))
        self.assertEqual((errors, warnings), ([], []))

    def test_ldn_status_api(self):
        errors, warnings = self.errors(self.make(lua=GOOD_LUA + "local s, e = rm.net_ldn_status()\n"))
        self.assertEqual((errors, warnings), ([], []))

    def test_lifecycle_capability_api(self):
        lua = GOOD_LUA + """
local v = rm.capability(0x0001)
local f = rm.capability_flags(0x0005)
local st = rm.stage()
local ready = rm.mod_ready('dep-lib')
local ms = rm.mod_state('dep-lib')
local h, err = rm.on_stage('ready', function() rm.log('info', 'ready') end)
if h then rm.stage_hook_remove(h) end
local hs = rm.on_stage('setup', function() end)
local hd = rm.on_stage('shutdown', function() end)
"""
        errors, warnings = self.errors(self.make(lua=lua))
        self.assertEqual((errors, warnings), ([], []))

    def test_capability_ids_match_header(self):
        header = (ROOT / "runtime/mod_capabilities.h").read_text(encoding="utf-8")
        ids = {int(value, 16): name.lower().replace("_", ".")
               for name, value in re.findall(r"RM_CAP_([A-Z0-9_]+)_V1\s+(0x[0-9a-fA-F]+)u?", header)}
        self.assertEqual(ids, {cid: info[0] for cid, info in rc.CAPABILITIES.items()})
        self.assertEqual(int(re.search(r"RM_CAP_FLAG_EXPERIMENTAL\s+(0x[0-9a-fA-F]+)u?", header).group(1), 16), 1)

    def test_capability_token_parser(self):
        # Matches the C loader's strtoul(token, &end, 0): hex, leading-zero octal, decimal; @min_version decimal.
        self.assertEqual(rc.parse_capability_token("0x0005@1"), (5, 1, None))
        self.assertEqual(rc.parse_capability_token("5"), (5, 1, None))
        self.assertEqual(rc.parse_capability_token("0X0002"), (2, 1, None))
        self.assertEqual(rc.parse_capability_token("010"), (8, 1, None))
        self.assertEqual(rc.parse_capability_token("0x0005@4294967295"), (5, 0xFFFFFFFF, None))
        for tok, needle in (("0x0005@", "bad capability version in '0x0005@'"),
                            ("0x0005@0", "bad capability version in '0x0005@0'"),
                            ("0x0005@1@2", "bad capability version in '0x0005@1@2'"),
                            ("0x0005@x", "bad capability version in '0x0005@x'"),
                            ("0", "bad capability id '0'"),
                            ("0x0", "bad capability id '0x0'"),
                            ("08", "bad capability id '08'"),
                            ("0x100000000", "bad capability id '0x100000000'"),
                            ("notacap", "bad capability id 'notacap'"),
                            ("0x0001x", "bad capability token '0x0001x'"),
                            ("123abc", "bad capability token '123abc'")):
            cid, minver, why = rc.parse_capability_token(tok)
            self.assertEqual((cid, minver), (0, 0), tok)
            self.assertIn(needle, why or "", tok)

    def test_capability_requirements_valid(self):
        cases = [
            {"requires_capabilities": "0x0001, 0x0005@1"},
            {"requires_capabilities": "0x0001 0x0002", "optional_capabilities": "0x0005"},
            {"requires_capabilities": "1, 2", "optional_capabilities": "5@1"},
            {"requires_capabilities": "0x0001,0x0002\t0x0005@1"},
            {"optional_capabilities": "0x0001, 0x0005@1"},
            {"requires_capabilities": "0x0001, "},
            # U28a: 0x0006 content32.catalog is advertised at v1 (no longer reserved/proposed).
            {"requires_capabilities": "0x0006"},
            {"requires_capabilities": "6@1"},
            {"optional_capabilities": "0x0006@1"},
        ]
        for i, fields in enumerate(cases):
            e, w = self.errors(self.make(mod=f"cap{i}", fields=fields))
            self.assertEqual((e, w), ([], []), fields)

    def test_capability_requirements_errors(self):
        cases = [
            ("", "requires_capabilities is empty"),
            ("0x0001, 0x0001", "duplicate capability id 0x0001"),
            ("5, 0x0005", "duplicate capability id 0x0005"),
            ("notacap", "bad capability id 'notacap'"),
            ("0x0001x", "bad capability token '0x0001x'"),
            ("0x0001@0", "bad capability version in '0x0001@0'"),
            ("0x0001@1@2", "bad capability version in '0x0001@1@2'"),
            ("0", "bad capability id '0'"),
            ("08", "bad capability id '08'"),
            (", ".join(f"0x{i:04x}" for i in range(1, 18)), "too many [mod] requires_capabilities entries (17; max 16)"),
        ]
        for i, (value, needle) in enumerate(cases):
            e, _w = self.errors(self.make(mod=f"badcap{i}", fields={"requires_capabilities": value}))
            self.assertTrue(any(needle in x for x in e), f"{value!r}: {e}")
        e, _w = self.errors(self.make(mod="badcapopt", fields={"optional_capabilities": "0x0001, 0x0001"}))
        self.assertTrue(any("optional_capabilities has duplicate capability id 0x0001" in x for x in e), e)
        e, _w = self.errors(self.make(mod="badcapemptyopt", fields={"optional_capabilities": ""}))
        self.assertTrue(any("optional_capabilities is empty" in x for x in e), e)

    def test_capability_requirements_warnings(self):
        # Unknown capability IDs warn only (the runtime fails required or logs optional ones; a newer host may provide them).
        for fields, needle in (
            ({"requires_capabilities": "0x0099"}, "requires_capabilities references unknown capability id 0x0099"),
            ({"optional_capabilities": "0x0099"}, "optional_capabilities references unknown capability id 0x0099"),
            ({"requires_capabilities": "0x0003"},
             "requires_capabilities needs reserved capability 0x0003 (content32) @1, this host provides v0"),
            # 0x0004 icon16 has been provided at v1 since U29: only a higher @min_version warns.
            ({"optional_capabilities": "0x0004@2"},
             "optional_capabilities needs capability 0x0004 (icon16) @2, this host provides v1"),
            # 0x0006 content32.catalog has been provided at v1 since U28a: only a higher @min_version warns.
            ({"optional_capabilities": "0x0006@2"},
             "optional_capabilities needs capability 0x0006 (content32.catalog) @2, this host provides v1"),
            ({"requires_capabilities": "0x0006@2"},
             "requires_capabilities needs capability 0x0006 (content32.catalog) @2, this host provides v1"),
            ({"requires_capabilities": "0x0001@2"},
             "requires_capabilities needs capability 0x0001 (lifecycle) @2, this host provides v1"),
            ({"optional_capabilities": "0x0005@2"},
             "optional_capabilities needs capability 0x0005 (render.effects) @2, this host provides v1"),
            ({"requires_capabilities": "0x0001", "optional_capabilities": "0x0001"},
             "capability 0x0001 is listed in both requires_capabilities and optional_capabilities"),
        ):
            e, w = self.errors(self.make(mod="warncap", fields=fields))
            self.assertEqual(e, [], fields)
            self.assertTrue(any(needle in x for x in w), f"{fields}: {w}")
        # 0x0006 must be a known, supported ID: no unknown/reserved warning, and @1 is satisfied.
        _e, w = self.errors(self.make(mod="warncap6", fields={"optional_capabilities": "0x0006"}))
        self.assertFalse(any("unknown capability" in x or "reserved capability" in x for x in w), w)
        # 0x0004 icon16 (U29) is provided at v1 as well: @1 is satisfied and only a higher @min_version warns.
        _e, w = self.errors(self.make(mod="warncap4", fields={"requires_capabilities": "0x0004"}))
        self.assertFalse(any("unknown capability" in x or "reserved capability" in x or "provides v" in x for x in w), w)
        _e, w = self.errors(self.make(mod="warncap6req", fields={"requires_capabilities": "0x0006"},
                                      lua=GOOD_LUA))
        self.assertEqual((_e, w), ([], []))

    def test_unknown_mod_keys_still_ignored(self):
        e, w = self.errors(self.make(fields={"some_future_key": "whatever"}))
        self.assertEqual((e, w), ([], []))

    def test_monster_action_api(self):
        lua = GOOD_LUA + """
local w = rm.monster_world_v1()
rm.monster_action_v1{kind=rm.ACTION_CAMERA,slot=0,weight=1,fov=60}
rm.monster_action_v1{kind=rm.ACTION_FLIGHT,slot=0,mode=rm.FLIGHT_TAKEOFF,velocity={0,6,1},radius=4,relative=1}
local s = rm.monster_action_state_v1(0)
local h = rm.monster_trace_v1{start={1,2,3}, radius=10, layers=rm.TRACE_DEFAULT_LAYERS}
if h and h.hit and h.flags == rm.TRACE_HIT + rm.TRACE_INITIAL + rm.TRACE_NORMAL + rm.TRACE_SURFACE then
    rm.monster_action_v1{kind=rm.ACTION_ATTACK,flags=rm.ACTION_CLIP_TERRAIN,slot=1,
                         group=4, priority=2, radius=8, frames=3}
end
rm.monster_action_v1{kind=rm.ACTION_MATERIAL,slot=0,flags=rm.MATERIAL_BASE_MAP,source=3}
if s and s.status == rm.ACTION_ACTIVE then
    rm.monster_action_v1{kind=rm.ACTION_CANCEL,slot=0}
end
"""
        self.assertEqual(self.errors(self.make(lua=lua)), ([], []))

    def test_missing_locale_key_warns(self):
        lua = GOOD_LUA.replace("label='Flag'", "label='Flag', label_key='label.flag'")
        d = self.make(lua=lua, locales={"en.ini": "label.flag = Flag\n"})
        e, w = self.errors(d)
        self.assertEqual(e, [])
        self.assertEqual(w, [])
        d2 = self.make(mod="testmod2", lua=lua, locales={"zh.ini": "label.flag = 标志\n", "en.ini": "name = Test\n"})
        e, w = self.errors(d2)
        self.assertEqual(e, [])
        self.assertTrue(any("missing in locales/en.ini" in x for x in w), w)

    def test_bad_locale_language(self):
        e, _ = self.errors(self.make(locales={"xx.ini": "a = b\n"}))
        self.assertTrue(any("xx.ini" in x for x in e), e)

    def test_setting_ids_and_default(self):
        lua = "rm.setting_bool{ id='a', label='A' }\nrm.setting_bool{ id='a', label='B' }\n"
        e, _ = self.errors(self.make(lua=lua))
        self.assertTrue(any("duplicate setting id" in x for x in e), e)
        lua = "rm.setting_choice{ id='m', label='M', choices={'A','B'}, default='C' }\n"
        e, _ = self.errors(self.make(lua=lua))
        self.assertTrue(any("default choice" in x for x in e), e)

    def test_manifest_example_parses(self):
        vals, probs = rc.parse_ini((ROOT / "sdk/runtime-mod/mod.ini.example").read_text(encoding="utf-8"))
        self.assertEqual(probs, [])
        self.assertEqual(vals["id"], "my-mod")
        self.assertEqual(vals["game"], "1.4.0")

    def test_dependencies_present_and_version(self):
        self.make("lib", fields={"version": "2.1.0"}, lua="rm.log('lib')\n")
        d = self.make(extra="[dependencies]\nlib = >=2.0.0, <3.0.0")
        e, w = self.errors(d)
        self.assertEqual(e, [])
        self.assertEqual(w, [])
        d = self.make(mod="user2", extra="[dependencies]\nlib = >=3.0.0")
        e, _ = self.errors(d)
        self.assertTrue(any("needs >=3.0.0" in x for x in e), e)

    def test_dependency_missing_warning(self):
        d = self.make(extra="[dependencies]\nnot-here = >=1.0.0")
        e, w = self.errors(d)
        self.assertEqual(e, [])
        self.assertTrue(any("not-here" in x and "not in a sibling" in x for x in w), w)

    def test_dependency_does_not_require_enabled_txt(self):
        # Drop-in auto-load: a dependency need not be listed in enabled.txt; no warning should ask for that.
        self.make("lib", fields={"version": "2.1.0"}, lua="rm.log('lib')\n")
        (self.tmp / "enabled.txt").write_text("user\n", encoding="utf-8")
        d = self.make(extra="[dependencies]\nlib = >=1.0.0")
        e, w = self.errors(d)
        self.assertEqual(e, [])
        self.assertEqual(w, [])

    def test_optional_and_conflict(self):
        self.make("lib", fields={"version": "2.1.0"}, lua="rm.log('lib')\n")
        e, _ = self.errors(self.make(extra="[optional_dependencies]\nlib = >=2.0.0"))
        self.assertEqual(e, [])
        e, _ = self.errors(self.make(extra="[optional_dependencies]\nlib = >=9.0.0"))
        self.assertTrue(any("optional dependency 'lib' needs >=9.0.0" in x for x in e), e)
        e, _ = self.errors(self.make(extra="[conflicts]\nlib = >=2.0.0"))
        self.assertTrue(any("conflicts with sibling 'lib'" in x for x in e), e)
        e, _ = self.errors(self.make(extra="[conflicts]\nlib = >=3.0.0"))
        self.assertEqual(e, [])

    def test_self_dependency_and_cycle(self):
        e, _ = self.errors(self.make(extra="[dependencies]\ntestmod = >=1.0.0"))
        self.assertTrue(any("itself" in x for x in e), e)
        self.make("a", extra="[dependencies]\nb = >=1.0.0")
        self.make("b", extra="[dependencies]\na = >=1.0.0")
        e, _ = self.errors(self.tmp / "a")
        self.assertTrue(any("dependency cycle" in x for x in e), e)
        self.assertTrue(any("a requires b" in x and "b requires a" in x and "a -> b -> a" in x for x in e), e)

    def test_provides_manifest_validation(self):
        self.assertEqual(self.errors(self.make(fields={"provides": "alias-a, alias-b"})), ([], []))
        e, _ = self.errors(self.make(fields={"provides": ""}))
        self.assertTrue(any("provides" in x and "empty" in x for x in e), e)
        e, _ = self.errors(self.make(fields={"provides": "ok, bad/alias"}))
        self.assertTrue(any("provides" in x and "bad alias 'bad/alias'" in x for x in e), e)
        e, _ = self.errors(self.make(fields={"provides": "dup, dup"}))
        self.assertTrue(any("provides" in x and "duplicate alias 'dup'" in x for x in e), e)
        e, _ = self.errors(self.make(fields={"provides": "testmod, ok"}))
        self.assertTrue(any("provides" in x and "duplicates mod id" in x for x in e), e)
        e, _ = self.errors(self.make(fields={"provides": ", ".join(f"a{i}" for i in range(17))}))
        self.assertTrue(any("too many [mod] provides aliases" in x for x in e), e)

    def test_provides_required_optional_alias_resolution(self):
        self.make("core-impl", fields={"version": "2.1.0", "provides": "core, core-api"}, lua="rm.log('info', 'x')\n")
        self.assertEqual(self.errors(self.make(extra="[dependencies]\ncore = >=2.0.0")), ([], []))
        self.assertEqual(self.errors(self.make(extra="[dependencies]\ncore-api = >=2.0.0, <3.0.0")), ([], []))
        self.assertEqual(self.errors(self.make(extra="[optional_dependencies]\ncore = >=2.0.0")), ([], []))
        e, _ = self.errors(self.make(extra="[dependencies]\ncore = >=3.0.0"))
        self.assertTrue(any("required dependency alias 'core' needs >=3.0.0" in x and "core-impl 2.1.0" in x for x in e), e)
        e, _ = self.errors(self.make(extra="[optional_dependencies]\ncore = >=3.0.0"))
        self.assertTrue(any("optional dependency alias 'core' needs >=3.0.0" in x and "core-impl 2.1.0" in x for x in e), e)
        e, _ = self.errors(self.make(extra="[optional_dependencies]\nnope = >=1.0.0"))
        self.assertEqual(e, [])

    def test_provides_multi_provider_and_conflicts(self):
        self.make("impl-a", fields={"version": "1.5.0", "provides": "core"}, lua="rm.log('info', 'x')\n")
        self.make("impl-b", fields={"version": "2.1.0", "provides": "core"}, lua="rm.log('info', 'x')\n")
        # required: any matching provider satisfies; mismatch lists all providers.
        self.assertEqual(self.errors(self.make(extra="[dependencies]\ncore = >=2.0.0")), ([], []))
        e, _ = self.errors(self.make(extra="[dependencies]\ncore = >=3.0.0"))
        self.assertTrue(any("providers: impl-a 1.5.0, impl-b 2.1.0" in x for x in e), e)
        # hard conflict: any matching provider is an error; non-matching ranges are clear.
        e, _ = self.errors(self.make(extra="[conflicts]\ncore = >=2.0.0"))
        self.assertTrue(any("conflicts with alias 'core'" in x and "provider impl-b 2.1.0" in x for x in e), e)
        e, _ = self.errors(self.make(extra="[conflicts]\ncore = >=1.0.0"))
        self.assertTrue(any("provider impl-a 1.5.0, impl-b 2.1.0" in x for x in e), e)
        self.assertEqual(self.errors(self.make(extra="[conflicts]\ncore = >=3.0.0")), ([], []))

    def test_exact_id_wins_over_alias_and_self_aliases(self):
        self.make("core", fields={"version": "1.0.0"}, lua="rm.log('info', 'x')\n")
        self.make("impl-b", fields={"version": "2.1.0", "provides": "core"}, lua="rm.log('info', 'x')\n")
        # Exact sibling id wins over alias providers even when only the alias provider matches the range.
        e, _ = self.errors(self.make(extra="[dependencies]\ncore = >=2.0.0"))
        self.assertTrue(any("required dependency 'core' needs >=2.0.0, sibling is 1.0.0" in x for x in e), e)
        # A self-provided alias is a self-reference (error in hard tiers, warning in advisory tiers).
        e, _ = self.errors(self.make(mod="selfdep", fields={"provides": "alias-dep"}, extra="[dependencies]\nalias-dep = *"))
        self.assertTrue(any("itself (alias)" in x for x in e), e)
        e, _ = self.errors(self.make(mod="selfopt", fields={"provides": "alias-opt"}, extra="[optional_dependencies]\nalias-opt = *"))
        self.assertTrue(any("itself (alias)" in x for x in e), e)
        e, _ = self.errors(self.make(mod="selfcon", fields={"provides": "alias-con"}, extra="[conflicts]\nalias-con = *"))
        self.assertTrue(any("itself (alias)" in x for x in e), e)
        e, w = self.errors(self.make(mod="selfrec", fields={"provides": "alias-rec"}, extra="[recommends]\nalias-rec = *"))
        self.assertEqual(e, [])
        self.assertTrue(any("itself (alias; advisory only)" in x for x in w), w)
        e, w = self.errors(self.make(mod="selfrec-exact", extra="[recommends]\nselfrec-exact = *"))
        self.assertEqual(e, [])
        self.assertTrue(any("[recommends] 'selfrec-exact' refers to this mod itself" in x for x in w), w)
        e, w = self.errors(self.make(mod="selfsug-exact", extra="[suggests]\nselfsug-exact = *"))
        self.assertEqual(e, [])
        self.assertTrue(any("[suggests] 'selfsug-exact' refers to this mod itself" in x for x in w), w)
        e, w = self.errors(self.make(mod="selfsoft-exact", extra="[soft_conflicts]\nselfsoft-exact = *"))
        self.assertEqual(e, [])
        self.assertTrue(any("[soft_conflicts] 'selfsoft-exact' refers to this mod itself" in x for x in w), w)

    def test_advisory_tiers_are_warnings(self):
        self.make("lib", fields={"version": "2.1.0"}, lua="rm.log('info', 'x')\n")
        # recommends: missing / mismatch -> warning; matching sibling -> clean.
        e, w = self.errors(self.make(extra="[recommends]\nghost = >=1.0.0"))
        self.assertEqual(e, [])
        self.assertTrue(any("[recommends] 'ghost'" in x and "not in a sibling" in x and "advisory only" in x for x in w), w)
        e, w = self.errors(self.make(extra="[recommends]\nlib = >=3.0.0"))
        self.assertEqual(e, [])
        self.assertTrue(any("[recommends] 'lib' needs >=3.0.0" in x and "sibling is 2.1.0" in x for x in w), w)
        self.assertEqual(self.errors(self.make(extra="[recommends]\nlib = >=2.0.0")), ([], []))
        # suggests: missing / mismatch -> hint warning; matching -> clean.
        e, w = self.errors(self.make(extra="[suggests]\nhint-mod = *"))
        self.assertEqual(e, [])
        self.assertTrue(any("[suggests] 'hint-mod'" in x and "hint; advisory only" in x for x in w), w)
        e, w = self.errors(self.make(extra="[suggests]\nlib = >=3.0.0"))
        self.assertEqual(e, [])
        self.assertTrue(any("[suggests] 'lib' needs >=3.0.0" in x for x in w), w)
        self.assertEqual(self.errors(self.make(extra="[suggests]\nlib = >=2.0.0")), ([], []))
        # soft conflicts: matching sibling -> warning; non-matching / absent -> clean.
        e, w = self.errors(self.make(extra="[soft_conflicts]\nlib = >=2.0.0"))
        self.assertEqual(e, [])
        self.assertTrue(any("[soft_conflicts] conflicts with sibling 'lib' version 2.1.0" in x and "advisory only" in x for x in w), w)
        self.assertEqual(self.errors(self.make(extra="[soft_conflicts]\nlib = >=3.0.0")), ([], []))
        self.assertEqual(self.errors(self.make(extra="[soft_conflicts]\nghost = *")), ([], []))
        # Multi-provider advisory resolution: any matching provider satisfies recommends/suggests; any match is soft.
        self.make("impl-a", fields={"version": "1.5.0", "provides": "core"}, lua="rm.log('info', 'x')\n")
        self.make("impl-b", fields={"version": "2.1.0", "provides": "core"}, lua="rm.log('info', 'x')\n")
        self.assertEqual(self.errors(self.make(extra="[recommends]\ncore = >=2.0.0\n[suggests]\nimpl-b = *")), ([], []))
        e, w = self.errors(self.make(extra="[recommends]\ncore = >=3.0.0"))
        self.assertEqual(e, [])
        self.assertTrue(any("providers: impl-a 1.5.0, impl-b 2.1.0" in x for x in w), w)
        e, w = self.errors(self.make(extra="[soft_conflicts]\ncore = >=1.0.0"))
        self.assertEqual(e, [])
        self.assertTrue(any("conflicts with alias 'core'" in x and "provider impl-a 1.5.0, impl-b 2.1.0" in x for x in w), w)

    def test_duplicate_target_across_sections(self):
        self.make("lib", fields={"version": "2.1.0"}, lua="rm.log('info', 'x')\n")
        cases = [
            ("[dependencies]\nlib = >=1.0.0\n[recommends]\nlib = >=1.0.0\n", "[dependencies] and [recommends]"),
            ("[optional_dependencies]\nlib = *\n[suggests]\nlib = *\n", "[optional_dependencies] and [suggests]"),
            ("[conflicts]\nlib = >=9.0.0\n[soft_conflicts]\nlib = >=9.0.0\n", "[conflicts] and [soft_conflicts]"),
        ]
        for extra, where in cases:
            e, _ = self.errors(self.make(extra=extra))
            self.assertTrue(any("duplicate dependency entry 'lib'" in x and where in x for x in e), f"{where}: {e}")
        # Duplicate entries inside the same section are rejected by the parser too (the loader fails the manifest).
        e, _ = self.errors(self.make(extra="[dependencies]\nlib = >=1.0.0\nlib = >=2.0.0\n"))
        self.assertTrue(any("duplicate dependency entry 'lib'" in x and "[dependencies]" in x for x in e), e)
        # The same name is allowed as a plain dependency when no advisory entry repeats it; alias names are per-name.
        e, w = self.errors(self.make(extra="[dependencies]\nlib = >=2.0.0\n[soft_conflicts]\nother = *\n"))
        self.assertEqual((e, w), ([], []))

    def test_optional_after_before_and_alias_cycles(self):
        # Optional dependency cycle.
        self.make("oa", extra="[optional_dependencies]\nob = *\n")
        self.make("ob", extra="[optional_dependencies]\noa = *\n")
        e, _ = self.errors(self.tmp / "oa")
        self.assertTrue(any("dependency cycle" in x and "oa optional ob" in x and "ob optional oa" in x for x in e), e)
        # [load_order] after cycle through provides aliases.
        self.make("aa", fields={"provides": "x-alias"}, extra="[load_order]\nafter = y-alias\n")
        self.make("ab", fields={"provides": "y-alias"}, extra="[load_order]\nafter = x-alias\n")
        e, _ = self.errors(self.tmp / "aa")
        self.assertTrue(any("dependency cycle" in x and "aa after alias 'y-alias' -> ab" in x
                            and "ab after alias 'x-alias' -> aa" in x for x in e), e)
        # Required dependency cycle through provides aliases.
        self.make("ra", fields={"provides": "r-alias"}, extra="[dependencies]\nr-other = *\n")
        self.make("rb", fields={"provides": "r-other"}, extra="[dependencies]\nr-alias = *\n")
        e, _ = self.errors(self.tmp / "ra")
        self.assertTrue(any("dependency cycle" in x and "ra requires alias 'r-other' -> rb" in x
                            and "rb requires alias 'r-alias' -> ra" in x for x in e), e)
        # [load_order] before cycle.
        self.make("ba", extra="[load_order]\nbefore = bb\n")
        self.make("bb", extra="[load_order]\nbefore = ba\n")
        e, _ = self.errors(self.tmp / "ba")
        self.assertTrue(any("dependency cycle" in x and "before" in x and "ba" in x and "bb" in x for x in e), e)
        # A mod blocked by a cycle (after a cycle participant) is reported with the cycle and its blocking edge.
        self.make("ca", extra="[dependencies]\ncb = *\n")
        self.make("cb", extra="[dependencies]\nca = *\n")
        self.make("ctail", extra="[load_order]\nafter = ca\n")
        e, _ = self.errors(self.tmp / "ctail")
        self.assertTrue(any("dependency cycle" in x and "ctail after ca" in x and "ca requires cb" in x for x in e), e)
        # Alias ordering without a cycle is clean (exact id and unknown targets are accepted by [load_order]).
        self.make("impl", fields={"provides": "core"}, lua="rm.log('info', 'x')\n")
        self.assertEqual(self.errors(self.make(extra="[load_order]\nafter = core\nbefore = ghost-alias")), ([], []))
        e, _ = self.errors(self.make(extra="[load_order]\nafter = bad/name"))
        self.assertTrue(any("[load_order] after has bad mod id" in x for x in e), e)

    def test_dependency_and_order_limits(self):
        self.make("lib", fields={"version": "2.1.0"}, lua="rm.log('info', 'x')\n")
        deps = "\n".join(f"d{i} = *" for i in range(33))
        e, _ = self.errors(self.make(extra="[recommends]\n" + deps))
        self.assertTrue(any("too many dependency entries (33; max 32)" in x for x in e), e)
        order = ", ".join(f"m{i}" for i in range(17))
        e, _ = self.errors(self.make(extra="[load_order]\nafter = " + order))
        self.assertTrue(any("too many [load_order] after entries (17; max 16)" in x for x in e), e)

    def test_multi_provider_transitive_dep_does_not_create_false_cycle(self):
        # App requires alias `core`; both providers match, but one provider loads after App while the other is
        # independent. The loader can satisfy App from the independent provider first, so this is not a cycle.
        self.make("prov-b", fields={"version": "2.1.0", "provides": "core"},
                  extra="[load_order]\nafter = app\n")
        self.make("prov-c", fields={"version": "2.0.0", "provides": "core"})
        d = self.make("app", extra="[dependencies]\ncore = >=2.0.0\n")
        self.assertEqual(self.errors(d), ([], []))
        self.assertEqual(self.errors(self.tmp / "prov-b"), ([], []))

    def test_wasm_mod(self):
        d = self.make(fields={"kind": "wasm", "lua": None, "wasm": "mod.wasm"}, lua=None)
        e, _ = self.errors(d)
        self.assertTrue(any("missing wasm module" in x for x in e), e)
        (d / "mod.wasm").write_bytes(b"not wasm")
        e, _ = self.errors(d)
        self.assertTrue(any("bad magic" in x for x in e), e)
        (d / "mod.wasm").write_bytes(b"\0asm\x01\0\0\0")
        e, w = self.errors(d)
        self.assertEqual(e, [])
        self.assertEqual(w, [])
        d2 = self.make(mod="wasm2", fields={"kind": "wasm", "lua": None}, lua=None)
        e, _ = self.errors(d2)
        self.assertTrue(any("wasm = " in x for x in e), e)

    def test_wasm_aot_mod(self):
        d = self.make(fields={"kind": "wasm", "lua": None, "wasm": "mod.wasm", "aot_x86_64": "mod.aot"}, lua=None)
        (d / "mod.wasm").write_bytes(b"\0asm\x01\0\0\0")
        e, _ = self.errors(d)
        self.assertTrue(any("missing aot_x86_64" in x for x in e), e)
        (d / "mod.aot").write_bytes(b"nope")
        e, _ = self.errors(d)
        self.assertTrue(any("mod.aot" in x and "bad magic" in x for x in e), e)
        (d / "mod.aot").write_bytes(b"\0aot\x04\0\0\0")
        e, w = self.errors(d)
        self.assertEqual(e, [])
        self.assertEqual(w, [])

    def test_native_platforms(self):
        d = self.make(fields={"kind": "native", "lua": None, "native_windows_x86_64": "mod.dll",
                              "native_android_aarch64": "mod.so"}, lua=None)
        (d / "mod.dll").touch()
        self.assertTrue(any("missing native library 'mod.so'" in x for x in self.errors(d)[0]))
        (d / "mod.so").touch()
        self.assertEqual(self.errors(d)[0], [])
        with (d / "mod.ini").open("a") as f:
            f.write("\nnative_linux_x86_64 = ../other.so\n")
        self.assertTrue(any("plain file name" in x for x in self.errors(d)[0]))

    def test_native_mod(self):
        d = self.make(fields={"kind": "native", "lua": None, "native": "libtest.so"}, lua=None)
        e, _ = self.errors(d)
        self.assertTrue(any("missing native library" in x for x in e), e)
        (d / "libtest.so").write_bytes(b"\x7fELF")
        e, w = self.errors(d)
        self.assertEqual(e, [])
        self.assertEqual(w, [])
        d2 = self.make(mod="native2", fields={"kind": "native", "lua": None}, lua=None)
        e, _ = self.errors(d2)
        self.assertTrue(any("native = " in x for x in e), e)

    def test_utf8_chinese_mod_ids(self):
        self.make(mod="中文基础库", fields={"id": "中文基础库", "name": "中文基础库"})
        d = self.make(
            mod="显血插件",
            fields={"id": "显血插件", "name": "显血插件", "provides": "血量显示"},
            extra="[dependencies]\n中文基础库 = >=1.0.0\n[load_order]\nafter = 中文基础库\n",
        )
        e, w = self.errors(d)
        self.assertEqual(e, [])
        self.assertEqual(w, [])
        # > 48 UTF-8 bytes (17 CJK chars = 51 bytes) must be rejected
        too_long = "中" * 17
        d_long = self.make(mod=too_long, fields={"id": too_long, "name": "Long"})
        e, _ = self.errors(d_long)
        self.assertTrue(any("up to 48 UTF-8 bytes" in x for x in e), e)
        # Path traversal in id still rejected
        d_bad = self.make(mod="bad-dot", fields={"id": "a..b", "name": "Bad"})
        e, _ = self.errors(d_bad)
        self.assertTrue(any("up to 48 UTF-8 bytes" in x for x in e), e)

    def test_manifest_environment_u30_stage1(self):
        for val in ("client", "both"):
            d = self.make(mod=f"env-{val}", fields={"id": f"env-{val}", "environment": val})
            e, w = self.errors(d)
            self.assertEqual(e, [])
            self.assertEqual(w, [])
        d_srv = self.make(mod="env-srv", fields={"id": "env-srv", "environment": "server"})
        e, w = self.errors(d_srv)
        self.assertEqual(e, [])
        self.assertTrue(any("environment = server" in x for x in w), w)
        d_bad = self.make(mod="env-bad", fields={"id": "env-bad", "environment": "headless"})
        e, _ = self.errors(d_bad)
        self.assertTrue(any("environment has bad value" in x for x in e), e)


if __name__ == "__main__":
    unittest.main()
