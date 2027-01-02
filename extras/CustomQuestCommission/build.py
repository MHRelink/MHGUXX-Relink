"""build.py — Build CustomQuestCommission DLL, static library, tests, and reference providers."""
import os
import pathlib
import shutil
import subprocess
import sys

ROOT = pathlib.Path(__file__).resolve().parent
REPO_ROOT = ROOT.parent.parent
BUILD = ROOT / "build"
INC = ROOT / "include"
RELINK_RT = REPO_ROOT / "runtime"
CGH_INC = REPO_ROOT / "extras" / "CustomGatheringHub" / "include"


def find_tool(name_candidates, extra_dirs):
    for d in extra_dirs:
        if not d:
            continue
        p = pathlib.Path(d)
        if not p.exists():
            continue
        for name in name_candidates:
            candidate = p / name
            if candidate.exists():
                return candidate
    for name in name_candidates:
        found = shutil.which(name)
        if found:
            return pathlib.Path(found)
    return None


def resolve_toolchain():
    extra_dirs = [
        os.environ.get("LLVM_MINGW_BIN"),
        r"F:\MHGUMOD\tools\llvm-mingw-20261202-ucrt-x86_64\bin",
        r"F:\MHGUMOD\_relink-build\msys64\ucrt64\bin",
        r"C:\msys64\ucrt64\bin",
    ]
    cxx = find_tool(["clang++.exe", "g++.exe", "clang++", "g++"], extra_dirs)
    ar = find_tool(["llvm-ar.exe", "ar.exe", "llvm-ar", "ar"], extra_dirs)
    objdump = find_tool(["llvm-objdump.exe", "objdump.exe", "llvm-objdump", "objdump"], extra_dirs)
    if not cxx or not ar:
        print("ERROR: Could not locate C++17 compiler (clang++/g++) or archiver (llvm-ar/ar).")
        raise SystemExit(1)
    return cxx, ar, objdump


CORE_SOURCES = [
    ROOT / "src" / "Core" / "Types.cpp",
    ROOT / "src" / "Core" / "ProviderRegistry.cpp",
    ROOT / "src" / "Core" / "EventDispatcher.cpp",
    ROOT / "src" / "Core" / "SaveAdapter.cpp",
    ROOT / "src" / "Core" / "RelinkQuestBridge.cpp",
    ROOT / "src" / "Core" / "QuestCommissionManager.cpp",
    ROOT / "src" / "Core" / "CApi.cpp",
    ROOT / "src" / "Quest" / "QuestRegistry.cpp",
    ROOT / "src" / "Quest" / "QuestLifecycle.cpp",
    ROOT / "src" / "Commission" / "CommissionRegistry.cpp",
    ROOT / "src" / "Commission" / "CommissionLifecycle.cpp",
    ROOT / "src" / "Commission" / "ProgressTracker.cpp",
    ROOT / "src" / "Progression" / "ProgressionReward.cpp",
    ROOT / "src" / "Integration" / "VillageHubIntegration.cpp",
]


def run(cmd):
    print("+", " ".join(str(x) for x in cmd), flush=True)
    p = subprocess.run([str(x) for x in cmd], stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    out = p.stdout.decode("utf-8", errors="replace")
    if out.strip():
        print(out.strip())
    if p.returncode != 0:
        raise SystemExit(p.returncode)
    return out


def main():
    cxx, ar, objdump = resolve_toolchain()
    print(f"Using compiler: {cxx}")
    print(f"Using archiver: {ar}")
    if objdump:
        print(f"Using objdump : {objdump}")

    BUILD.mkdir(parents=True, exist_ok=True)
    common = [
        "-std=c++17",
        "-O2",
        "-Wall",
        "-Wextra",
        f"-I{INC}",
        f"-I{RELINK_RT}",
        f"-I{CGH_INC}",
    ]

    # 1. Build Runtime Mod DLL
    dll = BUILD / "custom_quest_commission.dll"
    run([
        cxx,
        "-shared",
        "-DCQC_BUILD_DLL",
        *common,
        "-o",
        dll,
        *CORE_SOURCES,
        "-static-libgcc",
        "-static-libstdc++",
    ])

    # 2. Build static library for direct C++ linking
    obj_dir = BUILD / "obj"
    obj_dir.mkdir(parents=True, exist_ok=True)
    objs = []
    for src in CORE_SOURCES:
        obj = obj_dir / (src.stem + ".o")
        run([cxx, "-c", "-DCQC_STATIC", *common, "-o", obj, src])
        objs.append(obj)
    lib = BUILD / "libcustom_quest_commission.a"
    if lib.exists():
        lib.unlink()
    run([ar, "rcs", lib, *objs])

    # 3. Verify required DLL exports
    required = [
        "rmod_init",
        "rmod_shutdown",
        "rmod_last_error",
        "rmod_abi_min",
        "rmod_abi_max",
        "cqc_get_api_v1",
    ]
    if objdump:
        exports_out = run([objdump, "-p", dll])
        missing = [sym for sym in required if sym not in exports_out]
        if missing:
            print("ERROR: Missing required DLL exports:", missing)
            raise SystemExit(1)
        print("Verified DLL exports:", ", ".join(required))

    # 4. Build & run unit/integration/ABI/DLL compatibility tests
    test_exe = BUILD / "test_custom_quest_commission.exe"
    run([
        cxx,
        "-DCQC_STATIC",
        *common,
        "-o",
        test_exe,
        ROOT / "tests" / "test_main.cpp",
        lib,
        "-static-libgcc",
        "-static-libstdc++",
    ])
    run([test_exe, str(dll)])

    # 5. Build & run Reference Provider A (Village Quest)
    ex_a = BUILD / "example_provider_a_village_quest.exe"
    run([
        cxx,
        "-DCQC_STATIC",
        *common,
        "-o",
        ex_a,
        ROOT / "examples" / "provider_a_village_quest" / "main.cpp",
        lib,
        "-static-libgcc",
        "-static-libstdc++",
    ])
    run([ex_a])

    # 6. Build & run Reference Provider B (NPC Commission Chain + Restart Recovery)
    ex_b = BUILD / "example_provider_b_npc_commission.exe"
    run([
        cxx,
        "-DCQC_STATIC",
        *common,
        "-o",
        ex_b,
        ROOT / "examples" / "provider_b_npc_commission" / "main.cpp",
        lib,
        "-static-libgcc",
        "-static-libstdc++",
    ])
    run([ex_b])

    print("\nALL BUILD & TEST STEPS PASSED.")


if __name__ == "__main__":
    main()
