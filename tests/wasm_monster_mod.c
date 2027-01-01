// Real wasm32 client. Runs alongside the Lua and Native fixtures, sharing neither memory nor handles.
#include "mod_native.h"
#include "mod_native_content.h"
#include "mod_native_monster.h"
#include "mod_native_pcm.h"
#include "mod_native_resources.h"
#include "rmod_wasm.h"

static RmMonsterExchangeV2 exchange;
static RmMonsterWorldV1 world = {.size = sizeof world, .version = 1};
static RmMonsterObservationV1 obs = {.size = sizeof obs, .version = 1};
static RmMonsterActionStateV1 state = {.size = sizeof state, .version = 1};
static RmMonsterTraceV1 ray = {.size = sizeof ray, .version = 1, .start = {0,10,0}, .end = {0,-10,0}};
static RmMonsterTraceResultV1 result = {.size = sizeof result, .version = 1};
_Static_assert(sizeof ray == 44 && sizeof result == 64, "trace ABI");
static RmMonsterActionV1 shot = {.size = sizeof shot, .version = 1, .kind = RM_ACTION_LAUNCH,
                                 .data.attack = {.radius = 6, .frames = 9, .velocity = {0, 0, 40}}};
static RmMonsterActionV1 cancel = {.size = sizeof cancel, .version = 1, .kind = RM_ACTION_CANCEL, .slot = 3};
static RmMonsterActionV1 bone = {.size = sizeof bone, .version = 1, .kind = RM_ACTION_BONE,
                                 .data.bone.scale = {1, 1, 2}};
static RmMonsterActionV1 zone = {.size = sizeof zone, .version = 1, .kind = RM_ACTION_HIT_ZONE,
                                 .data.part.value = 7};
static RmMonsterActionV1 hp = {.size = sizeof hp, .version = 1, .kind = RM_ACTION_BREAK_HP,
                               .data.part.value = 32767};
static RmMonsterActionV1 mat = {.size = sizeof mat, .version = 1, .kind = RM_ACTION_MATERIAL,
                                .data.material = {.flags = RM_MATERIAL_COLOR | RM_MATERIAL_BASE_MAP,
                                                  .color = {1, .5f, 1, 1}, .source = 5}};
_Static_assert(sizeof shot == 80 && sizeof state == 56, "action ABI");
_Static_assert(sizeof obs == 684 && sizeof exchange == 500 && sizeof(RmMonsterSpatialV1) == 24, "monster ABI");
static int panel;
RM_EXPORT("panel_draw") void panel_draw(void) {}
static RmCatalogV1 row = {.size = sizeof row, .kind = "monster", .id = 6002};
static int catalog(int op) { row.op = op; return rm_catalog_v1(&row); }
#define REQUIRE(x) do { if (!(x)) return __LINE__; } while (0)

int rmod_init(void) {
    REQUIRE(rm_monster_trace_v1(&ray, &result) == -1 && !result.flags);
    REQUIRE(rm_monster_world_v1(&world) == -1);
    REQUIRE(rm_monster_action_v1(&shot) == -1 && rm_monster_action_state_v1(0, &state) == -1);
    REQUIRE(rm_monster_observation_v1(&obs) == -1 && !obs.instance && rm_monster_cue_v1(0, 0) == RM_CUE_NONE);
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
    // U28a over the WASM catalog: catalog-only kinds allocate/query/meta/instance with full u32 IDs; >0xffff is
    // rejected for guest-bound kinds; the 0xffffffff alloc boundary does not wrap.
    __builtin_strcpy(row.kind, "custom");
    row.first = 0x10000u; row.last = 0x10001u; row.json[0] = 'w'; row.json[1] = '3'; row.json[2] = 0;
    REQUIRE(!catalog(RM_CONTENT_ALLOC) && row.id == 0x10000u);
    REQUIRE(!catalog(RM_CONTENT_META));
    REQUIRE(!catalog(RM_CONTENT_GET) && row.id == 0x10000u && row.json[0] == 'w' && row.json[1] == '3' && row.json[2] == 0);
    REQUIRE(!catalog(RM_CONTENT_ALLOC) && row.id == 0x10001u);
    row.content_id = 0x10001u; row.level = 2; row.json[0] = 0;
    REQUIRE(!catalog(RM_INSTANCE_CREATE));
    uint32_t uid = row.id;
    row.level = 0;
    REQUIRE(!catalog(RM_INSTANCE_GET) && row.id == uid && row.content_id == 0x10001u && row.level == 2u);
    REQUIRE(!catalog(RM_INSTANCE_DELETE));
    __builtin_strcpy(row.kind, "custom");
    row.op = RM_CONTENT_ALLOC; row.first = 0xffffffffu; row.last = 0xffffffffu;
    REQUIRE(!catalog(RM_CONTENT_ALLOC) && row.id == 0xffffffffu);
    REQUIRE(catalog(RM_CONTENT_ALLOC) == -1);  // last == hi already claimed: exhausted, no u32 wrap
    row.op = RM_CONTENT_CLAIM;
    __builtin_strcpy(row.kind, "weapon_piece"); row.id = 0x10000u;
    REQUIRE(catalog(RM_CONTENT_CLAIM) == -1);
    __builtin_strcpy(row.kind, "style_id"); row.id = 0x10000u;
    REQUIRE(catalog(RM_CONTENT_CLAIM) == -1);
    __builtin_strcpy(row.kind, "icon_slot"); row.id = 256u;
    REQUIRE(!catalog(RM_CONTENT_CLAIM)); // U29 icon16: u16 slot 128..65535
    row.id = 0x10000u;
    REQUIRE(catalog(RM_CONTENT_CLAIM) == -1);
    __builtin_strcpy(row.kind, "model_id"); row.id = 0x10000u;
    REQUIRE(catalog(RM_CONTENT_CLAIM) == -1);
    __builtin_strcpy(row.kind, "weapon_type"); row.id = 0x10000u;
    REQUIRE(catalog(RM_CONTENT_CLAIM) == -1);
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
        "\"observations\":{\"joints\":[0,1]},\"carry\":{\"radius\":40},"
        "\"gather\":{\"kind\":\"mining\",\"count\":2,\"height\":30,\"radius\":50,\"items\":[[100,1,43]]},"
        "\"initial\":0,\"slain\":1,\"moves\":["
        "{\"id\":0,\"clip\":1,\"next\":0},{\"id\":1,\"clip\":2,\"next\":1}]}}]}";
    REQUIRE(rm_register_monsters_v2(RM_STR(json), (void *)0xfffffffc) == -1);
    REQUIRE(!rm_register_monsters_v2(RM_STR(json), &exchange));
    REQUIRE(rm_register_content(json, 1048577) == -1);  // one batch must fit the guest scratch buffer
    return 0;
}

RM_EXPORT("rmod_monster_think_v2")
uint32_t think(RmMonsterExchangeV2 *x) {
    const RmMonsterViewV2 *v = &x->view;
    REQUIRE(x == &exchange && v->size == sizeof *v && v->base.instance == 7 && !x->control.flags);
    if (v->base.move == 226) {
        REQUIRE(!rm_monster_world_v1(&world) && world.events[0].source_row == 26);
        REQUIRE(v->signals == (RM_HUNTER_SOLO | RM_HUNTER_REACTION_READY));
        RmMonsterActionV1 a = {.size = sizeof a, .version = 1, .kind = RM_ACTION_REACTION_TRACK,
                               .slot = 1, .data.grip_track = {190, 12.5f, 0, 1}};
        REQUIRE(rm_monster_action_v1(&a) == -1);
        a.slot = 0;
        REQUIRE(!rm_monster_action_v1(&a) && rm_monster_action_v1(&a) == -1);
        a.kind = RM_ACTION_GRIP_TRACK;
        REQUIRE(rm_monster_action_v1(&a) == -1);
        return 123;
    }
    if (v->base.move == 225) {
        RmMonsterActionV1 a = {.size = sizeof a, .version = 1, .kind = RM_ACTION_TARGET,
                               .data.target = {RM_TARGET_PALICO, 1}};
        if (v->base.flags == RM_MONSTER_REPLICA) {
            if (rm_monster_world_v1(&world)) return 0;
            RmMonsterContactV1 e = world.events[0];
            return e.kind == RM_EVENT_REPLICA && e.slot == 5 && e.phase == 3 && e.state == 81 &&
                rm_monster_action_v1(&a) == -1 ? 124 : 0;
        }
        if (rm_monster_action_v1(&a)) return 0;
        a = (RmMonsterActionV1){.size = sizeof a, .version = 1, .kind = RM_ACTION_FOLLOW, .slot = 3,
                                 .data.follow = {57, 8, 9, 255, 2}};
        if (rm_monster_action_v1(&a)) return 0;
        a = (RmMonsterActionV1){.size = sizeof a, .version = 1, .kind = RM_ACTION_ATTACK, .slot = 32,
                                 .data.attack = {.flags = RM_ACTION_JOINT, .radius = 10, .frames = 8, .joint = 17}};
        if (!rm_monster_action_v1(&a)) return 0;
        a.slot = 31;
        if (rm_monster_action_v1(&a)) return 0;
        a = (RmMonsterActionV1){.size = sizeof a, .version = 1, .kind = RM_ACTION_AILMENT,
                                 .slot = RM_AILMENT_PARALYSIS, .data.ailment = {0, 50, 130}};
        if (rm_monster_action_v1(&a)) return 0;
        a = (RmMonsterActionV1){.size = sizeof a, .version = 1, .kind = RM_ACTION_STAGE_BREAK, .slot = 3,
                                 .data.stage = {100}};
        if (!rm_monster_action_v1(&a)) return 0;
        a.data.stage.map = 71;
        if (rm_monster_action_v1(&a)) return 0;
        a = (RmMonsterActionV1){.size = sizeof a, .version = 1, .kind = RM_ACTION_HURT_BONE, .slot = 17,
                                 .data.bone = {.scale = {2, 1, 1}}};
        if (rm_monster_action_v1(&a)) return 0;
        a.kind = RM_ACTION_BONE;
        if (!rm_monster_action_v1(&a)) return 0;
        a = (RmMonsterActionV1){.size = sizeof a, .version = 1, .kind = RM_ACTION_SYNC, .slot = 255,
                                 .data.sync = {3, 81}};
        if (rm_monster_action_v1(&a)) return 0;
        a = (RmMonsterActionV1){.size = sizeof a, .version = 1, .kind = RM_ACTION_REINFORCE,
                                 .data.reinforce = {4119, 2, 4}};
        if (!rm_monster_action_v1(&a)) return 0;
        a.data.reinforce.limit = 2;
        if (rm_monster_action_v1(&a)) return 0;
        a = (RmMonsterActionV1){.size = sizeof a, .version = 1, .kind = RM_ACTION_RELOCATE, .slot = 3,
                                 .data.relocate = {57, 8, 9, 13}};
        if (!rm_monster_action_v1(&a)) return 0;
        a.data.relocate.area = 4;
        if (rm_monster_action_v1(&a)) return 0;
        a = (RmMonsterActionV1){.size = sizeof a, .version = 1, .kind = RM_ACTION_WITHDRAW, .slot = 1,
                                 .data.withdraw = {4119, 42, 3}};
        return rm_monster_action_v1(&a) ? 0 : 125;
    }
    if (v->base.move == 224) {
        REQUIRE(rm_monster_world_v1((void *)0xfffffffc) == -1 && rm_monster_world_v1((void *)((char *)&world + 1)) == -1);
        REQUIRE(!rm_monster_world_v1(&world) && world.events[0].amount == 75 && world.roster[0].revision == 9);
        RmMonsterActionV1 a = {.size = sizeof a, .version = 1, .kind = RM_ACTION_FLIGHT,
                               .data.flight = {RM_FLIGHT_MOVE, {0,-24,0}, 7, 1}};
        REQUIRE(!rm_monster_action_v1(&a));
        a.kind = RM_ACTION_TARGET;
        a.data.target.mode = RM_TARGET_LOCK;
        a.data.target.hunter = 2;
        REQUIRE(!rm_monster_action_v1(&a));
        a = (RmMonsterActionV1){.size = sizeof a, .version = 1, .kind = RM_ACTION_CAMERA,
                                 .data.camera = {.5f, 32, 60, 4001}};
        REQUIRE(rm_monster_action_v1(&a) == -1);
        a.data.camera.radius = 150;
        if (rm_monster_action_v1(&a) || !(world.flags & RM_WORLD_EXTENDED_MOVES)) return 0;
        a = (RmMonsterActionV1){.size = sizeof a, .version = 1, .kind = RM_ACTION_POSE_PAIR,
                                 .data.pose = {.move = 4096, .weight = .5f}};
        if (!rm_monster_action_v1(&a)) return 0;
        a.data.pose.move = 4095;
        REQUIRE(!rm_monster_action_v1(&a));
        a = (RmMonsterActionV1){.size = sizeof a, .version = 1, .kind = RM_ACTION_GRIP_TRACK,
                                 .data.grip_track = {65536, 7.5f, -90, .5f}};
        REQUIRE(rm_monster_action_v1(&a) == -1);
        a.data.grip_track.track = 42;
        REQUIRE(!rm_monster_action_v1(&a) && rm_monster_action_v1(&a) == -1);
        return 127;
    }
    if (!v->base.hp) {
        rm_monster_action_v1(&shot);
        x->control.flags = RM_CONTROL_DROP;
        __builtin_trap();
    }
    if (v->base.flags == RM_MONSTER_TARGET) {
        REQUIRE(rm_monster_action_v1((void *)0xfffffffc) == -1);
        REQUIRE(rm_monster_trace_v1((void *)0xfffffffc, &result) == -1);
        REQUIRE(rm_monster_trace_v1(&ray, (void *)((char *)&result + 1)) == -1);
        REQUIRE(!rm_monster_trace_v1(&ray, &result) && (result.flags & RM_TRACE_HIT) &&
                result.object == 2 && result.kind == 16 && result.normal[1] == 1 && result.fraction == .5f);
        REQUIRE(!rm_monster_hit_group(&shot, 5, 9));
        REQUIRE(rm_monster_action_state_v1(3, (void *)((char *)&state + 1)) == -1);
        REQUIRE(!rm_monster_action_state_v1(3, &state) && state.instance == 7 && state.remaining == 29);
        REQUIRE(!rm_monster_observation_v1(&obs) && obs.instance == 7);
        REQUIRE(!rm_monster_action_v1(&shot) && rm_monster_action_v1(&shot) == -1);
        REQUIRE(!rm_monster_action_v1(&cancel) && !rm_monster_action_v1(&bone) && !rm_monster_action_v1(&mat));
        REQUIRE(!rm_monster_action_v1(&zone) && rm_monster_action_v1(&zone) == -1);
        REQUIRE(!rm_monster_action_v1(&hp));
        hp.kind = RM_ACTION_TRAP_BONUS;
        hp.data.part.value = 300;
        REQUIRE(!rm_monster_action_v1(&hp));
        hp.kind = RM_ACTION_BREAK_HP;
        hp.data.part.value = 32767;
        RmMonsterActionV1 pair = {.size = sizeof pair, .version = 1, .kind = RM_ACTION_POSE_PAIR,
                                   .data.pose = {.move = 270, .weight = .25f}};
        REQUIRE(!rm_monster_action_v1(&pair) && rm_monster_action_v1(&pair) == -1);
        RmMonsterActionV1 jump = {.size = sizeof jump, .version = 1, .kind = RM_ACTION_AIR_STEP,
                                   .data.air = {.dy = -42, .probe = 64}};
        REQUIRE(!rm_monster_action_v1(&jump));
        RmMonsterPoseV1 pose = {.size = sizeof pose, .version = 1};
        REQUIRE(rm_monster_pose_v1((void *)0xfffffffc) == -1);
        REQUIRE(rm_monster_pose_v1((void *)((char *)&pose + 1)) == -1);
        REQUIRE(!rm_monster_pose_v1(&pose) && pose.flags == RM_POSE_CAMERA_V1 && pose.fov == 48);
        REQUIRE(rm_monster_pose_joint(&pose, 63) && pose.joint[63][3][2] == -41);
        REQUIRE(!rm_monster_pose_joint(&pose, 62) && !rm_monster_pose_joint(&pose, 64));
        RmMonsterCombatV1 r = {.size = sizeof r, .version = 1};
        REQUIRE(rm_monster_combat_v1((void *)0xfffffffc) == -1);
        REQUIRE(rm_monster_combat_v1((void *)((char *)&r + 1)) == -1);
        REQUIRE(!rm_monster_combat_v1(&r) && r.hits == 3 && r.accepted[4] == 256 && r.bearing == -127.5f);
        RmMonsterActionV1 guard = {.size = sizeof guard, .version = 1, .kind = RM_ACTION_REACTION_GUARD,
                                    .data.part.value = RM_GUARD_FLINCH | RM_GUARD_SECONDARY};
        REQUIRE(!rm_monster_action_v1(&guard));
        RmMonsterActionV1 joint = {.size = sizeof joint, .version = 1, .kind = RM_ACTION_GRIP_JOINT,
            .data.grip = {.rotation = {0,0,0,1}, .offset = {0,50,0}, .weight = .75f}};
        REQUIRE(!rm_monster_action_v1(&joint));
        RmMonsterActionV1 track = {.size = sizeof track, .version = 1, .kind = RM_ACTION_GRIP_TRACK,
            .data.grip_track = {42, 7.5f, -90, .5f}};
        REQUIRE(rm_monster_action_v1(&track) == -1);
        joint.data.grip.weight = 1.1f;
        REQUIRE(rm_monster_action_v1(&joint) == -1);
        joint.data.grip.weight = 1.f;
        joint.data.grip.offset[0] = 241;
        REQUIRE(rm_monster_action_v1(&joint) == -1);
        return 126;
    }
    REQUIRE(rm_monster_action_state_v1(3, &state) == -1);
    if (v->base.flags == RM_MONSTER_END) {
        REQUIRE(rm_monster_observation_v1((void *)0xfffffffc) == -1);
        REQUIRE(rm_monster_observation_v1((void *)((char *)&obs + 1)) == -1);
        obs.instance = 99;
        obs.version = 2;
        REQUIRE(rm_monster_observation_v1(&obs) == -1 && obs.instance == 99);
        obs.version = 1;
        --obs.size;
        REQUIRE(rm_monster_observation_v1(&obs) == -1 && obs.instance == 99);
        ++obs.size;
        REQUIRE(!rm_monster_observation_v1(&obs) && obs.instance == 7 && obs.previous_move == v->base.move);
        REQUIRE(obs.previous_sample == 177.5f && obs.before_seek == v->base.sample && (obs.flags & RM_OBS_LOCAL_HIT));
        REQUIRE(!rm_monster_extra_joint(&obs, 0) && rm_monster_extra_joint(&obs, 31));
        const float *p = rm_monster_extra_joint(&obs, 47);
        REQUIRE(p && p[0] == 3 && p[1] == 4);
        RmMonsterSpatialV1 s = {.distance = -1};
        REQUIRE(rm_monster_spatial_v1((void *)0xfffffffc, 4, &s) == -1 && s.distance == -1);
        REQUIRE(rm_monster_spatial_v1(p, 4, (void *)0xfffffffc) == -1);
        REQUIRE(!rm_monster_spatial_v1(p, 4, &s) && s.distance == 3 && s.pan == .6f && s.to_listener[0] == -3);
        int cut = obs.flags & RM_OBS_LIMIT;
        x->view.base.sample = obs.last = obs.joint[47][0] = 0;
        REQUIRE(rm_monster_cue_v1(178, 0) == RM_CUE_CROSSED && rm_monster_cue_v1(180, 0) == RM_CUE_NONE);
        REQUIRE(rm_monster_cue_v1(180, 4) == (cut ? RM_CUE_NONE : RM_CUE_TAIL));
        REQUIRE(__builtin_wasm_memory_grow(0, 1) != (unsigned)-1);
        REQUIRE(!rm_monster_observation_v1(&obs) && obs.joint[47][0] == 3 && obs.last == 182);
        x->control.flags = RM_CONTROL_SPEED;
        x->control.speed = 2;
        return cut ? 125 : 124;
    }
    REQUIRE(rm_monster_observation_v1(&obs) == -1 && rm_monster_cue_v1(178, 4) == RM_CUE_NONE);
    if (v->base.flags & RM_MONSTER_RETIRED) return RM_MONSTER_DEFAULT;
    if (v->base.flags & RM_MONSTER_SPAWN) {
        REQUIRE(rm_ui_panel_focus(panel, 1) && !rm_ui_panel_focus(panel - 1, 1));
        const uint8_t pixel[] = {4, 3, 2, 1};
        RmSceneVertexV1 tri[3] = {{{0, 0, 0, 1}}, {{1, 0, 0, 1}}, {{0, 1, 0, 1}}};
        REQUIRE(!rm_scene_atlas_v1(1, 1, pixel, sizeof pixel));
        REQUIRE(!rm_scene_submit_v1(RM_SCENE_ADDITIVE_V1 | RM_SCENE_TEXTURED_V1 | RM_SCENE_DEPTH_FADE_V1, tri, 3, .25f));
        const int flags = RM_SCENE_TEXTURED_V1 | RM_SCENE_ADDITIVE_V1 | RM_SCENE_DEPTH_FADE_V1;
        RmSceneVertexV1 quad[4] = {{{0, 0, 0, 1}}, {{1, 0, 0, 1}}, {{0, 1, 0, 1}}, {{1, 1, 0, 1}}};
        uint16_t idx[] = {0, 1, 2, 2, 1, 4};
        REQUIRE(rm_scene_submit_indexed_v1(flags, quad, 4, idx, 6, .5f) == -1); // last index out of range
        idx[5] = 3;
        REQUIRE(rm_scene_submit_indexed_v1(flags, 0, 4, idx, 6, .5f) == -1);
        REQUIRE(rm_scene_submit_indexed_v1(flags, quad, 0, idx, 6, .5f) == -1);
        REQUIRE(rm_scene_submit_indexed_v1(flags, quad, RM_SCENE_MAX_VERTICES_V1 + 1, idx, 6, .5f) == -1);
        REQUIRE(rm_scene_submit_indexed_v1(flags, quad, 4, 0, 6, .5f) == -1);
        REQUIRE(rm_scene_submit_indexed_v1(flags, quad, 4, idx, 0, .5f) == -1);
        REQUIRE(rm_scene_submit_indexed_v1(flags, quad, 4, idx, RM_SCENE_MAX_INDICES_V1 + 3, .5f) == -1);
        REQUIRE(rm_scene_submit_indexed_v1(flags, (void *)0xfffffffc, 4, idx, 6, .5f) == -1);
        REQUIRE(rm_scene_submit_indexed_v1(flags, (void *)((char *)quad + 1), 4, idx, 6, .5f) == -1);
        REQUIRE(rm_scene_submit_indexed_v1(flags, quad, 4, (void *)0xfffffffe, 6, .5f) == -1);
        REQUIRE(rm_scene_submit_indexed_v1(flags, quad, 4, (void *)((char *)idx + 1), 6, .5f) == -1);
        REQUIRE(rm_scene_submit_indexed_v1(flags, quad, 4, idx, -1, .5f) == -1);
        REQUIRE(rm_scene_submit_indexed_v1(flags, quad, 4, idx, 5, .5f) == -1);
        REQUIRE(rm_scene_submit_indexed_v1(flags, quad, 4, idx, 6, 0) == -1);
        REQUIRE(!rm_scene_submit_indexed_v1(flags, quad, 4, idx, 6, .5f));
        quad[3].clip[0] = 42;
        idx[5] = 0;
        REQUIRE(!rm_scene_submit_indexed_v1(flags, quad, 4, idx, 6, .75f));
        RmPcmMixConfigV1 cfg = {.base = {.size = sizeof cfg, .op = RM_PCM_SET_MIX, .actor = 7},
                               .ratio = 2, .release_s = .1f};
        REQUIRE(!rm_pcm_v1(&cfg.base));
        cfg.base.op = RM_PCM_SET_MIX_GUARDED;
        cfg.base.actor = 8;
        cfg.base.size--;
        REQUIRE(rm_pcm_v1(&cfg.base) == -1);
        cfg.base.size++;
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
