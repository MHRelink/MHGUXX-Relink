#!/usr/bin/env python3
"""Compare two same-ABI Android hosts built with EFFEKSEER=0 and 1 (no device or game files)."""
import argparse
import re
import subprocess
from pathlib import Path

from check_host_symbols import EFFECTS_EXPORTS


def inspect(readelf, path):
    report = subprocess.check_output(
        [readelf, "--wide", "--file-header", "--program-headers", "--dynamic", "--dyn-syms", str(path)],
        encoding="utf-8",
    )
    machine = re.search(r"Machine:\s+([^\n]+)", report)
    loads = [int(row.split()[-1], 16) for row in report.splitlines() if row.lstrip().startswith("LOAD ")]
    needed = set(re.findall(r"\(NEEDED\).*?\[(.*?)\]", report))
    if not machine or not loads or min(loads) < 16384:
        raise ValueError(f"{path}: expected 16 KiB aligned ELF load segments")
    symbols = {}
    for line in report.splitlines():
        fields = line.split()
        if len(fields) < 8 or not fields[0].endswith(":") or not fields[0][:-1].isdigit():
            continue
        kind, binding, visibility, section, name = fields[3:8]
        if section == "UND":
            if re.match(r"vk[A-Z]", name):
                raise ValueError(f"{path}: imported Vulkan command {name}")
        elif binding in ("GLOBAL", "WEAK") and visibility in ("DEFAULT", "PROTECTED"):
            symbols[name] = kind
    if not needed or symbols.get("SDL_main") != "FUNC":
        raise ValueError(f"{path}: expected Android libmain.so")
    return machine[1].strip(), needed, symbols


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("stock", type=Path)
    parser.add_argument("enabled", type=Path)
    parser.add_argument("--readelf", default="llvm-readelf", help="NDK llvm-readelf executable")
    args = parser.parse_args()
    arch, deps, before = inspect(args.readelf, args.stock)
    after_arch, after_deps, after = inspect(args.readelf, args.enabled)
    if arch != after_arch:
        parser.error(f"ABI mismatch: {arch} vs {after_arch}")
    if deps != after_deps or {"libvulkan.so", "libc++_shared.so"} & after_deps:
        parser.error(f"unexpected shared dependencies: {sorted(deps)} -> {sorted(after_deps)}")
    if EFFECTS_EXPORTS & before.keys():
        parser.error("stock host already exports playback symbols")
    expected = {**before, **dict.fromkeys(EFFECTS_EXPORTS, "FUNC")}
    if expected != after:
        mismatch = sorted(s for s in expected.keys() | after.keys() if expected.get(s) != after.get(s))
        parser.error(f"unexpected changes to dynamic exports: {mismatch[:20]}")
    print(f"{arch}: {len(before)} original exports + {len(EFFECTS_EXPORTS)} playback functions, "
          f"{len(deps)} unchanged dependencies, 16 KiB alignment")


if __name__ == "__main__":
    main()
