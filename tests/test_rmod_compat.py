"""Tests for sdk/runtime-mod/rmod_compat.py (compatibility.json schema 1/2 validator + viewer)."""
import copy
import importlib.util
import json
import os
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
SCRIPT = ROOT / "sdk" / "runtime-mod" / "rmod_compat.py"
spec = importlib.util.spec_from_file_location("rmod_compat", SCRIPT)
rc = importlib.util.module_from_spec(spec)
spec.loader.exec_module(rc)

H32 = "sha256:" + "ab" * 16
H32B = "sha256:" + "cd" * 16
H32C = "sha256:" + "ef" * 16


def make_report():
    """A full schema-2 report shaped like runtime_mod_report.inc output."""
    caps = [
        {"id": 1, "supported": 1, "version": 1, "flags": 0},
        {"id": 2, "supported": 1, "version": 1, "flags": 0},
        {"id": 3, "supported": 0, "version": 0, "flags": 0},
        {"id": 4, "supported": 1, "version": 1, "flags": 0},
        {"id": 5, "supported": 0, "version": 0, "flags": 0},
        {"id": 6, "supported": 1, "version": 1, "flags": 0},
    ]
    modules = [
        {"id": "alpha", "version": "1.0.0", "kind": "native", "state": "loaded", "batch": "registered",
         "order": 1, "hooks_disabled": False, "native_abi": 18,
         "accepted_batches": 1, "batch_rc": 0, "notes_incomplete": False,
         "content": [{"type": "item", "id": 3510}, {"type": "motion_bank", "id": 4002, "path": "player/mot/test"}],
         "declared_abi": {"min": 17, "max": 18}, "actual_abi": 18,
         "capabilities": {"required": [{"id": 1, "min": 1}], "optional": [{"id": 4, "min": 1}], "missing": []},
         "registration": {"batch": "registered", "accepted": 1, "rejected": 0, "rc": 0},
         "identity": {"claims": 1}},
        {"id": "beta", "version": "0.2.0", "kind": "lua", "state": "loaded", "batch": "none",
         "order": 2, "hooks_disabled": False,
         "declared_abi": None, "actual_abi": None,
         "capabilities": {"required": [], "optional": [{"id": 5, "min": 1}], "missing": [{"id": 5, "min": 1}]},
         "registration": {"batch": "none", "accepted": 0, "rejected": 0, "rc": 0},
         "identity": {"claims": 0}},
        {"id": "delta", "version": "0.1.0", "kind": "lua", "state": "loaded", "batch": "rejected",
         "order": 3, "hooks_disabled": True,
         "accepted_batches": 1, "batch_rc": 0, "notes_incomplete": True, "content": [{"type": "style", "id": 2}],
         "declared_abi": None, "actual_abi": None,
         "capabilities": {"required": [], "optional": [], "missing": []},
         "registration": {"batch": "rejected", "accepted": 1, "rejected": 1, "rc": 0},
         "reason": "content_rejected", "identity": {"claims": 0}},
        {"id": "gamma", "version": "1.2.3", "kind": "native", "state": "failed", "batch": "none",
         "declared_abi": {"min": 18, "max": 18}, "actual_abi": None,
         "capabilities": {"required": [{"id": 5, "min": 1}], "optional": [], "missing": [{"id": 5, "min": 1}]},
         "registration": {"batch": "none", "accepted": 0, "rejected": 0, "rc": 0},
         "reason": "missing_capabilities", "identity": {"claims": 0}},
    ]
    return {
        "format": "mhguxx-rm-compat", "schema": 2, "launcher": "1.1-preview", "platform": "linux",
        "game": "1.4.0", "api": 1, "native_abi": 18, "hook_stats": True,
        "host": {"api": 1, "native_abi": 18, "abi_min": 13, "abi_max": 18, "platform": "linux", "game": "1.4.0",
                 "effects": False, "capabilities": caps},
        "modules": modules,
        "registrations": [
            {"owner": "alpha", "kind": "hook", "handle": 1, "seq": 10, "region": "main", "offset": "0x1234",
             "phase": "before", "priority": 5, "size": 4,
             "stats": {"calls": 12, "next": 10, "skip": 1, "no_next": 1, "errors": 0, "missed": 0}},
            {"owner": "alpha", "kind": "patch", "handle": 2, "seq": 11, "region": "other", "offset": None,
             "phase": "exclusive", "priority": 0, "size": 8},
        ],
        "claims": [{"owner": "alpha", "type": "item", "id": 3510}],
        "conflicts": [],
        "hook_order": [
            {"seq": 10, "owner": "alpha", "target": {"region": "main", "offset": "0x1234"},
             "kind": "hook", "priority": 5, "phase": "before", "size": 4},
            {"seq": 11, "owner": "alpha", "target": None, "kind": "patch", "priority": 0, "phase": "exclusive",
             "size": 8},
        ],
        "identity": {
            "mapping_version": 2, "digest": H32, "implemented": True,
            "entries": [
                {"owner": "alpha", "kind": "item", "id": 3510, "key": "alpha/item/scale", "status": "active",
                 "aliases": ["alpha:scale"], "legacy_ids": [3180], "content_hash": H32B},
                {"owner": "beta", "kind": "style_id", "id": 4002, "key": "beta/style_id/mine", "status": "disabled",
                 "aliases": [], "legacy_ids": [], "content_hash": H32C},
                {"owner": "alpha", "kind": "map", "id": 28673, "key": None, "status": "unkeyed"},
            ],
            "conflicts": [], "unresolved": [],
        },
        "resources": {"effects_owners": [], "guest_blocks": 0, "ldn_sockets": [], "claims": 1, "instances": 1,
                      "stage_hooks": 0, "content_batches": 0},
        "formats": {"content": 1, "wid": 2},
        "handshake": None,
    }


def make_handshake(enabled=True):
    return {
        "enabled": enabled, "protocol": 1, "instance": "0x0123456789abcdef",
        "peers": [] if not enabled else [
            {"ip": "10.0.0.2", "instance": "0xfedcba9876543210", "mapping_version": 2,
             "mapping_digest": "ab" * 16, "abi_actual": 18, "abi_min": 13, "abi_max": 18,
             "formats": {"content": 1, "wid": 2, "save": 3, "icon": 8}, "lag_comp": "on", "age_ms": 1200},
            {"ip": "10.0.0.10", "instance": "0x1111222233334444", "mapping_version": 0,
             "mapping_digest": "00" * 16, "abi_actual": 17, "abi_min": 13, "abi_max": 17,
             "formats": {"content": 1, "wid": 2, "save": 3, "icon": 8}, "lag_comp": "unknown", "age_ms": 0},
        ],
        "stats": {"hello_tx": 3, "hello_rx": 2, "drops": 0, "malformed": 0} if enabled else
                 {"hello_tx": 0, "hello_rx": 0, "drops": 5, "malformed": 0},
        "last_gate": {"quest": 12345, "mode": "depart", "verdict": "OK", "peers": 1, "timed_out": False,
                      "summary": "ok"},
    }


def make_schema1():
    return {
        "format": "mhguxx-rm-compat", "schema": 1, "launcher": "1.0-preview", "platform": "linux",
        "game": "1.4.0", "api": 1, "native_abi": 17, "hook_stats": False,
        "modules": [{"id": "old", "version": "0.1", "kind": "lua", "state": "loaded", "batch": "none",
                     "order": 1, "hooks_disabled": False}],
        "registrations": [], "claims": [], "conflicts": [],
    }


class RmodCompatTest(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory(prefix="rmod-compat-")

    def tearDown(self):
        self.tmp.cleanup()

    def write(self, doc, name="compatibility.json"):
        p = Path(self.tmp.name) / name
        if isinstance(doc, str):
            p.write_text(doc, encoding="utf-8")
        else:
            p.write_text(json.dumps(doc, indent=1), encoding="utf-8")
        return p

    def cli(self, *args):
        env = dict(os.environ)
        env["PYTHONIOENCODING"] = "utf-8"
        return subprocess.run([sys.executable, str(SCRIPT), *args], capture_output=True, text=True, encoding="utf-8",
                              env=env)

    def errors(self, doc):
        return rc.validate(doc).errors

    def warns(self, doc):
        return rc.validate(doc).warnings

    def mutate(self, fn):
        d = copy.deepcopy(make_report())
        fn(d)
        return d

    # --- valid reports ------------------------------------------------------------------------------------------

    def test_valid_schema2(self):
        doc = make_report()
        f = rc.validate(doc)
        self.assertEqual(f.errors, [])
        self.assertEqual(f.warnings, [])
        s = rc.summarize(doc)
        self.assertEqual(s["modules"]["loaded"], 3)
        self.assertEqual(s["modules"]["failed"], 1)
        self.assertEqual(s["registrations"], {"total": 2, "by_kind": {"hook": 1, "patch": 1}})
        self.assertEqual(s["claims"], {"total": 1, "by_type": {"item": 1}})
        self.assertEqual(s["identity"]["entries"], 3)
        self.assertEqual(s["identity"]["statuses"], {"active": 1, "disabled": 1, "unkeyed": 1})
        self.assertIsNone(s["handshake"])

    def test_valid_schema2_handshake(self):
        doc = make_report()
        doc["handshake"] = make_handshake()
        f = rc.validate(doc)
        self.assertEqual(f.errors, [])
        self.assertEqual(f.warnings, [])
        s = rc.summarize(doc)
        self.assertEqual(s["handshake"]["enabled"], True)
        self.assertEqual(len(s["handshake"]["peers"]), 2)
        self.assertEqual(s["handshake"]["last_gate"]["verdict"], "OK")

    def test_valid_handshake_disabled(self):
        doc = make_report()
        doc["handshake"] = make_handshake(enabled=False)
        f = rc.validate(doc)
        self.assertEqual(f.errors, [])
        self.assertEqual(f.warnings, [])

    def test_schema1_accepted(self):
        doc = make_schema1()
        f = rc.validate(doc)
        self.assertEqual(f.errors, [])
        self.assertEqual(f.warnings, [])
        self.assertEqual(rc.summarize(doc)["schema"], 1)

    # --- top level ----------------------------------------------------------------------------------------------

    def test_bad_format_and_schema(self):
        d = make_report()
        d["format"] = "other"
        self.assertTrue(any("format:" in e for e in self.errors(d)))
        d = make_report()
        d["schema"] = 3
        self.assertTrue(any("unsupported schema" in e for e in self.errors(d)))
        d = make_report()
        del d["schema"]
        self.assertTrue(any("schema:" in e for e in self.errors(d)))

    def test_missing_top_key(self):
        d = make_report()
        del d["host"]
        self.assertTrue(any(e.startswith("host:") for e in self.errors(d)))
        d = make_report()
        del d["identity"]
        self.assertTrue(any(e.startswith("identity:") for e in self.errors(d)))

    def test_unknown_top_key_warning(self):
        d = make_report()
        d["future_section"] = {}
        f = rc.validate(d)
        self.assertEqual(f.errors, [])
        self.assertTrue(any("future_section" in w for w in f.warnings))

    def test_top_level_order_warning(self):
        d = make_report()
        reordered = {"handshake": d["handshake"]}
        reordered.update((k, v) for k, v in d.items() if k != "handshake")
        f = rc.validate(reordered)
        self.assertEqual(f.errors, [])
        self.assertTrue(any("deterministic order" in w for w in f.warnings))

    def test_bad_platform_warning(self):
        d = make_report()
        d["platform"] = "beos"
        d["host"]["platform"] = "beos"
        f = rc.validate(d)
        self.assertEqual(f.errors, [])
        self.assertTrue(any("unexpected platform" in w for w in f.warnings))

    # --- host ---------------------------------------------------------------------------------------------------

    def test_host_mismatch(self):
        d = self.mutate(lambda x: x["host"].__setitem__("api", 2))
        self.assertTrue(any("host.api" in e for e in self.errors(d)))
        d = self.mutate(lambda x: x["host"].__setitem__("effects", True))
        self.assertTrue(any("host.effects" in e for e in self.errors(d)))
        d = self.mutate(lambda x: x["host"]["capabilities"].pop())
        self.assertTrue(any("expected 6 rows" in e for e in self.errors(d)))
        d = self.mutate(lambda x: x["host"]["capabilities"][0].__setitem__("id", 9))
        self.assertTrue(any("expected 0x0001" in e for e in self.errors(d)))
        d = self.mutate(lambda x: x["host"]["capabilities"][2].__setitem__("version", 1))
        self.assertTrue(any("must be 0 when supported is 0" in e for e in self.errors(d)))

    # --- modules ------------------------------------------------------------------------------------------------

    def test_module_actual_abi(self):
        d = self.mutate(lambda x: x["modules"][1].__setitem__("actual_abi", 18))
        self.assertTrue(any("actual_abi" in e for e in self.errors(d)))
        d = self.mutate(lambda x: x["modules"][0].__setitem__("actual_abi", None))
        self.assertTrue(any("actual_abi" in e for e in self.errors(d)))
        d = self.mutate(lambda x: x["modules"][0].__setitem__("actual_abi", 17))
        self.assertTrue(any("actual_abi" in e for e in self.errors(d)))

    def test_module_registration_batch(self):
        d = self.mutate(lambda x: x["modules"][0]["registration"].__setitem__("batch", "rejected"))
        self.assertTrue(any("registration.batch" in e for e in self.errors(d)))
        d = self.mutate(lambda x: x["modules"][3]["registration"].__setitem__("rejected", 1))
        self.assertTrue(any("registration.rejected" in e for e in self.errors(d)))

    def test_module_reason(self):
        d = self.mutate(lambda x: x["modules"][3].__setitem__("reason", "weird"))
        self.assertTrue(any("unknown reason code" in e for e in self.errors(d)))
        d = self.mutate(lambda x: x["modules"][2].__setitem__("reason", "load_failed"))
        self.assertTrue(any("requires state 'failed'" in e for e in self.errors(d)))
        d = self.mutate(lambda x: x["modules"][2].pop("reason"))
        self.assertEqual(self.errors(d), [])

    def test_module_missing_satisfied_by_host(self):
        d = self.mutate(lambda x: x["modules"][1]["capabilities"].__setitem__("missing", [{"id": 4, "min": 1}]))
        self.assertTrue(any("listed missing but the host reports it supported" in e for e in self.errors(d)))

    def test_module_loaded_with_missing_required_warning(self):
        def fn(x):
            x["modules"][0]["capabilities"]["required"].append({"id": 5, "min": 1})
            x["modules"][0]["capabilities"]["missing"] = [{"id": 5, "min": 1}]
        d = self.mutate(fn)
        f = rc.validate(d)
        self.assertEqual(f.errors, [])
        self.assertTrue(any("missing required capability" in w for w in f.warnings))

    def test_module_bad_content_note(self):
        d = self.mutate(lambda x: x["modules"][0]["content"].append({"type": "bogus", "id": 1}))
        self.assertTrue(any("content note type" in e for e in self.errors(d)))

    # --- registrations / claims / conflicts --------------------------------------------------------------------

    def test_registration_location(self):
        d = self.mutate(lambda x: x["registrations"][0].__setitem__("offset", None))
        self.assertTrue(any("registrations[0].offset" in e for e in self.errors(d)))
        d = self.mutate(lambda x: x["registrations"][1].__setitem__("offset", "0x10"))
        self.assertTrue(any("must be null when region is 'other'" in e for e in self.errors(d)))

    def test_conflict_shapes(self):
        d = self.mutate(lambda x: x["conflicts"].append(
            {"kind": "identity", "earlier": "a", "owner": "b", "type": "item", "id": 1, "class": "wrong",
             "key": "b/item/x", "owners": ["a", "b"]}))
        self.assertTrue(any("conflicts[0].class" in e for e in self.errors(d)))
        d = self.mutate(lambda x: x["conflicts"].append(
            {"kind": "content_claim", "earlier": "a", "owner": "b", "type": "item", "id": 1, "reserved": True}))
        self.assertTrue(any("reserved content_claim rows need a non-empty key" in e for e in self.errors(d)))
        d = self.mutate(lambda x: x["conflicts"].append(
            {"kind": "identity", "earlier": "a", "owner": "b", "type": "item", "id": 1, "class": "identity",
             "key": "b/item/x", "owners": ["a", "b"]}))
        self.assertEqual(self.errors(d), [])
        d = self.mutate(lambda x: x["conflicts"].append(
            {"kind": "hook_write", "earlier": "a", "owner": "b", "region": "main", "offset": "0x10",
             "slot": "s0", "occurrences": 2}))
        self.assertEqual(self.errors(d), [])

    def test_registration_scope_stats_last_and_conflict_locations(self):
        d = self.mutate(lambda x: x["registrations"][0].__setitem__("scope", "style:59271:r0"))
        f = rc.validate(d)
        self.assertEqual((f.errors, f.warnings), ([], []))
        d = self.mutate(lambda x: x["registrations"][0].__setitem__("scope", "weird"))
        f = rc.validate(d)
        self.assertEqual(f.errors, [])
        self.assertTrue(any("unrecognized scope" in w for w in f.warnings))
        d = self.mutate(lambda x: x["registrations"][0]["stats"].__setitem__(
            "last", {"owner": "alpha", "handle": 1}))
        self.assertEqual(self.errors(d), [])
        d = self.mutate(lambda x: x["registrations"][0]["stats"].__setitem__("last", {"owner": "alpha"}))
        self.assertTrue(any("stats.last.handle" in e for e in self.errors(d)))
        d = self.mutate(lambda x: x["conflicts"].append(
            {"kind": "hook_write", "slot": "s0", "occurrences": 1}))
        self.assertTrue(any("conflicts[0].region" in e for e in self.errors(d)))
        d = self.mutate(lambda x: x["conflicts"].append(
            {"kind": "short_circuit", "handle": 3, "region": "main", "offset": "0x20"}))
        self.assertEqual(self.errors(d), [])
        d = self.mutate(lambda x: x["conflicts"].append(
            {"kind": "short_circuit", "handle": 3}))
        self.assertTrue(any("conflicts[0].region" in e for e in self.errors(d)))

    # --- hook_order ---------------------------------------------------------------------------------------------

    def test_hook_order_matches_registrations(self):
        d = self.mutate(lambda x: x["hook_order"][0].__setitem__("owner", "beta"))
        f = rc.validate(d)
        self.assertEqual(f.errors, [])
        self.assertTrue(any("do not match registrations" in w for w in f.warnings))
        # both lists are derived from the same active set: the real shape stays clean
        self.assertEqual(self.warns(make_report()), [])

    def test_hook_order_sorted_and_fields(self):
        d = self.mutate(lambda x: x["hook_order"].reverse())
        f = rc.validate(d)
        self.assertEqual(f.errors, [])
        self.assertTrue(any("sorted by ascending seq" in w for w in f.warnings))
        d = self.mutate(lambda x: x["hook_order"][0]["target"].__setitem__("offset", "12"))
        self.assertTrue(any("target.offset" in e for e in self.errors(d)))

    # --- identity -----------------------------------------------------------------------------------------------

    def test_identity_unavailable_must_be_empty(self):
        def fn(x):
            x["identity"]["implemented"] = False
        d = self.mutate(fn)
        self.assertTrue(any("implemented is false" in e for e in self.errors(d)))
        self.assertTrue(any("identity.digest" in e for e in self.errors(d)))
        self.assertTrue(any("identity.mapping_version" in e for e in self.errors(d)))

    def test_identity_entry_checks(self):
        d = self.mutate(lambda x: x["identity"]["entries"][0].__setitem__("content_hash", "sha256:xyz"))
        self.assertTrue(any("content_hash" in e for e in self.errors(d)))
        d = self.mutate(lambda x: x["identity"]["entries"][0].__setitem__("legacy_ids", [3510]))
        self.assertTrue(any("must not contain the entry's own id" in e for e in self.errors(d)))
        d = self.mutate(lambda x: x["identity"]["entries"][2].__setitem__("key", "alpha/map/x"))
        self.assertTrue(any("must be null for unkeyed entries" in e for e in self.errors(d)))
        d = self.mutate(lambda x: x["identity"]["entries"][0].__setitem__("aliases", []))
        self.assertEqual(self.errors(d), [])
        d = self.mutate(lambda x: x["identity"].__setitem__("unresolved", [{
            "source": "alpha/quest/9001", "scope": "content_meta.online", "severity": "required",
            "category": "map", "key": "beta/map/missing", "id": 0, "reason": "missing",
        }]))
        f = rc.validate(d)
        self.assertEqual(f.errors, [])
        self.assertTrue(any("unresolved" in w for w in f.warnings))
        d_bad = self.mutate(lambda x: x["identity"].__setitem__("unresolved", [{"source": "", "reason": "bogus"}]))
        errs = self.errors(d_bad)
        self.assertTrue(any("unresolved[0].source" in e for e in errs))
        self.assertTrue(any("unresolved[0].reason" in e for e in errs))

    # --- resources / formats ------------------------------------------------------------------------------------

    def test_resources_and_formats(self):
        d = self.mutate(lambda x: x["resources"].__setitem__("claims", 0))
        f = rc.validate(d)
        self.assertEqual(f.errors, [])
        self.assertTrue(any("resources.claims" in w for w in f.warnings))
        d = self.mutate(lambda x: x["formats"].__setitem__("wid", 3))
        f = rc.validate(d)
        self.assertEqual(f.errors, [])
        self.assertTrue(any("formats.wid" in w for w in f.warnings))
        d = self.mutate(lambda x: x["resources"].__setitem__("effects_owners", [{"owner": None, "count": 2}]))
        self.assertEqual(self.errors(d), [])

    # --- handshake ----------------------------------------------------------------------------------------------

    def test_handshake_peer_and_stats(self):
        d = make_report()
        d["handshake"] = make_handshake()
        d["handshake"]["instance"] = "0x123"
        self.assertTrue(any("handshake.instance" in e for e in self.errors(d)))
        d = make_report()
        d["handshake"] = make_handshake(enabled=False)
        d["handshake"]["peers"] = [make_handshake()["peers"][0]]
        self.assertTrue(any("must be empty when enabled is false" in e for e in self.errors(d)))
        d = make_report()
        d["handshake"] = make_handshake()
        d["handshake"]["stats"]["malformed"] = 5
        self.assertTrue(any("must not exceed stats.drops" in e for e in self.errors(d)))

    def test_handshake_protocol_warning(self):
        d = make_report()
        d["handshake"] = make_handshake()
        d["handshake"]["protocol"] = 2
        f = rc.validate(d)
        self.assertEqual(f.errors, [])
        self.assertTrue(any("unexpected protocol" in w for w in f.warnings))

    def test_handshake_peer_age_and_sort_warnings(self):
        d = make_report()
        d["handshake"] = make_handshake()
        d["handshake"]["peers"][0]["age_ms"] = 6000
        f = rc.validate(d)
        self.assertEqual(f.errors, [])
        self.assertTrue(any("fresh-HELLO TTL" in w for w in f.warnings))
        d = make_report()
        d["handshake"] = make_handshake()
        d["handshake"]["peers"].reverse()
        f = rc.validate(d)
        self.assertEqual(f.errors, [])
        self.assertTrue(any("sorted by numeric IPv4" in w for w in f.warnings))

    def test_handshake_last_gate(self):
        d = make_report()
        d["handshake"] = make_handshake()
        d["handshake"]["last_gate"]["verdict"] = "MAYBE"
        self.assertTrue(any("last_gate.verdict" in e for e in self.errors(d)))
        d = make_report()
        d["handshake"] = make_handshake()
        d["handshake"]["last_gate"]["mode"] = "depart"
        self.assertEqual(self.errors(d), [])
        d = make_report()
        d["handshake"] = make_handshake()
        d["handshake"]["last_gate"]["mode"] = "join"
        self.assertEqual(self.errors(d), [])

    # --- CLI ----------------------------------------------------------------------------------------------------

    def test_cli_text_and_json(self):
        p = self.write(make_report())
        r = self.cli(str(p))
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        self.assertIn("schema 2", r.stdout)
        self.assertIn("[loaded] alpha", r.stdout)
        self.assertIn("registrations: 2 (hook=1, patch=1)", r.stdout)
        self.assertIn("claims: 1 (item=1)", r.stdout)
        self.assertIn("handshake: null", r.stdout)
        r2 = self.cli(str(p))
        self.assertEqual(r.stdout, r2.stdout)
        r = self.cli("--json", str(p))
        self.assertEqual(r.returncode, 0, r.stderr)
        doc = json.loads(r.stdout)
        self.assertTrue(doc["valid"])
        self.assertEqual(doc["errors"], [])
        self.assertEqual(doc["summary"]["modules"]["total"], 4)
        # quiet: valid report with no warnings prints nothing
        r = self.cli("--quiet", str(p))
        self.assertEqual(r.returncode, 0)
        self.assertEqual(r.stdout, "")

    def test_cli_handshake_render(self):
        d = make_report()
        d["handshake"] = make_handshake()
        p = self.write(d)
        r = self.cli(str(p))
        self.assertEqual(r.returncode, 0, r.stderr)
        self.assertIn("handshake: enabled=True", r.stdout)
        self.assertIn("peer 10.0.0.2", r.stdout)
        self.assertIn("verdict=OK", r.stdout)

    def test_cli_exit_codes(self):
        bad = self.mutate(lambda x: x["modules"][1].__setitem__("actual_abi", 18))
        p = self.write(bad)
        r = self.cli(str(p))
        self.assertEqual(r.returncode, 1)
        self.assertIn("Errors (", r.stdout)
        # warnings alone: 0, but --strict makes them fatal
        warn = make_report()
        warn["format_kind"] = 1
        p2 = self.write(warn, "warn.json")
        self.assertEqual(self.cli(str(p2)).returncode, 0)
        self.assertEqual(self.cli("--strict", str(p2)).returncode, 1)
        # unreadable file / bad JSON -> 2
        self.assertEqual(self.cli(str(Path(self.tmp.name) / "missing.json")).returncode, 2)
        p3 = self.write("{not json", "broken.json")
        self.assertEqual(self.cli(str(p3)).returncode, 2)

    def test_cli_stdin_and_non_utf8(self):
        text = json.dumps(make_report())
        r = subprocess.run([sys.executable, str(SCRIPT), "--json", "-"], input=text, capture_output=True,
                           text=True, encoding="utf-8")
        self.assertEqual(r.returncode, 0, r.stderr)
        doc = json.loads(r.stdout)
        self.assertEqual(doc["path"], "<stdin>")
        self.assertTrue(doc["valid"])
        self.assertEqual(doc["summary"]["modules"]["total"], 4)
        r2 = subprocess.run([sys.executable, str(SCRIPT), "-"], input=text, capture_output=True,
                            text=True, encoding="utf-8")
        self.assertEqual(r2.returncode, 0, r2.stderr)
        self.assertIn("schema 2", r2.stdout)
        bad = Path(self.tmp.name) / "not-utf8.json"
        bad.write_bytes(b"\xff\xfe{}")
        r3 = self.cli(str(bad))
        self.assertEqual(r3.returncode, 2)
        self.assertTrue(r3.stderr.startswith("rmod_compat: cannot read"))
        self.assertNotIn("Traceback", r3.stderr)


FIXTURES = Path(__file__).resolve().parent / "fixtures"


class HostGoldenFixtureTest(unittest.TestCase):
    """Real host output captured from `test-runtime-mod` (runtime_mod_report.inc) on Linux headless.

    Each fixture is a full F1 export after `make CC=clang test-runtime-mod`; the fixture only drops the
    `disabled` modules rows so it stays readable. Every other value (host, capabilities, registrations,
    hook_order, identity, resources, formats, handshake) is verbatim host output.
    """

    def _load(self, name):
        return json.loads((FIXTURES / name).read_text(encoding="utf-8"))

    def test_schema2_host_report(self):
        doc = self._load("rmod_compat_host_schema2.json")
        f = rc.validate(doc)
        self.assertEqual(f.errors, [])
        self.assertEqual(f.warnings, [])
        s = rc.summarize(doc)
        self.assertEqual(s["schema"], 2)
        self.assertEqual(s["platform"], "linux")
        self.assertEqual(s["native_abi"], 18)
        self.assertEqual(s["modules"]["total"], 3)
        self.assertEqual((s["modules"]["loaded"], s["modules"]["disabled"], s["modules"]["failed"]), (2, 0, 1))
        self.assertEqual(s["registrations"], {"total": 3, "by_kind": {"hook": 1, "insn": 1, "patch": 1}})
        self.assertEqual(s["claims"], {"total": 1, "by_type": {"custom": 1}})
        self.assertEqual(s["hook_order"], {"total": 3})
        self.assertEqual(s["identity"]["implemented"], True)
        self.assertEqual(s["identity"]["mapping_version"], 0)
        self.assertEqual(s["identity"]["entries"], 1)
        self.assertEqual(s["identity"]["statuses"], {"unkeyed": 1})
        self.assertIsNone(s["handshake"])
        self.assertEqual(doc["registrations"][0]["scope"], "style:59271:r0")
        loaded = [m for m in doc["modules"] if m["state"] == "loaded"]
        self.assertEqual([m["id"] for m in loaded], ["report-good", "report-insn"])
        failed = [m for m in doc["modules"] if m["state"] == "failed"]
        self.assertEqual((failed[0]["id"], failed[0]["reason"]), ("report-fail", "load_failed"))

    def test_handshake_host_report(self):
        doc = self._load("rmod_compat_host_handshake.json")
        f = rc.validate(doc)
        self.assertEqual(f.errors, [])
        self.assertEqual(f.warnings, [])
        s = rc.summarize(doc)
        self.assertEqual(s["modules"]["total"], 1)
        self.assertEqual(s["modules"]["loaded"], 1)
        self.assertEqual(s["claims"], {"total": 2, "by_type": {"map": 1, "quest": 1}})
        self.assertEqual(s["identity"]["mapping_version"], 2)
        self.assertEqual(s["identity"]["entries"], 2)
        self.assertEqual(s["identity"]["statuses"], {"active": 2})
        hs = s["handshake"]
        self.assertIsInstance(hs, dict)
        self.assertTrue(hs["enabled"])
        self.assertEqual(hs["protocol"], 1)
        self.assertEqual(hs["instance"], "0x1010101010101010")
        self.assertEqual(len(hs["peers"]), 1)
        peer = hs["peers"][0]
        self.assertEqual((peer["ip"], peer["abi_actual"], peer["lag_comp"]),
                         ("10.0.0.2", 18, "on"))
        self.assertEqual(peer["formats"], {"content": 1, "wid": 2, "save": 3, "icon": 8})
        self.assertEqual(hs["stats"], {"hello_tx": 1, "hello_rx": 1, "drops": 0, "malformed": 0})
        lg = hs["last_gate"]
        self.assertEqual((lg["quest"], lg["mode"], lg["verdict"], lg["peers"], lg["timed_out"]),
                         (11401, "depart", "BLOCK", 1, False))
        self.assertIn("verdict=BLOCK", lg["summary"])

    def test_host_fixtures_cli_strict(self):
        for name in ("rmod_compat_host_schema2.json", "rmod_compat_host_handshake.json"):
            path = FIXTURES / name
            r = subprocess.run([sys.executable, str(SCRIPT), "--strict", "--quiet", str(path)],
                               capture_output=True, text=True, encoding="utf-8")
            self.assertEqual(r.returncode, 0, name + r.stdout + r.stderr)
            self.assertEqual(r.stdout, "")
            r2 = subprocess.run([sys.executable, str(SCRIPT), "--strict", "--json", str(path)],
                                capture_output=True, text=True, encoding="utf-8")
            self.assertEqual(r2.returncode, 0, r2.stderr)
            out = json.loads(r2.stdout)
            self.assertTrue(out["valid"])
            self.assertEqual((out["errors"], out["warnings"]), ([], []))


if __name__ == "__main__":
    unittest.main()
