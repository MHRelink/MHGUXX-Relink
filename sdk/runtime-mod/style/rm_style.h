#ifndef RM_STYLE_V1_H
#define RM_STYLE_V1_H
/* ARMv7-A little-endian softfp. All callbacks run on the game thread. */
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#define RM_STYLE_PASS UINT32_MAX
#define RM_STYLE_NATIVE (UINT32_MAX - 1u)
#define RM_STYLE_MODULE __attribute__((used, section(".rm_style")))
enum { RM_STYLE_RETIRED = 5, RM_STYLE_REPLACED = 6, RM_STYLE_INELIGIBLE = 7 };
typedef struct {
    uint32_t common[4], weapon[4];
    uint16_t angle;
    int16_t strength;
    uint32_t auxiliary;
} RmStyleInput;
typedef struct { uint16_t group, slot, flags; bool draw_route; } RmStyleRequest;
typedef struct { float x, y; } RmStylePoint;
typedef struct {
    uint16_t half_angle, reserved;
    int (*settle)(void *actor, uint16_t angle, unsigned power, int damage);
} RmStyleGuard;
typedef struct {
    bool (*selected)(const void *actor, uint32_t id);
    /* Init only. A non-null previous points into this module's writable data. */
    void (*attach)(const void *target, const void *handler, const void **previous);
    void (*warning)(const char *message);
    /* Draw only. Screen pixels, packed ImGui color (0xAABBGGRR). */
    void (*rect)(RmStylePoint a, RmStylePoint b, uint32_t color, float radius);
    void (*label)(RmStylePoint origin, uint32_t color, const char *text, float size);
} RmStyleApiV1;
typedef struct {
    uint32_t id, weapon, slots; /* bit i owns private slot i, 0..31 */
    bool (*init)(const RmStyleApiV1 *api, uintptr_t game_base);
    uint32_t (*update)(void *actor, const RmStyleInput *input);
    void (*exit)(void *actor, uint32_t reason); /* never dereference a retired actor */
    uint32_t (*request)(void *actor, const RmStyleRequest *request);
    /* Optional, independently scheduled callbacks. */
    void (*frame)(float seconds);
    void (*draw)(float width, float height);
    const RmStyleGuard *(*guard)(void *actor);
    void (*remote)(void *actor, uint8_t slot);
} RmStyleModuleV1;
_Static_assert(sizeof(RmStyleModuleV1) == 44 && sizeof(RmStyleInput) == 40 && sizeof(RmStyleRequest) == 8, "ARM style ABI");
#endif
