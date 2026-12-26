// Real native consumers of the optional monster and PCM exports. Each copy
// owns the same page/instance numbers, but returns a different move.
#include "mod_native.h"
#include "mod_native_content.h"
#include "mod_native_pcm.h"
#ifdef _WIN32
#include <windows.h>
#define SYM(name) GetProcAddress(GetModuleHandleW(NULL), name)
#else
#include <dlfcn.h>
#define SYM(name) dlsym(RTLD_DEFAULT, name)
#endif

static const RmHostApi *host;
static RmNativePcmV1 pcm;

static uint32_t think(const RmMonsterFrameV1 *frame) {
    RmPcmV1 play = {.size = sizeof play, .op = RM_PCM_PLAY, .actor = frame->instance,
                    .count = 2, .rate = 48000, .left = 1, .right = .5f};
    if (frame->version != 1 || frame->size != sizeof *frame || pcm(host, &play) != 0)
        return RM_MONSTER_DEFAULT;
    return frame->move + MONSTER_ABI;
}

#if MONSTER_ABI == 2
static uint32_t think_v2(const RmMonsterViewV2 *view, RmMonsterControlV2 *out) {
    if (view->version != 2 || view->size != sizeof *view || view->joint_mask != 1)
        return RM_MONSTER_DEFAULT;
    out->flags = RM_CONTROL_TURN;
    out->turn_degrees = view->joint[0][0];
    return think(&view->base);
}
#endif

RM_NATIVE_EXPORT int rmod_init(const RmHostApi *api) {
    host = api;
    pcm = (RmNativePcmV1)SYM("rm_native_pcm_v1");
    RmNativeRegisterMonstersV1 v1 = (RmNativeRegisterMonstersV1)SYM("rm_native_register_monsters_v1");
    RmNativeRegisterMonstersV2 v2 = (RmNativeRegisterMonstersV2)SYM("rm_native_register_monsters_v2");
    if (!pcm || !v1 || !v2) return -1;
    RmHostApi copy = *api;
    RmNativeCatalogFnV1 catalog = (RmNativeCatalogFnV1)SYM("rm_native_catalog_v1");
    RmNativeSharedKeyV1 keys = (RmNativeSharedKeyV1)SYM("rm_native_shared_key_v1");
    RmCatalogV1 row = {.size = sizeof row, .op = RM_CONTENT_ALLOC, .kind = "monster",
                       .first = 6000 + MONSTER_ABI, .last = 6000 + MONSTER_ABI, .json = "native"};
    if (!catalog || !keys || keys(api, -1, NULL, 0) < 0 || !catalog(&copy, &row) ||
        catalog(api, &row) || row.id != row.first) return -1;
    row.op = RM_CONTENT_META;
    if (catalog(api, &row)) return -1;
    const int16_t samples[] = {4096 * MONSTER_ABI, 8192};
    RmPcmV1 page = {.size = sizeof page, .op = RM_PCM_STORE, .samples = samples, .count = 2};
    if (!pcm(&copy, &page) || pcm(api, &page) || !pcm(api, &page)) return -1;
    const char json[] = "{\"monsters\":[{\"id\":3897,\"name\":\"Native\",\"resource_template\":57,"
        "\"controller\":{\"native\":true,\"initial\":0,\"slain\":1,\"moves\":["
        "{\"id\":0,\"clip\":1,\"next\":0},{\"id\":1,\"clip\":2,\"next\":1}]}}]}";
    const uint32_t len = sizeof json - 1;
    if (!v1(api, json, len, NULL) || !v2(api, json, len, NULL) || !v1(&copy, json, len, think)) return -1;
#if MONSTER_ABI == 2
    if (v2(api, json, len, think_v2)) return -1;
#else
    if (v1(api, json, len, think)) return -1;
#endif
    return v1(api, json, len, think) != 0 ? 0 : -1;
}
