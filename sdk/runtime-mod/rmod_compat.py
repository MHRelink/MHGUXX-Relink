#!/usr/bin/env python3
"""Read-only consumer for the Runtime Mods compatibility report (compatibility.json).

Validates and summarizes a `compatibility.json` exported from F1 (Runtime Mods diagnostics) as described in
docs/RUNTIME-MODS-COMPAT.md. It never edits the report and never talks to the host/game.

Usage:
    python3 sdk/runtime-mod/rmod_compat.py [--json] [--strict] [--quiet] [path|-]

`path` defaults to ./compatibility.json; `-` reads the report from stdin.

Exit codes:
    0  report is structurally valid (warnings allowed unless --strict)
    1  report has validation errors, or --strict is set and warnings were reported
    2  file could not be read, is not valid JSON, or is not UTF-8 text
"""
from __future__ import annotations

import argparse
import json
import re
import sys
from pathlib import Path

COMPAT_FORMAT = "mhguxx-rm-compat"
SUPPORTED_SCHEMAS = (1, 2)

SCHEMA1_KEYS = [
    "format", "schema", "launcher", "platform", "game", "api", "native_abi", "hook_stats",
    "modules", "registrations", "claims", "conflicts",
]
SCHEMA2_KEYS = SCHEMA1_KEYS + ["host", "hook_order", "identity", "resources", "formats", "handshake"]
# Deterministic top-level order written by runtime/runtime_mod_report.inc (schema 2).
SCHEMA2_ORDER = [
    "format", "schema", "launcher", "platform", "game", "api", "native_abi", "hook_stats", "host",
    "modules", "registrations", "claims", "conflicts", "hook_order", "identity", "resources",
    "formats", "handshake",
]

PLATFORMS = {"android", "ohos", "windows", "macos", "linux", "other"}
MODULE_STATES = {"loaded", "disabled", "failed"}
BATCH_STATES = {"none", "pending", "registered", "rejected", "unavailable"}
REG_PHASES = {"exclusive", "before", "around", "after", "replace"}
REG_KINDS = {"hook", "insn", "patch"}
CONTENT_KINDS = {
    "weapon_piece", "icon_slot", "style_id", "model_id", "item", "equipment", "trait", "monster",
    "quest", "map", "recipe", "weapon_type", "custom",
}
CONTENT_NOTES = {"style", "item", "quest", "map", "species", "weapon_icon", "motion_bank"}
REASONS = {"missing_capabilities", "load_failed", "content_rejected", "content_unavailable"}
CONFLICT_KINDS = {
    "replace_multiple", "replace_detour", "short_circuit", "patch_bytes", "hook_write",
    "content_claim", "identity",
}
IDENTITY_STATUS = {"active", "disabled", "orphan", "unkeyed"}
LAG_VALUES = {"on", "off", "unknown"}
GATE_MODES = {"depart", "join", "midjoin"}
VERDICTS = {"OK", "DEGRADE", "BLOCK"}
CAPABILITY_IDS = [0x0001, 0x0002, 0x0003, 0x0004, 0x0005, 0x0006]
CAPABILITY_NAMES = {
    0x0001: "lifecycle",
    0x0002: "environment",
    0x0003: "content32",
    0x0004: "icon16",
    0x0005: "render.effects",
    0x0006: "content32.catalog",
}
# Content kinds whose catalog ID namespace is a guest-bound narrow range (reported as plain ints).
SHA256_32 = re.compile(r"^sha256:[0-9a-f]{32}$")
HEX32 = re.compile(r"^[0-9a-f]{32}$")
INSTANCE = re.compile(r"^0x[0-9a-f]{16}$")
HEX_OFFSET = re.compile(r"^0x[0-9a-f]+$")
SCOPE_STYLE = re.compile(r"^style:\d+:r[0-3]$")
IPV4 = re.compile(r"^(\d{1,3})\.(\d{1,3})\.(\d{1,3})\.(\d{1,3})$")
PEER_TTL_MS = 5000


def _is_int(v):
    return isinstance(v, int) and not isinstance(v, bool)


def _is_uint(v):
    return _is_int(v) and v >= 0


def _is_hex_offset(v):
    return isinstance(v, str) and bool(HEX_OFFSET.match(v))


def _is_ipv4(v):
    if not isinstance(v, str):
        return False
    m = IPV4.match(v)
    return bool(m) and all(int(g) <= 255 for g in m.groups())


class Findings:
    def __init__(self):
        self.errors = []
        self.warnings = []

    def err(self, where, msg):
        self.errors.append("%s: %s" % (where, msg))

    def warn(self, where, msg):
        self.warnings.append("%s: %s" % (where, msg))


# --------------------------------------------------------------------------------------------------------------
# Validation
# --------------------------------------------------------------------------------------------------------------

def _check_capability_reqs(f, where, items):
    if not isinstance(items, list):
        f.err(where, "must be an array")
        return
    for i, it in enumerate(items):
        if not isinstance(it, dict):
            f.err("%s[%d]" % (where, i), "must be an object")
            continue
        if not _is_uint(it.get("id")):
            f.err("%s[%d].id" % (where, i), "must be an unsigned integer")
        if not _is_uint(it.get("min")):
            f.err("%s[%d].min" % (where, i), "must be an unsigned integer")


def _validate_host(f, doc, schema):
    host = doc.get("host")
    if schema == 1:
        return None
    if not isinstance(host, dict):
        f.err("host", "must be an object in schema 2")
        return None
    for k in ("api", "native_abi", "abi_min", "abi_max", "platform", "game", "effects", "capabilities"):
        if k not in host:
            f.err("host." + k, "required key is missing")
    if _is_int(host.get("api")) and host.get("api") != doc.get("api"):
        f.err("host.api", "must equal top-level api (%r != %r)" % (host.get("api"), doc.get("api")))
    if _is_int(host.get("native_abi")) and host.get("native_abi") != doc.get("native_abi"):
        f.err("host.native_abi", "must equal top-level native_abi (%r != %r)" % (
            host.get("native_abi"), doc.get("native_abi")))
    if isinstance(host.get("platform"), str) and host.get("platform") != doc.get("platform"):
        f.err("host.platform", "must equal top-level platform")
    if isinstance(host.get("game"), str) and host.get("game") != doc.get("game"):
        f.err("host.game", "must equal top-level game")
    amin, amax = host.get("abi_min"), host.get("abi_max")
    if not _is_uint(amin):
        f.err("host.abi_min", "must be an unsigned integer")
    if not _is_uint(amax):
        f.err("host.abi_max", "must be an unsigned integer")
    if _is_uint(amin) and _is_uint(amax) and amin > amax:
        f.err("host.abi_min", "must not exceed host.abi_max")
    if _is_uint(amin) and _is_uint(amax) and _is_int(host.get("native_abi")):
        if not amin <= host["native_abi"] <= amax:
            f.warn("host.native_abi", "latest ABI %d is outside the reported view range %d..%d" % (
                host["native_abi"], amin, amax))
    if not isinstance(host.get("effects"), bool):
        f.err("host.effects", "must be a boolean")
    caps = host.get("capabilities")
    cap_by_id = {}
    if not isinstance(caps, list):
        f.err("host.capabilities", "must be an array")
    elif len(caps) != len(CAPABILITY_IDS):
        f.err("host.capabilities", "expected %d rows (0x0001..0x0006), got %d" % (
            len(CAPABILITY_IDS), len(caps)))
    else:
        for i, row in enumerate(caps):
            w = "host.capabilities[%d]" % i
            if not isinstance(row, dict):
                f.err(w, "must be an object")
                continue
            cid = row.get("id")
            if not _is_uint(cid) or cid != CAPABILITY_IDS[i]:
                f.err(w + ".id", "expected 0x%04x, got %r" % (CAPABILITY_IDS[i], cid))
                continue
            cap_by_id[cid] = row
            sup, ver, flags = row.get("supported"), row.get("version"), row.get("flags")
            if sup not in (0, 1) or isinstance(sup, bool):
                f.err(w + ".supported", "must be 0 or 1")
            if not _is_uint(ver):
                f.err(w + ".version", "must be an unsigned integer")
            elif sup == 0 and ver != 0:
                f.err(w + ".version", "must be 0 when supported is 0")
            elif sup == 1 and ver < 1:
                f.err(w + ".version", "must be >= 1 when supported is 1")
            if not _is_uint(flags):
                f.err(w + ".flags", "must be an unsigned integer")
    if cap_by_id.get(0x0005) is not None and isinstance(host.get("effects"), bool):
        if bool(cap_by_id[0x0005].get("supported")) != host["effects"]:
            f.err("host.effects", "must match the 0x0005 render.effects capability supported flag")
    return cap_by_id


def _validate_modules(f, doc, schema, cap_by_id):
    mods = doc.get("modules")
    if not isinstance(mods, list):
        f.err("modules", "must be an array")
        return
    for i, m in enumerate(mods):
        w = "modules[%d]" % i
        if not isinstance(m, dict):
            f.err(w, "must be an object")
            continue
        if not isinstance(m.get("id"), str) or not m.get("id"):
            f.err(w + ".id", "must be a non-empty string")
        if not isinstance(m.get("version"), str):
            f.err(w + ".version", "must be a string")
        if not isinstance(m.get("kind"), str):
            f.err(w + ".kind", "must be a string")
        state = m.get("state")
        if state not in MODULE_STATES:
            f.err(w + ".state", "expected one of %s" % sorted(MODULE_STATES))
        batch = m.get("batch")
        if batch not in BATCH_STATES:
            f.err(w + ".batch", "expected one of %s" % sorted(BATCH_STATES))
        if state == "loaded":
            if not (_is_int(m.get("order")) and m.get("order") >= 1):
                f.err(w + ".order", "loaded modules need a one-based integer order")
            if not isinstance(m.get("hooks_disabled"), bool):
                f.err(w + ".hooks_disabled", "loaded modules need a boolean hooks_disabled")
            if m.get("kind") == "native" and not _is_uint(m.get("native_abi")):
                f.err(w + ".native_abi", "a loaded native module needs an integer native_abi")
        if batch in ("registered", "rejected", "unavailable"):
            for k in ("accepted_batches", "batch_rc", "notes_incomplete", "content"):
                if k not in m:
                    f.err(w + "." + k, "missing for final content batch")
            if "accepted_batches" in m and not _is_uint(m["accepted_batches"]):
                f.err(w + ".accepted_batches", "must be an unsigned integer")
            if "batch_rc" in m and not _is_int(m["batch_rc"]):
                f.err(w + ".batch_rc", "must be an integer")
            if "notes_incomplete" in m and not isinstance(m["notes_incomplete"], bool):
                f.err(w + ".notes_incomplete", "must be a boolean")
            notes = m.get("content")
            if not isinstance(notes, list):
                f.err(w + ".content", "must be an array")
            else:
                for j, n in enumerate(notes):
                    nw = "%s.content[%d]" % (w, j)
                    if not isinstance(n, dict):
                        f.err(nw, "must be an object")
                        continue
                    if n.get("type") not in CONTENT_NOTES:
                        f.err(nw + ".type", "unknown content note type %r" % (n.get("type"),))
                    if not _is_uint(n.get("id")):
                        f.err(nw + ".id", "must be an unsigned integer")
                    if "path" in n and not isinstance(n["path"], str):
                        f.err(nw + ".path", "must be a string")
        if schema == 1:
            continue
        # --- schema 2 additions ---
        dab = m.get("declared_abi")
        if dab is not None:
            if not isinstance(dab, dict) or not _is_uint(dab.get("min")) or not _is_uint(dab.get("max")):
                f.err(w + ".declared_abi", "must be null or {min,max} unsigned integers")
            elif dab["min"] > dab["max"]:
                f.err(w + ".declared_abi", "min must not exceed max")
        if "actual_abi" not in m:
            f.err(w + ".actual_abi", "required key is missing")
        else:
            act = m["actual_abi"]
            if act is None:
                if state == "loaded" and m.get("kind") == "native":
                    f.err(w + ".actual_abi", "loaded native module has null actual_abi")
            elif not _is_uint(act):
                f.err(w + ".actual_abi", "must be an unsigned integer or null")
            elif not (state == "loaded" and m.get("kind") == "native"):
                f.err(w + ".actual_abi", "must be null unless the module is a loaded native module")
            elif act != m.get("native_abi"):
                f.err(w + ".actual_abi", "must equal native_abi for a loaded native module")
        caps = m.get("capabilities")
        missing = []
        req = opt = None
        if not isinstance(caps, dict):
            f.err(w + ".capabilities", "must be an object")
        else:
            for k in ("required", "optional", "missing"):
                if k not in caps:
                    f.err(w + ".capabilities." + k, "required key is missing")
            req, opt, missing = caps.get("required"), caps.get("optional"), caps.get("missing")
            _check_capability_reqs(f, w + ".capabilities.required", req)
            _check_capability_reqs(f, w + ".capabilities.optional", opt)
            _check_capability_reqs(f, w + ".capabilities.missing", missing)
        if isinstance(missing, list):
            for j, it in enumerate(missing):
                if not isinstance(it, dict) or not _is_uint(it.get("id")) or not _is_uint(it.get("min")):
                    continue
                cid, cmin = it["id"], it["min"]
                row = cap_by_id.get(cid) if isinstance(cap_by_id, dict) else None
                if row is not None and row.get("supported") == 1 and _is_uint(row.get("version")) \
                        and row["version"] >= cmin:
                    f.err("%s.capabilities.missing[%d]" % (w, j),
                          "capability 0x%04x@%d is listed missing but the host reports it supported at v%d" % (
                              cid, cmin, row["version"]))
            if state == "loaded" and isinstance(req, list):
                req_pairs = set((x.get("id"), x.get("min")) for x in req if isinstance(x, dict))
                for it in missing:
                    if isinstance(it, dict) and (it.get("id"), it.get("min")) in req_pairs:
                        f.warn(w + ".capabilities.missing",
                               "loaded module lists a missing required capability 0x%04x@%s" % (
                                   it.get("id", 0), it.get("min")))
                        break
        reg = m.get("registration")
        if not isinstance(reg, dict):
            f.err(w + ".registration", "must be an object")
        else:
            for k in ("batch", "accepted", "rejected", "rc"):
                if k not in reg:
                    f.err(w + ".registration." + k, "required key is missing")
            if reg.get("batch") != batch:
                f.err(w + ".registration.batch", "must equal modules[].batch (%r != %r)" % (reg.get("batch"), batch))
            if not _is_uint(reg.get("accepted")):
                f.err(w + ".registration.accepted", "must be an unsigned integer")
            rej = reg.get("rejected")
            if rej not in (0, 1) or isinstance(rej, bool):
                f.err(w + ".registration.rejected", "must be 0 or 1")
            elif isinstance(batch, str) and rej != (1 if batch == "rejected" else 0):
                f.err(w + ".registration.rejected", "must be 1 iff batch is 'rejected'")
            if not _is_int(reg.get("rc")):
                f.err(w + ".registration.rc", "must be an integer")
        ident = m.get("identity")
        if not isinstance(ident, dict) or not _is_uint(ident.get("claims")):
            f.err(w + ".identity", "must be an object with an unsigned claims count")
        if "reason" in m:
            reason = m["reason"]
            if reason not in REASONS:
                f.err(w + ".reason", "unknown reason code %r" % (reason,))
            elif reason == "content_rejected" and batch != "rejected":
                f.err(w + ".reason", "content_rejected requires batch 'rejected'")
            elif reason == "content_unavailable" and batch != "unavailable":
                f.err(w + ".reason", "content_unavailable requires batch 'unavailable'")
            elif reason in ("missing_capabilities", "load_failed") and state != "failed":
                f.err(w + ".reason", "%s requires state 'failed'" % reason)


def _validate_registrations(f, doc):
    regs = doc.get("registrations")
    if not isinstance(regs, list):
        f.err("registrations", "must be an array")
        return
    for i, r in enumerate(regs):
        w = "registrations[%d]" % i
        if not isinstance(r, dict):
            f.err(w, "must be an object")
            continue
        if not isinstance(r.get("owner"), str):
            f.err(w + ".owner", "must be a string")
        if r.get("kind") not in REG_KINDS:
            f.err(w + ".kind", "expected one of %s" % sorted(REG_KINDS))
        if not _is_int(r.get("handle")):
            f.err(w + ".handle", "must be an integer")
        if not _is_uint(r.get("seq")):
            f.err(w + ".seq", "must be an unsigned integer")
        if r.get("phase") not in REG_PHASES:
            f.err(w + ".phase", "expected one of %s" % sorted(REG_PHASES))
        if not _is_int(r.get("priority")):
            f.err(w + ".priority", "must be an integer")
        if not _is_uint(r.get("size")):
            f.err(w + ".size", "must be an unsigned integer")
        region, offset = r.get("region"), r.get("offset")
        if region not in ("main", "sdk", "other"):
            f.err(w + ".region", "expected main, sdk or other")
        if region == "other":
            if offset is not None:
                f.err(w + ".offset", "must be null when region is 'other'")
        elif region in ("main", "sdk"):
            if not _is_hex_offset(offset):
                f.err(w + ".offset", "must be a hex string like 0x1234 for region %r" % region)
        if r.get("kind") == "patch" and r.get("phase") != "exclusive":
            f.warn(w + ".phase", "patches normally have phase 'exclusive'")
        if r.get("kind") == "patch" and r.get("priority") != 0:
            f.warn(w + ".priority", "patches normally have priority 0")
        if "scope" in r:
            sc = r["scope"]
            if not isinstance(sc, str):
                f.err(w + ".scope", "must be a string")
            elif sc and not SCOPE_STYLE.match(sc):
                f.warn(w + ".scope", "unrecognized scope %r (expected style:<id>:r<0-3>)" % (sc,))
        if "stats" in r:
            st = r["stats"]
            if not isinstance(st, dict):
                f.err(w + ".stats", "must be an object")
            else:
                for k in ("calls", "next", "skip", "no_next", "errors", "missed"):
                    if k not in st or not _is_uint(st[k]):
                        f.err(w + ".stats." + k, "must be an unsigned integer")
                if "last" in st:
                    last = st["last"]
                    if not isinstance(last, dict):
                        f.err(w + ".stats.last", "must be an object {owner,handle}")
                    else:
                        if not isinstance(last.get("owner"), str):
                            f.err(w + ".stats.last.owner", "must be a string")
                        if not _is_int(last.get("handle")):
                            f.err(w + ".stats.last.handle", "must be an integer")


def _validate_claims(f, doc):
    claims = doc.get("claims")
    if not isinstance(claims, list):
        f.err("claims", "must be an array")
        return
    for i, c in enumerate(claims):
        w = "claims[%d]" % i
        if not isinstance(c, dict):
            f.err(w, "must be an object")
            continue
        if not isinstance(c.get("owner"), str):
            f.err(w + ".owner", "must be a string")
        if c.get("type") not in CONTENT_KINDS:
            f.warn(w + ".type", "unknown claim type %r" % (c.get("type"),))
        if not _is_uint(c.get("id")):
            f.err(w + ".id", "must be an unsigned integer")


def _check_conflict_location(f, w, c, required):
    if not required and "region" not in c and "offset" not in c:
        return
    region, offset = c.get("region"), c.get("offset")
    if region not in ("main", "sdk", "other"):
        f.err(w + ".region", "expected main, sdk or other")
    if region == "other":
        if offset is not None:
            f.err(w + ".offset", "must be null when region is 'other'")
    elif region in ("main", "sdk") and not _is_hex_offset(offset):
        f.err(w + ".offset", "must be a hex string like 0x1234")


def _validate_conflicts(f, doc):
    rows = doc.get("conflicts")
    if not isinstance(rows, list):
        f.err("conflicts", "must be an array")
        return
    for i, c in enumerate(rows):
        w = "conflicts[%d]" % i
        if not isinstance(c, dict):
            f.err(w, "must be an object")
            continue
        kind = c.get("kind")
        if kind not in CONFLICT_KINDS:
            f.err(w + ".kind", "unknown conflict kind %r" % (kind,))
            continue
        if "owner" in c and not isinstance(c["owner"], str):
            f.err(w + ".owner", "must be a string")
        if "earlier" in c and not isinstance(c["earlier"], str):
            f.err(w + ".earlier", "must be a string")
        if kind == "identity":
            if c.get("class") != "identity":
                f.err(w + ".class", "must be 'identity' for kind 'identity'")
            if c.get("type") not in CONTENT_KINDS:
                f.err(w + ".type", "unknown content type %r" % (c.get("type"),))
            if not _is_uint(c.get("id")):
                f.err(w + ".id", "must be an unsigned integer")
            if not isinstance(c.get("key"), str) or not c.get("key"):
                f.err(w + ".key", "must be a non-empty string")
            owners = c.get("owners")
            if not isinstance(owners, list) or not owners or not all(isinstance(o, str) for o in owners):
                f.err(w + ".owners", "must be a non-empty array of strings")
        elif kind == "content_claim":
            if c.get("type") not in CONTENT_KINDS:
                f.warn(w + ".type", "unknown content type %r" % (c.get("type"),))
            if not _is_uint(c.get("id")):
                f.err(w + ".id", "must be an unsigned integer")
            if c.get("reserved") is True:
                if not isinstance(c.get("key"), str) or not c.get("key"):
                    f.err(w + ".key", "reserved content_claim rows need a non-empty key")
            else:
                if "reserved" in c and c["reserved"] is not False:
                    f.err(w + ".reserved", "when present must be true or false")
                _check_conflict_location(f, w, c, False)
        elif kind == "hook_write":
            if not isinstance(c.get("slot"), str):
                f.err(w + ".slot", "must be a string")
            if not _is_uint(c.get("occurrences")):
                f.err(w + ".occurrences", "must be an unsigned integer")
            _check_conflict_location(f, w, c, True)
        elif kind == "short_circuit":
            if not _is_int(c.get("handle")):
                f.err(w + ".handle", "must be an integer")
            _check_conflict_location(f, w, c, True)
        else:
            _check_conflict_location(f, w, c, True)


def _validate_hook_order(f, doc):
    rows = doc.get("hook_order")
    if not isinstance(rows, list):
        f.err("hook_order", "must be an array")
        return
    last = None
    for i, r in enumerate(rows):
        w = "hook_order[%d]" % i
        if not isinstance(r, dict):
            f.err(w, "must be an object")
            continue
        if not _is_uint(r.get("seq")):
            f.err(w + ".seq", "must be an unsigned integer")
        elif last is not None and r["seq"] < last:
            f.warn(w + ".seq", "hook_order rows should be sorted by ascending seq")
        else:
            last = r["seq"]
        if not isinstance(r.get("owner"), str):
            f.err(w + ".owner", "must be a string")
        tgt = r.get("target")
        if tgt is not None:
            if not isinstance(tgt, dict):
                f.err(w + ".target", "must be null or {region,offset}")
            else:
                if tgt.get("region") not in ("main", "sdk"):
                    f.err(w + ".target.region", "expected main or sdk")
                if not _is_hex_offset(tgt.get("offset")):
                    f.err(w + ".target.offset", "must be a hex string like 0x1234")
        if r.get("kind") not in REG_KINDS:
            f.err(w + ".kind", "expected one of %s" % sorted(REG_KINDS))
        if not _is_int(r.get("priority")):
            f.err(w + ".priority", "must be an integer")
        if r.get("phase") not in REG_PHASES:
            f.err(w + ".phase", "expected one of %s" % sorted(REG_PHASES))
        if not _is_uint(r.get("size")):
            f.err(w + ".size", "must be an unsigned integer")
    regs = doc.get("registrations")
    if isinstance(regs, list) and isinstance(rows, list) \
            and all(isinstance(r, dict) for r in rows) and all(isinstance(r, dict) for r in regs):
        want = sorted((repr(r.get("seq")), repr(r.get("owner")), repr(r.get("kind"))) for r in regs)
        got = sorted((repr(r.get("seq")), repr(r.get("owner")), repr(r.get("kind"))) for r in rows)
        if want != got:
            f.warn("hook_order", "rows do not match registrations' (seq, owner, kind) set; "
                                 "the report may be sampled across snapshots")


def _validate_identity(f, doc, schema):
    ident = doc.get("identity")
    if schema == 1:
        return
    if not isinstance(ident, dict):
        f.err("identity", "must be an object in schema 2")
        return
    for k in ("mapping_version", "digest", "implemented", "entries", "conflicts", "unresolved"):
        if k not in ident:
            f.err("identity." + k, "required key is missing")
    mv = ident.get("mapping_version")
    if not _is_uint(mv):
        f.err("identity.mapping_version", "must be an unsigned integer")
    impl = ident.get("implemented")
    if not isinstance(impl, bool):
        f.err("identity.implemented", "must be a boolean")
    dig = ident.get("digest")
    if not isinstance(dig, str):
        f.err("identity.digest", "must be a string")
    elif impl is True:
        if not SHA256_32.match(dig):
            f.err("identity.digest", "expected sha256:<32 lowercase hex>, got %r" % (dig,))
    elif impl is False:
        if dig != "":
            f.err("identity.digest", "must be \"\" when the mapping is unavailable (implemented:false)")
        if _is_uint(mv) and mv != 0:
            f.err("identity.mapping_version", "must be 0 when implemented is false")
    entries = ident.get("entries")
    if not isinstance(entries, list):
        f.err("identity.entries", "must be an array")
    else:
        for i, e in enumerate(entries):
            w = "identity.entries[%d]" % i
            if not isinstance(e, dict):
                f.err(w, "must be an object")
                continue
            for k in ("owner", "kind", "id", "key", "status"):
                if k not in e:
                    f.err(w + "." + k, "required key is missing")
            if not isinstance(e.get("owner"), str):
                f.err(w + ".owner", "must be a string")
            if e.get("kind") not in CONTENT_KINDS:
                f.err(w + ".kind", "unknown content kind %r" % (e.get("kind"),))
            if not _is_uint(e.get("id")):
                f.err(w + ".id", "must be an unsigned integer")
            status = e.get("status")
            if status not in IDENTITY_STATUS:
                f.err(w + ".status", "expected one of %s" % sorted(IDENTITY_STATUS))
            if impl is False and status != "unkeyed":
                f.err(w + ".status", "only unkeyed entries are allowed when implemented is false")
            if status == "unkeyed":
                if e.get("key") is not None:
                    f.err(w + ".key", "must be null for unkeyed entries")
                continue
            key = e.get("key")
            if not isinstance(key, str) or not key:
                f.err(w + ".key", "mapped entries need a non-empty logical key")
            elif isinstance(e.get("owner"), str) and isinstance(e.get("kind"), str):
                prefix = e["owner"] + "/" + e["kind"] + "/"
                if not key.startswith(prefix):
                    f.warn(w + ".key", "logical key %r does not start with %r" % (key, prefix))
            aliases = e.get("aliases")
            if not isinstance(aliases, list) or not all(isinstance(a, str) for a in aliases):
                f.err(w + ".aliases", "must be an array of strings")
            elif len(aliases) > 8:
                f.warn(w + ".aliases", "more than 8 aliases reported")
            legacy = e.get("legacy_ids")
            if not isinstance(legacy, list) or not all(_is_uint(x) for x in legacy):
                f.err(w + ".legacy_ids", "must be an array of unsigned integers")
            else:
                if len(legacy) > 8:
                    f.warn(w + ".legacy_ids", "more than 8 legacy_ids reported")
                if len(set(legacy)) != len(legacy):
                    f.err(w + ".legacy_ids", "legacy_ids must be unique")
                if _is_uint(e.get("id")) and e["id"] in legacy:
                    f.err(w + ".legacy_ids", "legacy_ids must not contain the entry's own id")
            ch = e.get("content_hash")
            if not isinstance(ch, str) or not SHA256_32.match(ch):
                f.err(w + ".content_hash", "expected sha256:<32 lowercase hex>")
    conf = ident.get("conflicts")
    if not isinstance(conf, list):
        f.err("identity.conflicts", "must be an array")
    else:
        for i, c in enumerate(conf):
            w = "identity.conflicts[%d]" % i
            if not isinstance(c, dict):
                f.err(w, "must be an object")
                continue
            cls = c.get("class")
            if cls not in ("numeric", "identity"):
                f.err(w + ".class", "expected numeric or identity")
            if c.get("kind") not in CONTENT_KINDS:
                f.err(w + ".kind", "unknown content kind %r" % (c.get("kind"),))
            if not _is_uint(c.get("id")):
                f.err(w + ".id", "must be an unsigned integer")
            owners = c.get("owners")
            if not isinstance(owners, list) or not owners or not all(isinstance(o, str) for o in owners):
                f.err(w + ".owners", "must be a non-empty array of strings")
            elif cls == "numeric" and len(owners) < 2:
                f.err(w + ".owners", "numeric conflicts need at least two owners")
            if cls == "identity" and (not isinstance(c.get("key"), str) or not c.get("key")):
                f.err(w + ".key", "identity conflicts need a non-empty key")
    unresolved = ident.get("unresolved")
    if not isinstance(unresolved, list):
        f.err("identity.unresolved", "must be an array")
    else:
        valid_reasons = {"missing", "disabled", "orphan", "conflict", "ambiguous"}
        for i, u in enumerate(unresolved):
            w = "identity.unresolved[%d]" % i
            if not isinstance(u, dict):
                f.err(w, "must be an object")
                continue
            src = u.get("source")
            if not isinstance(src, str) or not src:
                f.err(w + ".source", "must be a non-empty string")
            rsn = u.get("reason")
            if rsn not in valid_reasons:
                f.err(w + ".reason", "expected one of %s" % sorted(valid_reasons))
            if "scope" in u and (not isinstance(u.get("scope"), str) or not u.get("scope")):
                f.err(w + ".scope", "must be a non-empty string when present")
            if "severity" in u and u.get("severity") not in ("required", "optional"):
                f.err(w + ".severity", "expected required or optional")
            if "category" in u and not isinstance(u.get("category"), str):
                f.err(w + ".category", "must be a string when present")
            if "key" in u and u.get("key") is not None and not isinstance(u.get("key"), str):
                f.err(w + ".key", "must be a string or null when present")
            if "id" in u and not _is_uint(u.get("id")):
                f.err(w + ".id", "must be an unsigned integer when present")
        if unresolved:
            f.warn("identity.unresolved", "%d unresolved cross-mod reference(s) reported (advisory; report schema is valid)" % len(unresolved))


def _validate_resources(f, doc, schema):
    res = doc.get("resources")
    if schema == 1:
        return
    if not isinstance(res, dict):
        f.err("resources", "must be an object in schema 2")
        return
    for k in ("effects_owners", "guest_blocks", "ldn_sockets", "claims", "instances", "stage_hooks",
              "content_batches"):
        if k not in res:
            f.err("resources." + k, "required key is missing")
    rows = res.get("effects_owners")
    if not isinstance(rows, list):
        f.err("resources.effects_owners", "must be an array")
    else:
        for i, r in enumerate(rows):
            w = "resources.effects_owners[%d]" % i
            if not isinstance(r, dict):
                f.err(w, "must be an object")
                continue
            if not (r.get("owner") is None or isinstance(r.get("owner"), str)):
                f.err(w + ".owner", "must be a string or null")
            if not _is_uint(r.get("count")) or r.get("count") == 0:
                f.err(w + ".count", "must be a positive integer")
    for k in ("guest_blocks", "claims", "instances", "stage_hooks", "content_batches"):
        if k in res and not _is_uint(res[k]):
            f.err("resources." + k, "must be an unsigned integer")
    if "ldn_sockets" in res and isinstance(res["ldn_sockets"], list) and res["ldn_sockets"]:
        f.warn("resources.ldn_sockets", "expected [] until the net layer exposes socket ownership")
    if _is_uint(res.get("claims")) and isinstance(doc.get("claims"), list) \
            and res["claims"] != len(doc["claims"]):
        f.warn("resources.claims", "differs from len(claims) (%d != %d); the report is sampled, not atomic" % (
            res["claims"], len(doc["claims"])))


def _validate_formats(f, doc, schema):
    fmts = doc.get("formats")
    if schema == 1:
        return
    if not isinstance(fmts, dict):
        f.err("formats", "must be an object in schema 2")
        return
    if not _is_uint(fmts.get("content")):
        f.err("formats.content", "must be an unsigned integer")
    elif fmts["content"] != 1:
        f.warn("formats.content", "unexpected static content format %r (expected 1)" % (fmts["content"],))
    if not _is_uint(fmts.get("wid")):
        f.err("formats.wid", "must be an unsigned integer")
    elif fmts["wid"] != 2:
        f.warn("formats.wid", "unexpected static WID version %r (expected 2)" % (fmts["wid"],))


def _validate_handshake(f, doc, schema):
    if schema == 1 or "handshake" not in doc:
        return
    hs = doc["handshake"]
    if hs is None:
        return
    if not isinstance(hs, dict):
        f.err("handshake", "must be null or an object")
        return
    enabled = hs.get("enabled")
    if not isinstance(enabled, bool):
        f.err("handshake.enabled", "must be a boolean")
    if not _is_uint(hs.get("protocol")):
        f.err("handshake.protocol", "must be an unsigned integer")
    elif hs["protocol"] != 1:
        f.warn("handshake.protocol", "unexpected protocol %d (documented value is 1)" % hs["protocol"])
    inst = hs.get("instance")
    if not isinstance(inst, str) or not INSTANCE.match(inst):
        f.err("handshake.instance", "expected 0x + 16 lowercase hex digits")
    stats = hs.get("stats")
    if not isinstance(stats, dict):
        f.err("handshake.stats", "must be an object")
    else:
        for k in ("hello_tx", "hello_rx", "drops", "malformed"):
            if not _is_uint(stats.get(k)):
                f.err("handshake.stats." + k, "must be an unsigned integer")
        if _is_uint(stats.get("drops")) and _is_uint(stats.get("malformed")) \
                and stats["malformed"] > stats["drops"]:
            f.err("handshake.stats.malformed", "must not exceed stats.drops")
    peers = hs.get("peers")
    if not isinstance(peers, list):
        f.err("handshake.peers", "must be an array")
        peers = []
    last_ip = None
    for i, p in enumerate(peers):
        w = "handshake.peers[%d]" % i
        if not isinstance(p, dict):
            f.err(w, "must be an object")
            continue
        ip = p.get("ip")
        if not _is_ipv4(ip):
            f.err(w + ".ip", "expected a dotted IPv4 address")
        else:
            octets = tuple(int(x) for x in ip.split("."))
            if last_ip is not None and octets < last_ip:
                f.warn(w + ".ip", "peers should be sorted by numeric IPv4 ascending")
            last_ip = octets
        if not isinstance(p.get("instance"), str) or not INSTANCE.match(p["instance"]):
            f.err(w + ".instance", "expected 0x + 16 lowercase hex digits")
        if not _is_uint(p.get("mapping_version")):
            f.err(w + ".mapping_version", "must be an unsigned integer")
        if not isinstance(p.get("mapping_digest"), str) or not HEX32.match(p["mapping_digest"]):
            f.err(w + ".mapping_digest", "expected 32 lowercase hex digits")
        for k in ("abi_actual", "abi_min", "abi_max"):
            if not _is_uint(p.get(k)):
                f.err(w + "." + k, "must be an unsigned integer")
        if _is_uint(p.get("abi_min")) and _is_uint(p.get("abi_max")) and p["abi_min"] > p["abi_max"]:
            f.err(w + ".abi_min", "must not exceed abi_max")
        fmts = p.get("formats")
        if not isinstance(fmts, dict):
            f.err(w + ".formats", "must be an object")
        else:
            for k in ("content", "wid", "save", "icon"):
                if not _is_uint(fmts.get(k)):
                    f.err(w + ".formats." + k, "must be an unsigned integer")
        if p.get("lag_comp") not in LAG_VALUES:
            f.err(w + ".lag_comp", "expected on, off or unknown")
        age = p.get("age_ms")
        if not _is_uint(age):
            f.err(w + ".age_ms", "must be an unsigned integer")
        elif age >= PEER_TTL_MS:
            f.warn(w + ".age_ms", "peer age %d ms is not below the %d ms fresh-HELLO TTL" % (age, PEER_TTL_MS))
    if enabled is False:
        if peers:
            f.err("handshake.peers", "must be empty when enabled is false")
        if isinstance(stats, dict) and (_is_uint(stats.get("hello_tx")) and stats["hello_tx"] != 0
                                        or _is_uint(stats.get("hello_rx")) and stats["hello_rx"] != 0):
            f.err("handshake.stats", "hello_tx and hello_rx must be 0 when enabled is false")
    if "last_gate" in hs:
        lg = hs["last_gate"]
        if not isinstance(lg, dict):
            f.err("handshake.last_gate", "must be an object when present")
        else:
            if not _is_uint(lg.get("quest")):
                f.err("handshake.last_gate.quest", "must be an unsigned integer")
            if lg.get("mode") not in GATE_MODES:
                f.err("handshake.last_gate.mode", "expected depart, join or midjoin")
            if lg.get("verdict") not in VERDICTS:
                f.err("handshake.last_gate.verdict", "expected OK, DEGRADE or BLOCK")
            if not _is_uint(lg.get("peers")):
                f.err("handshake.last_gate.peers", "must be an unsigned integer")
            if not isinstance(lg.get("timed_out"), bool):
                f.err("handshake.last_gate.timed_out", "must be a boolean")
            if not isinstance(lg.get("summary"), str):
                f.err("handshake.last_gate.summary", "must be a string")


def validate(doc):
    """Validate a parsed compatibility.json document. Returns Findings (errors + warnings)."""
    f = Findings()
    if not isinstance(doc, dict):
        f.err("$", "report root must be a JSON object")
        return f
    if doc.get("format") != COMPAT_FORMAT:
        f.err("format", "expected %r, got %r" % (COMPAT_FORMAT, doc.get("format")))
    schema = doc.get("schema")
    if not _is_int(schema):
        f.err("schema", "missing or not an integer")
        return f
    if schema not in SUPPORTED_SCHEMAS:
        f.err("schema", "unsupported schema %r (this tool understands 1 and 2)" % (schema,))
        return f
    if schema == 1:
        required = SCHEMA1_KEYS
    else:
        required = SCHEMA2_KEYS
    for k in required:
        if k not in doc:
            f.err(k, "required top-level key is missing")
    known = set(SCHEMA2_KEYS)
    for k in doc:
        if k not in known:
            f.warn(k, "unknown top-level key (ignored)")
    if schema == 2:
        present = [k for k in SCHEMA2_ORDER if k in doc]
        actual = [k for k in doc if k in SCHEMA2_ORDER]
        if present != actual:
            f.warn("$", "top-level keys are not in the documented deterministic order")
    if not isinstance(doc.get("launcher"), str):
        f.err("launcher", "must be a string")
    if not isinstance(doc.get("platform"), str):
        f.err("platform", "must be a string")
    elif doc["platform"] not in PLATFORMS:
        f.warn("platform", "unexpected platform %r" % (doc["platform"],))
    if not isinstance(doc.get("game"), str):
        f.err("game", "must be a string")
    if not _is_uint(doc.get("api")):
        f.err("api", "must be an unsigned integer")
    if not _is_uint(doc.get("native_abi")):
        f.err("native_abi", "must be an unsigned integer")
    if not isinstance(doc.get("hook_stats"), bool):
        f.err("hook_stats", "must be a boolean")
    cap_by_id = _validate_host(f, doc, schema)
    _validate_modules(f, doc, schema, cap_by_id)
    _validate_registrations(f, doc)
    _validate_claims(f, doc)
    _validate_conflicts(f, doc)
    if schema == 2:
        _validate_hook_order(f, doc)
        _validate_identity(f, doc, schema)
        _validate_resources(f, doc, schema)
        _validate_formats(f, doc, schema)
        _validate_handshake(f, doc, schema)
    return f


# --------------------------------------------------------------------------------------------------------------
# Summary
# --------------------------------------------------------------------------------------------------------------

def summarize(doc):
    """Return a deterministic, JSON-serializable summary of a report (best effort even with errors)."""
    if not isinstance(doc, dict):
        return {"valid_shape": False}
    out = {
        "format": doc.get("format"),
        "schema": doc.get("schema"),
        "launcher": doc.get("launcher"),
        "platform": doc.get("platform"),
        "game": doc.get("game"),
        "api": doc.get("api"),
        "native_abi": doc.get("native_abi"),
        "hook_stats": doc.get("hook_stats"),
    }
    host = doc.get("host")
    if isinstance(host, dict):
        caps = []
        for c in host.get("capabilities", []) if isinstance(host.get("capabilities"), list) else []:
            if isinstance(c, dict):
                caps.append({
                    "id": c.get("id"),
                    "name": CAPABILITY_NAMES.get(c.get("id"), "?"),
                    "supported": c.get("supported"),
                    "version": c.get("version"),
                    "flags": c.get("flags"),
                })
        out["host"] = {
            "platform": host.get("platform"),
            "game": host.get("game"),
            "api": host.get("api"),
            "native_abi": host.get("native_abi"),
            "abi_min": host.get("abi_min"),
            "abi_max": host.get("abi_max"),
            "effects": host.get("effects"),
            "capabilities": caps,
        }
    modules = []
    counts = {"loaded": 0, "disabled": 0, "failed": 0}
    if isinstance(doc.get("modules"), list):
        for m in doc["modules"]:
            if not isinstance(m, dict):
                continue
            st = m.get("state")
            if st in counts:
                counts[st] += 1
            caps2 = m.get("capabilities") if isinstance(m.get("capabilities"), dict) else {}
            ident = m.get("identity") if isinstance(m.get("identity"), dict) else {}
            reg = m.get("registration") if isinstance(m.get("registration"), dict) else {}
            modules.append({
                "id": m.get("id"),
                "version": m.get("version"),
                "kind": m.get("kind"),
                "state": st,
                "batch": m.get("batch"),
                "order": m.get("order"),
                "native_abi": m.get("native_abi"),
                "actual_abi": m.get("actual_abi"),
                "declared_abi": m.get("declared_abi"),
                "reason": m.get("reason"),
                "missing": caps2.get("missing"),
                "registration": reg or None,
                "claims": ident.get("claims"),
            })
    out["modules"] = {"total": len(modules), "loaded": counts["loaded"], "disabled": counts["disabled"],
                      "failed": counts["failed"], "rows": modules}
    reg = {}
    if isinstance(doc.get("registrations"), list):
        for r in doc["registrations"]:
            if isinstance(r, dict):
                k = str(r.get("kind"))
                reg[k] = reg.get(k, 0) + 1
    out["registrations"] = {"total": sum(reg.values()), "by_kind": dict(sorted(reg.items()))}
    cl = {}
    if isinstance(doc.get("claims"), list):
        for c in doc["claims"]:
            if isinstance(c, dict):
                k = str(c.get("type"))
                cl[k] = cl.get(k, 0) + 1
    out["claims"] = {"total": sum(cl.values()), "by_type": dict(sorted(cl.items()))}
    cf = {}
    if isinstance(doc.get("conflicts"), list):
        for c in doc["conflicts"]:
            if isinstance(c, dict):
                k = str(c.get("kind"))
                cf[k] = cf.get(k, 0) + 1
    out["conflicts"] = {"total": sum(cf.values()), "by_kind": dict(sorted(cf.items()))}
    if isinstance(doc.get("hook_order"), list):
        out["hook_order"] = {"total": len(doc["hook_order"])}
    ident = doc.get("identity")
    if isinstance(ident, dict):
        statuses = {}
        entries = ident.get("entries") if isinstance(ident.get("entries"), list) else []
        for e in entries:
            if isinstance(e, dict):
                s = str(e.get("status"))
                statuses[s] = statuses.get(s, 0) + 1
        out["identity"] = {
            "implemented": ident.get("implemented"),
            "mapping_version": ident.get("mapping_version"),
            "digest": ident.get("digest"),
            "entries": len(entries),
            "statuses": dict(sorted(statuses.items())),
            "conflicts": len(ident.get("conflicts")) if isinstance(ident.get("conflicts"), list) else None,
            "unresolved": len(ident.get("unresolved")) if isinstance(ident.get("unresolved"), list) else None,
        }
    if isinstance(doc.get("resources"), dict):
        out["resources"] = doc["resources"]
    if isinstance(doc.get("formats"), dict):
        out["formats"] = doc["formats"]
    hs = doc.get("handshake")
    if hs is None:
        out["handshake"] = None
    elif isinstance(hs, dict):
        out["handshake"] = {
            "enabled": hs.get("enabled"),
            "protocol": hs.get("protocol"),
            "instance": hs.get("instance"),
            "peers": hs.get("peers") if isinstance(hs.get("peers"), list) else [],
            "stats": hs.get("stats"),
            "last_gate": hs.get("last_gate"),
        }
    return out


# --------------------------------------------------------------------------------------------------------------
# Human-readable rendering
# --------------------------------------------------------------------------------------------------------------

def render(s, findings):
    lines = []
    header = "%s: schema %s" % (s.get("format"), s.get("schema"))
    status = "OK" if not findings.errors else "INVALID"
    lines.append("%s [%s]" % (header, status))
    lines.append("  launcher %s | platform %s | game %s | api %s | native_abi %s | hook_stats %s" % (
        s.get("launcher"), s.get("platform"), s.get("game"), s.get("api"), s.get("native_abi"),
        s.get("hook_stats")))
    host = s.get("host")
    if isinstance(host, dict):
        lines.append("  host: api %s | native_abi %s | views %s..%s | effects %s" % (
            host.get("api"), host.get("native_abi"), host.get("abi_min"), host.get("abi_max"),
            "yes" if host.get("effects") else "no"))
        for c in host.get("capabilities", []):
            lines.append("    capability 0x%04x %-18s supported=%s version=%s flags=%s" % (
                c.get("id") or 0, c.get("name") or "?", c.get("supported"), c.get("version"), c.get("flags")))
    mods = s.get("modules")
    if isinstance(mods, dict):
        lines.append("  modules: %d total (%d loaded, %d disabled, %d failed)" % (
            mods.get("total", 0), mods.get("loaded", 0), mods.get("disabled", 0), mods.get("failed", 0)))
        for m in mods.get("rows", []):
            extra = []
            if m.get("state") == "loaded":
                extra.append("order=%s" % m.get("order"))
                extra.append("abi=%s" % (m.get("native_abi") if m.get("kind") == "native" else "-"))
            if m.get("declared_abi"):
                extra.append("declared=%s..%s" % (m["declared_abi"].get("min"), m["declared_abi"].get("max")))
            if m.get("reason"):
                extra.append("reason=%s" % m.get("reason"))
            mi = m.get("missing")
            if isinstance(mi, list) and mi:
                extra.append("missing=" + ",".join(
                    "0x%04x@%s" % (x.get("id", 0), x.get("min")) for x in mi if isinstance(x, dict)))
            if m.get("claims") is not None:
                extra.append("claims=%s" % m.get("claims"))
            row = "    [%s] %-24s %-10s kind=%-6s batch=%s %s" % (
                m.get("state"), m.get("id"), m.get("version"), m.get("kind"), m.get("batch"),
                " ".join(extra))
            lines.append(row.rstrip())
    cf = s.get("conflicts")
    if isinstance(cf, dict):
        kinds = ", ".join("%s=%d" % (k, v) for k, v in cf.get("by_kind", {}).items()) or "none"
        lines.append("  conflicts: %d (%s)" % (cf.get("total", 0), kinds))
    regs = s.get("registrations")
    if isinstance(regs, dict):
        kinds = ", ".join("%s=%d" % (k, v) for k, v in regs.get("by_kind", {}).items()) or "none"
        lines.append("  registrations: %d (%s)" % (regs.get("total", 0), kinds))
    cl = s.get("claims")
    if isinstance(cl, dict):
        types = ", ".join("%s=%d" % (k, v) for k, v in cl.get("by_type", {}).items()) or "none"
        lines.append("  claims: %d (%s)" % (cl.get("total", 0), types))
    if isinstance(s.get("hook_order"), dict):
        lines.append("  hook_order: %d entries" % s["hook_order"].get("total", 0))
    ident = s.get("identity")
    if isinstance(ident, dict):
        st = ", ".join("%s=%d" % (k, v) for k, v in ident.get("statuses", {}).items()) or "none"
        lines.append("  identity: implemented=%s mapping_version=%s digest=%s" % (
            ident.get("implemented"), ident.get("mapping_version"), ident.get("digest")))
        lines.append("    entries=%s (%s) conflicts=%s unresolved=%s" % (
            ident.get("entries"), st, ident.get("conflicts"), ident.get("unresolved")))
    res = s.get("resources")
    if isinstance(res, dict):
        lines.append("  resources: claims=%s instances=%s stage_hooks=%s content_batches=%s guest_blocks=%s "
                     "effects_owners=%s" % (
                         res.get("claims"), res.get("instances"), res.get("stage_hooks"),
                         res.get("content_batches"), res.get("guest_blocks"),
                         len(res.get("effects_owners")) if isinstance(res.get("effects_owners"), list) else "?"))
    fmts = s.get("formats")
    if isinstance(fmts, dict):
        lines.append("  formats: content=%s wid=%s" % (fmts.get("content"), fmts.get("wid")))
    if "handshake" in s:
        hs = s.get("handshake")
        if hs is None:
            lines.append("  handshake: null")
        else:
            st = hs.get("stats") if isinstance(hs.get("stats"), dict) else {}
            lines.append("  handshake: enabled=%s protocol=%s instance=%s peers=%d stats(tx=%s rx=%s drops=%s "
                         "malformed=%s)" % (
                             hs.get("enabled"), hs.get("protocol"), hs.get("instance"),
                             len(hs.get("peers") or []), st.get("hello_tx"), st.get("hello_rx"),
                             st.get("drops"), st.get("malformed")))
            for p in hs.get("peers") or []:
                if not isinstance(p, dict):
                    continue
                f2 = p.get("formats") if isinstance(p.get("formats"), dict) else {}
                lines.append(("    peer %s instance=%s map v%s/%s abi %s (%s..%s) "
                              "formats c%s w%s s%s i%s lag=%s age=%sms") % (
                    p.get("ip"), p.get("instance"), p.get("mapping_version"), p.get("mapping_digest"),
                    p.get("abi_actual"), p.get("abi_min"), p.get("abi_max"), f2.get("content"), f2.get("wid"),
                    f2.get("save"), f2.get("icon"), p.get("lag_comp"), p.get("age_ms")))
            lg = hs.get("last_gate")
            if isinstance(lg, dict):
                lines.append("    last_gate: quest=%s mode=%s verdict=%s peers=%s timed_out=%s summary=%r" % (
                    lg.get("quest"), lg.get("mode"), lg.get("verdict"), lg.get("peers"), lg.get("timed_out"),
                    lg.get("summary")))
    if findings.warnings:
        lines.append("Warnings (%d):" % len(findings.warnings))
        lines.extend("  - " + w for w in findings.warnings)
    if findings.errors:
        lines.append("Errors (%d):" % len(findings.errors))
        lines.extend("  - " + e for e in findings.errors)
    return "\n".join(lines)


def main(argv=None):
    ap = argparse.ArgumentParser(description="Validate and display a Runtime Mods compatibility.json report.")
    ap.add_argument("path", nargs="?", default="compatibility.json",
                    help="path to compatibility.json, or - to read stdin (default: ./compatibility.json)")
    ap.add_argument("--json", action="store_true", help="print a deterministic JSON summary instead of text")
    ap.add_argument("--strict", action="store_true", help="treat warnings as errors (exit 1)")
    ap.add_argument("--quiet", action="store_true", help="with valid reports, print nothing (text mode)")
    args = ap.parse_args(argv)
    if args.path == "-":
        label = "<stdin>"
        try:
            raw = sys.stdin.read()
        except (OSError, UnicodeDecodeError) as e:
            print("rmod_compat: cannot read %s: %s" % (label, e), file=sys.stderr)
            return 2
    else:
        path = Path(args.path)
        label = str(path)
        try:
            raw = path.read_text(encoding="utf-8")
        except (OSError, UnicodeDecodeError) as e:
            print("rmod_compat: cannot read %s: %s" % (label, e), file=sys.stderr)
            return 2
    try:
        doc = json.loads(raw)
    except ValueError as e:
        print("rmod_compat: %s is not valid JSON: %s" % (label, e), file=sys.stderr)
        return 2
    findings = validate(doc)
    summary = summarize(doc)
    if args.json:
        out = {
            "path": label,
            "valid": not findings.errors and not (args.strict and findings.warnings),
            "errors": findings.errors,
            "warnings": findings.warnings,
            "summary": summary,
        }
        print(json.dumps(out, ensure_ascii=False, indent=2, sort_keys=False))
    elif not args.quiet or findings.errors or findings.warnings:
        print(render(summary, findings))
    if findings.errors or (args.strict and findings.warnings):
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
