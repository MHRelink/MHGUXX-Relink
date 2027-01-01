#!/usr/bin/env python3
"""Scaffold a new Runtime Mod (P3 / V18 authoring starter: lua / native / wasm).

Usage:
  rmod_new.py ID --kind lua|native|wasm [--abi 5|18 | --v18] [--dest DIR] [--name "Display Name"]

Creates DIR/ID/ with mod.ini, a working starter source, README and a build script (native/wasm), then runs
rmod_check on it (lua is ready to use; native/wasm must be built first: ./build.sh).
"""
from __future__ import annotations
import importlib.util
import os
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent.parent  # repo root
_spec = importlib.util.spec_from_file_location("rmod_check", Path(__file__).resolve().parent / "rmod_check.py")
rc = importlib.util.module_from_spec(_spec)
_spec.loader.exec_module(rc)


def _ini(mod_id: str, name: str, kind: str, extra: str = "", author: str = "", description: str = "") -> str:
    if kind == "lua":
        body = f"lua = main.lua\n"
    elif kind == "native":
        body = f"native = {mod_id}.so\n"
    else:
        body = f"wasm = {mod_id}.wasm\n"
    meta = (f"author = {author}\n" if author else "") + (f"description = {description}\n" if description else "")
    return f"[mod]\nid = {mod_id}\nname = {name}\nversion = 1.0.0\n{meta}kind = {kind}\napi = 1\ngame = 1.4.0\n{body}{extra}"


LUA_MAIN = """-- Starter Runtime Mod: an F1 toggle, a game.hit AROUND hook and a UI panel.
local enabled = true
rm.setting_bool{ id='enabled', page='mods', label='Mod enabled', help='Starter toggle', default=true }
local h, e = rm.hook('game.hit', rm.AROUND, 0, function(call)
    if not enabled then return rm.call_next(call) end
    rm.call_next(call)
    rm.call_set_result(call, rm.call_result(call) + 1)
end)
if not h then error(e) end
local p, pe = rm.ui_panel('Starter Mod', function()
    rm.ui_text('Hello from your mod!')
    enabled = rm.ui_checkbox('Enabled', enabled)
    if rm.ui_button('Notify') then rm.notify('Starter Mod', 'button clicked') end
end)
if not p then error(pe) end
rm.log('info', 'starter mod loaded')
"""

NATIVE_SRC = """// Starter native Runtime Mod (see runtime/mod_native.h; ABI v5).
#include <string.h>
#include "mod_native.h"

RM_NATIVE_EXPORT int rmod_init(const RmHostApi *api) {
    if (api->setting_bool(api, "enabled", "mods", "enabled", "Mod enabled", "Starter toggle", 1) < 1) return 1;
    api->log(api, 0, "starter native mod loaded");
    return 0;
}
"""

NATIVE_V18_SRC = """// Starter native Runtime Mod (Native ABI v18: capability_query, environment_get, lifecycle_register).
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "mod_native.h"

static const RmHostApi *g_api;
static const char *g_err;

static int query_cap(const RmHostApi *api, uint32_t cap_id, RmCapabilityQueryV1 *out) {
    memset(out, 0, sizeof *out);
    out->size = sizeof *out;
    out->version = RM_NATIVE_CAPABILITY_V1;
    out->capability_id = cap_id;
    return api->capability_query(api, out);
}

static void on_stage(const RmHostApi *api, void *user, int stage) {
    (void)user;
    if (!api || !api->log) return;
    if (stage == RM_STAGE_READY) api->log(api, 0, "__ID__: lifecycle ready");
    else if (stage == RM_STAGE_SHUTDOWN) api->log(api, 0, "__ID__: lifecycle shutdown");
}

RM_NATIVE_EXPORT uint32_t rmod_abi_min(void) { return 18; }
RM_NATIVE_EXPORT uint32_t rmod_abi_max(void) { return 18; }
RM_NATIVE_EXPORT const char *rmod_last_error(void) { return g_err ? g_err : "__ID__ init failed"; }

RM_NATIVE_EXPORT int rmod_init(const RmHostApi *api) {
    g_api = api;
    g_err = NULL;
    if (!api || api->version < 18 || api->size < sizeof(RmHostApi) ||
        !api->capability_query || !api->lifecycle_register || !api->environment_get) {
        g_err = "__ID__: requires Native ABI v18";
        return 1;
    }
    RmCapabilityQueryV1 cap;
    if (query_cap(api, RM_CAP_LIFECYCLE_V1, &cap) != 0 || !cap.supported) {
        g_err = "__ID__: core.lifecycle unavailable";
        return 2;
    }
    RmEnvironmentV1 env;
    memset(&env, 0, sizeof env);
    env.size = sizeof env;
    env.version = RM_NATIVE_ENVIRONMENT_V1;
    if (api->environment_get(api, &env) != 0 || env.mode != RM_ENV_CLIENT) {
        g_err = "__ID__: unsupported environment";
        return 3;
    }
    static const int stages[3] = {RM_STAGE_SETUP, RM_STAGE_READY, RM_STAGE_SHUTDOWN};
    for (int i = 0; i < 3; i++) {
        RmLifecycleOpsV1 reg;
        memset(&reg, 0, sizeof reg);
        reg.size = sizeof reg;
        reg.version = RM_NATIVE_LIFECYCLE_V1;
        reg.stage = (uint32_t)stages[i];
        reg.fn = on_stage;
        if (api->lifecycle_register(api, &reg) != 0) {
            g_err = "__ID__: lifecycle_register failed";
            return 4;
        }
    }
    if (api->setting_bool(api, "enabled", "mods", "enabled", "Mod enabled", "Starter toggle", 1) < 1) return 5;
    api->log(api, 0, "__ID__: native v18 starter loaded");
    return 0;
}

RM_NATIVE_EXPORT void rmod_shutdown(void) {
    if (g_api && g_api->log) g_api->log(g_api, 0, "__ID__: shutdown");
}
"""

WASM_SRC = """// Starter WASM Runtime Mod (freestanding wasm32; ABI in sdk/runtime-mod/wasm/rmod_wasm.h).
#include "rmod_wasm.h"
RM_EXPORT("on_hit") void on_hit(int call) {
    rm_call_next(call);
    rm_call_set_result(call, rm_call_result(call) + 1);
}
RM_EXPORT("rmod_init") int rmod_init(void) {
    if (rm_setting_bool(RM_STR("enabled"), RM_STR("mods"), RM_STR("enabled"), RM_STR("Mod enabled"), RM_STR("Starter toggle"), 1) < 1) return 1;
    if (rm_hook_add(RM_STR("game.hit"), RM_AROUND, 0, RM_STR("on_hit"), 0) < 1) return 2;
    rm_log(0, RM_STR("starter wasm mod loaded"));
    return 0;
}
"""

NATIVE_BUILD = """#!/bin/sh
# Build the native mod. RUNTIME_DIR defaults to the MHGUXX-Relink runtime/ directory.
set -eu
HERE=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
RUNTIME_DIR=${RUNTIME_DIR:-"$HERE/../../../runtime"}
${CC:-cc} -O2 -fPIC -shared -I"$RUNTIME_DIR" "$HERE/native.c" -o "$HERE/__ID__.so"
echo "built $HERE/__ID__.so"
"""

WASM_BUILD = """#!/bin/sh
# Build the WASM mod. RMOD_SDK defaults to the MHGUXX-Relink sdk/runtime-mod/wasm directory.
set -eu
HERE=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
RMOD_SDK=${RMOD_SDK:-"$HERE/../../../sdk/runtime-mod/wasm"}
${CC:-clang} --target=wasm32 -O2 -nostdlib -I"$RMOD_SDK" -Wl,--no-entry \
  -Wl,--export=rmod_init -Wl,--export=on_hit "$HERE/main.c" -o "$HERE/__ID__.wasm"
echo "built $HERE/__ID__.wasm"
"""

README = """# __NAME__

Generated by `rmod_new.py` (`__KIND__`).

- `mod.ini`: id `__ID__`, api 1, game 1.4.0.
- Put this trusted folder under `runtime_mods/`. Every platform auto-loads drop-in mods at startup; no `enabled.txt` edit is needed. Disable with `# off: __ID__` (or F1 -> Mods -> Runtime Mods).
- F1 -> Mods: settings row; F1 -> Mods -> Runtime Mods: management/conflicts.
- Check: `python3 sdk/runtime-mod/rmod_check.py <this folder>`.
- Pack: `python3 sdk/runtime-mod/rmod_pack.py pack <this folder> -o __ID__.rmod` (add `--ed25519-key` to sign).
"""


def main(argv: list[str]) -> int:
    if len(argv) < 3 or argv[1] in ("-h", "--help"):
        print(__doc__.strip()); return 0 if len(argv) >= 2 else 2
    mod_id = argv[1]
    kind = "lua"; dest = Path("."); name = None; author = ""; description = ""; abi = 5
    i = 2
    while i < len(argv):
        a = argv[i]
        if a == "--kind" and i + 1 < len(argv):
            kind = argv[i + 1]; i += 2
        elif a == "--dest" and i + 1 < len(argv):
            dest = Path(argv[i + 1]); i += 2
        elif a == "--name" and i + 1 < len(argv):
            name = argv[i + 1]; i += 2
        elif a == "--author" and i + 1 < len(argv):
            author = argv[i + 1]; i += 2
        elif a == "--description" and i + 1 < len(argv):
            description = argv[i + 1]; i += 2
        elif a == "--abi" and i + 1 < len(argv):
            try:
                abi = int(argv[i + 1])
            except ValueError:
                print(f"rmod_new: invalid --abi {argv[i + 1]}", file=sys.stderr); return 2
            i += 2
        elif a == "--v18":
            abi = 18; i += 1
        else:
            print(f"unknown argument {a}", file=sys.stderr); return 2
    if not rc.valid_mod_id(mod_id):
        print("rmod_new: id must be valid UTF-8 (<= 48 bytes, no '..', ASCII in [A-Za-z0-9._-])", file=sys.stderr); return 2
    if kind not in ("lua", "native", "wasm"):
        print("rmod_new: --kind lua|native|wasm", file=sys.stderr); return 2
    if abi not in (5, 18):
        print("rmod_new: --abi must be 5 or 18", file=sys.stderr); return 2
    if abi == 18 and kind != "native":
        print("rmod_new: --abi 18 / --v18 is only valid with --kind native", file=sys.stderr); return 2
    name = (name or mod_id.replace("-", " ").title())[:60]
    out = dest / mod_id
    if out.exists():
        print(f"rmod_new: {out} already exists", file=sys.stderr); return 1
    out.mkdir(parents=True)
    extra = ""
    if kind == "native" and abi == 18:
        extra = "native_abi_min = 18\nnative_abi_max = 18\nrequires_capabilities = 0x0001@1, 0x0002@1\n"
    (out / "mod.ini").write_text(_ini(mod_id, name, kind, extra=extra, author=author[:63], description=description[:255]), encoding="utf-8")
    (out / "README.md").write_text(README.replace("__NAME__", name).replace("__ID__", mod_id).replace("__KIND__", kind), encoding="utf-8")
    if kind == "lua":
        (out / "main.lua").write_text(LUA_MAIN, encoding="utf-8")
    elif kind == "native":
        src = NATIVE_V18_SRC.replace("__ID__", mod_id) if abi == 18 else NATIVE_SRC
        (out / "native.c").write_text(src, encoding="utf-8")
        b = out / "build.sh"; b.write_text(NATIVE_BUILD.replace("__ID__", mod_id), encoding="utf-8"); b.chmod(0o755)
    else:
        (out / "main.c").write_text(WASM_SRC, encoding="utf-8")
        b = out / "build.sh"; b.write_text(WASM_BUILD.replace("__ID__", mod_id), encoding="utf-8"); b.chmod(0o755)
    print(f"created {out} ({kind})")
    if kind == "lua":
        r = subprocess.run([sys.executable, str(ROOT / "sdk" / "runtime-mod" / "rmod_check.py"), str(out)], capture_output=True, text=True)
        print(r.stdout.strip())
        if r.returncode != 0:
            return 1
    else:
        print(f"next: (cd {out} && ./build.sh)   then rmod_check.py {out}")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
