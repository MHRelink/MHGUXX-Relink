// Runtime Mod virtual buttons (touch_buttons.c) + raw touch stream (touch_track.c): registry, trajectory, edges, hit/
// visible separation, multi-pointer, mouse capture, raw pointer stream, cleanup.
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "touch_buttons.h"
#include "touch_track.h"
#include "hle/input.h"

static int fails;
#define CHECK(x) do { if (!(x)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #x); fails++; } } while (0)
#define NEAR(a, b) (fabsf((float)(a) - (float)(b)) < 0.002f)

int main(void) {
    uint64_t m = 0; char canon[64];
    CHECK(touch_buttons_parse("A", &m, canon, sizeof canon) && m == (1ull << BTN_A) && !strcmp(canon, "A"));
    CHECK(touch_buttons_parse("x+a", &m, canon, sizeof canon) && m == ((1ull << BTN_X) | (1ull << BTN_A)) && !strcmp(canon, "X+A"));
    CHECK(touch_buttons_parse("zl, r", &m, canon, sizeof canon) && m == ((1ull << BTN_ZL) | (1ull << BTN_R)) && !strcmp(canon, "ZL+R"));
    CHECK(touch_buttons_parse("", &m, canon, sizeof canon) && m == 0 && !canon[0]);
    CHECK(!touch_buttons_parse("NOPE", &m, NULL, 0));
    CHECK(!touch_buttons_parse("A+NOPE", &m, NULL, 0));

    RmTouchButtonSpec s;
    memset(&s, 0, sizeof s);
    s.x = 0.25f, s.y = 0.5f, s.size = 0.12f, s.opacity = 0.8f, s.visible = 1, s.hit = 1;
    snprintf(s.label, sizeof s.label, "Test");
    snprintf(s.buttons, sizeof s.buttons, "A");
    s.label[0] = 0;
    CHECK(touch_buttons_add((void *)1, &s) == 0);  // empty label
    snprintf(s.label, sizeof s.label, "Bad");
    snprintf(s.buttons, sizeof s.buttons, "NOPE");
    CHECK(touch_buttons_add((void *)1, &s) == 0);
    snprintf(s.buttons, sizeof s.buttons, "A");
    s.x = 1.5f;
    CHECK(touch_buttons_add((void *)1, &s) == 0);
    s.x = 0.25f; s.size = 0.01f;
    CHECK(touch_buttons_add((void *)1, &s) == 0);
    s.size = 0.12f;

    touch_buttons_reset_all();
    int h1 = touch_buttons_add((void *)1, &s);
    CHECK(h1 > 0);
    RmTouchButtonSpec top = s;
    snprintf(top.label, sizeof top.label, "Top");
    snprintf(top.buttons, sizeof top.buttons, "X+A");
    top.size = 0.20f;
    int h2 = touch_buttons_add((void *)2, &top);
    CHECK(h2 > h1);
    RmTouchButtonSpec wh = s;  // invisible hit area for a mod-drawn wheel: visible=0, hit=1
    wh.x = 0.5f, wh.y = 0.5f, wh.size = 0.2f, wh.visible = 0, wh.hit = 1;
    snprintf(wh.label, sizeof wh.label, "Wheel");
    wh.buttons[0] = 0;
    int hw = touch_buttons_add((void *)1, &wh);
    CHECK(hw > h2);
    RmTouchButtonSpec disp = s;  // display-only: visible=1, hit=0
    disp.x = 0.9f, disp.y = 0.9f, disp.size = 0.1f, disp.visible = 1, disp.hit = 0;
    snprintf(disp.label, sizeof disp.label, "Display");
    int hd = touch_buttons_add((void *)1, &disp);
    CHECK(hd > hw);
    CHECK(touch_buttons_count() == 4);
    CHECK(touch_buttons_hit(0.25f, 0.5f, 16.f / 9.f) == h2);  // exact-centre tie: newest hit-enabled wins
    CHECK(touch_buttons_hit(0.5f, 0.5f, 16.f / 9.f) == hw);   // invisible hit area is hittable
    CHECK(touch_buttons_hit(0.9f, 0.9f, 16.f / 9.f) == 0);    // hit=0: display only
    {
        // Nearest-centre arbitration when two buttons partially overlap (aspect 1.0: r = 0.06 each, centres 0.06 apart).
        RmTouchButtonSpec na = s, nb = s;
        na.x = 0.70f, na.y = 0.20f, na.size = 0.12f;
        nb.x = 0.76f, nb.y = 0.20f, nb.size = 0.12f;
        int ha = touch_buttons_add((void *)3, &na);
        int hb = touch_buttons_add((void *)3, &nb);
        CHECK(ha > 0 && hb > ha);
        float d2 = -1.0f;
        CHECK(touch_buttons_hit_dist2(0.71f, 0.20f, 1.0f, &d2) == ha && NEAR(d2, 0.0001f));  // closer to older ha
        CHECK(touch_buttons_hit_dist2(0.75f, 0.20f, 1.0f, &d2) == hb && NEAR(d2, 0.0001f));  // closer to newer hb
        CHECK(touch_buttons_hit_dist2(0.73f, 0.20f, 1.0f, &d2) == hb);                       // midpoint tie -> newest hb
        touch_buttons_drop_owner((void *)3);
    }

    // Wheel-like trajectory: press on invisible hit area, move, release; edges + coordinates + inside.
    CHECK(touch_buttons_finger_down(7, 0.5f, 0.5f, 16.f / 9.f));
    RmTouchButtonView v;
    CHECK(touch_buttons_state((void *)1, hw, &v) == 0);
    CHECK(v.down && v.pressed && !v.released && !v.canceled && v.pointers == 1 && v.inside);
    CHECK(!v.visible && v.hit);
    CHECK(NEAR(v.cur_x, 0.5f) && NEAR(v.cur_y, 0.5f) && NEAR(v.start_x, 0.5f) && NEAR(v.start_y, 0.5f));
    CHECK(NEAR(v.dx, 0) && NEAR(v.dy, 0));
    CHECK(touch_buttons_state((void *)1, hw, &v) == 0 && v.down && !v.pressed);  // edge cleared by read
    CHECK(touch_buttons_finger_motion(7, 0.6f, 0.4f, 16.f / 9.f));
    CHECK(touch_buttons_state((void *)1, hw, &v) == 0);
    CHECK(v.down && v.pointers == 1 && NEAR(v.cur_x, 0.6f) && NEAR(v.cur_y, 0.4f));
    CHECK(NEAR(v.start_x, 0.5f) && NEAR(v.start_y, 0.5f) && NEAR(v.dx, 0.1f * 16.f / 9.f) && NEAR(v.dy, -0.1f));
    CHECK(!v.inside);  // moved out of the button circle
    CHECK(touch_buttons_bits() == 0);  // wheel button has no gamepad bits
    CHECK(touch_buttons_finger_up(7, 0.6f, 0.4f, 16.f / 9.f, false));
    CHECK(touch_buttons_state((void *)1, hw, &v) == 0);
    CHECK(!v.down && v.released && !v.canceled && v.pointers == 0 && NEAR(v.cur_x, 0.6f) && NEAR(v.cur_y, 0.4f));
    CHECK(touch_buttons_state((void *)1, hw, &v) == 0 && !v.released);

    // Cancel path + multi-pointer on one button + gamepad bits + inside.
    CHECK(touch_buttons_finger_down(1, 0.25f, 0.5f, 16.f / 9.f));
    CHECK(touch_buttons_finger_down(2, 0.25f, 0.5f, 16.f / 9.f));  // second finger on h2 (top at .25,.5)
    CHECK(touch_buttons_state((void *)2, h2, &v) == 0 && v.down && v.pressed && v.pointers == 2);
    CHECK(NEAR(v.dx, 0) && NEAR(v.dy, 0));
    CHECK(touch_buttons_bits() == ((1ull << BTN_X) | (1ull << BTN_A)));
    CHECK(touch_buttons_finger_up(1, 0.35f, 0.55f, 16.f / 9.f, false));
    CHECK(touch_buttons_state((void *)2, h2, &v) == 0 && v.down && !v.released && v.pointers == 1);
    CHECK(NEAR(v.cur_x, 0.25f) && NEAR(v.cur_y, 0.50f));  // remaining finger becomes primary (its own press point)
    touch_buttons_reset_input();  // menu/focus loss: canceled edge, down released
    CHECK(touch_buttons_state((void *)2, h2, &v) == 0 && !v.down && !v.released && v.canceled && v.pointers == 0);
    CHECK(touch_buttons_bits() == 0);
    CHECK(touch_buttons_state((void *)2, h2, &v) == 0 && !v.canceled);

    // Mouse capture trajectory + owner isolation + set + remove/drop.
    CHECK(touch_buttons_pointer_down(0.5f, 0.5f, 16.f / 9.f));
    CHECK(touch_buttons_pointer_active());
    CHECK(touch_buttons_pointer_motion(0.55f, 0.45f, 16.f / 9.f));
    CHECK(touch_buttons_state((void *)1, hw, &v) == 0 && v.down && NEAR(v.cur_x, 0.55f) && NEAR(v.cur_y, 0.45f) && v.pointers == 1);
    CHECK(touch_buttons_pointer_up() && !touch_buttons_pointer_active());
    CHECK(touch_buttons_state((void *)1, hw, &v) == 0 && v.released);
    CHECK(touch_buttons_state((void *)1, h2, &v) == -1);  // owner isolation
    CHECK(touch_buttons_remove((void *)1, h2) == -1);
    RmTouchButtonSpec upd = disp; upd.hit = 1;  // make display button hittable via set
    CHECK(touch_buttons_set((void *)1, hd, &upd) == 0 && touch_buttons_hit(0.9f, 0.9f, 16.f / 9.f) == hd);
    CHECK(touch_buttons_remove((void *)1, hd) == 0 && touch_buttons_state((void *)1, hd, &v) == -1);
    touch_buttons_drop_owner((void *)2);
    CHECK(touch_buttons_count() == 2);  // h1 + hw
    touch_buttons_drop_owner((void *)1);
    CHECK(touch_buttons_count() == 0);
    touch_buttons_reset_all();

    // Raw touch/pointer stream: touch points + drained events, dx/dy in height units.
    touch_track_reset();
    touch_track_event(TOUCH_SRC_MOUSE, 0, TOUCH_PHASE_DOWN, 0.2f, 0.3f, 16.f / 9.f);
    RmTouchPoint pts[TOUCH_TRACK_MAX]; RmTouchEvent evs[TOUCH_TRACK_EVENT_MAX];
    CHECK(touch_track_points(pts, (int)TOUCH_TRACK_MAX) == 1 && pts[0].source == TOUCH_SRC_MOUSE && NEAR(pts[0].x, 0.2f) && NEAR(pts[0].start_x, 0.2f));
    touch_track_event(TOUCH_SRC_MOUSE, 0, TOUCH_PHASE_MOVE, 0.4f, 0.5f, 16.f / 9.f);
    CHECK(touch_track_points(pts, (int)TOUCH_TRACK_MAX) == 1 && NEAR(pts[0].dx, 0.2f * 16.f / 9.f) && NEAR(pts[0].dy, 0.2f));
    CHECK(touch_track_events(evs, 1) == 1 && evs[0].phase == TOUCH_PHASE_DOWN && NEAR(evs[0].x, 0.2f));
    CHECK(touch_track_events(evs, 4) == 1 && evs[0].phase == TOUCH_PHASE_MOVE && NEAR(evs[0].dx, 0.2f * 16.f / 9.f));
    CHECK(touch_track_events(evs, 4) == 0);
    touch_track_event(TOUCH_SRC_MOUSE, 0, TOUCH_PHASE_UP, 0.4f, 0.5f, 16.f / 9.f);
    CHECK(touch_track_points(pts, (int)TOUCH_TRACK_MAX) == 0);
    CHECK(touch_track_events(evs, 4) == 1 && evs[0].phase == TOUCH_PHASE_UP && NEAR(evs[0].start_x, 0.2f) && NEAR(evs[0].dy, 0.2f));
    touch_track_event(TOUCH_SRC_TOUCH, 5, TOUCH_PHASE_DOWN, 0.1f, 0.1f, 1.f);
    touch_track_event(TOUCH_SRC_TOUCH, 5, TOUCH_PHASE_CANCEL, 0.1f, 0.1f, 1.f);
    CHECK(touch_track_points(pts, (int)TOUCH_TRACK_MAX) == 0);
    CHECK(touch_track_events(evs, 8) == 2 && evs[0].phase == TOUCH_PHASE_DOWN && evs[1].phase == TOUCH_PHASE_CANCEL);
    touch_track_event(TOUCH_SRC_TOUCH, 1, TOUCH_PHASE_DOWN, 0.2f, 0.3f, 1.f);
    for (int i = 0; i < 70; i++) touch_track_event(TOUCH_SRC_TOUCH, 1, TOUCH_PHASE_MOVE, 0.2f + i * 0.001f, 0.3f, 1.f);
    CHECK(touch_track_events(evs, (int)TOUCH_TRACK_EVENT_MAX) == 64);  // ring cap
    touch_track_reset();
    CHECK(touch_track_points(pts, (int)TOUCH_TRACK_MAX) == 0 && touch_track_events(evs, 8) == 0);

    if (fails) { printf("test-touch-buttons: %d failures\n", fails); return 1; }
    puts("test-touch-buttons: registry, trajectory, edges, hit/visible, multi-pointer, mouse, raw stream OK");
    return 0;
}
