// On-screen touch controls: the saved layout, finger tracking and the gamepad state the controls make
// (runtime/touch.h). Pure C: no SDL, ImGui or Vulkan, and no config.h/config.c: host_input.c feeds the finger
// events, host_input_update asks touch_input for each frame's buttons and axes, overlay.cpp / touch_hud.cpp draw
// from the layout and the accessors, and touch_editor.cpp edits the copy touch_edit_layout returns.
#include "touch.h"
#include "touch_float.h"
#include "hle/input.h"

#include <ctype.h>
#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// ---- constants

#define TOUCH_MAX_FINGERS 10u
#define TOUCH_MIN_SIZE 0.03f
#define TOUCH_MAX_SIZE 0.80f
#define TOUCH_DEFAULT_ASPECT (16.0f / 9.0f)
#define TOUCH_WIDE_ASPECT 1.60f  // at or above: the wide default layout; below: the narrow one
#define TOUCH_PATH_MAX 1024u

// Stick: full deflection at 0.42 * size from the centre (height units), deadzone 0.10 of the full deflection.
#define TOUCH_STICK_FULL 0.42f
#define TOUCH_STICK_DEAD 0.10f
// Rim run: the left thumb dragged just past the stick's base radius holds the game's R (sprinting); the knob's full
// deflection is at 0.42 * size = 0.84 of that radius. Start past the rim, hold with hysteresis; the stick must also be
// tilted past 30% so a stray finger resting outside the rim does not press R. Only a hunter completely sheathed.
#define TOUCH_RUN_START 1.08f
#define TOUCH_RUN_HOLD 0.95f
#define TOUCH_RUN_MIN_AXIS 0.30f
// D-pad: directions start 0.18 * radius from its centre; the dominant axis wins.
#define TOUCH_DPAD_DEAD 0.18f
// Menu cursor swipe: a blank-screen drag in a game menu steps the cursor once per 0.075 * window height along its
// dominant axis; each step pulses a D-pad direction for 70 ms, with 130 ms between steps so the game reads a press
// rather than a hold (the MHGU-Xth touch swipe, Copyright (c) 2026 XTH, used with permission).
#define TOUCH_MENU_STEP 0.075f
#define TOUCH_MENU_PULSE_NS 70000000ull
#define TOUCH_MENU_GAP_NS 130000000ull

// ---- control registry

static const char *const s_ctl_names[TOUCH_CTL_COUNT] = {
    "stick_l", "stick_r", "a", "b", "x", "y", "xa", "l", "r", "zl", "zr", "plus", "minus", "dpad", "l3", "r3",
    "autorun", "home", "capture", "anvil",
    "combo1", "combo2", "combo3", "combo4", "combo5", "combo6", "right_stick_toggle", "dpad_toggle", "lock", "chat",
};

// touch.txt keys of the HUD parts' manual offsets, indexed by HUD_TOUCH_* (runtime/hud_touch.h).
static const char *const s_zone_keys[HUD_TOUCH_COUNT] = {
    "hud_items", "hud_arts", "hud_target", "hud_map", "hud_status", "hud_roster",
};

static const char *const s_display_keys[TOUCH_DISPLAY_COUNT] = {
    "display_fps", "display_battery", "display_temperature", "display_power",
};
// (one key per TOUCH_DISPLAY_*: a short initializer would leave the rest NULL and touch_layout_load's strcmp
// would walk into address 0)
_Static_assert(sizeof s_display_keys / sizeof s_display_keys[0] == TOUCH_DISPLAY_COUNT, "a key per display");

enum { ANCHOR_LEFT, ANCHOR_RIGHT, ANCHOR_CENTER };

typedef struct {
    int anchor;   // ANCHOR_LEFT: xh from the left; RIGHT: aspect - xh; CENTER: aspect / 2 + xh
    float xh, yh; // position in window heights from the left / top
    float size;   // diameter, fraction of the window's height
    bool hidden;
} TouchDefault;

// The two default tables, in TouchControl order (touch_control_name above, these and the tests agree): the wide
// one (aspect >= TOUCH_WIDE_ASPECT) for 16:9 and wider screens, the narrow one for squarer ones (4:3); the narrow
// table pulls the right-hand controls in so they stay clear of the right stick and the D-pad moves right so it
// stays clear of the left stick.
static const TouchDefault s_defaults_wide[TOUCH_CTL_COUNT] = {
    // stick_l, stick_r
    {ANCHOR_LEFT, 0.205f, 0.735f, 0.320f, false},
    {ANCHOR_RIGHT, 0.600f, 0.735f, 0.280f, false},
    // a, b, x, y, xa (a/b/x/y diamond centred at (aspect - 0.230, 0.680), 0.095 offsets)
    {ANCHOR_RIGHT, 0.135f, 0.680f, 0.115f, false},
    {ANCHOR_RIGHT, 0.230f, 0.775f, 0.115f, false},
    {ANCHOR_RIGHT, 0.230f, 0.585f, 0.115f, false},
    {ANCHOR_RIGHT, 0.325f, 0.680f, 0.115f, false},
    {ANCHOR_RIGHT, 0.455f, 0.540f, 0.095f, false},
    // l, r, zl, zr
    {ANCHOR_RIGHT, 0.440f, 0.110f, 0.100f, false},
    {ANCHOR_RIGHT, 0.170f, 0.110f, 0.100f, false},
    {ANCHOR_RIGHT, 0.440f, 0.250f, 0.100f, false},
    {ANCHOR_RIGHT, 0.170f, 0.250f, 0.100f, false},
    // plus, minus
    {ANCHOR_CENTER, 0.090f, 0.085f, 0.085f, false},
    {ANCHOR_CENTER, -0.090f, 0.085f, 0.085f, false},
    // dpad, l3, r3
    {ANCHOR_LEFT, 0.620f, 0.800f, 0.200f, false},
    {ANCHOR_LEFT, 0.330f, 0.940f, 0.070f, false},
    {ANCHOR_RIGHT, 0.600f, 0.940f, 0.070f, false},
    // autorun, home, capture (hidden), anvil (shown: Forge's menu)
    {ANCHOR_LEFT, 0.205f, 0.470f, 0.085f, false},
    {ANCHOR_LEFT, 0.070f, 0.075f, 0.080f, false},
    {ANCHOR_LEFT, 0.070f, 0.285f, 0.070f, true},
    {ANCHOR_LEFT, 0.070f, 0.180f, 0.070f, false},
    // combined buttons (six; hidden until [Touch] Combo1..6 is set): two columns in the free middle
    {ANCHOR_CENTER, -0.095f, 0.360f, 0.085f, false},
    {ANCHOR_CENTER, -0.095f, 0.470f, 0.085f, false},
    {ANCHOR_CENTER, -0.095f, 0.580f, 0.085f, false},
    {ANCHOR_CENTER, 0.085f, 0.360f, 0.085f, false},
    {ANCHOR_CENTER, 0.085f, 0.470f, 0.085f, false},
    {ANCHOR_CENTER, 0.085f, 0.580f, 0.085f, false},
    // visibility toggles: right stick (right of centre) and D-pad (left of centre) near the bottom
    {ANCHOR_CENTER, 0.050f, 0.900f, 0.075f, false},
    {ANCHOR_CENTER, -0.050f, 0.900f, 0.075f, false},
    // monster lock-on button (in quests while LockOn is on): 0.20 height units from the right edge, mid height
    {ANCHOR_RIGHT, 0.200f, 0.500f, 0.048f, false},
    // in-game chat button: beside home at top-left (tap opens typed chat + system soft keyboard)
    {ANCHOR_LEFT, 0.165f, 0.075f, 0.070f, false},
};
static const TouchDefault s_defaults_narrow[TOUCH_CTL_COUNT] = {
    // stick_l, stick_r
    {ANCHOR_LEFT, 0.205f, 0.735f, 0.300f, false},
    {ANCHOR_RIGHT, 0.500f, 0.735f, 0.240f, false},
    // a, b, x, y, xa (diamond centred at (aspect - 0.220, 0.680), 0.095 offsets)
    {ANCHOR_RIGHT, 0.125f, 0.680f, 0.110f, false},
    {ANCHOR_RIGHT, 0.220f, 0.775f, 0.110f, false},
    {ANCHOR_RIGHT, 0.220f, 0.585f, 0.110f, false},
    {ANCHOR_RIGHT, 0.315f, 0.680f, 0.110f, false},
    {ANCHOR_RIGHT, 0.400f, 0.550f, 0.090f, false},
    // l, r, zl, zr
    {ANCHOR_RIGHT, 0.420f, 0.110f, 0.095f, false},
    {ANCHOR_RIGHT, 0.170f, 0.110f, 0.095f, false},
    {ANCHOR_RIGHT, 0.420f, 0.250f, 0.095f, false},
    {ANCHOR_RIGHT, 0.170f, 0.250f, 0.095f, false},
    // plus, minus
    {ANCHOR_CENTER, 0.090f, 0.085f, 0.085f, false},
    {ANCHOR_CENTER, -0.090f, 0.085f, 0.085f, false},
    // dpad, l3, r3
    {ANCHOR_LEFT, 0.600f, 0.800f, 0.180f, false},
    {ANCHOR_LEFT, 0.330f, 0.940f, 0.070f, false},
    {ANCHOR_RIGHT, 0.500f, 0.940f, 0.070f, false},
    // autorun, home, capture (hidden), anvil (shown: Forge's menu)
    {ANCHOR_LEFT, 0.205f, 0.470f, 0.085f, false},
    {ANCHOR_LEFT, 0.070f, 0.075f, 0.080f, false},
    {ANCHOR_LEFT, 0.070f, 0.285f, 0.070f, true},
    {ANCHOR_LEFT, 0.070f, 0.180f, 0.070f, false},
    // combined buttons (six; hidden until configured): two columns in the free middle
    {ANCHOR_CENTER, -0.095f, 0.360f, 0.085f, false},
    {ANCHOR_CENTER, -0.095f, 0.470f, 0.085f, false},
    {ANCHOR_CENTER, -0.095f, 0.580f, 0.085f, false},
    {ANCHOR_CENTER, 0.085f, 0.360f, 0.085f, false},
    {ANCHOR_CENTER, 0.085f, 0.470f, 0.085f, false},
    {ANCHOR_CENTER, 0.085f, 0.580f, 0.085f, false},
    // visibility toggles: right stick and D-pad, clear of the narrow table's D-pad and R3 (both hidden at start)
    {ANCHOR_CENTER, 0.1033f, 0.900f, 0.070f, false},
    {ANCHOR_CENTER, 0.0283f, 0.900f, 0.070f, false},
    {ANCHOR_RIGHT, 0.200f, 0.500f, 0.048f, false},
    {ANCHOR_LEFT, 0.165f, 0.075f, 0.070f, false},
};

static const TouchDefault *default_table(float aspect) {
    return aspect >= TOUCH_WIDE_ASPECT ? s_defaults_wide : s_defaults_narrow;
}

static bool valid_ctl(int ctl) { return ctl >= 0 && ctl < TOUCH_CTL_COUNT; }

// The controls that press game buttons and can therefore use the per-button toggle/hold mode: the face, shoulder,
// plus/minus, stick-click buttons and the six combined buttons. Sticks, the D-pad, tap actions and visibility toggles
// stay hold-only.
static bool ctl_can_toggle(int ctl) {
    if (ctl >= TOUCH_CTL_A && ctl <= TOUCH_CTL_MINUS) return true;
    if (ctl == TOUCH_CTL_L3 || ctl == TOUCH_CTL_R3) return true;
    if (ctl >= TOUCH_CTL_COMBO1 && ctl <= TOUCH_CTL_COMBO6) return true;
    return false;
}

bool touch_control_can_toggle(int ctl) { return ctl_can_toggle(ctl); }

const char *touch_control_name(int ctl) { return valid_ctl(ctl) ? s_ctl_names[ctl] : NULL; }

int touch_control_find(const char *name) {
    if (!name) return -1;
    for (int i = 0; i < TOUCH_CTL_COUNT; i++)
        if (!strcmp(name, s_ctl_names[i])) return i;
    return -1;
}

int touch_control_count(void) { return TOUCH_CTL_COUNT; }

// ---- small helpers

static float clampf(float v, float lo, float hi) {
    if (!(v >= lo)) return lo;  // (also NaN)
    if (v > hi) return hi;
    return v;
}

static float clamp01(float v) { return clampf(v, 0.0f, 1.0f); }

static int clamp_axis(int v) {
    if (v > 32767) return 32767;
    if (v < -32767) return -32767;
    return v;
}

static float s_aspect = TOUCH_DEFAULT_ASPECT;

// The aspect a layout is built for: the one given, else the current window's (never 0 or tiny).
static float effective_aspect(float aspect) {
    if (aspect > 0.1f) return aspect;
    return s_aspect > 0.1f ? s_aspect : TOUCH_DEFAULT_ASPECT;
}

// Destination of touch.txt: MHGU_TOUCH_PATH, else touch.txt beside MHGU_CONFIG, else touch.txt in the cwd.
static const char *touch_path(void) {
    static char buf[TOUCH_PATH_MAX];
    const char *p = getenv("MHGU_TOUCH_PATH");
    if (p && *p) {
        snprintf(buf, sizeof buf, "%s", p);
        return buf;
    }
    const char *cfg = getenv("MHGU_CONFIG");
    if (cfg && *cfg) {
        const char *slash = NULL;
        for (const char *q = cfg; *q; q++)
            if (*q == '/' || *q == '\\') slash = q;
        if (slash) {
            size_t dir = (size_t)(slash - cfg);
            int n;
            if (dir == 0 && (cfg[0] == '/' || cfg[0] == '\\')) n = snprintf(buf, sizeof buf, "%ctouch.txt", cfg[0]);
            else if (dir == 0) n = snprintf(buf, sizeof buf, "touch.txt");  // ("./x" has dir 1; "\\x" is the root)
            else n = snprintf(buf, sizeof buf, "%.*s/touch.txt", (int)dir, cfg);
            if (n > 0 && (size_t)n < sizeof buf) return buf;
        }
        return "touch.txt";
    }
    return "touch.txt";
}

// ---- layout: defaults, load, save, the live layout

static TouchLayout s_live;
static bool s_live_loaded;

void touch_set_aspect(float aspect) {
    if (isfinite(aspect) && aspect > 0.1f) s_aspect = aspect;
}

float touch_aspect(void) { return s_aspect; }

void touch_layout_defaults(TouchLayout *out, float aspect) {
    if (!out) return;
    float a = effective_aspect(aspect);
    const TouchDefault *defs = default_table(a);
    for (int i = 0; i < TOUCH_CTL_COUNT; i++) {
        const TouchDefault *d = &defs[i];
        float xh = d->anchor == ANCHOR_RIGHT ? a - d->xh : d->anchor == ANCHOR_CENTER ? a * 0.5f + d->xh : d->xh;
        out->ctl[i].x = clamp01(xh / a);
        out->ctl[i].y = clamp01(d->yh);
        out->ctl[i].size = d->size;
        out->ctl[i].hidden = d->hidden;
        out->ctl[i].toggle = false;
    }
    for (int k = 0; k < HUD_TOUCH_COUNT; k++) out->hud_dx[k] = 0.0f, out->hud_dy[k] = 0.0f;
    memset(out->display, 0, sizeof out->display);
}

// (Re)build the live layout from the hard-coded defaults (the editor's reset uses touch_layout_defaults).
static void make_defaults_live(float aspect) {
    touch_layout_defaults(&s_live, aspect);
    s_live_loaded = true;
}

// One whitespace-separated token; false at the end of the line or at a '#' (a comment). *overflow: the token
// didn't fit in buf.
static bool next_token(const char **pp, char *buf, size_t size, bool *overflow) {
    const char *p = *pp;
    while (*p && isspace((unsigned char)*p)) p++;
    if (!*p || *p == '#') {
        *pp = p;
        return false;
    }
    size_t n = 0;
    bool over = false;
    while (*p && !isspace((unsigned char)*p)) {
        if (n + 1 < size) buf[n++] = *p;
        else over = true;
        p++;
    }
    buf[n] = 0;
    *pp = p;
    if (overflow) *overflow = over;
    return true;
}

static bool parse_float_tok(const char *s, float *out) {
    char *end;
    errno = 0;
    float v = strtof(s, &end);
    if (end == s || *end || errno == ERANGE || !isfinite(v)) return false;
    *out = v;
    return true;
}

static bool parse_hidden_tok(const char *s, bool *out) {
    char *end;
    errno = 0;
    long h = strtol(s, &end, 10);
    if (end == s || *end || errno == ERANGE) return false;
    *out = h > 0;  // 0 / 1; out of range clamped
    return true;
}

// One touch.txt line: "<name> <x> <y> <size> <hidden>", "display_<name> <x> <y>", '#' comments or old HUD lines
// "hud_items|hud_arts|hud_target|hud_map|hud_status|hud_roster <dx> <dy> 1" (the third field ignored). Anything that
// doesn't parse is skipped.
static void load_entry_line(TouchLayout *out, const char *line, const TouchDefault *defs) {
    const char *p = line;
    char name[32], sx[48], sy[48], ss[48], sh[48], st[48];
    bool over = false, hidden = false, toggle = false;
    if (!next_token(&p, name, sizeof name, &over) || over) return;  // blank or comment
    for (int k = 0; k < HUD_TOUCH_COUNT; k++) {
        if (strcmp(name, s_zone_keys[k])) continue;
        float dx, dy;
        if (!next_token(&p, sx, sizeof sx, &over) || over || !parse_float_tok(sx, &dx)) return;
        if (!next_token(&p, sy, sizeof sy, &over) || over || !parse_float_tok(sy, &dy)) return;
        if (fabsf(dx) > 1400.0f || fabsf(dy) > 800.0f) return;  // (the old range clamp)
        out->hud_dx[k] = dx, out->hud_dy[k] = dy;
        return;
    }
    if (!next_token(&p, sx, sizeof sx, &over) || over) return;
    if (!next_token(&p, sy, sizeof sy, &over) || over) return;
    for (int i = 0; i < TOUCH_DISPLAY_COUNT; ++i) {
        if (strcmp(name, s_display_keys[i])) continue;
        float x, y;
        if (next_token(&p, ss, sizeof ss, &over) || !parse_float_tok(sx, &x) || !parse_float_tok(sy, &y)) return;
        if (x >= 0 && x <= 1 && y >= 0 && y <= 1) out->display[i] = (TouchDisplayPos){x, y, true};
        return;
    }
    if (!next_token(&p, ss, sizeof ss, &over) || over) return;
    bool has_hidden = next_token(&p, sh, sizeof sh, &over);
    if (over) return;
    bool has_toggle = false;
    if (has_hidden) {
        has_toggle = next_token(&p, st, sizeof st, &over);
        if (over) return;
    }
    while (*p && isspace((unsigned char)*p)) p++;
    if (*p && *p != '#') return;  // trailing junk
    if (has_hidden && !parse_hidden_tok(sh, &hidden)) return;
    if (has_toggle && !parse_hidden_tok(st, &toggle)) return;

    int ctl = touch_control_find(name);
    if (ctl < 0) return;
    float x, y, size;
    if (!parse_float_tok(sx, &x) || !parse_float_tok(sy, &y) || !parse_float_tok(ss, &size)) return;
    if (size == 0.0f) size = defs[ctl].size;  // 0: that control's default size (for this aspect's table)
    size = clampf(size, TOUCH_MIN_SIZE, TOUCH_MAX_SIZE);
    out->ctl[ctl].x = x;
    out->ctl[ctl].y = y;
    out->ctl[ctl].size = size;
    out->ctl[ctl].hidden = hidden;
    out->ctl[ctl].toggle = toggle && ctl_can_toggle(ctl);
}

// Load touches out of touch.txt into out (already filled with the defaults): false only when the file can't be
// opened; every entry that parses overrides its default; entries that don't parse are skipped.
bool touch_layout_load(TouchLayout *out, float aspect) {
    if (!out) return false;
    float a = effective_aspect(aspect);
    touch_layout_defaults(out, a);
    const char *path = touch_path();
    FILE *f = fopen(path, "rb");
    if (!f) return false;
    char line[512];
    const TouchDefault *defs = default_table(a);
    while (fgets(line, sizeof line, f)) {
        bool complete = strchr(line, '\n') != NULL;
        if (!complete && !feof(f)) {  // too long for the buffer (or a last line without a newline): drop the rest
            int c;
            while ((c = fgetc(f)) != EOF && c != '\n') {}
            if (strlen(line) >= sizeof line - 1) continue;  // (a truncated line is not an entry)
        }
        load_entry_line(out, line, defs);
    }
    fclose(f);
    return true;
}

// A control may straddle an edge or be moved off-screen. Only its size has bounds.
static TouchLayoutEntry checked_entry(TouchLayoutEntry e) {
    if (!isfinite(e.x)) e.x = 0.0f;
    if (!isfinite(e.y)) e.y = 0.0f;
    e.size = clampf(e.size, TOUCH_MIN_SIZE, TOUCH_MAX_SIZE);
    return e;
}

// Write every control in the file's format. False on any write error.
static bool write_layout_entries(FILE *f, const TouchLayout *layout) {
        if (fputs("# MHGUXX-Relink touch controls: <name> <x> <y> <size> <hidden>\n"
             "# x, y: centre as fractions of the window's width and height; size: diameter as a fraction of the\n"
             "# height; hidden: 0 shown, 1 hidden (the editor still shows it)\n"
             "# Optional sixth field on game-button controls: 1 toggle mode (tap once to hold, tap again to release)\n"
             "# hud_items / hud_arts / hud_target / hud_map / hud_status / hud_roster: hunt HUD parts' manual\n"
             "# placement in 1280x720 canvas units (dx dy 1; the old format). They apply while the touch controls show;\n"
             "# with them off the HUD stays native.\n"
             "# display_fps / display_battery / display_temperature: top left as fractions of the window (x y).\n",
             f) == EOF)
        return false;
    for (int i = 0; i < TOUCH_CTL_COUNT; i++) {
        const TouchLayoutEntry e = checked_entry(layout->ctl[i]);
        if (fprintf(f, "%s %.6g %.6g %.6g %d", s_ctl_names[i], (double)e.x, (double)e.y, (double)e.size,
                    e.hidden ? 1 : 0) < 0)
            return false;
        if (ctl_can_toggle(i) && e.toggle && fputs(" 1", f) == EOF) return false;
        if (fputc('\n', f) == EOF) return false;
    }
    for (int k = 0; k < HUD_TOUCH_COUNT; k++) {
        float dx = clampf(layout->hud_dx[k], -1400.0f, 1400.0f), dy = clampf(layout->hud_dy[k], -800.0f, 800.0f);
        // Keep the old file shape (only hud_items always written) unless one of the other HUD parts is moved.
        if (k && dx == 0.0f && dy == 0.0f) continue;
        if (fprintf(f, "%s %.6g %.6g 1\n", s_zone_keys[k], (double)dx, (double)dy) < 0) return false;
    }
    for (int i = 0; i < TOUCH_DISPLAY_COUNT; ++i) {
        const TouchDisplayPos p = layout->display[i];
        if (p.placed && fprintf(f, "%s %.7g %.7g\n", s_display_keys[i], p.x, p.y) < 0) return false;
    }
    return true;
}

bool touch_layout_save(const TouchLayout *layout) {
    if (!layout) return false;
    const char *p = touch_path();
    char path[TOUCH_PATH_MAX], tmp[TOUCH_PATH_MAX + 8];
    int n = snprintf(path, sizeof path, "%s", p);
    if (n <= 0 || (size_t)n >= sizeof path) return false;
    n = snprintf(tmp, sizeof tmp, "%s.tmp", path);
    if (n <= 0 || (size_t)n >= sizeof tmp) return false;

    bool ok = false;
    FILE *f = fopen(tmp, "wb");
    if (f) {
        bool wr = write_layout_entries(f, layout);
        if (fflush(f) != 0) wr = false;
        if (fclose(f) != 0) wr = false;
        if (wr) {
            if (rename(tmp, path) != 0) {  // Windows' rename won't replace an existing file
                remove(path);
                if (rename(tmp, path) == 0) ok = true;
            } else {
                ok = true;
            }
        }
        if (!ok) remove(tmp);
    }
    if (!ok) {  // fallback: write the file directly
        f = fopen(path, "wb");
        if (f) {
            bool wr = write_layout_entries(f, layout);
            if (fflush(f) != 0) wr = false;
            if (fclose(f) != 0) wr = false;
            ok = wr;
        }
    }
    return ok;
}

// The live layout, loaded from touch.txt (or the defaults) on first use.
static const TouchLayout *live_layout(void) {
    if (!s_live_loaded) {
        TouchLayout loaded;
        touch_layout_load(&loaded, effective_aspect(0.0f));
        s_live = loaded;
        s_live_loaded = true;
    }
    return &s_live;
}

const TouchLayout *touch_layout_current(void) { return live_layout(); }

void touch_layout_reload(float aspect) {
    TouchLayout loaded;
    touch_layout_load(&loaded, effective_aspect(aspect));
    s_live = loaded;
    s_live_loaded = true;
}

void touch_layout_reset(float aspect) {
    remove(touch_path());
    make_defaults_live(effective_aspect(aspect));
}

// ---- the layout editor

static TouchLayout s_edit;
static bool s_edit_active;

TouchLayout *touch_edit_layout(void) { return s_edit_active ? &s_edit : NULL; }

bool touch_edit_active(void) { return s_edit_active; }

void touch_edit_begin(float aspect) {
    if (!s_live_loaded) {
        TouchLayout loaded;
        touch_layout_load(&loaded, effective_aspect(aspect));
        s_live = loaded;
        s_live_loaded = true;
    }
    s_edit = s_live;
    s_edit_active = true;
}

void touch_edit_commit(void) {
    if (!s_edit_active) return;
    for (int i = 0; i < TOUCH_CTL_COUNT; i++) {
        s_edit.ctl[i] = checked_entry(s_edit.ctl[i]);
        if (!ctl_can_toggle(i)) s_edit.ctl[i].toggle = false;
    }
    for (int k = 0; k < HUD_TOUCH_COUNT; k++) {
        s_edit.hud_dx[k] = clampf(s_edit.hud_dx[k], -1400.0f, 1400.0f);
        s_edit.hud_dy[k] = clampf(s_edit.hud_dy[k], -800.0f, 800.0f);
    }
    touch_layout_save(&s_edit);
    s_live = s_edit;
    s_live_loaded = true;
    s_edit_active = false;
    touch_fingers_reset();
}

void touch_edit_cancel(void) {
    if (!s_edit_active) return;
    s_edit_active = false;
    touch_fingers_reset();
}

void touch_edit_reset(float aspect) {
    if (!s_edit_active) return;
    touch_layout_defaults(&s_edit, effective_aspect(aspect));
}

// ---- finger tracking

typedef struct {
    bool used;
    int id;
    int ctl;        // the control this finger captured, or -1 (camera drag / ignored)
    bool camera;    // a non-control finger dragging the camera (at most one at a time)
    float x, y;     // latest position, window fractions
    float down_x, down_y;
    float aspect;   // latest window aspect
    float cam_dx, cam_dy;  // camera movement this finger has made since the last touch_input (window-height units)
} TouchFinger;

static TouchFinger s_fingers[TOUCH_MAX_FINGERS];
static TouchFloat s_float;
static bool s_autorun;        // latched forward-only auto-run (left stick slid onto the lock and released, or a tap on it)
static bool s_autorun_armed;  // the left-stick finger is over the lock now: it shows pressed; release latches it
static bool s_rim_run;        // R held this frame from the thumb dragged past the stick's rim (with hysteresis)
static bool s_xa_special;     // X+A press began sheathed: hold the R+X+A special-draw chord until the finger lifts
static bool s_autorun_ok = true;  // the last input state allows auto-run / rim running (hunter, weapon completely sheathed)
static uint32_t s_combo_masks[TOUCH_COMBO_COUNT];  // combined buttons: the game buttons each presses (0: not set)
static char s_combo_labels[TOUCH_COMBO_COUNT][TOUCH_COMBO_LABEL_MAX];
static bool s_show_dpad, s_show_rstick;  // the right stick and D-pad start hidden; their toggle buttons flip these
static bool s_lock_available;            // the lock-on button shows in quests while LockOn is on (host_input sets it)
static unsigned s_wants;  // TOUCH_WANT_* taps queued for the next touch_input
static bool s_latched[TOUCH_CTL_COUNT];  // toggle-mode buttons that are currently held (tapped on, waiting for a tap off)
// Game menu cursor swipe (touch_set_menu): camera-drag deltas become D-pad pulses while a game menu is open.
static bool s_menu_open;
static uint64_t s_menu_now_ns, s_menu_step_ns, s_menu_pulse_until_ns, s_menu_pulse_bits;
static float s_menu_swipe_x, s_menu_swipe_y;

// ---- combined buttons and visibility toggles
void touch_set_combos(const uint32_t masks[TOUCH_COMBO_COUNT], const char *const labels[TOUCH_COMBO_COUNT]) {
    for (int i = 0; i < TOUCH_COMBO_COUNT; i++) {
        s_combo_masks[i] = masks ? masks[i] : 0;
        const char *src = labels ? labels[i] : NULL;
        if (!src || !s_combo_masks[i]) s_combo_labels[i][0] = '\0';
        else {
            size_t n = strlen(src);
            if (n >= sizeof s_combo_labels[i]) n = sizeof s_combo_labels[i] - 1;
            memcpy(s_combo_labels[i], src, n);
            s_combo_labels[i][n] = '\0';
        }
    }
}

bool touch_combo_defined(int index) {
    return index >= 0 && index < TOUCH_COMBO_COUNT && s_combo_masks[index] != 0;
}

const char *touch_combo_label_at(int index, char *buf, size_t size) {
    if (!buf || size == 0) return "";
    if (index < 0 || index >= TOUCH_COMBO_COUNT) {
        buf[0] = '\0';
        return buf;
    }
    if (s_combo_masks[index] && s_combo_labels[index][0])
        snprintf(buf, size, "%s", s_combo_labels[index]);
    else
        snprintf(buf, size, "Combo %d", index + 1);  // (the editor's handle before the button is configured)
    return buf;
}

bool touch_control_toggled(int ctl) {
    if (ctl == TOUCH_CTL_DPAD_TOGGLE) return s_show_dpad;
    if (ctl == TOUCH_CTL_RSTICK_TOGGLE) return s_show_rstick;
    return false;
}

static bool toggle_mode(int ctl) {
    return valid_ctl(ctl) && ctl_can_toggle(ctl) && live_layout()->ctl[ctl].toggle;
}

bool touch_control_toggle_mode(int ctl) { return toggle_mode(ctl); }

void touch_set_lock_available(bool available) { s_lock_available = available; }

static void release_ctl(int ctl) {
    if (valid_ctl(ctl)) s_latched[ctl] = false;
    for (unsigned i = 0; i < TOUCH_MAX_FINGERS; i++)
        if (s_fingers[i].used && s_fingers[i].ctl == ctl) memset(&s_fingers[i], 0, sizeof s_fingers[i]);
}

void touch_set_floating_left(bool enabled) {
    if (s_float.enabled == enabled) return;
    release_ctl(TOUCH_CTL_STICK_L);
    release_ctl(TOUCH_CTL_AUTORUN);
    s_autorun = s_autorun_armed = s_rim_run = false;
    s_float.enabled = enabled;
}

static const TouchLayoutEntry *play_entry(int ctl) {
    return touch_float_entry(&s_float, live_layout(), ctl);
}

void touch_set_show(int ctl, bool shown) {
    if (ctl == TOUCH_CTL_STICK_R) {
        s_show_rstick = shown;
        if (!shown) release_ctl(TOUCH_CTL_STICK_R);
    } else if (ctl == TOUCH_CTL_DPAD) {
        s_show_dpad = shown;
        if (!shown) release_ctl(TOUCH_CTL_DPAD);
    }
}

static TouchFinger *find_finger(int id) {
    for (unsigned i = 0; i < TOUCH_MAX_FINGERS; i++)
        if (s_fingers[i].used && s_fingers[i].id == id) return &s_fingers[i];
    return NULL;
}

// A finger captured ctl for its lifetime (it may have gone hidden since: then it counts for nothing).
static bool ctl_held(int ctl) {
    if (!valid_ctl(ctl) || live_layout()->ctl[ctl].hidden) return false;
    if (toggle_mode(ctl)) return s_latched[ctl];
    for (unsigned i = 0; i < TOUCH_MAX_FINGERS; i++)
        if (s_fingers[i].used && s_fingers[i].ctl == ctl) return true;
    return false;
}
// The slide-lock target: auto-run's control shows only while the left stick is being dragged (the finger can slide
// up to it) or while auto-run is latched, when it shows the on state. Hidden by the layout: never shown or hit.
static bool autorun_shown(void) {
    return s_autorun_ok && (s_autorun || ctl_held(TOUCH_CTL_STICK_L) || ctl_held(TOUCH_CTL_AUTORUN));
}
// Whether a control is on the screen now: not hidden by the layout, the right stick / D-pad shown by their toggles,
// an auto-run target while the left stick is dragged or it is latched, and a combined button once it is configured.
static bool ctl_shown(int ctl) {
    if (!valid_ctl(ctl) || live_layout()->ctl[ctl].hidden) return false;
    if (ctl == TOUCH_CTL_STICK_L && s_float.enabled) return ctl_held(ctl);
    if (ctl == TOUCH_CTL_STICK_R) return s_show_rstick;
    if (ctl == TOUCH_CTL_DPAD) return s_show_dpad;
    if (ctl == TOUCH_CTL_LOCK) return s_lock_available;
    if (ctl == TOUCH_CTL_AUTORUN) return autorun_shown();
    if (ctl >= TOUCH_CTL_COMBO1 && ctl <= TOUCH_CTL_COMBO6) return s_combo_masks[ctl - TOUCH_CTL_COMBO1] != 0;
    return true;
}
// A finger holds the on-screen right stick (and it is shown): it takes the camera over a blank-space drag.
static bool stick_r_active(void) {
    if (!ctl_shown(TOUCH_CTL_STICK_R)) return false;
    for (unsigned i = 0; i < TOUCH_MAX_FINGERS; i++)
        if (s_fingers[i].used && s_fingers[i].ctl == TOUCH_CTL_STICK_R) return true;
    return false;
}
// Auto-run only suits a hunter with the weapon completely sheathed: `drawn` is the complete state (input_view_weapon_drawn),
// true while out, drawing or still in the sheathe animation, since R is a weapon action until the sheathe has finished.
// The Prowler (14) has no run it adds; an unknown class (-1) counts as a hunter and keeps the old policy.
static bool autorun_allowed(int weapon, bool drawn) {
    return weapon != 14 && !(weapon >= 0 && weapon < 14 && drawn);
}

static bool camera_finger_used(void) {
    for (unsigned i = 0; i < TOUCH_MAX_FINGERS; i++)
        if (s_fingers[i].used && s_fingers[i].camera) return true;
    return false;
}

static bool inside_control(float x, float y, float aspect, const TouchLayoutEntry *e) {
    float dx = (x - e->x) * aspect, dy = y - e->y;
    float r = e->size * 0.5f;
    return dx * dx + dy * dy <= r * r;
}

// The visible control whose circle holds (x, y), nearest centre if several; -1 none.
// OHOS: a hardware controller being used hides every touch control but the Home/menu one (overlay keeps the
// settings reachable). host_input pushes the state here; hit-testing and drawing both consult it.
static int s_pad_active;
void touch_set_pad_active(int on) { s_pad_active = on != 0; }
int touch_pad_active(void) { return s_pad_active; }
int touch_controls_effective(int enabled, int hide_with_controller, int controller_connected) {
    return enabled && !(hide_with_controller && controller_connected);
}

int touch_control_at_dist2(float x, float y, float aspect, float *out_d2) {
    float a = effective_aspect(aspect);
    int best = -1;
    float best_d2 = 0.0f;
    for (int i = 0; i < TOUCH_CTL_COUNT; i++) {
        if (s_pad_active && i != TOUCH_CTL_HOME) continue;
        // A floating base and its slide target must not block a second finger's buttons, menu rows or HUD.
        if (s_float.enabled && (i == TOUCH_CTL_STICK_L || (i == TOUCH_CTL_AUTORUN && !s_autorun))) continue;
        if (!ctl_shown(i)) continue;
        const TouchLayoutEntry *e = play_entry(i);
        float dx = (x - e->x) * a, dy = y - e->y;
        float r = e->size * 0.5f;
        float d2 = dx * dx + dy * dy;
        if (d2 <= r * r && (best < 0 || d2 < best_d2)) {
            best = i;
            best_d2 = d2;
        }
    }
    if (best >= 0 && out_d2) *out_d2 = best_d2;
    return best;
}

int touch_control_at(float x, float y, float aspect) {
    return touch_control_at_dist2(x, y, aspect, NULL);
}

void touch_set_menu(bool open, uint64_t now_ns) {
    if (open != s_menu_open) {
        s_menu_swipe_x = s_menu_swipe_y = 0.0f;
        s_menu_step_ns = 0;
        s_menu_pulse_until_ns = 0;
        s_menu_pulse_bits = 0;
    }
    s_menu_open = open;
    s_menu_now_ns = now_ns;
}

void touch_fingers_reset(void) {
    memset(s_fingers, 0, sizeof s_fingers);
    memset(s_latched, 0, sizeof s_latched);
    s_xa_special = false;
    if (s_float.enabled) s_autorun = false;
    s_autorun_armed = false;
    s_rim_run = false;
    s_menu_swipe_x = s_menu_swipe_y = 0.0f;
    s_menu_step_ns = 0;
    s_menu_pulse_until_ns = 0;
    s_menu_pulse_bits = 0;
}

static TouchFinger *begin_finger(int finger, float x, float y, float aspect) {
    if (!isfinite(x) || !isfinite(y)) return NULL;
    TouchFinger *slot = find_finger(finger);
    if (!slot) {
        for (unsigned i = 0; i < TOUCH_MAX_FINGERS; i++)
            if (!s_fingers[i].used) {
                slot = &s_fingers[i];
                break;
            }
        if (!slot) return NULL;  // more than ten fingers: the extra one is not tracked
    }
    memset(slot, 0, sizeof *slot);
    slot->used = true;
    slot->id = finger;
    slot->ctl = -1;
    slot->x = slot->down_x = x;
    slot->y = slot->down_y = y;
    slot->aspect = effective_aspect(aspect);
    return slot;
}

void touch_camera_down(int finger, float x, float y, float aspect) {
    TouchFinger *slot = begin_finger(finger, x, y, aspect);
    if (slot) slot->camera = !camera_finger_used();
}

bool touch_finger_down(int finger, float x, float y, float aspect) {
    TouchFinger *slot = begin_finger(finger, x, y, aspect);
    if (!slot) return true;
    int hit = touch_control_at(x, y, slot->aspect);
    if (hit >= 0) {
        // The sticks and the D-pad take one finger; with one already down the new finger is ignored (it landed on a
        // visible control, so it is not a camera drag either). Buttons and taps accept several fingers at once.
        bool single = hit == TOUCH_CTL_STICK_L || hit == TOUCH_CTL_STICK_R || hit == TOUCH_CTL_DPAD;
        if (!single || !ctl_held(hit)) slot->ctl = hit;
        return true;
    }
    if (touch_float_zone(&s_float, live_layout(), x, y)) {
        if (!ctl_held(TOUCH_CTL_STICK_L)) {
            touch_float_place(&s_float, live_layout(), x, y);
            s_autorun = false;
            slot->ctl = TOUCH_CTL_STICK_L;
        }
        return true;
    }
    slot->camera = !camera_finger_used();
    return false;
}

void touch_finger_motion(int finger, float x, float y, float aspect) {
    TouchFinger *f = find_finger(finger);
    if (!f || !isfinite(x) || !isfinite(y)) return;
    const float a = aspect > 0.1f ? aspect : f->aspect;
    // The camera turns by the finger's movement itself (window-height units), not through the right stick. The
    // movement waits on the finger; touch_input takes the right stick's finger over a blank-space drag finger.
    if (f->camera || f->ctl == TOUCH_CTL_STICK_R) {
        f->cam_dx += (x - f->x) * a;
        f->cam_dy += y - f->y;
    }
    f->x = x;
    f->y = y;
    if (aspect > 0.1f) f->aspect = aspect;
}

static void drop_finger(TouchFinger *f) {
    if (f->ctl == TOUCH_CTL_STICK_L) s_autorun_armed = s_rim_run = false;
    memset(f, 0, sizeof *f);
}

void touch_finger_cancel(int finger) {
    TouchFinger *f = find_finger(finger);
    if (f) drop_finger(f);
}

void touch_finger_up(int finger) {
    TouchFinger *f = find_finger(finger);
    if (!f) return;
    if (f->ctl >= 0 && !live_layout()->ctl[f->ctl].hidden) {
        const TouchLayoutEntry *e = play_entry(f->ctl);
        // Taps act on release, only while the finger is still on the control it captured.
        if (inside_control(f->x, f->y, f->aspect, e)) {
            switch (f->ctl) {
            case TOUCH_CTL_AUTORUN: s_autorun = !s_autorun; break;
            case TOUCH_CTL_RSTICK_TOGGLE: touch_set_show(TOUCH_CTL_STICK_R, !s_show_rstick); break;
            case TOUCH_CTL_DPAD_TOGGLE: touch_set_show(TOUCH_CTL_DPAD, !s_show_dpad); break;
            case TOUCH_CTL_LOCK: s_wants |= TOUCH_WANT_LOCK; break;
            case TOUCH_CTL_CHAT: s_wants |= TOUCH_WANT_CHAT; break;
            case TOUCH_CTL_HOME: s_wants |= TOUCH_WANT_MENU; break;
            case TOUCH_CTL_CAPTURE: s_wants |= TOUCH_WANT_SCREENSHOT; break;
            case TOUCH_CTL_ANVIL: s_wants |= TOUCH_WANT_FORGE; break;
            default: break;  // buttons, sticks and the D-pad are read while held
            }
            // A toggle-mode button flips on release, only when this was the last finger on it (two fingers on the
            // same button are one tap, not two).
            if (toggle_mode(f->ctl) && ctl_shown(f->ctl)) {
                bool other = false;
                for (unsigned i = 0; i < TOUCH_MAX_FINGERS; i++)
                    if (&s_fingers[i] != f && s_fingers[i].used && s_fingers[i].ctl == f->ctl) other = true;
                if (!other) s_latched[f->ctl] = !s_latched[f->ctl];
            }
        }
        // Releasing the left thumb while it is over the lock latches forward-only auto-run. While the finger is still
        // down nothing is latched, so the stick keeps steering normally and can be slid off the lock again.
        if (f->ctl == TOUCH_CTL_STICK_L) {
            const TouchLayoutEntry *ae = play_entry(TOUCH_CTL_AUTORUN);
            if (!ae->hidden && s_autorun_ok && inside_control(f->x, f->y, f->aspect, ae)) s_autorun = true;
        }
    }
    drop_finger(f);
}

// ---- control state

// Raw stick vector in height units, screen coordinates (x right, y down), normalised so that 0.42 * size is 1 and
// clamped to the unit circle. False when no (visible) finger holds the stick.
static bool stick_raw(int ctl, float *nx, float *ny) {
    const TouchFinger *f = NULL;
    for (unsigned i = 0; i < TOUCH_MAX_FINGERS && !f; i++)
        if (s_fingers[i].used && s_fingers[i].ctl == ctl) f = &s_fingers[i];
    if (!f) return false;
    const TouchLayoutEntry *e = play_entry(ctl);
    if (e->hidden || (ctl == TOUCH_CTL_STICK_R && !s_show_rstick)) return false;
    float full = TOUCH_STICK_FULL * e->size;
    if (!(full > 1e-6f)) full = 1e-6f;
    float x = ((f->x - e->x) * f->aspect) / full;
    float y = (f->y - e->y) / full;
    float len = hypotf(x, y);
    if (len > 1.0f) {
        x /= len;
        y /= len;
    }
    if (nx) *nx = x;
    if (ny) *ny = y;
    return true;
}

// Normalise a stick-style vector (already clamped to the unit circle) with its deadzone: the magnitude goes
// (len - dead) / (1 - dead), so just past the deadzone the axes are near 0 and full deflection is 1.
static void deadzone_map(float x, float y, float dead, float *ox, float *oy) {
    float len = hypotf(x, y);
    if (!(len > dead)) {
        *ox = 0.0f;
        *oy = 0.0f;
        return;
    }
    float m = (len - dead) / (1.0f - dead);
    if (m > 1.0f) m = 1.0f;
    *ox = x / len * m;
    *oy = y / len * m;
}

// A stick's output vector (screen coordinates, -1..1 each), the deadzone applied; false when no finger holds it.
static bool stick_axis(int ctl, float *ax, float *ay) {
    float x, y;
    if (!stick_raw(ctl, &x, &y)) {
        if (ax) *ax = 0.0f;
        if (ay) *ay = 0.0f;
        return false;
    }
    deadzone_map(x, y, TOUCH_STICK_DEAD, ax, ay);
    return true;
}

// -1..1 -> -32767..32767, rounded to the nearest step.
static int axis_int(float v) {
    if (!isfinite(v)) return 0;
    float s = v * 32767.0f;
    if (s > 32767.0f) s = 32767.0f;
    if (s < -32767.0f) s = -32767.0f;
    return (int)lroundf(s);
}

// What the held buttons make. The XA button is the special-draw button while sheathed: every weapon has an X+A+R
// unsheathe action (the Valor Long Sword's draw Guard Point, a shield weapon's guard draw, the Great Sword's special
// draw, etc.), so a sheathed press sends R+X+A and keeps that chord until released, even if the draw finishes while
// the finger is still down. Once drawn it is the weapon's X+A action; Hammer and Insect Glaive, whose drawn icon is
// their plain X icon (they have no X+A action), send only X, and a Prowler sends X+A (nyan-xa). Unknown weapon keeps
// X+A (before the hunter is known).
// (weapon order: actions.h / runtime/touch_icons.h: 0 GS, 2 Hammer, 12 Insect Glaive, 14 Prowler.)
static uint64_t button_bits_now(int weapon, bool drawn) {
    enum { WEAPON_HAMMER = 2, WEAPON_INSECT_GLAIVE = 12 };
    static const struct { int ctl; int btn; } map[] = {
        {TOUCH_CTL_A, BTN_A},       {TOUCH_CTL_B, BTN_B},       {TOUCH_CTL_X, BTN_X},     {TOUCH_CTL_Y, BTN_Y},
        {TOUCH_CTL_L, BTN_L},       {TOUCH_CTL_R, BTN_R},       {TOUCH_CTL_ZL, BTN_ZL},   {TOUCH_CTL_ZR, BTN_ZR},
        {TOUCH_CTL_PLUS, BTN_PLUS}, {TOUCH_CTL_MINUS, BTN_MINUS}, {TOUCH_CTL_L3, BTN_LSTICK}, {TOUCH_CTL_R3, BTN_RSTICK},
    };
    uint64_t b = 0;
    for (size_t i = 0; i < sizeof map / sizeof map[0]; i++)
        if (ctl_held(map[i].ctl)) b |= 1ull << map[i].btn;
    if (ctl_held(TOUCH_CTL_XA)) {
        const bool hunter = weapon >= 0 && weapon < 14;
        if (hunter && (s_xa_special || !drawn))
            b |= (1ull << BTN_R) | (1ull << BTN_X) | (1ull << BTN_A);
        else if (hunter && (weapon == WEAPON_HAMMER || weapon == WEAPON_INSECT_GLAIVE))
            b |= 1ull << BTN_X;
        else
            b |= (1ull << BTN_X) | (1ull << BTN_A);
    }
    for (int i = 0; i < TOUCH_COMBO_COUNT; i++)
        if (s_combo_masks[i] && ctl_held(TOUCH_CTL_COMBO1 + i)) b |= s_combo_masks[i];
    return b;
}

// One direction even on a diagonal: moving a row must not also turn the page.
static uint64_t direction_bit(float dx, float dy) {
    if (fabsf(dx) >= fabsf(dy)) return 1ull << (dx > 0 ? BTN_RIGHT : BTN_LEFT);
    return 1ull << (dy < 0 ? BTN_UP : BTN_DOWN);
}

static uint64_t dpad_bits_now(void) {
    uint64_t b = 0;
    const TouchLayoutEntry *e = &live_layout()->ctl[TOUCH_CTL_DPAD];
    if (e->hidden || !s_show_dpad) return 0;
    float r = e->size * 0.5f;
    for (unsigned i = 0; i < TOUCH_MAX_FINGERS; i++) {
        const TouchFinger *f = &s_fingers[i];
        if (!f->used || f->ctl != TOUCH_CTL_DPAD) continue;
        float dx = (f->x - e->x) * f->aspect, dy = f->y - e->y;
        if (hypotf(dx, dy) > TOUCH_DPAD_DEAD * r) b |= direction_bit(dx, dy);
    }
    return b;
}

unsigned touch_input(uint64_t *buttons, int *lx, int *ly, int *rx, int *ry, float *cam_dx, float *cam_dy, int weapon,
                     bool drawn, bool active, bool menu_stick) {
    unsigned wants = s_wants;
    s_wants = 0;
    if (cam_dx) *cam_dx = 0.0f;
    if (cam_dy) *cam_dy = 0.0f;
    s_autorun_ok = !menu_stick && autorun_allowed(weapon, drawn);
    if (!active) {
        s_autorun = false, s_autorun_armed = false, s_rim_run = false, s_xa_special = false;  // (a menu or anything else taking the controls)
        memset(s_latched, 0, sizeof s_latched);
        for (unsigned i = 0; i < TOUCH_MAX_FINGERS; i++) s_fingers[i].cam_dx = s_fingers[i].cam_dy = 0.0f;
        s_menu_swipe_x = s_menu_swipe_y = 0.0f;
        s_menu_step_ns = 0;
        s_menu_pulse_until_ns = 0;
        s_menu_pulse_bits = 0;
        return 0;
    }
    // A toggle latch only lives while its control is a shown toggle-mode button.
    for (int ctl = 0; ctl < TOUCH_CTL_COUNT; ctl++)
        if (s_latched[ctl] && (!toggle_mode(ctl) || !ctl_shown(ctl))) s_latched[ctl] = false;
    const bool menu_nav = s_menu_open;
    const uint64_t now = s_menu_now_ns;
    // The camera movement this frame: the on-screen right stick's finger while it is held, else the blank-space
    // drag finger. Every finger's pending movement is consumed (a drag ignored while the stick holds is dropped).
    // While a game menu is open, a blank-space drag steps the menu cursor with D-pad pulses instead (no camera delta).
    {
        const bool stick = stick_r_active();
        float cx = 0.0f, cy = 0.0f, mx = 0.0f, my = 0.0f;
        bool camera_drag = false;
        for (unsigned i = 0; i < TOUCH_MAX_FINGERS; i++) {
            TouchFinger *f = &s_fingers[i];
            if (f->used && f->camera) camera_drag = true;
            if (!menu_nav && f->used && ((stick && f->ctl == TOUCH_CTL_STICK_R) || (!stick && f->camera))) {
                cx += f->cam_dx;
                cy += f->cam_dy;
            } else if (menu_nav && f->used && f->camera) {
                mx += f->cam_dx;
                my += f->cam_dy;
            }
            f->cam_dx = f->cam_dy = 0.0f;
        }
        if (menu_nav) {
            if (!camera_drag) {
                s_menu_swipe_x = s_menu_swipe_y = 0.0f;
            } else {
                s_menu_swipe_x += mx;
                s_menu_swipe_y += my;
                const float ax = fabsf(s_menu_swipe_x), ay = fabsf(s_menu_swipe_y);
                if (now >= s_menu_step_ns && (ax >= TOUCH_MENU_STEP || ay >= TOUCH_MENU_STEP)) {
                    const bool across = ax > ay;
                    s_menu_pulse_bits = 1ull << (across ? (s_menu_swipe_x > 0 ? BTN_RIGHT : BTN_LEFT)
                                                        : (s_menu_swipe_y > 0 ? BTN_DOWN : BTN_UP));
                    s_menu_pulse_until_ns = now + TOUCH_MENU_PULSE_NS;
                    s_menu_step_ns = now + TOUCH_MENU_GAP_NS;
                    if (across) {
                        s_menu_swipe_x -= copysignf(TOUCH_MENU_STEP, s_menu_swipe_x);
                        s_menu_swipe_y = 0.0f;
                    } else {
                        s_menu_swipe_y -= copysignf(TOUCH_MENU_STEP, s_menu_swipe_y);
                        s_menu_swipe_x = 0.0f;
                    }
                }
            }
        } else {
            s_menu_swipe_x = s_menu_swipe_y = 0.0f;
            s_menu_step_ns = 0;
            s_menu_pulse_until_ns = 0;
            s_menu_pulse_bits = 0;
            if (cam_dx) *cam_dx = cx;
            if (cam_dy) *cam_dy = cy;
        }
    }

    uint64_t b = buttons ? *buttons : 0;
    int ax_l = lx ? *lx : 0, ay_l = ly ? *ly : 0;
    int ax_r = rx ? *rx : 0, ay_r = ry ? *ry : 0;

    // Buttons, XA and the D-pad. A sheathed hunter's XA press starts the R+X+A special-draw chord and latches it
    // until the finger lifts; resetting here also covers a press that began before a state change.
    if (ctl_held(TOUCH_CTL_XA)) {
        if (weapon >= 0 && weapon < 14 && !drawn) s_xa_special = true;
    } else {
        s_xa_special = false;
    }
    b |= button_bits_now(weapon, drawn);
    b |= dpad_bits_now();
    if (menu_nav && s_menu_pulse_bits && now < s_menu_pulse_until_ns) b |= s_menu_pulse_bits;

    // The left stick: screen y down -> stick y up.
    float lvx = 0.0f, lvy = 0.0f;
    const bool lheld = stick_axis(TOUCH_CTL_STICK_L, &lvx, &lvy);
    if (lheld && menu_stick) {
        const uint64_t directions = (1ull << BTN_UP) | (1ull << BTN_DOWN) | (1ull << BTN_LEFT) | (1ull << BTN_RIGHT);
        if (!(b & directions) && hypotf(lvx, lvy) > 0.5f) b |= direction_bit(lvx, lvy);
    } else if (lheld) {
        ax_l += axis_int(lvx);
        ay_l += axis_int(-lvy);
    }
    // Auto-run (the padlock): the lock shows while the left stick is dragged. Sliding the left-stick finger over it
    // only arms it (the lock shows pressed); the latch takes effect when that finger is lifted there. While the finger
    // is still down nothing is forced, so the stick keeps steering and the finger can slide off the lock again. Once
    // latched, auto-run holds forward by itself and R (a running hunter); a new touch of the left stick or a tap on
    // the lock turns it off; a drawn weapon or a Prowler turns it off (R would be a weapon action). A new touch of the
    // stick is never the latching finger, because the latching finger has just lifted.
    if (s_autorun && (!s_autorun_ok || ctl_held(TOUCH_CTL_STICK_L))) s_autorun = false;
    s_autorun_armed = false;
    if (s_autorun_ok && !s_autorun) {
        const TouchLayoutEntry *e = play_entry(TOUCH_CTL_AUTORUN);
        if (!e->hidden) {
            for (unsigned i = 0; i < TOUCH_MAX_FINGERS; i++) {
                const TouchFinger *f = &s_fingers[i];
                if (f->used && f->ctl == TOUCH_CTL_STICK_L && inside_control(f->x, f->y, f->aspect, e)) {
                    s_autorun_armed = true;
                    break;
                }
            }
        }
    }
    if (s_autorun) {
        ay_l += 32767;
        bool hunter = weapon == -1 || (weapon >= 0 && weapon < 14);
        if (hunter && !drawn) b |= 1ull << BTN_R;  // (only once completely sheathed)
    }

    // Rim run: pushing the left thumb past the stick's rim holds the game's R (sprinting; the stick still steers) with
    // hysteresis, only while a hunter's weapon is completely sheathed. Inside the rim the stick only walks. The lock
    // is at 1.6+ radii from the stick, so sliding up to it already runs; releasing there then keeps the direction.
    bool rim = false;
    if (s_autorun_ok && lheld && !s_autorun) {
        const TouchLayoutEntry *e = play_entry(TOUCH_CTL_STICK_L);
        const TouchFinger *sf = NULL;
        for (unsigned i = 0; i < TOUCH_MAX_FINGERS && !sf; i++)
            if (s_fingers[i].used && s_fingers[i].ctl == TOUCH_CTL_STICK_L) sf = &s_fingers[i];
        if (sf && !e->hidden && e->size > 0.0f) {
            const float r = e->size * 0.5f;  // the stick's base radius
            const float dx = (sf->x - e->x) * sf->aspect, dy = sf->y - e->y;
            const float dist = hypotf(dx, dy), mag = hypotf(lvx, lvy);
            rim = mag > TOUCH_RUN_MIN_AXIS && dist > r * (s_rim_run ? TOUCH_RUN_HOLD : TOUCH_RUN_START);
        }
    }
    s_rim_run = rim;
    if (rim) b |= 1ull << BTN_R;

    ax_l = clamp_axis(ax_l);
    ay_l = clamp_axis(ay_l);
    ax_r = clamp_axis(ax_r);
    ay_r = clamp_axis(ay_r);
    if (buttons) *buttons = b;
    if (lx) *lx = ax_l;
    if (ly) *ly = ay_l;
    if (rx) *rx = ax_r;
    if (ry) *ry = ay_r;
    return wants;
}

// ---- state for the HUD

bool touch_control_rect(int ctl, float display_w, float display_h, float *cx, float *cy, float *r) {
    if (!ctl_shown(ctl)) return false;  // (layout hidden, right stick / D-pad toggles, autorun, unset combos)
    const TouchLayoutEntry *e = play_entry(ctl);
    if (cx) *cx = e->x * display_w;
    if (cy) *cy = e->y * display_h;
    if (r) *r = e->size * display_h * 0.5f;
    return true;
}

bool touch_edit_rect(int ctl, float display_w, float display_h, float *cx, float *cy, float *r) {
    if (!s_edit_active || !valid_ctl(ctl)) return false;
    const TouchLayoutEntry *e = &s_edit.ctl[ctl];  // hidden ones too: the editor shows them so they can be restored
    if (cx) *cx = e->x * display_w;
    if (cy) *cy = e->y * display_h;
    if (r) *r = e->size * display_h * 0.5f;
    return true;
}

bool touch_control_pressed(int ctl) {
    if (!valid_ctl(ctl) || !ctl_shown(ctl)) return false;
    if (ctl == TOUCH_CTL_AUTORUN) return s_autorun || s_autorun_armed || ctl_held(ctl);
    return ctl_held(ctl);
}

void touch_stick_offset(int ctl, float *dx, float *dy) {
    float x = 0.0f, y = 0.0f;
    if (ctl == TOUCH_CTL_STICK_L) stick_axis(TOUCH_CTL_STICK_L, &x, &y);
    else if (ctl == TOUCH_CTL_STICK_R) stick_axis(TOUCH_CTL_STICK_R, &x, &y);
    if (dx) *dx = x;
    if (dy) *dy = y;
}

bool touch_camera_dragging(void) {
    if (stick_r_active()) return true;
    for (unsigned i = 0; i < TOUCH_MAX_FINGERS; i++)
        if (s_fingers[i].used && s_fingers[i].camera) return true;
    return false;
}

bool touch_autorun_on(void) { return s_autorun; }
