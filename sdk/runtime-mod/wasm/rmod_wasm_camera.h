// Compile with -Iruntime -Isdk/runtime-mod/wasm. No new WASM imports.
#pragma once
#include "mod_camera.h"

// Use once with a zero-initialized static RmCameraV1. The host looks up
// this export once after rmod_init and refreshes the buffer immediately
// before each host.frame callback. Sequence zero means no current view.
#ifdef __wasm__
#define RM_CAMERA_EXPORT_V1(snapshot)                                              \
    __attribute__((export_name("rmod_camera_v1"))) uint32_t rmod_camera_v1(void) { \
        (snapshot).size = sizeof(RmCameraV1);                                      \
        (snapshot).version = 1;                                                    \
        return (uint32_t)(uintptr_t)&(snapshot);                                   \
    }
#endif
