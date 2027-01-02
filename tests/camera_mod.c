// Same checks via the Native table and an optional wasm32 export.
#define _GNU_SOURCE
#include "mod_camera.h"

static int check_view(const RmCameraV1 *v) {
    static unsigned frame;
    ++frame;
    if (v->size != 200 || v->version != 1) return 0;
    if (frame != 2 && frame != 6)
        return !v->sequence && !v->present && !v->eye[0] && !v->proj[0];
    return v->sequence == (frame == 2 ? 41 : 44) && v->present == (frame == 2 ? 99 : 102) &&
           v->view[2] == -1 && v->proj[0] == 1 && v->proj[5] == 2 && v->proj[8] == 0 &&
           v->eye[0] == 11 && v->eye[1] == 22 && v->eye[2] == 33 &&
           v->forward[0] == 1 && v->up[1] == 1 && v->near_z == 1 && v->far_z == 1000 && v->fovy == 1;
}

#ifdef __wasm__
#include "rmod_wasm.h"
#include "rmod_wasm_camera.h"

static RmCameraV1 view;
#if defined(TEST_CONFIG)
// The port may decline an engine or pick an asset list from config.ini.
// Probe both optional exports, including their order, through the real loader.
static int phase;
RM_EXPORT("rmod_fx_port_v1") unsigned assets(void) {
    if (!phase && rm_config_get_int(RM_STR("quality")) == 1) phase = 1;
    return 0;
}
RM_EXPORT("rmod_camera_v1") unsigned camera(void) {
    if (phase == 1 && rm_config_get_int(RM_STR("quality")) == 1) phase = 2;
    return 0;
}
#elif defined(TEST_BAD_SIGNATURE)
RM_EXPORT("rmod_camera_v1") int wrong(int x) { (void)x; __builtin_trap(); }
#elif defined(TEST_BAD_BUFFER)
RM_EXPORT("rmod_camera_v1") unsigned wrong(void) { return 0xfffffff8u; }
#elif defined(TEST_TRAP)
RM_EXPORT("rmod_camera_v1") int wrong(void) { __builtin_trap(); }
#else
RM_CAMERA_EXPORT_V1(view)
#endif

RM_EXPORT("on_frame") void on_frame(int kind) {
    if (kind != 1) return;
#if defined(TEST_CONFIG)
    if (phase == 2) rm_notify(RM_STR("config"), RM_STR("configured"));
    return;
#endif
    if (view.version == 0) { rm_notify(RM_STR("camera"), RM_STR("fallback")); return; }
    if (check_view(&view)) rm_notify(RM_STR("camera"), RM_STR("ok"));
    if (view.sequence == 41) {
        if (__builtin_wasm_memory_grow(0, 1) == (unsigned)-1) __builtin_trap();
        view.eye[0] = -1;
    }
}

RM_EXPORT("rmod_init") int rmod_init(void) {
#if defined(TEST_CONFIG)
    if (rm_setting_int(RM_STR("quality"), RM_STR("mods"), RM_STR("quality"),
                       RM_STR("Quality"), RM_STR("Asset selection"), 2) < 1 ||
        rm_config_get_int(RM_STR("quality")) != 2) return 1;
#endif
    return rm_event_add(RM_STR("host.frame"), 0, RM_STR("on_frame")) < 0;
}
#else
#include "rmod_camera.h"

static void on_frame(const RmHostApi *api, void *user, const char *name, double dt) {
    (void)user; (void)name; (void)dt;
    const RmCameraApiV1 *c = rmod_camera_v1(api);
    RmCameraV1 v = {.size = sizeof v, .version = 1};
    if (!c || c->watch(api) != -1) return;
    int rc = c->read(api, &v);
    if (rc == (v.sequence ? 0 : 1) && check_view(&v)) api->notify(api, "camera", "ok");
}

RM_NATIVE_EXPORT int rmod_init(const RmHostApi *api) {
    const RmCameraApiV1 *c = rmod_camera_v1(api);
    if (!c || c->watch(NULL) != -1 || c->watch(api) || c->watch(api)) return 1;
    RmCameraV1 v = {.size = sizeof v - 1, .version = 1};
    if (c->read(api, &v) != -1) return 2;
    v.size++; v.version = 2;
    if (c->read(api, &v) != -1) return 3;
    v.version = 1;
    if (c->read(NULL, &v) != -1 || c->read(api, &v) != 1 || v.sequence) return 4;
    int handle;
    return api->event_add(api, "host.frame", 0, on_frame, NULL, &handle);
}
#endif
