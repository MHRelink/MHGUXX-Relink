#ifndef RELINK_FRONTIER_STYLE_H
#define RELINK_FRONTIER_STYLE_H
#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>

/* Private ARM ABI, paired with mod.rs. No plugin loader or user pointers. */
enum { RETIRED = 5, REPLACED = 6, INELIGIBLE = 7 }; /* controller::ExitReason */
typedef struct {
    uint32_t weapon, group, slots;
    const char *description;
    int (*update)(void *, const void *);
    void (*exit)(void *, uint32_t);
    int (*request)(void *, const void *);
    bool (*prepare)(uintptr_t base);
    void (*activate)(void);
    void (*frame)(void);
    void (*draw)(float width, float height);
} RelinkStyle;
_Static_assert(sizeof(RelinkStyle) == 44, "ARM style adapter");

typedef struct {
    uint16_t half_angle, reserved;
    int (*accepted)(void *, uint16_t, unsigned, int);
} GuardPoint;
_Static_assert(sizeof(GuardPoint) == 8, "ARM guard policy");
bool relink_lance_selected(const void *actor);
void relink_attach(const void *target, const void *handler, const void **previous);
void relink_warning(const char *message);
/* Do not forward per-frame traces or variadic arguments to the host. */
#define STYLE_TRACE(...) ((void)0)

typedef struct { float x, y; } Point;
void relink_rect(Point a, Point b, uint32_t color, float radius);
void relink_label(Point origin, uint32_t color, const char *text, float size);
#endif
