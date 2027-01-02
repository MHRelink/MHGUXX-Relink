// Host-only unit test of the on-screen touch controls (runtime/touch.c): the default layout, touch.txt
// save/load/parse, finger tracking, the gamepad state touch_input makes, camera drag, auto-run and the layout
// editor. No game files, no window, no SDL. Build:
//   gcc -std=c11 -O2 -Iruntime tests/test_touch.c runtime/touch.c -lm -o /tmp/test_touch && /tmp/test_touch
#define _POSIX_C_SOURCE 200809L

#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <direct.h>
#define TEST_MKDIR(p) _mkdir(p)
#define TEST_RMDIR(p) _rmdir(p)
#define TEST_CHDIR(p) _chdir(p)
#define TEST_GETCWD(b, n) _getcwd((b), (n))
static void set_env(const char *k, const char *v) { _putenv_s(k, v ? v : ""); }
#else
#include <sys/stat.h>
#include <unistd.h>
#define TEST_MKDIR(p) mkdir((p), 0700)
#define TEST_RMDIR(p) rmdir(p)
#define TEST_CHDIR(p) chdir(p)
#define TEST_GETCWD(b, n) getcwd((b), (n))
static void set_env(const char *k, const char *v) {
    if (v) setenv(k, v, 1);
    else unsetenv(k);
}
#endif

#include "touch.h"
#include "hle/input.h"

#define TMP_DIR "test_touch_tmp"
#define TMP_PATH TMP_DIR "/touch.txt"
#define TMP_TMP_PATH TMP_DIR "/touch.txt.tmp"
#define TMP_CFG_DIR TMP_DIR "/cfg"
#define TMP_CFG_INI TMP_CFG_DIR "/mhguxx-relink.ini"
#define TMP_CFG_TOUCH TMP_CFG_DIR "/touch.txt"

static int failures, checks;
#define CHECK(cond, ...)                                                                                               \
    do {                                                                                                               \
        checks++;                                                                                                      \
        if (!(cond)) {                                                                                                 \
            failures++;                                                                                                \
            printf("FAIL %s:%d: ", __FILE__, __LINE__);                                                                \
            printf(__VA_ARGS__);                                                                                       \
            printf("\n");                                                                                              \
        }                                                                                                              \
    } while (0)

// ---- helpers

static float asp_16_9(void) { return 16.0f / 9.0f; }
static float asp_20_9(void) { return 20.0f / 9.0f; }
static float asp_4_3(void) { return 4.0f / 3.0f; }

static bool nearf(float a, float b, float eps) { return fabsf(a - b) <= eps; }
static float clamp01f(float v) { return v < 0.0f ? 0.0f : v > 1.0f ? 1.0f : v; }
static int expect_axis(float v) { return (int)lroundf(v * 32767.0f); }
static int iabs(int v) { return v < 0 ? -v : v; }

static bool write_text(const char *path, const char *text) {
    FILE *f = fopen(path, "wb");
    if (!f) return false;
    bool ok = fputs(text, f) >= 0;
    if (fclose(f) != 0) ok = false;
    return ok;
}

static char *read_text(const char *path) {
    static char buf[32768];
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    size_t n = fread(buf, 1, sizeof buf - 1, f);
    buf[n] = 0;
    fclose(f);
    return buf;
}

static bool file_exists(const char *path) {
    FILE *f = fopen(path, "rb");
    if (!f) return false;
    fclose(f);
    return true;
}

typedef struct {
    uint64_t b;
    int lx, ly, rx, ry;
    float cdx, cdy;  // camera movement since the last frame, window-height units (x right, y down)
} State;

static State state_zero(void) {
    State s = {0, 0, 0, 0, 0, 0.0f, 0.0f};
    return s;
}

// touch_input with the caller's physical inputs as in *s (which it adds to).
static unsigned frame(State *s, int weapon, bool drawn, bool active) {
    return touch_input(&s->b, &s->lx, &s->ly, &s->rx, &s->ry, &s->cdx, &s->cdy, weapon, drawn, active, false);
}

// A frame with no physical inputs.
static unsigned frame_zero(State *s, int weapon, bool drawn) {
    *s = state_zero();
    return frame(s, weapon, drawn, true);
}

static void ctl_center(int ctl, float *x, float *y) {
    const TouchLayoutEntry *e = &touch_layout_current()->ctl[ctl];
    if (x) *x = e->x;
    if (y) *y = e->y;
}

static void finger_down_ctl(int id, int ctl) {
    float x, y;
    ctl_center(ctl, &x, &y);
    touch_finger_down(id, x, y, touch_aspect());
}

// Move a finger to dxh, dyh (window-height units) from the centre of control ctl.
static void finger_move_ctl(int id, int ctl, float dxh, float dyh) {
    const TouchLayoutEntry *e = &touch_layout_current()->ctl[ctl];
    float a = touch_aspect();
    touch_finger_motion(id, e->x + dxh / a, e->y + dyh, a);
}
static void finger_move_to_ctl(int id, int ctl) {
    const TouchLayoutEntry *e = &touch_layout_current()->ctl[ctl];
    touch_finger_motion(id, e->x, e->y, touch_aspect());
}

static void tap_ctl(int id, int ctl) {
    finger_down_ctl(id, ctl);
    touch_finger_up(id);
}

// Clean state for a test: temporary touch.txt, no MHGU_CONFIG, default 16:9 live layout, no fingers, no auto-run,
// no pending taps.
static void fresh(void) {
    set_env("MHGU_TOUCH_PATH", TMP_PATH);
    set_env("MHGU_CONFIG", NULL);
    touch_set_floating_left(false);
    touch_fingers_reset();
    touch_set_menu(false, 0);
    State s = state_zero();
    frame(&s, -1, false, false);  // clears auto-run and pending taps
    touch_layout_reset(asp_16_9());
    touch_set_aspect(asp_16_9());
    // Most tests drive the right stick and D-pad; the game starts with them hidden behind their toggle buttons.
    touch_set_show(TOUCH_CTL_STICK_R, true);
    touch_set_show(TOUCH_CTL_DPAD, true);
    touch_set_lock_available(true);
    touch_set_combos(NULL, NULL);
    (void)remove(TMP_TMP_PATH);
}

// The defaults, written out again here on purpose: the test must not trust runtime/touch.c's own tables.
// Wide: aspect >= 1.6; narrow: aspect < 1.6.
enum { TL, TR, TC };
typedef struct {
    const char *name;
    int anchor;
    float xh, yh, size;
    bool hidden;
} TestDef;

static const TestDef defs_wide[TOUCH_CTL_COUNT] = {
    {"stick_l", TL, 0.205f, 0.735f, 0.320f, false}, {"stick_r", TR, 0.600f, 0.735f, 0.280f, false},
    {"a", TR, 0.135f, 0.680f, 0.115f, false},       {"b", TR, 0.230f, 0.775f, 0.115f, false},
    {"x", TR, 0.230f, 0.585f, 0.115f, false},       {"y", TR, 0.325f, 0.680f, 0.115f, false},
    {"xa", TR, 0.455f, 0.540f, 0.095f, false},      {"l", TR, 0.440f, 0.110f, 0.100f, false},
    {"r", TR, 0.170f, 0.110f, 0.100f, false},       {"zl", TR, 0.440f, 0.250f, 0.100f, false},
    {"zr", TR, 0.170f, 0.250f, 0.100f, false},      {"plus", TC, 0.090f, 0.085f, 0.085f, false},
    {"minus", TC, -0.090f, 0.085f, 0.085f, false},  {"dpad", TL, 0.620f, 0.800f, 0.200f, false},
    {"l3", TL, 0.330f, 0.940f, 0.070f, false},      {"r3", TR, 0.600f, 0.940f, 0.070f, false},
    {"autorun", TL, 0.205f, 0.470f, 0.085f, false}, {"home", TL, 0.070f, 0.075f, 0.080f, false},
    {"capture", TL, 0.070f, 0.285f, 0.070f, true},  {"anvil", TL, 0.070f, 0.180f, 0.070f, false},
    {"combo1", TC, -0.095f, 0.360f, 0.085f, false}, {"combo2", TC, -0.095f, 0.470f, 0.085f, false},
    {"combo3", TC, -0.095f, 0.580f, 0.085f, false}, {"combo4", TC, 0.085f, 0.360f, 0.085f, false},
    {"combo5", TC, 0.085f, 0.470f, 0.085f, false},  {"combo6", TC, 0.085f, 0.580f, 0.085f, false},
    {"right_stick_toggle", TC, 0.050f, 0.900f, 0.075f, false},
    {"dpad_toggle", TC, -0.050f, 0.900f, 0.075f, false},
    {"lock", TR, 0.200f, 0.500f, 0.048f, false},
    {"chat", TL, 0.165f, 0.075f, 0.070f, false},
};
static const TestDef defs_narrow[TOUCH_CTL_COUNT] = {
    {"stick_l", TL, 0.205f, 0.735f, 0.300f, false}, {"stick_r", TR, 0.500f, 0.735f, 0.240f, false},
    {"a", TR, 0.125f, 0.680f, 0.110f, false},       {"b", TR, 0.220f, 0.775f, 0.110f, false},
    {"x", TR, 0.220f, 0.585f, 0.110f, false},       {"y", TR, 0.315f, 0.680f, 0.110f, false},
    {"xa", TR, 0.400f, 0.550f, 0.090f, false},      {"l", TR, 0.420f, 0.110f, 0.095f, false},
    {"r", TR, 0.170f, 0.110f, 0.095f, false},       {"zl", TR, 0.420f, 0.250f, 0.095f, false},
    {"zr", TR, 0.170f, 0.250f, 0.095f, false},      {"plus", TC, 0.090f, 0.085f, 0.085f, false},
    {"minus", TC, -0.090f, 0.085f, 0.085f, false},  {"dpad", TL, 0.600f, 0.800f, 0.180f, false},
    {"l3", TL, 0.330f, 0.940f, 0.070f, false},      {"r3", TR, 0.500f, 0.940f, 0.070f, false},
    {"autorun", TL, 0.205f, 0.470f, 0.085f, false}, {"home", TL, 0.070f, 0.075f, 0.080f, false},
    {"capture", TL, 0.070f, 0.285f, 0.070f, true},  {"anvil", TL, 0.070f, 0.180f, 0.070f, false},
    {"combo1", TC, -0.095f, 0.360f, 0.085f, false}, {"combo2", TC, -0.095f, 0.470f, 0.085f, false},
    {"combo3", TC, -0.095f, 0.580f, 0.085f, false}, {"combo4", TC, 0.085f, 0.360f, 0.085f, false},
    {"combo5", TC, 0.085f, 0.470f, 0.085f, false},  {"combo6", TC, 0.085f, 0.580f, 0.085f, false},
    {"right_stick_toggle", TC, 0.1033f, 0.900f, 0.070f, false},
    {"dpad_toggle", TC, 0.0283f, 0.900f, 0.070f, false},
    {"lock", TR, 0.200f, 0.500f, 0.048f, false},
    {"chat", TL, 0.165f, 0.075f, 0.070f, false},
};

static const TestDef *test_defs(float aspect) { return aspect >= 1.60f ? defs_wide : defs_narrow; }
static const TestDef *const defs = defs_wide;  // (both tables have the same names: messages and lookups by ctl)

static float expected_xh(const TestDef *d, float aspect) {
    return d->anchor == TR ? aspect - d->xh : d->anchor == TC ? aspect * 0.5f + d->xh : d->xh;
}

static void check_defaults(const TouchLayout *l, float aspect, const char *what) {
    const TestDef *defs = test_defs(aspect);
    for (int i = 0; i < TOUCH_CTL_COUNT; i++) {
        const TestDef *d = &defs[i];
        float ex = clamp01f(expected_xh(d, aspect) / aspect), ey = clamp01f(d->yh);
        CHECK(nearf(l->ctl[i].x, ex, 2e-6f), "%s: %s x %g, want %g", what, d->name, (double)l->ctl[i].x, (double)ex);
        CHECK(nearf(l->ctl[i].y, ey, 2e-6f), "%s: %s y %g, want %g", what, d->name, (double)l->ctl[i].y, (double)ey);
        CHECK(nearf(l->ctl[i].size, d->size, 1e-6f), "%s: %s size %g, want %g", what, d->name, (double)l->ctl[i].size,
              (double)d->size);
        CHECK(l->ctl[i].hidden == d->hidden, "%s: %s hidden %d, want %d", what, d->name, (int)l->ctl[i].hidden,
              (int)d->hidden);
    }
}

static void check_layout_close(const TouchLayout *a, const TouchLayout *b, float eps, const char *what) {
    for (int i = 0; i < TOUCH_CTL_COUNT; i++) {
        const TestDef *defs = defs_wide;
        CHECK(nearf(a->ctl[i].x, b->ctl[i].x, eps), "%s: %s x %g, want %g", what, defs[i].name, (double)a->ctl[i].x,
              (double)b->ctl[i].x);
        CHECK(nearf(a->ctl[i].y, b->ctl[i].y, eps), "%s: %s y %g, want %g", what, defs[i].name, (double)a->ctl[i].y,
              (double)b->ctl[i].y);
        CHECK(nearf(a->ctl[i].size, b->ctl[i].size, eps), "%s: %s size %g, want %g", what, defs[i].name,
              (double)a->ctl[i].size, (double)b->ctl[i].size);
        CHECK(a->ctl[i].hidden == b->ctl[i].hidden, "%s: %s hidden %d, want %d", what, defs[i].name,
              (int)a->ctl[i].hidden, (int)b->ctl[i].hidden);
        CHECK(a->ctl[i].toggle == b->ctl[i].toggle, "%s: %s toggle %d, want %d", what, defs[i].name,
              (int)a->ctl[i].toggle, (int)b->ctl[i].toggle);
    }
    for (int k = 0; k < HUD_TOUCH_COUNT; k++) {
        CHECK(nearf(a->hud_dx[k], b->hud_dx[k], eps), "%s: hud_dx[%d] %g, want %g", what, k, (double)a->hud_dx[k],
              (double)b->hud_dx[k]);
        CHECK(nearf(a->hud_dy[k], b->hud_dy[k], eps), "%s: hud_dy[%d] %g, want %g", what, k, (double)a->hud_dy[k],
              (double)b->hud_dy[k]);
    }
    for (int i = 0; i < TOUCH_DISPLAY_COUNT; i++) {
        const TouchDisplayPos x = a->display[i], y = b->display[i];
        CHECK(x.placed == y.placed && nearf(x.x, y.x, eps) && nearf(x.y, y.y, eps), "%s: display[%d]", what, i);
    }
}

// ---- tests

// First test: the live layout has not been loaded yet. touch_edit_begin(aspect) must load it for that aspect.
static void test_edit_begin_lazy_load(void) {
    set_env("MHGU_TOUCH_PATH", TMP_PATH);
    set_env("MHGU_CONFIG", NULL);
    (void)remove(TMP_PATH);
    CHECK(write_text(TMP_PATH, "stick_l 0.5 0.5 0.2 0\n"), "write lazy-load fixture");
    touch_edit_begin(asp_20_9());
    TouchLayout *e = touch_edit_layout();
    CHECK(e != NULL, "edit layout after begin");
    if (e) {
        CHECK(nearf(e->ctl[TOUCH_CTL_STICK_L].x, 0.5f, 1e-6f), "file entry loaded: stick_l x=%g",
              (double)e->ctl[TOUCH_CTL_STICK_L].x);
        CHECK(nearf(e->ctl[TOUCH_CTL_STICK_R].x, (asp_20_9() - 0.6f) / asp_20_9(), 2e-5f),
              "defaults loaded for the begin aspect: stick_r x=%g", (double)e->ctl[TOUCH_CTL_STICK_R].x);
        CHECK(e->ctl[TOUCH_CTL_CAPTURE].hidden && !e->ctl[TOUCH_CTL_ANVIL].hidden,
              "default hidden flag (capture hidden, anvil shown for Forge's menu)");
    }
    touch_edit_cancel();
    const TouchLayout *live = touch_layout_current();
    CHECK(nearf(live->ctl[TOUCH_CTL_STICK_L].x, 0.5f, 1e-6f), "begin made the loaded layout live");
    CHECK(nearf(live->ctl[TOUCH_CTL_STICK_R].x, (asp_20_9() - 0.6f) / asp_20_9(), 2e-5f), "live anchor matches begin aspect");
    set_env("MHGU_TOUCH_PATH", TMP_PATH);
    touch_set_aspect(asp_16_9());
    fresh();
}

static void test_registry_and_names(void) {
    fresh();
    CHECK(touch_control_count() == TOUCH_CTL_COUNT, "count %d", touch_control_count());
    for (int i = 0; i < TOUCH_CTL_COUNT; i++) {
        CHECK(touch_control_name(i) && !strcmp(touch_control_name(i), defs_wide[i].name), "name %d: %s", i,
              touch_control_name(i) ? touch_control_name(i) : "(null)");
        CHECK(touch_control_find(defs_wide[i].name) == i, "find(%s) = %d", defs_wide[i].name,
              touch_control_find(defs_wide[i].name));
    }
    CHECK(touch_control_name(-1) == NULL && touch_control_name(TOUCH_CTL_COUNT) == NULL, "bad ctl name NULL");
    CHECK(touch_control_find("nope") == -1, "unknown name -1");
    CHECK(touch_control_find("") == -1, "empty name -1");
    CHECK(touch_control_find(NULL) == -1, "NULL name -1");
    CHECK(!strcmp(touch_control_name(TOUCH_CTL_STICK_L), "stick_l"), "stick_l first");
    CHECK(!strcmp(touch_control_name(TOUCH_CTL_XA), "xa"), "xa at its enum");
    CHECK(!strcmp(touch_control_name(TOUCH_CTL_AUTORUN), "autorun"), "autorun at its enum");
    CHECK(!strcmp(touch_control_name(TOUCH_CTL_ANVIL), "anvil"), "anvil at its enum");
    CHECK(!strcmp(touch_control_name(TOUCH_CTL_COMBO1), "combo1"), "combo1 at its enum");
    CHECK(!strcmp(touch_control_name(TOUCH_CTL_COMBO6), "combo6"), "combo6 at its enum");
    CHECK(!strcmp(touch_control_name(TOUCH_CTL_RSTICK_TOGGLE), "right_stick_toggle"), "right_stick_toggle at its enum");
    CHECK(!strcmp(touch_control_name(TOUCH_CTL_DPAD_TOGGLE), "dpad_toggle"), "dpad_toggle at its enum");
    CHECK(!strcmp(touch_control_name(TOUCH_CTL_LOCK), "lock"), "lock at its enum");
    CHECK(!strcmp(touch_control_name(TOUCH_CTL_CHAT), "chat"), "chat at its enum");
}

// The defaults must not overlap each other (height units) and their circles must stay inside the window.
static void check_no_overlap(const TouchLayout *l, float aspect, const char *what) {
    const TestDef *defs = test_defs(aspect);
    for (int i = 0; i < TOUCH_CTL_COUNT; i++) {
        if (l->ctl[i].hidden) continue;
        float xi = l->ctl[i].x * aspect, yi = l->ctl[i].y, ri = l->ctl[i].size * 0.5f;
        for (int j = i + 1; j < TOUCH_CTL_COUNT; j++) {
            if (l->ctl[j].hidden) continue;
            float xj = l->ctl[j].x * aspect, yj = l->ctl[j].y, rj = l->ctl[j].size * 0.5f;
            float d = hypotf(xi - xj, yi - yj);
            CHECK(d >= ri + rj - 1e-5f, "%s: %s and %s overlap: distance %g < radii %g", what, defs[i].name,
                  defs[j].name, (double)d, (double)(ri + rj));
        }
    }
    for (int i = 0; i < TOUCH_CTL_COUNT; i++) {
        float r = l->ctl[i].size * 0.5f, rx = r / aspect;
        CHECK(l->ctl[i].x - rx >= -1e-5f && l->ctl[i].x + rx <= 1.0f + 1e-5f,
              "%s: %s circle outside the window across: x %g +- %g", what, defs[i].name, (double)l->ctl[i].x,
              (double)rx);
        CHECK(l->ctl[i].y - r >= -1e-5f && l->ctl[i].y + r <= 1.0f + 1e-5f,
              "%s: %s circle outside the window down: y %g +- %g", what, defs[i].name, (double)l->ctl[i].y, (double)r);
    }
}

static void test_defaults(void) {
    const float aspects[5] = {asp_16_9(), asp_20_9(), asp_4_3(), 1.60f, 1.59f};
    for (int k = 0; k < 5; k++) {
        float a = aspects[k];
        const TestDef *defs = test_defs(a);
        bool wide = a >= 1.60f;
        TouchLayout l;
        memset(&l, 0x5a, sizeof l);
        touch_layout_defaults(&l, a);
        check_defaults(&l, a, "defaults");
        check_no_overlap(&l, a, "defaults");
        for (int i = 0; i < TOUCH_CTL_COUNT; i++) {
            CHECK(l.ctl[i].x >= 0.0f && l.ctl[i].x <= 1.0f, "aspect %g %s x in bounds: %g", (double)a, defs[i].name,
                  (double)l.ctl[i].x);
            CHECK(l.ctl[i].y >= 0.0f && l.ctl[i].y <= 1.0f, "aspect %g %s y in bounds: %g", (double)a, defs[i].name,
                  (double)l.ctl[i].y);
            CHECK(l.ctl[i].size >= 0.03f && l.ctl[i].size <= 0.80f, "aspect %g %s size in range: %g", (double)a,
                  defs[i].name, (double)l.ctl[i].size);
        }
        // A few key positions in window fractions, read directly.
        CHECK(nearf(l.ctl[TOUCH_CTL_STICK_L].x, 0.205f / a, 1e-6f), "stick_l x = 0.205/aspect");
        if (wide) {
            CHECK(nearf(l.ctl[TOUCH_CTL_STICK_R].x, (a - 0.60f) / a, 1e-6f), "wide stick_r x = (aspect-0.60)/aspect");
            CHECK(nearf(l.ctl[TOUCH_CTL_A].x, (a - 0.135f) / a, 1e-6f), "wide a x = (aspect-0.135)/aspect");
            CHECK(nearf(l.ctl[TOUCH_CTL_B].x, (a - 0.230f) / a, 1e-6f), "wide b x = (aspect-0.230)/aspect");
            CHECK(nearf(l.ctl[TOUCH_CTL_XA].x, (a - 0.455f) / a, 1e-6f), "wide xa x = (aspect-0.455)/aspect");
            CHECK(nearf(l.ctl[TOUCH_CTL_DPAD].x, 0.620f / a, 1e-6f), "wide dpad x = 0.620/aspect");
            CHECK(nearf(l.ctl[TOUCH_CTL_STICK_L].size, 0.320f, 1e-6f) && nearf(l.ctl[TOUCH_CTL_STICK_R].size, 0.280f, 1e-6f),
                  "wide stick sizes");
            CHECK(nearf(l.ctl[TOUCH_CTL_A].size, 0.115f, 1e-6f) && nearf(l.ctl[TOUCH_CTL_DPAD].size, 0.200f, 1e-6f),
                  "wide a/dpad sizes");
            CHECK(nearf(l.ctl[TOUCH_CTL_R3].x, (a - 0.600f) / a, 1e-6f), "wide r3 x = (aspect-0.600)/aspect");
        } else {
            CHECK(nearf(l.ctl[TOUCH_CTL_STICK_R].x, (a - 0.500f) / a, 1e-6f),
                  "narrow stick_r x = (aspect-0.500)/aspect");
            CHECK(nearf(l.ctl[TOUCH_CTL_A].x, (a - 0.125f) / a, 1e-6f), "narrow a x = (aspect-0.125)/aspect");
            CHECK(nearf(l.ctl[TOUCH_CTL_B].x, (a - 0.220f) / a, 1e-6f), "narrow b x = (aspect-0.220)/aspect");
            CHECK(nearf(l.ctl[TOUCH_CTL_XA].x, (a - 0.400f) / a, 1e-6f), "narrow xa x = (aspect-0.400)/aspect");
            CHECK(nearf(l.ctl[TOUCH_CTL_DPAD].x, 0.600f / a, 1e-6f), "narrow dpad x = 0.600/aspect");
            CHECK(nearf(l.ctl[TOUCH_CTL_STICK_L].size, 0.300f, 1e-6f) && nearf(l.ctl[TOUCH_CTL_STICK_R].size, 0.240f, 1e-6f),
                  "narrow stick sizes");
            CHECK(nearf(l.ctl[TOUCH_CTL_A].size, 0.110f, 1e-6f) && nearf(l.ctl[TOUCH_CTL_DPAD].size, 0.180f, 1e-6f),
                  "narrow a/dpad sizes");
            CHECK(nearf(l.ctl[TOUCH_CTL_R3].x, (a - 0.500f) / a, 1e-6f), "narrow r3 x = (aspect-0.500)/aspect");
        }
        CHECK(nearf(l.ctl[TOUCH_CTL_PLUS].x, 0.5f + 0.09f / a, 1e-6f), "plus x = 0.5+0.09/aspect");
        CHECK(nearf(l.ctl[TOUCH_CTL_MINUS].x, 0.5f - 0.09f / a, 1e-6f), "minus x = 0.5-0.09/aspect");
        CHECK(nearf(l.ctl[TOUCH_CTL_HOME].x, 0.070f / a, 1e-6f), "home x = 0.070/aspect");
        CHECK(nearf(l.ctl[TOUCH_CTL_STICK_L].y, 0.735f, 1e-6f) && nearf(l.ctl[TOUCH_CTL_DPAD].y, 0.80f, 1e-6f) &&
                  nearf(l.ctl[TOUCH_CTL_HOME].y, 0.075f, 1e-6f) && nearf(l.ctl[TOUCH_CTL_AUTORUN].y, 0.47f, 1e-6f),
              "y unchanged by aspect");
        CHECK(!l.ctl[TOUCH_CTL_AUTORUN].hidden && !l.ctl[TOUCH_CTL_HOME].hidden &&
                  l.ctl[TOUCH_CTL_CAPTURE].hidden && !l.ctl[TOUCH_CTL_ANVIL].hidden,
              "hidden controls");
    }
    // The two tiers meet at aspect 1.6: 16:9 and 20:9 are wide, 4:3 is narrow.
    {
        TouchLayout lw, ln, l4;
        touch_layout_defaults(&lw, 1.60f);
        touch_layout_defaults(&ln, 1.59f);
        touch_layout_defaults(&l4, asp_4_3());
        CHECK(nearf(lw.ctl[TOUCH_CTL_STICK_R].x, (1.60f - 0.60f) / 1.60f, 1e-6f), "1.60 is wide (stick_r)");
        CHECK(nearf(ln.ctl[TOUCH_CTL_STICK_R].x, (1.59f - 0.50f) / 1.59f, 1e-6f), "1.59 is narrow (stick_r)");
        CHECK(nearf(l4.ctl[TOUCH_CTL_STICK_R].x, (asp_4_3() - 0.50f) / asp_4_3(), 1e-6f), "4:3 is narrow (stick_r x=%g)",
              (double)l4.ctl[TOUCH_CTL_STICK_R].x);
        CHECK(nearf(l4.ctl[TOUCH_CTL_A].x, (asp_4_3() - 0.125f) / asp_4_3(), 1e-6f), "4:3 a x=%g",
              (double)l4.ctl[TOUCH_CTL_A].x);
        CHECK(nearf(l4.ctl[TOUCH_CTL_DPAD].x, 0.600f / asp_4_3(), 1e-6f), "4:3 dpad x=%g",
              (double)l4.ctl[TOUCH_CTL_DPAD].x);
    }
    // aspect <= 0 uses the current aspect.
    touch_set_aspect(asp_20_9());
    TouchLayout l0, l20;
    touch_layout_defaults(&l0, 0.0f);
    touch_layout_defaults(&l20, asp_20_9());
    check_layout_close(&l0, &l20, 1e-6f, "defaults(0) = defaults(touch_aspect)");
    touch_layout_defaults(&l0, -3.0f);
    check_layout_close(&l0, &l20, 1e-6f, "defaults(negative) = defaults(touch_aspect)");
    touch_set_aspect(asp_16_9());

    // Each default layout becomes the live layout on reset, and every visible control's centre hits itself
    // (hidden ones hit nothing in the default layouts).
    for (int k = 0; k < 3; k++) {
        float a = aspects[k];
        const TestDef *defs = test_defs(a);
        touch_layout_reset(a);
        const TouchLayout *l = touch_layout_current();
        check_defaults(l, a, "live defaults");
        for (int i = 0; i < TOUCH_CTL_COUNT; i++) {
            int hit = touch_control_at(l->ctl[i].x, l->ctl[i].y, a);
            // autorun is the slide-lock target: hidden until the left stick is dragged (or auto-run is on); combined
            // buttons start unset (hidden until [Touch] Combo1..6 is set)
            if (l->ctl[i].hidden || i == TOUCH_CTL_AUTORUN || (i >= TOUCH_CTL_COMBO1 && i <= TOUCH_CTL_COMBO6))
                CHECK(hit != i && hit == -1, "aspect %g hidden %s centre hits %d", (double)a, defs[i].name, hit);
            else
                CHECK(hit == i, "aspect %g visible %s centre hits %d", (double)a, defs[i].name, hit);
        }
    }
    // The default layout is not the only thing that changes with aspect: changing the aspect afterwards does not
    // re-anchor what is stored.
    touch_layout_reset(asp_16_9());
    float stick_r_before = touch_layout_current()->ctl[TOUCH_CTL_STICK_R].x;
    touch_set_aspect(asp_20_9());
    CHECK(nearf(touch_layout_current()->ctl[TOUCH_CTL_STICK_R].x, stick_r_before, 1e-6f),
          "touch_set_aspect does not move stored controls");
    // The hit test is in height units: 0.08 right of a 4:3 (narrow) default layout's stick_r is inside its circle
    // at 4:3 (0.107 * height, radius 0.12) but outside at 16:9 (0.142 * height, radius 0.12).
    touch_layout_reset(asp_4_3());
    touch_set_aspect(asp_4_3());
    CHECK(nearf(touch_layout_current()->ctl[TOUCH_CTL_STICK_R].x, 0.625f, 1e-6f), "4:3 stick_r at 0.625: %g",
          (double)touch_layout_current()->ctl[TOUCH_CTL_STICK_R].x);
    CHECK(touch_control_at(0.705f, 0.735f, asp_4_3()) == TOUCH_CTL_STICK_R, "hit at 4:3: %d",
          touch_control_at(0.705f, 0.735f, asp_4_3()));
    CHECK(touch_control_at(0.705f, 0.735f, asp_16_9()) == -1, "same point at 16:9 is outside stick_r: %d",
          touch_control_at(0.705f, 0.735f, asp_16_9()));
    touch_layout_reset(asp_16_9());
    touch_set_aspect(asp_16_9());
}

static void test_aspect(void) {
    fresh();
    CHECK(nearf(touch_aspect(), asp_16_9(), 1e-6f), "default aspect 16/9: %g", (double)touch_aspect());
    touch_set_aspect(asp_20_9());
    CHECK(nearf(touch_aspect(), asp_20_9(), 1e-6f), "set 20/9: %g", (double)touch_aspect());
    touch_set_aspect(0.0f);
    CHECK(nearf(touch_aspect(), asp_20_9(), 1e-6f), "0 ignored: %g", (double)touch_aspect());
    touch_set_aspect(-4.0f);
    CHECK(nearf(touch_aspect(), asp_20_9(), 1e-6f), "negative ignored: %g", (double)touch_aspect());
    touch_set_aspect(0.1f);
    CHECK(nearf(touch_aspect(), asp_20_9(), 1e-6f), "0.1 not > 0.1: %g", (double)touch_aspect());
    touch_set_aspect(0.1001f);
    CHECK(nearf(touch_aspect(), 0.1001f, 1e-6f), "just above 0.1 accepted: %g", (double)touch_aspect());
    touch_set_aspect(NAN);
    CHECK(nearf(touch_aspect(), 0.1001f, 1e-6f), "NaN ignored: %g", (double)touch_aspect());
    touch_set_aspect(INFINITY);
    CHECK(nearf(touch_aspect(), 0.1001f, 1e-6f), "inf ignored: %g", (double)touch_aspect());
    touch_set_aspect(asp_16_9());

    // reload(aspect) builds defaults for that aspect when no file exists
    (void)remove(TMP_PATH);
    touch_layout_reload(asp_20_9());
    check_defaults(touch_layout_current(), asp_20_9(), "reload(20/9) defaults");
    touch_layout_reload(0.0f);  // uses touch_aspect() = 16/9
    check_defaults(touch_layout_current(), asp_16_9(), "reload(0) defaults");
}

static void test_save_load(void) {
    fresh();
    TouchLayout custom = *touch_layout_current();
    custom.ctl[TOUCH_CTL_STICK_L].x = 0.2f;
    custom.ctl[TOUCH_CTL_STICK_L].y = 0.7f;
    custom.ctl[TOUCH_CTL_STICK_L].size = 0.3f;
    custom.ctl[TOUCH_CTL_A].x = 0.8f;
    custom.ctl[TOUCH_CTL_A].y = 0.5f;
    custom.ctl[TOUCH_CTL_A].size = 0.12f;
    custom.ctl[TOUCH_CTL_A].hidden = true;
    custom.ctl[TOUCH_CTL_A].toggle = true;
    custom.ctl[TOUCH_CTL_CAPTURE].hidden = false;
    custom.ctl[TOUCH_CTL_CAPTURE].x = 0.3f;
    custom.ctl[TOUCH_CTL_CAPTURE].y = 0.4f;
    custom.ctl[TOUCH_CTL_CAPTURE].size = 0.08f;
    custom.ctl[TOUCH_CTL_ANVIL].x = 0.33f;
    custom.ctl[TOUCH_CTL_ANVIL].y = 0.36f;
    custom.ctl[TOUCH_CTL_HOME].size = 0.07f;
    custom.hud_dx[HUD_TOUCH_ITEM] = -475.0f;
    custom.hud_dy[HUD_TOUCH_ITEM] = 36.5f;

    CHECK(touch_layout_save(&custom), "save custom layout");
    CHECK(!file_exists(TMP_TMP_PATH), "atomic save leaves no touch.txt.tmp");
    char *txt = read_text(TMP_PATH);
    CHECK(txt != NULL, "touch.txt written");
    if (txt) {
        CHECK(strstr(txt, "stick_l 0.2 0.7 0.3 0\n") != NULL, "stick_l line: %s", txt);
        CHECK(strstr(txt, "a 0.8 0.5 0.12 1 1\n") != NULL, "a line with toggle mode");
        CHECK(strstr(txt, "capture 0.3 0.4 0.08 0\n") != NULL, "capture line");
        CHECK(strstr(txt, "anvil 0.33 0.36 0.07 0\n") != NULL, "anvil line");
        CHECK(strstr(txt, "hud_items -475 36.5 1\n") != NULL, "hud_items line: %s", txt);
        int entries = 0;
        for (const char *p = txt; *p;) {
            const char *eol = strchr(p, '\n');
            size_t n = eol ? (size_t)(eol - p) : strlen(p);
            if (n && p[0] != '#') entries++;
            p += n + (eol ? 1 : 0);
        }
        CHECK(entries == TOUCH_CTL_COUNT + 1, "saves all %d controls + hud_items, got %d", TOUCH_CTL_COUNT, entries);
    }

    TouchLayout got;
    memset(&got, 0x5a, sizeof got);
    CHECK(touch_layout_load(&got, asp_16_9()), "load saved file");
    check_layout_close(&got, &custom, 2e-6f, "save/load roundtrip");
    CHECK(got.ctl[TOUCH_CTL_A].hidden && !got.ctl[TOUCH_CTL_CAPTURE].hidden && !got.ctl[TOUCH_CTL_ANVIL].hidden,
          "hidden roundtrip");
    CHECK(got.ctl[TOUCH_CTL_A].toggle && !got.ctl[TOUCH_CTL_B].toggle, "toggle roundtrip");

    // overwriting an existing file (and the rename-over-existing path)
    custom.ctl[TOUCH_CTL_STICK_L].x = 0.25f;
    CHECK(touch_layout_save(&custom), "save over existing file");
    CHECK(touch_layout_load(&got, asp_16_9()), "reload overwritten file");
    CHECK(nearf(got.ctl[TOUCH_CTL_STICK_L].x, 0.25f, 2e-6f), "overwritten value: %g", (double)got.ctl[TOUCH_CTL_STICK_L].x);
    CHECK(!file_exists(TMP_TMP_PATH), "still no tmp file");

    // Save preserves off-screen centres, but still validates coordinates, sizes and the item bar.
    TouchLayout wild = custom;
    wild.ctl[TOUCH_CTL_A].x = 2.0f;
    wild.ctl[TOUCH_CTL_B].y = -1.0f;
    wild.ctl[TOUCH_CTL_R].x = NAN;
    wild.ctl[TOUCH_CTL_R].y = INFINITY;
    wild.ctl[TOUCH_CTL_X].size = 5.0f;
    wild.ctl[TOUCH_CTL_Y].size = 0.001f;
    wild.hud_dx[HUD_TOUCH_ITEM] = 9999.0f;
    wild.hud_dy[HUD_TOUCH_ITEM] = -9999.0f;
    wild.hud_dx[HUD_TOUCH_STATUS] = -9999.0f;
    wild.hud_dy[HUD_TOUCH_STATUS] = 9999.0f;
    CHECK(touch_layout_save(&wild), "save out-of-range values");
    CHECK(touch_layout_load(&got, asp_16_9()), "load clamped values");
    CHECK(got.ctl[TOUCH_CTL_A].x == 2.0f && got.ctl[TOUCH_CTL_B].y == -1.0f, "off-screen centres round-trip");
    CHECK(got.ctl[TOUCH_CTL_R].x == 0.0f && got.ctl[TOUCH_CTL_R].y == 0.0f, "invalid coordinates not saved");
    CHECK(nearf(got.ctl[TOUCH_CTL_X].size, 0.8f, 1e-6f), "saved size clamped to 0.8: %g", (double)got.ctl[TOUCH_CTL_X].size);
    CHECK(nearf(got.ctl[TOUCH_CTL_Y].size, 0.03f, 1e-6f), "saved size clamped to 0.03: %g", (double)got.ctl[TOUCH_CTL_Y].size);
    CHECK(nearf(got.hud_dx[HUD_TOUCH_ITEM], 1400.0f, 1e-6f) && nearf(got.hud_dy[HUD_TOUCH_ITEM], -800.0f, 1e-6f),
          "saved item offset clamped: %g,%g", (double)got.hud_dx[HUD_TOUCH_ITEM], (double)got.hud_dy[HUD_TOUCH_ITEM]);
    CHECK(nearf(got.hud_dx[HUD_TOUCH_STATUS], -1400.0f, 1e-6f) && nearf(got.hud_dy[HUD_TOUCH_STATUS], 800.0f, 1e-6f),
          "saved status offset clamped: %g,%g", (double)got.hud_dx[HUD_TOUCH_STATUS], (double)got.hud_dy[HUD_TOUCH_STATUS]);

    CHECK(!touch_layout_save(NULL), "save(NULL) false");
    // unwritable destination
    set_env("MHGU_TOUCH_PATH", TMP_DIR "/no_such_dir/touch.txt");
    CHECK(!touch_layout_save(&custom), "save to missing directory false");
    set_env("MHGU_TOUCH_PATH", TMP_PATH);

    // missing file: defaults and false
    (void)remove(TMP_PATH);
    CHECK(!touch_layout_load(&got, asp_20_9()), "missing file -> false");
    check_defaults(&got, asp_20_9(), "missing file -> defaults");

    // save/load of the full default layout
    fresh();
    TouchLayout defs16;
    touch_layout_defaults(&defs16, asp_16_9());
    CHECK(touch_layout_save(&defs16), "save default layout");
    CHECK(touch_layout_load(&got, asp_16_9()), "load default layout");
    check_layout_close(&got, &defs16, 2e-6f, "defaults roundtrip");

    // touch.txt beside MHGU_CONFIG when MHGU_TOUCH_PATH is not set
    set_env("MHGU_TOUCH_PATH", NULL);
    set_env("MHGU_CONFIG", TMP_CFG_INI);
    (void)remove(TMP_CFG_TOUCH);
    TouchLayout cfg = defs16;
    cfg.ctl[TOUCH_CTL_DPAD].x = 0.123f;
    CHECK(touch_layout_save(&cfg), "save beside MHGU_CONFIG");
    CHECK(file_exists(TMP_CFG_TOUCH), "wrote %s", TMP_CFG_TOUCH);
    CHECK(touch_layout_load(&got, asp_16_9()) && nearf(got.ctl[TOUCH_CTL_DPAD].x, 0.123f, 2e-6f),
          "load beside MHGU_CONFIG: dpad x=%g", (double)got.ctl[TOUCH_CTL_DPAD].x);
    // MHGU_TOUCH_PATH wins over MHGU_CONFIG
    set_env("MHGU_TOUCH_PATH", TMP_PATH);
    cfg.ctl[TOUCH_CTL_DPAD].x = 0.321f;
    CHECK(touch_layout_save(&cfg), "save with MHGU_TOUCH_PATH + MHGU_CONFIG");
    CHECK(touch_layout_load(&got, asp_16_9()) && nearf(got.ctl[TOUCH_CTL_DPAD].x, 0.321f, 2e-6f), "MHGU_TOUCH_PATH wins");
    char *cfg_txt = read_text(TMP_CFG_TOUCH);
    CHECK(cfg_txt && strstr(cfg_txt, "dpad 0.123 ") != NULL, "MHGU_CONFIG file untouched by MHGU_TOUCH_PATH save");

    // neither set: touch.txt in the current directory
    set_env("MHGU_TOUCH_PATH", NULL);
    set_env("MHGU_CONFIG", NULL);
    char cwd[1024];
    bool have_cwd = TEST_GETCWD(cwd, sizeof cwd) != NULL;
    CHECK(have_cwd, "getcwd");
    if (have_cwd) {
        bool in_dir = TEST_CHDIR(TMP_DIR) == 0;
        CHECK(in_dir, "chdir to %s", TMP_DIR);
        if (in_dir) {
            (void)remove("touch.txt");
            TouchLayout cwd_l = defs16;
            cwd_l.ctl[TOUCH_CTL_DPAD].x = 0.456f;
            CHECK(touch_layout_save(&cwd_l), "save touch.txt in cwd");
            CHECK(file_exists("touch.txt"), "touch.txt in cwd");
            CHECK(touch_layout_load(&got, asp_16_9()) && nearf(got.ctl[TOUCH_CTL_DPAD].x, 0.456f, 2e-6f),
                  "load touch.txt in cwd");
            (void)remove("touch.txt");
            CHECK(TEST_CHDIR(cwd) == 0, "chdir back");
        }
    }
    fresh();
}

static void test_parse(void) {
    fresh();
    // Comment lines, clamping, size 0 = default, size clamps, hidden clamps, an entry missing hidden, inline
    // comments, skipped bad lines, later duplicates winning.
    CHECK(write_text(TMP_PATH,
                     "# a comment\n"
                     "   # an indented comment\n"
                     "stick_l 0.2 0.7 0.3 0\n"
                     "a 0.9 0.5 0.1 1\n"
                     "b 2 -1 0.5 0\n"
                     "x 0.5 0.5 0 0 1\n"
                     "y 0.5 0.5 5 2 0\n"
                     "zl 0.5 0.5 0.001 -3 1\n"
                     "zr 0.5 0.5 0.1 1 # inline comment\n"
                     "l 0.5 0.5 0.1\n"
                     "home 0.4 0.4 0.1 0 # comment after hidden\n"
                     "home 0.4 0.4 0.1 0 1\n"
                     "bogus 0.1 0.2 0.3 0\n"
                     "stick_r nope 0.5 0.5 0\n"
                     "dpad 0.5 0.5\n"
                     "plus 0.5 0.5 0.1 x\n"
                     "minus 0.5 0.5 0.1 1 junk\n"
                     "capture 0.3 0.3 0.09 0\n"
                     "r 0.1 0.1 0.1 0\n"
                     "r 0.2 0.2 0.2 1\n"
                     "hud_items 120.5 -45.25 1\n"),
          "write parse fixture");
    TouchLayout l, d;
    touch_layout_defaults(&d, asp_16_9());
    memset(&l, 0x5a, sizeof l);
    bool ok = touch_layout_load(&l, asp_16_9());
    CHECK(ok, "load parsed file");
    CHECK(nearf(l.ctl[TOUCH_CTL_STICK_L].x, 0.2f, 1e-6f) && nearf(l.ctl[TOUCH_CTL_STICK_L].y, 0.7f, 1e-6f) &&
              nearf(l.ctl[TOUCH_CTL_STICK_L].size, 0.3f, 1e-6f) && !l.ctl[TOUCH_CTL_STICK_L].hidden,
          "stick_l entry");
    CHECK(nearf(l.ctl[TOUCH_CTL_A].x, 0.9f, 1e-6f) && nearf(l.ctl[TOUCH_CTL_A].y, 0.5f, 1e-6f) &&
              nearf(l.ctl[TOUCH_CTL_A].size, 0.1f, 1e-6f) && l.ctl[TOUCH_CTL_A].hidden,
          "a entry hidden");
    CHECK(nearf(l.ctl[TOUCH_CTL_B].x, 2.0f, 1e-6f) && nearf(l.ctl[TOUCH_CTL_B].y, -1.0f, 1e-6f) &&
              nearf(l.ctl[TOUCH_CTL_B].size, 0.5f, 1e-6f) && !l.ctl[TOUCH_CTL_B].hidden,
          "b outside the screen x=2 y=-1");
    CHECK(nearf(l.ctl[TOUCH_CTL_X].x, 0.5f, 1e-6f) && nearf(l.ctl[TOUCH_CTL_X].size, 0.115f, 1e-6f),
          "x size 0 -> default size: %g", (double)l.ctl[TOUCH_CTL_X].size);
    CHECK(l.ctl[TOUCH_CTL_X].toggle && !l.ctl[TOUCH_CTL_Y].toggle, "optional sixth field: X toggle, Y hold");
    CHECK(nearf(l.ctl[TOUCH_CTL_Y].size, 0.8f, 1e-6f) && l.ctl[TOUCH_CTL_Y].hidden, "y size -> 0.8, hidden 2 -> 1");
    CHECK(nearf(l.ctl[TOUCH_CTL_ZL].size, 0.03f, 1e-6f) && !l.ctl[TOUCH_CTL_ZL].hidden,
          "zl size -> 0.03, hidden -3 -> 0");
    CHECK(l.ctl[TOUCH_CTL_ZL].toggle, "zl toggle parsed");
    CHECK(nearf(l.ctl[TOUCH_CTL_ZR].size, 0.1f, 1e-6f) && l.ctl[TOUCH_CTL_ZR].hidden, "zr with inline comment");
    CHECK(nearf(l.ctl[TOUCH_CTL_L].x, 0.5f, 1e-6f) && !l.ctl[TOUCH_CTL_L].hidden, "l missing hidden -> shown");
    CHECK(nearf(l.ctl[TOUCH_CTL_HOME].x, 0.4f, 1e-6f) && !l.ctl[TOUCH_CTL_HOME].hidden,
          "home with comment after hidden");
    CHECK(!l.ctl[TOUCH_CTL_HOME].toggle, "toggle ignored on a non-button control (home)");
    CHECK(nearf(l.ctl[TOUCH_CTL_STICK_R].x, d.ctl[TOUCH_CTL_STICK_R].x, 1e-6f) &&
              nearf(l.ctl[TOUCH_CTL_STICK_R].y, d.ctl[TOUCH_CTL_STICK_R].y, 1e-6f),
          "stick_r bad name skipped -> default");
    CHECK(nearf(l.ctl[TOUCH_CTL_DPAD].x, d.ctl[TOUCH_CTL_DPAD].x, 1e-6f) &&
              nearf(l.ctl[TOUCH_CTL_DPAD].size, d.ctl[TOUCH_CTL_DPAD].size, 1e-6f),
          "dpad missing size skipped -> default");
    CHECK(nearf(l.ctl[TOUCH_CTL_PLUS].x, d.ctl[TOUCH_CTL_PLUS].x, 1e-6f) &&
              nearf(l.ctl[TOUCH_CTL_PLUS].size, d.ctl[TOUCH_CTL_PLUS].size, 1e-6f),
          "plus bad hidden skipped -> default");
    CHECK(nearf(l.ctl[TOUCH_CTL_MINUS].x, d.ctl[TOUCH_CTL_MINUS].x, 1e-6f) &&
              nearf(l.ctl[TOUCH_CTL_MINUS].size, d.ctl[TOUCH_CTL_MINUS].size, 1e-6f),
          "minus trailing junk skipped -> default");
    CHECK(nearf(l.ctl[TOUCH_CTL_CAPTURE].x, 0.3f, 1e-6f) && !l.ctl[TOUCH_CTL_CAPTURE].hidden &&
              nearf(l.ctl[TOUCH_CTL_CAPTURE].size, 0.09f, 1e-6f),
          "capture shown");
    CHECK(nearf(l.ctl[TOUCH_CTL_R].x, 0.2f, 1e-6f) && nearf(l.ctl[TOUCH_CTL_R].size, 0.2f, 1e-6f) &&
              l.ctl[TOUCH_CTL_R].hidden,
          "r duplicate: last wins");
    CHECK(l.ctl[TOUCH_CTL_AUTORUN].x == d.ctl[TOUCH_CTL_AUTORUN].x && l.ctl[TOUCH_CTL_AUTORUN].size == d.ctl[TOUCH_CTL_AUTORUN].size,
          "autorun untouched default");
    CHECK(nearf(l.hud_dx[HUD_TOUCH_ITEM], 120.5f, 1e-6f) && nearf(l.hud_dy[HUD_TOUCH_ITEM], -45.25f, 1e-6f),
          "hud_items parsed: %g,%g", (double)l.hud_dx[HUD_TOUCH_ITEM], (double)l.hud_dy[HUD_TOUCH_ITEM]);
    CHECK(!l.ctl[TOUCH_CTL_ANVIL].hidden, "anvil untouched default shown");

    // hud_items: old offset-out-of-range lines and malformed ones are skipped; later lines win.
    CHECK(write_text(TMP_PATH,
                     "display_fps 0.8 0.2 # top right\n"
                     "display_fps nan 0.4\n"
                     "display_battery 1.2 0.2\n"
                     "display_temperature 0.4 0.3 junk\n"
                     "hud_items 2000 0 1\n"
                     "hud_items 10 nope 1\n"
                     "hud_items 10 20\n"
                     "hud_items -30.5 12\n"
                     "hud_items 44 55 1\n"
                     "a 0.6 0.6 0.2 0\n"),
          "write hud_items fixture");
    CHECK(touch_layout_load(&l, asp_16_9()), "load hud_items fixture");
    CHECK(l.display[TOUCH_DISPLAY_FPS].placed && nearf(l.display[TOUCH_DISPLAY_FPS].x, .8f, 1e-6f) &&
              nearf(l.display[TOUCH_DISPLAY_FPS].y, .2f, 1e-6f), "last valid FPS position");
    CHECK(!l.display[TOUCH_DISPLAY_BATTERY].placed && !l.display[TOUCH_DISPLAY_TEMP].placed, "bad counter lines skipped");
    CHECK(nearf(l.hud_dx[HUD_TOUCH_ITEM], 44.0f, 1e-6f) && nearf(l.hud_dy[HUD_TOUCH_ITEM], 55.0f, 1e-6f),
          "hud_items last valid wins: %g,%g", (double)l.hud_dx[HUD_TOUCH_ITEM], (double)l.hud_dy[HUD_TOUCH_ITEM]);
    CHECK(nearf(l.ctl[TOUCH_CTL_A].x, 0.6f, 1e-6f), "control after hud_items parsed");

    // Every HUD zone has its own placement line (arts, target camera, map, status, roster), independent of the item
    // bar; a later valid line replaces an earlier one, and malformed / out-of-range lines leave the default.
    CHECK(write_text(TMP_PATH,
                     "hud_items 10 20 1\n"
                     "hud_arts -54 -18 1\n"
                     "hud_target -54 0 1\n"
                     "hud_map 198 72 1\n"
                     "hud_status -20 10 1\n"
                     "hud_roster 240 5 1\n"
                     "hud_map 9999 0 1\n"
                     "hud_roster 12 nope 1\n"
                     "hud_target -30 5 1\n"),
          "write all HUD zone fixture");
    CHECK(touch_layout_load(&l, asp_16_9()), "load all HUD zones");
    CHECK(nearf(l.hud_dx[HUD_TOUCH_ITEM], 10.0f, 1e-6f) && nearf(l.hud_dy[HUD_TOUCH_ITEM], 20.0f, 1e-6f), "hud_items");
    CHECK(nearf(l.hud_dx[HUD_TOUCH_ARTS], -54.0f, 1e-6f) && nearf(l.hud_dy[HUD_TOUCH_ARTS], -18.0f, 1e-6f), "hud_arts");
    CHECK(nearf(l.hud_dx[HUD_TOUCH_TARGET], -30.0f, 1e-6f) && nearf(l.hud_dy[HUD_TOUCH_TARGET], 5.0f, 1e-6f),
          "hud_target last valid wins");
    CHECK(nearf(l.hud_dx[HUD_TOUCH_MAP], 198.0f, 1e-6f) && nearf(l.hud_dy[HUD_TOUCH_MAP], 72.0f, 1e-6f),
          "hud_map valid kept (later out-of-range skipped)");
    CHECK(nearf(l.hud_dx[HUD_TOUCH_STATUS], -20.0f, 1e-6f) && nearf(l.hud_dy[HUD_TOUCH_STATUS], 10.0f, 1e-6f), "hud_status");
    CHECK(nearf(l.hud_dx[HUD_TOUCH_ROSTER], 240.0f, 1e-6f) && nearf(l.hud_dy[HUD_TOUCH_ROSTER], 5.0f, 1e-6f),
          "hud_roster valid kept (later malformed skipped)");

    // Saving writes every moved HUD zone, so the layout comes back unchanged; the item line is always kept.
    {
        TouchLayout zoned;
        touch_layout_defaults(&zoned, asp_16_9());
        zoned.hud_dx[HUD_TOUCH_MAP] = 198.0f, zoned.hud_dy[HUD_TOUCH_MAP] = 72.0f;
        zoned.hud_dx[HUD_TOUCH_STATUS] = -20.0f, zoned.hud_dy[HUD_TOUCH_STATUS] = 10.0f;
        zoned.hud_dx[HUD_TOUCH_ROSTER] = 240.0f;
        zoned.display[TOUCH_DISPLAY_FPS] = (TouchDisplayPos){0.f, 0.f, true};
        zoned.display[TOUCH_DISPLAY_BATTERY] = (TouchDisplayPos){.42f, .25f, true};
        zoned.display[TOUCH_DISPLAY_TEMP] = (TouchDisplayPos){.63f, .91f, true};
        CHECK(touch_layout_save(&zoned), "save zoned layout");
        char *ztxt = read_text(TMP_PATH);
        CHECK(ztxt && strstr(ztxt, "hud_map 198 72 1\n") && strstr(ztxt, "hud_status -20 10 1\n") &&
                  strstr(ztxt, "hud_roster 240 0 1\n"),
              "zoned HUD lines saved");
        TouchLayout back;
        CHECK(touch_layout_load(&back, asp_16_9()), "load zoned layout");
        check_layout_close(&back, &zoned, 2e-6f, "zoned save/load");
    }

    // tabs and CRLF
    CHECK(write_text(TMP_PATH, "  a\t0.6\t0.5\t0.2\t0\r\n"), "write tab/CRLF fixture");
    CHECK(touch_layout_load(&l, asp_16_9()), "load tab/CRLF file");
    CHECK(nearf(l.ctl[TOUCH_CTL_A].x, 0.6f, 1e-6f) && nearf(l.ctl[TOUCH_CTL_A].y, 0.5f, 1e-6f) &&
              nearf(l.ctl[TOUCH_CTL_A].size, 0.2f, 1e-6f) && !l.ctl[TOUCH_CTL_A].hidden,
          "tab/CRLF entry parsed");

    // last line without a newline
    CHECK(write_text(TMP_PATH, "a 0.6 0.6 0.2 0"), "write no-newline fixture");
    CHECK(touch_layout_load(&l, asp_16_9()), "load no-newline file");
    CHECK(nearf(l.ctl[TOUCH_CTL_A].x, 0.6f, 1e-6f) && nearf(l.ctl[TOUCH_CTL_A].y, 0.6f, 1e-6f),
          "last line without newline parsed");

    // an over-long line is skipped; entries after it still parse
    {
        char longline[700];
        memset(longline, 'x', sizeof longline - 1);
        longline[sizeof longline - 1] = 0;
        char buf[900];
        snprintf(buf, sizeof buf, "%s\na 0.7 0.7 0.2 0\n", longline);
        CHECK(write_text(TMP_PATH, buf), "write long-line fixture");
        CHECK(touch_layout_load(&l, asp_16_9()), "load long-line file");
        CHECK(nearf(l.ctl[TOUCH_CTL_A].x, 0.7f, 1e-6f) && nearf(l.ctl[TOUCH_CTL_A].size, 0.2f, 1e-6f) &&
                  !l.ctl[TOUCH_CTL_A].hidden,
              "entry after an over-long line parsed: a x=%g", (double)l.ctl[TOUCH_CTL_A].x);
        CHECK(nearf(l.ctl[TOUCH_CTL_STICK_L].x, d.ctl[TOUCH_CTL_STICK_L].x, 1e-6f), "long line skipped");
    }

    // empty / all-garbage files still "opened": true, defaults
    CHECK(write_text(TMP_PATH, ""), "write empty file");
    CHECK(touch_layout_load(&l, asp_16_9()), "empty file -> true (opened)");
    check_layout_close(&l, &d, 1e-6f, "empty file -> defaults");
    CHECK(write_text(TMP_PATH, "garbage\n# just a comment\n   \n"), "write garbage file");
    CHECK(touch_layout_load(&l, asp_16_9()), "garbage file -> true (opened)");
    check_layout_close(&l, &d, 1e-6f, "garbage file -> defaults");
    CHECK(!touch_layout_load(NULL, asp_16_9()), "load(NULL) false");
    fresh();
}

static void test_reset_reload(void) {
    fresh();
    TouchLayout custom = *touch_layout_current();
    custom.ctl[TOUCH_CTL_A].x = 0.42f;
    custom.ctl[TOUCH_CTL_HOME].size = 0.06f;
    CHECK(touch_layout_save(&custom), "save custom");
    touch_layout_reload(asp_16_9());
    check_layout_close(touch_layout_current(), &custom, 2e-6f, "reload reads saved file");

    // reload picks up an externally edited file
    CHECK(write_text(TMP_PATH, "a 0.42 0.42 0.3 0\n"), "rewrite touch.txt");
    touch_layout_reload(asp_16_9());
    const TouchLayout *l = touch_layout_current();
    CHECK(nearf(l->ctl[TOUCH_CTL_A].x, 0.42f, 1e-6f) && nearf(l->ctl[TOUCH_CTL_A].size, 0.3f, 1e-6f),
          "reload picks up the new file");
    CHECK(nearf(l->ctl[TOUCH_CTL_STICK_L].x, 0.205f / asp_16_9(), 1e-6f), "untouched control default on reload");

    touch_layout_reset(asp_16_9());
    CHECK(!file_exists(TMP_PATH), "reset removes touch.txt");
    check_defaults(touch_layout_current(), asp_16_9(), "reset -> defaults");
    CHECK(!touch_layout_load(&(TouchLayout){0}, asp_16_9()), "file gone after reset");

    // reset with another aspect
    touch_layout_reset(asp_20_9());
    check_defaults(touch_layout_current(), asp_20_9(), "reset(20/9) -> defaults for 20/9");
    CHECK(!file_exists(TMP_PATH), "reset removed the file");

    // reload with no file: defaults
    touch_layout_reload(asp_4_3());
    check_defaults(touch_layout_current(), asp_4_3(), "reload(4/3) with no file -> defaults");
    fresh();
}

static void test_rects_and_at(void) {
    fresh();
    const float w = 1280.0f, h = 720.0f;
    const TouchLayout *l = touch_layout_current();
    for (int i = 0; i < TOUCH_CTL_COUNT; i++) {
        float cx = -1, cy = -1, r = -1;
        bool ok = touch_control_rect(i, w, h, &cx, &cy, &r);
        if (l->ctl[i].hidden || i == TOUCH_CTL_AUTORUN || (i >= TOUCH_CTL_COMBO1 && i <= TOUCH_CTL_COMBO6)) {
            CHECK(!ok, "control_rect hidden %s false", defs[i].name);
        } else {
            CHECK(ok, "control_rect %s true", defs[i].name);
            CHECK(nearf(cx, l->ctl[i].x * w, 1e-3f), "%s cx %g want %g", defs[i].name, (double)cx,
                  (double)(l->ctl[i].x * w));
            CHECK(nearf(cy, l->ctl[i].y * h, 1e-3f), "%s cy %g want %g", defs[i].name, (double)cy,
                  (double)(l->ctl[i].y * h));
            CHECK(nearf(r, l->ctl[i].size * h * 0.5f, 1e-3f), "%s r %g want %g", defs[i].name, (double)r,
                  (double)(l->ctl[i].size * h * 0.5f));
        }
    }
    CHECK(!touch_control_rect(-1, w, h, NULL, NULL, NULL), "rect bad ctl -1");
    CHECK(!touch_control_rect(TOUCH_CTL_COUNT, w, h, NULL, NULL, NULL), "rect bad ctl COUNT");
    CHECK(!touch_control_rect(TOUCH_CTL_CAPTURE, w, h, NULL, NULL, NULL), "rect hidden capture");
    float cx, cy, r;
    CHECK(!touch_control_rect(TOUCH_CTL_AUTORUN, w, h, &cx, &cy, &r), "rect idle autorun (slide-lock) hidden");
    finger_down_ctl(90, TOUCH_CTL_STICK_L);
    CHECK(touch_control_rect(TOUCH_CTL_AUTORUN, w, h, &cx, &cy, &r), "rect autorun shown while STICK_L is held");
    touch_finger_up(90);
    CHECK(!touch_control_rect(TOUCH_CTL_AUTORUN, w, h, NULL, NULL, NULL), "rect autorun hidden after STICK_L lift");
    CHECK(touch_control_rect(TOUCH_CTL_A, 2400.0f, 1080.0f, &cx, &cy, &r) && nearf(r, 0.115f * 1080.0f * 0.5f, 1e-3f),
          "rect uses display height for radius");
    CHECK(!touch_edit_rect(TOUCH_CTL_A, w, h, &cx, &cy, &r), "edit_rect false when not editing");

    // custom overlapping controls: nearest centre wins; hidden ones take no hit
    fresh();
    CHECK(write_text(TMP_PATH, "stick_l 0.2 0.5 0.4 0\na 0.25 0.5 0.2 0\n"), "write overlap fixture");
    touch_layout_reload(asp_16_9());
    float a = asp_16_9();
    // height units: stick_l centre 0.3556, a centre 0.4444; point at xh 0.4267 is closer to a; 0.3733 closer to stick_l
    CHECK(touch_control_at(0.24f, 0.5f, a) == TOUCH_CTL_A, "nearest hit a: %d", touch_control_at(0.24f, 0.5f, a));
    CHECK(touch_control_at(0.21f, 0.5f, a) == TOUCH_CTL_STICK_L, "nearest hit stick_l: %d",
          touch_control_at(0.21f, 0.5f, a));
    CHECK(touch_control_at(0.5f, 0.5f, a) == -1, "empty point -1");
    CHECK(touch_control_at(0.24f, 0.5f, 0.0f) == TOUCH_CTL_A, "aspect 0 uses touch_aspect");

    // the finger landing on the overlap captures the nearest control
    State s;
    touch_finger_down(1, 0.24f, 0.5f, a);
    CHECK(touch_control_pressed(TOUCH_CTL_A) && !touch_control_pressed(TOUCH_CTL_STICK_L), "finger on overlap -> a");
    frame_zero(&s, -1, false);
    CHECK(s.b == (1ull << BTN_A), "overlap finger presses a: b=%llx", (unsigned long long)s.b);
    touch_finger_up(1);
    touch_finger_down(2, 0.21f, 0.5f, a);
    CHECK(touch_control_pressed(TOUCH_CTL_STICK_L) && !touch_control_pressed(TOUCH_CTL_A), "finger on overlap -> stick_l");
    touch_finger_up(2);

    // hidden control is not hit; a is hidden, so the same point picks stick_l
    CHECK(write_text(TMP_PATH, "stick_l 0.2 0.5 0.4 0\na 0.25 0.5 0.2 1\n"), "write hidden overlap fixture");
    touch_layout_reload(asp_16_9());
    CHECK(touch_control_at(0.24f, 0.5f, a) == TOUCH_CTL_STICK_L, "hidden a not hit: %d",
          touch_control_at(0.24f, 0.5f, a));
    fresh();
}

static void test_buttons_and_taps(void) {
    fresh();
    State s;
    // A press / release
    finger_down_ctl(1, TOUCH_CTL_A);
    CHECK(touch_control_pressed(TOUCH_CTL_A), "A pressed while held");
    CHECK(!touch_control_pressed(TOUCH_CTL_B), "B not pressed");
    frame_zero(&s, -1, false);
    CHECK(s.b == (1ull << BTN_A), "A adds BTN_A: %llx", (unsigned long long)s.b);
    CHECK(s.lx == 0 && s.ly == 0 && s.rx == 0 && s.ry == 0, "A adds no axes");
    touch_finger_up(1);
    CHECK(!touch_control_pressed(TOUCH_CTL_A), "A released");
    frame_zero(&s, -1, false);
    CHECK(s.b == 0, "A release: 0 bits");

    // Multi-touch: B and X together, one released
    finger_down_ctl(2, TOUCH_CTL_B);
    finger_down_ctl(3, TOUCH_CTL_X);
    frame_zero(&s, -1, false);
    CHECK(s.b == ((1ull << BTN_B) | (1ull << BTN_X)), "B+X: %llx", (unsigned long long)s.b);
    touch_finger_up(2);
    frame_zero(&s, -1, false);
    CHECK(s.b == (1ull << BTN_X), "B lifts, X stays: %llx", (unsigned long long)s.b);
    touch_finger_up(3);

    // XA chord: only XA pressed as a control, but X and A as buttons
    finger_down_ctl(4, TOUCH_CTL_XA);
    CHECK(touch_control_pressed(TOUCH_CTL_XA), "XA pressed");
    CHECK(!touch_control_pressed(TOUCH_CTL_A), "XA does not make control A pressed");
    CHECK(!touch_control_pressed(TOUCH_CTL_X), "XA does not make control X pressed");
    frame_zero(&s, -1, false);
    CHECK(s.b == ((1ull << BTN_X) | (1ull << BTN_A)), "XA adds BTN_X|BTN_A: %llx", (unsigned long long)s.b);
    touch_finger_up(4);
    frame_zero(&s, -1, false);
    CHECK(s.b == 0, "XA released");

    // XA is the special-draw button while sheathed: every weapon and style has an R+X+A unsheathe action (the Valor
    // Long Sword's draw Guard Point, a shield weapon's guard draw, the Great Sword's special draw, ...), so a sheathed
    // press sends R+X+A and keeps that chord until released, even if the draw finishes while the finger is still down.
    // Once drawn it sends the weapon's X+A action (xa-<weapon>); Hammer (2) and Insect Glaive (12) have no drawn X+A
    // action and show their X icon, so they send only X; a Prowler (14) shows nyan-xa and sends X+A in both states.
    finger_down_ctl(4, TOUCH_CTL_XA);
    frame_zero(&s, 0, false);
    CHECK(s.b == ((1ull << BTN_R) | (1ull << BTN_X) | (1ull << BTN_A)), "sheathed hunter XA -> R+X+A: %llx",
          (unsigned long long)s.b);
    frame_zero(&s, 0, true);
    CHECK(s.b == ((1ull << BTN_R) | (1ull << BTN_X) | (1ull << BTN_A)), "sheathed-press chord stays latched: %llx",
          (unsigned long long)s.b);
    touch_finger_up(4);
    frame_zero(&s, 0, true);
    CHECK(s.b == 0, "latched XA released: %llx", (unsigned long long)s.b);
    finger_down_ctl(4, TOUCH_CTL_XA);
    frame_zero(&s, 0, true);
    CHECK(s.b == ((1ull << BTN_X) | (1ull << BTN_A)), "drawn hunter XA -> X+A: %llx", (unsigned long long)s.b);
    frame_zero(&s, 2, true);
    CHECK(s.b == (1ull << BTN_X), "drawn Hammer XA -> X only: %llx", (unsigned long long)s.b);
    frame_zero(&s, 12, true);
    CHECK(s.b == (1ull << BTN_X), "drawn Insect Glaive XA -> X only: %llx", (unsigned long long)s.b);
    frame_zero(&s, 14, false);
    CHECK(s.b == ((1ull << BTN_X) | (1ull << BTN_A)), "Prowler XA -> X+A: %llx", (unsigned long long)s.b);
    frame_zero(&s, 14, true);
    CHECK(s.b == ((1ull << BTN_X) | (1ull << BTN_A)), "drawn Prowler XA -> X+A: %llx", (unsigned long long)s.b);
    touch_finger_up(4);
    frame_zero(&s, 0, false);
    CHECK(s.b == 0, "XA hunter released");

    // Multi-touch on the same button: held while any finger holds it
    finger_down_ctl(5, TOUCH_CTL_A);
    finger_down_ctl(6, TOUCH_CTL_A);
    CHECK(touch_control_pressed(TOUCH_CTL_A), "two fingers on A");
    touch_finger_up(5);
    frame_zero(&s, -1, false);
    CHECK(s.b == (1ull << BTN_A), "A still held by the second finger");
    touch_finger_up(6);
    frame_zero(&s, -1, false);
    CHECK(s.b == 0, "A released after both fingers lift");

    // Every button control's mapping
    static const struct {
        int ctl;
        uint64_t bits;
    } bmap[] = {
        {TOUCH_CTL_A, 1ull << BTN_A},         {TOUCH_CTL_B, 1ull << BTN_B},
        {TOUCH_CTL_X, 1ull << BTN_X},         {TOUCH_CTL_Y, 1ull << BTN_Y},
        {TOUCH_CTL_L, 1ull << BTN_L},         {TOUCH_CTL_R, 1ull << BTN_R},
        {TOUCH_CTL_ZL, 1ull << BTN_ZL},       {TOUCH_CTL_ZR, 1ull << BTN_ZR},
        {TOUCH_CTL_PLUS, 1ull << BTN_PLUS},   {TOUCH_CTL_MINUS, 1ull << BTN_MINUS},
        {TOUCH_CTL_L3, 1ull << BTN_LSTICK},   {TOUCH_CTL_R3, 1ull << BTN_RSTICK},
    };
    for (size_t i = 0; i < sizeof bmap / sizeof bmap[0]; i++) {
        finger_down_ctl(10 + (int)i, bmap[i].ctl);
        frame_zero(&s, -1, false);
        CHECK(s.b == bmap[i].bits, "%s -> %llx, got %llx", defs[bmap[i].ctl].name, (unsigned long long)bmap[i].bits,
              (unsigned long long)s.b);
        touch_finger_up(10 + (int)i);
        frame_zero(&s, -1, false);
        CHECK(s.b == 0, "%s released -> 0", defs[bmap[i].ctl].name);
    }

    // Caller's physical inputs are kept and added to
    finger_down_ctl(30, TOUCH_CTL_A);
    s = state_zero();
    s.b = 1ull << BTN_B;
    s.lx = 100;
    s.ly = -200;
    s.rx = 300;
    s.ry = -400;
    CHECK(frame(&s, -1, false, true) == 0, "no wants");
    CHECK(s.b == ((1ull << BTN_A) | (1ull << BTN_B)), "physical buttons kept: %llx", (unsigned long long)s.b);
    CHECK(s.lx == 100 && s.ly == -200 && s.rx == 300 && s.ry == -400, "physical axes kept: %d %d %d %d", s.lx, s.ly,
          s.rx, s.ry);
    touch_finger_up(30);

    // ---- taps: HOME and ANVIL are visible by default; CAPTURE made visible in touch.txt
    fresh();
    CHECK(write_text(TMP_PATH, "capture 0.039375 0.285 0.07 0\nanvil 0.039375 0.18 0.07 0\n"), "write tap fixture");
    touch_layout_reload(asp_16_9());
    // HOME: pressed while down, tap on release, one frame only
    finger_down_ctl(40, TOUCH_CTL_HOME);
    CHECK(touch_control_pressed(TOUCH_CTL_HOME), "HOME pressed while finger down");
    CHECK(!touch_control_pressed(TOUCH_CTL_CAPTURE) && !touch_control_pressed(TOUCH_CTL_ANVIL), "only HOME pressed");
    CHECK(frame_zero(&s, -1, false) == 0, "HOME tap not reported while held");
    touch_finger_up(40);
    CHECK(!touch_control_pressed(TOUCH_CTL_HOME), "HOME not pressed after release");
    CHECK(frame_zero(&s, -1, false) == TOUCH_WANT_MENU, "HOME release -> TOUCH_WANT_MENU");
    CHECK(frame_zero(&s, -1, false) == 0, "TOUCH_WANT_MENU returned once");

    // CAPTURE
    tap_ctl(41, TOUCH_CTL_CAPTURE);
    CHECK(frame_zero(&s, -1, false) == TOUCH_WANT_SCREENSHOT, "CAPTURE tap -> TOUCH_WANT_SCREENSHOT");
    CHECK(frame_zero(&s, -1, false) == 0, "TOUCH_WANT_SCREENSHOT once");

    // ANVIL
    tap_ctl(42, TOUCH_CTL_ANVIL);
    CHECK(frame_zero(&s, -1, false) == TOUCH_WANT_FORGE, "ANVIL tap -> TOUCH_WANT_FORGE");
    CHECK(frame_zero(&s, -1, false) == 0, "TOUCH_WANT_FORGE once");

    // CHAT
    tap_ctl(420, TOUCH_CTL_CHAT);
    CHECK(frame_zero(&s, -1, false) == TOUCH_WANT_CHAT, "CHAT tap -> TOUCH_WANT_CHAT");
    CHECK(frame_zero(&s, -1, false) == 0, "TOUCH_WANT_CHAT once");

    // Several taps before the next touch_input: all bits returned together
    tap_ctl(43, TOUCH_CTL_HOME);
    tap_ctl(44, TOUCH_CTL_CAPTURE);
    tap_ctl(45, TOUCH_CTL_ANVIL);
    CHECK(frame_zero(&s, -1, false) == (TOUCH_WANT_MENU | TOUCH_WANT_SCREENSHOT | TOUCH_WANT_FORGE),
          "three taps -> three bits");
    CHECK(frame_zero(&s, -1, false) == 0, "bits cleared after one frame");

    // Release outside the control does not count
    finger_down_ctl(46, TOUCH_CTL_HOME);
    touch_finger_motion(46, 0.5f, 0.5f, asp_16_9());
    touch_finger_up(46);
    CHECK(frame_zero(&s, -1, false) == 0, "release outside HOME -> no tap");

    // Sliding off and back on still counts ("still on the same control" at release)
    finger_down_ctl(47, TOUCH_CTL_HOME);
    touch_finger_motion(47, 0.5f, 0.5f, asp_16_9());
    float hx, hy;
    ctl_center(TOUCH_CTL_HOME, &hx, &hy);
    touch_finger_motion(47, hx, hy, asp_16_9());
    touch_finger_up(47);
    CHECK(frame_zero(&s, -1, false) == TOUCH_WANT_MENU, "off and back on HOME -> tap");

    // Down on HOME, release on ANVIL: neither the HOME tap nor an ANVIL tap
    finger_down_ctl(48, TOUCH_CTL_HOME);
    {
        float ax, ay;
        ctl_center(TOUCH_CTL_ANVIL, &ax, &ay);
        touch_finger_motion(48, ax, ay, asp_16_9());
    }
    touch_finger_up(48);
    CHECK(frame_zero(&s, -1, false) == 0, "HOME down, release on ANVIL -> no tap");

    // Buttons act while held even if the finger slides off; the control stays captured
    finger_down_ctl(49, TOUCH_CTL_A);
    touch_finger_motion(49, 0.5f, 0.5f, asp_16_9());
    CHECK(touch_control_pressed(TOUCH_CTL_A), "A still held after sliding off");
    frame_zero(&s, -1, false);
    CHECK(s.b == (1ull << BTN_A), "A still pressed after sliding off");
    touch_finger_up(49);
    frame_zero(&s, -1, false);
    CHECK(s.b == 0, "A released after sliding finger up");

    // Default hidden tap controls: a finger on CAPTURE's default spot is no control (camera drag), queues nothing
    fresh();
    {
        float cx, cy;
        ctl_center(TOUCH_CTL_CAPTURE, &cx, &cy);
        touch_finger_down(50, cx, cy, asp_16_9());
        CHECK(!touch_control_pressed(TOUCH_CTL_CAPTURE), "hidden CAPTURE not pressed");
        CHECK(touch_camera_dragging(), "hidden CAPTURE spot -> camera drag (non-control)");
        touch_finger_up(50);
        CHECK(frame_zero(&s, -1, false) == 0, "hidden CAPTURE queues nothing");
    }

    // Duplicate finger id: the new down replaces the old capture
    fresh();
    finger_down_ctl(60, TOUCH_CTL_A);
    finger_down_ctl(60, TOUCH_CTL_B);
    CHECK(!touch_control_pressed(TOUCH_CTL_A) && touch_control_pressed(TOUCH_CTL_B), "duplicate id re-captures");
    touch_finger_up(60);
    CHECK(!touch_control_pressed(TOUCH_CTL_B), "duplicate id released");
    frame_zero(&s, -1, false);
    CHECK(s.b == 0, "after duplicate id release: 0");

    // At most ten fingers are tracked
    fresh();
    for (int i = 0; i < 10; i++) finger_down_ctl(70 + i, TOUCH_CTL_A);
    CHECK(touch_control_pressed(TOUCH_CTL_A), "ten fingers on A");
    finger_down_ctl(80, TOUCH_CTL_B);
    CHECK(!touch_control_pressed(TOUCH_CTL_B), "eleventh finger ignored");
    frame_zero(&s, -1, false);
    CHECK(s.b == (1ull << BTN_A), "eleventh finger adds nothing");
    touch_finger_up(80);
    for (int i = 0; i < 10; i++) touch_finger_up(70 + i);
    frame_zero(&s, -1, false);
    CHECK(s.b == 0 && !touch_control_pressed(TOUCH_CTL_A), "all ten lifted");
    fresh();
}

static void test_dpad(void) {
    fresh();
    State s;
    float r = touch_layout_current()->ctl[TOUCH_CTL_DPAD].size * 0.5f;
    float dead = 0.18f * r;

    finger_down_ctl(1, TOUCH_CTL_DPAD);
    CHECK(touch_control_pressed(TOUCH_CTL_DPAD), "dpad pressed at centre");
    frame_zero(&s, -1, false);
    CHECK(s.b == 0, "dpad centre: no direction");

    finger_move_ctl(1, TOUCH_CTL_DPAD, dead * 0.9f, 0.0f);
    frame_zero(&s, -1, false);
    CHECK(s.b == 0, "dpad inside deadzone: no direction");

    finger_move_ctl(1, TOUCH_CTL_DPAD, dead * 1.1f, 0.0f);
    frame_zero(&s, -1, false);
    CHECK(s.b == (1ull << BTN_RIGHT), "dpad right: %llx", (unsigned long long)s.b);

    finger_move_ctl(1, TOUCH_CTL_DPAD, -dead * 1.1f, 0.0f);
    frame_zero(&s, -1, false);
    CHECK(s.b == (1ull << BTN_LEFT), "dpad left: %llx", (unsigned long long)s.b);

    finger_move_ctl(1, TOUCH_CTL_DPAD, 0.0f, -dead * 1.1f);
    frame_zero(&s, -1, false);
    CHECK(s.b == (1ull << BTN_UP), "dpad up: %llx", (unsigned long long)s.b);

    finger_move_ctl(1, TOUCH_CTL_DPAD, 0.0f, dead * 1.1f);
    frame_zero(&s, -1, false);
    CHECK(s.b == (1ull << BTN_DOWN), "dpad down: %llx", (unsigned long long)s.b);

    // dominant axis only
    finger_move_ctl(1, TOUCH_CTL_DPAD, 0.05f, -0.03f);
    frame_zero(&s, -1, false);
    CHECK(s.b == (1ull << BTN_RIGHT), "dominant x -> right: %llx", (unsigned long long)s.b);
    finger_move_ctl(1, TOUCH_CTL_DPAD, 0.03f, -0.05f);
    frame_zero(&s, -1, false);
    CHECK(s.b == (1ull << BTN_UP), "dominant y -> up: %llx", (unsigned long long)s.b);
    finger_move_ctl(1, TOUCH_CTL_DPAD, -0.03f, 0.05f);
    frame_zero(&s, -1, false);
    CHECK(s.b == (1ull << BTN_DOWN), "dominant y -> down: %llx", (unsigned long long)s.b);
    finger_move_ctl(1, TOUCH_CTL_DPAD, -0.05f, 0.03f);
    frame_zero(&s, -1, false);
    CHECK(s.b == (1ull << BTN_LEFT), "dominant x -> left: %llx", (unsigned long long)s.b);

    // The D-pad takes one finger; a second landing on it is ignored and does not become a camera drag.
    fresh();
    finger_down_ctl(2, TOUCH_CTL_DPAD);
    finger_down_ctl(3, TOUCH_CTL_DPAD);
    finger_move_ctl(3, TOUCH_CTL_DPAD, 0.08f, 0.0f);  // second finger pushed right; ignored
    frame_zero(&s, -1, false);
    CHECK(s.b == 0, "second dpad finger ignored: %llx", (unsigned long long)s.b);
    CHECK(!touch_camera_dragging(), "second dpad finger is not a camera drag");
    finger_move_ctl(2, TOUCH_CTL_DPAD, 0.08f, 0.0f);
    frame_zero(&s, -1, false);
    CHECK(s.b == (1ull << BTN_RIGHT), "first dpad finger still drives it");
    touch_finger_up(2);
    frame_zero(&s, -1, false);
    CHECK(s.b == 0 && !touch_control_pressed(TOUCH_CTL_DPAD), "first dpad finger up releases everything");
    touch_finger_up(3);

    // Hidden D-pad takes no touches and adds nothing
    fresh();
    CHECK(write_text(TMP_PATH, "dpad 0.34875 0.8 0.2 1\n"), "write hidden dpad fixture");
    touch_layout_reload(asp_16_9());
    {
        float x, y;
        ctl_center(TOUCH_CTL_DPAD, &x, &y);
        CHECK(touch_control_at(x, y, asp_16_9()) != TOUCH_CTL_DPAD, "hidden dpad not hit");
        touch_finger_down(4, x, y, asp_16_9());
        CHECK(!touch_control_pressed(TOUCH_CTL_DPAD), "hidden dpad not pressed");
        finger_move_ctl(4, TOUCH_CTL_DPAD, 0.08f, 0.0f);
        frame_zero(&s, -1, false);
        CHECK(s.b == 0, "hidden dpad adds no direction");
        touch_finger_up(4);
    }
    fresh();
}

static void test_menu_stick(void) {
    fresh();
    touch_set_show(TOUCH_CTL_DPAD, false);
    finger_down_ctl(1, TOUCH_CTL_STICK_L);
    const struct { float x, y; uint64_t want; } moves[] = {
        {0, 0.04f, 0}, {0.04f, 0.14f, 1ull << BTN_DOWN}, {0.18f, 0, 1ull << BTN_RIGHT},
        {0, -0.265f, 1ull << BTN_UP}, {-0.14f, 0.04f, 1ull << BTN_LEFT}, {0, 0, 0},
    };
    for (unsigned i = 0; i < sizeof moves / sizeof *moves; ++i) {
        finger_move_ctl(1, TOUCH_CTL_STICK_L, moves[i].x, moves[i].y);
        State s = state_zero();
        touch_input(&s.b, &s.lx, &s.ly, &s.rx, &s.ry, &s.cdx, &s.cdy, -1, false, true, true);
        CHECK(s.b == moves[i].want && !s.lx && !s.ly, "menu stick %u: one direction, no walking or R", i);
    }
    finger_move_ctl(1, TOUCH_CTL_STICK_L, 0, -0.265f);  // The run lock would be here outside the menu.
    uint64_t b = 1ull << BTN_DOWN;
    touch_input(&b, NULL, NULL, NULL, NULL, NULL, NULL, -1, false, true, true);
    CHECK(b == (1ull << BTN_DOWN), "an explicit D-pad direction wins");
    touch_finger_up(1);
    State s;
    frame_zero(&s, -1, false);
    CHECK(!s.b && !s.ly && !touch_autorun_on(), "leaving the menu does not start running");
    fresh();
}

static void test_floating_left(void) {
    fresh();
    const float a = asp_20_9(), x = 0.28f, y = 0.62f;
    touch_set_aspect(a);
    const int stick = TOUCH_CTL_STICK_L, lock = TOUCH_CTL_AUTORUN;
    touch_edit_begin(a);
    touch_edit_layout()->ctl[stick] = (TouchLayoutEntry){0.12f, 0.75f, 0.24f, false};
    touch_edit_layout()->ctl[lock] = (TouchLayoutEntry){0.14f, 0.50f, 0.08f, false};
    touch_edit_commit();
    State s;
    float cx, cy, r, dx, dy;
    touch_set_floating_left(true);
    CHECK(!touch_control_rect(stick, 1, 1, NULL, NULL, NULL), "floating stick hidden at rest");
    CHECK(touch_control_at(0.12f, 0.75f, a) < 0, "saved position doesn't intercept menus or HUD");
    finger_down_ctl(1, TOUCH_CTL_HOME);
    CHECK(!touch_control_pressed(stick), "visible button on left wins");
    touch_finger_cancel(1);
    CHECK(touch_finger_down(1, x, y, a), "left space consumed, not a tap");
    CHECK(touch_control_rect(stick, 1, 1, &cx, &cy, &r) && cx == x && cy == y && r == 0.12f,
          "floating centre at press with saved radius");
    CHECK(!frame_zero(&s, 0, false) && !s.b && !s.lx && !s.ly && !touch_camera_dragging(), "neutral press, no cancel tap");
    CHECK(touch_finger_down(2, 0.08f, 0.40f, a) && !touch_camera_dragging(), "second thumb cannot steal the stick");
    CHECK(!touch_finger_down(3, 0.55f, 0.45f, a), "right side still allows camera and tap");
    finger_down_ctl(4, TOUCH_CTL_A);
    touch_finger_motion(1, x + 0.11f / a, y, a);
    touch_finger_motion(3, 0.55f, 0.30f, a);
    touch_set_floating_left(true);  // same setting is published every frame
    frame_zero(&s, 0, false);
    touch_stick_offset(stick, &dx, &dy);
    CHECK(s.b == (1ull << BTN_A) && s.lx == 32767 && !s.ly && s.rx == 0 && s.ry == 0 &&
              nearf(s.cdy, -0.15f, 1e-5f) && s.cdx == 0.0f && dx == 1 && dy == 0,
          "independent stick, camera and button; no sprint inside the custom rim");
    touch_finger_up(2);
    touch_finger_up(3);
    touch_finger_up(4);
    CHECK(touch_control_rect(lock, 1, 1, &cx, &cy, NULL) && nearf(cx, x + 0.02f, 1e-6f) && nearf(cy, y - 0.25f, 1e-6f),
          "lock preserves custom offset");
    CHECK(touch_control_at(cx, cy, a) < 0, "slide target does not block a second finger on a menu or HUD");
    touch_finger_motion(1, cx, cy, a);
    frame_zero(&s, 0, false);
    CHECK(s.b == (1ull << BTN_R) && touch_control_pressed(lock), "rim sprint and lock follow the floating stick");
    touch_finger_cancel(1);
    CHECK(!touch_autorun_on() && !touch_control_rect(stick, 1, 1, NULL, NULL, NULL), "cancel hides without latching");
    touch_finger_down(1, x, y, a);
    touch_finger_motion(1, cx, cy, a);
    touch_finger_up(1);
    CHECK(touch_autorun_on() && touch_control_at(cx, cy, a) == lock && !touch_control_rect(stick, 1, 1, NULL, NULL, NULL),
          "release on the lock hides only the stick");
    touch_finger_down(1, cx, cy, a);
    touch_finger_up(1);
    CHECK(!touch_autorun_on(), "tap moved lock to stop");
    touch_finger_down(1, 0.41f, 0.55f, a);
    CHECK(touch_control_rect(stick, 1, 1, &cx, &cy, NULL) && cx == 0.41f && cy == 0.55f, "next press relocates");
    touch_finger_motion(1, cx, cy + 0.20f, a);
    s = state_zero();
    touch_input(&s.b, &s.lx, &s.ly, &s.rx, &s.ry, &s.cdx, &s.cdy, 0, false, true, true);
    CHECK(s.b == (1ull << BTN_DOWN) && !s.ly, "floating stick navigates smithy without sprinting");
    touch_fingers_reset();
    CHECK(!touch_control_rect(stick, 1, 1, NULL, NULL, NULL), "focus loss hides the stick");
    touch_camera_down(1, x, y, a);
    CHECK(touch_camera_dragging() && !touch_control_pressed(stick), "dragging off a HUD target stays a camera gesture");
    touch_finger_up(1);
    touch_edit_begin(a);
    CHECK(touch_edit_rect(stick, 1, 1, &cx, &cy, NULL) && cx == 0.12f && cy == 0.75f, "editor still shows the fixed base");
    touch_edit_cancel();
    touch_finger_down(1, x, y, a);
    finger_down_ctl(2, TOUCH_CTL_B);
    touch_set_floating_left(false);
    CHECK(!touch_control_pressed(stick) && touch_control_pressed(TOUCH_CTL_B), "switching drops only movement");
    CHECK(touch_control_at(0.12f, 0.75f, a) == stick && touch_control_at(x, y, a) < 0, "saved fixed position restored");
    touch_edit_begin(a);
    touch_edit_layout()->ctl[stick].hidden = true;
    touch_edit_commit();
    touch_set_floating_left(true);
    CHECK(!touch_finger_down(1, x, y, a) && touch_camera_dragging(), "explicitly hidden stick stays disabled");
    fresh();
}

static void test_sticks(void) {
    fresh();
    State s;
    float full = 0.42f * touch_layout_current()->ctl[TOUCH_CTL_STICK_L].size;  // 0.42 * 0.32 = 0.1344 at 16:9
    const float dead = 0.10f;
    float ox, oy;

    finger_down_ctl(1, TOUCH_CTL_STICK_L);
    CHECK(touch_control_pressed(TOUCH_CTL_STICK_L), "stick_l pressed at centre");
    CHECK(!touch_camera_dragging(), "left stick is not camera drag");
    frame_zero(&s, -1, false);
    CHECK(s.lx == 0 && s.ly == 0 && s.rx == 0 && s.ry == 0, "stick_l centre: no axes");
    touch_stick_offset(TOUCH_CTL_STICK_L, &ox, &oy);
    CHECK(ox == 0.0f && oy == 0.0f, "stick_l centre: offset 0");

    // inside the deadzone: 9% of full deflection
    finger_move_ctl(1, TOUCH_CTL_STICK_L, full * 0.09f, 0.0f);
    frame_zero(&s, -1, false);
    CHECK(s.lx == 0 && s.ly == 0, "just inside deadzone: 0 axes (%d,%d)", s.lx, s.ly);
    touch_stick_offset(TOUCH_CTL_STICK_L, &ox, &oy);
    CHECK(ox == 0.0f && oy == 0.0f, "just inside deadzone: offset 0");

    // just past the deadzone: near 0, not a jump (0.11 of full -> (0.11-0.10)/0.90)
    finger_move_ctl(1, TOUCH_CTL_STICK_L, full * 0.11f, 0.0f);
    frame_zero(&s, -1, false);
    float m_just = (0.11f - dead) / (1.0f - dead);
    CHECK(s.lx == expect_axis(m_just) || iabs(s.lx - expect_axis(m_just)) <= 1, "just past deadzone lx=%d, want %d", s.lx,
          expect_axis(m_just));
    CHECK(s.lx > 0 && s.lx < 800, "just past deadzone near 0 (lx=%d)", s.lx);
    CHECK(s.ly == 0, "just past deadzone ly=0");

    // half deflection right: (0.5-0.1)/0.9 = 0.4444
    finger_move_ctl(1, TOUCH_CTL_STICK_L, full * 0.5f, 0.0f);
    frame_zero(&s, -1, false);
    float m_half = (0.5f - dead) / (1.0f - dead);
    touch_stick_offset(TOUCH_CTL_STICK_L, &ox, &oy);
    CHECK(nearf(ox, m_half, 2e-4f) && nearf(oy, 0.0f, 2e-4f), "half right offset (%g,%g), want (%g,0)", (double)ox,
          (double)oy, (double)m_half);
    CHECK(iabs(s.lx - expect_axis(m_half)) <= 1, "half right lx=%d, want %d", s.lx, expect_axis(m_half));
    CHECK(s.ly == 0 && s.rx == 0 && s.ry == 0, "half right: other axes 0");
    CHECK(fabsf(ox * 32767.0f - (float)s.lx) <= 1.01f, "offset = axes/32767 (lx)");

    // full right: lx = 32767, offset 1
    finger_move_ctl(1, TOUCH_CTL_STICK_L, full, 0.0f);
    frame_zero(&s, -1, false);
    CHECK(s.lx == 32767 && s.ly == 0, "full right: lx=%d ly=%d", s.lx, s.ly);
    touch_stick_offset(TOUCH_CTL_STICK_L, &ox, &oy);
    CHECK(nearf(ox, 1.0f, 1e-4f) && nearf(oy, 0.0f, 1e-4f), "full right offset (%g,%g)", (double)ox, (double)oy);

    // beyond full: clamped to the unit circle (still lx = 32767)
    finger_move_ctl(1, TOUCH_CTL_STICK_L, full * 2.0f, 0.0f);
    frame_zero(&s, -1, false);
    CHECK(s.lx == 32767 && s.ly == 0, "beyond full clamped: lx=%d", s.lx);

    // up: screen y down -> stick y up, so ly is positive
    finger_move_ctl(1, TOUCH_CTL_STICK_L, 0.0f, -full * 0.5f);
    frame_zero(&s, -1, false);
    CHECK(s.lx == 0 && iabs(s.ly - expect_axis(m_half)) <= 1, "half up: ly=%d, want %d", s.ly, expect_axis(m_half));
    touch_stick_offset(TOUCH_CTL_STICK_L, &ox, &oy);
    CHECK(nearf(ox, 0.0f, 2e-4f) && nearf(oy, -m_half, 2e-4f), "half up offset (%g,%g), want (0,-%g)", (double)ox,
          (double)oy, (double)m_half);

    // down: ly negative
    finger_move_ctl(1, TOUCH_CTL_STICK_L, 0.0f, full * 0.5f);
    frame_zero(&s, -1, false);
    CHECK(iabs(s.ly - expect_axis(-m_half)) <= 1 && s.lx == 0, "half down: ly=%d, want %d", s.ly, expect_axis(-m_half));
    touch_stick_offset(TOUCH_CTL_STICK_L, &ox, &oy);
    CHECK(nearf(oy, m_half, 2e-4f), "half down offset dy=%g", (double)oy);

    // diagonal: half right + half down; magnitude is deadzone-mapped, direction preserved
    finger_move_ctl(1, TOUCH_CTL_STICK_L, full * 0.5f, full * 0.5f);
    frame_zero(&s, -1, false);
    {
        float nrm = sqrtf(0.5f * 0.5f + 0.5f * 0.5f);
        float m_d = (nrm - dead) / (1.0f - dead);
        float comp = (0.5f / nrm) * m_d;
        touch_stick_offset(TOUCH_CTL_STICK_L, &ox, &oy);
        CHECK(nearf(ox, comp, 3e-4f) && nearf(oy, comp, 3e-4f), "diagonal offset (%g,%g), want (%g,%g)", (double)ox,
              (double)oy, (double)comp, (double)comp);
        CHECK(nearf(hypotf(ox, oy), m_d, 3e-4f), "diagonal offset magnitude = deadzone-mapped %g, got %g", (double)m_d,
              (double)hypotf(ox, oy));
        CHECK(iabs(s.lx - expect_axis(comp)) <= 1 && iabs(s.ly - expect_axis(-comp)) <= 1,
              "diagonal axes (%d,%d), want (%d,%d)", s.lx, s.ly, expect_axis(comp), expect_axis(-comp));
    }
    // the same diagonal out to the edge is clamped to the unit circle (magnitude 1)
    finger_move_ctl(1, TOUCH_CTL_STICK_L, full, full);
    frame_zero(&s, -1, false);
    {
        float comp = 0.5f / sqrtf(0.5f);
        touch_stick_offset(TOUCH_CTL_STICK_L, &ox, &oy);
        CHECK(nearf(hypotf(ox, oy), 1.0f, 1e-4f), "edge diagonal offset magnitude 1: %g", (double)hypotf(ox, oy));
        CHECK(iabs(s.lx - expect_axis(comp)) <= 1 && iabs(s.ly - expect_axis(-comp)) <= 1, "edge diagonal axes (%d,%d)",
              s.lx, s.ly);
        CHECK(s.lx <= 32767 && s.lx >= -32767 && s.ly <= 32767 && s.ly >= -32767, "axes within +-32767");
    }

    // caller's inputs are added to, and the total is clamped
    s = state_zero();
    s.lx = 32000;
    s.ly = 1000;
    frame(&s, -1, false, true);
    CHECK(s.lx >= -32767 && s.lx <= 32767 && s.ly >= -32767 && s.ly <= 32767, "clamped after adding");
    CHECK(s.lx == 32767, "caller lx 32000 + stick right -> 32767: %d", s.lx);
    CHECK(s.ly == 1000 + expect_axis(-(0.5f / sqrtf(0.5f))) || s.ly > 0, "caller ly kept + stick: %d", s.ly);
    touch_finger_up(1);
    frame_zero(&s, -1, false);
    CHECK(s.lx == 0 && s.ly == 0 && !touch_control_pressed(TOUCH_CTL_STICK_L), "stick_l released");
    touch_stick_offset(TOUCH_CTL_STICK_L, &ox, &oy);
    CHECK(ox == 0.0f && oy == 0.0f, "offset 0 after release");

    // STICK_R turns the camera directly by its finger's movement (cam_dx/cam_dy), not through rx/ry or lx/ly.
    fresh();
    float fullr = 0.42f * touch_layout_current()->ctl[TOUCH_CTL_STICK_R].size;  // 0.42 * 0.28 = 0.1176 at 16:9
    finger_down_ctl(2, TOUCH_CTL_STICK_R);
    CHECK(touch_control_pressed(TOUCH_CTL_STICK_R), "stick_r pressed");
    CHECK(touch_camera_dragging(), "stick_r finger turns the camera");
    frame_zero(&s, -1, false);
    CHECK(s.rx == 0 && s.ry == 0 && s.lx == 0 && s.ly == 0 && s.cdx == 0.0f && s.cdy == 0.0f,
          "stick_r centre: no axes or camera movement");
    finger_move_ctl(2, TOUCH_CTL_STICK_R, fullr, 0.0f);
    frame_zero(&s, -1, false);
    CHECK(nearf(s.cdx, fullr, 1e-5f) && nearf(s.cdy, 0.0f, 1e-6f), "stick_r full right movement: (%g,%g)",
          (double)s.cdx, (double)s.cdy);
    CHECK(s.rx == 0 && s.ry == 0 && s.lx == 0 && s.ly == 0, "stick_r adds no stick axes");
    finger_move_ctl(2, TOUCH_CTL_STICK_R, 0.0f, 0.0f);
    frame_zero(&s, -1, false);
    CHECK(nearf(s.cdx, -fullr, 1e-5f) && nearf(s.cdy, 0.0f, 1e-6f), "stick_r back to centre movement: (%g,%g)",
          (double)s.cdx, (double)s.cdy);
    finger_move_ctl(2, TOUCH_CTL_STICK_R, 0.0f, -fullr);
    frame_zero(&s, -1, false);
    CHECK(nearf(s.cdx, 0.0f, 1e-6f) && nearf(s.cdy, -fullr, 1e-5f), "stick_r up movement: (%g,%g)", (double)s.cdx,
          (double)s.cdy);
    touch_stick_offset(TOUCH_CTL_STICK_R, &ox, &oy);
    CHECK(nearf(ox, 0.0f, 1e-4f) && nearf(oy, -1.0f, 1e-4f), "stick_r up offset (%g,%g)", (double)ox, (double)oy);
    touch_finger_up(2);
    frame_zero(&s, -1, false);
    CHECK(s.rx == 0 && s.ry == 0 && s.cdx == 0.0f && s.cdy == 0.0f && !touch_camera_dragging(), "stick_r released");
    touch_stick_offset(TOUCH_CTL_STICK_R, &ox, &oy);
    CHECK(ox == 0.0f && oy == 0.0f, "stick_r offset 0 after release");

    // A second finger landing on a held stick is ignored (neither a second stick pointer nor a camera drag).
    fresh();
    finger_down_ctl(3, TOUCH_CTL_STICK_L);
    finger_down_ctl(4, TOUCH_CTL_STICK_L);
    finger_move_ctl(4, TOUCH_CTL_STICK_L, full, 0.0f);
    frame_zero(&s, -1, false);
    CHECK(s.lx == 0 && s.ly == 0, "second stick_l finger ignored: lx=%d", s.lx);
    CHECK(!touch_camera_dragging(), "second stick_l finger is not a camera drag");
    CHECK(touch_control_pressed(TOUCH_CTL_STICK_L), "stick_l still held by first finger");
    finger_move_ctl(3, TOUCH_CTL_STICK_L, full, 0.0f);
    frame_zero(&s, -1, false);
    CHECK(s.lx == 32767, "first finger drives the stick: %d", s.lx);
    touch_finger_up(3);
    frame_zero(&s, -1, false);
    CHECK(s.lx == 0 && !touch_control_pressed(TOUCH_CTL_STICK_L), "first stick_l finger up: no stick");
    touch_finger_up(4);

    // Hidden stick: no touch, no axes, no pressed; the finger is a non-control (camera drag).
    fresh();
    CHECK(write_text(TMP_PATH, "stick_l 0.1153125 0.735 0.32 1\n"), "write hidden stick fixture");
    touch_layout_reload(asp_16_9());
    {
        float x, y;
        ctl_center(TOUCH_CTL_STICK_L, &x, &y);
        CHECK(touch_control_at(x, y, asp_16_9()) != TOUCH_CTL_STICK_L, "hidden stick_l not hit");
        touch_finger_down(5, x, y, asp_16_9());
        CHECK(!touch_control_pressed(TOUCH_CTL_STICK_L), "hidden stick_l not pressed");
        CHECK(touch_camera_dragging(), "hidden stick_l spot -> camera drag");
        finger_move_ctl(5, TOUCH_CTL_STICK_L, 0.10f, 0.0f);
        frame_zero(&s, -1, false);
        CHECK(s.lx == 0 && s.ly == 0, "hidden stick_l adds no left axes");
        CHECK(nearf(s.cdx, 0.10f, 1e-5f) && s.cdy == 0.0f && s.rx == 0 && s.ry == 0,
              "hidden stick_l finger drags the camera: cdx=%g", (double)s.cdx);
        touch_finger_up(5);
    }
    fresh();
}

static void test_camera_drag(void) {
    fresh();
    State s;
    const float a = asp_16_9();
    float ox, oy;

    // empty spot in the middle of the screen
    CHECK(touch_control_at(0.5f, 0.5f, a) == -1, "0.5,0.5 is no control's circle");
    touch_finger_down(1, 0.5f, 0.5f, a);
    CHECK(touch_camera_dragging(), "camera drag finger active");
    CHECK(!touch_control_pressed(TOUCH_CTL_A), "camera drag presses nothing");
    frame_zero(&s, -1, false);
    CHECK(s.b == 0 && s.lx == 0 && s.ly == 0 && s.rx == 0 && s.ry == 0 && s.cdx == 0.0f && s.cdy == 0.0f,
          "no movement: 0");
    CHECK(touch_camera_dragging(), "still dragging while finger down");
    touch_stick_offset(TOUCH_CTL_STICK_R, &ox, &oy);
    CHECK(ox == 0.0f && oy == 0.0f, "drag has no stick offset");

    // A tiny move turns the camera too: direct angles have no stick deadzone. 0.001 * height right.
    touch_finger_motion(1, 0.5f + 0.001f / a, 0.5f, a);
    frame_zero(&s, -1, false);
    CHECK(nearf(s.cdx, 0.001f, 1e-6f) && nearf(s.cdy, 0.0f, 1e-6f), "tiny right move: cdx=%g", (double)s.cdx);
    CHECK(s.rx == 0 && s.ry == 0 && s.lx == 0 && s.ly == 0, "camera drag adds no stick axes");
    touch_stick_offset(TOUCH_CTL_STICK_R, &ox, &oy);
    CHECK(ox == 0.0f && oy == 0.0f, "drag still has no stick offset");

    // The movement is incremental: another 0.05 * height right from the new position.
    touch_finger_motion(1, 0.5f + 0.051f / a, 0.5f, a);
    frame_zero(&s, -1, false);
    CHECK(nearf(s.cdx, 0.05f, 1e-5f) && nearf(s.cdy, 0.0f, 1e-6f), "incremental right move: cdx=%g", (double)s.cdx);
    frame_zero(&s, -1, false);
    CHECK(s.cdx == 0.0f && s.cdy == 0.0f, "movement consumed once");

    // up: screen y down -> camera delta y negative
    touch_finger_motion(1, 0.5f + 0.051f / a, 0.5f - 0.02f, a);
    frame_zero(&s, -1, false);
    CHECK(nearf(s.cdx, 0.0f, 1e-6f) && nearf(s.cdy, -0.02f, 1e-6f), "up movement: cdy=%g", (double)s.cdy);

    // diagonal: x is converted to window-height units with the aspect ratio
    touch_finger_motion(1, 0.5f + 0.081f / a, 0.5f + 0.02f, a);
    frame_zero(&s, -1, false);
    CHECK(nearf(s.cdx, 0.03f, 1e-5f) && nearf(s.cdy, 0.04f, 1e-5f), "diagonal movement: (%g,%g)", (double)s.cdx,
          (double)s.cdy);

    // caller's axes are left alone (touch never turns the camera through the right stick)
    s = state_zero();
    s.rx = 32000;
    s.ry = -100;
    touch_finger_motion(1, 0.5f + 0.091f / a, 0.5f + 0.03f, a);
    frame(&s, -1, false, true);
    CHECK(s.rx == 32000 && s.ry == -100, "caller axes untouched by touch camera: %d %d", s.rx, s.ry);
    CHECK(nearf(s.cdx, 0.01f, 1e-5f) && nearf(s.cdy, 0.01f, 1e-5f), "caller frame movement: (%g,%g)", (double)s.cdx,
          (double)s.cdy);

    touch_finger_up(1);
    frame_zero(&s, -1, false);
    CHECK(s.cdx == 0.0f && s.cdy == 0.0f && !touch_camera_dragging(), "camera released");
    touch_stick_offset(TOUCH_CTL_STICK_R, &ox, &oy);
    CHECK(ox == 0.0f && oy == 0.0f, "offset 0 after camera release");

    // At most one camera drag finger: the first one; a second non-control finger does nothing, even after the
    // first lifts.
    fresh();
    touch_finger_down(2, 0.5f, 0.5f, a);
    touch_finger_down(3, 0.55f, 0.5f, a);
    CHECK(touch_camera_dragging(), "first non-control finger is the camera");
    touch_finger_motion(2, 0.5f + 0.10f / a, 0.5f, a);
    frame_zero(&s, -1, false);
    CHECK(nearf(s.cdx, 0.10f, 1e-5f), "first drag finger drives the camera: cdx=%g", (double)s.cdx);
    touch_finger_motion(3, 0.55f - 0.10f / a, 0.5f, a);
    frame_zero(&s, -1, false);
    CHECK(s.cdx == 0.0f && s.cdy == 0.0f, "second non-control finger ignored: cdx=%g", (double)s.cdx);
    touch_finger_up(2);
    frame_zero(&s, -1, false);
    CHECK(s.cdx == 0.0f && s.cdy == 0.0f, "second finger is not promoted when the first lifts: cdx=%g", (double)s.cdx);
    CHECK(!touch_camera_dragging(), "no camera drag after the first finger lifts");
    touch_finger_up(3);

    // STICK_R finger takes precedence over a camera-drag finger, and the drag resumes when it lifts
    fresh();
    const float fullr = 0.42f * touch_layout_current()->ctl[TOUCH_CTL_STICK_R].size;
    touch_finger_down(10, 0.5f, 0.5f, a);  // camera drag finger
    touch_finger_motion(10, 0.5f + 0.10f / a, 0.5f, a);
    frame_zero(&s, -1, false);
    CHECK(nearf(s.cdx, 0.10f, 1e-5f), "drag alone: cdx=%g", (double)s.cdx);
    finger_down_ctl(11, TOUCH_CTL_STICK_R);  // at the stick's centre
    CHECK(touch_camera_dragging(), "stick_r + drag: camera active");
    frame_zero(&s, -1, false);
    CHECK(s.cdx == 0.0f && s.cdy == 0.0f, "stick_r at centre takes precedence over the drag: (%g,%g)",
          (double)s.cdx, (double)s.cdy);
    touch_stick_offset(TOUCH_CTL_STICK_R, &ox, &oy);
    CHECK(ox == 0.0f && oy == 0.0f, "offset reports the stick while it holds: (%g,%g)", (double)ox, (double)oy);
    finger_move_ctl(11, TOUCH_CTL_STICK_R, 0.0f, -fullr);  // stick full up
    frame_zero(&s, -1, false);
    CHECK(nearf(s.cdx, 0.0f, 1e-6f) && nearf(s.cdy, -fullr, 1e-5f), "stick_r up movement: (%g,%g)", (double)s.cdx,
          (double)s.cdy);
    touch_stick_offset(TOUCH_CTL_STICK_R, &ox, &oy);
    CHECK(nearf(ox, 0.0f, 1e-4f) && nearf(oy, -1.0f, 1e-4f), "offset reports stick_r up: (%g,%g)", (double)ox, (double)oy);
    touch_finger_motion(10, 0.5f - 0.10f / a, 0.5f, a);  // move the drag finger full left
    frame_zero(&s, -1, false);
    CHECK(s.cdx == 0.0f && s.cdy == 0.0f, "drag ignored while stick_r holds: (%g,%g)", (double)s.cdx, (double)s.cdy);
    touch_finger_up(11);
    frame_zero(&s, -1, false);
    CHECK(s.cdx == 0.0f && s.cdy == 0.0f, "lifting stick_r adds no camera movement: (%g,%g)", (double)s.cdx,
          (double)s.cdy);
    touch_finger_motion(10, 0.5f - 0.10f / a, 0.5f - 0.02f, a);  // drag resumes from its current place
    frame_zero(&s, -1, false);
    CHECK(nearf(s.cdx, 0.0f, 1e-6f) && nearf(s.cdy, -0.02f, 1e-6f), "drag resumes after stick_r lifts: (%g,%g)",
          (double)s.cdx, (double)s.cdy);
    CHECK(touch_camera_dragging(), "drag finger still active");
    touch_stick_offset(TOUCH_CTL_STICK_R, &ox, &oy);
    CHECK(ox == 0.0f && oy == 0.0f, "drag has no stick offset after stick_r lifts: (%g,%g)", (double)ox, (double)oy);
    touch_finger_up(10);
    frame_zero(&s, -1, false);
    CHECK(s.cdx == 0.0f && s.cdy == 0.0f && !touch_camera_dragging(), "all camera sources released");

    // STICK_L and a camera drag finger work together: lx/ly and the camera delta independently
    fresh();
    float full = 0.42f * touch_layout_current()->ctl[TOUCH_CTL_STICK_L].size;
    finger_down_ctl(20, TOUCH_CTL_STICK_L);
    finger_move_ctl(20, TOUCH_CTL_STICK_L, full, 0.0f);  // left stick full right
    touch_finger_down(21, 0.5f, 0.5f, a);
    touch_finger_motion(21, 0.5f, 0.5f - 0.10f, a);  // camera full up
    frame_zero(&s, -1, false);
    CHECK(s.lx == 32767 && s.ly == 0, "stick_l right: lx=%d ly=%d", s.lx, s.ly);
    CHECK(nearf(s.cdx, 0.0f, 1e-6f) && nearf(s.cdy, -0.10f, 1e-5f), "camera up: cdy=%g", (double)s.cdy);
    CHECK(s.rx == 0 && s.ry == 0 && s.b == 0, "no right-stick axes or buttons from sticks/drag");
    touch_finger_up(20);
    touch_finger_up(21);
    fresh();
}

static void test_menu_drag(void) {
    fresh();
    State s;
    const float a = asp_16_9();
    const uint64_t t0 = 1000000000ull;

    // A blank-screen drag in an open game menu steps the cursor with D-pad pulses, never the camera.
    touch_set_menu(true, t0);
    touch_finger_down(1, 0.5f, 0.5f, a);
    CHECK(touch_camera_dragging(), "menu drag finger is a blank-space drag finger");
    touch_finger_motion(1, 0.5f + 0.075f / a, 0.5f, a);
    frame_zero(&s, -1, false);
    CHECK(s.b == (1ull << BTN_RIGHT), "menu drag right: %llx", (unsigned long long)s.b);
    CHECK(s.cdx == 0.0f && s.cdy == 0.0f, "menu drag adds no camera delta: (%g,%g)", (double)s.cdx, (double)s.cdy);

    // The pulse lasts 70 ms; the next step waits 130 ms.
    *(&s) = state_zero();
    touch_set_menu(true, t0 + 40000000ull);
    frame_zero(&s, -1, false);
    CHECK(s.b == (1ull << BTN_RIGHT), "menu pulse held at 40 ms");
    touch_set_menu(true, t0 + 80000000ull);
    frame_zero(&s, -1, false);
    CHECK(s.b == 0, "menu pulse ends after 70 ms");
    touch_finger_motion(1, 0.5f + 0.150f / a, 0.5f, a);
    touch_set_menu(true, t0 + 100000000ull);
    frame_zero(&s, -1, false);
    CHECK(s.b == 0, "no menu step during the 130 ms gap");
    touch_set_menu(true, t0 + 131000000ull);
    frame_zero(&s, -1, false);
    CHECK(s.b == (1ull << BTN_RIGHT), "next menu step after the gap");

    // Down, left and up follow the drag's dominant axis (screen y down).
    const uint64_t t1 = t0 + 500000000ull;
    touch_finger_motion(1, 0.5f + 0.150f / a, 0.5f + 0.08f, a);
    touch_set_menu(true, t1);
    frame_zero(&s, -1, false);
    CHECK(s.b == (1ull << BTN_DOWN), "menu drag down: %llx", (unsigned long long)s.b);
    touch_finger_motion(1, 0.5f + 0.150f / a - 0.08f / a, 0.5f + 0.08f, a);
    touch_set_menu(true, t1 + 131000000ull);
    frame_zero(&s, -1, false);
    CHECK(s.b == (1ull << BTN_LEFT), "menu drag left: %llx", (unsigned long long)s.b);
    touch_finger_motion(1, 0.5f + 0.070f / a, 0.5f + 0.08f - 0.08f, a);
    touch_set_menu(true, t1 + 262000000ull);
    frame_zero(&s, -1, false);
    CHECK(s.b == (1ull << BTN_UP), "menu drag up: %llx", (unsigned long long)s.b);

    // Releasing the finger clears the leftover swipe: a small drag after a new touch does not step.
    touch_set_menu(true, t1 + 500000000ull);
    touch_finger_up(1);
    frame_zero(&s, -1, false);
    touch_finger_down(2, 0.5f, 0.5f, a);
    touch_finger_motion(2, 0.5f + 0.050f / a, 0.5f, a);
    touch_set_menu(true, t1 + 700000000ull);
    frame_zero(&s, -1, false);
    CHECK(s.b == 0 && s.cdx == 0.0f, "leftover menu swipe cleared on release");

    // Closing the menu returns the drag to the camera and clears pending pulses.
    touch_set_menu(false, t1 + 800000000ull);
    frame_zero(&s, -1, false);
    CHECK(s.b == 0 && s.cdx == 0.0f && s.cdy == 0.0f, "menu closed: pending swipe dropped");
    touch_finger_motion(2, 0.5f + 0.130f / a, 0.5f, a);
    frame_zero(&s, -1, false);
    CHECK(s.b == 0 && nearf(s.cdx, 0.080f, 1e-5f) && s.cdy == 0.0f, "menu closed: drag turns the camera again: cdx=%g",
          (double)s.cdx);
    touch_finger_up(2);

    // A menu pulse does not survive the menu closing.
    fresh();
    touch_set_menu(true, t0);
    touch_finger_down(3, 0.5f, 0.5f, a);
    touch_finger_motion(3, 0.5f + 0.075f / a, 0.5f, a);
    frame_zero(&s, -1, false);
    CHECK(s.b == (1ull << BTN_RIGHT), "menu pulse before close");
    touch_set_menu(false, t0 + 10000000ull);
    frame_zero(&s, -1, false);
    CHECK(s.b == 0, "menu pulse cleared when the menu closes");
    touch_finger_up(3);
    fresh();
}

static void test_autorun(void) {
    fresh();
    State s;
    float ox, oy;
    float x, y;
    const float size = touch_layout_current()->ctl[TOUCH_CTL_STICK_L].size;  // 0.320 at 16:9
    const float r = size * 0.5f;  // the stick's base radius (height units)

    // idle: the slide-lock target is hidden and takes no taps
    CHECK(!touch_autorun_on() && !touch_control_pressed(TOUCH_CTL_AUTORUN), "idle: auto-run off, not pressed");
    CHECK(!touch_control_rect(TOUCH_CTL_AUTORUN, 1920.0f, 1080.0f, NULL, NULL, NULL), "idle: slide-lock hidden");
    ctl_center(TOUCH_CTL_AUTORUN, &x, &y);
    CHECK(touch_control_at(x, y, asp_16_9()) != TOUCH_CTL_AUTORUN, "idle: slide-lock not hit");
    tap_ctl(1, TOUCH_CTL_AUTORUN);
    CHECK(!touch_autorun_on(), "idle: tapping where it would be does nothing");
    frame_zero(&s, 0, false);
    CHECK(s.ly == 0 && s.b == 0 && !touch_autorun_on(), "idle: no auto-run");

    // ---- rim run: dragging the left thumb past the stick's rim holds R (hysteresis); inside the rim it only walks
    finger_down_ctl(2, TOUCH_CTL_STICK_L);
    frame_zero(&s, 0, false);
    CHECK(s.ly == 0 && s.b == 0, "stick at centre: no R");
    finger_move_ctl(2, TOUCH_CTL_STICK_L, 0.0f, -r);  // at the rim: the axis is already full, still no R
    frame_zero(&s, 0, false);
    CHECK(s.ly == 32767 && s.b == 0, "stick at rim: full axis, no R (ly=%d b=%llx)", s.ly, (unsigned long long)s.b);
    finger_move_ctl(2, TOUCH_CTL_STICK_L, 0.0f, -1.10f * r);  // 10% past the rim
    frame_zero(&s, 0, false);
    CHECK(s.ly == 32767 && s.b == (1ull << BTN_R), "past rim: R held (b=%llx)", (unsigned long long)s.b);
    finger_move_ctl(2, TOUCH_CTL_STICK_L, 0.0f, -1.0f * r);  // back to the rim: hysteresis keeps R
    frame_zero(&s, 0, false);
    CHECK(s.b == (1ull << BTN_R), "back at rim while running: R stays (b=%llx)", (unsigned long long)s.b);
    finger_move_ctl(2, TOUCH_CTL_STICK_L, 0.0f, -0.90f * r);  // inside the rim: stops
    frame_zero(&s, 0, false);
    CHECK(s.b == 0, "inside rim: R off (b=%llx)", (unsigned long long)s.b);
    finger_move_ctl(2, TOUCH_CTL_STICK_L, 0.0f, -1.0f * r);  // at the rim again: not enough to start again
    frame_zero(&s, 0, false);
    CHECK(s.b == 0, "rim after stopping: still walking (b=%llx)", (unsigned long long)s.b);
    finger_move_ctl(2, TOUCH_CTL_STICK_L, 0.0f, -1.10f * r);
    frame_zero(&s, 0, false);
    CHECK(s.b == (1ull << BTN_R), "past rim again: R");
    // sideways past the rim also runs: R is the game's run button whichever way the stick steers
    finger_move_ctl(2, TOUCH_CTL_STICK_L, 1.20f * r, 0.0f);
    frame_zero(&s, 0, false);
    CHECK(s.lx == 32767 && s.ly == 0 && s.b == (1ull << BTN_R), "sideways past rim: R (lx=%d b=%llx)", s.lx,
          (unsigned long long)s.b);
    frame_zero(&s, 0, true);  // drawn: no rim R
    CHECK(s.b == 0, "drawn weapon: no rim R (b=%llx)", (unsigned long long)s.b);
    frame_zero(&s, 14, false);  // Prowler: no rim R
    CHECK(s.b == 0, "Prowler: no rim R (b=%llx)", (unsigned long long)s.b);
    touch_finger_up(2);
    frame_zero(&s, 0, false);
    CHECK(s.b == 0, "stick lifted: no rim R");

    // ---- the padlock: shown while the left stick is dragged. Sliding the stick finger onto it only arms it (it
    // shows pressed); nothing is latched or forced while the finger is down, so the stick keeps steering and can be
    // slid off again. Releasing the finger over the lock latches forward-only auto-run.
    finger_down_ctl(3, TOUCH_CTL_STICK_L);
    CHECK(touch_control_rect(TOUCH_CTL_AUTORUN, 1920.0f, 1080.0f, NULL, NULL, NULL), "stick held: lock shown");
    CHECK(touch_control_at(x, y, asp_16_9()) == TOUCH_CTL_AUTORUN, "stick held: lock hit");
    frame_zero(&s, 0, false);
    CHECK(!touch_autorun_on() && s.ly == 0 && s.b == 0, "stick held at centre: no auto-run");
    CHECK(!touch_control_pressed(TOUCH_CTL_AUTORUN), "stick at centre: lock not armed");
    finger_move_to_ctl(3, TOUCH_CTL_AUTORUN);
    frame_zero(&s, 0, false);
    CHECK(!touch_autorun_on(), "over the lock, still holding: not latched");
    CHECK(touch_control_pressed(TOUCH_CTL_AUTORUN), "over the lock: shown armed/pressed");
    CHECK(s.ly == 32767 && s.b == (1ull << BTN_R), "over the lock: the stick steers forward and is past its rim (R)");
    finger_move_to_ctl(3, TOUCH_CTL_STICK_L);  // back off before lifting: disarms, latches nothing
    frame_zero(&s, 0, false);
    CHECK(!touch_control_pressed(TOUCH_CTL_AUTORUN), "back on the stick: disarmed");
    touch_finger_up(3);
    frame_zero(&s, 0, false);
    CHECK(!touch_autorun_on() && s.ly == 0 && s.b == 0, "lifted off the lock: no latch");

    // slide onto the lock and lift there: the latch takes effect on release
    finger_down_ctl(4, TOUCH_CTL_STICK_L);
    finger_move_to_ctl(4, TOUCH_CTL_AUTORUN);
    frame_zero(&s, 0, false);
    CHECK(!touch_autorun_on() && touch_control_pressed(TOUCH_CTL_AUTORUN), "armed before release");
    touch_finger_up(4);
    CHECK(touch_autorun_on(), "lifted over the lock: latched");
    frame_zero(&s, 0, false);
    CHECK(touch_autorun_on() && s.ly == 32767 && s.b == (1ull << BTN_R), "latched: forward + R (ly=%d b=%llx)", s.ly,
          (unsigned long long)s.b);
    CHECK(touch_control_pressed(TOUCH_CTL_AUTORUN), "latched: lock shown pressed");
    CHECK(touch_control_rect(TOUCH_CTL_AUTORUN, 1920.0f, 1080.0f, NULL, NULL, NULL), "latched: lock shown as on state");

    // every hunter weapon class 0..13 and unknown -1 sheathed: forward + R while on
    for (int w = -1; w < 14; w++) {
        frame_zero(&s, w, false);
        CHECK(s.ly == 32767, "weapon %d sheathed: ly=%d", w, s.ly);
        CHECK(s.b == (1ull << BTN_R), "weapon %d sheathed: R held (%llx)", w, (unsigned long long)s.b);
        CHECK(touch_autorun_on(), "weapon %d sheathed: stays on", w);
    }
    // unknown -1 with drawn: spec turns it off only for 0..13 drawn; forward stays, no R
    frame_zero(&s, -1, true);
    CHECK(s.ly == 32767, "weapon -1 drawn: still forward (%d)", s.ly);
    CHECK(s.b == 0, "weapon -1 drawn: no R (%llx)", (unsigned long long)s.b);
    CHECK(touch_autorun_on(), "weapon -1 drawn: still on");
    frame_zero(&s, -1, false);
    CHECK(touch_autorun_on() && s.b == (1ull << BTN_R), "unknown sheathed again: R");

    // a drawn hunter weapon turns auto-run off (3 = Lance), and the lock target hides
    frame_zero(&s, 3, true);
    CHECK(!touch_autorun_on(), "drawn weapon turns auto-run off");
    CHECK(s.ly == 0 && s.b == 0, "drawn: nothing added (ly=%d b=%llx)", s.ly, (unsigned long long)s.b);
    CHECK(!touch_control_rect(TOUCH_CTL_AUTORUN, 1920.0f, 1080.0f, NULL, NULL, NULL), "drawn: lock hidden");
    frame_zero(&s, 0, true);
    CHECK(s.ly == 0 && s.b == 0 && !touch_autorun_on(), "drawn while off: nothing");

    // drawn is the complete state (input_view_weapon_drawn): it stays true through the sheathe animation, so sliding
    // onto the lock while the weapon is still being put away latches nothing and delivers no R; after the lift, fully
    // sheathed, it stays off until slid onto the lock and released there again.
    finger_down_ctl(5, TOUCH_CTL_STICK_L);
    finger_move_to_ctl(5, TOUCH_CTL_AUTORUN);
    frame_zero(&s, 3, true);
    CHECK(!touch_autorun_on() && s.b == 0, "sheathing (complete drawn): no auto-run, no R (%llx)",
          (unsigned long long)s.b);
    CHECK(!touch_control_rect(TOUCH_CTL_AUTORUN, 1920.0f, 1080.0f, NULL, NULL, NULL),
          "sheathing (complete drawn): lock hidden while sliding");
    touch_finger_up(5);
    frame_zero(&s, 3, false);
    CHECK(!touch_autorun_on() && s.ly == 0 && s.b == 0, "fully sheathed: no latch from the drawn slide (ly=%d b=%llx)",
          s.ly, (unsigned long long)s.b);

    // a Prowler (weapon 14) has no auto-run: sliding to the lock spot does nothing and hides the target
    finger_down_ctl(6, TOUCH_CTL_STICK_L);
    finger_move_to_ctl(6, TOUCH_CTL_AUTORUN);
    frame_zero(&s, 14, false);
    CHECK(!touch_autorun_on() && s.b == 0, "Prowler: slide lock does nothing (b=%llx)", (unsigned long long)s.b);
    CHECK(!touch_control_rect(TOUCH_CTL_AUTORUN, 1920.0f, 1080.0f, NULL, NULL, NULL),
          "Prowler: lock target hidden while sliding");
    touch_finger_up(6);
    frame_zero(&s, 14, false);
    CHECK(!touch_autorun_on() && s.ly == 0 && s.b == 0, "Prowler: stays off");
    frame_zero(&s, 0, false);
    CHECK(!touch_autorun_on() && s.ly == 0 && s.b == 0, "hunter again: off until slid");

    // latch again for the rest
    finger_down_ctl(7, TOUCH_CTL_STICK_L);
    finger_move_to_ctl(7, TOUCH_CTL_AUTORUN);
    frame_zero(&s, 0, false);
    CHECK(!touch_autorun_on(), "held over the lock: not yet");
    touch_finger_up(7);
    CHECK(touch_autorun_on(), "released over the lock: on");
    frame_zero(&s, 0, false);

    // a new touch of the left stick turns latched auto-run off; the target still shows while that stick is held
    finger_down_ctl(8, TOUCH_CTL_STICK_L);
    frame_zero(&s, 0, false);
    CHECK(!touch_autorun_on() && s.ly == 0 && s.b == 0, "new stick touch stops auto-run (ly=%d b=%llx)", s.ly,
          (unsigned long long)s.b);
    CHECK(touch_control_rect(TOUCH_CTL_AUTORUN, 1920.0f, 1080.0f, NULL, NULL, NULL), "stick held: target still shown");
    // sliding that stick onto the lock and lifting latches again
    finger_move_to_ctl(8, TOUCH_CTL_AUTORUN);
    frame_zero(&s, 0, false);
    CHECK(!touch_autorun_on() && touch_control_pressed(TOUCH_CTL_AUTORUN), "sliding again arms only");
    touch_finger_up(8);
    frame_zero(&s, 0, false);
    CHECK(touch_autorun_on(), "released on the lock: on again");

    // tapping the lock while it shows the on state turns auto-run off
    tap_ctl(9, TOUCH_CTL_AUTORUN);
    CHECK(!touch_autorun_on(), "tap lock while on turns it off");
    frame_zero(&s, 0, false);
    CHECK(s.ly == 0 && s.b == 0 && !touch_autorun_on(), "off: no forward/R");
    CHECK(!touch_control_rect(TOUCH_CTL_AUTORUN, 1920.0f, 1080.0f, NULL, NULL, NULL), "off: lock hidden again");

    // a second finger tapping the lock while the stick is held: on for the tap, then the held stick turns it off
    finger_down_ctl(10, TOUCH_CTL_STICK_L);
    tap_ctl(11, TOUCH_CTL_AUTORUN);
    CHECK(touch_autorun_on(), "tap lock while stick held: momentarily on");
    frame_zero(&s, 0, false);
    CHECK(!touch_autorun_on() && s.ly == 0 && s.b == 0, "held stick turns it off");
    // a tap released outside the lock does not toggle
    {
        float lx, ly;
        ctl_center(TOUCH_CTL_AUTORUN, &lx, &ly);
        touch_finger_down(12, lx, ly, asp_16_9());
        touch_finger_motion(12, 0.5f, 0.5f, asp_16_9());
        touch_finger_up(12);
    }
    CHECK(!touch_autorun_on(), "AUTORUN released outside: no toggle");
    touch_finger_up(10);
    frame_zero(&s, 0, false);
    CHECK(s.ly == 0 && s.b == 0 && !touch_autorun_on(), "after stick lifted: off");

    // the left stick inside the rim still walks at full tilt without R (0.42 * size = 0.84 x radius is full axis)
    finger_down_ctl(13, TOUCH_CTL_STICK_L);
    finger_move_ctl(13, TOUCH_CTL_STICK_L, 0.0f, -0.42f * size);
    frame_zero(&s, 0, false);
    CHECK(!touch_autorun_on() && s.ly == 32767 && s.b == 0, "stick full inside the rim: walks, no R (ly=%d b=%llx)", s.ly,
          (unsigned long long)s.b);
    touch_finger_up(13);
    frame_zero(&s, 0, false);

    // caller's physical inputs: forward added and clamped; buttons OR-ed (latch via slide + release)
    finger_down_ctl(14, TOUCH_CTL_STICK_L);
    finger_move_to_ctl(14, TOUCH_CTL_AUTORUN);
    frame_zero(&s, 0, false);
    touch_finger_up(14);
    frame_zero(&s, 0, false);
    CHECK(touch_autorun_on(), "latched for caller merge");
    s = state_zero();
    s.b = 1ull << BTN_A;
    s.lx = 50;
    s.ly = -1000;
    s.rx = 10;
    s.ry = -10;
    frame(&s, 0, false, true);
    CHECK(s.ly == 31767, "auto-run adds to caller ly: -1000 + 32767 = %d", s.ly);
    CHECK(s.b == ((1ull << BTN_R) | (1ull << BTN_A)), "auto-run ORs R with caller A: %llx", (unsigned long long)s.b);
    CHECK(s.lx == 50 && s.rx == 10 && s.ry == -10, "other caller axes untouched");
    s = state_zero();
    s.ly = 1000;
    frame(&s, 0, false, true);
    CHECK(s.ly == 32767, "caller ly 1000 + 32767 clamped: %d", s.ly);

    // !active clears auto-run and rim run, and adds nothing
    s = state_zero();
    s.b = 1ull << BTN_B;
    s.lx = 11;
    s.ly = 22;
    s.rx = 33;
    s.ry = 44;
    CHECK(frame(&s, 0, false, false) == 0, "inactive frame returns 0");
    CHECK(!touch_autorun_on(), "inactive frame clears auto-run");
    CHECK(s.b == (1ull << BTN_B) && s.lx == 11 && s.ly == 22 && s.rx == 33 && s.ry == 44,
          "inactive frame adds nothing (b=%llx lx=%d ly=%d rx=%d ry=%d)", (unsigned long long)s.b, s.lx, s.ly, s.rx, s.ry);
    frame_zero(&s, 0, false);
    CHECK(s.ly == 0 && s.b == 0, "auto-run stays off after inactive frame");

    // resetting the fingers (focus lost / menu) drops the armed slide; an already latched auto-run stays on
    finger_down_ctl(15, TOUCH_CTL_STICK_L);
    finger_move_to_ctl(15, TOUCH_CTL_AUTORUN);
    frame_zero(&s, 0, false);
    touch_finger_up(15);
    frame_zero(&s, 0, false);
    CHECK(touch_autorun_on(), "latched before reset");
    touch_fingers_reset();
    frame_zero(&s, 0, false);
    CHECK(touch_autorun_on() && s.ly == 32767 && s.b == (1ull << BTN_R), "reset fingers: latched auto-run stays on");

    // an autorun hidden by the layout is neither shown nor a latch target (the stick still steers; sliding up to
    // the hidden lock spot is past the rim, so rim R may show while the finger is there, but lifting latches nothing)
    fresh();
    CHECK(write_text(TMP_PATH, "autorun 0.205 0.470 0.085 1\n"), "write hidden autorun fixture");
    touch_layout_reload(asp_16_9());
    finger_down_ctl(16, TOUCH_CTL_STICK_L);
    finger_move_to_ctl(16, TOUCH_CTL_AUTORUN);
    frame_zero(&s, 0, false);
    CHECK(!touch_autorun_on(), "layout-hidden autorun: slide does not latch");
    CHECK(!touch_control_rect(TOUCH_CTL_AUTORUN, 1920.0f, 1080.0f, NULL, NULL, NULL), "layout-hidden autorun: not shown");
    CHECK(!touch_control_pressed(TOUCH_CTL_AUTORUN), "layout-hidden autorun: not pressed");
    touch_finger_up(16);
    frame_zero(&s, 0, false);
    CHECK(!touch_autorun_on() && s.ly == 0 && s.b == 0, "layout-hidden autorun: release does not latch");

    touch_stick_offset(TOUCH_CTL_STICK_L, &ox, &oy);
    CHECK(ox == 0.0f && oy == 0.0f, "no stick offset");
    fresh();
}

static void test_controls_effective(void) {
    // [Touch] HideWithController: a connected controller hides enabled controls; disconnecting brings them back
    CHECK(touch_controls_effective(1, 1, 1) == 0, "enabled + hide + controller connected is hidden");
    CHECK(touch_controls_effective(1, 1, 0) == 1, "enabled + hide + no controller is shown");
    CHECK(touch_controls_effective(1, 0, 1) == 1, "hide off keeps the controls beside a controller");
    CHECK(touch_controls_effective(0, 0, 0) == 0, "disabled stays off without a controller");
    CHECK(touch_controls_effective(0, 1, 0) == 0, "disabled stays off with hide on");
    CHECK(touch_controls_effective(0, 1, 1) == 0, "disabled stays off with a controller");
}
static void test_inactive_reset_wants(void) {
    fresh();
    State s;

    // pending taps are dropped by an inactive frame (returned as 0, not delivered later)
    tap_ctl(1, TOUCH_CTL_HOME);
    s = state_zero();
    CHECK(frame(&s, -1, false, false) == 0, "inactive frame returns 0 despite a queued HOME tap");
    frame_zero(&s, -1, false);
    CHECK(frame(&s, -1, false, true) == 0, "dropped HOME tap is not delivered on resume");

    // inactive adds nothing from held controls and fingers stay tracked until reset
    finger_down_ctl(2, TOUCH_CTL_A);
    finger_down_ctl(3, TOUCH_CTL_STICK_L);
    finger_move_ctl(3, TOUCH_CTL_STICK_L, 0.42f * touch_layout_current()->ctl[TOUCH_CTL_STICK_L].size, 0.0f);
    touch_finger_down(4, 0.5f, 0.5f, asp_16_9());
    touch_finger_motion(4, 0.5f + 0.10f / asp_16_9(), 0.5f, asp_16_9());
    s = state_zero();
    s.b = 1ull << BTN_Y;
    s.lx = 100;
    s.ly = -100;
    s.rx = 200;
    s.ry = -200;
    CHECK(frame(&s, 0, false, false) == 0, "inactive frame with fingers returns 0");
    CHECK(s.b == (1ull << BTN_Y) && s.lx == 100 && s.ly == -100 && s.rx == 200 && s.ry == -200 && s.cdx == 0.0f &&
              s.cdy == 0.0f,
          "inactive frame keeps the caller's state and drops camera movement (b=%llx axes %d %d %d %d)", (unsigned long long)s.b,
          s.lx, s.ly, s.rx, s.ry);

    // touch_fingers_reset lifts everything without queueing taps
    touch_fingers_reset();
    CHECK(!touch_control_pressed(TOUCH_CTL_A) && !touch_control_pressed(TOUCH_CTL_STICK_L), "reset releases controls");
    CHECK(!touch_camera_dragging(), "reset stops camera drag");
    frame_zero(&s, 0, false);
    CHECK(s.b == 0 && s.lx == 0 && s.ly == 0 && s.rx == 0 && s.ry == 0, "reset: nothing added");
    CHECK(frame_zero(&s, -1, false) == 0, "reset queues no taps");
    {
        float ox, oy;
        touch_stick_offset(TOUCH_CTL_STICK_L, &ox, &oy);
        CHECK(ox == 0.0f && oy == 0.0f, "reset: stick offset 0");
    }

    // a finger held across reset does not come back as pressed; new fingers work again
    finger_down_ctl(5, TOUCH_CTL_A);
    touch_fingers_reset();
    CHECK(!touch_control_pressed(TOUCH_CTL_A), "finger gone after reset");
    finger_down_ctl(5, TOUCH_CTL_A);
    CHECK(touch_control_pressed(TOUCH_CTL_A), "same id can press again after reset");
    frame_zero(&s, 0, false);
    CHECK(s.b == (1ull << BTN_A), "pressed again: %llx", (unsigned long long)s.b);
    touch_fingers_reset();
    fresh();
}

static void test_toggle_mode(void) {
    fresh();
    State s;

    // Which controls can use toggle/hold mode
    CHECK(touch_control_can_toggle(TOUCH_CTL_A), "A can toggle");
    CHECK(touch_control_can_toggle(TOUCH_CTL_XA), "XA can toggle");
    CHECK(touch_control_can_toggle(TOUCH_CTL_ZR), "ZR can toggle");
    CHECK(touch_control_can_toggle(TOUCH_CTL_L3) && touch_control_can_toggle(TOUCH_CTL_R3), "stick clicks can toggle");
    CHECK(touch_control_can_toggle(TOUCH_CTL_COMBO1) && touch_control_can_toggle(TOUCH_CTL_COMBO6), "combos can toggle");
    CHECK(!touch_control_can_toggle(TOUCH_CTL_STICK_L) && !touch_control_can_toggle(TOUCH_CTL_STICK_R),
          "sticks are hold-only");
    CHECK(!touch_control_can_toggle(TOUCH_CTL_DPAD) && !touch_control_can_toggle(TOUCH_CTL_AUTORUN),
          "D-pad and auto-run are hold-only");
    CHECK(!touch_control_can_toggle(TOUCH_CTL_HOME) && !touch_control_can_toggle(TOUCH_CTL_LOCK) &&
              !touch_control_can_toggle(TOUCH_CTL_CHAT),
          "tap controls are hold-only");
    CHECK(!touch_control_toggle_mode(TOUCH_CTL_A), "A is hold mode by default");

    // Configure A, XA and combo 1 as toggle buttons through the editor (the layout copy commits to touch.txt).
    touch_edit_begin(0.0f);
    TouchLayout *e = touch_edit_layout();
    CHECK(e != NULL, "editor open");
    if (!e) return;
    e->ctl[TOUCH_CTL_A].toggle = true;
    e->ctl[TOUCH_CTL_XA].toggle = true;
    e->ctl[TOUCH_CTL_COMBO1].toggle = true;
    e->ctl[TOUCH_CTL_STICK_R].toggle = true;  // (not a button: sanitized away on commit)
    touch_edit_commit();
    CHECK(touch_control_toggle_mode(TOUCH_CTL_A) && touch_control_toggle_mode(TOUCH_CTL_XA) &&
              touch_control_toggle_mode(TOUCH_CTL_COMBO1),
          "toggle modes are live after commit");
    CHECK(!touch_control_toggle_mode(TOUCH_CTL_STICK_R), "non-button toggle mode sanitized");
    {
        char *txt = read_text(TMP_PATH);
        CHECK(txt && strstr(txt, "a 0.924062 0.68 0.115 0 1\n") != NULL, "touch.txt stores A toggle mode: %s",
              txt ? txt : "(no file)");
        CHECK(txt && strstr(txt, "b 0.870625 0.775 0.115 0\n") != NULL, "hold-mode buttons keep the old line shape");
    }

    // A toggle button: a tap latches it, the next tap releases it; a finger merely down does not press it.
    frame_zero(&s, -1, false);
    CHECK(s.b == 0, "toggle A starts off");
    finger_down_ctl(1, TOUCH_CTL_A);
    frame_zero(&s, -1, false);
    CHECK(s.b == 0 && !touch_control_pressed(TOUCH_CTL_A), "finger down on toggle A does not press yet");
    touch_finger_up(1);
    frame_zero(&s, -1, false);
    CHECK(s.b == (1ull << BTN_A), "tap latches A: %llx", (unsigned long long)s.b);
    CHECK(touch_control_pressed(TOUCH_CTL_A), "latched A shows pressed");
    frame_zero(&s, -1, false);
    CHECK(s.b == (1ull << BTN_A), "A stays held across frames");
    tap_ctl(2, TOUCH_CTL_A);
    frame_zero(&s, -1, false);
    CHECK(s.b == 0 && !touch_control_pressed(TOUCH_CTL_A), "second tap releases A");

    // A toggle released outside the control does not flip.
    finger_down_ctl(3, TOUCH_CTL_A);
    touch_finger_motion(3, 0.5f, 0.5f, asp_16_9());
    touch_finger_up(3);
    frame_zero(&s, -1, false);
    CHECK(s.b == 0, "release outside toggle A changes nothing");

    // Two fingers on the same toggle button are one tap: only the last release flips it.
    finger_down_ctl(4, TOUCH_CTL_A);
    finger_down_ctl(5, TOUCH_CTL_A);
    touch_finger_up(4);
    frame_zero(&s, -1, false);
    CHECK(s.b == 0, "first of two fingers on toggle A does not flip it");
    touch_finger_up(5);
    frame_zero(&s, -1, false);
    CHECK(s.b == (1ull << BTN_A), "last finger on toggle A flips it on");
    tap_ctl(6, TOUCH_CTL_A);
    frame_zero(&s, -1, false);
    CHECK(s.b == 0, "toggle A off again");

    // Reset and an inactive frame release every latch (no button stays stuck after a menu or focus loss).
    tap_ctl(7, TOUCH_CTL_A);
    frame_zero(&s, -1, false);
    CHECK(s.b == (1ull << BTN_A), "A latched before reset");
    touch_fingers_reset();
    frame_zero(&s, -1, false);
    CHECK(s.b == 0 && !touch_control_pressed(TOUCH_CTL_A), "reset releases latched A");
    tap_ctl(8, TOUCH_CTL_A);
    frame_zero(&s, -1, false);
    CHECK(s.b == (1ull << BTN_A), "A latched before inactive frame");
    s = state_zero();
    CHECK(frame(&s, -1, false, false) == 0 && s.b == 0, "inactive frame adds nothing and clears A");
    frame_zero(&s, -1, false);
    CHECK(s.b == 0, "A stays released after inactive frame");

    // Hold-mode B is unchanged.
    finger_down_ctl(9, TOUCH_CTL_B);
    frame_zero(&s, -1, false);
    CHECK(s.b == (1ull << BTN_B), "hold-mode B pressed while down");
    touch_finger_up(9);
    frame_zero(&s, -1, false);
    CHECK(s.b == 0, "hold-mode B released");

    // A toggle-mode XA keeps the sheathed special-draw chord latched until the next tap.
    tap_ctl(10, TOUCH_CTL_XA);
    frame_zero(&s, 0, false);
    CHECK(s.b == ((1ull << BTN_R) | (1ull << BTN_X) | (1ull << BTN_A)), "toggle XA latches R+X+A: %llx",
          (unsigned long long)s.b);
    frame_zero(&s, 0, true);
    CHECK(s.b == ((1ull << BTN_R) | (1ull << BTN_X) | (1ull << BTN_A)), "toggle XA chord stays latched: %llx",
          (unsigned long long)s.b);
    tap_ctl(11, TOUCH_CTL_XA);
    frame_zero(&s, 0, true);
    CHECK(s.b == 0, "second tap releases toggle XA: %llx", (unsigned long long)s.b);

    // A toggle-mode combined button holds its configured mask until tapped again.
    uint32_t masks[TOUCH_COMBO_COUNT] = {1u << BTN_X, 0, 0, 0, 0, 0};
    const char *labels[TOUCH_COMBO_COUNT] = {"X", "", "", "", "", ""};
    touch_set_combos(masks, labels);
    tap_ctl(12, TOUCH_CTL_COMBO1);
    frame_zero(&s, 0, false);
    CHECK(s.b == (1ull << BTN_X), "toggle combo latches X: %llx", (unsigned long long)s.b);
    frame_zero(&s, 0, false);
    CHECK(s.b == (1ull << BTN_X), "toggle combo stays held");
    tap_ctl(13, TOUCH_CTL_COMBO1);
    frame_zero(&s, 0, false);
    CHECK(s.b == 0, "second tap releases toggle combo");
    touch_set_combos(NULL, NULL);

    // Turning toggle mode off returns the button to hold mode.
    touch_edit_begin(0.0f);
    e = touch_edit_layout();
    if (e) e->ctl[TOUCH_CTL_A].toggle = false;
    touch_edit_commit();
    CHECK(!touch_control_toggle_mode(TOUCH_CTL_A), "A is hold mode again");
    tap_ctl(14, TOUCH_CTL_A);
    frame_zero(&s, -1, false);
    CHECK(s.b == 0, "a quick tap in hold mode leaves nothing latched");
    finger_down_ctl(15, TOUCH_CTL_A);
    frame_zero(&s, -1, false);
    CHECK(s.b == (1ull << BTN_A), "hold mode A pressed while down again");
    touch_finger_up(15);
    frame_zero(&s, -1, false);
    CHECK(s.b == 0, "hold mode A released");
    fresh();
}

static void test_toggles_and_combos(void) {
    fresh();
    State s;
    float x, y;

    // The monster lock-on button: shown only while host_input says a quest with LockOn is on; a tap queues
    // TOUCH_WANT_LOCK (the host toggles the lock; the button itself only reports the tap).
    touch_set_lock_available(false);
    ctl_center(TOUCH_CTL_LOCK, &x, &y);
    CHECK(touch_control_at(x, y, asp_16_9()) != TOUCH_CTL_LOCK, "unavailable lock button not hit");
    CHECK(!touch_control_rect(TOUCH_CTL_LOCK, 1920.0f, 1080.0f, NULL, NULL, NULL), "unavailable lock button not shown");
    tap_ctl(1, TOUCH_CTL_LOCK);
    CHECK((frame_zero(&s, 0, false) & TOUCH_WANT_LOCK) == 0, "hidden lock button queues nothing");
    touch_set_lock_available(true);
    CHECK(touch_control_rect(TOUCH_CTL_LOCK, 1920.0f, 1080.0f, NULL, NULL, NULL), "available lock button shown");
    CHECK(touch_control_at(x, y, asp_16_9()) == TOUCH_CTL_LOCK, "available lock button hit");
    tap_ctl(1, TOUCH_CTL_LOCK);
    CHECK((frame_zero(&s, 0, false) & TOUCH_WANT_LOCK) != 0, "lock button tap queues TOUCH_WANT_LOCK");
    CHECK((frame_zero(&s, 0, false) & TOUCH_WANT_LOCK) == 0, "TOUCH_WANT_LOCK is one-shot");

    // Game start: the right stick and D-pad are hidden, but their toggle buttons are shown; target controls are not
    // hit or drawn while hidden.
    touch_set_show(TOUCH_CTL_STICK_R, false);
    touch_set_show(TOUCH_CTL_DPAD, false);
    ctl_center(TOUCH_CTL_STICK_R, &x, &y);
    CHECK(touch_control_at(x, y, asp_16_9()) != TOUCH_CTL_STICK_R, "default: right stick not hit");
    CHECK(!touch_control_rect(TOUCH_CTL_STICK_R, 1920.0f, 1080.0f, NULL, NULL, NULL), "default: right stick not shown");
    ctl_center(TOUCH_CTL_DPAD, &x, &y);
    CHECK(touch_control_at(x, y, asp_16_9()) != TOUCH_CTL_DPAD, "default: D-pad not hit");
    CHECK(!touch_control_rect(TOUCH_CTL_DPAD, 1920.0f, 1080.0f, NULL, NULL, NULL), "default: D-pad not shown");
    ctl_center(TOUCH_CTL_RSTICK_TOGGLE, &x, &y);
    CHECK(touch_control_at(x, y, asp_16_9()) == TOUCH_CTL_RSTICK_TOGGLE, "right stick toggle hit");
    CHECK(touch_control_rect(TOUCH_CTL_RSTICK_TOGGLE, 1920.0f, 1080.0f, NULL, NULL, NULL), "right stick toggle shown");
    ctl_center(TOUCH_CTL_DPAD_TOGGLE, &x, &y);
    CHECK(touch_control_at(x, y, asp_16_9()) == TOUCH_CTL_DPAD_TOGGLE, "D-pad toggle hit");
    CHECK(touch_control_rect(TOUCH_CTL_DPAD_TOGGLE, 1920.0f, 1080.0f, NULL, NULL, NULL), "D-pad toggle shown");
    CHECK(!touch_control_toggled(TOUCH_CTL_RSTICK_TOGGLE) && !touch_control_toggled(TOUCH_CTL_DPAD_TOGGLE),
          "default: both toggled off");
    CHECK(!touch_control_toggled(TOUCH_CTL_A), "non-toggle: toggled false");

    // Tap the right-stick toggle: shown and hittable; tap again: hidden. The toggle itself adds no buttons or axes.
    tap_ctl(1, TOUCH_CTL_RSTICK_TOGGLE);
    CHECK(touch_control_toggled(TOUCH_CTL_RSTICK_TOGGLE), "right stick toggled on");
    CHECK(touch_control_rect(TOUCH_CTL_STICK_R, 1920.0f, 1080.0f, NULL, NULL, NULL), "right stick shown after toggle");
    ctl_center(TOUCH_CTL_STICK_R, &x, &y);
    CHECK(touch_control_at(x, y, asp_16_9()) == TOUCH_CTL_STICK_R, "right stick hit after toggle");
    frame_zero(&s, 0, false);
    CHECK(s.b == 0 && s.rx == 0 && s.ry == 0 && s.cdx == 0.0f && s.cdy == 0.0f, "toggle adds nothing");
    finger_down_ctl(2, TOUCH_CTL_STICK_R);
    finger_move_ctl(2, TOUCH_CTL_STICK_R, 0.0f, -0.05f);
    tap_ctl(3, TOUCH_CTL_RSTICK_TOGGLE);  // (a second finger hides it: the held right-stick finger is dropped)
    CHECK(!touch_control_toggled(TOUCH_CTL_RSTICK_TOGGLE) && !touch_control_pressed(TOUCH_CTL_STICK_R),
          "hiding the right stick releases its finger");
    frame_zero(&s, 0, false);
    CHECK(s.rx == 0 && s.ry == 0 && s.cdx == 0.0f && s.cdy == 0.0f,
          "hidden right stick adds no camera movement (cdx=%g cdy=%g)", (double)s.cdx, (double)s.cdy);
    touch_finger_up(2);

    // D-pad toggle: D-pad works when shown; hiding it drops a held D-pad finger and its directions.
    tap_ctl(4, TOUCH_CTL_DPAD_TOGGLE);
    CHECK(touch_control_toggled(TOUCH_CTL_DPAD_TOGGLE), "D-pad toggled on");
    CHECK(touch_control_rect(TOUCH_CTL_DPAD, 1920.0f, 1080.0f, NULL, NULL, NULL), "D-pad shown after toggle");
    finger_down_ctl(5, TOUCH_CTL_DPAD);
    finger_move_ctl(5, TOUCH_CTL_DPAD, 0.0f, -0.10f);
    frame_zero(&s, 0, false);
    CHECK(s.b == (1ull << BTN_UP), "shown D-pad up: b=%llx", (unsigned long long)s.b);
    tap_ctl(6, TOUCH_CTL_DPAD_TOGGLE);
    CHECK(!touch_control_toggled(TOUCH_CTL_DPAD_TOGGLE) && !touch_control_pressed(TOUCH_CTL_DPAD),
          "hiding the D-pad releases its finger");
    frame_zero(&s, 0, false);
    CHECK(s.b == 0, "hidden D-pad adds no direction: b=%llx", (unsigned long long)s.b);
    touch_finger_up(5);

    // A toggle hidden by the layout is neither shown nor hit; tapping where it was changes nothing.
    CHECK(write_text(TMP_PATH, "right_stick_toggle 0.4625 0.9 0.075 1\n"), "write hidden right-stick toggle fixture");
    touch_layout_reload(asp_16_9());
    ctl_center(TOUCH_CTL_RSTICK_TOGGLE, &x, &y);
    CHECK(touch_control_at(x, y, asp_16_9()) != TOUCH_CTL_RSTICK_TOGGLE, "layout-hidden toggle not hit");
    CHECK(!touch_control_rect(TOUCH_CTL_RSTICK_TOGGLE, 1920.0f, 1080.0f, NULL, NULL, NULL),
          "layout-hidden toggle not shown");
    tap_ctl(7, TOUCH_CTL_RSTICK_TOGGLE);
    CHECK(!touch_control_toggled(TOUCH_CTL_RSTICK_TOGGLE), "layout-hidden toggle tap does nothing");

    // Combined buttons: hidden while unset; once set they hit, show their labels, and press the OR of their buttons.
    fresh();
    char label[TOUCH_COMBO_LABEL_MAX];
    ctl_center(TOUCH_CTL_COMBO1, &x, &y);
    CHECK(touch_control_at(x, y, asp_16_9()) != TOUCH_CTL_COMBO1, "unset combo not hit");
    CHECK(!touch_control_rect(TOUCH_CTL_COMBO1, 1920.0f, 1080.0f, NULL, NULL, NULL), "unset combo not shown");
    CHECK(!touch_combo_defined(0), "combo 1 undefined");
    CHECK(!strcmp(touch_combo_label_at(0, label, sizeof label), "Combo 1"), "unset combo placeholder label: %s", label);
    CHECK(touch_combo_label_at(-1, label, sizeof label)[0] == '\0' &&
              touch_combo_label_at(TOUCH_COMBO_COUNT, label, sizeof label)[0] == '\0',
          "bad combo indices give empty labels");
    unsigned long long want_bits[6] = {
        (1ull << BTN_A) | (1ull << BTN_X),
        (1ull << BTN_ZL) | (1ull << BTN_R),
        (1ull << BTN_L) | (1ull << BTN_UP),
        0,
        (1ull << BTN_Y),
        (1ull << BTN_B),
    };
    uint32_t masks[TOUCH_COMBO_COUNT] = {
        (uint32_t)want_bits[0], (uint32_t)want_bits[1], (uint32_t)want_bits[2], 0, (uint32_t)want_bits[4],
        (uint32_t)want_bits[5],
    };
    const char *labels[TOUCH_COMBO_COUNT] = {"A+X", "Guard+R", "L+Up", "", "Potion", "B"};
    touch_set_combos(masks, labels);
    CHECK(touch_combo_defined(0) && touch_combo_defined(1) && touch_combo_defined(2) && !touch_combo_defined(3) &&
              touch_combo_defined(4) && touch_combo_defined(5),
          "defined combos follow the masks");
    CHECK(touch_combo_defined(-1) == false && touch_combo_defined(TOUCH_COMBO_COUNT) == false, "bad combo index");
    CHECK(!strcmp(touch_combo_label_at(0, label, sizeof label), "A+X"), "combo 1 label: %s", label);
    CHECK(!strcmp(touch_combo_label_at(4, label, sizeof label), "Potion"), "custom combo label: %s", label);
    CHECK(touch_control_rect(TOUCH_CTL_COMBO1, 1920.0f, 1080.0f, NULL, NULL, NULL), "set combo 1 shown");
    CHECK(!touch_control_rect(TOUCH_CTL_COMBO4, 1920.0f, 1080.0f, NULL, NULL, NULL), "unset combo 4 not shown");
    ctl_center(TOUCH_CTL_COMBO1, &x, &y);
    CHECK(touch_control_at(x, y, asp_16_9()) == TOUCH_CTL_COMBO1, "set combo 1 hit");
    finger_down_ctl(10, TOUCH_CTL_COMBO1);
    CHECK(touch_control_pressed(TOUCH_CTL_COMBO1), "combo 1 pressed");
    frame_zero(&s, 0, false);
    CHECK(s.b == want_bits[0], "combo 1 presses A+X: b=%llx", (unsigned long long)s.b);
    finger_down_ctl(11, TOUCH_CTL_COMBO2);
    frame_zero(&s, 0, false);
    CHECK(s.b == (want_bits[0] | want_bits[1]), "combo 1 + combo 2 OR their buttons: b=%llx", (unsigned long long)s.b);
    touch_finger_up(10);
    frame_zero(&s, 0, false);
    CHECK(s.b == want_bits[1], "release combo 1 leaves combo 2: b=%llx", (unsigned long long)s.b);
    touch_finger_up(11);
    frame_zero(&s, 0, false);
    CHECK(s.b == 0, "combos released: b=%llx", (unsigned long long)s.b);
    // A combo's own button bits combine with the caller's physical buttons (OR-ed, not replaced).
    finger_down_ctl(12, TOUCH_CTL_COMBO5);
    s = state_zero();
    s.b = 1ull << BTN_A;
    frame(&s, 0, false, true);
    CHECK(s.b == ((1ull << BTN_A) | want_bits[4]), "combo ORs caller buttons: b=%llx", (unsigned long long)s.b);
    touch_finger_up(12);
    frame_zero(&s, 0, false);
    // Hiding a combo in the layout hides it; setting its mask to 0 hides it too.
    CHECK(write_text(TMP_PATH, "combo1 0.4465 0.36 0.085 1\n"), "write hidden combo fixture");
    touch_layout_reload(asp_16_9());
    CHECK(!touch_control_rect(TOUCH_CTL_COMBO1, 1920.0f, 1080.0f, NULL, NULL, NULL), "layout-hidden combo not shown");
    ctl_center(TOUCH_CTL_COMBO1, &x, &y);
    CHECK(touch_control_at(x, y, asp_16_9()) != TOUCH_CTL_COMBO1, "layout-hidden combo not hit");
    masks[0] = 0;
    touch_set_combos(masks, labels);
    CHECK(!touch_combo_defined(0) && !touch_control_rect(TOUCH_CTL_COMBO2, 1920.0f, 1080.0f, NULL, NULL, NULL) == false,
          "clearing one mask leaves the others");
    fresh();
}

static void test_editor(void) {
    fresh();
    State s;
    float cx, cy, r;
    const TouchLayout *live = touch_layout_current();
    TouchLayout before = *live;

    // not editing
    CHECK(!touch_edit_active(), "not editing");
    CHECK(touch_edit_layout() == NULL, "edit layout NULL before begin");
    CHECK(!touch_edit_rect(TOUCH_CTL_A, 1000.0f, 500.0f, &cx, &cy, &r), "edit_rect false before begin");
    touch_edit_reset(0.0f);  // no-op when not editing
    touch_edit_commit();     // no-op
    touch_edit_cancel();     // no-op
    CHECK(!touch_edit_active() && touch_edit_layout() == NULL, "no-ops when not editing");

    // begin copies the live layout
    touch_edit_begin(0.0f);
    CHECK(touch_edit_active(), "editing");
    TouchLayout *e = touch_edit_layout();
    CHECK(e != NULL, "edit layout pointer");
    if (!e) return;
    check_layout_close(e, &before, 1e-6f, "begin copies live");
    CHECK(!touch_edit_rect(-1, 1000.0f, 500.0f, &cx, &cy, &r), "edit_rect bad ctl");
    CHECK(!touch_edit_rect(TOUCH_CTL_COUNT, 1000.0f, 500.0f, &cx, &cy, &r), "edit_rect bad ctl COUNT");

    // modify the copy: live is untouched until commit
    e->ctl[TOUCH_CTL_A].x = 0.5f;
    e->ctl[TOUCH_CTL_A].y = 0.5f;
    e->ctl[TOUCH_CTL_A].size = 0.2f;
    e->ctl[TOUCH_CTL_CAPTURE].hidden = false;
    e->ctl[TOUCH_CTL_ANVIL].x = 0.3f;
    CHECK(touch_edit_rect(TOUCH_CTL_A, 1000.0f, 500.0f, &cx, &cy, &r), "edit_rect A true");
    CHECK(nearf(cx, 500.0f, 1e-3f) && nearf(cy, 250.0f, 1e-3f) && nearf(r, 50.0f, 1e-3f), "edit_rect A (%g,%g,%g)",
          (double)cx, (double)cy, (double)r);
    CHECK(touch_edit_rect(TOUCH_CTL_CAPTURE, 1000.0f, 500.0f, &cx, &cy, &r), "edit_rect shows hidden controls");
    CHECK(touch_control_rect(TOUCH_CTL_ANVIL, 1000.0f, 500.0f, &cx, &cy, &r), "live rect shows the anvil (shown default)");
    CHECK(touch_control_rect(TOUCH_CTL_CAPTURE, 1000.0f, 500.0f, &cx, &cy, &r) == false, "live capture still hidden");
    CHECK(touch_control_rect(TOUCH_CTL_A, 1000.0f, 500.0f, &cx, &cy, &r) && nearf(cx, before.ctl[TOUCH_CTL_A].x * 1000.0f, 1e-3f),
          "live A unchanged while editing");
    CHECK(nearf(live->ctl[TOUCH_CTL_A].x, before.ctl[TOUCH_CTL_A].x, 1e-6f), "live layout untouched while editing");
    CHECK(!file_exists(TMP_PATH), "no file written while editing");

    // fingers reset on commit; a finger captured before commit is gone
    finger_down_ctl(7, TOUCH_CTL_B);
    CHECK(touch_control_pressed(TOUCH_CTL_B), "finger on B before commit");
    touch_edit_commit();
    CHECK(!touch_edit_active() && touch_edit_layout() == NULL, "commit closes the editor");
    CHECK(!touch_control_pressed(TOUCH_CTL_B), "commit resets fingers");
    frame_zero(&s, -1, false);
    CHECK(s.b == 0, "no B after commit: %llx", (unsigned long long)s.b);
    live = touch_layout_current();
    CHECK(nearf(live->ctl[TOUCH_CTL_A].x, 0.5f, 1e-6f) && nearf(live->ctl[TOUCH_CTL_A].y, 0.5f, 1e-6f) &&
              nearf(live->ctl[TOUCH_CTL_A].size, 0.2f, 1e-6f),
          "commit makes A live: x=%g y=%g size=%g", (double)live->ctl[TOUCH_CTL_A].x, (double)live->ctl[TOUCH_CTL_A].y,
          (double)live->ctl[TOUCH_CTL_A].size);
    CHECK(nearf(live->ctl[TOUCH_CTL_ANVIL].x, 0.3f, 1e-6f) && !live->ctl[TOUCH_CTL_CAPTURE].hidden,
          "commit makes the anvil x and capture visibility live");
    {
        TouchLayout from_file;
        CHECK(touch_layout_load(&from_file, asp_16_9()), "commit saved touch.txt");
        check_layout_close(&from_file, live, 2e-6f, "saved file = committed live layout");
        char *txt = read_text(TMP_PATH);
        CHECK(txt && strstr(txt, "a 0.5 0.5 0.2 0\n") != NULL, "saved A line: %s", txt ? txt : "(no file)");
        CHECK(txt && strstr(txt, "capture 0.039375 0.285 0.07 0\n") != NULL, "saved capture line");
    }
    CHECK(touch_control_rect(TOUCH_CTL_CAPTURE, 1000.0f, 500.0f, &cx, &cy, &r), "capture now visible in live");
    CHECK(touch_control_at(0.5f, 0.5f, asp_16_9()) == TOUCH_CTL_A, "committed A is now hit at 0.5,0.5");

    // cancel drops the copy, keeps the live layout and the file, resets fingers
    touch_edit_begin(0.0f);
    e = touch_edit_layout();
    CHECK(e != NULL, "second begin");
    if (e) {
        e->ctl[TOUCH_CTL_A].x = 0.9f;
        e->ctl[TOUCH_CTL_B].hidden = true;
    }
    finger_down_ctl(8, TOUCH_CTL_B);
    CHECK(touch_control_pressed(TOUCH_CTL_B), "finger on B before cancel");
    touch_edit_cancel();
    CHECK(!touch_edit_active() && touch_edit_layout() == NULL, "cancel closes the editor");
    CHECK(!touch_control_pressed(TOUCH_CTL_B), "cancel resets fingers");
    CHECK(nearf(touch_layout_current()->ctl[TOUCH_CTL_A].x, 0.5f, 1e-6f), "cancel keeps live A");
    CHECK(!touch_layout_current()->ctl[TOUCH_CTL_B].hidden, "cancel keeps live B visible");
    {
        TouchLayout from_file;
        CHECK(touch_layout_load(&from_file, asp_16_9()) && nearf(from_file.ctl[TOUCH_CTL_A].x, 0.5f, 2e-6f) &&
                  !from_file.ctl[TOUCH_CTL_B].hidden,
              "cancel leaves the saved file alone");
    }

    // edit_reset: the copy goes back to the defaults, live and file stay as they were until commit
    touch_edit_begin(0.0f);
    e = touch_edit_layout();
    CHECK(e != NULL, "third begin");
    if (e) e->ctl[TOUCH_CTL_A].x = 0.9f;
    touch_edit_reset(0.0f);  // touch_aspect = 16/9
    e = touch_edit_layout();
    CHECK(e != NULL, "still editing after reset");
    if (e) {
        TouchLayout d16;
        touch_layout_defaults(&d16, asp_16_9());
        check_layout_close(e, &d16, 1e-6f, "edit_reset -> defaults(16/9)");
        CHECK(touch_control_rect(TOUCH_CTL_CAPTURE, 1000.0f, 500.0f, &cx, &cy, &r), "live capture still visible from commit");
    }
    CHECK(nearf(touch_layout_current()->ctl[TOUCH_CTL_A].x, 0.5f, 1e-6f), "edit_reset leaves live alone");
    {
        TouchLayout from_file;
        CHECK(touch_layout_load(&from_file, asp_16_9()) && nearf(from_file.ctl[TOUCH_CTL_A].x, 0.5f, 2e-6f),
              "edit_reset leaves the file alone");
    }
    // with another aspect: edit_reset uses the given aspect (or touch_aspect when <= 0)
    touch_set_aspect(asp_20_9());
    touch_edit_reset(0.0f);
    e = touch_edit_layout();
    if (e) {
        TouchLayout d20;
        touch_layout_defaults(&d20, asp_20_9());
        check_layout_close(e, &d20, 1e-6f, "edit_reset(0) -> defaults(touch_aspect=20/9)");
    }
    touch_edit_reset(asp_4_3());
    e = touch_edit_layout();
    if (e) {
        TouchLayout d43;
        touch_layout_defaults(&d43, asp_4_3());
        check_layout_close(e, &d43, 1e-6f, "edit_reset(4/3) -> defaults(4/3)");
    }
    touch_set_aspect(asp_16_9());
    touch_edit_cancel();

    // begin while active re-copies the live layout (discards the edits)
    touch_edit_begin(0.0f);
    e = touch_edit_layout();
    if (e) e->ctl[TOUCH_CTL_A].x = 0.33f;
    touch_edit_begin(0.0f);
    e = touch_edit_layout();
    CHECK(e && nearf(e->ctl[TOUCH_CTL_A].x, 0.5f, 1e-6f), "begin while active re-copies live A");

    // Commit keeps the centre outside the screen, even after reload; sizes are still clamped.
    if (e) {
        e->ctl[TOUCH_CTL_A].x = -0.01f;
        e->ctl[TOUCH_CTL_A].y = 1.02f;
        e->ctl[TOUCH_CTL_A].size = 5.0f;
        e->ctl[TOUCH_CTL_B].size = 0.0f;
    }
    touch_edit_commit();
    live = touch_layout_current();
    CHECK(nearf(live->ctl[TOUCH_CTL_A].x, -0.01f, 1e-6f) && nearf(live->ctl[TOUCH_CTL_A].y, 1.02f, 1e-6f) &&
              nearf(live->ctl[TOUCH_CTL_A].size, 0.8f, 1e-6f),
          "commit clamps size only: x=%g y=%g size=%g", (double)live->ctl[TOUCH_CTL_A].x, (double)live->ctl[TOUCH_CTL_A].y,
          (double)live->ctl[TOUCH_CTL_A].size);
    CHECK(nearf(live->ctl[TOUCH_CTL_B].size, 0.03f, 1e-6f), "commit clamps B size 0 -> 0.03: %g",
          (double)live->ctl[TOUCH_CTL_B].size);
    {
        TouchLayout from_file;
        CHECK(touch_layout_load(&from_file, asp_16_9()), "load after clamped commit");
        check_layout_close(&from_file, live, 2e-6f, "clamped commit persisted");
    }

    // commit when the file can't be saved: the live layout still changes, the editor closes
    fresh();
    touch_edit_begin(0.0f);
    e = touch_edit_layout();
    if (e) e->ctl[TOUCH_CTL_A].x = 0.4f;
    set_env("MHGU_TOUCH_PATH", TMP_DIR "/no_such_dir/touch.txt");
    touch_edit_commit();
    CHECK(!touch_edit_active(), "commit closes even when saving fails");
    CHECK(nearf(touch_layout_current()->ctl[TOUCH_CTL_A].x, 0.4f, 1e-6f), "commit makes the edit live even if save fails");
    set_env("MHGU_TOUCH_PATH", TMP_PATH);
    fresh();
}

int main(void) {
    TEST_MKDIR(TMP_DIR);
    TEST_MKDIR(TMP_CFG_DIR);
    (void)remove(TMP_PATH);
    (void)remove(TMP_CFG_TOUCH);
    (void)remove(TMP_CFG_INI);
    set_env("MHGU_TOUCH_PATH", TMP_PATH);
    set_env("MHGU_CONFIG", NULL);

    int f0 = failures;
    test_edit_begin_lazy_load();
    printf("%s test_edit_begin_lazy_load\n", failures == f0 ? "PASS" : "FAIL");

#define RUN(fn)                                                                                                        \
    do {                                                                                                               \
        int before = failures;                                                                                         \
        fn();                                                                                                          \
        printf("%s %s\n", failures == before ? "PASS" : "FAIL", #fn);                                                  \
    } while (0)
    RUN(test_registry_and_names);
    RUN(test_defaults);
    RUN(test_aspect);
    RUN(test_save_load);
    RUN(test_parse);
    RUN(test_reset_reload);
    RUN(test_rects_and_at);
    RUN(test_buttons_and_taps);
    RUN(test_dpad);
    RUN(test_menu_stick);
    RUN(test_floating_left);
    RUN(test_sticks);
    RUN(test_camera_drag);
    RUN(test_menu_drag);
    RUN(test_autorun);
    RUN(test_controls_effective);
    RUN(test_inactive_reset_wants);
    RUN(test_toggle_mode);
    RUN(test_toggles_and_combos);
    RUN(test_editor);
#undef RUN

    (void)remove(TMP_PATH);
    (void)remove(TMP_TMP_PATH);
    (void)remove(TMP_CFG_TOUCH);
    (void)remove(TMP_CFG_INI);
    TEST_RMDIR(TMP_CFG_DIR);
    TEST_RMDIR(TMP_DIR);

    if (failures) {
        printf("FAILED: %d of %d checks failed\n", failures, checks);
        return 1;
    }
    printf("PASS: %d checks\n", checks);
    return 0;
}
