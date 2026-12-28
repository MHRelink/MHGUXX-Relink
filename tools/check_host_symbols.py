#!/usr/bin/env python3
"""Guard the private host symbols that the Eden Browser 0.6.0 native tester mod resolves from mhguxx-relink.exe.

Eden Browser (external tester mod by another author, based on the Runtime Mods native API) walks the executable's COFF
symbol table instead of hard-coding offsets, so it keeps working when the host is relinked. It does require these
symbol names, their section kinds, and some structure sizes to stay stable. Run this on the Windows artifact:

    python tools/check_host_symbols.py build/mhguxx-relink.exe

It reproduces the checks in EdenBrowser-0.6.0 `source/symbols.h` for the documented symbol list and also checks that
the exported functions it resolves via GetProcAddress are present. Exit code 0 = compatible, 1 = a symbol changed.
"""
import struct
import sys

IMAGE_SCN_MEM_EXECUTE = 0x20000000
IMAGE_SCN_MEM_READ = 0x40000000
IMAGE_SCN_MEM_WRITE = 0x80000000
CODE = IMAGE_SCN_MEM_EXECUTE
DATA = IMAGE_SCN_MEM_WRITE
READ = IMAGE_SCN_MEM_READ

# name -> (required section flags, minimum byte size, kind). Mirrors EdenBrowser-0.6.0 source/symbols.h.
PUSH = "_ZN12_GLOBAL__N_14pushENS_4ViewERKNSt7__cxx1112basic_stringIcSt11char_traitsIcESaIcEEE"
SYMBOLS = {
    "found": (DATA, 1224 * 32, "net"),
    "nfound": (DATA, 4, "net"),
    "scan_rows": (DATA, 4, "net"),
    "g_nsrv": (DATA, 4, "net"),
    "g_srv": (DATA, 132 * 4, "net"),
    "g_ident": (DATA, 22 * 5, "net"),
    "S": (DATA, 432, "scan-cache"),
    "g_ops": (DATA, 8, "ui"),
    "g_ui_ops": (READ, 104, "ui"),
    PUSH: (CODE, 1, "text"),
    "live_ldn_lock": (DATA, 4, "config"),
    "live_ldn_server": (DATA, 256, "config"),
    "L": (DATA, 12, "net"),
    "g_jmu": (DATA, 8, "room"),
    "pthread_mutex_trylock": (CODE, 1, "room"),
    "pthread_mutex_unlock": (CODE, 1, "room"),
    "room_wanted": (DATA, 1, "room"),
    "room_start.hooked": (DATA, 1, "room"),
    "room_ldn_received": (CODE, 1, "room"),
    "room_proxy_received": (CODE, 1, "room"),
    "room_lost": (CODE, 1, "room"),
    "room_members_changed": (CODE, 1, "room"),
    "g_config": (DATA, 1, "config"),
}
EXPORTS = ["runtime_mods_init", "runtime_mods_frame", "runtime_mods_shutdown", "rm_native_call_origin", "rm_native_call_arm",
           "rm_ui_bind", "room_join", "room_leave", "room_connected", "room_set_hooks", "room_server",
           "rm_native_scene_atlas_v1", "rm_native_scene_submit_v1", "rm_native_hud_add", "rm_native_guest_call_ex", "rm_native_guest_call_fp_ex", "ryu_server_count", "g_config", "ldn_scan_snapshot",
           # native NVN/shader Runtime Mods (Anime Toon 10.x): they register HLE routes via these exports
           "hle_lookup_impl", "hle_register",
           "rm_native_guest_callback_add", "rm_native_call_f32_get", "rm_native_call_f32_set", "rm_native_call_f64_get", "rm_native_call_f64_set",
           "rm_native_panel_focus_v1", "rm_native_forge_v1", "rm_native_content_query_v1", "rm_native_content_claim_v1", "rm_native_content_meta_set_v1", "rm_native_instance_v1",
           "rm_native_forge_content_v1", "rm_native_register_content_v1", "rm_native_register_style_module_v1"]

EXPORTS.append("rm_native_hit_detail_v1")
EXPORTS.extend(["rm_native_magnet_spike_v1", "rm_native_magnet_spike_command_v1"])
EXPORTS.append("rm_native_monster_observation_v1")
EXPORTS.append("rm_native_ui_font_v1")
EXPORTS.append("rm_native_render_v1")
EXPORTS.append("rm_native_net_ldn_v1")
EXPORTS.append("rm_native_proxy_v1")
EXPORTS.append("rm_native_call_v1")
EXPORTS.append("rm_native_touch_button_v2")
EXPORTS.append("rm_native_touch_stream_v1")
EXPORTS.extend(["rm_native_monster_action_v1", "rm_native_monster_action_state_v1",
                "rm_native_monster_trace_v1", "rm_native_monster_world_v1", "rm_native_monster_combat_v1"])
EXPORTS += ["rm_native_guest_arena_stats", "rm_native_query_interface",
            "rm_native_shared_key_v1", "rm_native_catalog_v1", "rm_native_register_monsters_v1", "rm_native_register_monsters_v2", "rm_native_pcm_v1"]


class PE:
    def __init__(self, data):
        self.data = data
        self.pe = struct.unpack_from("<I", data, 0x3C)[0]
        if data[self.pe:self.pe + 4] != b"PE\0\0":
            raise ValueError("not a PE image")
        self.nsec = struct.unpack_from("<H", data, self.pe + 6)[0]
        optsz = struct.unpack_from("<H", data, self.pe + 20)[0]
        self.symoff = struct.unpack_from("<I", data, self.pe + 12)[0]
        self.nsyms = struct.unpack_from("<I", data, self.pe + 16)[0]
        opt = self.pe + 24
        self.size_of_image = struct.unpack_from("<I", data, opt + 56)[0]
        self.dirs = []
        for i in range(16):
            rva, size = struct.unpack_from("<II", data, opt + 112 + i * 8)
            self.dirs.append((rva, size))
        sh = opt + optsz
        self.sections = []
        for i in range(self.nsec):
            name = data[sh + i * 40:sh + i * 40 + 8].rstrip(b"\0").decode("latin1")
            vs, va, rs, ro = struct.unpack_from("<IIII", data, sh + i * 40 + 8)
            chars = struct.unpack_from("<I", data, sh + i * 40 + 36)[0]
            self.sections.append({"name": name, "vs": vs, "va": va, "rs": rs, "ro": ro, "chars": chars})
        self.strtab = self.symoff + self.nsyms * 18

    def section(self, idx):
        return self.sections[idx - 1] if 1 <= idx <= len(self.sections) else None

    def rva_to_off(self, rva):
        for s in self.sections:
            if s["va"] <= rva < s["va"] + max(s["vs"], s["rs"]):
                if rva - s["va"] < s["rs"]:
                    return s["ro"] + (rva - s["va"])
                return None
        return None

    def symbols(self, name):
        out = []
        i = 0
        while i < self.nsyms:
            off = self.symoff + i * 18
            if off + 18 > len(self.data):
                break
            n1 = struct.unpack_from("<I", self.data, off)[0]
            val, secnum, typ, storage, naux = struct.unpack_from("<IHHBB", self.data, off + 8)
            if n1 == 0:
                soff = struct.unpack_from("<I", self.data, off + 4)[0]
                if self.strtab + soff < len(self.data):
                    end = self.data.find(b"\0", self.strtab + soff)
                    nm = self.data[self.strtab + soff:end].decode("latin1")
                else:
                    nm = ""
            else:
                nm = self.data[off:off + 8].rstrip(b"\0").decode("latin1")
            i += 1 + naux
            if nm == name:
                out.append((val, secnum))
        return out

    def exports(self):
        rva, size = self.dirs[0]
        if not rva or not size:
            return {}
        off = self.rva_to_off(rva)
        if off is None:
            return {}
        nfunc, nnames, afunc, anames, aords = struct.unpack_from("<IIIII", self.data, off + 20)
        names = {}
        for i in range(nnames):
            nrva = struct.unpack_from("<I", self.data, self.rva_to_off(anames) + i * 4)[0]
            noff = self.rva_to_off(nrva)
            if noff is None:
                continue
            end = self.data.find(b"\0", noff)
            nm = self.data[noff:end].decode("latin1")
            ordv = struct.unpack_from("<H", self.data, self.rva_to_off(aords) + i * 2)[0]
            frva = struct.unpack_from("<I", self.data, self.rva_to_off(afunc) + ordv * 4)[0]
            names[nm] = frva
        return names


def main(argv):
    if len(argv) != 2:
        print(__doc__.strip(), file=sys.stderr)
        return 2
    data = open(argv[1], "rb").read()
    pe = PE(data)
    errors = []
    resolved = {}
    for name, (flags, size, kind) in SYMBOLS.items():
        cands = pe.symbols(name)
        matches = []
        for val, secnum in cands:
            sec = pe.section(secnum)
            if not sec or not (sec["chars"] & flags):
                continue
            if val + size > sec["vs"] or sec["va"] + val + size > pe.size_of_image:
                continue
            if name == "S":
                # symbols.h: only the RyuScanCache S has an initialized winpthreads mutex and empty fields.
                if not (sec["ro"] and val < sec["rs"]):
                    continue
                raw = data[sec["ro"] + val:sec["ro"] + val + 432]
                if len(raw) < 432 or raw[:8] != b"\xff" * 8 or any(raw[8:16]) or any(raw[16:32]):
                    continue
                # infos (offset 128) and count (offset 424) must be zero in the image
                if any(raw[128:136]) or any(raw[424:428]):
                    continue
            matches.append(sec["va"] + val)
        if len(matches) != 1:
            errors.append("%s: expected exactly 1 matching COFF symbol, found %d (%s)" % (name, len(matches), kind))
        else:
            resolved[name] = matches[0]
    exports = pe.exports()
    for nm in EXPORTS:
        if nm not in exports:
            errors.append("missing export: %s" % nm)
    if errors:
        for e in errors:
            print("host-symbols: FAIL " + e, file=sys.stderr)
        print("host-symbols: %d/%d symbols, %d/%d exports OK" % (len(resolved), len(SYMBOLS),
              len(EXPORTS) - sum(1 for e in errors if e.startswith("missing export")), len(EXPORTS)))
        return 1
    print("host-symbols: %d/%d COFF symbols + %d/%d exports OK (Eden Browser 0.6.0 compatible)"
          % (len(resolved), len(SYMBOLS), len(EXPORTS), len(EXPORTS)))
    for name in ("S", "g_ui_ops", "g_ops", "found", "scan_rows", "g_config", "rm_ui_bind"):
        if name in resolved:
            print("  %-20s 0x%x" % (name, resolved[name]))
        elif name in exports:
            print("  %-20s 0x%x (export)" % (name, exports[name]))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
