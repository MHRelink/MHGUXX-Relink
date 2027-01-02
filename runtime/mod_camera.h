// Read-only main scene camera snapshot. Same layout in Native and wasm32.
// Row-vector convention: clip = world * view * proj. Depth is 0..1.
// The projection excludes subpixel jitter. No guest addresses or GPU handles.
#pragma once
#include <stdint.h>

typedef struct RmCameraV1 {
    uint32_t size, version;     // sizeof(RmCameraV1), 1
    uint64_t sequence, present; // sequence = 0 when unavailable, present at capture
    float view[16], proj[16];   // row-major, right-handed
    float eye[3], forward[3], up[3];
    float near_z, far_z, fovy;  // world units, vertical field of view in radians
} RmCameraV1;
