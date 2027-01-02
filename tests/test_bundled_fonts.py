"""Checks the bundled host/mod UI fonts and their packaging (pure Python, no fontTools needed)."""
import hashlib
import re
import struct
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
FONTS = {
    "extras/fonts/JetBrainsMapleMono-Regular.ttf": "b9cf7294ca847f94f9d02c78b0efc1a7ac1c7ee498c195b6970fcdbba26d1f0b",
    "extras/fonts/NotoEmoji-Regular.ttf": "41e75495bcde337078522e70c49e304df62f0caf905432c5b72ef95d632f44a7",
    "extras/mhguxx-relink-cjk.otf": "05f93a8ee3e2bc25ea9c5b2350dda0bc45669d9f42ec8de179a0836f9f800922",
    "extras/fonts/NotoSansThai-Regular.ttf": "61cf814eec46b294d6ea4401ac295d0cecd5207bd2331dcc5a15e7301d30ee44",
}
LICENSES = {
    "extras/fonts/LICENSE-JetBrainsMapleMono.txt": ("JetBrains Mono Project Authors", "Maple Mono Project Authors", "Space Time"),
    "extras/fonts/LICENSE-NotoEmoji.txt": ("Google LLC",),
    "extras/fonts/LICENSE-NotoSansThai.txt": ("Noto Project Authors",),
}


def font_chars(path):
    """Code points mapped by a font's cmap (formats 4 and 12; same reader as test_settings_locale.py)."""
    data = path.read_bytes()
    u16 = lambda o: struct.unpack_from(">H", data, o)[0]
    u32 = lambda o: struct.unpack_from(">I", data, o)[0]
    tables = {data[12 + 16 * i:16 + 16 * i]: u32(20 + 16 * i) for i in range(u16(4))}
    cmap, chars = tables[b"cmap"], set()
    for i in range(u16(cmap + 2)):
        sub = cmap + u32(cmap + 8 + 8 * i)
        if u16(sub) == 4:
            n = u16(sub + 6) // 2
            ends, starts = sub + 14, sub + 16 + 2 * n
            deltas, offsets = starts + 2 * n, starts + 4 * n
            for s in range(n):
                for c in range(u16(starts + 2 * s), u16(ends + 2 * s) + 1):
                    if c == 0xFFFF:
                        continue
                    ro = u16(offsets + 2 * s)
                    glyph = c + u16(deltas + 2 * s) if not ro else u16(offsets + 2 * s + ro + 2 * (c - u16(starts + 2 * s)))
                    if glyph & 0xFFFF:
                        chars.add(c)
        elif u16(sub) == 12:
            for g in range(u32(sub + 12)):
                chars.update(range(u32(sub + 16 + 12 * g), u32(sub + 20 + 12 * g) + 1))
    return chars


class BundledFontsTest(unittest.TestCase):
    def test_fonts_present_and_exact(self):
        for rel, sha in FONTS.items():
            p = ROOT / rel
            self.assertTrue(p.is_file(), f"{rel} is missing")
            self.assertEqual(hashlib.sha256(p.read_bytes()).hexdigest(), sha, f"{rel} changed; update hashes/notices")

    def test_licenses(self):
        for rel, holders in LICENSES.items():
            text = (ROOT / rel).read_text(encoding="utf-8")
            self.assertIn("SIL Open Font License", text, rel)
            self.assertIn("Version 1.1", text, rel)
            for holder in holders:
                self.assertIn(holder, text, rel)
        notices = (ROOT / "THIRD_PARTY_NOTICES").read_text(encoding="utf-8")
        for needle in ("JetBrains Maple Mono", "Noto Emoji", "Noto Color Emoji", "Noto Sans Thai", "SIL Open Font License"):
            if needle not in notices:
                self.fail(f"THIRD_PARTY_NOTICES lacks {needle}")

    def test_primary_font_coverage(self):
        jb = font_chars(ROOT / "extras/fonts/JetBrainsMapleMono-Regular.ttf")
        # Latin, CJK (Chinese/Japanese), Cyrillic, arrows, geometric shapes, Nerd Font icon, warning symbol.
        for cp in (0x41, 0x4E2D, 0x65E5, 0x0420, 0x2192, 0x25B3, 0xE0B0, 0x26A0):
            if cp not in jb: self.fail(f"JetBrains Maple Mono lacks U+{cp:04X}")

    def test_emoji_font_coverage(self):
        emoji = font_chars(ROOT / "extras/fonts/NotoEmoji-Regular.ttf")
        # BMP symbols plus the BMP PUA aliases that patched ImTextCharFromUtf8 maps supplementary emoji to.
        for cp in (0x2728, 0x2764, 0x2B50, 0xFE0F, 0x200D, 0xE600, 0xE44D, 0xE680, 0xE3AE):
            if cp not in emoji: self.fail(f"Noto Emoji lacks U+{cp:04X}")
        imgui = (ROOT / "third_party/cimgui/imgui/imgui.cpp").read_text(encoding="utf-8")
        self.assertIn("relink_emoji", imgui)
        self.assertIn("0x1F000u", imgui)
        self.assertIn("0xE000u", imgui)
        self.assertTrue((ROOT / "tools/remap_emoji_font.py").is_file())
        self.assertNotIn("-DIMGUI_USE_WCHAR32", (ROOT / "Makefile").read_text(encoding="utf-8"))
        # The bundled UI font + CJK fallback + emoji are enough for every non-ASCII character in the translations.
        cjk = font_chars(ROOT / "extras/mhguxx-relink-cjk.otf")
        thai = font_chars(ROOT / "extras/fonts/NotoSansThai-Regular.ttf")
        have = font_chars(ROOT / "extras/fonts/JetBrainsMapleMono-Regular.ttf") | cjk | emoji | thai
        self.assertIn(0x0E01, thai)  # (ก) the Thai font covers the Thai block for settings_text_th
        catalog = (ROOT / "runtime/settings_locale.h").read_text(encoding="utf-8")
        tables = ["runtime/settings_locale_ja.h", "runtime/settings_locale_fr.h", "runtime/settings_locale_de.h",
                  "runtime/settings_locale_ru.h", "runtime/settings_locale_zh_hant.h",
                  "runtime/settings_locale_zh_meme.h", "runtime/settings_locale_zh_classical.h",
                  "runtime/settings_locale_th.h"]
        texts = [catalog] + [(ROOT / t).read_text(encoding="utf-8") for t in tables]
        used = {ord(c) for text in texts for c in text if ord(c) > 0xFF}
        missing = sorted(c for c in used if c not in have)
        self.assertFalse(missing, "fonts lack translation characters: " + "".join(chr(c) for c in missing))

    def test_host_wiring(self):
        overlay = (ROOT / "runtime/overlay.cpp").read_text(encoding="utf-8")
        for needle in ("JetBrainsMapleMono-Regular.ttf", "NotoEmoji-Regular.ttf", "mhguxx-relink-cjk.otf",
                       "NotoSansThai-Regular.ttf", "g_ui_jetbrains", "g_ui_emoji", "g_ui_thai"):
            if needle not in overlay:
                self.fail(f"overlay.cpp lacks {needle}")
        mk = (ROOT / "Makefile").read_text(encoding="utf-8")
        self.assertIn("BUNDLED_FONTS := mhguxx-relink-cjk.otf JetBrainsMapleMono-Regular.ttf NotoEmoji-Regular.ttf NotoSansThai-Regular.ttf", mk)
        self.assertIn("BUNDLED_FONT_SRC", mk)
        self.assertIn("//#define IMGUI_USE_WCHAR32", (ROOT / "third_party/cimgui/imgui/imconfig.h").read_text(encoding="utf-8"))
        self.assertIn("JetBrainsMapleMono-Regular.ttf", (ROOT / "tools/dist.py").read_text(encoding="utf-8"))
        self.assertIn("BUNDLED_FONT_SRC", (ROOT / "android/apk.mk").read_text(encoding="utf-8"))
        self.assertIn("OFL-JetBrainsMapleMono.txt", mk)
        self.assertIn("OFL-NotoEmoji.txt", mk)
        self.assertIn("OFL-NotoSansThai.txt", mk)
        # OHOS launcher copies the same bundled fonts from rawfile.
        ohos = (ROOT / "ohos/mhgu-hap/entry/src/main/ets/pages/Index.ets").read_text(encoding="utf-8")
        for needle in ("JetBrainsMapleMono-Regular.ttf", "NotoEmoji-Regular.ttf", "mhguxx-relink-cjk.otf",
                       "NotoSansThai-Regular.ttf"):
            if needle not in ohos:
                self.fail(f"OHOS Index.ets lacks {needle}")

    def test_mod_font_api_wiring(self):
        for rel, needles in {
            "runtime/runtime_mod.h": ("RM_UI_FONT_MAX", "RmUiFontOps", "rm_ui_font_bind"),
            "runtime/runtime_mod_lua.c": ('"ui_font"', '"ui_font_raw"', '"ui_font_use"'),
            "sdk/runtime-mod/wasm/rmod_wasm.h": ('rm_ui_font"', "rm_ui_font_builtin", "rm_ui_font_memory", "rm_ui_font_use"),
            "runtime/runtime_mod_wasm.c": ('"rm_ui_font"', '"rm_ui_font_builtin"', '"rm_ui_font_memory"', '"rm_ui_font_use"'),
            "runtime/mod_native.h": ("RmNativeUiFontV1", "rm_native_ui_font"),
            "runtime/runtime_mod.c": ("rm_native_ui_font_v1", "rm_host_ui_font_load_builtin", "rm_host_ui_font_use"),
            "tools/check_host_symbols.py": ("rm_native_ui_font_v1",),
            "sdk/runtime-mod/rmod_check.py": ('"ui_font"', '"ui_font_raw"', '"ui_font_use"'),
            "sdk/runtime-mod/examples/ui-font/main.lua": ("rm.ui_font('@jetbrains'", "rm.ui_font_use"),
            "docs/RUNTIME-MODS-API.md": ("rm.ui_font", "rm_native_ui_font_v1", "rm_ui_font"),
        }.items():
            text = (ROOT / rel).read_text(encoding="utf-8")
            for needle in needles:
                if needle not in text:
                    self.fail(f"{rel} lacks {needle}")


if __name__ == "__main__":
    unittest.main()
