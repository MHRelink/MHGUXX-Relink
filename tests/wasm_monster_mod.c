// Real wasm32 client. Runs alongside the Lua and Native fixtures, sharing neither memory nor handles.
#include "mod_native.h"
#include "mod_native_content.h"
#include "mod_native_pcm.h"
#include "mod_native_resources.h"
#include "rmod_wasm.h"

static RmMonsterExchangeV2 exchange;
static int panel;
RM_EXPORT("panel_draw") void panel_draw(void) {}
static RmCatalogV1 row = {.size = sizeof row, .kind = "monster", .id = 6002};
static int catalog(int op) { row.op = op; return rm_catalog_v1(&row); }
#define REQUIRE(x) do { if (!(x)) return __LINE__; } while (0)

int rmod_init(void) {
    RmGuestArenaStats stats = {.size = sizeof stats, .version = 1};
    REQUIRE(!rm_guest_arena_stats(&stats) && stats.version == 1);
    panel = rm_ui_panel(RM_STR("Wasm"), RM_STR("panel_draw"));
    REQUIRE(panel > 0);
    REQUIRE(rm_api_version() == 1 && !catalog(RM_CONTENT_GET) && row.json[0] == 'n');
    REQUIRE(catalog(RM_CONTENT_META) == -1 && catalog(RM_CONTENT_CLAIM) == -1);
    row.first = 6002; row.last = 6004;
    REQUIRE(!catalog(RM_CONTENT_ALLOC) && row.id == 6004); // Lua claimed 6003
    row.json[0] = 'w'; row.json[1] = 0;
    REQUIRE(!catalog(RM_CONTENT_META) && !catalog(RM_CONTENT_COUNT) && row.count == 3);
    REQUIRE(!catalog(RM_CONTENT_AT) && row.owner[0] == 'n');
    REQUIRE(!catalog(RM_INSTANCE_AT) && row.owner[0] == 'l');
    REQUIRE(catalog(RM_INSTANCE_DELETE) == -1 && catalog(RM_INSTANCE_UPDATE) == -1);
    row.content_id = 6004;
    REQUIRE(!catalog(RM_INSTANCE_CREATE));
    row.level = 4;
    REQUIRE(!catalog(RM_INSTANCE_UPDATE) && !catalog(RM_INSTANCE_GET) && row.level == 4);
    REQUIRE(!catalog(RM_INSTANCE_COUNT) && row.count == 2 && !catalog(RM_INSTANCE_DELETE));
    char key[65];
    REQUIRE(rm_shared_list_count() > 0 && rm_shared_list_at(0, key, sizeof key) > 0);
    REQUIRE(rm_shared_delete(RM_STR("monster_test")) == 1);
    REQUIRE(rm_catalog_v1((void *)0xfffffffc) == -1);
    static const int16_t samples[] = {8192, 4096};
    RmPcmV1 page = {.size = sizeof page, .op = RM_PCM_STORE, .count = 2, .samples = (void *)0xfffffffe};
    REQUIRE(rm_pcm_v1(&page) == -1);
    page.samples = samples;
    REQUIRE(!rm_pcm_v1(&page) && rm_pcm_v1(&page) == -1);
    const char json[] = "{\"monsters\":[{\"id\":3641,\"name\":\"Wasm\",\"resource_template\":57,"
        "\"ailments\":{\"buildup_percent\":[50,0,100,100,200]},\"controller\":{\"callback\":true,"
        "\"carry\":{\"radius\":40},"
        "\"gather\":{\"kind\":\"mining\",\"count\":2,\"height\":30,\"radius\":50,\"items\":[[100,1,43]]},"
        "\"initial\":0,\"slain\":1,\"moves\":["
        "{\"id\":0,\"clip\":1,\"next\":0},{\"id\":1,\"clip\":2,\"next\":1}]}}]}";
    REQUIRE(rm_register_monsters_v2(RM_STR(json), (void *)0xfffffffc) == -1);
    REQUIRE(!rm_register_monsters_v2(RM_STR(json), &exchange));
    REQUIRE(rm_register_content(RM_STR(json)) == -1);
    return 0;
}

RM_EXPORT("rmod_monster_think_v2")
uint32_t think(RmMonsterExchangeV2 *x) {
    const RmMonsterViewV2 *v = &x->view;
    REQUIRE(x == &exchange && v->size == sizeof *v && v->base.instance == 7 && !x->control.flags);
    if (!v->base.hp) { x->control.flags = RM_CONTROL_DROP; __builtin_trap(); }
    if (v->base.flags & RM_MONSTER_RETIRED) return RM_MONSTER_DEFAULT;
    if (v->base.flags & RM_MONSTER_SPAWN) {
        REQUIRE(rm_ui_panel_focus(panel, 1) && !rm_ui_panel_focus(panel - 1, 1));
        const uint8_t pixel[] = {4, 3, 2, 1};
        RmSceneVertexV1 tri[3] = {{{0, 0, 0, 1}}, {{1, 0, 0, 1}}, {{0, 1, 0, 1}}};
        REQUIRE(!rm_scene_atlas_v1(1, 1, pixel, sizeof pixel));
        REQUIRE(!rm_scene_submit_v1(RM_SCENE_ADDITIVE_V1 | RM_SCENE_TEXTURED_V1 | RM_SCENE_DEPTH_FADE_V1, tri, 3, .25f));
        RmPcmMixConfigV1 cfg = {.base = {.size = sizeof cfg, .op = RM_PCM_SET_MIX, .actor = 7},
                               .ratio = 2, .release_s = .1f};
        REQUIRE(!rm_pcm_v1(&cfg.base));
        RmPcmMixedV1 sound = {.sp = {.base = {.size = sizeof sound, .op = RM_PCM_PLAY_MIX, .actor = 7,
            .tag = 1, .count = 2, .rate = 48000, .left = 1, .right = .5f}}};
        REQUIRE(!rm_pcm_v1(&sound.sp.base));
        sound.sp.base.op = RM_PCM_UPDATE_MIX;
        REQUIRE(!rm_pcm_v1(&sound.sp.base));
        __builtin_wasm_memory_grow(0, 1);
    }
    x->control.flags = RM_CONTROL_TURN | RM_CONTROL_GATHER;
    x->control.turn_degrees = x->view.joint[0][0];
    x->view.base.hp = 0; // module-local copy only
    return x->view.base.move + 4;
}
