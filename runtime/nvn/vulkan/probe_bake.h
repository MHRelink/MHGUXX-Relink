// Original GU terrain is input only. Never store geometry, textures or game state.
#pragma once
#include <stdbool.h>
#include <stdint.h>

enum { LR_WIDTH = 64, LR_HEIGHT = 32, LR_CACHE_VERSION = 2 };
typedef struct {
    float origin[3], spacing;  // center of probe (0,0,0), in GU world units
    // 3D UNORM texture x,z,y. Lower volume: indirect RGB, sky visibility.
    // Upper volume: directional occlusion moment RGB, validity.
    uint8_t field[2][LR_HEIGHT][LR_WIDTH][LR_WIDTH][4];
} LrVolume;

typedef struct {
    unsigned kind, map, area, night;
    float eye[3];
    bool refresh;
} LrArea;

enum { LR_NO_MAP = -1, LR_FAILED = -2, LR_CANCELLED = -3, LR_BUSY = 1,
       LR_NEAR = 2, LR_BAKED = 3, LR_HIT = 4, LR_VOLATILE = 5 };
typedef bool (*LrCancel)(void *context);
typedef void (*LrPreview)(void *context, const LrVolume *volume);
bool lr_area_path(const LrArea *area, char path[128]);
int lr_bake(const LrArea *area, const char *source, const char *cache, LrVolume *out,
            LrCancel cancel, LrPreview preview, void *context);

// The render thread takes ownership of a completed snapshot. No filesystem access here.
LrVolume *lr_poll(const LrArea *area, unsigned revision, int *state);
void lr_shutdown(void);
