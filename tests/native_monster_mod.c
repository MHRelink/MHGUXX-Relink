// Real native consumers of the optional monster and PCM exports. Each copy
// owns the same page/instance numbers, but returns a different move.
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include "mod_native.h"
#include "mod_native_content.h"
#include "mod_native_monster.h"
#include "mod_native_pcm.h"
#include "mod_native_lookup.h"
#include <string.h>
#define SYM(name) rm_native_lookup(host, name)

static const RmHostApi *host;
static RmNativePcmV1 pcm;

// Copy only the host view actually passed (v17 = 992 B, v18 = 1016 B); never read past api->size.
static RmHostApi copy_api_view(const RmHostApi *api) {
    RmHostApi copy;
    memset(&copy, 0, sizeof copy);
    size_t n = api && api->size < sizeof copy ? (size_t)api->size : sizeof copy;
    if (api && n) memcpy(&copy, api, n);
    return copy;
}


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
    if (view->base.move == 226) {
        RmNativeMonsterWorldV1 get = (RmNativeMonsterWorldV1)SYM("rm_native_monster_world_v1");
        RmNativeMonsterActionV1 send = (RmNativeMonsterActionV1)SYM("rm_native_monster_action_v1");
        RmMonsterWorldV1 w = {.size = sizeof w, .version = 1};
        if (!get || !send || get(host, view, &w) || w.events[0].source_row != 26 ||
            view->signals != (RM_HUNTER_SOLO | RM_HUNTER_REACTION_READY)) return 0;
        RmMonsterActionV1 a = {.size = sizeof a, .version = 1, .kind = RM_ACTION_REACTION_TRACK,
                               .data.grip_track = {190, NAN, 0, 1}};
        if (!send(host, view, &a)) return 0;
        a.data.grip_track.sample = 12.5f;
        if (send(host, view, &a) || !send(host, view, &a)) return 0;
        a.kind = RM_ACTION_GRIP_TRACK;
        if (!send(host, view, &a)) return 0;
        a = (RmMonsterActionV1){.size = sizeof a, .version = 1, .kind = RM_ACTION_GRIP_JOINT,
                                 .slot = 4, .data.grip = {.rotation={0,0,0,1}, .weight=1}};
        return send(host, view, &a) == -1 ? 123 : 0;
    }
    if (view->base.move == 225) {
        RmNativeMonsterActionV1 send = (RmNativeMonsterActionV1)SYM("rm_native_monster_action_v1");
        if (!send) return 0;
        RmMonsterActionV1 a = {.size = sizeof a, .version = 1, .kind = RM_ACTION_TARGET,
                               .data.target = {RM_TARGET_PALICO, 1}};
        if (view->base.flags == RM_MONSTER_REPLICA) {
            RmNativeMonsterWorldV1 get = (RmNativeMonsterWorldV1)SYM("rm_native_monster_world_v1");
            RmMonsterWorldV1 world = {.size = sizeof world, .version = 1};
            if (!get || get(host, view, &world)) return 0;
            RmMonsterContactV1 e = world.events[0];
            return e.kind == RM_EVENT_REPLICA && e.slot == 5 && e.phase == 3 && e.state == 81 &&
                send(host, view, &a) == -1 ? 124 : 0;
        }
        if (send(host, view, &a)) return 0;
        a = (RmMonsterActionV1){.size = sizeof a, .version = 1, .kind = RM_ACTION_FOLLOW, .slot = 3,
                                 .data.follow = {57, 8, 9, 255, 2}};
        if (send(host, view, &a)) return 0;
        a = (RmMonsterActionV1){.size = sizeof a, .version = 1, .kind = RM_ACTION_ATTACK, .slot = 32,
                                 .data.attack = {.flags = RM_ACTION_JOINT, .radius = 10, .frames = 8, .joint = 17}};
        if (!send(host, view, &a)) return 0;
        a.slot = 31;
        if (send(host, view, &a)) return 0;
        a = (RmMonsterActionV1){.size = sizeof a, .version = 1, .kind = RM_ACTION_AILMENT,
                                 .slot = RM_AILMENT_PARALYSIS, .data.ailment = {0, 50, 130}};
        if (send(host, view, &a)) return 0;
        a = (RmMonsterActionV1){.size = sizeof a, .version = 1, .kind = RM_ACTION_STAGE_BREAK, .slot = 3,
                                 .data.stage = {100}};
        if (!send(host, view, &a)) return 0;
        a.data.stage.map = 71;
        if (send(host, view, &a)) return 0;
        a = (RmMonsterActionV1){.size = sizeof a, .version = 1, .kind = RM_ACTION_HURT_BONE, .slot = 17,
                                 .data.bone = {.scale = {2, 1, 1}}};
        if (send(host, view, &a)) return 0;
        a.kind = RM_ACTION_BONE;
        if (!send(host, view, &a)) return 0;
        a = (RmMonsterActionV1){.size = sizeof a, .version = 1, .kind = RM_ACTION_SYNC, .slot = 255,
                                 .data.sync = {3, 81}};
        if (send(host, view, &a)) return 0;
        a = (RmMonsterActionV1){.size = sizeof a, .version = 1, .kind = RM_ACTION_REINFORCE,
                                 .data.reinforce = {4119, 2, 4}};
        if (!send(host, view, &a)) return 0;
        a.data.reinforce.limit = 2;
        if (send(host, view, &a)) return 0;
        a = (RmMonsterActionV1){.size = sizeof a, .version = 1, .kind = RM_ACTION_RELOCATE, .slot = 3,
                                 .data.relocate = {57, 8, 9, 13}};
        if (!send(host, view, &a)) return 0;
        a.data.relocate.area = 4;
        if (send(host, view, &a)) return 0;
        a = (RmMonsterActionV1){.size = sizeof a, .version = 1, .kind = RM_ACTION_WITHDRAW, .slot = 1,
                                 .data.withdraw = {4119, 42, 3}};
        return send(host, view, &a) ? 0 : 125;
    }
    if (view->base.move == 224) {
        RmNativeMonsterWorldV1 get = (RmNativeMonsterWorldV1)SYM("rm_native_monster_world_v1");
        RmNativeMonsterActionV1 send = (RmNativeMonsterActionV1)SYM("rm_native_monster_action_v1");
        RmMonsterWorldV1 world = {.size = sizeof world, .version = 1};
        RmMonsterViewV2 copy = *view;
        if (!get || !send || !get(host, &copy, &world) || get(host, view, &world) || world.events[0].amount != 75 ||
            world.roster[0].revision != 9) return 0;
        RmMonsterActionV1 a = {.size = sizeof a, .version = 1, .kind = RM_ACTION_FLIGHT,
                               .data.flight = {RM_FLIGHT_MOVE, {0, NAN, 0}, 7, 1}};
        if (!send(host, view, &a)) return 0;
        a.data.flight.velocity[1] = -24;
        if (send(host, view, &a) || !send(host, view, &a)) return 0;
        a.kind = RM_ACTION_TARGET;
        a.data.target.mode = RM_TARGET_LOCK;
        a.data.target.hunter = 2;
        if (send(host, view, &a)) return 0;
        a = (RmMonsterActionV1){.size = sizeof a, .version = 1, .kind = RM_ACTION_CAMERA,
                                 .data.camera = {NAN, 32, 60, 150}};
        if (!send(host, view, &a)) return 0;
        a.data.camera.weight = .5f;
        if (send(host, view, &a) || !(world.flags & RM_WORLD_EXTENDED_MOVES)) return 0;
        a = (RmMonsterActionV1){.size = sizeof a, .version = 1, .kind = RM_ACTION_POSE_PAIR,
                                 .data.pose = {.move = 4096, .weight = .5f}};
        if (!send(host, view, &a)) return 0;
        a.data.pose.move = 4095;
        if (send(host, view, &a)) return 0;
        a = (RmMonsterActionV1){.size = sizeof a, .version = 1, .kind = RM_ACTION_GRIP_TRACK,
                                 .data.grip_track = {42, NAN, -90, .5f}};
        if (!send(host, view, &a)) return 0;
        a.data.grip_track.sample = 7.5f;
        a.data.grip_track.yaw = INFINITY;
        if (!send(host, view, &a)) return 0;
        a.data.grip_track.yaw = -90;
        a.data.grip_track.weight = NAN;
        if (!send(host, view, &a)) return 0;
        a.data.grip_track.weight = .5f;
        if (send(host, view, &a) || !send(host, view, &a)) return 0;
        a = (RmMonsterActionV1){.size = sizeof a, .version = 1, .kind = RM_ACTION_GRIP_JOINT,
                                 .slot = 4, .data.grip = {.rotation={0,0,0,1}, .weight=1}};
        return send(host, view, &a) == -1 ? 127 : 0;
    }
    if (view->base.move == 223) {
        RmNativeMonsterActionV1 send = (RmNativeMonsterActionV1)SYM("rm_native_monster_action_v1");
        RmNativeMonsterActionStateV1 get = (RmNativeMonsterActionStateV1)SYM("rm_native_monster_action_state_v1");
        RmNativeMonsterTraceV1 trace = (RmNativeMonsterTraceV1)SYM("rm_native_monster_trace_v1");
        RmMonsterTraceV1 q = {.size = sizeof q, .version = 1, .start = {0,10,0}, .end = {0,-10,0}};
        RmMonsterTraceResultV1 result = {.size = sizeof result, .version = 1, .flags = 99};
        RmMonsterActionStateV1 s = {.size = sizeof s, .version = 1};
        RmMonsterActionV1 a = {.size = sizeof a, .version = 1, .kind = RM_ACTION_ATTACK,
                                .data.attack = {.radius = 5, .frames = 3, .row = 7}};
        RmHostApi copy = copy_api_view(host);
        RmMonsterViewV2 other = *view;
        if (!send || !get || !send(&copy, view, &a) || !send(host, &other, &a) ||
            !get(host, &other, 1, &s) || !get(&copy, view, 1, &s) ||
            !get(host, view, RM_ACTION_SLOTS, &s)) return 0;
        if (!trace || !trace(&copy, view, &q, &result) || !trace(host, &other, &q, &result)) return 0;
        RmNativeMonsterPoseV1 pose = (RmNativeMonsterPoseV1)SYM("rm_native_monster_pose_v1");
        RmMonsterPoseV1 p = {.size = sizeof p, .version = 1, .instance = 0};
        if (!pose || !pose(&copy, view, &p) || !pose(host, &other, &p)) return 0;
        RmNativeMonsterCombatV1 combat = (RmNativeMonsterCombatV1)SYM("rm_native_monster_combat_v1");
        RmMonsterCombatV1 r = {.size = sizeof r, .version = 1, .last_part = 99};
        if (!combat || !combat(&copy, view, &r) || !combat(host, &other, &r)) return 0;
        if (view->base.flags & RM_MONSTER_SLAIN) {
            return !pose(host, view, &p) && rm_monster_pose_joint(&p, 63) &&
                   p.joint[63][3][2] == -56 && combat(host, view, &r) && send(host, view, &a) ? 14 : 0;
        }
        if (get(host, view, 1, &s))
            return send(host, view, &a) && trace(host, view, &q, &result) && combat(host, view, &r) &&
                   pose(host, view, &p) ? 12 : 0;
        p.size--;
        if (!pose(host, view, &p) || p.instance) return 0;
        p.size++; p.version++;
        if (!pose(host, view, &p) || p.instance) return 0;
        p.version--;
        if (pose(host, view, &p) || p.instance != view->base.instance || p.flags ||
            !rm_monster_pose_joint(&p, 63) || rm_monster_pose_joint(&p, 64) || p.joint[63][3][2] != -41) return 0;
        p.joint[63][3][2] = 0;
        if (pose(host, view, &p) || p.joint[63][3][2] != -41) return 0;
        r.version++;
        if (!combat(host, view, &r) || r.last_part != 99) return 0;
        r.version--;
        r.size--;
        if (!combat(host, view, &r) || r.last_part != 99) return 0;
        r.size++;
        if (combat(host, view, &r) || r.last_part != 6 || r.accepted[6] != 137 || r.hits != 2) return 0;
        r.hits = 0;
        if (combat(host, view, &r) || r.hits != 2) return 0;
        q.radius = NAN;
        if (!trace(host, view, &q, &result)) return 0;
        q.radius = 2049;
        if (!trace(host, view, &q, &result)) return 0;
        q.radius = 0;
        q.version = 0;
        if (!trace(host, view, &q, &result)) return 0;
        q.version = 1;
        result.size--;
        if (!trace(host, view, &q, &result)) return 0;
        result.size++;
        for (q.mask = 2; q.mask; --q.mask)
            if (!trace(host, view, &q, &result) || result.flags != 99) return 0;
        if (trace(host, view, &q, &result) || result.flags != (RM_TRACE_HIT | RM_TRACE_NORMAL | RM_TRACE_SURFACE) ||
            result.kind != 16 || result.object != 2 || result.normal[1] != 1 || result.fraction != .5f) return 0;
        q.radius = 1;
        for (int i = 0; i < 3; ++i) if (trace(host, view, &q, &result)) return 0;
        if (!trace(host, view, &q, &result)) return 0; // one unit left
        q.end[1] = q.start[1];
        if (trace(host, view, &q, &result) || !trace(host, view, &q, &result)) return 0;
        if (s.status != RM_ACTION_ACTIVE || s.remaining != 8) return 0;
        s = (RmMonsterActionStateV1){.size = sizeof s, .version = 1};
        if (get(host, view, RM_ACTION_SLOTS - 1, &s)) return 0;
        a.version++;
        if (!send(host, view, &a)) return 0;
        a.version--;
        a.data.attack.radius = NAN;
        if (!send(host, view, &a)) return 0;
        a.data.attack.radius = 10;
        a.data.attack.flags = 1u << 24;
        if (!send(host, view, &a)) return 0;
        a.data.attack.flags = RM_ACTION_CLIP_TERRAIN;
        if (!rm_monster_hit_group(&a, 256, 0) || !rm_monster_hit_group(&a, 1, 256) ||
            rm_monster_hit_group(&a, 255, 7)) return 0;
        if (send(host, view, &a) || !send(host, view, &a)) return 0;
        a.slot = 1;
        if (!send(host, view, &a)) return 0;
        a.kind = RM_ACTION_RESHAPE;
        if (!send(host, view, &a) || !rm_monster_hit_group(&a, 1, 1)) return 0;
        a.data.attack.flags = 0;
        if (send(host, view, &a)) return 0;
        a.kind = RM_ACTION_CANCEL;
        if (!send(host, view, &a)) return 0;
        a = (RmMonsterActionV1){.size = sizeof a, .version = 1, .kind = RM_ACTION_BONE,
                                 .data.bone.scale = {1, 1, 1}};
        for (a.slot = 0; a.slot < RM_ACTION_LIMIT - 2; a.slot++)
            if (send(host, view, &a)) return 0;
        return send(host, view, &a) ? 13 : 0;
    }
    if (view->base.move == 222) {
        RmNativeMonsterObservationV1 read_obs = (RmNativeMonsterObservationV1)SYM("rm_native_monster_observation_v1");
        RmMonsterObservationV1 obs = {.size = sizeof obs, .version = 1};
        RmHostApi copy = copy_api_view(host);
        RmMonsterViewV2 other = *view;
        if (!read_obs || !read_obs(&copy, view, &obs) || !read_obs(host, &other, &obs)) return 0;
        obs.size--;
        if (!read_obs(host, view, &obs)) return 0;
        obs.size++;
        obs.version = 2;
        if (!read_obs(host, view, &obs) || obs.instance) return 0;
        obs.version = 1;
        if (read_obs(host, view, &obs)) return 10; // plain V2 call
        const float *joint = rm_monster_extra_joint(&obs, 47);
        return joint && joint[2] == 59.f && obs.instance == view->base.instance ? 11 : 0;
    }
    out->flags = RM_CONTROL_TURN;
    out->turn_degrees = view->joint[0][0];
    return think(&view->base);
}
#endif

RM_NATIVE_EXPORT int rmod_init(const RmHostApi *api) {
    host = api;
    const char *needs[] = {"rm_native_pcm_v1", "rm_native_register_monsters_v2", "rm_native_absent"};
    if (rm_native_missing_export(api, needs, 2) || rm_native_missing_export(api, needs, 3) != needs[2] ||
        SYM("rmod_init") || SYM("") || rm_native_lookup(NULL, needs[0])) return -1;
    RmHostApi partial = {.version = 17, .size = offsetof(RmHostApi, asset_read)};
    if (rm_native_lookup(&partial, needs[0])) return -1;
    pcm = (RmNativePcmV1)SYM("rm_native_pcm_v1");
    RmNativeRegisterMonstersV1 v1 = (RmNativeRegisterMonstersV1)SYM("rm_native_register_monsters_v1");
    RmNativeRegisterMonstersV2 v2 = (RmNativeRegisterMonstersV2)SYM("rm_native_register_monsters_v2");
    if (!pcm || !v1 || !v2) return -1;
    RmHostApi copy = copy_api_view(api);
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
