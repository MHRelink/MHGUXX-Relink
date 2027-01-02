// Host test for runtime/touch_icons.c: style names, the control -> icon rules, the bundled SVGs (32 styles x 113
// icons) and NanoSVG rasterization (non-empty pixels, transparent corners, straight alpha). Plain C, no SDL, no game
// files. Run from the repo root (extras/touch-icons is found there; MHGU_TOUCH_ICON_DIR overrides):
//   gcc -std=c11 -O2 -Iruntime -Ithird_party/nanosvg tests/test_touch_icons.c runtime/touch_icons.c -lm -o /tmp/test_touch_icons
//   /tmp/test_touch_icons
#if !defined(_WIN32)
#define _POSIX_C_SOURCE 200809L
#endif

#include "touch.h"
#include "touch_icons.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(_WIN32)
static int env_set(const char *key, const char *value) { return _putenv_s(key, value); }
static int env_unset(const char *key) { return _putenv_s(key, ""); }
#else
static int env_set(const char *key, const char *value) { return setenv(key, value, 1); }
static int env_unset(const char *key) { return unsetenv(key); }
#endif

static int g_checks;

#define CHECK(cond)                                                                                 \
    do {                                                                                            \
        g_checks++;                                                                                 \
        if (!(cond)) {                                                                              \
            fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);                         \
            exit(1);                                                                                \
        }                                                                                           \
    } while (0)

// The 113 icons every style folder must hold: 37 basic, 54 weapons, 22 prowler.
static const char *const k_all_icons[] = {
    "anvil", "autorun", "b", "b-adept", "b-aerial", "b-striker",
    "b-valor", "capture", "dpad", "dpad-down", "dpad-left", "dpad-right",
    "dpad-up", "home", "l", "l3", "lock", "lock-on", "minus", "plus",
    "r", "r3", "stick-base", "stick-knob", "stick-left", "stick-right",
    "y", "zl", "zr", "a-bow", "a-cb", "a-db", "a-gather",
    "a-gl", "a-gs", "a-hammer", "a-hbg", "a-horn", "a-ig",
    "a-lance", "a-lbg", "a-ls", "a-sa", "a-sns", "r-bow",
    "r-cb", "r-db", "r-gl", "r-gs", "r-hammer", "r-hbg",
    "r-horn", "r-ig", "r-lance", "r-lbg", "r-ls", "r-sa",
    "r-sns", "rxa-draw", "x-adept", "x-aerial", "x-bow", "x-cb", "x-db", "x-draw", "x-gl", "x-gs",
    "x-hammer", "x-hbg", "x-horn", "x-ig", "x-lance", "x-lbg",
    "x-ls", "x-sa", "x-sns", "x-valor", "xa-bow", "xa-cb", "xa-db",
    "xa-gl", "xa-gs", "xa-hbg", "xa-horn", "xa-lance", "xa-lbg",
    "xa-ls", "xa-sa", "xa-sns", "nyan-a", "nyan-a-3", "nyan-a-beast",
    "nyan-a-gather", "nyan-b-air", "nyan-b-just", "nyan-r", "nyan-r-beast", "nyan-r-just",
    "nyan-x", "nyan-x-beast", "nyan-xa", "nyan-xa-beast", "nyan-y", "nyan-y-assist",
    "nyan-y-beast", "nyan-y-bomber", "nyan-y-charisma", "nyan-y-collect", "nyan-y-fight", "nyan-y-guard",
    "nyan-y-heal", "y-item", "y-valor",
};

// The 32 style folder names (set * 8 + look, see touch_icons.h).
static const char *const k_styles[TOUCH_ICON_STYLES] = {
    "white-official-01-bronze", "white-official-02-color", "white-official-03-bronze-nofire", "white-official-04-color-nofire",
    "white-official-05-flat-bronze", "white-official-06-flat-color", "white-official-07-flat-bronze-nofire", "white-official-08-flat-color-nofire",
    "white-hand-drawn-01-bronze", "white-hand-drawn-02-color", "white-hand-drawn-03-bronze-nofire", "white-hand-drawn-04-color-nofire",
    "white-hand-drawn-05-flat-bronze", "white-hand-drawn-06-flat-color", "white-hand-drawn-07-flat-bronze-nofire", "white-hand-drawn-08-flat-color-nofire",
    "official-01-bronze", "official-02-color", "official-03-bronze-nofire", "official-04-color-nofire",
    "official-05-flat-bronze", "official-06-flat-color", "official-07-flat-bronze-nofire", "official-08-flat-color-nofire",
    "hand-drawn-01-bronze", "hand-drawn-02-color", "hand-drawn-03-bronze-nofire", "hand-drawn-04-color-nofire",
    "hand-drawn-05-flat-bronze", "hand-drawn-06-flat-color", "hand-drawn-07-flat-bronze-nofire", "hand-drawn-08-flat-color-nofire",
};

// The icon each control resolves to for the given state, checked against the rules in touch_icons.h.
static void expect_icon(int ctl, int weapon, int style, bool drawn, const char *want) {
    TouchIconState state = { weapon, style, drawn };
    char out[64] = "?";
    bool ok = touch_icon_for_control(ctl, &state, out, sizeof out);
    g_checks++;
    if (!ok || strcmp(out, want) != 0) {
        fprintf(stderr, "FAIL: touch_icon_for_control(ctl=%d, weapon=%d, style=%d, drawn=%d): %s \"%s\", want \"%s\"\n",
                ctl, weapon, style, (int)drawn, ok ? "returned" : "returned false,", out, want);
        exit(1);
    }
}

// Same for a Prowler: weapon 14, support type (-1 unknown or 0..7), Beast state, drawn.
static void expect_prowler(int ctl, int ptype, bool beast, bool drawn, const char *want) {
    TouchIconState state = { 14, -1, drawn, ptype, beast };
    char out[64] = "?";
    bool ok = touch_icon_for_control(ctl, &state, out, sizeof out);
    g_checks++;
    if (!ok || strcmp(out, want) != 0) {
        fprintf(stderr, "FAIL: touch_icon_for_control(ctl=%d, prowler type=%d, beast=%d, drawn=%d): %s \"%s\", want \"%s\"\n",
                ctl, ptype, (int)beast, (int)drawn, ok ? "returned" : "returned false,", out, want);
        exit(1);
    }
}

static void expect_svg(const char *got, size_t got_size, const char *want, size_t size, const char *what) {
    g_checks++;
    if (!got || got_size != size || strcmp(got, want) != 0) {
        fprintf(stderr, "FAIL: %s: got \"%s\" (%zu), want \"%s\" (%zu)\n", what, got ? got : "(null)", got_size, want, size);
        exit(1);
    }
}

static void test_style_names(void) {
    CHECK(TOUCH_ICON_SETS == 4 && TOUCH_ICON_LOOKS == 8 && TOUCH_ICON_STYLES == 32);
    for (int s = 0; s < TOUCH_ICON_STYLES; s++) {
        const char *got = touch_icon_style_name(s);
        g_checks++;
        if (!got || strcmp(got, k_styles[s]) != 0) {
            fprintf(stderr, "FAIL: touch_icon_style_name(%d) = \"%s\", want \"%s\"\n", s, got ? got : "(null)", k_styles[s]);
            exit(1);
        }
    }
    CHECK(touch_icon_style_name(-1) == NULL);
    CHECK(touch_icon_style_name(TOUCH_ICON_STYLES) == NULL);
    CHECK(touch_icon_style_name(-123456) == NULL);
    CHECK(touch_icon_style_name(123456) == NULL);
}

static void test_control_rules(void) {
    static const char *const weapons[14] = {
        "gs", "sns", "hammer", "lance", "hbg", "lbg", "ls",
        "sa", "gl", "bow", "db", "horn", "ig", "cb",
    };
    static const char *const b_by_style[6] = { "b", "b-striker", "b-aerial", "b-adept", "b", "b-valor" };
    static const char *const x_by_style[6] = { NULL, NULL, "x-aerial", "x-adept", NULL, "x-valor" };
    static const struct { int ctl; const char *icon; } statics[] = {
        { TOUCH_CTL_STICK_L, "stick-base" }, { TOUCH_CTL_STICK_R, "stick-base" },
        { TOUCH_CTL_L, "l" }, { TOUCH_CTL_ZL, "zl" }, { TOUCH_CTL_ZR, "zr" },
        { TOUCH_CTL_PLUS, "plus" }, { TOUCH_CTL_MINUS, "minus" }, { TOUCH_CTL_DPAD, "dpad" },
        { TOUCH_CTL_L3, "l3" }, { TOUCH_CTL_R3, "r3" }, { TOUCH_CTL_AUTORUN, "autorun" },
        { TOUCH_CTL_HOME, "home" }, { TOUCH_CTL_CAPTURE, "capture" }, { TOUCH_CTL_ANVIL, "anvil" },
        { TOUCH_CTL_COMBO1, "stick-base" }, { TOUCH_CTL_COMBO6, "stick-base" },
        { TOUCH_CTL_RSTICK_TOGGLE, "stick-base" }, { TOUCH_CTL_DPAD_TOGGLE, "dpad" },
        { TOUCH_CTL_LOCK, "lock" }, { TOUCH_CTL_CHAT, "stick-base" },
    };
    char want[64];

    // Static controls don't depend on weapon, style or drawn.
    for (size_t i = 0; i < sizeof statics / sizeof statics[0]; i++) {
        expect_icon(statics[i].ctl, 0, 0, false, statics[i].icon);
        expect_icon(statics[i].ctl, 14, 5, true, statics[i].icon);
        expect_icon(statics[i].ctl, -1, -1, true, statics[i].icon);
    }

    // Each hunter weapon and style: the sheathed icons (a-gather / x-draw / y-item / plain b / r) and the drawn icons
    // (weapon A/X+A/R, style X, sheathe Y with Valor's y-valor, style B). Drawn is the complete weapon-out state.
    for (int w = 0; w < 14; w++) {
        for (int style = 0; style < 6; style++) {
            // sheathed: the pack's draw/sheathe-state icons, a plain roll and running
            expect_icon(TOUCH_CTL_A, w, style, false, "a-gather");
            expect_icon(TOUCH_CTL_X, w, style, false, "x-draw");
            expect_icon(TOUCH_CTL_XA, w, style, false, "rxa-draw");
            expect_icon(TOUCH_CTL_Y, w, style, false, "y-item");
            expect_icon(TOUCH_CTL_B, w, style, false, "b");
            expect_icon(TOUCH_CTL_R, w, style, false, "r");
            // drawn
            snprintf(want, sizeof want, "a-%s", weapons[w]);
            expect_icon(TOUCH_CTL_A, w, style, true, want);
            if (x_by_style[style])
                expect_icon(TOUCH_CTL_X, w, style, true, x_by_style[style]);
            else {
                snprintf(want, sizeof want, "x-%s", weapons[w]);
                expect_icon(TOUCH_CTL_X, w, style, true, want);
            }
            if (w == 2 || w == 12) {  // Hammer and Insect Glaive have no X+A: their X icon
                if (x_by_style[style])
                    expect_icon(TOUCH_CTL_XA, w, style, true, x_by_style[style]);
                else {
                    snprintf(want, sizeof want, "x-%s", weapons[w]);
                    expect_icon(TOUCH_CTL_XA, w, style, true, want);
                }
            } else {
                snprintf(want, sizeof want, "xa-%s", weapons[w]);
                expect_icon(TOUCH_CTL_XA, w, style, true, want);
            }
            expect_icon(TOUCH_CTL_Y, w, style, true, style == 5 ? "y-valor" : "y");
            expect_icon(TOUCH_CTL_B, w, style, true, b_by_style[style]);
            snprintf(want, sizeof want, "r-%s", weapons[w]);
            expect_icon(TOUCH_CTL_R, w, style, true, want);
        }
        // unknown style (-1, 6..): weapon state icons, plain b / x-<weapon> / y; sheathed still shows the state icons
        expect_icon(TOUCH_CTL_A, w, -1, false, "a-gather");
        expect_icon(TOUCH_CTL_X, w, -1, false, "x-draw");
        expect_icon(TOUCH_CTL_Y, w, -1, false, "y-item");
        expect_icon(TOUCH_CTL_B, w, -1, false, "b");
        snprintf(want, sizeof want, "a-%s", weapons[w]);
        expect_icon(TOUCH_CTL_A, w, -1, true, want);
        snprintf(want, sizeof want, "x-%s", weapons[w]);
        expect_icon(TOUCH_CTL_X, w, -1, true, want);
        if (w == 2 || w == 12) expect_icon(TOUCH_CTL_XA, w, -1, true, want);
        else {
            snprintf(want, sizeof want, "xa-%s", weapons[w]);
            expect_icon(TOUCH_CTL_XA, w, -1, true, want);
        }
        expect_icon(TOUCH_CTL_Y, w, -1, true, "y");
        expect_icon(TOUCH_CTL_B, w, -1, true, "b");
        snprintf(want, sizeof want, "r-%s", weapons[w]);
        expect_icon(TOUCH_CTL_R, w, -1, true, want);
    }

    // Prowler (weapon 14): generic nyan-* when the support type is unknown; style and drawn do not change them.
    for (int style = -1; style <= 5; style++) {
        expect_icon(TOUCH_CTL_A, 14, style, false, "nyan-a");
        expect_icon(TOUCH_CTL_X, 14, style, false, "nyan-x");
        expect_icon(TOUCH_CTL_XA, 14, style, true, "nyan-xa");
        expect_prowler(TOUCH_CTL_Y, -1, false, false, "nyan-y");
        expect_icon(TOUCH_CTL_B, 14, style, false, "nyan-b-air");
        expect_icon(TOUCH_CTL_R, 14, style, false, "nyan-r");
        expect_icon(TOUCH_CTL_R, 14, style, true, "nyan-r");
    }
    // Prowler support types (0 Charisma, 1 Fight, 2 Guard, 3 Assist, 4 Heal, 5 Bomber, 6 Collect, 7 Beast):
    //   Y: nyan-y-<type>; B: nyan-b-just for Bomber, else nyan-b-air; R: nyan-r-just for Guard, else nyan-r;
    //   A: nyan-a-3 for Assist/Heal/Collect; X/XA: the base nyan-x / nyan-xa (unless Beast state); A/X/XA/R in Beast state.
    static const char *const types[8] = { "charisma", "fight", "guard", "assist", "heal", "bomber", "collect", "beast" };
    for (int t = 0; t < 8; t++) {
        const bool beast = t == 7;
        snprintf(want, sizeof want, "nyan-y-%s", types[t]);
        expect_prowler(TOUCH_CTL_Y, t, false, false, want);
        expect_prowler(TOUCH_CTL_Y, t, beast, true, want);
        expect_prowler(TOUCH_CTL_B, t, false, false, t == 5 ? "nyan-b-just" : "nyan-b-air");
        expect_prowler(TOUCH_CTL_B, t, beast, true, t == 5 ? "nyan-b-just" : "nyan-b-air");
        expect_prowler(TOUCH_CTL_R, t, false, false, t == 2 ? "nyan-r-just" : "nyan-r");
        expect_prowler(TOUCH_CTL_A, t, false, false, t == 3 || t == 4 || t == 6 ? "nyan-a-3" : "nyan-a");
        expect_prowler(TOUCH_CTL_X, t, false, false, "nyan-x");
        expect_prowler(TOUCH_CTL_XA, t, false, false, "nyan-xa");
    }
    // Beast state only exists for the Beast cat (7): A/X/XA/R switch to the -beast icons; Y and B keep their type icons.
    expect_prowler(TOUCH_CTL_A, 7, true, false, "nyan-a-beast");
    expect_prowler(TOUCH_CTL_X, 7, true, false, "nyan-x-beast");
    expect_prowler(TOUCH_CTL_XA, 7, true, false, "nyan-xa-beast");
    expect_prowler(TOUCH_CTL_R, 7, true, false, "nyan-r-beast");
    expect_prowler(TOUCH_CTL_Y, 7, true, false, "nyan-y-beast");
    expect_prowler(TOUCH_CTL_B, 7, true, false, "nyan-b-air");
    // Beast state set on another cat is ignored.
    expect_prowler(TOUCH_CTL_A, 1, true, false, "nyan-a");
    expect_prowler(TOUCH_CTL_X, 1, true, false, "nyan-x");
    expect_prowler(TOUCH_CTL_R, 2, true, false, "nyan-r-just");
    // Out-of-range type values are unknown: generic nyan-* icons.
    expect_prowler(TOUCH_CTL_Y, -2, false, false, "nyan-y");
    expect_prowler(TOUCH_CTL_Y, 8, false, false, "nyan-y");
    expect_prowler(TOUCH_CTL_B, 9, false, false, "nyan-b-air");
    expect_prowler(TOUCH_CTL_R, 9, false, false, "nyan-r");
    for (int t = -1; t <= 8; t++) {
        if (t >= 0 && t <= 7) continue;
        expect_prowler(TOUCH_CTL_A, t, false, false, "nyan-a");
    }

    // Unknown weapon (-1, and anything outside the known range): Great Sword's A/X/X+A, Y, style's B, R sheathed.
    for (int w = -3; w <= 20; w++) {
        if (w >= 0 && w <= 14) continue;
        expect_icon(TOUCH_CTL_A, w, 0, false, "a-gs");
        expect_icon(TOUCH_CTL_X, w, 0, false, "x-gs");
        expect_icon(TOUCH_CTL_XA, w, 0, true, "x-gs");
        expect_icon(TOUCH_CTL_Y, w, 0, false, "y");
        expect_icon(TOUCH_CTL_R, w, 0, true, "r");
        expect_icon(TOUCH_CTL_R, w, 0, false, "r");
        for (int style = 0; style < 6; style++) expect_icon(TOUCH_CTL_B, w, style, false, b_by_style[style]);
    }

    // Unknown style (other than -1; only -1 is documented, the rest is the same fallback): B is the Guild b.
    expect_icon(TOUCH_CTL_B, 0, -1, true, "b");
    for (int style = 6; style <= 20; style++) {
        expect_icon(TOUCH_CTL_B, 0, style, true, "b");
        expect_icon(TOUCH_CTL_B, 14, style, false, "nyan-b-air");
    }

    // A NULL state is unknown: quiet, safe defaults.
    {
        char out[64] = "?";
        CHECK(touch_icon_for_control(TOUCH_CTL_A, NULL, out, sizeof out) && strcmp(out, "a-gs") == 0);
        CHECK(touch_icon_for_control(TOUCH_CTL_X, NULL, out, sizeof out) && strcmp(out, "x-gs") == 0);
        CHECK(touch_icon_for_control(TOUCH_CTL_XA, NULL, out, sizeof out) && strcmp(out, "x-gs") == 0);
        CHECK(touch_icon_for_control(TOUCH_CTL_Y, NULL, out, sizeof out) && strcmp(out, "y") == 0);
        CHECK(touch_icon_for_control(TOUCH_CTL_B, NULL, out, sizeof out) && strcmp(out, "b") == 0);
        CHECK(touch_icon_for_control(TOUCH_CTL_R, NULL, out, sizeof out) && strcmp(out, "r") == 0);
        CHECK(touch_icon_for_control(TOUCH_CTL_L, NULL, out, sizeof out) && strcmp(out, "l") == 0);
        CHECK(touch_icon_for_control(TOUCH_CTL_STICK_L, NULL, out, sizeof out) && strcmp(out, "stick-base") == 0);
    }

    // Output buffer handling: exact fit works, a short buffer fails cleanly, bad controls return false.
    {
        TouchIconState st = { 0, 0, false };
        char exact[2] = "?";
        CHECK(touch_icon_for_control(TOUCH_CTL_L, &st, exact, sizeof exact));
        expect_svg(exact, strlen(exact), "l", 1, "exact-fit 'l'");
        char shortbuf[4] = "???";
        CHECK(!touch_icon_for_control(TOUCH_CTL_A, &st, shortbuf, sizeof shortbuf));
        CHECK(shortbuf[0] == '\0');
        shortbuf[0] = '?';
        CHECK(!touch_icon_for_control(TOUCH_CTL_A, &st, shortbuf, 0));
        CHECK(shortbuf[0] == '?');  // a zero/absent buffer is never written
        CHECK(!touch_icon_for_control(TOUCH_CTL_A, &st, NULL, 32));
        char bad[8] = "???????";
        CHECK(!touch_icon_for_control(-1, &st, bad, sizeof bad) && bad[0] == '\0');
        bad[0] = '?';
        CHECK(!touch_icon_for_control(TOUCH_CTL_COUNT, &st, bad, sizeof bad) && bad[0] == '\0');
        bad[0] = '?';
        CHECK(!touch_icon_for_control(999, &st, bad, sizeof bad) && bad[0] == '\0');
    }
}

// Every control in every weapon/style/drawn state resolves to a name, and every resolved icon (deduplicated) is one
// of the 113 bundled icons. Expects every icon the HUD can ask for.
static char g_resolved[128][64];
static int g_nresolved;

static void remember_resolved(const char *name) {
    for (int i = 0; i < g_nresolved; i++) {
        if (strcmp(g_resolved[i], name) == 0) return;
    }
    CHECK(g_nresolved < (int)(sizeof g_resolved / sizeof g_resolved[0]));
    CHECK(strlen(name) < sizeof g_resolved[0]);
    strcpy(g_resolved[g_nresolved++], name);
}

static void test_all_controls_resolve(void) {
    for (int ctl = 0; ctl < TOUCH_CTL_COUNT; ctl++) {
        for (int weapon = -1; weapon <= 15; weapon++) {
            for (int style = -1; style <= 6; style++) {
                for (int drawn = 0; drawn <= 1; drawn++) {
                    for (int ptype = -1; ptype <= 8; ptype++) {
                        for (int beast = 0; beast <= 1; beast++) {
                            TouchIconState st = { weapon, style, drawn != 0, ptype, beast != 0 };
                            char name[64] = "?";
                            bool ok = touch_icon_for_control(ctl, &st, name, sizeof name);
                            g_checks++;
                            if (!ok || !name[0] || strchr(name, '/') || strstr(name, "..")) {
                                fprintf(stderr, "FAIL: ctl=%d weapon=%d style=%d drawn=%d type=%d beast=%d -> %s \"%s\"\n",
                                        ctl, weapon, style, drawn, ptype, beast, ok ? "ok" : "false", name);
                                exit(1);
                            }
                            remember_resolved(name);
                        }
                    }
                }
            }
        }
    }
    CHECK(g_nresolved == 104);
    for (int r = 0; r < g_nresolved; r++) {
        bool known = false;
        for (size_t i = 0; i < sizeof k_all_icons / sizeof k_all_icons[0]; i++) {
            if (strcmp(g_resolved[r], k_all_icons[i]) == 0) {
                known = true;
                break;
            }
        }
        g_checks++;
        if (!known) {
            fprintf(stderr, "FAIL: resolved icon \"%s\" is not one of the 113 bundled icons\n", g_resolved[r]);
            exit(1);
        }
    }
}

// Reads a file with plain stdio, to compare against touch_icon_svg()'s bytes.
static char *read_whole_file(const char *path, size_t *size) {
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    if (fseek(f, 0, SEEK_END) != 0) {
        fclose(f);
        return NULL;
    }
    long len = ftell(f);
    if (len < 0 || fseek(f, 0, SEEK_SET) != 0) {
        fclose(f);
        return NULL;
    }
    char *buf = (char *)malloc((size_t)len + 1);
    if (!buf) {
        fclose(f);
        return NULL;
    }
    size_t got = len ? fread(buf, 1, (size_t)len, f) : 0;
    fclose(f);
    if (got != (size_t)len) {
        free(buf);
        return NULL;
    }
    buf[len] = '\0';
    if (size) *size = (size_t)len;
    return buf;
}

static void test_svg_assets(const char *root) {
    CHECK(sizeof k_all_icons / sizeof k_all_icons[0] == 113);
    for (int s = 0; s < TOUCH_ICON_STYLES; s++) {
        for (size_t i = 0; i < sizeof k_all_icons / sizeof k_all_icons[0]; i++) {
            size_t size = 0;
            char *svg = touch_icon_svg(s, k_all_icons[i], &size);
            g_checks++;
            if (!svg || size < 200 || strncmp(svg, "<svg", 4) != 0 || strlen(svg) != size || svg[size] != '\0') {
                fprintf(stderr, "FAIL: %s/%s.svg: %s, size %zu\n", k_styles[s], k_all_icons[i], svg ? "malformed" : "missing", size);
                free(svg);
                exit(1);
            }
            free(svg);
        }
    }

    // touch_icon_svg() returns the exact file bytes, NUL-terminated, and *size is the file size without the NUL.
    static const struct { int style; const char *name; } samples[] = {
        { 0, "b" }, { 31, "anvil" }, { 16, "xa-horn" }, { 8, "nyan-y-heal" },
    };
    for (size_t i = 0; i < sizeof samples / sizeof samples[0]; i++) {
        char path[1024];
        int n = snprintf(path, sizeof path, "%s/%s/%s.svg", root, k_styles[samples[i].style], samples[i].name);
        CHECK(n > 0 && (size_t)n < sizeof path);
        size_t file_size = 0;
        char *file = read_whole_file(path, &file_size);
        g_checks++;
        if (!file) {
            fprintf(stderr, "FAIL: cannot read %s with stdio\n", path);
            exit(1);
        }
        size_t size = 0;
        char *svg = touch_icon_svg(samples[i].style, samples[i].name, &size);
        CHECK(svg != NULL);
        if (svg) {
            CHECK(size == file_size);
            CHECK(memcmp(svg, file, file_size) == 0);
            CHECK(svg[size] == '\0');
            free(svg);
        }
        free(file);
    }

    // touch_icon_svg's size argument is optional.
    char *svg = touch_icon_svg(0, "b", NULL);
    CHECK(svg != NULL);
    if (svg) CHECK(strncmp(svg, "<svg", 4) == 0);
    free(svg);
}

static void test_unknown_inputs(void) {
    const char *root = touch_icon_root();
    CHECK(root != NULL && root[0] != '\0');

    size_t size = 12345;
    CHECK(touch_icon_svg(-1, "b", &size) == NULL && size == 0);
    size = 12345;
    CHECK(touch_icon_svg(TOUCH_ICON_STYLES, "b", &size) == NULL && size == 0);
    size = 12345;
    CHECK(touch_icon_svg(0, NULL, &size) == NULL && size == 0);
    size = 12345;
    CHECK(touch_icon_svg(0, "", &size) == NULL && size == 0);
    size = 12345;
    CHECK(touch_icon_svg(0, "no-such-icon", &size) == NULL && size == 0);
    CHECK(touch_icon_svg(-1, "b", NULL) == NULL);
    CHECK(touch_icon_svg(0, "no-such-icon", NULL) == NULL);

    int w = 77, h = 77;
    CHECK(touch_icon_raster(-1, "b", 64, &w, &h) == NULL && w == 0 && h == 0);
    w = 77; h = 77;
    CHECK(touch_icon_raster(TOUCH_ICON_STYLES, "b", 64, &w, &h) == NULL && w == 0 && h == 0);
    w = 77; h = 77;
    CHECK(touch_icon_raster(0, NULL, 64, &w, &h) == NULL && w == 0 && h == 0);
    w = 77; h = 77;
    CHECK(touch_icon_raster(0, "", 64, &w, &h) == NULL && w == 0 && h == 0);
    w = 77; h = 77;
    CHECK(touch_icon_raster(0, "no-such-icon", 64, &w, &h) == NULL && w == 0 && h == 0);
    w = 77; h = 77;
    CHECK(touch_icon_raster(0, "b", 0, &w, &h) == NULL && w == 0 && h == 0);
    w = 77; h = 77;
    CHECK(touch_icon_raster(0, "b", -5, &w, &h) == NULL && w == 0 && h == 0);
    // w / h are optional outputs: a valid request with NULL w/h still renders.
    unsigned char *img = touch_icon_raster(0, "b", 32, NULL, NULL);
    CHECK(img != NULL);
    free(img);
}

struct raster_stats {
    size_t nonzero, opaque, semi;
    unsigned char max_a;
};

// Renders one icon and checks the basics every HUD icon must pass: square output of the requested size, a
// transparent (0,0,0,0) background at the four corners, and content.
static unsigned char *render_checked(int style, const char *name, int px, struct raster_stats *stats) {
    int w = -1, h = -1;
    unsigned char *img = touch_icon_raster(style, name, px, &w, &h);
    g_checks++;
    if (!img || w != px || h != px) {
        fprintf(stderr, "FAIL: touch_icon_raster(%s, %s, %d) -> %s, %dx%d\n", k_styles[style], name, px, img ? "ok" : "NULL", w, h);
        free(img);
        exit(1);
    }
    struct raster_stats s = { 0, 0, 0, 0 };
    size_t n = (size_t)px * px;
    for (size_t i = 0; i < n; i++) {
        const unsigned char *p = img + i * 4;
        if (p[3] != 0) s.nonzero++;
        if (p[3] == 255) s.opaque++;
        if (p[3] > 0 && p[3] < 255) s.semi++;
        if (p[3] > s.max_a) s.max_a = p[3];
    }
    const size_t corners[4] = {
        0, (size_t)(px - 1) * 4, (size_t)(px - 1) * (size_t)px * 4, ((size_t)px * (size_t)px - 1) * 4,
    };
    for (int c = 0; c < 4; c++) {
        const unsigned char *p = img + corners[c];
        g_checks++;
        if (p[0] || p[1] || p[2] || p[3]) {
            fprintf(stderr, "FAIL: %s/%s@%d: corner %d is (%u,%u,%u,%u), want (0,0,0,0)\n",
                    k_styles[style], name, px, c, p[0], p[1], p[2], p[3]);
            free(img);
            exit(1);
        }
    }
    if (stats) *stats = s;
    return img;
}

static void test_raster(void) {
    // Icons from all four sets (and a prowler one) at 64 px: non-empty alpha, fully opaque content, transparent
    // corners, a square w=h=pixels result. Round base icons cover ~75% of the square; stick-knob is just the knob.
    struct { int style; const char *name; double min_coverage; bool expect_opaque; } cases[] = {
        { 0, "b", 0.50, true },          // white-official-01-bronze
        { 0, "x-gs", 0.50, true },
        { 0, "stick-base", 0.50, true },
        { 0, "stick-knob", 0.15, false },
        { 16, "a-bow", 0.50, true },     // official-01-bronze
        { 16, "b-aerial", 0.50, true },
        { 24, "nyan-a", 0.50, true },    // hand-drawn-05-flat-bronze
        { 8, "l", 0.50, true },          // white-hand-drawn-02-color
    };
    unsigned char *white_b = NULL;
    unsigned char *official_a = NULL;
    for (size_t i = 0; i < sizeof cases / sizeof cases[0]; i++) {
        struct raster_stats s;
        unsigned char *img = render_checked(cases[i].style, cases[i].name, 64, &s);
        size_t n = 64 * 64;
        g_checks++;
        if (s.nonzero == 0 || (double)s.nonzero < cases[i].min_coverage * (double)n) {
            fprintf(stderr, "FAIL: %s/%s@64: only %zu of %zu pixels have alpha (want >= %.0f%%)\n",
                    k_styles[cases[i].style], cases[i].name, s.nonzero, n, cases[i].min_coverage * 100.0);
            exit(1);
        }
        g_checks++;
        if (cases[i].expect_opaque ? s.opaque == 0 : s.max_a < 200) {
            fprintf(stderr, "FAIL: %s/%s@64: opaque=%zu max_alpha=%u\n", k_styles[cases[i].style], cases[i].name, s.opaque, s.max_a);
            exit(1);
        }
        if (cases[i].style == 0 && strcmp(cases[i].name, "b") == 0) white_b = img;
        else if (cases[i].style == 16 && strcmp(cases[i].name, "a-bow") == 0) official_a = img;
        else free(img);
    }

    // Straight (non-premultiplied) alpha: at the antialiased outer edge of the base circle, the color stays the
    // SVG's base color while alpha is only partial.  White b's outer circle is rgba(14,14,14,.38): straight output
    // has gray ~13-14 at alpha 20..80 (premultiplied would be ~1-4). Official a-bow's outer circle is #0b0806
    // (rgb 11,8,6): straight at alpha 20..160 is ~(10,7,5) (premultiplied would be at most ~(7,5,4)).
    CHECK(white_b != NULL && official_a != NULL);
    if (white_b && official_a) {
        int white_hits = 0, official_hits = 0;
        for (int i = 0; i < 64 * 64; i++) {
            const unsigned char *p = white_b + i * 4;
            if (p[3] >= 20 && p[3] <= 80 && p[0] == p[1] && p[1] == p[2] && p[0] >= 10 && p[0] <= 16) white_hits++;
            p = official_a + i * 4;
            if (p[3] >= 20 && p[3] <= 160 && p[0] >= 8 && p[0] <= 12 && p[1] >= 5 && p[1] <= 9 && p[2] >= 3 && p[2] <= 7) official_hits++;
        }
        g_checks++;
        if (white_hits < 10) {
            fprintf(stderr, "FAIL: white b: %d straight-alpha edge pixels found (want >= 10), output looks premultiplied\n", white_hits);
            exit(1);
        }
        g_checks++;
        if (official_hits < 10) {
            fprintf(stderr, "FAIL: official a-bow: %d straight-alpha edge pixels found (want >= 10), output looks premultiplied\n", official_hits);
            exit(1);
        }
    }

    // Deterministic: rendering the same icon again gives the same pixels.
    if (white_b) {
        int w = 0, h = 0;
        unsigned char *again = touch_icon_raster(0, "b", 64, &w, &h);
        CHECK(again != NULL && w == 64 && h == 64);
        if (again) {
            CHECK(memcmp(again, white_b, 64 * 64 * 4) == 0);
            free(again);
        }
        free(white_b);
    }
    free(official_a);

    // A larger size scales up (the icon stays a circle, coverage similar), and NULL w/h outputs are accepted.
    {
        struct raster_stats s;
        unsigned char *img = render_checked(16, "a-bow", 192, &s);
        CHECK(s.nonzero > (size_t)(0.5 * 192 * 192) && s.opaque > 0);
        free(img);
        unsigned char *w_only = touch_icon_raster(0, "b", 32, NULL, NULL);
        CHECK(w_only != NULL);
        free(w_only);
    }

    // l, r, zl and zr have a 128x96 viewBox (4:3), unlike the other 100 icons (128x128). "viewBox fitted into the
    // square, aspect kept": at 64 px the 4:3 drawing is 64x48 and centered, rows 8..55, with transparent bands above
    // and below (not stretched to 64x64).
    {
        struct raster_stats s;
        unsigned char *img = render_checked(0, "zl", 64, &s);
        size_t xmin = 64, xmax = 0, ymin = 64, ymax = 0;
        for (int y = 0; y < 64; y++) {
            for (int x = 0; x < 64; x++) {
                if (img[(y * 64 + x) * 4 + 3] == 0) continue;
                if ((size_t)x < xmin) xmin = (size_t)x;
                if ((size_t)x > xmax) xmax = (size_t)x;
                if ((size_t)y < ymin) ymin = (size_t)y;
                if ((size_t)y > ymax) ymax = (size_t)y;
            }
        }
        g_checks++;
        if (xmin > 2 || xmax < 61 || ymin < 7 || ymin > 9 || ymax < 54 || ymax > 56) {
            fprintf(stderr, "FAIL: zl@64 content bbox x %zu..%zu y %zu..%zu, want x ~0..63 y 8..55 (4:3 centered)\n", xmin, xmax, ymin, ymax);
            free(img);
            exit(1);
        }
        free(img);
    }
}

// Every bundled icon rasterizes in the white, opaque and flat looks: parse succeeds, output is the requested square
// with content (not empty / not fully transparent). Styles checked: white-official-01-bronze, white-hand-drawn-02-color,
// official-01-bronze, hand-drawn-01-bronze and hand-drawn-08-flat-color-nofire.
static void test_raster_all_icons(void) {
    static const int styles[] = { 0, 8, 16, 24, 31 };
    int rendered = 0;
    for (size_t si = 0; si < sizeof styles / sizeof styles[0]; si++) {
        for (size_t i = 0; i < sizeof k_all_icons / sizeof k_all_icons[0]; i++) {
            struct raster_stats s;
            unsigned char *img = render_checked(styles[si], k_all_icons[i], 32, &s);
            g_checks++;
            if (s.nonzero < 64 || s.max_a < 128) {  // (the smallest icon, stick-knob, still covers ~26% at 255 alpha)
                fprintf(stderr, "FAIL: %s/%s@32: nonzero=%zu max_alpha=%u\n", k_styles[styles[si]], k_all_icons[i], s.nonzero, s.max_a);
                free(img);
                exit(1);
            }
            free(img);
            rendered++;
        }
    }
    CHECK(rendered == 565);
}

// MHGU_TOUCH_ICON_DIR: honored as given (even a bad path -> no icons), default root is extras/touch-icons from the
// repo root, and a bogus override fails reads rather than silently falling back.
static void test_root_and_env(const char *root) {
    const char *orig = getenv("MHGU_TOUCH_ICON_DIR");
    char saved[1024] = "";
    bool had_env = orig && *orig;
    if (had_env) {
        CHECK(strlen(orig) < sizeof saved);
        strcpy(saved, orig);
    }
    CHECK(root != NULL && root[0] != '\0');
    if (had_env) {
        expect_svg(root, strlen(root), saved, strlen(saved), "default root with MHGU_TOUCH_ICON_DIR set");
    } else {
        expect_svg(root, strlen(root), "extras/touch-icons", strlen("extras/touch-icons"), "default root");
    }

    // A working override is used verbatim.
    const char *good = had_env ? saved : "extras/touch-icons";
    CHECK(env_set("MHGU_TOUCH_ICON_DIR", good) == 0);
    expect_svg(touch_icon_root(), strlen(touch_icon_root()), good, strlen(good), "MHGU_TOUCH_ICON_DIR override");
    {
        size_t size = 0;
        char *svg = touch_icon_svg(0, "b", &size);
        CHECK(svg != NULL && size > 0);
        free(svg);
    }

    // A bogus override: touch_icon_root() reports it, reads fail (no silent fallback to the bundled copy).
    CHECK(env_set("MHGU_TOUCH_ICON_DIR", "no-such-touch-icon-dir") == 0);
    expect_svg(touch_icon_root(), strlen(touch_icon_root()), "no-such-touch-icon-dir", strlen("no-such-touch-icon-dir"), "bogus MHGU_TOUCH_ICON_DIR");
    {
        size_t size = 12345;
        CHECK(touch_icon_svg(0, "b", &size) == NULL && size == 0);
        int w = 77, h = 77;
        CHECK(touch_icon_raster(0, "b", 64, &w, &h) == NULL && w == 0 && h == 0);
    }

    // Restore the environment; with the override gone the default (or the caller's original) root works again.
    if (had_env) {
        CHECK(env_set("MHGU_TOUCH_ICON_DIR", saved) == 0);
        expect_svg(touch_icon_root(), strlen(touch_icon_root()), saved, strlen(saved), "restored MHGU_TOUCH_ICON_DIR");
    } else {
        CHECK(env_unset("MHGU_TOUCH_ICON_DIR") == 0);
        expect_svg(touch_icon_root(), strlen(touch_icon_root()), "extras/touch-icons", strlen("extras/touch-icons"), "default root after unset");
    }
}

int main(void) {
    // Resolve the root first: tests below read the bundled tree, or MHGU_TOUCH_ICON_DIR when the caller set one.
    const char *root = touch_icon_root();
    if (!root || !*root) {
        fprintf(stderr, "FAIL: touch_icon_root() is empty\n");
        return 1;
    }

    test_style_names();
    test_control_rules();
    test_all_controls_resolve();
    test_svg_assets(root);
    test_unknown_inputs();
    test_raster();
    test_raster_all_icons();
    test_root_and_env(root);

    printf("test_touch_icons: all %d checks passed (root: %s; %d resolved icons; %d icons in %d styles)\n",
           g_checks, root, g_nresolved, (int)(sizeof k_all_icons / sizeof k_all_icons[0]), TOUCH_ICON_STYLES);
    return 0;
}
