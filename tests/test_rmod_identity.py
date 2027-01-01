#!/usr/bin/env python3
"""Unit tests for sdk/runtime-mod/rmod_identity.py (W8 offline identity mapping CLI)."""
from __future__ import annotations

import importlib.util
import json
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
TOOL = ROOT / "sdk" / "runtime-mod" / "rmod_identity.py"

_spec = importlib.util.spec_from_file_location("rmod_identity", TOOL)
rid = importlib.util.module_from_spec(_spec)
_spec.loader.exec_module(rid)


def make_entry(
    owner: str = "ident-a",
    kind: str = "item",
    local: str = "scale",
    eid: int = 3510,
    legacy_ids: list[int] | None = None,
    aliases: list[str] | None = None,
    status: str = "active",
    content_hash: str = "sha256:0123456789abcdef0123456789abcdef",
) -> dict:
    return {
        "owner": owner,
        "kind": kind,
        "key": f"{owner}/{kind}/{local}",
        "id": eid,
        "legacy_ids": list(legacy_ids or []),
        "aliases": list(aliases or []),
        "status": status,
        "content_hash": content_hash,
    }


def run_cli(*args: str) -> subprocess.CompletedProcess[str]:
    return subprocess.run(
        [sys.executable, str(TOOL), *args],
        capture_output=True,
        text=True,
    )


class RmodIdentityTests(unittest.TestCase):
    def test_empty_digest_matches_c_spec(self) -> None:
        # Exact constant documented in docs/RUNTIME-MODS-ABI-V18-IDENTITY.md §2.2
        self.assertEqual(rid.compute_digest([]), "sha256:4f53cda18c2baa0c0354bb5f9a3ecbe5")

    def test_canonical_utf8_no_unicode_escaping(self) -> None:
        e = make_entry(owner="中文模组", kind="item", local="blade", eid=0x10001, aliases=["炎王龙之刃"])
        raw = rid.serialize_mapping(1, [e])
        # Must emit raw UTF-8 bytes verbatim (matching C rmbuf_json_string), not \uXXXX escapes.
        self.assertIn("中文模组".encode("utf-8"), raw)
        self.assertIn("炎王龙之刃".encode("utf-8"), raw)
        self.assertNotIn(b"\\u", raw)
        parsed = rid.parse_mapping_bytes(raw)
        self.assertEqual(parsed["mapping_version"], 1)
        self.assertEqual(parsed["entries"][0]["owner"], "中文模组")
        self.assertEqual(parsed["entries"][0]["id"], 0x10001)

    def test_strict_validation_rejects_corruption(self) -> None:
        valid = rid.serialize_mapping(2, [make_entry()])
        # Bad digest
        bad_digest = valid.replace(b'"digest":"sha256:', b'"digest":"sha256:0000')
        with self.assertRaises(rid.IdentityError):
            rid.parse_mapping_bytes(bad_digest)

        # Duplicate reserved ID across entries (primary vs legacy)
        e1 = make_entry(owner="mod-a", local="one", eid=3510, legacy_ids=[3180])
        e2 = make_entry(owner="mod-b", local="two", eid=3180)
        bad_raw = rid.serialize_mapping(3, [e1, e2])
        with self.assertRaises(rid.IdentityError) as ctx:
            rid.parse_mapping_bytes(bad_raw)
        self.assertIn("reserved by more than one mapping entry", str(ctx.exception))

        # Out-of-range guest kind id (weapon_piece > 0xffff)
        bad_range = rid.serialize_mapping(1, [make_entry(kind="weapon_piece", eid=0x10000)])
        with self.assertRaises(rid.IdentityError):
            rid.parse_mapping_bytes(bad_range)

        # Duplicate JSON key
        dup_json = b'{"schema":1,"schema":1,"mapping_version":0,"digest":"sha256:4f53cda18c2baa0c0354bb5f9a3ecbe5","entries":[]}'
        with self.assertRaises(rid.IdentityError):
            rid.parse_mapping_bytes(dup_json)

    def test_cli_validate_and_show(self) -> None:
        with tempfile.TemporaryDirectory() as td:
            p = Path(td) / "mapping.json"
            p.write_bytes(
                rid.serialize_mapping(
                    5,
                    [
                        make_entry(owner="mod-a", kind="item", local="a", eid=3000, status="active"),
                        make_entry(owner="mod-b", kind="icon_slot", local="ico", eid=300, status="orphan"),
                    ],
                )
            )
            r = run_cli("validate", str(p), "--json")
            self.assertEqual(r.returncode, 0, r.stderr)
            out = json.loads(r.stdout)
            self.assertTrue(out["valid"])
            self.assertEqual(out["mapping_version"], 5)
            self.assertEqual(out["entries"], 2)

            r2 = run_cli("show", str(p), "--status", "orphan", "--json")
            self.assertEqual(r2.returncode, 0, r2.stderr)
            s = json.loads(r2.stdout)
            self.assertEqual(s["total"], 2)
            self.assertEqual(len(s["entries"]), 1)
            self.assertEqual(s["entries"][0]["key"], "mod-b/icon_slot/ico")

    def test_migrate_id_and_collision_guard(self) -> None:
        with tempfile.TemporaryDirectory() as td:
            p = Path(td) / "mapping.json"
            p.write_bytes(
                rid.serialize_mapping(
                    3,
                    [
                        make_entry(owner="anjanath", kind="item", local="scale", eid=3180),
                        make_entry(owner="gu-levels", kind="item", local="gem", eid=3520),
                    ],
                )
            )
            # Colliding target ID must fail without touching the file.
            before = p.read_bytes()
            r_bad = run_cli("migrate-id", str(p), "--key", "anjanath/item/scale", "--to-id", "3520", "--in-place")
            self.assertNotEqual(r_bad.returncode, 0)
            self.assertEqual(p.read_bytes(), before)

            # Valid migration with --backup moves 3180 into legacy_ids and sets id=3510, version=4.
            r_ok = run_cli(
                "migrate-id",
                str(p),
                "--key",
                "anjanath/item/scale",
                "--to-id",
                "0xdb6",  # 3510
                "--in-place",
                "--backup",
            )
            self.assertEqual(r_ok.returncode, 0, r_ok.stderr)
            self.assertTrue((Path(td) / "mapping.json.bak").is_file())
            self.assertEqual((Path(td) / "mapping.json.bak").read_bytes(), before)

            doc = rid.load_mapping(p)
            self.assertEqual(doc["mapping_version"], 4)
            entry = next(e for e in doc["entries"] if e["key"] == "anjanath/item/scale")
            self.assertEqual(entry["id"], 3510)
            self.assertEqual(entry["legacy_ids"], [3180])

    def test_prune_orphans(self) -> None:
        with tempfile.TemporaryDirectory() as td:
            p = Path(td) / "mapping.json"
            p.write_bytes(
                rid.serialize_mapping(
                    7,
                    [
                        make_entry(owner="keep-me", local="a", eid=3000, status="active"),
                        make_entry(owner="old-mod", local="b", eid=3001, status="orphan"),
                        make_entry(owner="off-mod", local="c", eid=3002, status="disabled"),
                    ],
                )
            )
            r_dry = run_cli("prune-orphans", str(p), "--dry-run")
            self.assertEqual(r_dry.returncode, 0, r_dry.stderr)
            self.assertIn("old-mod/item/b", r_dry.stdout)
            self.assertEqual(len(rid.load_mapping(p)["entries"]), 3)

            r_do = run_cli("prune-orphans", str(p), "--in-place", "--backup")
            self.assertEqual(r_do.returncode, 0, r_do.stderr)
            doc = rid.load_mapping(p)
            self.assertEqual(doc["mapping_version"], 8)
            self.assertEqual([e["owner"] for e in doc["entries"]], ["keep-me", "off-mod"])

    def test_diff_and_cross_device_merge(self) -> None:
        with tempfile.TemporaryDirectory() as td:
            pa = Path(td) / "a.json"
            pb = Path(td) / "b.json"
            out = Path(td) / "merged.json"
            # Disjoint + shared entry with extra legacy/aliases => clean merge.
            pa.write_bytes(
                rid.serialize_mapping(
                    4,
                    [
                        make_entry(owner="shared", local="x", eid=4000, legacy_ids=[3000], aliases=["a:x"]),
                        make_entry(owner="only-a", local="a", eid=4001),
                    ],
                )
            )
            pb.write_bytes(
                rid.serialize_mapping(
                    6,
                    [
                        make_entry(owner="shared", local="x", eid=4000, legacy_ids=[3001], aliases=["b:x"]),
                        make_entry(owner="only-b", local="b", eid=4002),
                    ],
                )
            )
            r_diff = run_cli("diff", str(pa), str(pb), "--exit-code", "--json")
            self.assertEqual(r_diff.returncode, 1)
            d = json.loads(r_diff.stdout)
            self.assertEqual(len(d["added"]), 1)
            self.assertEqual(len(d["removed"]), 1)
            self.assertEqual(len(d["changed"]), 1)

            r_merge = run_cli("merge", str(pa), str(pb), "-o", str(out), "--json")
            self.assertEqual(r_merge.returncode, 0, r_merge.stderr)
            m_doc = rid.load_mapping(out)
            self.assertEqual(m_doc["mapping_version"], 7)  # max(4, 6) + 1
            self.assertEqual(len(m_doc["entries"]), 3)
            sh = next(e for e in m_doc["entries"] if e["key"] == "shared/item/x")
            self.assertEqual(sh["legacy_ids"], [3000, 3001])
            self.assertEqual(sh["aliases"], ["a:x", "b:x"])

            # Conflicting reserved ID across devices must abort under --prefer fail and resolve under --prefer base.
            pb_conflict = Path(td) / "b_conflict.json"
            pb_conflict.write_bytes(
                rid.serialize_mapping(2, [make_entry(owner="other-mod", local="clash", eid=4001)])
            )
            r_fail = run_cli("merge", str(pa), str(pb_conflict), "-o", str(out))
            self.assertNotEqual(r_fail.returncode, 0)

            r_pref = run_cli("merge", str(pa), str(pb_conflict), "-o", str(out), "--prefer", "base", "--json")
            self.assertEqual(r_pref.returncode, 0, r_pref.stderr)
            res = json.loads(r_pref.stdout)
            self.assertTrue(res["merged"])
            self.assertEqual(len(res["resolved_conflicts"]), 1)
            m2 = rid.load_mapping(out)
            self.assertEqual([e["key"] for e in m2["entries"]], ["shared/item/x", "only-a/item/a"])


if __name__ == "__main__":
    unittest.main()
