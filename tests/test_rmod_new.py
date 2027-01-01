#!/usr/bin/env python3
"""Tests for sdk/runtime-mod/rmod_new.py (P3 scaffolding)."""
import os
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
NEW = ROOT / "sdk" / "runtime-mod" / "rmod_new.py"
CHECK = ROOT / "sdk" / "runtime-mod" / "rmod_check.py"


def run(*args, env=None):
    return subprocess.run([sys.executable, str(NEW), *map(str, args)], capture_output=True, text=True, env=env)


def check(path):
    return subprocess.run([sys.executable, str(CHECK), str(path)], capture_output=True, text=True)


class NewModTests(unittest.TestCase):
    def setUp(self):
        self.td = Path(tempfile.mkdtemp(prefix="rmod-new-"))

    def tearDown(self):
        import shutil
        shutil.rmtree(self.td, ignore_errors=True)

    def test_lua_scaffold_checks(self):
        r = run("hello-mod", "--kind", "lua", "--dest", self.td)
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        d = self.td / "hello-mod"
        self.assertTrue((d / "mod.ini").is_file() and (d / "main.lua").is_file())
        c = check(d)
        self.assertEqual(c.returncode, 0, c.stdout + c.stderr)

    def test_native_scaffold_builds_and_checks(self):
        r = run("native-mod", "--kind", "native", "--dest", self.td, "--name", "Native Mod")
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        d = self.td / "native-mod"
        env = dict(os.environ, RUNTIME_DIR=str(ROOT / "runtime"))
        b = subprocess.run(["sh", str(d / "build.sh")], capture_output=True, text=True, env=env)
        self.assertEqual(b.returncode, 0, b.stdout + b.stderr)
        self.assertTrue((d / "native-mod.so").is_file())
        c = check(d)
        self.assertEqual(c.returncode, 0, c.stdout + c.stderr)

    def test_wasm_scaffold_builds_and_checks(self):
        r = run("wasm-mod", "--kind", "wasm", "--dest", self.td)
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        d = self.td / "wasm-mod"
        env = dict(os.environ, RMOD_SDK=str(ROOT / "sdk" / "runtime-mod" / "wasm"))
        b = subprocess.run(["sh", str(d / "build.sh")], capture_output=True, text=True, env=env)
        self.assertEqual(b.returncode, 0, b.stdout + b.stderr)
        self.assertTrue((d / "wasm-mod.wasm").is_file())
        c = check(d)
        self.assertEqual(c.returncode, 0, c.stdout + c.stderr)

    def test_native_v18_scaffold_builds_and_checks(self):
        r = run("native-v18-mod", "--kind", "native", "--v18", "--dest", self.td, "--name", "Native V18 Mod")
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        d = self.td / "native-v18-mod"
        ini = (d / "mod.ini").read_text(encoding="utf-8")
        self.assertIn("native_abi_min = 18", ini)
        self.assertIn("native_abi_max = 18", ini)
        self.assertIn("requires_capabilities = 0x0001@1, 0x0002@1", ini)
        env = dict(os.environ, RUNTIME_DIR=str(ROOT / "runtime"))
        b = subprocess.run(["sh", str(d / "build.sh")], capture_output=True, text=True, env=env)
        self.assertEqual(b.returncode, 0, b.stdout + b.stderr)
        self.assertTrue((d / "native-v18-mod.so").is_file())
        c = check(d)
        self.assertEqual(c.returncode, 0, c.stdout + c.stderr)

    def test_utf8_chinese_id_scaffold_checks(self):
        r = run("中文模组", "--kind", "lua", "--dest", self.td)
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        d = self.td / "中文模组"
        self.assertTrue((d / "mod.ini").is_file() and (d / "main.lua").is_file())
        c = check(d)
        self.assertEqual(c.returncode, 0, c.stdout + c.stderr)

    def test_reject_bad_id_and_existing(self):
        self.assertNotEqual(run("Bad ID", "--kind", "lua", "--dest", self.td).returncode, 0)
        self.assertNotEqual(run("lua-v18", "--kind", "lua", "--v18", "--dest", self.td).returncode, 0)
        self.assertEqual(run("good", "--kind", "lua", "--dest", self.td).returncode, 0)
        self.assertNotEqual(run("good", "--kind", "lua", "--dest", self.td).returncode, 0)


if __name__ == "__main__":
    unittest.main()
