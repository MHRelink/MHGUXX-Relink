// Runtime Mod on-screen virtual buttons (touch screens + desktop mouse). Pure logic: registry, hit testing, capture,
// pointer trajectory, pressed/released/canceled edges, gamepad bits. Host draws (touch_hud.cpp) and routes
// (host_input.c). General by design: a button is a captured hit area; a mod can use it as a toggle, a slider, a radial
// wheel handle, etc. `visible` controls host drawing, `hit` controls hit testing/capture (independent: an invisible
// hit area can drive a mod-drawn wheel). While captured, the pointer may move anywhere; the mod polls the trajectory
// (x,y,start,dx,dy,inside,pointers,edges) in host.frame. Coordinates are window fractions; dx=(x-start_x)*aspect,
// dy=y-start_y (height units). State edges (pressed/released/canceled) are cleared when read.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define TOUCH_BUTTON_MAX 64u
#define TOUCH_BUTTON_LABEL_MAX 64u
#define TOUCH_BUTTON_TEXT_MAX 64u

typedef struct {
    float x, y;          // centre, window fractions
    float size;          // diameter / window height
    float opacity;       // 0..1 (multiplied by the host touch opacity when drawing)
    int visible;         // host draws the default round button
    int hit;             // can be hit/captured (default 1); set 0 for a display-only button
    char label[TOUCH_BUTTON_LABEL_MAX];
    char buttons[TOUCH_BUTTON_TEXT_MAX];  // canonical "A+X", "" = none
    uint64_t mask;       // parsed gamepad bits (BTN_*)
} RmTouchButtonSpec;

typedef struct {
    int handle, owner;
    float x, y, size, opacity;
    int visible, hit;
    int down, pressed, released, canceled, inside, pointers;
    float cur_x, cur_y, start_x, start_y, dx, dy;  // primary/last pointer; window fractions; dx/dy in height units
    char label[TOUCH_BUTTON_LABEL_MAX];
    char buttons[TOUCH_BUTTON_TEXT_MAX];
    uint64_t mask;
} RmTouchButtonView;

bool touch_buttons_parse(const char *text, uint64_t *mask, char *canon, size_t canon_size);
int touch_buttons_add(const void *owner, const RmTouchButtonSpec *spec);  // handle >= 1, or 0 on error
int touch_buttons_set(const void *owner, int handle, const RmTouchButtonSpec *spec);  // full replace; 0/-1
int touch_buttons_remove(const void *owner, int handle);
int touch_buttons_state(const void *owner, int handle, RmTouchButtonView *out);  // reads + clears edges; 0/-1
int touch_buttons_get(const void *owner, int handle, RmTouchButtonView *out);    // snapshot, keeps edges
void touch_buttons_drop_owner(const void *owner);
void touch_buttons_reset_all(void);

int touch_buttons_hit(float x, float y, float aspect);  // handle or 0; nearest centre wins (newest handle on tie)
int touch_buttons_hit_dist2(float x, float y, float aspect, float *out_d2);  // same, also writes squared height-unit distance
bool touch_buttons_finger_down(int finger, float x, float y, float aspect);
bool touch_buttons_finger_motion(int finger, float x, float y, float aspect);
bool touch_buttons_finger_up(int finger, float x, float y, float aspect, bool cancel);
bool touch_buttons_pointer_down(float x, float y, float aspect);
bool touch_buttons_pointer_motion(float x, float y, float aspect);
bool touch_buttons_pointer_up(void);
bool touch_buttons_pointer_active(void);
void touch_buttons_reset_input(void);  // release all, canceled edges on held buttons
uint64_t touch_buttons_bits(void);
int touch_buttons_count(void);
int touch_buttons_list(RmTouchButtonView *out, int max);
void touch_buttons_draw(void);  // implemented in touch_hud.cpp; called by overlay.cpp

#ifdef __cplusplus
}
#endif
