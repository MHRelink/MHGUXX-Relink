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


if __name__ == "__main__":
    unittest.main()
