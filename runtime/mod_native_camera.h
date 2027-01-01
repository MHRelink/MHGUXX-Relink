// Optional @host interface, resolved via rm_native_query_interface.
// Uses the caller's negotiated RmHostApi. No change to the host API tables.
#pragma once
#include "mod_native.h"
#include "mod_native_resources.h"
#include "mod_camera.h"

#define RM_CAMERA_INTERFACE_V1 "render.camera"
typedef struct RmCameraApiV1 {
    RmInterfaceHeader header;
    int (*watch)(const RmHostApi *api);                 // in rmod_init, 0 on success
    int (*read)(const RmHostApi *api, RmCameraV1 *out); // 0 valid, 1 no frame, -1 invalid
} RmCameraApiV1;
