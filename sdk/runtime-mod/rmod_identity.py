#!/usr/bin/env python3
"""Offline inspector, validator, migrator and cross-device merger for V18 `.identity/mapping.json`.

Implements the exact canonical JSON, SHA-256 digest, range validation, reserved-ID uniqueness, and
UTF-8 owner rules defined in `docs/RUNTIME-MODS-ABI-V18-IDENTITY.md` and `runtime/runtime_mod_identity.inc`.

Subcommands:
  validate       Strictly validate a mapping.json file (schema, digest, ranges, reserved IDs).
  show           Print human-readable (or --json) summary and filtered entries.
  diff           Compare two mapping.json files (added, removed, id/hash/legacy/alias changes).
  migrate-id     Explicitly move an entry's current id into legacy_ids and assign a new primary id.
  prune-orphans  Explicitly remove entries with status == "orphan" (offline counterpart to F1 action).
  merge          Deterministically merge two cross-device mapping.json files with conflict reporting.
"""
from __future__ import annotations

import argparse
import hashlib
import json
import os
import re
import sys
from pathlib import Path
from typing import Any

SCHEMA = 1
FILE_MAX = 2 * 1024 * 1024
MAX_ENTRIES = 65536
OWNER_MAX = 48
LOCAL_MAX = 64
KEY_MAX = 128
ALIAS_MAX = 8
ALIAS_LEN = 128
LEGACY_MAX = 8
INT64_MAX = (1 << 63) - 1

CANONICAL_KINDS: dict[str, tuple[int, int]] = {
    "weapon_piece": (0x100, 0xFFFF),
    "icon_slot": (128, 65535),
    "style_id": (10, 65535),
    "model_id": (0, 65535),
    "item": (0x100, 0xFFFFFFFF),
    "equipment": (0x100, 0xFFFFFFFF),
    "trait": (0x100, 0xFFFFFFFF),
    "monster": (0x100, 0xFFFFFFFF),
    "quest": (0x100, 0xFFFFFFFF),
    "map": (0x100, 0xFFFFFFFF),
    "recipe": (0x100, 0xFFFFFFFF),
    "weapon_type": (16, 0xFFFF),
    "custom": (1, 0xFFFFFFFF),
}

STATUSES = ("active", "disabled", "orphan")
ROOT_FIELDS = ("schema", "mapping_version", "digest", "entries")
ENTRY_FIELDS = ("owner", "kind", "key", "id", "legacy_ids", "aliases", "status", "content_hash")

_LOCAL_RE = re.compile(r"^[A-Za-z0-9._:-]{1,64}$")
_HASH_RE = re.compile(r"^sha256:[0-9a-f]{32}$")
_ASCII_OWNER_OK = frozenset("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789._-")


class IdentityError(ValueError):
    """Validation or operation error on a mapping.json document."""


def owner_ok(s: str) -> bool:
    """Match runtime `name_ok()`: non-empty UTF-8 <= 48 bytes, not '.'/'..', ASCII in [A-Za-z0-9._-]."""
    if not isinstance(s, str) or not s or s in (".", ".."):
        return False
    try:
        raw = s.encode("utf-8", errors="strict")
    except UnicodeEncodeError:
        return False
    if len(raw) > OWNER_MAX:
        return False
    for ch in s:
        if ord(ch) < 0x80:
            if ch not in _ASCII_OWNER_OK:
                return False
        # Non-ASCII valid Unicode scalar values (>= 0x80) are accepted (PR #122).
    return True


def local_ok(s: str) -> bool:
    return isinstance(s, str) and bool(_LOCAL_RE.match(s))


def hash_ok(s: str) -> bool:
    return isinstance(s, str) and bool(_HASH_RE.match(s))


def _is_int(v: Any) -> bool:
    return isinstance(v, int) and not isinstance(v, bool)


def _json_str_bytes(s: str) -> bytes:
    """Exact byte-for-byte match to C `rmbuf_json_string()` (raw UTF-8 >= 0x20, control chars escaped)."""
    out = bytearray(b'"')
    for b in s.encode("utf-8", errors="strict"):
        if b == 0x22:
            out += b'\\"'
        elif b == 0x5C:
            out += b"\\\\"
        elif b == 0x08:
            out += b"\\b"
        elif b == 0x0C:
            out += b"\\f"
        elif b == 0x0A:
            out += b"\\n"
        elif b == 0x0D:
            out += b"\\r"
        elif b == 0x09:
            out += b"\\t"
        elif b < 0x20:
            out += f"\\u{b:04x}".encode("ascii")
        else:
            out.append(b)
    out.append(0x22)
    return bytes(out)


def sort_entries(entries: list[dict[str, Any]]) -> list[dict[str, Any]]:
    return sorted(
        entries,
        key=lambda e: (e["kind"].encode("utf-8"), int(e["id"]), e["owner"].encode("utf-8")),
    )


def canonical_entries_bytes(entries: list[dict[str, Any]]) -> bytes:
    """Exact canonical compact JSON bytes for the entries array (digest input)."""
    ordered = sort_entries(entries)
    parts: list[bytes] = [b"["]
    for i, e in enumerate(ordered):
        if i:
            parts.append(b",")
        legacy = sorted(int(x) for x in e["legacy_ids"])
        aliases = sorted(e["aliases"], key=lambda a: a.encode("utf-8"))
        parts.append(b'{"owner":')
        parts.append(_json_str_bytes(e["owner"]))
        parts.append(b',"kind":')
        parts.append(_json_str_bytes(e["kind"]))
        parts.append(b',"key":')
        parts.append(_json_str_bytes(e["key"]))
        parts.append(f',"id":{int(e["id"])},"legacy_ids":['.encode("ascii"))
        parts.append(",".join(str(x) for x in legacy).encode("ascii"))
        parts.append(b'],"aliases":[')
        for j, a in enumerate(aliases):
            if j:
                parts.append(b",")
            parts.append(_json_str_bytes(a))
        parts.append(b'],"status":')
        parts.append(_json_str_bytes(e["status"]))
        parts.append(b',"content_hash":')
        parts.append(_json_str_bytes(e["content_hash"]))
        parts.append(b"}")
    parts.append(b"]")
    return b"".join(parts)


def compute_digest(entries: list[dict[str, Any]]) -> str:
    h = hashlib.sha256(canonical_entries_bytes(entries)).hexdigest()[:32]
    return f"sha256:{h}"


def serialize_mapping(version: int, entries: list[dict[str, Any]]) -> bytes:
    """Serialize canonical mapping.json bytes (matches `identity_write_file_locked()`)."""
    if not _is_int(version) or version < 0 or version > INT64_MAX:
        raise IdentityError(f"invalid mapping_version: {version}")
    ordered = sort_entries(entries)
    canon = canonical_entries_bytes(ordered)
    digest = f"sha256:{hashlib.sha256(canon).hexdigest()[:32]}"
    head = (
        f'{{"schema":{SCHEMA},"mapping_version":{version},'
        f'"digest":"{digest}","entries":'
    ).encode("ascii")
    return head + canon + b"}\n"


def _no_dup_object_pairs_hook(pairs: list[tuple[str, Any]]) -> dict[str, Any]:
    obj: dict[str, Any] = {}
    for k, v in pairs:
        if k in obj:
            raise IdentityError(f"duplicate JSON key: {k!r}")
        obj[k] = v
    return obj


def _validate_entry(raw: Any, idx: int) -> dict[str, Any]:
    if not isinstance(raw, dict):
        raise IdentityError(f"entry[{idx}]: entry is not an object")
    for f in ENTRY_FIELDS:
        if f not in raw:
            raise IdentityError(f"entry[{idx}]: entry missing field '{f}'")
    if len(raw) != len(ENTRY_FIELDS):
        extra = sorted(set(raw.keys()) - set(ENTRY_FIELDS))
        raise IdentityError(f"entry[{idx}]: entry has unknown fields: {', '.join(extra)}")

    owner = raw["owner"]
    if not isinstance(owner, str) or not owner_ok(owner):
        raise IdentityError(f"entry[{idx}]: invalid owner {owner!r}")

    kind = raw["kind"]
    if not isinstance(kind, str) or kind not in CANONICAL_KINDS:
        raise IdentityError(f"entry[{idx}]: invalid kind {kind!r}")
    lo, hi = CANONICAL_KINDS[kind]

    key = raw["key"]
    prefix = f"{owner}/{kind}/"
    if (
        not isinstance(key, str)
        or len(key.encode("utf-8")) < 1
        or len(key.encode("utf-8")) > KEY_MAX
        or not key.startswith(prefix)
        or not local_ok(key[len(prefix):])
    ):
        raise IdentityError(f"entry[{idx}]: invalid key {key!r}")

    eid = raw["id"]
    if not _is_int(eid) or eid < lo or eid > hi:
        raise IdentityError(f"entry[{idx}]: invalid id {eid!r} for kind {kind} (range {lo}..{hi})")

    legacy_raw = raw["legacy_ids"]
    if not isinstance(legacy_raw, list):
        raise IdentityError(f"entry[{idx}]: legacy_ids is not an array")
    if len(legacy_raw) > LEGACY_MAX:
        raise IdentityError(f"entry[{idx}]: too many legacy_ids (max {LEGACY_MAX})")
    legacy: list[int] = []
    seen_leg: set[int] = set()
    for lid in legacy_raw:
        if not _is_int(lid) or lid < lo or lid > hi or lid == eid:
            raise IdentityError(f"entry[{idx}]: invalid legacy id {lid!r}")
        if lid in seen_leg:
            raise IdentityError(f"entry[{idx}]: duplicate legacy id {lid}")
        seen_leg.add(lid)
        legacy.append(lid)
    legacy.sort()

    aliases_raw = raw["aliases"]
    if not isinstance(aliases_raw, list):
        raise IdentityError(f"entry[{idx}]: aliases is not an array")
    if len(aliases_raw) > ALIAS_MAX:
        raise IdentityError(f"entry[{idx}]: too many aliases (max {ALIAS_MAX})")
    aliases: list[str] = []
    seen_al: set[str] = set()
    for al in aliases_raw:
        if not isinstance(al, str) or "\x00" in al:
            raise IdentityError(f"entry[{idx}]: invalid alias {al!r}")
        al_len = len(al.encode("utf-8"))
        if al_len < 1 or al_len > ALIAS_LEN:
            raise IdentityError(f"entry[{idx}]: invalid alias length ({al_len})")
        if al in seen_al:
            raise IdentityError(f"entry[{idx}]: duplicate alias {al!r}")
        seen_al.add(al)
        aliases.append(al)
    aliases.sort(key=lambda a: a.encode("utf-8"))

    status = raw["status"]
    if not isinstance(status, str) or status not in STATUSES:
        raise IdentityError(f"entry[{idx}]: invalid status {status!r}")

    chash = raw["content_hash"]
    if not isinstance(chash, str) or not hash_ok(chash):
        raise IdentityError(f"entry[{idx}]: invalid content_hash {chash!r}")

    return {
        "owner": owner,
        "kind": kind,
        "key": key,
        "id": eid,
        "legacy_ids": legacy,
        "aliases": aliases,
        "status": status,
        "content_hash": chash,
    }


def validate_entries_invariants(entries: list[dict[str, Any]]) -> None:
    """Enforce unique keys and unique reserved IDs (primary + legacy) per kind."""
    seen_keys: set[str] = set()
    reserved: dict[tuple[str, int], str] = {}
    for e in entries:
        key = e["key"]
        if key in seen_keys:
            raise IdentityError(f"duplicate logical key {key!r}")
        seen_keys.add(key)
        kind = e["kind"]
        for rid in [e["id"], *e["legacy_ids"]]:
            slot = (kind, rid)
            if slot in reserved:
                raise IdentityError(
                    f"content id {kind} 0x{rid:x} is reserved by more than one mapping entry "
                    f"({reserved[slot]} vs {key})"
                )
            reserved[slot] = key


def parse_mapping_bytes(data: bytes) -> dict[str, Any]:
    """Strictly parse and validate raw mapping.json bytes."""
    if len(data) > FILE_MAX:
        raise IdentityError(f"file exceeds {FILE_MAX} bytes limit ({len(data)})")
    try:
        text = data.decode("utf-8", errors="strict")
    except UnicodeDecodeError as e:
        raise IdentityError(f"invalid UTF-8: {e}") from e
    try:
        root = json.loads(text, object_pairs_hook=_no_dup_object_pairs_hook)
    except json.JSONDecodeError as e:
        raise IdentityError(f"invalid JSON: {e}") from e
    if not isinstance(root, dict):
        raise IdentityError("root is not a JSON object")
    for f in ROOT_FIELDS:
        if f not in root:
            raise IdentityError(f"root missing field '{f}'")
    if len(root) != len(ROOT_FIELDS):
        extra = sorted(set(root.keys()) - set(ROOT_FIELDS))
        raise IdentityError(f"root has unknown fields: {', '.join(extra)}")

    schema = root["schema"]
    if not _is_int(schema) or schema != SCHEMA:
        raise IdentityError(f"unsupported schema {schema!r} (expected {SCHEMA})")

    ver = root["mapping_version"]
    if not _is_int(ver) or ver < 0 or ver > INT64_MAX:
        raise IdentityError(f"invalid mapping_version {ver!r}")

    digest = root["digest"]
    if not isinstance(digest, str) or not hash_ok(digest):
        raise IdentityError(f"invalid digest {digest!r}")

    raw_entries = root["entries"]
    if not isinstance(raw_entries, list):
        raise IdentityError("entries is not an array")
    if len(raw_entries) > MAX_ENTRIES:
        raise IdentityError(f"too many entries ({len(raw_entries)} > {MAX_ENTRIES})")

    entries = [_validate_entry(raw, i) for i, raw in enumerate(raw_entries)]
    validate_entries_invariants(entries)
    entries = sort_entries(entries)

    expected = compute_digest(entries)
    if digest != expected:
        raise IdentityError(f"digest mismatch: file has {digest}, canonical entries hash to {expected}")

    return {
        "schema": SCHEMA,
        "mapping_version": ver,
        "digest": digest,
        "entries": entries,
    }


def load_mapping(path: Path, missing_ok: bool = False) -> dict[str, Any]:
    if not path.exists():
        if missing_ok:
            return {
                "schema": SCHEMA,
                "mapping_version": 0,
                "digest": compute_digest([]),
                "entries": [],
            }
        raise IdentityError(f"file not found: {path}")
    return parse_mapping_bytes(path.read_bytes())


def atomic_write(path: Path, data: bytes, backup: bool = False) -> Path | None:
    path.parent.mkdir(parents=True, exist_ok=True)
    bak_path: Path | None = None
    if backup and path.exists():
        bak_path = path.with_name(path.name + ".bak")
        bak_tmp = path.with_name(path.name + ".bak.tmp")
        bak_tmp.write_bytes(path.read_bytes())
        os.replace(bak_tmp, bak_path)
    tmp = path.with_name(path.name + ".tmp")
    tmp.write_bytes(data)
    os.replace(tmp, path)
    return bak_path


def parse_id_arg(s: str) -> int:
    try:
        v = int(s, 0)
    except ValueError as e:
        raise IdentityError(f"invalid numeric ID {s!r}") from e
    if v < 0 or v > 0xFFFFFFFF:
        raise IdentityError(f"numeric ID out of u32 range: {s!r}")
    return v


def migrate_entry_id(doc: dict[str, Any], key: str, new_id: int) -> tuple[dict[str, Any], int]:
    """Move `key`'s current primary ID into `legacy_ids` and set primary `id = new_id`."""
    entries = [dict(e, legacy_ids=list(e["legacy_ids"]), aliases=list(e["aliases"])) for e in doc["entries"]]
    target = next((e for e in entries if e["key"] == key), None)
    if target is None:
        raise IdentityError(f"key not found: {key!r}")
    kind = target["kind"]
    lo, hi = CANONICAL_KINDS[kind]
    if new_id < lo or new_id > hi:
        raise IdentityError(f"new id {new_id} out of range for kind {kind} ({lo}..{hi})")
    old_id = int(target["id"])
    if new_id == old_id:
        raise IdentityError(f"entry {key!r} already has id {old_id}")

    # Check reserved-ID collisions with all other entries of the same kind.
    for other in entries:
        if other is target or other["kind"] != kind:
            continue
        if other["id"] == new_id or new_id in other["legacy_ids"]:
            raise IdentityError(
                f"target id {kind} 0x{new_id:x} ({new_id}) is already reserved by {other['key']!r}"
            )

    new_legacy = sorted({*target["legacy_ids"], old_id} - {new_id})
    if len(new_legacy) > LEGACY_MAX:
        raise IdentityError(f"migration would exceed max legacy_ids ({LEGACY_MAX}) for {key!r}")

    target["id"] = new_id
    target["legacy_ids"] = new_legacy
    validate_entries_invariants(entries)
    entries = sort_entries(entries)
    new_ver = doc["mapping_version"] + 1
    if new_ver > INT64_MAX:
        raise IdentityError("mapping_version overflow")
    return (
        {
            "schema": SCHEMA,
            "mapping_version": new_ver,
            "digest": compute_digest(entries),
            "entries": entries,
        },
        old_id,
    )


def prune_orphans_doc(doc: dict[str, Any]) -> tuple[dict[str, Any], list[dict[str, Any]]]:
    kept = [e for e in doc["entries"] if e["status"] != "orphan"]
    removed = [e for e in doc["entries"] if e["status"] == "orphan"]
    if not removed:
        return doc, []
    new_ver = doc["mapping_version"] + 1
    if new_ver > INT64_MAX:
        raise IdentityError("mapping_version overflow")
    return (
        {
            "schema": SCHEMA,
            "mapping_version": new_ver,
            "digest": compute_digest(kept),
            "entries": sort_entries(kept),
        },
        removed,
    )


def diff_mappings(a: dict[str, Any], b: dict[str, Any]) -> dict[str, Any]:
    by_a = {e["key"]: e for e in a["entries"]}
    by_b = {e["key"]: e for e in b["entries"]}
    added = [by_b[k] for k in sorted(by_b.keys() - by_a.keys())]
    removed = [by_a[k] for k in sorted(by_a.keys() - by_b.keys())]
    changed: list[dict[str, Any]] = []
    for k in sorted(by_a.keys() & by_b.keys()):
        ea, eb = by_a[k], by_b[k]
        diffs: dict[str, dict[str, Any]] = {}
        for field in ("id", "legacy_ids", "aliases", "status", "content_hash"):
            if ea[field] != eb[field]:
                diffs[field] = {"a": ea[field], "b": eb[field]}
        if diffs:
            changed.append({"key": k, "kind": ea["kind"], "owner": ea["owner"], "changes": diffs})
    return {
        "same_digest": a["digest"] == b["digest"],
        "a": {"mapping_version": a["mapping_version"], "digest": a["digest"], "count": len(a["entries"])},
        "b": {"mapping_version": b["mapping_version"], "digest": b["digest"], "count": len(b["entries"])},
        "added": added,
        "removed": removed,
        "changed": changed,
    }


def merge_mappings(
    base: dict[str, Any],
    other: dict[str, Any],
    prefer: str = "fail",
) -> tuple[dict[str, Any], list[dict[str, Any]]]:
    """Deterministically merge two validated mapping documents.

    Returns (merged_doc, conflicts). Under prefer='fail', any conflict leaves conflicts non-empty.
    Under prefer='base' or 'other', conflicts are resolved in favor of the preferred side while
    guaranteeing the merged result passes all reserved-ID and schema invariants.
    """
    if prefer not in ("fail", "base", "other"):
        raise IdentityError(f"invalid --prefer value: {prefer!r}")

    by_base = {e["key"]: e for e in base["entries"]}
    by_other = {e["key"]: e for e in other["entries"]}
    conflicts: list[dict[str, Any]] = []
    merged_by_key: dict[str, dict[str, Any]] = {}

    for key in sorted(by_base.keys() | by_other.keys()):
        eb = by_base.get(key)
        eo = by_other.get(key)
        if eb is not None and eo is None:
            merged_by_key[key] = dict(eb, legacy_ids=list(eb["legacy_ids"]), aliases=list(eb["aliases"]))
            continue
        if eo is not None and eb is None:
            merged_by_key[key] = dict(eo, legacy_ids=list(eo["legacy_ids"]), aliases=list(eo["aliases"]))
            continue

        assert eb is not None and eo is not None
        if eb["id"] != eo["id"]:
            conflicts.append({
                "type": "key_id_mismatch",
                "key": key,
                "kind": eb["kind"],
                "base_id": eb["id"],
                "other_id": eo["id"],
            })
            chosen = eb if prefer == "base" else eo
            merged_by_key[key] = dict(chosen, legacy_ids=list(chosen["legacy_ids"]), aliases=list(chosen["aliases"]))
            continue

        # Same key and same primary id: union legacy_ids and aliases, check hash/status.
        u_legacy = sorted({*eb["legacy_ids"], *eo["legacy_ids"]} - {eb["id"]})
        if len(u_legacy) > LEGACY_MAX:
            conflicts.append({
                "type": "legacy_overflow",
                "key": key,
                "kind": eb["kind"],
                "count": len(u_legacy),
            })
            u_legacy = list((eb if prefer == "base" else eo)["legacy_ids"])

        u_aliases = sorted({*eb["aliases"], *eo["aliases"]}, key=lambda a: a.encode("utf-8"))
        if len(u_aliases) > ALIAS_MAX:
            conflicts.append({
                "type": "alias_overflow",
                "key": key,
                "kind": eb["kind"],
                "count": len(u_aliases),
            })
            u_aliases = list((eb if prefer == "base" else eo)["aliases"])

        chash = eb["content_hash"]
        if eb["content_hash"] != eo["content_hash"]:
            conflicts.append({
                "type": "content_hash_mismatch",
                "key": key,
                "kind": eb["kind"],
                "base_hash": eb["content_hash"],
                "other_hash": eo["content_hash"],
            })
            chash = eb["content_hash"] if prefer == "base" else eo["content_hash"]

        status = eb["status"]
        if eb["status"] != eo["status"]:
            conflicts.append({
                "type": "status_mismatch",
                "key": key,
                "kind": eb["kind"],
                "base_status": eb["status"],
                "other_status": eo["status"],
            })
            status = eb["status"] if prefer == "base" else eo["status"]

        merged_by_key[key] = {
            "owner": eb["owner"],
            "kind": eb["kind"],
            "key": key,
            "id": eb["id"],
            "legacy_ids": u_legacy,
            "aliases": u_aliases,
            "status": status,
            "content_hash": chash,
        }

    # Check cross-entry reserved-ID collisions (different keys claiming the same (kind, id/legacy_id)).
    # Process in deterministic key order; if prefer != 'fail', keep the preferred side's entry.
    reserved_owner: dict[tuple[str, int], str] = {}
    dropped_keys: set[str] = set()
    for key in sorted(merged_by_key.keys()):
        if key in dropped_keys:
            continue
        e = merged_by_key[key]
        kind = e["kind"]
        for rid in [e["id"], *e["legacy_ids"]]:
            slot = (kind, rid)
            prev_key = reserved_owner.get(slot)
            if prev_key is None or prev_key in dropped_keys:
                reserved_owner[slot] = key
                continue
            conflicts.append({
                "type": "reserved_id_collision",
                "kind": kind,
                "id": rid,
                "keys": [prev_key, key],
            })
            if prefer == "fail":
                continue
            # Determine which key belongs to the preferred source.
            prev_in_pref = prev_key in (by_base if prefer == "base" else by_other)
            curr_in_pref = key in (by_base if prefer == "base" else by_other)
            if curr_in_pref and not prev_in_pref:
                dropped_keys.add(prev_key)
                reserved_owner[slot] = key
            else:
                dropped_keys.add(key)
                break

    final_entries = sort_entries([e for k, e in merged_by_key.items() if k not in dropped_keys])
    if prefer != "fail":
        validate_entries_invariants(final_entries)

    new_digest = compute_digest(final_entries)
    if new_digest == base["digest"] and new_digest == other["digest"]:
        new_ver = max(base["mapping_version"], other["mapping_version"])
    else:
        new_ver = max(base["mapping_version"], other["mapping_version"]) + 1
        if new_ver > INT64_MAX:
            raise IdentityError("mapping_version overflow")

    return (
        {
            "schema": SCHEMA,
            "mapping_version": new_ver,
            "digest": new_digest,
            "entries": final_entries,
        },
        conflicts,
    )


def _cmd_validate(args: argparse.Namespace) -> int:
    try:
        doc = load_mapping(Path(args.file))
    except IdentityError as e:
        print(f"INVALID: {e}", file=sys.stderr)
        return 1
    if args.json:
        print(json.dumps({
            "valid": True,
            "schema": doc["schema"],
            "mapping_version": doc["mapping_version"],
            "digest": doc["digest"],
            "entries": len(doc["entries"]),
        }, ensure_ascii=False))
    else:
        print(
            f"OK: schema={doc['schema']} v{doc['mapping_version']} "
            f"entries={len(doc['entries'])} digest={doc['digest']}"
        )
    return 0


def _cmd_show(args: argparse.Namespace) -> int:
    try:
        doc = load_mapping(Path(args.file), missing_ok=args.missing_ok)
    except IdentityError as e:
        print(f"error: {e}", file=sys.stderr)
        return 1
    entries = doc["entries"]
    if args.owner:
        entries = [e for e in entries if e["owner"] == args.owner]
    if args.kind:
        entries = [e for e in entries if e["kind"] == args.kind]
    if args.status:
        entries = [e for e in entries if e["status"] == args.status]

    counts = {s: sum(1 for e in doc["entries"] if e["status"] == s) for s in STATUSES}
    if args.json:
        print(json.dumps({
            "schema": doc["schema"],
            "mapping_version": doc["mapping_version"],
            "digest": doc["digest"],
            "total": len(doc["entries"]),
            "counts": counts,
            "entries": entries,
        }, ensure_ascii=False, indent=2))
        return 0

    print(
        f"mapping v{doc['mapping_version']} | {doc['digest']} | "
        f"total={len(doc['entries'])} (active={counts['active']}, "
        f"disabled={counts['disabled']}, orphan={counts['orphan']})"
    )
    if not entries:
        print("  (no matching entries)")
        return 0
    for e in entries:
        leg = f" legacy={e['legacy_ids']}" if e["legacy_ids"] else ""
        al = f" aliases={e['aliases']}" if e["aliases"] else ""
        print(
            f"  [{e['status']:8s}] {e['kind']:12s} id=0x{e['id']:x} ({e['id']}) "
            f"key={e['key']}{leg}{al} hash={e['content_hash']}"
        )
    return 0


def _cmd_diff(args: argparse.Namespace) -> int:
    try:
        a = load_mapping(Path(args.a), missing_ok=args.missing_ok)
        b = load_mapping(Path(args.b), missing_ok=args.missing_ok)
    except IdentityError as e:
        print(f"error: {e}", file=sys.stderr)
        return 1
    res = diff_mappings(a, b)
    if args.json:
        print(json.dumps(res, ensure_ascii=False, indent=2))
    else:
        print(f"A: v{res['a']['mapping_version']} ({res['a']['count']} entries) {res['a']['digest']}")
        print(f"B: v{res['b']['mapping_version']} ({res['b']['count']} entries) {res['b']['digest']}")
        if res["same_digest"]:
            print("IDENTICAL (canonical digest matches)")
        else:
            for e in res["added"]:
                print(f"  + {e['key']} id={e['id']} ({e['status']})")
            for e in res["removed"]:
                print(f"  - {e['key']} id={e['id']} ({e['status']})")
            for c in res["changed"]:
                parts = ", ".join(f"{k}: {v['a']} -> {v['b']}" for k, v in c["changes"].items())
                print(f"  ~ {c['key']}: {parts}")
    return 0 if res["same_digest"] or not args.exit_code else 1


def _cmd_migrate_id(args: argparse.Namespace) -> int:
    src = Path(args.file)
    dst = src if args.in_place else Path(args.output)
    try:
        doc = load_mapping(src)
        new_id = parse_id_arg(args.to_id)
        updated, old_id = migrate_entry_id(doc, args.key, new_id)
        raw = serialize_mapping(updated["mapping_version"], updated["entries"])
        bak = atomic_write(dst, raw, backup=args.backup)
    except IdentityError as e:
        print(f"error: {e}", file=sys.stderr)
        return 1
    bak_note = f" (backup: {bak})" if bak else ""
    print(
        f"migrated {args.key}: 0x{old_id:x} ({old_id}) -> 0x{new_id:x} ({new_id}); "
        f"v{updated['mapping_version']} {updated['digest']}{bak_note}"
    )
    return 0


def _cmd_prune_orphans(args: argparse.Namespace) -> int:
    src = Path(args.file)
    try:
        doc = load_mapping(src)
        updated, removed = prune_orphans_doc(doc)
    except IdentityError as e:
        print(f"error: {e}", file=sys.stderr)
        return 1
    if not removed:
        print(f"no orphan entries to prune (v{doc['mapping_version']} {doc['digest']})")
        return 0
    if args.dry_run:
        print(f"dry-run: would prune {len(removed)} orphan entry(ies):")
        for e in removed:
            print(f"  - {e['key']} (id={e['id']})")
        return 0
    dst = src if args.in_place else Path(args.output)
    raw = serialize_mapping(updated["mapping_version"], updated["entries"])
    bak = atomic_write(dst, raw, backup=args.backup)
    bak_note = f" (backup: {bak})" if bak else ""
    print(
        f"pruned {len(removed)} orphan entry(ies); "
        f"v{updated['mapping_version']} {updated['digest']}{bak_note}"
    )
    return 0


def _cmd_merge(args: argparse.Namespace) -> int:
    try:
        base = load_mapping(Path(args.base), missing_ok=args.missing_ok)
        other = load_mapping(Path(args.other), missing_ok=args.missing_ok)
        merged, conflicts = merge_mappings(base, other, prefer=args.prefer)
    except IdentityError as e:
        print(f"error: {e}", file=sys.stderr)
        return 1
    if conflicts and args.prefer == "fail":
        if args.json:
            print(json.dumps({"merged": False, "conflicts": conflicts}, ensure_ascii=False, indent=2))
        else:
            print(f"merge aborted: {len(conflicts)} conflict(s):", file=sys.stderr)
            for c in conflicts:
                print(f"  - {c}", file=sys.stderr)
        return 1
    raw = serialize_mapping(merged["mapping_version"], merged["entries"])
    dst = Path(args.output)
    bak = atomic_write(dst, raw, backup=args.backup)
    if args.json:
        print(json.dumps({
            "merged": True,
            "mapping_version": merged["mapping_version"],
            "digest": merged["digest"],
            "entries": len(merged["entries"]),
            "resolved_conflicts": conflicts,
            "backup": str(bak) if bak else None,
        }, ensure_ascii=False, indent=2))
    else:
        c_note = f" ({len(conflicts)} conflict(s) resolved via --prefer {args.prefer})" if conflicts else ""
        print(
            f"merged -> {dst}: v{merged['mapping_version']} entries={len(merged['entries'])} "
            f"{merged['digest']}{c_note}"
        )
    return 0


def build_parser() -> argparse.ArgumentParser:
    p = argparse.ArgumentParser(
        prog="rmod_identity.py",
        description="Offline V18 content identity mapping (.identity/mapping.json) utility.",
    )
    sub = p.add_subparsers(dest="cmd", required=True)

    p_val = sub.add_parser("validate", help="Strictly validate mapping.json.")
    p_val.add_argument("file", help="Path to mapping.json")
    p_val.add_argument("--json", action="store_true", help="Emit JSON output")
    p_val.set_defaults(func=_cmd_validate)

    p_show = sub.add_parser("show", help="Inspect entries and summary.")
    p_show.add_argument("file", help="Path to mapping.json")
    p_show.add_argument("--owner", help="Filter by owner mod ID")
    p_show.add_argument("--kind", choices=sorted(CANONICAL_KINDS.keys()), help="Filter by canonical kind")
    p_show.add_argument("--status", choices=STATUSES, help="Filter by stored status")
    p_show.add_argument("--missing-ok", action="store_true", help="Treat missing file as empty v0 mapping")
    p_show.add_argument("--json", action="store_true", help="Emit JSON output")
    p_show.set_defaults(func=_cmd_show)

    p_diff = sub.add_parser("diff", help="Diff two mapping.json files.")
    p_diff.add_argument("a", help="First mapping.json")
    p_diff.add_argument("b", help="Second mapping.json")
    p_diff.add_argument("--missing-ok", action="store_true", help="Treat missing file as empty v0 mapping")
    p_diff.add_argument("--exit-code", action="store_true", help="Return 1 when canonical digests differ")
    p_diff.add_argument("--json", action="store_true", help="Emit JSON output")
    p_diff.set_defaults(func=_cmd_diff)

    p_mig = sub.add_parser("migrate-id", help="Move an entry's current ID to legacy_ids and assign a new ID.")
    p_mig.add_argument("file", help="Path to mapping.json")
    p_mig.add_argument("--key", required=True, help="Full logical key (<owner>/<kind>/<local>)")
    p_mig.add_argument("--to-id", required=True, help="New numeric ID (decimal or 0x hex)")
    dst_mig = p_mig.add_mutually_exclusive_group(required=True)
    dst_mig.add_argument("-o", "--output", help="Write updated mapping to this path")
    dst_mig.add_argument("--in-place", action="store_true", help="Atomically update the input file")
    p_mig.add_argument("--backup", action="store_true", help="Save <dest>.bak before overwriting")
    p_mig.set_defaults(func=_cmd_migrate_id)

    p_prune = sub.add_parser("prune-orphans", help="Remove entries with status == 'orphan'.")
    p_prune.add_argument("file", help="Path to mapping.json")
    dst_prune = p_prune.add_mutually_exclusive_group()
    dst_prune.add_argument("-o", "--output", help="Write pruned mapping to this path")
    dst_prune.add_argument("--in-place", action="store_true", help="Atomically update the input file")
    p_prune.add_argument("--dry-run", action="store_true", help="Report orphans without writing")
    p_prune.add_argument("--backup", action="store_true", help="Save <dest>.bak before overwriting")
    p_prune.set_defaults(func=_cmd_prune_orphans)

    p_merge = sub.add_parser("merge", help="Deterministically merge two cross-device mapping.json files.")
    p_merge.add_argument("base", help="Base mapping.json")
    p_merge.add_argument("other", help="Other mapping.json")
    p_merge.add_argument("-o", "--output", required=True, help="Output mapping.json path")
    p_merge.add_argument(
        "--prefer",
        choices=("fail", "base", "other"),
        default="fail",
        help="Conflict policy: fail (default), base, or other",
    )
    p_merge.add_argument("--missing-ok", action="store_true", help="Treat missing input as empty v0 mapping")
    p_merge.add_argument("--backup", action="store_true", help="Save <output>.bak before overwriting")
    p_merge.add_argument("--json", action="store_true", help="Emit JSON output")
    p_merge.set_defaults(func=_cmd_merge)

    return p


def main(argv: list[str] | None = None) -> int:
    parser = build_parser()
    args = parser.parse_args(argv)
    if args.cmd == "prune-orphans" and not args.dry_run and not args.in_place and not args.output:
        parser.error("prune-orphans requires -o/--output, --in-place, or --dry-run")
    return args.func(args)


if __name__ == "__main__":
    sys.exit(main())
