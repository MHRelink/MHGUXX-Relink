// Runtime Mod virtual buttons; see touch_buttons.h.
#include "touch_buttons.h"

#include <ctype.h>
#include <math.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "hle/input.h"

enum { MAX_PTR = 16 };

typedef struct {
    int used, kind, id;  // kind 0 = touch finger, 1 = desktop mouse
    float x, y, start_x, start_y;
} Ptr;

typedef struct {
    int used, handle, owner, visible, hit, nptr;
    unsigned press_edge, release_edge, cancel_edge;
    float base_x, base_y, size, opacity;
    float cur_x, cur_y, start_x, start_y, aspect;
    Ptr ptr[MAX_PTR];
    char label[TOUCH_BUTTON_LABEL_MAX];
    char buttons[TOUCH_BUTTON_TEXT_MAX];
    uint64_t mask;
} Button;

static pthread_mutex_t g_mu = PTHREAD_MUTEX_INITIALIZER;
static Button g_btn[TOUCH_BUTTON_MAX];
static int g_next_handle = 1;

static const struct { const char *name; int bit; } g_names[] = {
    {"A", BTN_A}, {"B", BTN_B}, {"X", BTN_X}, {"Y", BTN_Y},
    {"L", BTN_L}, {"R", BTN_R}, {"ZL", BTN_ZL}, {"ZR", BTN_ZR},
    {"PLUS", BTN_PLUS}, {"MINUS", BTN_MINUS},
    {"UP", BTN_UP}, {"DOWN", BTN_DOWN}, {"LEFT", BTN_LEFT}, {"RIGHT", BTN_RIGHT},
    {"L3", BTN_LSTICK}, {"R3", BTN_RSTICK},
};

bool touch_buttons_parse(const char *text, uint64_t *mask, char *canon, size_t canon_size) {
    uint64_t m = 0;
    char out[TOUCH_BUTTON_TEXT_MAX];
    size_t n = 0;
    out[0] = 0;
    if (!text) text = "";
    const char *p = text;
    while (*p) {
        while (*p && (isspace((unsigned char)*p) || *p == ',' || *p == '+')) p++;
        if (!*p) break;
        const char *s = p;
        while (*p && !isspace((unsigned char)*p) && *p != ',' && *p != '+') p++;
        size_t len = (size_t)(p - s);
        if (len >= 16) return false;
        char tok[16];
        for (size_t i = 0; i < len; i++) tok[i] = (char)toupper((unsigned char)s[i]);
        tok[len] = 0;
        int bit = -1;
        for (size_t i = 0; i < sizeof g_names / sizeof g_names[0]; i++)
            if (!strcmp(tok, g_names[i].name)) { bit = g_names[i].bit; break; }
        if (bit < 0) return false;
        if (m & (1ull << bit)) continue;
        m |= 1ull << bit;
        size_t need = strlen(tok) + (n ? 1 : 0);
        if (n + need + 1 > sizeof out) return false;
        if (n) out[n++] = '+';
        memcpy(out + n, tok, strlen(tok)); n += strlen(tok); out[n] = 0;
    }
    if (mask) *mask = m;
    if (canon && canon_size) snprintf(canon, canon_size, "%s", out);
    return true;
}

static bool valid_spec(const RmTouchButtonSpec *s) {
    if (!s || !isfinite(s->x) || !isfinite(s->y) || !isfinite(s->size) || !isfinite(s->opacity)) return false;
    if (s->x < 0.0f || s->x > 1.0f || s->y < 0.0f || s->y > 1.0f) return false;
    if (s->size < 0.02f || s->size > 0.90f) return false;
    if (s->opacity < 0.0f || s->opacity > 1.0f) return false;
    size_t ll = strlen(s->label);
    if (ll < 1 || ll >= TOUCH_BUTTON_LABEL_MAX) return false;
    for (size_t i = 0; i < ll; i++) if ((unsigned char)s->label[i] < 0x20) return false;
    uint64_t m; char canon[TOUCH_BUTTON_TEXT_MAX];
    if (!touch_buttons_parse(s->buttons, &m, canon, sizeof canon)) return false;
    return true;
}

static Button *find_locked(const void *owner, int handle) {
    for (unsigned i = 0; i < TOUCH_BUTTON_MAX; i++)
        if (g_btn[i].used && g_btn[i].handle == handle && g_btn[i].owner == (int)(intptr_t)owner) return &g_btn[i];
    return NULL;
}

static Button *by_handle_locked(int handle) {
    for (unsigned i = 0; i < TOUCH_BUTTON_MAX; i++)
        if (g_btn[i].used && g_btn[i].handle == handle) return &g_btn[i];
    return NULL;
}

static void refresh_primary(Button *b) {
    if (b->nptr > 0) {
        b->cur_x = b->ptr[0].x, b->cur_y = b->ptr[0].y;
        b->start_x = b->ptr[0].start_x, b->start_y = b->ptr[0].start_y;
    }
}

static void view_locked(const Button *b, RmTouchButtonView *v, int with_edges) {
    memset(v, 0, sizeof *v);
    v->handle = b->handle, v->owner = b->owner;
    v->x = b->base_x, v->y = b->base_y, v->size = b->size, v->opacity = b->opacity;
    v->visible = b->visible, v->hit = b->hit;
    v->down = b->nptr > 0;
    v->pointers = b->nptr;
    v->pressed = with_edges ? (b->press_edge ? 1 : 0) : 0;
    v->released = with_edges ? (b->release_edge ? 1 : 0) : 0;
    v->canceled = with_edges ? (b->cancel_edge ? 1 : 0) : 0;
    v->cur_x = b->cur_x, v->cur_y = b->cur_y, v->start_x = b->start_x, v->start_y = b->start_y;
    float asp = b->aspect > 0.1f ? b->aspect : 16.0f / 9.0f;
    v->dx = (b->cur_x - b->start_x) * asp;
    v->dy = b->cur_y - b->start_y;
    float hx = (b->cur_x - b->base_x) * asp, hy = b->cur_y - b->base_y, r = b->size * 0.5f;
    v->inside = (hx * hx + hy * hy <= r * r) ? 1 : 0;
    snprintf(v->label, sizeof v->label, "%s", b->label);
    snprintf(v->buttons, sizeof v->buttons, "%s", b->buttons);
    v->mask = b->mask;
}

static int add_locked(const void *owner, const RmTouchButtonSpec *spec, const char *canon, uint64_t mask) {
    for (unsigned i = 0; i < TOUCH_BUTTON_MAX; i++) {
        if (g_btn[i].used) continue;
        Button *b = &g_btn[i];
        memset(b, 0, sizeof *b);
        b->used = 1, b->handle = g_next_handle++;
        if (g_next_handle <= 0) g_next_handle = 1;
        b->owner = (int)(intptr_t)owner;
        b->visible = spec->visible ? 1 : 0, b->hit = spec->hit ? 1 : 0;
        b->base_x = spec->x, b->base_y = spec->y, b->size = spec->size, b->opacity = spec->opacity;
        b->cur_x = b->start_x = spec->x, b->cur_y = b->start_y = spec->y;
        b->aspect = 16.0f / 9.0f;
        snprintf(b->label, sizeof b->label, "%s", spec->label);
        snprintf(b->buttons, sizeof b->buttons, "%s", canon);
        b->mask = mask;
        return b->handle;
    }
    return 0;
}

int touch_buttons_add(const void *owner, const RmTouchButtonSpec *spec) {
    if (!valid_spec(spec)) return 0;
    uint64_t mask; char canon[TOUCH_BUTTON_TEXT_MAX];
    if (!touch_buttons_parse(spec->buttons, &mask, canon, sizeof canon)) return 0;
    pthread_mutex_lock(&g_mu);
    int h = add_locked(owner, spec, canon, mask);
    pthread_mutex_unlock(&g_mu);
    return h;
}

int touch_buttons_set(const void *owner, int handle, const RmTouchButtonSpec *spec) {
    if (!valid_spec(spec)) return -1;
    uint64_t mask; char canon[TOUCH_BUTTON_TEXT_MAX];
    if (!touch_buttons_parse(spec->buttons, &mask, canon, sizeof canon)) return -1;
    pthread_mutex_lock(&g_mu);
    Button *b = find_locked(owner, handle);
    if (!b) { pthread_mutex_unlock(&g_mu); return -1; }
    b->visible = spec->visible ? 1 : 0, b->hit = spec->hit ? 1 : 0;
    b->base_x = spec->x, b->base_y = spec->y, b->size = spec->size, b->opacity = spec->opacity;
    snprintf(b->label, sizeof b->label, "%s", spec->label);
    snprintf(b->buttons, sizeof b->buttons, "%s", canon);
    b->mask = mask;
    pthread_mutex_unlock(&g_mu);
    return 0;
}

int touch_buttons_remove(const void *owner, int handle) {
    pthread_mutex_lock(&g_mu);
    Button *b = find_locked(owner, handle);
    if (!b) { pthread_mutex_unlock(&g_mu); return -1; }
    memset(b, 0, sizeof *b);
    pthread_mutex_unlock(&g_mu);
    return 0;
}

int touch_buttons_state(const void *owner, int handle, RmTouchButtonView *out) {
    pthread_mutex_lock(&g_mu);
    Button *b = find_locked(owner, handle);
    if (!b) { pthread_mutex_unlock(&g_mu); return -1; }
    if (out) view_locked(b, out, 1);
    b->press_edge = b->release_edge = b->cancel_edge = 0;
    pthread_mutex_unlock(&g_mu);
    return 0;
}

int touch_buttons_get(const void *owner, int handle, RmTouchButtonView *out) {
    pthread_mutex_lock(&g_mu);
    Button *b = find_locked(owner, handle);
    if (!b) { pthread_mutex_unlock(&g_mu); return -1; }
    if (out) view_locked(b, out, 0);
    pthread_mutex_unlock(&g_mu);
    return 0;
}

void touch_buttons_drop_owner(const void *owner) {
    pthread_mutex_lock(&g_mu);
    for (unsigned i = 0; i < TOUCH_BUTTON_MAX; i++)
        if (g_btn[i].used && g_btn[i].owner == (int)(intptr_t)owner) memset(&g_btn[i], 0, sizeof g_btn[i]);
    pthread_mutex_unlock(&g_mu);
}

void touch_buttons_reset_all(void) {
    pthread_mutex_lock(&g_mu);
    memset(g_btn, 0, sizeof g_btn);
    pthread_mutex_unlock(&g_mu);
}

static int hit_locked(float x, float y, float aspect, float *out_d2) {
    if (!isfinite(x) || !isfinite(y) || !(aspect > 0.0f) || !isfinite(aspect)) return 0;
    int best = 0, best_handle = -1;
    float best_d2 = 0.0f;
    for (unsigned i = 0; i < TOUCH_BUTTON_MAX; i++) {
        const Button *b = &g_btn[i];
        if (!b->used || !b->hit) continue;
        float dx = (x - b->base_x) * aspect, dy = y - b->base_y, r = b->size * 0.5f;
        float d2 = dx * dx + dy * dy;
        if (d2 > r * r) continue;
        if (!best || d2 < best_d2 - 1e-6f || (fabsf(d2 - best_d2) <= 1e-6f && b->handle > best_handle)) {
            best = b->handle, best_handle = b->handle, best_d2 = d2;
        }
    }
    if (best && out_d2) *out_d2 = best_d2;
    return best;
}

int touch_buttons_hit_dist2(float x, float y, float aspect, float *out_d2) {
    pthread_mutex_lock(&g_mu);
    int h = hit_locked(x, y, aspect, out_d2);
    pthread_mutex_unlock(&g_mu);
    return h;
}

int touch_buttons_hit(float x, float y, float aspect) {
    return touch_buttons_hit_dist2(x, y, aspect, NULL);
}

static void add_ptr_locked(Button *b, int kind, int id, float x, float y, float aspect) {
    if (b->nptr >= MAX_PTR) return;
    Ptr *p = &b->ptr[b->nptr++];
    p->used = 1, p->kind = kind, p->id = id;
    p->x = p->start_x = x, p->y = p->start_y = y;
    b->aspect = aspect;
    if (b->nptr == 1) {
        b->cur_x = b->start_x = x, b->cur_y = b->start_y = y;
    }
    b->press_edge = 1;
}

static Ptr *find_ptr_locked(Button *b, int kind, int id, int *index) {
    for (int i = 0; i < b->nptr; i++)
        if (b->ptr[i].kind == kind && b->ptr[i].id == id) { if (index) *index = i; return &b->ptr[i]; }
    return NULL;
}

static void move_ptr_locked(Button *b, Ptr *p, int index, float x, float y, float aspect) {
    p->x = x, p->y = y;
    b->aspect = aspect;
    if (index == 0) {
        b->cur_x = x, b->cur_y = y;
        b->start_x = p->start_x, b->start_y = p->start_y;
    }
}

static void remove_ptr_locked(Button *b, int index, bool cancel) {
    if (index < 0 || index >= b->nptr) return;
    float lx = b->ptr[index].x, ly = b->ptr[index].y;
    if (index == 0) b->cur_x = lx, b->cur_y = ly;
    for (int i = index; i + 1 < b->nptr; i++) b->ptr[i] = b->ptr[i + 1];
    b->nptr--;
    if (b->nptr == 0) {
        if (cancel) b->cancel_edge = 1;
        else b->release_edge = 1;
    } else {
        refresh_primary(b);
    }
}

bool touch_buttons_finger_down(int finger, float x, float y, float aspect) {
    pthread_mutex_lock(&g_mu);
    for (unsigned i = 0; i < TOUCH_BUTTON_MAX; i++) {
        if (!g_btn[i].used) continue;
        int idx;
        if (find_ptr_locked(&g_btn[i], 0, finger, &idx)) { pthread_mutex_unlock(&g_mu); return true; }
    }
    int h = hit_locked(x, y, aspect, NULL);
    Button *b = h ? by_handle_locked(h) : NULL;
    if (b) add_ptr_locked(b, 0, finger, x, y, aspect);
    pthread_mutex_unlock(&g_mu);
    return b != NULL;
}

bool touch_buttons_finger_motion(int finger, float x, float y, float aspect) {
    pthread_mutex_lock(&g_mu);
    bool held = false;
    for (unsigned i = 0; i < TOUCH_BUTTON_MAX && !held; i++) {
        if (!g_btn[i].used) continue;
        int idx;
        Ptr *p = find_ptr_locked(&g_btn[i], 0, finger, &idx);
        if (p) { move_ptr_locked(&g_btn[i], p, idx, x, y, aspect); held = true; }
    }
    pthread_mutex_unlock(&g_mu);
    return held;
}

bool touch_buttons_finger_up(int finger, float x, float y, float aspect, bool cancel) {
    (void)aspect;
    pthread_mutex_lock(&g_mu);
    bool held = false;
    for (unsigned i = 0; i < TOUCH_BUTTON_MAX && !held; i++) {
        if (!g_btn[i].used) continue;
        int idx;
        Ptr *p = find_ptr_locked(&g_btn[i], 0, finger, &idx);
        if (p) { p->x = x, p->y = y; remove_ptr_locked(&g_btn[i], idx, cancel); held = true; }
    }
    pthread_mutex_unlock(&g_mu);
    return held;
}

bool touch_buttons_pointer_down(float x, float y, float aspect) {
    pthread_mutex_lock(&g_mu);
    for (unsigned i = 0; i < TOUCH_BUTTON_MAX; i++) {
        if (!g_btn[i].used) continue;
        int idx;
        if (find_ptr_locked(&g_btn[i], 1, 0, &idx)) { pthread_mutex_unlock(&g_mu); return true; }
    }
    int h = hit_locked(x, y, aspect, NULL);
    Button *b = h ? by_handle_locked(h) : NULL;
    if (b) add_ptr_locked(b, 1, 0, x, y, aspect);
    pthread_mutex_unlock(&g_mu);
    return b != NULL;
}

bool touch_buttons_pointer_motion(float x, float y, float aspect) {
    pthread_mutex_lock(&g_mu);
    bool held = false;
    for (unsigned i = 0; i < TOUCH_BUTTON_MAX && !held; i++) {
        if (!g_btn[i].used) continue;
        int idx;
        Ptr *p = find_ptr_locked(&g_btn[i], 1, 0, &idx);
        if (p) { move_ptr_locked(&g_btn[i], p, idx, x, y, aspect); held = true; }
    }
    pthread_mutex_unlock(&g_mu);
    return held;
}

bool touch_buttons_pointer_up(void) {
    pthread_mutex_lock(&g_mu);
    bool held = false;
    for (unsigned i = 0; i < TOUCH_BUTTON_MAX && !held; i++) {
        if (!g_btn[i].used) continue;
        int idx;
        if (find_ptr_locked(&g_btn[i], 1, 0, &idx)) { remove_ptr_locked(&g_btn[i], idx, false); held = true; }
    }
    pthread_mutex_unlock(&g_mu);
    return held;
}

bool touch_buttons_pointer_active(void) {
    pthread_mutex_lock(&g_mu);
    bool a = false;
    for (unsigned i = 0; i < TOUCH_BUTTON_MAX && !a; i++)
        if (g_btn[i].used && find_ptr_locked(&g_btn[i], 1, 0, NULL)) a = true;
    pthread_mutex_unlock(&g_mu);
    return a;
}

void touch_buttons_reset_input(void) {
    pthread_mutex_lock(&g_mu);
    for (unsigned i = 0; i < TOUCH_BUTTON_MAX; i++) {
        Button *b = &g_btn[i];
        if (!b->used) continue;
        if (b->nptr > 0) b->cancel_edge = 1;
        b->nptr = 0;
    }
    pthread_mutex_unlock(&g_mu);
}

uint64_t touch_buttons_bits(void) {
    uint64_t m = 0;
    pthread_mutex_lock(&g_mu);
    for (unsigned i = 0; i < TOUCH_BUTTON_MAX; i++)
        if (g_btn[i].used && g_btn[i].nptr > 0) m |= g_btn[i].mask;
    pthread_mutex_unlock(&g_mu);
    return m;
}

int touch_buttons_count(void) {
    int n = 0;
    pthread_mutex_lock(&g_mu);
    for (unsigned i = 0; i < TOUCH_BUTTON_MAX; i++) if (g_btn[i].used) n++;
    pthread_mutex_unlock(&g_mu);
    return n;
}

int touch_buttons_list(RmTouchButtonView *out, int max) {
    int n = 0;
    pthread_mutex_lock(&g_mu);
    for (unsigned i = 0; i < TOUCH_BUTTON_MAX && n < max; i++) {
        if (!g_btn[i].used) continue;
        if (out) view_locked(&g_btn[i], &out[n], 0);
        n++;
    }
    pthread_mutex_unlock(&g_mu);
    return n;
}
