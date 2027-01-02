// Compile with -Iruntime -Isdk/runtime-mod. No import library required.
#pragma once
#include "mod_native_camera.h"
#include "mod_native_lookup.h"

// @host cannot be a manifest id. Older hosts return NULL for this query.
static inline const RmCameraApiV1 *rmod_camera_v1(const RmHostApi *host) {
    RmNativeQueryInterfaceFn query = (RmNativeQueryInterfaceFn)rm_native_lookup(host, "rm_native_query_interface");
    RmInterfaceQuery q = {sizeof q, 1, "@host", RM_CAMERA_INTERFACE_V1, 1, sizeof(RmCameraApiV1)};
    const RmInterfaceHeader *h = query ? query(&q) : NULL;
    return h && h->abi == 1 && h->size >= q.min_size ? (const RmCameraApiV1 *)h : NULL;
}
