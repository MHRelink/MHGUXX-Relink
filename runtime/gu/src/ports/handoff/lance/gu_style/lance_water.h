#ifndef FRONTIER_LANCE_WATER_H
#define FRONTIER_LANCE_WATER_H
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

/* WaterRuntimeV1 1.0 (af2f71e6). The DTI may be published even if
 * activate_core failed. +2c checks both core readiness and registration.
 * The runtime owns the swimmer and the lance animations, not this style. */
typedef struct {
    uint32_t magic, version, size, reserved[8];
    uint32_t (*accepts)(uint32_t quest);
} FlWaterPrefix;

static inline bool fl_water_pose(uint16_t group, uint16_t sub, uint16_t motion)
{
    /* 81e0 is outside 51003's slot range. A hit temporarily changes
     * group to 0040, but the common swimming bank remains in use. */
    return (group == 0x10 && sub == 0x81e0) ||
           (motion >> 8) == 0x0e || (motion >> 8) == 0x0f;
}

static inline bool fl_water_registered(uint32_t magic, const FlWaterPrefix *api, uint32_t id)
{
    return id && magic == 0x31545257u && api && !((uintptr_t)api & 3u) &&
           api->magic == magic && api->version == 1 && api->size == 0x58 &&
           api->accepts && !((uintptr_t)api->accepts & 3u) && api->accepts(id) == 1;
}
#endif
