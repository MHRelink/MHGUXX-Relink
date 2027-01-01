#ifndef MOD_NATIVE_MONSTER_H
#define MOD_NATIVE_MONSTER_H
#include <stddef.h>
#ifndef __wasm__
#include <math.h>
#endif
#include "mod_native_content.h"

// Optional controller.actions extension to a registered V2 think callback.
// Positions are GU world coordinates unless noted. Time is in scene frames.
enum {
    RM_ACTION_LAUNCH = 1,   // start, velocity, gravity (acceleration on Y)
    RM_ACTION_ATTACK = 2,   // start..end, equal endpoints make a sphere
    RM_ACTION_RESHAPE = 3,  // update an ATTACK in place, frames=0 keeps its deadline
    RM_ACTION_CANCEL = 4,
    RM_ACTION_BONE = 5,     // slot = logical joint, draw and JOINT attacks, one tick
    RM_ACTION_MATERIAL = 6, // slot = model material index, one tick
    RM_ACTION_HIT_ZONE = 7, // slot = hitzone, part.value = alternate DTT row (0..7)
    RM_ACTION_BREAK_HP = 8, // slot = part, part.value = remaining independent break HP (1..32767)
    RM_ACTION_TRAP_BONUS = 9, // slot 0, part.value = extra frames (1..7200) on new encounter pitfall/shock curve use
    RM_ACTION_THREAT = 10, // slot = hunter
    RM_ACTION_VITALS = 11, // slot 0; zero hp/rates leave them unchanged
    RM_ACTION_PART = 12,   // slot = part; positive remaining counters
    RM_ACTION_ZONE = 13,   // slot = part; row in controller.zones
    RM_ACTION_AILMENT = 14,// slot 0: timed restraint; 1..5: buildup; 6: cure poison; 7..8: flash/trap
    RM_ACTION_IMPACT = 15, // slot 0; next tick's confirmed contacts
    RM_ACTION_FOLLOW = 16, // slot = GU roster slot; one tick, joint 255 = root
    RM_ACTION_STAGE_BREAK = 17, // slot = destructible ID on the active map and area
    RM_ACTION_HURT_BONE = 18, // BONE plus GU's body volume pass, one tick
    RM_ACTION_CAMERA = 19, // slot 0; local ordinary quest orbit, one tick
    RM_ACTION_SYNC = 20, // slot 0..15 for a live projectile, 255 for state only
    RM_ACTION_REINFORCE = 21, // slot 0; one dormant small monster in the current area, offline solo
    RM_ACTION_RELOCATE = 22, // roster slot; request a native route, offline solo
    RM_ACTION_WITHDRAW = 23, // roster slot; own summoned small monster only, offline solo
    RM_ACTION_FLIGHT = 24, // slot 0; velocity in world units per scene frame
    RM_ACTION_PROBE = 25,  // slot 0; read the result at the next tick
    RM_ACTION_TARGET = 26, // slot 0; persistent until cleared or target leaves
    RM_ACTION_POSE_PAIR = 27, // slot 0, add a synchronized secondary pose on movement entry
    RM_ACTION_AIR_STEP = 28, // slot 0, renew each tick of a terrain-aware jump
    RM_ACTION_REACTION_GUARD = 29, // slot 0, one tick of part reaction protection
    RM_ACTION_GRIP_JOINT = 30, // logical hunter body joint 0..19, confirmed solo hold only
    RM_ACTION_GRIP_TRACK = 31, // slot 0, sample one controller grip track instead of individual joints
    RM_ACTION_REACTION_TRACK = 32, // slot 0, grip_track payload, hunter-relative yaw (in-place, solo only)
    RM_ACTION_SLOTS = 32,
    RM_ACTION_LIMIT = 64
};
enum {
    RM_ACTION_OVERRIDE = 1, // replace the live HDE power and reaction
    RM_ACTION_PIERCE = 2,  // keep flying after a receiver contact
    RM_ACTION_IGNORE_TERRAIN = 4,
    RM_ACTION_CLIP_TERRAIN = 8, // ATTACK: clip its center line on creation and each reshape
    RM_ACTION_JOINT = 16, // ATTACK/RESHAPE: local endpoints, world radius
    RM_ACTION_GROUP_SHIFT = 8, RM_ACTION_GROUP_MASK = 0xff00,
    RM_ACTION_PRIORITY_SHIFT = 16, RM_ACTION_PRIORITY_MASK = 0xff0000
};
enum {
    RM_MATERIAL_COLOR = 1, RM_MATERIAL_LIGHT = 2,
    RM_MATERIAL_BASE_MAP = 4, RM_MATERIAL_NORMAL_MAP = 8, RM_MATERIAL_SPECULAR_MAP = 16
};
enum {
    RM_ACTION_IDLE, RM_ACTION_ACTIVE, RM_ACTION_HIT, RM_ACTION_TERRAIN,
    RM_ACTION_EXPIRED, RM_ACTION_CANCELLED, RM_ACTION_REJECTED
};
enum { RM_FLIGHT_TAKEOFF = 1, RM_FLIGHT_MOVE, RM_FLIGHT_HOVER, RM_FLIGHT_LAND };
enum { RM_TARGET_AUTO, RM_TARGET_LOCK, RM_TARGET_CLEAR, RM_TARGET_PALICO };
enum { RM_AILMENT_TIMER, RM_AILMENT_POISON, RM_AILMENT_SLEEP, RM_AILMENT_PARALYSIS, RM_AILMENT_STUN, RM_AILMENT_EXHAUST,
       RM_AILMENT_CURE_POISON, RM_AILMENT_FLASH, RM_AILMENT_TRAP };
enum { RM_WORLD_FLYING = 1, RM_WORLD_BLOCKED = 2, RM_WORLD_FLOOR = 4,
       RM_WORLD_PROBED = 8, RM_WORLD_HIT = 16, RM_WORLD_PROBE_FLOOR = 32, RM_WORLD_STAGE_TRIGGERED = 64, RM_WORLD_SYNC = 128,
       RM_WORLD_REINFORCE_QUEUED = 256, RM_WORLD_RELOCATE_REQUESTED = 512, RM_WORLD_WITHDRAW_REQUESTED = 1024,
       RM_WORLD_EXTENDED_MOVES = 2048 };
enum { RM_EVENT_DAMAGE = 1, RM_EVENT_HUNTER_HIT, RM_EVENT_PROJECTILE_HIT, RM_EVENT_SETTLEMENT, RM_EVENT_REPLICA };
enum { RM_WORLD_ROSTER = 10, RM_WORLD_EVENTS = 16 };

typedef struct RmMonsterMemberV1 {
    uint32_t species, set_id, revision, slot, area, hp, max_hp, action, local;
    float position[3];
} RmMonsterMemberV1;
typedef struct RmMonsterContactV1 {
    uint32_t kind, hunter;
    union { uint32_t part, slot; }; // slot, phase, state only for RM_EVENT_REPLICA
    uint32_t amount;
    // With reaction_frames, PROJECTILE_HIT carries the controller HDE row
    // in source_row. Other controllers keep the original hitzone of 255.
    union { uint32_t hitzone, source_row; };
    union { uint32_t serial, phase; };
    union { uint32_t reaction, state; };
    float position[3]; // damage: GU contact; outgoing hit: hunter root
} RmMonsterContactV1;
typedef struct RmMonsterWorldV1 {
    uint32_t size, version, instance, flags, set_id, revision, target, hunters;
    uint32_t airborne, detected, terrain, count, event_count, dropped, ailments;
    uint32_t palicos, target_kind; // 0 absent, 1 hunter, 2 Palico; target is the roster index
    float ground, floor, probe_floor, point[3], hunter[4][3];
    RmMonsterMemberV1 roster[RM_WORLD_ROSTER];
    RmMonsterContactV1 events[RM_WORLD_EVENTS];
    float palico[4][3];
    int32_t buildup[5], threshold[5]; // index = RM_AILMENT_* - 1
    float poison_elapsed, ailment_frames;
} RmMonsterWorldV1;
typedef int (*RmNativeMonsterWorldV1)(const struct RmHostApi *, const RmMonsterViewV2 *, RmMonsterWorldV1 *);

typedef struct RmMonsterActionV1 {
    uint32_t size, version, kind, slot;
    union {
        struct {
            uint32_t flags, row, power, reaction;
            float start[3], end[3], velocity[3], radius, frames;
            union { float gravity; uint32_t joint; };
        } attack;
        struct {
            // Animated local axes. Rotation in radians, applied X, Y, Z.
            float offset[3], rotation[3], scale[3];
        } bone;
        struct {
            uint32_t flags;
            float color[4], light[3]; // RGBA, diffuse light RGB
            uint32_t source; // borrow selected maps from this material on the same model
        } material;
        struct { uint32_t mode; float velocity[3], radius; uint32_t relative; } flight;
        struct { float weight, height, fov, radius; } camera;
        struct { float start[3], end[3]; } probe;
        struct { uint32_t mode, hunter; } target;
        struct { int32_t delta; } threat;
        struct { uint32_t hp; float attack, defense; uint32_t min_hp; } vitals; // renew only min_hp each tick
        struct {
            union { uint32_t value, stagger; };
            uint32_t durability;
        } part;
        struct { uint32_t row; } zone;
        struct { uint32_t frames, buildup, threshold; } ailment;
        struct { uint32_t stun, thunder, reaction; } impact; // reaction 256 = preserve
        struct { uint32_t species, set_id, revision, joint, mirror_hp; } follow; // 1: ratio; 2: ratio + nonlethal damage relay
        struct { uint32_t map; } stage;
        struct { uint32_t phase, state; } sync;
        struct { uint32_t species, set_type, limit; } reinforce;
        struct { uint32_t species, set_id, revision, area; } relocate;
        struct { uint32_t species, set_id, revision; } withdraw;
        struct {
            uint32_t move; // controller move ID, never a raw LMT clip or action slot
            float weight; // secondary contribution in [0,1]
        } pose;
        struct {
            float dy;     // finite world-space displacement, max 192 per scene frame
            float probe;  // -1 disables contact until descent, else 0..512 GU units
        } air;
        struct {
            // XYZW quaternion. Root (slot 0) uses world axes and a world
            // offset from the hunter. Other joints use local rotations only.
            float rotation[4], offset[3], weight;
        } grip;
        struct {
            uint32_t track; // controller.grip_tracks ID, 0..65535
            float sample;   // fractional frame in the track, 0..65535
            float yaw;      // root heading in world degrees, -360..360
            float weight;   // contribution to the current GU pose, (0,1]
        } grip_track;
    } data;
} RmMonsterActionV1;

// Opt in on LAUNCH or ATTACK. Zero group = independent GU hit history.
// Same nonzero group within one move shares a GU serial per continuous attack.
// Higher priorities are tested first for this actor. RESHAPE retains both.
// Hosts before rm_native_monster_trace_v1 reject the new flag bits.
static inline int rm_monster_hit_group(RmMonsterActionV1 *cmd, uint32_t group, uint32_t priority) {
    if (!cmd || (cmd->kind != RM_ACTION_ATTACK && cmd->kind != RM_ACTION_LAUNCH) ||
        group > 255 || priority > 255) return -1;
    cmd->data.attack.flags = (cmd->data.attack.flags & ~(RM_ACTION_GROUP_MASK | RM_ACTION_PRIORITY_MASK)) |
                             (group << RM_ACTION_GROUP_SHIFT) | (priority << RM_ACTION_PRIORITY_SHIFT);
    return 0;
}

typedef struct RmMonsterActionStateV1 {
    uint32_t size, version, instance, kind, slot, status, contact; // 255 = no receiver
    float start[3], end[3], remaining;
} RmMonsterActionStateV1;

// Resolve rm_native_monster_action_v1 and rm_native_monster_action_state_v1
// by name. Initialize size and version=1 on both inputs and outputs.
// Zero means queued / copied. -1 leaves the queue or destination untouched.
typedef int (*RmNativeMonsterActionV1)(const struct RmHostApi *, const RmMonsterViewV2 *,
                                      const RmMonsterActionV1 *);
typedef int (*RmNativeMonsterActionStateV1)(const struct RmHostApi *, const RmMonsterViewV2 *,
                                           uint32_t slot, RmMonsterActionStateV1 *);

// Optional rm_native_monster_combat_v1. Requires controller.combat and
// controller.actions. Credits since the last callback are per accepted GU
// contact, before HP settlement. Multiple reads within a callback agree.
enum {
    RM_COMBAT_REACTION = 1, RM_COMBAT_GUARDED = 2,
    RM_GUARD_FLINCH = 1, RM_GUARD_SECONDARY = 2 // REACTION_GUARD part.value bits
};
typedef struct RmMonsterCombatV1 {
    uint32_t size, version, instance, flags;
    uint32_t accepted[8], hits, last_part; // saturating totals, last_part=255 if empty
    uint32_t reaction, part, secondary; // latest nonzero GU request, even if guarded
    float bearing; // relative GU reaction yaw in degrees, valid with RM_COMBAT_REACTION
} RmMonsterCombatV1;
typedef int (*RmNativeMonsterCombatV1)(const struct RmHostApi *, const RmMonsterViewV2 *,
                                      RmMonsterCombatV1 *);

// Optional rm_native_monster_pose_v1. Available in the active V2 callback
// for controllers declaring actions and a nonempty pose_joints list.
// Each entry is four float3 columns: X, Y, Z, world origin. Preserve axis
// lengths for local offsets. This is the simulation pose, before draw edits.
#define RM_POSE_JOINTS_V1 64
#define RM_POSE_CAMERA_V1 1u
typedef struct RmMonsterPoseV1 {
    uint32_t size, version, instance, flags;
    uint32_t joint_count, joint_mask[2];
    float far_z, near_z, aspect, fov; // vertical degrees
    float eye[3], up[3], target[3];  // camera fields require RM_POSE_CAMERA_V1
    float joint[RM_POSE_JOINTS_V1][4][3];
} RmMonsterPoseV1;
typedef int (*RmNativeMonsterPoseV1)(const struct RmHostApi *, const RmMonsterViewV2 *,
                                    RmMonsterPoseV1 *);
static inline const float (*rm_monster_pose_joint(const RmMonsterPoseV1 *p, uint32_t index))[3] {
    if (!p || p->size != sizeof *p || p->version != 1 || index >= RM_POSE_JOINTS_V1 ||
        index >= p->joint_count || !(p->joint_mask[index / 32] & (1u << (index % 32)))) return NULL;
    return p->joint[index];
}

// Optional rm_native_monster_trace_v1. Synchronous, read-only, scoped to
// controller.actions and the active area. Does not consume an attack slot.
// radius=0: segment. Positive radius: sphere sweep, or overlap if start=end.
// layers=0 selects the ordinary GU projectile layers. mask=0 is unfiltered.
// Per callback: rays and overlaps cost 1 unit each, moving spheres cost 4.
typedef struct RmMonsterTraceV1 {
    uint32_t size, version, layers, mask;
    float start[3], end[3], radius;
} RmMonsterTraceV1;
enum {
    RM_TRACE_HIT = 1, RM_TRACE_INITIAL = 2, RM_TRACE_NORMAL = 4, RM_TRACE_SURFACE = 8,
    RM_TRACE_DEFAULT_LAYERS = 2 | 16 | 32, RM_TRACE_BUDGET = 16
};
typedef struct RmMonsterTraceResultV1 {
    uint32_t size, version, flags, kind, object;
    float position[3]; // center on the requested path, or end on a miss
    float point[3];    // terrain point, kind and object require RM_TRACE_SURFACE
    float normal[3];   // unit vector when RM_TRACE_NORMAL is set
    float distance, fraction;
} RmMonsterTraceResultV1;
// Initialize size and version=1 on both values. Returns 0 for hit or miss,
// -1 on error (including budget exhaustion); the previous result is preserved.
typedef int (*RmNativeMonsterTraceV1)(const struct RmHostApi *, const RmMonsterViewV2 *,
                                     const RmMonsterTraceV1 *, RmMonsterTraceResultV1 *);

// Optional rm_native_monster_observation_v1. During this mod's V2 think
// callback pass the original api and view, plus a caller-owned output with
// size and version initialized. Returns 0 on success, -1 without writing on
// failure. No guest pointers and no control outputs. Unavailable on stop-only
// callbacks or if controller.observations was omitted.
enum {
    RM_OBS_PREVIOUS = 1,       // previous_* belongs to the same instance and area
    RM_OBS_MOTION_END = 2,     // GU's terminal flag, not a graph cut
    RM_OBS_LIMIT = 4,          // reached declared end (can coexist with MOTION_END)
    RM_OBS_REPLACED = 8,       // new entry without a preceding END
    RM_OBS_LOOP = 16,          // sustain rewound to the hold segment
    RM_OBS_RELEASE = 32,       // jumped to the recovery segment
    RM_OBS_REWIND = 64,        // unexpected backward sample in the same move
    RM_OBS_LISTENER = 128,     // local quest hunter in this area, independent of AI target
    RM_OBS_CAMERA = 256,       // world eye and unit forward/right axes
    RM_OBS_LOCAL_HIT = 512,    // confirmed contact with that local hunter, not necessarily HP loss
    RM_OBS_POSE_ENTRY = 1024   // first tick of a pose selected by the preceding control reply
};
#define RM_OBS_EXTRA_JOINTS 48

typedef struct RmMonsterObservationV1 {
    uint32_t size, version, instance, flags;
    uint32_t previous_move, previous_clip, previous_flags;
    float previous_sample, before_seek; // before_seek is the GU sample prior to a controlled seek
    float first, last, end_exclusive;    // bound LMT range and first excluded graph sample
    float listener[3];                  // local hunter root in GU units, add ear height as needed
    float eye[3], forward[3], right[3];  // camera position and orientation for panning
    uint32_t joint_count, joint_mask[2];
    float joint[RM_OBS_EXTRA_JOINTS][3]; // observations.joints order, independent of V2 watch_joints
} RmMonsterObservationV1;

typedef int (*RmNativeMonsterObservationV1)(const struct RmHostApi *, const RmMonsterViewV2 *,
                                            RmMonsterObservationV1 *);

static inline const float *rm_monster_extra_joint(const RmMonsterObservationV1 *obs, uint32_t index) {
    if (!obs || obs->size != sizeof *obs || obs->version != 1 || index >= RM_OBS_EXTRA_JOINTS ||
        index >= obs->joint_count || !(obs->joint_mask[index / 32] & (1u << (index % 32)))) return NULL;
    return obs->joint[index];
}

typedef struct RmMonsterSpatialV1 {
    float to_listener[3];        // world vector from source to listener
    float distance;              // GU units
    float pan, azimuth;          // -1..+1 right-positive, signed degrees from camera forward
} RmMonsterSpatialV1;

enum { RM_CUE_NONE, RM_CUE_CROSSED, RM_CUE_TAIL };

// Freestanding WASM clients use the matching imports in rmod_wasm.h.
// Both script backends run the calculations against the host's original values.
#ifndef __wasm__
// Attenuate from the local hunter, pan from the camera. Camera alone uses
// the eye for both. Without a camera the mix stays centered. The mod still
// owns its gain curves, directional lobes, occlusion and PCM routing.
static inline int rm_monster_spatial_v1(const RmMonsterObservationV1 *obs, const float source[3],
                                        float ear_height, RmMonsterSpatialV1 *out) {
    if (!obs || obs->size != sizeof *obs || obs->version != 1 || !source || !out ||
        !(obs->flags & (RM_OBS_LISTENER | RM_OBS_CAMERA)) || !isfinite(ear_height)) return -1;
    RmMonsterSpatialV1 result = {{0, 0, 0}, 0, 0, 0};
    const float *ear = (obs->flags & RM_OBS_LISTENER) ? obs->listener : obs->eye;
    float squared = 0.f;
    for (int i = 0; i < 3; ++i) {
        float d = ear[i] - source[i];
        if (i == 1 && (obs->flags & RM_OBS_LISTENER)) d += ear_height;
        result.to_listener[i] = d;
        squared += d * d;
    }
    if (!isfinite(squared)) return -1;
    result.distance = sqrtf(squared);
    if (obs->flags & RM_OBS_CAMERA) {
        float side = 0.f, forward = 0.f, range = 0.f;
        for (int i = 0; i < 3; ++i) {
            float ray = source[i] - obs->eye[i];
            side += ray * obs->right[i];
            forward += ray * obs->forward[i];
            range += ray * ray;
        }
        if (!isfinite(range) || !isfinite(side) || !isfinite(forward)) return -1;
        if (range > 0.f) {
            result.pan = fminf(1.f, fmaxf(-1.f, side / sqrtf(range)));
            if (side != 0.f || forward != 0.f) result.azimuth = atan2f(side, forward) * 57.295779513f;
        }
    }
    *out = result;
    return 0;
}

// Classify an authored cue, never an attack or a state change. Use tail=0 for
// sustained starts. An optional [0,8] sample tolerance covers one-shot sounds
// clipped by an early native END. Repeated END, interrupted entries, seeks and
// area changes must not flush an unplayed part of the previous timeline.
static inline int rm_monster_cue_v1(const RmMonsterFrameV1 *f, const RmMonsterObservationV1 *obs,
                                    float at, float tail) {
    if (!f || f->size != sizeof *f || f->version != 1 || !f->instance || !isfinite(f->sample) ||
        !obs || obs->size != sizeof *obs || obs->version != 1 || obs->instance != f->instance ||
        !(at >= obs->first && at < obs->end_exclusive && at <= obs->last) ||
        (f->flags & (RM_MONSTER_RETIRED | RM_MONSTER_SUSPEND | RM_MONSTER_AREA_CHANGED))) return RM_CUE_NONE;
    if ((f->flags & RM_MONSTER_SEEK) || (obs->flags & RM_OBS_REWIND))
        return at == f->sample ? RM_CUE_CROSSED : RM_CUE_NONE;
    if ((f->flags & RM_MONSTER_ENTRY) || (obs->flags & RM_OBS_POSE_ENTRY))
        return at <= f->sample ? RM_CUE_CROSSED : RM_CUE_NONE;
    if (!(obs->flags & RM_OBS_PREVIOUS) || obs->previous_move != f->move || obs->previous_clip != f->clip ||
        (obs->previous_flags & RM_MONSTER_END) || !(obs->previous_sample < at)) return RM_CUE_NONE;
    if (at <= f->sample) return RM_CUE_CROSSED;
    if ((obs->flags & RM_OBS_MOTION_END) && !(obs->flags & RM_OBS_LIMIT) &&
        (f->flags & RM_MONSTER_END) && !(f->flags & RM_MONSTER_DAMAGE) &&
        (f->flags & RM_MONSTER_REACTION) == (obs->previous_flags & RM_MONSTER_REACTION) &&
        tail > 0.f && tail <= 8.f && obs->last - f->sample <= tail) return RM_CUE_TAIL;
    return RM_CUE_NONE;
}
#endif // !__wasm__
#endif
