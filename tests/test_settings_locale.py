"""Check host UI translation coverage without game files or external packages."""
import ast
from collections import Counter
from pathlib import Path
import re
import struct
import unittest

ROOT = Path(__file__).resolve().parents[1]
LITERAL = r'"(?:\\.|[^"\\])*"'
PAIR = re.compile(r'\{\s*' + LITERAL + r'\s*,\s*' + LITERAL + r'\s*\}')
# (language code, function/table, file, own name in the Language list, sample (key, expected) or None)
LOCALE_FILES = (
    ("ja", "settings_text_ja", "runtime/settings_locale_ja.h", "日本語"),
    ("fr", "settings_text_fr", "runtime/settings_locale_fr.h", "Français"),
    ("de", "settings_text_de", "runtime/settings_locale_de.h", "Deutsch"),
    ("ru", "settings_text_ru", "runtime/settings_locale_ru.h", "Русский"),
    ("zh_hant", "settings_text_zh_hant", "runtime/settings_locale_zh_hant.h", "繁體中文"),
    ("zh_meme", "settings_text_zh_meme", "runtime/settings_locale_zh_meme.h", "梗体中文"),
    ("zh_classical", "settings_text_zh_classical", "runtime/settings_locale_zh_classical.h", "文言文"),
)
SAMPLE = {"zh": ("Misc", "杂项"), "ko": ("Misc", "기타")}
# Thai is a complete table: every English key (including the long help paragraphs) has a Thai entry.


def literals(text):
    return [ast.literal_eval(value) for value in re.findall(LITERAL, text)]


def catalog_table(text, marker):
    """The (key, text) pairs of one C table: from its declaration to the closing brace of its initialiser."""
    start = text.index(marker)
    end = text.index('\n    };', start)
    return [tuple(literals(value)) for value in PAIR.findall(text[start:end])]


def font_chars(path):
    """The characters an OpenType font maps (its cmap's Unicode subtables, formats 4 and 12)."""
    data = path.read_bytes()
    u16 = lambda o: struct.unpack_from('>H', data, o)[0]
    u32 = lambda o: struct.unpack_from('>I', data, o)[0]
    tables = {data[12 + 16 * i:16 + 16 * i]: u32(20 + 16 * i) for i in range(u16(4))}
    cmap, chars = tables[b'cmap'], set()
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


class SettingsLocaleTest(unittest.TestCase):
    def __init__(self, *args, **kwargs):
        super().__init__(*args, **kwargs)
        self.catalog = (ROOT / "runtime/settings_locale.h").read_text(encoding="utf-8")
        self.es = catalog_table(self.catalog, 'messages[] = {')
        self.zh = catalog_table(self.catalog, 'settings_text_zh')
        self.ko = catalog_table(self.catalog, 'settings_text_ko')
        self.new = {code: (Path(ROOT / path).read_text(encoding="utf-8"), func, name)
                    for code, func, path, name in LOCALE_FILES}
        self.th_text = (ROOT / "runtime/settings_locale_th.h").read_text(encoding="utf-8")
        self.th = catalog_table(self.th_text, "settings_text_th")

    def test_fonts_have_the_tables(self):
        """The release's CJK font (a subset: tools/subset_cjk_font.py) has every non-Latin-1 character the menu's
        translations use (Chinese, Korean, Japanese, Russian, and the extra punctuation of French/German), the
        Language list's own names, and the symbols cheats and mods name buttons with."""
        font = font_chars(ROOT / "extras/mhguxx-relink-cjk.otf")
        thai_font = font_chars(ROOT / "extras/fonts/NotoSansThai-Regular.ttf")
        tables = [("中文", self.zh), ("한국어", self.ko), ("ไทย", self.th)]
        for _code, (text, func, name) in self.new.items():
            tables.append((name, catalog_table(text, func)))
        tables.append(("Español", self.es))
        for name, table in tables:
            used = {c for _, text in table for c in text if ord(c) > 0xFF} | {c for c in name if ord(c) > 0xFF}
            missing = {c for c in used
                       if ord(c) not in (thai_font if 0x0E00 <= ord(c) <= 0x0E7F else font)}
            self.assertFalse(missing, f"Not in the bundled fonts (extras/mhguxx-relink-cjk.otf / "
                                      f"extras/fonts/NotoSansThai-Regular.ttf): {''.join(sorted(missing))}")
        for name in ("中文", "한국어", "日本語", "Français", "Deutsch", "Русский", "繁體中文", "梗体中文", "文言文"):
            self.assertFalse([c for c in name if ord(c) > 0xFF and ord(c) not in font], name)
        self.assertFalse([c for c in "ไทย" if ord(c) not in thai_font])
        # the desktop cloud panel's labels/help are hard-coded Chinese, not in the locale tables
        cloud_panel = (ROOT / "runtime/cloud_panel.cpp").read_text(encoding="utf-8")
        cloud_used = {c for c in cloud_panel if ord(c) > 0xFF}
        cloud_missing = {c for c in cloud_used if ord(c) not in font}
        self.assertFalse(cloud_missing, f"Not in extras/mhguxx-relink-cjk.otf (cloud panel): {''.join(sorted(cloud_missing))}")
        symbols = "↑↓←→↖↗↘↙△○□▲▼◀▶●■◆①②③★☆♪「」ぁあアカ"
        self.assertFalse([c for c in symbols if ord(c) not in font])

    def test_catalog_and_visible_labels(self):
        pairs = self.es
        keys = [en for en, _ in pairs]
        self.assertTrue(pairs)
        self.assertFalse([key for key, count in Counter(keys).items() if count > 1])
        self.assertTrue(all(en.strip() and es.strip() for en, es in pairs))
        self.assertNotIn(chr(0xfffd), self.catalog)
        translations = dict(pairs)
        self.assertEqual(translations["Misc"], "Varios")
        self.assertEqual(translations["Hunter"], "Cazador")
        self.assertEqual(translations["Reset this tab"], "Restablecer esta pestaña")

        spec = re.compile(r'%[-+ #0]*\d*(?:\.\d+)?[a-zA-Z%]')

        def check_table(label, table, sample=None, exact_keys=False):
            table_keys = [en for en, _ in table]
            self.assertTrue(table, label)
            self.assertFalse([key for key, count in Counter(table_keys).items() if count > 1], f"{label}: duplicate keys")
            self.assertTrue(all(en.strip() and text.strip() for en, text in table), f"{label}: empty value")
            if exact_keys:
                self.assertEqual(table_keys, keys, f"{label}: keys differ from the full English list/order")
            else:
                self.assertFalse(set(keys) - set(table_keys), f"No {label} for: {sorted(set(keys) - set(table_keys))}")
            bad_spec = [en for en, text in table if spec.findall(en) != spec.findall(text)]
            self.assertFalse(bad_spec, f"{label}: format specifiers differ: {bad_spec[:5]}")
            values = dict(table)
            if sample:
                self.assertEqual(values[sample[0]], sample[1], f"{label}: {sample[0]}")

        check_table("Spanish", self.es, exact_keys=True)
        check_table("Chinese", self.zh, SAMPLE["zh"])
        check_table("Korean", self.ko, SAMPLE["ko"])
        # zh/ko must cover every key (they were the complete tables before; ES now also matches)
        self.assertEqual(set(keys), set(en for en, _ in self.zh), "Chinese does not cover all keys")
        self.assertEqual(set(keys), set(en for en, _ in self.ko), "Korean does not cover all keys")
        for code, (text, func, name) in self.new.items():
            self.assertNotIn(chr(0xfffd), text, f"{code}: replacement character")
            table = catalog_table(text, func)
            check_table(name, table, exact_keys=True)
            values = dict(table)
            self.assertNotEqual(values.get("Misc"), "Misc", f"{name}: not translated?")
            self.assertNotEqual(values.get("Reset this tab"), "Reset this tab", f"{name}: not translated?")
            self.assertNotEqual(values.get("Default"), "Default", f"{name}: not translated?")

        # Thai: complete table — every English key in order, format specifiers kept, no CJK leaked.
        self.assertNotIn(chr(0xfffd), self.th_text)
        th_keys = [en for en, _ in self.th]
        self.assertFalse([key for key, count in Counter(th_keys).items() if count > 1], "Thai: duplicate keys")
        self.assertEqual(th_keys, keys, "Thai: keys differ from the full English list/order")
        for en, text in self.th:
            self.assertTrue(text.strip(), f"Thai: empty value for {en!r}")
            self.assertEqual(spec.findall(en), spec.findall(text), f"Thai: format specifiers differ for {en!r}")
            self.assertFalse(any('\u4e00' <= c <= '\u9fff' or '\u3040' <= c <= '\u30ff' for c in text),
                             f"Thai: CJK characters in {text!r}")
            self.assertFalse(any(ord(c) > 0xFF and not 0x0E00 <= ord(c) <= 0x0E7F for c in text),
                             f"Thai: non-Thai non-ASCII characters in {text!r}")
        th_values = dict(self.th)
        self.assertEqual(th_values.get("Language"), "ภาษา")
        self.assertEqual(th_values.get("SETTINGS"), "การตั้งค่า")
        self.assertEqual(th_values.get("Save"), "บันทึก")
        # Fallbacks in settings_text(): Traditional/Meme Chinese fall back to Simplified Chinese; every table to English.
        dispatch = self.catalog[self.catalog.index("static inline const char *settings_text(int language"):]
        for needle in ("settings_text_zh_hant(english)", "settings_text_zh_meme(english)", "settings_text_zh_classical(english)", "settings_text_th(english)"):
            self.assertIn(needle, dispatch)

        source = (ROOT / "runtime/settings_panel.cpp").read_text(encoding="utf-8")
        source = re.sub(r'//[^\n]*|/\*.*?\*/', '', source, flags=re.S)
        # INI keys looked up in the settings table (ini("Mode"), lo("FPS")...) are not shown
        source = re.sub(r'\b(?:ini|cold|lo|hi)\(' + LITERAL + r'\)', '', source)
        # nor is a C linkage specification (extern "C" ...)
        source = re.sub(r'\bextern\s+"C"', '', source)
        unchanged = {"English", "Español", "中文", "한국어", "日本語", "Français", "Deutsch", "Русский",
                     "Chinese", "Korean", "Japanese", "French", "German", "Russian",
                     "Traditional Chinese", "Meme Chinese", "Classical Chinese", "Thai",
                     "Forge-Mod", "Runtime-Mod",
                     "Xbox", "Switch", "PlayStation", "HMOS", "FSR", "MSAA", "FXAA", "Discord",
                     "Settings##main", "Settings##dropdown", "Settings##bind",
                     "A", "B", "X", "Y", "L", "R", "ZL", "ZR",
                     "Default: ",
                     "MHGU Player", "MHGU_HOME", "MHGU_SAVE_DIR"}  # (language names, platform names, Switch buttons, help prefix, room name, env vars)
        visible = {text for text in literals(source) if text and
                   (text[0].isupper() or " " in text) and any(c.isalpha() for c in text) and
                   not re.fullmatch(r'(?:\w+@\d+,\d+ ?)+', text)}  # (not a bottom screen panel list: "map@0,0 target@0,2")
        self.assertFalse(visible - set(keys) - unchanged,
                         f"Untranslated UI labels: {sorted(visible - set(keys) - unchanged)}")

        # the Game actions screen's labels (runtime/actions.c: an action's and a merged row's)
        actions = (ROOT / "runtime/actions.c").read_text(encoding="utf-8")
        labels = [ast.literal_eval(m.group(1)) for m in re.finditer(
            r'\{"\w+",\s*ACT_VIEW_\w+,[^"]*?(' + LITERAL + r')', actions)]
        labels += [ast.literal_eval(m.group(1)) for m in re.finditer(
            r'\{"\w+",\s*(' + LITERAL + r'),\s*\d,\s*ACT_', actions)]
        self.assertGreater(len(labels), 80)
        self.assertFalse(set(labels) - set(keys), f"Untranslated action labels: {sorted(set(labels) - set(keys))}")
        for group in ("Hunt and town", "Menus"):
            self.assertIn(group, keys)

        # notices on screen (runtime/net/ldn.c, runtime/hle/autojoin.c: UI_TEXT("..."))
        notices = literals(" ".join(re.findall(r'UI_TEXT\((' + LITERAL + r')\)', "".join(
            (ROOT / f).read_text(encoding="utf-8") for f in ("runtime/net/ldn.c", "runtime/hle/autojoin.c", "runtime/hle/hubak.c", "runtime/hle/questkick.c")))))
        self.assertTrue(notices)
        self.assertFalse(set(notices) - set(keys), f"Untranslated notices: {sorted(set(notices) - set(keys))}")

        # why Reload mods is refused (runtime/forge.c forge_reload_blocked, shown by the settings menu)
        forge = (ROOT / "runtime/forge.c").read_text(encoding="utf-8")
        refusals = literals(re.search(r'const char \*forge_reload_blocked\(void\) \{.*?\n\}', forge, re.S).group(0))
        self.assertEqual(len(refusals), 2)
        self.assertFalse(set(refusals) - set(keys), f"Untranslated refusals: {sorted(set(refusals) - set(keys))}")

        errors = (ROOT / "runtime/config_store.c").read_text(encoding="utf-8")
        messages = [literals(value)[-1] for value in re.findall(
            r'fail\([^;]*?' + LITERAL + r'\)', errors)]
        # the settings table's messages (runtime/config.c g_settings)
        table = (ROOT / "runtime/config.c").read_text(encoding="utf-8")
        messages += [literals(value)[0] for value in re.findall(r'#define ERR_\w+ +(' + LITERAL + ')', table)]
        self.assertTrue(messages)
        self.assertFalse(set(messages) - set(keys))


if __name__ == "__main__":
    unittest.main()
