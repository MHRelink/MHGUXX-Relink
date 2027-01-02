// On-screen touch controls for Android (and other touch screens): layout, finger tracking and the controller state
// they make. Pure logic: no SDL, ImGui or Vulkan here (runtime/touch.c). host_input.c feeds finger events and asks
// touch_input for the buttons/axes each frame; overlay.cpp / runtime/touch_hud.cpp draw the controls from the layout
// and the state; runtime/touch_hud.cpp edits the layout.
//
// Coordinates: window fractions (x 0..1 left to right, y 0..1 top to bottom, as SDL's finger events report); every
// control is a circle of diameter size * the window's height, centred at (x, y) * the window's size. touch.txt beside
// mhguxx-relink.ini keeps a changed layout, one "name x y size hidden" a line.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "hud_touch.h"  // HUD_TOUCH_* zones (the HUD parts this layout places, runtime/hud_touch.h)

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    TOUCH_CTL_STICK_L = 0,  // movement stick: base + knob, the left stick's axes
    TOUCH_CTL_STICK_R,      // camera stick: base + knob, the right stick's axes (dragging anywhere else turns it too)
    TOUCH_CTL_A, TOUCH_CTL_B, TOUCH_CTL_X, TOUCH_CTL_Y,
    TOUCH_CTL_XA,           // X+A button: while sheathed sends R+X+A (every weapon/style's special draw attack; x-draw
                            // icon); while drawn sends X+A (Hammer/Insect Glaive, who have no drawn X+A: X only)
    TOUCH_CTL_L, TOUCH_CTL_R, TOUCH_CTL_ZL, TOUCH_CTL_ZR,
    TOUCH_CTL_PLUS, TOUCH_CTL_MINUS,
    TOUCH_CTL_DPAD,         // one D-pad (the cross icon): up / down / left / right around its centre
    TOUCH_CTL_L3, TOUCH_CTL_R3,
    TOUCH_CTL_AUTORUN,      // slide the left stick onto it and lift there: latch forward-only auto-run; shown while the
                            // stick is dragged / on
    TOUCH_CTL_HOME,         // tap: open the host settings menu
    TOUCH_CTL_CAPTURE,      // tap: save a screenshot
    TOUCH_CTL_ANVIL,        // tap: open Forge's menu (the mods' settings; the Forge menu key as a touch button)
    // Appended (the values above keep their order for touch.txt and the tests):
    TOUCH_CTL_COMBO1,       // combined buttons A..F (six slots): press several game buttons together; shown when set
    TOUCH_CTL_COMBO2,
    TOUCH_CTL_COMBO3,
    TOUCH_CTL_COMBO4,
    TOUCH_CTL_COMBO5,
    TOUCH_CTL_COMBO6,
    TOUCH_CTL_RSTICK_TOGGLE,  // tap: show / hide the on-screen right stick (hidden at start, like the old layout)
    TOUCH_CTL_DPAD_TOGGLE,    // tap: show / hide the D-pad (hidden at start)
    TOUCH_CTL_LOCK,           // tap: toggle the monster lock-on (shown in quests while [Controls] LockOn is on)
    TOUCH_CTL_CHAT,           // tap: open typed in-game chat (same as "/" on PC; brings up the mobile IME)
    TOUCH_CTL_COUNT
} TouchControl;

#define TOUCH_COMBO_COUNT 6
#define TOUCH_COMBO_LABEL_MAX 64

// touch_input's return value: taps that are not gamepad buttons (bit set once).
#define TOUCH_WANT_MENU       1u
#define TOUCH_WANT_SCREENSHOT 2u
#define TOUCH_WANT_FORGE      4u
#define TOUCH_WANT_LOCK       8u
#define TOUCH_WANT_CHAT       16u

typedef struct {
    float x, y;   // centre in window fractions; may extend past the edges
    float size;   // diameter, fraction of the window's height
    bool hidden;  // not drawn and takes no touches (the editor shows it so it can be brought back)
    bool toggle;  // game-button controls: a tap latches the button, the next tap releases it (hold mode when false)
} TouchLayoutEntry;

// Host counters are screen windows, not game HUD zones or gamepad buttons.
enum { TOUCH_DISPLAY_FPS, TOUCH_DISPLAY_BATTERY, TOUCH_DISPLAY_TEMP, TOUCH_DISPLAY_POWER, TOUCH_DISPLAY_COUNT };
typedef struct {
    float x, y;  // top left in window fractions
    bool placed;
} TouchDisplayPos;

typedef struct {
    TouchLayoutEntry ctl[TOUCH_CTL_COUNT];
    // The hunt HUD parts' manual placements, in the game's 1280x720 canvas units: added to the native/MoveHUD place
    // (runtime/hud_touch.h, nvn/vulkan/exec.c); saved in touch.txt as "hud_<zone> <dx> <dy> 1". Indexed by
    // HUD_TOUCH_* (item bar, Hunter Arts, target camera, map, status/clock+HP, party roster).
    float hud_dx[HUD_TOUCH_COUNT], hud_dy[HUD_TOUCH_COUNT];
    TouchDisplayPos display[TOUCH_DISPLAY_COUNT];
} TouchLayout;

// The aspect ratio (width / height) the current window's layout is for: touch_control_rect and the editor's preview
// need it; touch_hud.cpp sets it every frame.
void touch_set_aspect(float aspect);
float touch_aspect(void);

// The default layout for a window of this aspect ratio: anchored to its corners. A size of 0 in touch.txt stands for
// that control's default size.
void touch_layout_defaults(TouchLayout *out, float aspect);
// Load touch.txt (false: missing or unreadable, out filled with the defaults). A control missing from the file keeps
// its default. Sizes are clamped; an entry that doesn't parse is skipped.
bool touch_layout_load(TouchLayout *out, float aspect);
bool touch_layout_save(const TouchLayout *layout);
void touch_layout_reset(float aspect);          // remove touch.txt and make the defaults live again
void touch_layout_reload(float aspect);         // read touch.txt (or defaults) into the live layout
const TouchLayout *touch_layout_current(void);  // the live layout (loaded on first call; any thread)
const char *touch_control_name(int ctl);        // "stick_l", "a", ... (touch.txt, the editor)
int touch_control_find(const char *name);       // -1: none
int touch_control_count(void);                  // TOUCH_CTL_COUNT

// The layout editor (runtime/touch_hud.cpp, opened from the settings menu's Touch tab): a copy of the live layout
// the editor changes. Done saves touch.txt and makes it live; Cancel drops the copy.
void touch_edit_begin(float aspect);            // aspect <= 0: touch_aspect()
bool touch_edit_active(void);
TouchLayout *touch_edit_layout(void);           // the copy being edited (NULL before touch_edit_begin)
void touch_edit_commit(void);
void touch_edit_cancel(void);
void touch_edit_reset(float aspect);            // the edit copy back to the defaults (not saved until commit)

// Finger input (host_input.c, the host main thread). x, y: window fractions; aspect: window width / height.
// Controls take priority, then the optional floating left stick, then a camera drag / tap.
void touch_set_floating_left(bool enabled);
void touch_fingers_reset(void);                 // every finger lifted (menu opened, controls off, focus lost)
bool touch_finger_down(int finger, float x, float y, float aspect);  // true: consumed, never synthesize a tap
void touch_camera_down(int finger, float x, float y, float aspect);  // HUD gesture converted to a camera drag
void touch_finger_motion(int finger, float x, float y, float aspect);
void touch_finger_up(int finger);
void touch_finger_cancel(int finger);           // release without a tap or auto-run latch
// Game menu state (host_input.c, each frame before touch_input): while a game menu is open, dragging the screen
// outside the controls and game-menu rows steps the menu cursor with D-pad pulses instead of turning the camera
// (follows MHGU-Xth's touch swipe: 0.075 screen-height per step, 70 ms press, 130 ms gap).
void touch_set_menu(bool open, uint64_t now_ns);
// Per frame (host_input_update): add the controls' gamepad state into *buttons / axes (runtime/hle/input.h BTN_* bits,
// axes -32767..32767, y up), and return the TOUCH_WANT_* taps since the last call.
//   cam_dx / cam_dy: finger movement since the last call in window-height units (x right, y down), for the hunt
//           camera's own angles (host_input feeds it to runtime/hle/mousecam.c). Touch never turns the camera through
//           the right stick's axes; the caller's rx / ry are left as they were.
//   weapon: the local hunter's class 0..14 (actions.h order; 14 the Prowler) or -1 unknown
//   drawn:  complete weapon-out state (input_view_weapon_drawn): out or being drawn, or still in the sheathe animation;
//           R shows the weapon icon and auto-run stays off until the weapon is completely sheathed
//   active: the controls own the fingers now (no host/Forge menu open, not typing); false adds nothing
//   menu_stick: the on-screen left stick navigates as the D-pad instead of walking or running
// While a hunter's weapon is completely sheathed, dragging the left thumb past the stick's rim holds R (rim run, with
// hysteresis); the lock appears while the stick is dragged, shows pressed while the thumb is on it, and latches
// forward-only auto-run when the thumb is lifted there. A latched lock is turned off by a new touch of the stick, a
// tap on the lock, a drawn weapon, the Prowler or an inactive frame.
void touch_set_pad_active(int on);  // OHOS: hardware pad in use - only Home stays tappable
int touch_pad_active(void);
// Whether the on-screen controls are usable now: enabled, and not auto-hidden while a controller is connected
// ([Touch] HideWithController, on by default on Android; host_input.c owns the connected-controller count).
int touch_controls_effective(int enabled, int hide_with_controller, int controller_connected);
int touch_controls_active(void);
int host_input_pad_connected(void);
unsigned touch_input(uint64_t *buttons, int *lx, int *ly, int *rx, int *ry, float *cam_dx, float *cam_dy, int weapon,
                     bool drawn, bool active, bool menu_stick);

// Drawing (runtime/touch_hud.cpp, overlay frame on the game thread). A control's circle on a display of this size in
// display pixels: centre and radius; false when hidden or the layout isn't loaded, and for autorun while it isn't
// shown (the slide-lock target appears while the left stick is dragged, or as the on state while auto-run is latched).
// The editor uses the same with its own edit layout:
bool touch_control_rect(int ctl, float display_w, float display_h, float *cx, float *cy, float *r);
bool touch_edit_rect(int ctl, float display_w, float display_h, float *cx, float *cy, float *r);
// What the HUD draws pressed: a button held, a stick's knob offset (-1..1), the camera drag, auto-run on or armed.
bool touch_control_pressed(int ctl);
// Whether the right stick / D-pad are shown now (both hidden at start; their toggle buttons flip them), or whether a
// control is a toggle that is currently on. `touch_set_show` is for the toggle buttons' state and tests.
bool touch_control_toggled(int ctl);
void touch_set_show(int ctl, bool shown);  // STICK_R / DPAD only; other controls ignored
// Toggle/hold mode (the layout's per-control `toggle` field, edited in the layout editor): only the game-button
// controls (A..Minus, L3, R3, the six combined buttons) can use it. In toggle mode a tap latches the button held
// and the next tap releases it; a finger merely down on it does not hold it.
bool touch_control_can_toggle(int ctl);
bool touch_control_toggle_mode(int ctl);
// The monster lock-on button shows only in a quest while [Controls] LockOn is on; host_input sets this each frame
// (the layout editor always draws it). A tap queues TOUCH_WANT_LOCK.
void touch_set_lock_available(bool available);
// Combined buttons: the six masks (OR of 1ull << BTN_*) and their display labels ("" for none), set each frame by
// host_input from [Touch] Combo1..6 / Combo1Name..6Name. A zero mask hides that button. Label query returns the
// configured label, else "Combo N" (the editor shows all six so they can be placed before being set).
void touch_set_combos(const uint32_t masks[TOUCH_COMBO_COUNT], const char *const labels[TOUCH_COMBO_COUNT]);
bool touch_combo_defined(int index);
const char *touch_combo_label_at(int index, char *buf, size_t size);
void touch_stick_offset(int ctl, float *dx, float *dy);  // STICK_L / STICK_R: knob offset, each -1..1
bool touch_camera_dragging(void);                        // a finger is turning the camera
bool touch_autorun_on(void);
// Control at this point, before menus/HUD and the floating-stick fallback, or -1.
int touch_control_at(float x, float y, float aspect);
int touch_control_at_dist2(float x, float y, float aspect, float *out_d2);

#ifdef __cplusplus
}
#endif
