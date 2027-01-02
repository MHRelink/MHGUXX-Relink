#!/usr/bin/env python3
"""List installed Runtime Mods: manifest metadata, dependencies/conflicts/advisories, load order and problems.

Usage:
  rmod_list.py [--json] [--check] [MOD_ROOT ...]

MOD_ROOT is a `runtime_mods`-style folder (each subfolder with mod.ini is a mod), or a single mod folder. Defaults to
`runtime_mods` in the current directory. Every installed mod is loadable by default (drop-in auto-load on all
platforms); `enabled.txt` is optional: plain lines only keep order, `# off: <id>` disables a mod, and stale entries for
deleted folders are ignored (same convention as the runtime).

Manifest tiers follow the loader: `[dependencies]` (hard required), `[optional_dependencies]` (optional; absent is fine,
present must match), `[conflicts]` (hard conflict), `[recommends]` / `[suggests]` / `[soft_conflicts]` (advisory only, never
fail a load), and `[mod] provides = a, b` aliases (exact mod id first, otherwise every matching provider). Aliases are
resolved in dependency/conflict/advisory checks, load order and cycle detection.

Output (human):
  installed mods with name/version/kind/author/description/metadata/provides, status per dependency/conflict/advisory
  entry, actual load order (required -> optional -> after/before, independent mods in directory order), hard problems
  and advisory warnings.

Output (--json): format 1 object with `mods`, `order`, `problems`, `warnings`, `enabled_file`, `roots` for launchers /
tooling. `problems` are hard errors (manifest errors, missing/disabled/version-mismatched hard dependencies, active
hard conflicts, cycles); `warnings` are advisory-tier findings (recommends/suggests targets missing/disabled/invalid or
version-mismatched, active soft conflicts) and do not fail `--check`.
Exit status: 0 list generated (or --check with no hard problems; advisory warnings do not fail), 1 --check found hard
problems, 2 usage/I/O.
"""
from __future__ import annotations
import argparse
import importlib.util
import json
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
_spec = importlib.util.spec_from_file_location("rmod_check", HERE / "rmod_check.py")
rc = importlib.util.module_from_spec(_spec)
_spec.loader.exec_module(rc)

KIND_LABEL = {"required": "requires", "optional": "optional", "conflict": "conflicts",
              "recommends": "recommends", "suggests": "suggests", "soft_conflicts": "soft-conflicts"}


def read_enabled(root: Path) -> dict[str, bool] | None:
    """None when the root has no enabled.txt (auto/all); otherwise id -> enabled."""
    p = root / "enabled.txt"
    if not p.is_file():
        return None
    out: dict[str, bool] = {}
    try:
        text = p.read_text(encoding="utf-8", errors="replace")
    except OSError:
        return {}
    for line in text.splitlines():
        s = line.strip()
        if not s or s.startswith("#") and not s.startswith("# off: "):
            continue
        off = s.startswith("# off: ")
        if off:
            s = s[7:].strip()
        # inline comment: '#'/';' after whitespace
        for i, ch in enumerate(s):
            if ch in "#;" and (i == 0 or s[i - 1].isspace()):
                s = s[:i]
                break
        s = s.strip()
        if s:
            out[s] = not off
    return out


def discover(roots: list[Path]) -> list[tuple[Path, Path]]:
    """(root, mod_dir) pairs in deterministic order."""
    out: list[tuple[Path, Path]] = []
    for root in roots:
        if (root / "mod.ini").is_file():
            out.append((root.parent, root))
        elif root.is_dir():
            for d in sorted(root.iterdir(), key=lambda p: p.name):
                if d.is_dir() and (d / "mod.ini").is_file():
                    out.append((root, d))
    return out


def manifest_mod(mod_dir: Path, root: Path, enabled: dict[str, bool] | None) -> dict:
    dir_name = mod_dir.name
    entry: dict = {
        "id": dir_name, "directory": str(mod_dir), "name": dir_name, "version": "", "author": "",
        "description": "", "homepage": "", "license": "", "kind": "lua", "api": "1", "game": "",
        "enabled": None if enabled is None else bool(enabled.get(dir_name, True)),  # unlisted => auto-enabled
        "environment": "client",
        "native_abi": None,
        "capabilities": {"required": [], "optional": []},
        "provides": [],
        "requires": [], "optional": [], "conflicts": [],
        "recommends": [], "suggests": [], "soft_conflicts": [],
        "load_order": {"after": [], "before": []},
        "issues": [], "warnings": [],
    }
    try:
        text = (mod_dir / "mod.ini").read_text(encoding="utf-8")
        secs, probs = rc.parse_ini_sections(text)
    except (OSError, UnicodeDecodeError) as e:
        entry["issues"].append(f"mod.ini: {e}")
        return entry
    mf = secs.get("mod", {})
    for key in ("id", "name", "version", "author", "description", "homepage", "license", "kind", "api", "game"):
        if key in mf and key != "id":
            entry[key] = mf[key]
    if mf.get("id"):
        entry["id"] = mf["id"]
    if enabled is not None:
        # Match by logical id first (supports Chinese/UTF-8 folder != id), falling back to folder name.
        if entry["id"] in enabled:
            entry["enabled"] = bool(enabled[entry["id"]])
        else:
            entry["enabled"] = bool(enabled.get(dir_name, True))
    if "environment" in mf and mf["environment"]:
        entry["environment"] = mf["environment"]
    if "native_abi_min" in mf or "native_abi_max" in mf:
        entry["native_abi"] = {
            "min": mf.get("native_abi_min", ""),
            "max": mf.get("native_abi_max", ""),
        }
    if "requires_capabilities" in mf:
        entry["capabilities"]["required"] = rc.parse_provides(mf.get("requires_capabilities", ""))
    if "optional_capabilities" in mf:
        entry["capabilities"]["optional"] = rc.parse_provides(mf.get("optional_capabilities", ""))
    # `[mod] provides` aliases use the same validation/filtering as the checker/runtime (valid, unique, not own id).
    entry["provides"] = rc._valid_provides(mf, entry["id"])
    for secname, field in (("dependencies", "requires"), ("optional_dependencies", "optional"),
                           ("conflicts", "conflicts"), ("recommends", "recommends"),
                           ("suggests", "suggests"), ("soft_conflicts", "soft_conflicts")):
        for dep_id, rng in secs.get(secname, {}).items():
            entry[field].append({"id": dep_id, "range": rng})
    lo = secs.get("load_order", {})
    for key in ("after", "before"):
        if key in lo:
            entry["load_order"][key] = rc._split_order(lo[key])
    errors, warnings = rc.check_mod(mod_dir)
    entry["issues"] = list(dict.fromkeys(probs + errors))
    entry["warnings"] = list(warnings)
    return entry


def analyse(roots: list[Path]) -> dict:
    pairs = discover(roots)
    enabled_files: dict[Path, dict[str, bool] | None] = {}
    for root, _md in pairs:
        if root not in enabled_files:
            enabled_files[root] = read_enabled(root)
    mods: list[dict] = []
    for root, md in pairs:
        mods.append(manifest_mod(md, root, enabled_files[root]))
    by_id: dict[str, dict] = {}
    for m in mods:
        if m["id"] in by_id:
            m["issues"].append(f"duplicate mod id '{m['id']}' (also at {by_id[m['id']]['directory']})")
        else:
            by_id[m["id"]] = m

    def explicit_off(m: dict) -> bool:
        return m["enabled"] is False

    def loadable(m: dict) -> bool:
        return not explicit_off(m) and not m["issues"]

    problems: list[str] = []
    warnings: list[str] = []
    for m in mods:
        for issue in m["issues"]:
            problems.append(f"{m['id']}: {issue}")

    # Alias resolution mirrors the loader over the "planned" set (enabled + loadable mods here): an exact planned
    # mod id wins; only when no exact planned id exists does a name resolve to every planned mod providing the
    # alias. `installed_targets` supplies diagnostics when no planned target resolves (disabled/invalid mods).
    planned_providers: dict[str, list[dict]] = {}
    for m in mods:
        if loadable(m):
            for alias in m["provides"]:
                planned_providers.setdefault(alias, []).append(m)

    def describe_targets(ts: list[dict]) -> str:
        return ", ".join(f"{t['id']} {t['version'] or '?'}" for t in ts)

    def resolve_targets(name: str, owner: dict, include_owner: bool = False) -> tuple[bool, list[dict]]:
        exact = by_id.get(name)
        if exact is not None and (include_owner or exact is not owner) and loadable(exact):
            return True, [exact]
        return False, [t for t in planned_providers.get(name, []) if include_owner or t is not owner]

    def installed_targets(name: str, owner: dict) -> tuple[bool, list[dict]]:
        exact = by_id.get(name)
        # A dependency named like the declaring mod itself is reported against that mod's own manifest state
        # (historically `invalid`/`disabled`); self-alias entries are handled as alias providers below.
        if exact is not None and (exact is not owner or name == owner["id"]):
            return True, [exact]
        return False, [t for t in mods if t is not owner and name in t["provides"]]

    def annotate_alias(dep: dict, targets: list[dict]) -> None:
        dep["alias"] = True
        dep["providers"] = [f"{t['id']} {t['version'] or '?'}" for t in targets]

    def installed_state(targets: list[dict]) -> str:
        if any(explicit_off(t) for t in targets):
            return "disabled"
        if any(t["issues"] for t in targets):
            return "invalid"
        return "missing"

    # Hard tiers: required / optional / conflicts. Exact targets keep the historical entry shape (id/range/status/
    # found); alias entries additionally carry `alias: true` and `providers`.
    for m in mods:
        for kind, field in (("required", "requires"), ("optional", "optional"), ("conflict", "conflicts")):
            for dep in m[field]:
                name, rng = dep["id"], dep["range"]
                exact, targets = resolve_targets(name, m)
                if kind == "conflict":
                    if exact:
                        tgt = targets[0]
                        if tgt["version"] and rc._version_in_range(tgt["version"], rng):
                            dep["status"] = "conflict"
                            problems.append(f"{m['id']}: conflicts with {tgt['id']} {tgt['version']} (range {rng})")
                        else:
                            dep["status"] = "clear"
                        continue
                    if targets:
                        annotate_alias(dep, targets)
                        matched = [t for t in targets if t["version"] and rc._version_in_range(t["version"], rng)]
                        if matched:
                            dep["status"] = "conflict"
                            problems.append(f"{m['id']}: conflicts with alias '{name}' (provider {describe_targets(matched)}, range {rng})")
                        else:
                            dep["status"] = "clear"
                        continue
                    exact_inst, installed = installed_targets(name, m)
                    if not exact_inst and installed:
                        annotate_alias(dep, installed)
                        dep["found"] = describe_targets(installed)
                    dep["status"] = "clear"
                    continue
                if kind == "required":
                    if exact:
                        tgt = targets[0]
                        dep["found"] = tgt["version"]
                        if tgt["version"] and rc._version_in_range(tgt["version"], rng):
                            dep["status"] = "ok"
                        else:
                            dep["status"] = "version-mismatch"
                            problems.append(f"{m['id']}: required dependency '{name}' needs {rng}, found {tgt['version'] or '?'}")
                        continue
                    if targets:
                        annotate_alias(dep, targets)
                        matched = [t for t in targets if t["version"] and rc._version_in_range(t["version"], rng)]
                        if matched:
                            dep["status"] = "ok"
                            dep["found"] = describe_targets(matched)
                        else:
                            dep["status"] = "version-mismatch"
                            dep["found"] = describe_targets(targets)
                            problems.append(f"{m['id']}: required dependency alias '{name}' needs {rng}, found {dep['found']}")
                        continue
                    exact_inst, installed = installed_targets(name, m)
                    if exact_inst:
                        tgt = installed[0]
                        dep["found"] = tgt["version"]
                        if explicit_off(tgt):
                            dep["status"] = "disabled"
                            problems.append(f"{m['id']}: required dependency '{name}' {rng} is disabled")
                        else:
                            dep["status"] = "invalid"
                            problems.append(f"{m['id']}: required dependency '{name}' {rng} has manifest errors")
                        continue
                    if installed:
                        annotate_alias(dep, installed)
                        dep["found"] = describe_targets(installed)
                        state = installed_state(installed)
                        dep["status"] = state
                        if state == "disabled":
                            problems.append(f"{m['id']}: required dependency alias '{name}' {rng} is disabled (provider: {dep['found']})")
                        else:
                            problems.append(f"{m['id']}: required dependency alias '{name}' {rng} has manifest errors (provider: {dep['found']})")
                        continue
                    dep["status"] = "missing"
                    problems.append(f"{m['id']}: required dependency '{name}' {rng} is not installed")
                    continue
                # optional: absent/disabled/invalid targets are fine; a present planned target must match the range.
                if exact:
                    tgt = targets[0]
                    dep["found"] = tgt["version"]
                    if tgt["version"] and rc._version_in_range(tgt["version"], rng):
                        dep["status"] = "ok"
                    else:
                        dep["status"] = "version-mismatch"
                        problems.append(f"{m['id']}: optional dependency '{name}' needs {rng}, found {tgt['version'] or '?'}")
                    continue
                if targets:
                    annotate_alias(dep, targets)
                    matched = [t for t in targets if t["version"] and rc._version_in_range(t["version"], rng)]
                    if matched:
                        dep["status"] = "ok"
                        dep["found"] = describe_targets(matched)
                    else:
                        dep["status"] = "version-mismatch"
                        dep["found"] = describe_targets(targets)
                        problems.append(f"{m['id']}: optional dependency alias '{name}' needs {rng}, found {dep['found']}")
                    continue
                exact_inst, installed = installed_targets(name, m)
                if exact_inst:
                    tgt = installed[0]
                    dep["found"] = tgt["version"]
                    dep["status"] = "disabled" if explicit_off(tgt) else "invalid"
                    continue
                if installed:
                    annotate_alias(dep, installed)
                    dep["found"] = describe_targets(installed)
                    dep["status"] = installed_state(installed)
                    continue
                dep["status"] = "absent"

        # Advisory tiers: recommends / suggests / soft_conflicts. Never fail a load; findings go to `warnings`
        # (and `--check` does not fail for them). Statuses still describe the resolved target state.
        for kind, field in (("recommends", "recommends"), ("suggests", "suggests"), ("soft_conflicts", "soft_conflicts")):
            suffix = "hint; advisory only; load continues" if kind == "suggests" else "advisory only; load continues"
            for dep in m[field]:
                name, rng = dep["id"], dep["range"]
                # Advisory evaluation matches the loader's post-init pass, which includes the declaring mod itself
                # in the target scan (self-references are flagged by rmod_check; hard tiers exclude self above).
                exact, targets = resolve_targets(name, m, include_owner=True)
                if kind == "soft_conflicts":
                    if exact:
                        tgt = targets[0]
                        if tgt["version"] and rc._version_in_range(tgt["version"], rng):
                            dep["status"] = "soft-conflict"
                            dep["found"] = tgt["version"]
                            warnings.append(f"{m['id']}: soft conflict with {tgt['id']} {tgt['version']} (range {rng}; {suffix})")
                        else:
                            dep["status"] = "clear"
                        continue
                    if targets:
                        annotate_alias(dep, targets)
                        matched = [t for t in targets if t["version"] and rc._version_in_range(t["version"], rng)]
                        if matched:
                            dep["status"] = "soft-conflict"
                            dep["found"] = describe_targets(matched)
                            warnings.append(f"{m['id']}: soft conflict with alias '{name}' (provider {describe_targets(matched)}, range {rng}; {suffix})")
                        else:
                            dep["status"] = "clear"
                        continue
                    exact_inst, installed = installed_targets(name, m)
                    if not exact_inst and installed:
                        annotate_alias(dep, installed)
                        dep["found"] = describe_targets(installed)
                    dep["status"] = "clear"
                    continue
                if exact:
                    tgt = targets[0]
                    dep["found"] = tgt["version"]
                    if tgt["version"] and rc._version_in_range(tgt["version"], rng):
                        dep["status"] = "ok"
                    else:
                        dep["status"] = "version-mismatch"
                        warnings.append(f"{m['id']}: {kind} '{name}' needs {rng}, found {tgt['version'] or '?'} ({suffix})")
                    continue
                if targets:
                    annotate_alias(dep, targets)
                    matched = [t for t in targets if t["version"] and rc._version_in_range(t["version"], rng)]
                    if matched:
                        dep["status"] = "ok"
                        dep["found"] = describe_targets(matched)
                    else:
                        dep["status"] = "version-mismatch"
                        dep["found"] = describe_targets(targets)
                        warnings.append(f"{m['id']}: {kind} alias '{name}' needs {rng}, found {dep['found']} ({suffix})")
                    continue
                exact_inst, installed = installed_targets(name, m)
                if exact_inst:
                    tgt = installed[0]
                    dep["found"] = tgt["version"]
                    if explicit_off(tgt):
                        dep["status"] = "disabled"
                        warnings.append(f"{m['id']}: {kind} '{name}' {rng} is disabled ({suffix})")
                    else:
                        dep["status"] = "invalid"
                        warnings.append(f"{m['id']}: {kind} '{name}' {rng} has manifest errors ({suffix})")
                    continue
                if installed:
                    annotate_alias(dep, installed)
                    dep["found"] = describe_targets(installed)
                    state = installed_state(installed)
                    dep["status"] = state
                    if state == "disabled":
                        warnings.append(f"{m['id']}: {kind} alias '{name}' {rng} is disabled (provider: {dep['found']}; {suffix})")
                    else:
                        warnings.append(f"{m['id']}: {kind} alias '{name}' {rng} has manifest errors (provider: {dep['found']}; {suffix})")
                    continue
                dep["status"] = "missing"
                warnings.append(f"{m['id']}: {kind} '{name}' {rng} is not installed ({suffix})")

    # Deterministic topological order over loadable mods, mirroring the loader's waiting rules:
    #  - required/optional: an exact target is waited for; otherwise wait until at least one range-matching alias
    #    provider is placed (OR group; non-matching providers are ignored, so a second provider cannot create a
    #    false cycle while another matching provider can load first);
    #  - after: wait for every resolved target (exact id or all alias providers);
    #  - before: every resolved target waits for the declaring mod;
    #  - advisory tiers (recommends/suggests/soft_conflicts) never affect ordering.
    nodes = [m for m in mods if loadable(m)]
    ids = [m["id"] for m in nodes]
    index = {mid: i for i, mid in enumerate(ids)}
    node_by_id = {m["id"]: m for m in nodes}
    node_providers: dict[str, list[dict]] = {}
    for m in nodes:
        for alias in m["provides"]:
            node_providers.setdefault(alias, []).append(m)
    and_prereq: dict[str, set[str]] = {mid: set() for mid in ids}
    or_groups: dict[str, list[set[str]]] = {mid: [] for mid in ids}
    constraints: list[tuple[str, str, str]] = []

    def add_edge(waiter: str, target: str, desc: str, kind: str = "and") -> None:
        if waiter == target or waiter not in index or target not in index:
            return
        if kind == "and":
            and_prereq[waiter].add(target)
        if (waiter, target, desc) not in constraints:
            constraints.append((waiter, target, desc))

    for m in nodes:
        mid = m["id"]
        for field, verb in (("requires", "requires"), ("optional", "optional")):
            for dep in m[field]:
                name, rng = dep["id"], dep["range"]
                exact = node_by_id.get(name)
                if exact is not None and exact is not m:
                    or_groups[mid].append({exact["id"]})
                    add_edge(mid, exact["id"], f"{mid} {verb} {exact['id']}", "or")
                else:
                    ts = [t for t in node_providers.get(name, [])
                          if t is not m and t["version"] and rc._version_in_range(t["version"], rng)]
                    if ts:
                        or_groups[mid].append({t["id"] for t in ts})
                        for t in ts:
                            add_edge(mid, t["id"], f"{mid} {verb} alias '{name}' -> {t['id']}", "or")
        for name in m["load_order"]["after"]:
            exact = node_by_id.get(name)
            if exact is not None and exact is not m:
                add_edge(mid, exact["id"], f"{mid} after {exact['id']}")
            else:
                for t in [t for t in node_providers.get(name, []) if t is not m]:
                    add_edge(mid, t["id"], f"{mid} after alias '{name}' -> {t['id']}")
        for name in m["load_order"]["before"]:
            exact = node_by_id.get(name)
            if exact is not None and exact is not m:
                add_edge(exact["id"], mid, f"{mid} before {exact['id']}")
            else:
                for t in [t for t in node_providers.get(name, []) if t is not m]:
                    add_edge(t["id"], mid, f"{mid} before alias '{name}' -> {t['id']}")

    order: list[str] = []
    remaining = set(ids)
    while remaining:
        placed = set(ids) - remaining
        ready = [mid for mid in ids if mid in remaining
                 and not (and_prereq[mid] & remaining)
                 and all(grp & placed for grp in or_groups[mid])]
        if not ready:
            cyc = sorted(remaining, key=lambda mid: index[mid])
            edges = [desc for (u, v, desc) in constraints if u in remaining and v in remaining]
            detail = f" ({'; '.join(edges)})" if edges else ""
            problems.append("dependency/load-order cycle among: " + ", ".join(cyc) + detail)
            order.extend(cyc)
            break
        pick = ready[0]
        order.append(pick)
        remaining.remove(pick)

    return {
        "format": 1,
        "generator": "rmod_list 1.0",
        "roots": [str(r) for r in roots],
        "enabled_file": {str(k): (None if v is None else True) for k, v in enabled_files.items()},
        "mods": mods,
        "order": order,
        "problems": problems,
        "warnings": warnings,
    }


def print_human(result: dict) -> None:
    mods = result["mods"]
    n_off = sum(1 for m in mods if m["enabled"] is False)
    print(f"Runtime Mods: {len(mods)} installed, {len(result['order'])} in load order"
          + (f", {n_off} disabled" if n_off else "")
          + (f" ({', '.join(result['roots'])})" if result["roots"] else ""))
    for m in mods:
        state = "disabled" if m["enabled"] is False else ("ready" if not m["issues"] else "invalid")
        meta = " ".join(x for x in (m["author"], f"({m['license']})" if m["license"] else "") if x)
        print(f"  [{state:8s}] {m['id']} {m['version'] or '?'} ({m['kind'] or '?'})"
              + (f" — {m['name']}" if m["name"] and m["name"] != m["id"] else "")
              + (f" — {meta}" if meta else ""))
        if m["description"]:
            print(f"             {m['description']}")
        if m["homepage"]:
            print(f"             {m['homepage']}")
        if m["provides"]:
            print(f"             provides: {', '.join(m['provides'])}")
        if m.get("environment") and m["environment"] != "client":
            print(f"             environment: {m['environment']}")
        if m.get("native_abi"):
            abi = m["native_abi"]
            print(f"             native_abi: {abi.get('min') or '?'}..{abi.get('max') or '?'}")
        caps = m.get("capabilities") or {}
        if caps.get("required"):
            print(f"             requires_capabilities: {', '.join(caps['required'])}")
        if caps.get("optional"):
            print(f"             optional_capabilities: {', '.join(caps['optional'])}")
        for kind, field in (("required", "requires"), ("optional", "optional"), ("conflict", "conflicts"),
                            ("recommends", "recommends"), ("suggests", "suggests"), ("soft_conflicts", "soft_conflicts")):
            for dep in m[field]:
                found = f" ({dep['found']})" if dep.get("found") else ""
                alias = " (alias)" if dep.get("alias") else ""
                print(f"             {KIND_LABEL[kind]} {dep['id']}{alias} {dep['range']}: {dep.get('status', '?')}{found}")
        for key in ("after", "before"):
            if m["load_order"][key]:
                print(f"             load_order {key}: {', '.join(m['load_order'][key])}")
    print("Load order: " + (" -> ".join(result["order"]) if result["order"] else "(none)"))
    if result["problems"]:
        print("Problems:")
        for p in result["problems"]:
            print(f"  - {p}")
    else:
        print("Problems: none")
    if result.get("warnings"):
        print("Warnings:")
        for w in result["warnings"]:
            print(f"  - {w}")


def main(argv: list[str] | None = None) -> int:
    ap = argparse.ArgumentParser(add_help=True, description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("roots", nargs="*", help="runtime_mods folder(s) or individual mod folders (default: runtime_mods)")
    ap.add_argument("--json", action="store_true", help="machine-readable mod list / dependency manifest")
    ap.add_argument("--check", action="store_true",
                    help="exit 1 if any hard problems (missing/disabled/mismatched hard deps, hard conflicts, cycles, "
                         "manifest errors); advisory warnings (recommends/suggests/soft conflicts) do not fail")
    a = ap.parse_args(argv)
    roots = [Path(r) for r in a.roots] or [Path("runtime_mods")]
    missing = [str(r) for r in roots if not r.exists()]
    if missing:
        print("rmod_list: not found: " + ", ".join(missing), file=sys.stderr)
        return 2
    try:
        result = analyse(roots)
    except OSError as e:
        print(f"rmod_list: {e}", file=sys.stderr)
        return 2
    if a.json:
        print(json.dumps(result, ensure_ascii=False, indent=2, sort_keys=True))
    else:
        print_human(result)
    return 1 if (a.check and result["problems"]) else 0


if __name__ == "__main__":
    sys.exit(main())
