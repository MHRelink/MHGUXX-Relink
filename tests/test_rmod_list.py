#!/usr/bin/env python3
"""Tests for sdk/runtime-mod/rmod_list.py (mod manifest list + dependency status/load order)."""
import json
import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
TOOL = ROOT / "sdk" / "runtime-mod" / "rmod_list.py"
EXAMPLES = ROOT / "sdk" / "runtime-mod" / "examples"

BASE = "[mod]\nid = {id}\nname = {name}\nversion = {ver}\nkind = lua\napi = 1\ngame = 1.4.0\nlua = main.lua\n"


def run(*args):
    return subprocess.run([sys.executable, str(TOOL), *map(str, args)], capture_output=True, text=True)


class RmodListTest(unittest.TestCase):
    def setUp(self):
        self.td = Path(tempfile.mkdtemp(prefix="rmod-list-"))
        self.root = self.td / "runtime_mods"
        self.root.mkdir()

    def tearDown(self):
        shutil.rmtree(self.td, ignore_errors=True)

    def mod(self, mid, ver="1.0.0", extra="", name=None):
        d = self.root / mid
        d.mkdir()
        (d / "mod.ini").write_text(BASE.format(id=mid, name=name or mid.title(), ver=ver) + extra, encoding="utf-8")
        (d / "main.lua").write_text("rm.log('info', 'loaded')\n", encoding="utf-8")
        return d

    def enabled(self, *lines):
        (self.root / "enabled.txt").write_text("\n".join(lines) + "\n", encoding="utf-8")

    def test_examples_dep_order(self):
        r = run("--json", EXAMPLES)
        self.assertEqual(r.returncode, 0, r.stderr)
        data = json.loads(r.stdout)
        self.assertEqual(data["format"], 1)
        ids = [m["id"] for m in data["mods"]]
        self.assertIn("dep-lib", ids)
        self.assertIn("dep-user", ids)
        order = data["order"]
        self.assertLess(order.index("dep-lib"), order.index("dep-user"))
        du = next(m for m in data["mods"] if m["id"] == "dep-user")
        self.assertEqual(du["requires"], [{"id": "dep-lib", "range": ">=2.0.0, <3.0.0", "status": "ok", "found": "2.1.0"}])

    def test_manifest_metadata_and_optional(self):
        self.mod("lib", "2.1.0", "author = Alice\ndescription = Shared library\nhomepage = https://example.invalid/lib\nlicense = MIT\n", name="Lib")
        self.mod("app", "1.2.3", "author = Bob\ndescription = Uses lib\n[dependencies]\nlib = >=2.0.0, <3.0.0\n[optional_dependencies]\nextra = >=1.0.0\n[load_order]\nafter = lib\n", name="App")
        self.enabled("app", "lib")
        r = run("--json", self.root)
        self.assertEqual(r.returncode, 0, r.stderr)
        data = json.loads(r.stdout)
        lib = next(m for m in data["mods"] if m["id"] == "lib")
        self.assertEqual((lib["author"], lib["description"], lib["homepage"], lib["license"]),
                         ("Alice", "Shared library", "https://example.invalid/lib", "MIT"))
        app = next(m for m in data["mods"] if m["id"] == "app")
        self.assertEqual(app["optional"], [{"id": "extra", "range": ">=1.0.0", "status": "absent"}])
        self.assertEqual(app["load_order"]["after"], ["lib"])
        self.assertTrue(app["enabled"] and lib["enabled"])
        self.assertEqual(data["order"], ["lib", "app"])
        self.assertEqual(data["problems"], [])
        human = run(self.root)
        self.assertEqual(human.returncode, 0)
        self.assertIn("requires lib >=2.0.0, <3.0.0: ok (2.1.0)", human.stdout)
        self.assertIn("Load order: lib -> app", human.stdout)
        self.assertIn("Problems: none", human.stdout)
        self.assertIn("Alice", human.stdout)

    def test_problems_and_check_exit(self):
        self.mod("lib", "2.1.0")
        self.mod("lib-off", "2.1.0")
        self.mod("old", extra="[dependencies]\nlib = >=3.0.0\n")
        self.mod("missing", extra="[dependencies]\nnope = >=1.0.0\n")
        self.mod("conflict-clear", extra="[conflicts]\nghost = >=1.0.0\n")
        self.mod("conflict-active", extra="[conflicts]\nlib = >=2.0.0\n")
        self.mod("off-dep", extra="[dependencies]\nlib-off = >=2.0.0\n")
        self.mod("opt-bad", extra="[optional_dependencies]\nlib = >=9.0.0\n")
        self.enabled("old", "missing", "conflict-clear", "conflict-active", "off-dep", "opt-bad", "lib", "# off: lib-off")
        r = run("--json", self.root)
        self.assertEqual(r.returncode, 0, r.stderr)
        data = json.loads(r.stdout)
        by = {m["id"]: m for m in data["mods"]}
        self.assertEqual(by["old"]["requires"][0]["status"], "version-mismatch")
        self.assertEqual(by["missing"]["requires"][0]["status"], "missing")
        self.assertEqual(by["conflict-clear"]["conflicts"][0]["status"], "clear")
        self.assertEqual(by["conflict-active"]["conflicts"][0]["status"], "conflict")
        self.assertEqual(by["off-dep"]["requires"][0]["status"], "disabled")
        self.assertEqual(by["opt-bad"]["optional"][0]["status"], "version-mismatch")
        self.assertFalse(by["lib-off"]["enabled"])
        self.assertTrue(by["lib"]["enabled"])
        self.assertIn("old: required dependency 'lib' needs >=3.0.0, found 2.1.0", data["problems"])
        self.assertIn("missing: required dependency 'nope' >=1.0.0 is not installed", data["problems"])
        self.assertIn("off-dep: required dependency 'lib-off' >=2.0.0 is disabled", data["problems"])
        self.assertIn("opt-bad: optional dependency 'lib' needs >=9.0.0, found 2.1.0", data["problems"])
        self.assertIn("conflict-active: conflicts with lib 2.1.0 (range >=2.0.0)", data["problems"])
        self.assertEqual(run("--check", self.root).returncode, 1)
        self.assertEqual(run(self.root).returncode, 0)

    def test_conflict_active(self):
        self.mod("lib", "2.1.0")
        self.mod("bad", extra="[conflicts]\nlib = >=2.0.0\n")
        self.enabled("lib", "bad")
        data = json.loads(run("--json", self.root).stdout)
        by = {m["id"]: m for m in data["mods"]}
        self.assertEqual(by["bad"]["conflicts"][0]["status"], "conflict")
        self.assertTrue(any("bad: conflicts with lib 2.1.0" in p for p in data["problems"]))
        self.assertEqual(run("--check", self.root).returncode, 1)

    def test_cycle(self):
        self.mod("a", extra="[dependencies]\nb = >=1.0.0\n")
        self.mod("b", extra="[dependencies]\na = >=1.0.0\n")
        self.enabled("a", "b")
        data = json.loads(run("--json", self.root).stdout)
        # rmod_check treats a required-dependency cycle as a manifest error, so neither mod is loadable;
        # the cycle is still reported (with both ids) in problems.
        self.assertEqual(data["order"], [])
        self.assertTrue(any("dependency cycle" in p and "a" in p and "b" in p for p in data["problems"]), data["problems"])
        self.assertEqual(run("--check", self.root).returncode, 1)

    def test_off_marker_and_inline_comment(self):
        self.mod("a")
        self.mod("b")
        self.mod("c")
        self.enabled("a  # keep", "# off: b")  # c is unlisted: drop-in auto-enabled
        data = json.loads(run("--json", self.root).stdout)
        by = {m["id"]: m for m in data["mods"]}
        self.assertTrue(by["a"]["enabled"])
        self.assertFalse(by["b"]["enabled"])
        self.assertTrue(by["c"]["enabled"])
        self.assertEqual(data["order"], ["a", "c"])

    def test_stale_enabled_entries_ignored(self):
        self.mod("a")
        self.enabled("deleted-mod", "# off: also-deleted", "a")
        r = run("--json", self.root)
        self.assertEqual(r.returncode, 0, r.stderr)
        data = json.loads(r.stdout)
        self.assertEqual(data["problems"], [])
        self.assertEqual(data["order"], ["a"])

    def test_no_enabled_file_treats_all_as_loadable(self):
        self.mod("lib", "2.1.0")
        self.mod("app", extra="[dependencies]\nlib = >=2.0.0\n")
        data = json.loads(run("--json", self.root).stdout)
        by = {m["id"]: m for m in data["mods"]}
        self.assertIsNone(by["lib"]["enabled"])
        self.assertEqual(data["order"], ["lib", "app"])
        self.assertEqual(data["problems"], [])

    def test_provides_alias_resolution(self):
        self.mod("lib", "2.1.0", "provides = core, core-api\n", name="Core Provider")
        self.mod("app", "1.0.0", "[dependencies]\ncore = >=2.0.0\n[optional_dependencies]\ncore-api = >=2.0.0\n"
                                 "[load_order]\nafter = core\n")
        self.enabled("app", "lib")
        r = run("--json", self.root)
        self.assertEqual(r.returncode, 0, r.stderr)
        data = json.loads(r.stdout)
        by = {m["id"]: m for m in data["mods"]}
        self.assertEqual(by["lib"]["provides"], ["core", "core-api"])
        self.assertEqual(by["app"]["requires"], [{
            "id": "core", "range": ">=2.0.0", "status": "ok", "found": "lib 2.1.0",
            "alias": True, "providers": ["lib 2.1.0"],
        }])
        self.assertEqual(by["app"]["optional"], [{
            "id": "core-api", "range": ">=2.0.0", "status": "ok", "found": "lib 2.1.0",
            "alias": True, "providers": ["lib 2.1.0"],
        }])
        self.assertEqual(data["order"], ["lib", "app"])
        self.assertEqual(data["problems"], [])
        self.assertEqual(data["warnings"], [])
        human = run(self.root)
        self.assertEqual(human.returncode, 0)
        self.assertIn("provides: core, core-api", human.stdout)
        self.assertIn("requires core (alias) >=2.0.0: ok (lib 2.1.0)", human.stdout)
        self.assertIn("optional core-api (alias) >=2.0.0: ok (lib 2.1.0)", human.stdout)
        self.assertIn("Load order: lib -> app", human.stdout)

    def test_exact_id_wins_over_alias_provider(self):
        # An exact installed id shadows alias providers (loader rule); the alias provider must not satisfy the dep.
        self.mod("core", "1.0.0")
        self.mod("core-impl", "2.1.0", "provides = core\n")
        self.mod("app", "1.0.0", "[dependencies]\ncore = >=2.0.0\n")
        r = run("--json", self.root)
        self.assertEqual(r.returncode, 0, r.stderr)
        data = json.loads(r.stdout)
        by = {m["id"]: m for m in data["mods"]}
        self.assertEqual(by["app"]["requires"], [{"id": "core", "range": ">=2.0.0",
                                                   "status": "version-mismatch", "found": "1.0.0"}])
        self.assertIn("app: required dependency 'core' needs >=2.0.0, found 1.0.0", data["problems"])
        self.assertEqual(run("--check", self.root).returncode, 1)

    def test_alias_multi_provider_dependencies(self):
        self.mod("impl-a", "1.5.0", "provides = core\n")
        self.mod("impl-b", "2.1.0", "provides = core\n")
        self.mod("app-req", "1.0.0", "[dependencies]\ncore = >=2.0.0\n")
        self.mod("app-opt", "1.0.0", "[optional_dependencies]\ncore = >=2.0.0\n")
        self.mod("app-conflict", "1.0.0", "[conflicts]\ncore = >=2.0.0\n")
        self.mod("app-conflict-clear", "1.0.0", "[conflicts]\ncore = >=3.0.0\n")
        self.enabled("impl-a", "impl-b", "app-req", "app-opt", "app-conflict", "app-conflict-clear")
        data = json.loads(run("--json", self.root).stdout)
        by = {m["id"]: m for m in data["mods"]}
        req = by["app-req"]["requires"][0]
        self.assertEqual((req["status"], req["alias"], req["found"], req["providers"]),
                         ("ok", True, "impl-b 2.1.0", ["impl-a 1.5.0", "impl-b 2.1.0"]))
        self.assertEqual(by["app-opt"]["optional"][0]["status"], "ok")
        self.assertEqual(by["app-conflict"]["conflicts"][0]["status"], "conflict")
        self.assertEqual(by["app-conflict-clear"]["conflicts"][0]["status"], "clear")
        self.assertIn("app-conflict: conflicts with alias 'core' (provider impl-b 2.1.0, range >=2.0.0)", data["problems"])
        # Requirements wait on matching alias providers; the matching provider orders before the dependents.
        self.assertLess(data["order"].index("impl-b"), data["order"].index("app-req"))
        self.assertLess(data["order"].index("impl-b"), data["order"].index("app-opt"))
        self.assertNotIn("app-conflict", data["order"])
        self.assertEqual(run("--check", self.root).returncode, 1)

    def test_alias_ordering_after_before(self):
        self.mod("impl-a", "2.0.0", "provides = core\n")
        self.mod("impl-b", "1.0.0", "provides = core\n")
        self.mod("app", "1.0.0", "[load_order]\nafter = core\n")
        self.mod("ahead", "1.0.0", "[load_order]\nbefore = core\n")
        self.enabled("impl-a", "impl-b", "app", "ahead")
        data = json.loads(run("--json", self.root).stdout)
        # after/before apply to every resolved alias target (all providers wait for `ahead`; app waits for both).
        self.assertEqual(data["order"], ["ahead", "impl-a", "impl-b", "app"])
        self.assertEqual(data["problems"], [])

    def test_advisory_tiers_warnings_and_check_exit(self):
        self.mod("lib", "2.1.0", "provides = softcore, hintcore\n")
        self.mod("lib-off", "2.0.0")
        self.mod("other", "1.0.0")
        self.mod("app", "1.0.0",
                 "author = App\n"
                 "[recommends]\nlib = >=3.0.0\nghost = *\n"
                 "[suggests]\nhint = *\n"
                 "[soft_conflicts]\nother = >=1.0.0\nsoftcore = >=2.0.0\n")
        self.mod("app2", "1.0.0",
                 "[recommends]\nlib-off = *\n"
                 "[suggests]\nother = >=3.0.0\n")
        # Alias recommendations/suggestions that are satisfied by a loadable provider produce no warning.
        self.mod("app3", "1.0.0",
                 "[recommends]\nsoftcore = >=2.0.0\n"
                 "[suggests]\nhintcore = *\n")
        self.enabled("app", "app2", "app3", "lib", "other", "# off: lib-off")
        r = run("--json", self.root)
        self.assertEqual(r.returncode, 0, r.stderr)
        data = json.loads(r.stdout)
        self.assertEqual(data["problems"], [])
        self.assertEqual(run("--check", self.root).returncode, 0)
        self.assertEqual(run(self.root).returncode, 0)
        by = {m["id"]: m for m in data["mods"]}
        self.assertEqual(by["app"]["recommends"], [
            {"id": "lib", "range": ">=3.0.0", "status": "version-mismatch", "found": "2.1.0"},
            {"id": "ghost", "range": "*", "status": "missing"},
        ])
        self.assertEqual(by["app"]["suggests"], [{"id": "hint", "range": "*", "status": "missing"}])
        self.assertEqual(by["app"]["soft_conflicts"][0], {"id": "other", "range": ">=1.0.0",
                                                           "status": "soft-conflict", "found": "1.0.0"})
        self.assertEqual(by["app"]["soft_conflicts"][1], {
            "id": "softcore", "range": ">=2.0.0", "status": "soft-conflict", "found": "lib 2.1.0",
            "alias": True, "providers": ["lib 2.1.0"],
        })
        self.assertEqual(by["app2"]["recommends"], [{"id": "lib-off", "range": "*", "status": "disabled", "found": "2.0.0"}])
        self.assertEqual(by["app2"]["suggests"], [{"id": "other", "range": ">=3.0.0",
                                                    "status": "version-mismatch", "found": "1.0.0"}])
        for expected in (
            "app: recommends 'lib' needs >=3.0.0, found 2.1.0 (advisory only; load continues)",
            "app: recommends 'ghost' * is not installed (advisory only; load continues)",
            "app: suggests 'hint' * is not installed (hint; advisory only; load continues)",
            "app: soft conflict with other 1.0.0 (range >=1.0.0; advisory only; load continues)",
            "app: soft conflict with alias 'softcore' (provider lib 2.1.0, range >=2.0.0; advisory only; load continues)",
            "app2: recommends 'lib-off' * is disabled (advisory only; load continues)",
            "app2: suggests 'other' needs >=3.0.0, found 1.0.0 (hint; advisory only; load continues)",
        ):
            self.assertIn(expected, data["warnings"])
        self.assertFalse(any(w.startswith("app3:") for w in data["warnings"]), data["warnings"])
        self.assertEqual(by["app3"]["recommends"], [{
            "id": "softcore", "range": ">=2.0.0", "status": "ok", "found": "lib 2.1.0",
            "alias": True, "providers": ["lib 2.1.0"],
        }])
        self.assertEqual(by["app3"]["suggests"], [{
            "id": "hintcore", "range": "*", "status": "ok", "found": "lib 2.1.0",
            "alias": True, "providers": ["lib 2.1.0"],
        }])
        # Static checker warnings remain attached to each entry too (additive field).
        self.assertTrue(by["app"]["warnings"])
        human = run(self.root)
        self.assertEqual(human.returncode, 0)
        self.assertIn("Problems: none", human.stdout)
        self.assertIn("Warnings:", human.stdout)
        self.assertIn("app: suggests 'hint' * is not installed", human.stdout)
        self.assertIn("recommends ghost *: missing", human.stdout)
        self.assertIn("soft-conflicts other >=1.0.0: soft-conflict", human.stdout)

    def test_alias_optional_and_before_after_cycles(self):
        self.mod("lib", "2.0.0")
        self.mod("ok-mod", "1.0.0", "[dependencies]\nlib = *\n")
        # Optional cycle.
        self.mod("oa", "1.0.0", "[optional_dependencies]\nob = *\n")
        self.mod("ob", "1.0.0", "[optional_dependencies]\noa = *\n")
        # [load_order] after cycle through provides aliases.
        self.mod("aa", "1.0.0", "provides = x-alias\n[load_order]\nafter = y-alias\n")
        self.mod("ab", "1.0.0", "provides = y-alias\n[load_order]\nafter = x-alias\n")
        # [load_order] before cycle.
        self.mod("ba", "1.0.0", "[load_order]\nbefore = bb\n")
        self.mod("bb", "1.0.0", "[load_order]\nbefore = ba\n")
        self.enabled("lib", "ok-mod", "oa", "ob", "aa", "ab", "ba", "bb")
        r = run("--json", self.root)
        self.assertEqual(r.returncode, 0, r.stderr)
        data = json.loads(r.stdout)
        problems = "\n".join(data["problems"])
        self.assertIn("dependency cycle", problems)
        self.assertIn("oa optional ob", problems)
        self.assertIn("aa after alias 'y-alias' -> ab", problems)
        self.assertIn("before", problems)
        self.assertIn("ba", problems)
        self.assertIn("bb", problems)
        self.assertEqual(data["order"], ["lib", "ok-mod"])
        self.assertEqual(run("--check", self.root).returncode, 1)

    def test_enabled_aware_alias_cycle_in_load_order(self):
        # A disabled exact-id mod does not shadow an enabled alias provider (loader rule). `a` after the disabled
        # exact `x` therefore resolves to provider `prov-b`, closing a cycle a -> prov-b -> b -> a that the
        # sibling-static rmod_check cannot see (it does not read enabled.txt); rmod_list catches it in load order.
        self.mod("x", "1.0.0")
        self.mod("prov-b", "1.0.0", "provides = x\n[load_order]\nafter = b\n")
        self.mod("a", "1.0.0", "[load_order]\nafter = x\n")
        self.mod("b", "1.0.0", "[load_order]\nafter = a\n")
        self.enabled("a", "b", "prov-b", "# off: x")
        data = json.loads(run("--json", self.root).stdout)
        self.assertEqual(data["order"], ["a", "b", "prov-b"])
        self.assertTrue(any("dependency/load-order cycle among: a, b, prov-b" in p and "a after alias 'x' -> prov-b" in p
                            and "b after a" in p and "prov-b after b" in p for p in data["problems"]), data["problems"])
        self.assertEqual(run("--check", self.root).returncode, 1)

    def test_multi_provider_dependency_ordering_is_any_of(self):
        # Required alias with two matching providers: only one matching provider has to load first, so a second
        # provider that requires/loads after the dependent does not create a false cycle (loader wait semantics).
        self.mod("prov-b", "2.1.0", "provides = core\n[load_order]\nafter = app\n")
        self.mod("prov-c", "2.0.0", "provides = core\n")
        self.mod("app", "1.0.0", "[dependencies]\ncore = >=2.0.0\n")
        self.enabled("app", "prov-b", "prov-c")
        r = run("--json", self.root)
        self.assertEqual(r.returncode, 0, r.stderr)
        data = json.loads(r.stdout)
        self.assertEqual(data["problems"], [])
        self.assertEqual(data["warnings"], [])
        self.assertLess(data["order"].index("prov-c"), data["order"].index("app"))
        self.assertLess(data["order"].index("app"), data["order"].index("prov-b"))
        self.assertEqual(run("--check", self.root).returncode, 0)

    def test_single_mod_roots_and_metadata_errors(self):
        # A single mod folder works; overly long metadata is reported by rmod_check and surfaces as a problem.
        d = self.mod("big", extra="author = " + "A" * 80 + "\n")
        r = run("--json", d)
        self.assertEqual(r.returncode, 0, r.stderr)
        data = json.loads(r.stdout)
        self.assertTrue(data["mods"][0]["issues"])
        self.assertTrue(any("author" in p for p in data["problems"]), data["problems"])
        self.assertEqual(run("--check", d).returncode, 1)

    def test_missing_root_usage(self):
        self.assertEqual(run(self.td / "nope").returncode, 2)


    def test_v18_metadata_and_utf8_folder_id(self):
        # V18 native_abi + capabilities metadata exposed in JSON and human output.
        d_v18 = self.root / "v18-mod"
        d_v18.mkdir()
        (d_v18 / "mod.ini").write_text(
            "[mod]\nid = v18-mod\nname = V18 Mod\nversion = 1.0.0\nkind = lua\napi = 1\ngame = 1.4.0\nlua = main.lua\n"
            "environment = both\n"
            "native_abi_min = 18\nnative_abi_max = 18\n"
            "requires_capabilities = 0x0001@1, 0x0002@1\n"
            "optional_capabilities = 0x0004@1\n",
            encoding="utf-8",
        )
        (d_v18 / "main.lua").write_text("rm.log('info', 'v18')\n", encoding="utf-8")
        # Chinese folder name with separate ASCII logical id, disabled via logical id in enabled.txt.
        d_cn = self.root / "中文文件夹"
        d_cn.mkdir()
        (d_cn / "mod.ini").write_text(
            BASE.format(id="cn-logical", name="中文模组", ver="1.0.0"),
            encoding="utf-8",
        )
        (d_cn / "main.lua").write_text("rm.log('info', 'cn')\n", encoding="utf-8")
        self.enabled("v18-mod", "# off: cn-logical")

        r = run("--json", self.root)
        self.assertEqual(r.returncode, 0, r.stderr)
        data = json.loads(r.stdout)
        by = {m["id"]: m for m in data["mods"]}
        self.assertEqual(by["v18-mod"]["environment"], "both")
        self.assertEqual(by["cn-logical"]["environment"], "client")
        self.assertEqual(by["v18-mod"]["native_abi"], {"min": "18", "max": "18"})
        self.assertEqual(by["v18-mod"]["capabilities"], {"required": ["0x0001@1", "0x0002@1"], "optional": ["0x0004@1"]})
        self.assertFalse(by["cn-logical"]["enabled"])
        self.assertEqual(data["order"], ["v18-mod"])

        human = run(self.root)
        self.assertEqual(human.returncode, 0, human.stderr)
        self.assertIn("environment: both", human.stdout)
        self.assertIn("native_abi: 18..18", human.stdout)
        self.assertIn("requires_capabilities: 0x0001@1, 0x0002@1", human.stdout)
        self.assertIn("optional_capabilities: 0x0004@1", human.stdout)


if __name__ == "__main__":
    unittest.main()
