#ifndef MOD_NATIVE_CONTENT_H
#define MOD_NATIVE_CONTENT_H
// P2.1 independent native export: read-only query over the global Runtime Mods content catalog
// (weapon_piece / style_id / icon_slot / model_id / item / equipment / trait / monster / quest / map / recipe;
// since U29 icon_slot is u16 128..65535, capability 0x0004 = 1/1, the other guest-bound kinds stay u16).
// Lua, WASM and Native share the catalog. Claims are freed on mod rollback/unload/shutdown.
// Versioned structure: check size >= sizeof and version == 1 before calling. All strings are UTF-8, NUL-terminated and
// truncated to the caller's buffer; meta_get/meta_at return the number of bytes written (excluding NUL), or <= 0 when
// not found / invalid. meta_count returns the number of catalog entries with metadata for kind (0 for unknown kind).
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

struct RmHostApi;
// Optional rm_native_register_controller_v1: one mod-owned controller at init.
// Only event 60 can run during registration, before normal controller activation.
// Monster events carry values, never actor addresses. Return 1 to publish result[], 0 to delegate.
struct RmHudFrame;
enum {
    RM_HOOK_SPAWN = 1, RM_HOOK_AREA, RM_HOOK_PART, RM_HOOK_REQUEST, RM_HOOK_TICK,
    RM_HOOK_DESTROY, RM_HOOK_PREDICATE, RM_HOOK_EFFECT, RM_HOOK_QUERY, RM_HOOK_BUILDUP,
    RM_HOOK_REACTION, RM_HOOK_DEATH, RM_HOOK_FLINCH, RM_HOOK_SECONDARY, RM_HOOK_PAINT,
    RM_HOOK_COMPLETE, RM_HOOK_MAP_JOINT, RM_HOOK_BGM, RM_HOOK_PACK, RM_HOOK_UNPACK,
    RM_HOOK_PUBLISH, RM_HOOK_RECEIVE, RM_HOOK_DAMAGE, RM_HOOK_AUTHORITY,
    RM_HOOK_HUNTER_HIT, RM_HOOK_CREDIT, RM_HOOK_ATTACK_BONUS,
    RM_HOOK_BEFORE_AILMENTS, RM_HOOK_RESOLVE_REACTION, RM_HOOK_BEFORE_LOOK,
    RM_HOOK_EMC, RM_HOOK_AI_BEFORE, RM_HOOK_AI_AFTER,
    RM_HOOK_PART_STATE, RM_HOOK_COLLISION, RM_HOOK_CHECK_ACTION,
    RM_HOOK_SNAPSHOT, RM_HOOK_CHECK_SNAPSHOT, RM_HOOK_AI_SET,
    RM_HOOK_PAINT_APPLY, RM_HOOK_AILMENT_METER,
    RM_HOOK_CREATE, RM_HOOK_THINK, RM_HOOK_DRIVE,
    RM_HOOK_CODEC_PACK, RM_HOOK_CODEC_CHECK, RM_HOOK_CODEC_UNPACK,
    RM_HOOK_CODEC_PUBLISH, RM_HOOK_CODEC_VALIDATE, RM_HOOK_CODEC_RECEIVE,
    RM_HOOK_MODEL_READY, RM_HOOK_BEFORE_DAMAGE, RM_HOOK_DAMAGE_RESULT,
    RM_HOOK_CAPTURE_CHECK, RM_HOOK_HUNT_RESULT, RM_HOOK_RIDE,
    RM_HOOK_METER_CHANGE, RM_HOOK_GROUP_CHANGE, RM_HOOK_WAVE_RESULT,
    RM_HOOK_BATCH_RESULT,
    RM_HOOK_EXCHANGE, RM_HOOK_EXCHANGE_RESULT, RM_HOOK_HIT_ACCEPTED
};
typedef struct RmMonsterHookV1 {
    uint32_t size, event, species, set_id, revision, area, action, hp;
    uint32_t args[4], result[4];
} RmMonsterHookV1;
// Optional rm_native_monster_op_v1. Only within the calling mod's monster hook.
// No operations during registration. Pass JSON only to 30..32 and 55;
// 42 takes a raw material clip name instead. See RUNTIME-MODS-MONSTERS.
// Inputs: op, slot, args, values. Outputs: result, data.
enum {
    RM_MOP_ACTION = 1, RM_MOP_TARGET, RM_MOP_SIGHT,
    RM_MOP_RECOGNITION, RM_MOP_PITFALL, RM_MOP_HIT,
    RM_MOP_EMC, RM_MOP_SPECIES, RM_MOP_RECORD,
    RM_MOP_RAGE, RM_MOP_RESTART_AILMENT, RM_MOP_SET_RAGE,
    RM_MOP_EXTEND_RAGE, RM_MOP_RESTORE_DETECTION, RM_MOP_OPEN_CHANNEL,
    RM_MOP_EXTEND_CHANNEL, RM_MOP_CLOSE_CHANNEL, RM_MOP_CHANNEL_HIT,
    RM_MOP_FOLLOW_JOINT, RM_MOP_RELEASE_PARENT, RM_MOP_COLLISION_ADD,
    RM_MOP_COLLISION_ENABLE, RM_MOP_COLLISION_MATRIX, RM_MOP_COLLISION_REMOVE,
    RM_MOP_MOTION_POSE, RM_MOP_MOTION_SEQUENCE, RM_MOP_RESTART_SEQUENCE,
    RM_MOP_FINISH_SLAIN, RM_MOP_CARVE_VOLUME, RM_MOP_PROFILE,
    RM_MOP_PROGRAM, RM_MOP_OVERLAY,
    RM_MOP_CONTEXT, RM_MOP_MOTION, RM_MOP_JOINT,
    RM_MOP_FOCUS, RM_MOP_MEMBER, RM_MOP_ROSTER,
    RM_MOP_TRACE, RM_MOP_GROUND, RM_MOP_DRAW,
    RM_MOP_MATERIAL, RM_MOP_TRANSITION, RM_MOP_PLAY,
    RM_MOP_SPEED, RM_MOP_WORLD_CREATE, RM_MOP_WORLD_UPDATE,
    RM_MOP_WORLD_STATE, RM_MOP_WORLD_CANCEL, RM_MOP_INITIALIZE,
    RM_MOP_HOOK_GATE, RM_MOP_CONTROL, RM_MOP_METER,
    RM_MOP_RIDING, RM_MOP_NODE, RM_MOP_NODE_STATE,
    RM_MOP_NODE_CLOSE, RM_MOP_GROUP, RM_MOP_GROUP_STATE,
    RM_MOP_WAVE, RM_MOP_RESOURCE,
    RM_MOP_EXCHANGE, RM_MOP_CARRY
};
typedef struct RmMonsterOpV1 {
    uint32_t size, version, op, slot, args[4];
    float values[16];
    uint32_t result[4];
    float data[4];
} RmMonsterOpV1;
typedef int (*RmNativeMonsterOpV1)(const struct RmHostApi *, RmMonsterOpV1 *, const char *json, uint32_t len);

#define RM_MONSTER_OP_JSON_MAX 8192u
typedef struct RmControllerV1 {
    uint32_t size, version;
    void *user;
    void (*update)(const struct RmHostApi *, void *, float dt);
    void (*hud)(const struct RmHostApi *, void *, const struct RmHudFrame *);
    int (*monster)(const struct RmHostApi *, void *, RmMonsterHookV1 *);
} RmControllerV1;
typedef int (*RmNativeRegisterControllerV1)(const struct RmHostApi *, const RmControllerV1 *);

// Startup only. Each call queues one non-empty UTF-8 JSON batch (no NUL); one batch
// must fit the GU adapter's scratch buffer (1..1048576 bytes). Batch count and total
// bytes per mod are not capped by the host (memory-bound); a mod may submit more than
// one batch without registering a controller. 0 = queued, -1 = rejected.
// Look up "rm_native_register_content_v1" dynamically; final GU registration is reported in the host log.
typedef int (*RmNativeRegisterContentFn)(const struct RmHostApi *api, const char *json, uint32_t len);
typedef RmNativeRegisterContentFn RmNativeForgeContentFn;  // old symbol remains an alias

// Optional rm_native_town_query_v1 / rm_native_town_request_v1, on the GU game thread.
// Query 0 for the current walkable location or 1..N for registered destinations.
// Initialize size. A returned slot is session-local. Persist the owner/key string only.
// Request (slot, 0) for a custom town or (0, retail) for a stock village / Palico Ranch.
// 0 = success (request queued, not yet arrived), -1 = unavailable / invalid / busy.
typedef struct RmTownV1 {
    uint32_t size, version, slot, retail, area, generation;
    char key[96], name[80];  // UTF-8, NUL terminated. Empty strings for a stock location.
} RmTownV1;
typedef int (*RmNativeTownQueryV1)(const struct RmHostApi *, uint32_t index, RmTownV1 *out);
typedef int (*RmNativeTownRequestV1)(const struct RmHostApi *, uint32_t slot, uint32_t retail);

// Independent exports rm_native_style_query_v1 and rm_native_style_filter_v1.
// Query a live guest hunter on the game thread (0 = no controlled custom style).
// During init, restrict one owned BEFORE/AROUND/AFTER hook to an entry register r0..r3.
// Check the return value (0 = success); a rejected filter leaves the hook unchanged.
typedef int (*RmNativeStyleQueryV1)(const struct RmHostApi *, uint32_t actor);
typedef int (*RmNativeStyleFilterV1)(const struct RmHostApi *, int handle, uint32_t style_id, uint32_t actor_arg);

// Optional rm_native_register_style_module_v1. Trusted guest code only. One style manifest
// and RMS1 image copied at init in place of register_content. See sdk/runtime-mod/style.
typedef int (*RmNativeRegisterStyleModuleV1)(const struct RmHostApi *api, const char *json, uint32_t len,
                                              const void *image, uint32_t bytes);

// Optional, independent "rm_native_register_monsters_v1" export. One V1 or V2 batch per mod.
// Requires controller.callback=true (legacy: native=true) or monster_overrides.
// Only this mod's controlled species reach its handler.
// Called synchronously on the GU simulation thread. Copy values, do not retain the
// frame or reenter GU. All fields are 32-bit, positions and distances are GU units.
typedef struct RmMonsterFrameV1 {
    uint32_t size, version, species, instance; // nonzero instance, retired with the actor
    uint32_t flags, area, move, action;        // action = (GU group << 8) | slot
    uint32_t hp, max_hp, broken_parts, clip;
    float sample, delta, position[3], target[3];
    float distance, bearing, yaw;              // signed relative degrees, absolute degrees
    uint32_t markers, open_channels, damage;   // marker bits crossed this tick, HP lost
} RmMonsterFrameV1;
enum {
    RM_MONSTER_ENTRY = 1, RM_MONSTER_END = 2, RM_MONSTER_TARGET = 4,
    RM_MONSTER_DAMAGE = 8, RM_MONSTER_ENRAGED = 16, RM_MONSTER_REACTION = 32,
    RM_MONSTER_SLAIN = 64, RM_MONSTER_RETIRED = 128, RM_MONSTER_AREA_CHANGED = 256,
    RM_MONSTER_SPAWN = 512,
    // preserve_area controllers receive this stop-only callback once while
    // the same actor is unloaded. Resume is ENTRY | AREA_CHANGED or RETIRED.
    RM_MONSTER_SUSPEND = 1024,
    RM_MONSTER_SEEK = 2048, // timed reaction loop or recovery, no new action
    RM_MONSTER_CAPTURED = 4096, // terminal capture, accompanies SLAIN for V1 compatibility
    RM_MONSTER_REPLICA = 16384, // sync_effects only; no controls or actions are accepted
    RM_MONSTER_RIDING = 8192 // GU rider confirmed, issue REACTION at ENTRY/END for visual-only struggles
};
// A move ID selects the next declared move at an interruptible frame or motion end.
// UINT32_MAX delegates to the declaration. Actor destruction is notification-only.
#define RM_MONSTER_DEFAULT UINT32_MAX
typedef uint32_t (*RmMonsterThinkV1)(const RmMonsterFrameV1 *frame);
typedef int (*RmNativeRegisterMonstersV1)(const struct RmHostApi *api, const char *json,
                                         uint32_t len, RmMonsterThinkV1 think);

// rm_native_register_monsters_v2 preserves the immutable v1 frame prefix.
// No pointers cross the game boundary. The guest validates the requested
// changes on the simulation owner after this synchronous callback returns.
// Arrays follow the eight GU stagger slots and the three damage event lanes.
// Up to sixteen watch_joints are resolved in their manifest order.
typedef struct RmMonsterViewV2 {
    RmMonsterFrameV1 base;
    uint32_t size, version, reaction_part, joint_mask;
    float rage_left, ailment_left, trap_left, attack_rate;
    uint8_t staggers[8], breaks[8];
    int16_t remaining[8], lanes[3][8];
    float joint[16][3];
    int16_t break_remaining[8]; // -1 means no independent break threshold
    uint32_t hunter_action, hunter_hp, signals; // high half = group, low half = action
} RmMonsterViewV2;
enum {
    RM_CONTROL_SPEED = 1, RM_CONTROL_TURN = 2, RM_CONTROL_RAGE = 4,
    RM_CONTROL_ZONES = 8, RM_CONTROL_DETACH = 16, RM_CONTROL_REACTION = 32,
    RM_CONTROL_SPAWN_HP = 64, RM_CONTROL_TRAVEL = 128,
    RM_CONTROL_DROP = 256, RM_CONTROL_SHAKE = 512, RM_CONTROL_GRIP = 1024,
    // Keep enabled each tick. CARRY only offers offline, player-initiated pickup.
    RM_CONTROL_GATHER = 2048, RM_CONTROL_PLATFORM = 4096, RM_CONTROL_CARRY = 8192,
    RM_CONTROL_GRIP_TUMBLE = 16384 // with GRIP, also guide solo knockdowns 64/25, 64/26 and 64/36
};
typedef struct RmMonsterControlV2 {
    uint32_t flags, draw_mask, draw_visible, gate_mask, gate_set;
    uint32_t alt_zones, tail_joint, reaction_move;
    float speed, turn_degrees, rage_frames;
    uint32_t spawn_hp; // optional initial HP for this full-health SPAWN only
    float travel_x, travel_z; // extra world delta this tick, GU terrain remains authoritative
    // Watched attachment for DROP and GRIP. GRIP is a single-tick request
    // only for a struck local solo hunter in a prone GU damage action.
    uint32_t drop_watch, shake; // watch_joints index, quest camera preset (0..29)
} RmMonsterControlV2;
enum {
    RM_HUNTER_ACTIVE = 1, RM_HUNTER_AIRBORNE = 2,
    RM_MONSTER_BLIND = 4, RM_MONSTER_ASLEEP = 8,
    RM_MONSTER_PARALYZED = 16, RM_MONSTER_STUNNED = 32,
    RM_HUNTER_RESTRAINED = 64, RM_MONSTER_SHOCK_TRAP = 128,
    RM_HUNTER_HIT = 256, RM_GATHER_ACTIVE = 512, RM_GATHER_SPENT = 1024,
    RM_CARRY_ACTIVE = 2048, RM_CARRY_RELEASING = 4096, RM_CARRY_RELEASED = 8192,
    RM_HUNTER_GUIDED = 16384, // this actor guided the local hunter on the preceding simulation tick
    RM_MONSTER_IN_FLIGHT = 65536, RM_MONSTER_LANDED = 131072, // controller-owned jump and contact pulse
    RM_HUNTER_SLAMMED = 262144, // this grip's landing, while the same down action continues
    // Only with controller.reaction_frames. Local solo primary, grounded eligibility,
    // previous tick acceptance, one input pulse and the two GU temperature predicates.
    RM_HUNTER_SOLO = 1u<<19, RM_HUNTER_REACTION_READY = 1u<<20,
    RM_HUNTER_REACTION_ACTIVE = 1u<<21, RM_HUNTER_STRUGGLE = 1u<<22,
    RM_HUNTER_COLD_IMMUNE = 1u<<23, RM_HUNTER_HOT_DRINK = 1u<<24,
    RM_HUNTER_STUNNED = 32768 // GU stun predicate, a subset of HUNTER_RESTRAINED
};
// Only writes under draw_mask and gate_mask are applied. alt_zones bit i
// selects slot i in the second DTT table. A zero rage_frames requests exit.
// reaction_move must be a declared non-attacking pose on reaction entry.
typedef uint32_t (*RmMonsterThinkV2)(const RmMonsterViewV2 *, RmMonsterControlV2 *);
typedef int (*RmNativeRegisterMonstersV2)(const struct RmHostApi *, const char *,
                                         uint32_t len, RmMonsterThinkV2 think);

// The WASM module supplies one persistent exchange buffer. Offset only, never a host pointer.
typedef struct RmMonsterExchangeV2 {
    RmMonsterViewV2 view;
    RmMonsterControlV2 control;
} RmMonsterExchangeV2;

// Value-only catalog for rm_native_catalog_v1 and the rm_catalog_v1 WASM import.
// NUL-terminated strings, zero-based index. 0 = success, -1 = rejected/missing.
// ALLOC uses inclusive first..last. COUNT returns count. GET/AT return the whole row.
// An empty kind selects all kinds for INSTANCE_COUNT and INSTANCE_AT only.
enum {
    RM_CONTENT_CLAIM = 1, RM_CONTENT_ALLOC, RM_CONTENT_META, RM_CONTENT_GET, RM_CONTENT_COUNT, RM_CONTENT_AT,
    RM_INSTANCE_CREATE, RM_INSTANCE_UPDATE, RM_INSTANCE_DELETE, RM_INSTANCE_GET, RM_INSTANCE_COUNT, RM_INSTANCE_AT
};
typedef struct RmCatalogV1 {
    uint32_t size, op, id, content_id, level, first, last, index, count;
    char kind[32], owner[32], json[8193];
} RmCatalogV1;
typedef int (*RmNativeCatalogFnV1)(const struct RmHostApi *, RmCatalogV1 *);

typedef struct RmNativeContentQueryV1 {
    uint32_t size;    // sizeof(RmNativeContentQueryV1)
    uint32_t version; // 1
    int (*meta_get)(const char *kind, uint32_t id, char *owner, uint32_t owner_cap, char *json, uint32_t json_cap);
    int (*meta_count)(const char *kind);
    int (*meta_at)(const char *kind, uint32_t index, uint32_t *id, char *owner, uint32_t owner_cap, char *json, uint32_t json_cap);
} RmNativeContentQueryV1;

typedef const RmNativeContentQueryV1 *(*RmNativeContentQueryFn)(void);

// Independent export (RTLD_DEFAULT / GetProcAddress("rm_native_content_query_v1")); no RmHostApi needed.
const RmNativeContentQueryV1 *rm_native_content_query_v1(void);

// P2.1 native write path: claim a global content ID (explicit id, or id=0 -> lowest free ID in the kind's range) and
// optionally attach JSON metadata (<= 8192 bytes); claims/metadata are released automatically when the mod unloads
// or fails to initialize. Requires the mod's RmHostApi pointer (used to identify the owner).
typedef struct RmNativeContentClaimV1 {
    uint32_t size;    // sizeof(RmNativeContentClaimV1)
    uint32_t version; // 1
    const char *kind; // weapon_piece / icon_slot / style_id / model_id / item / equipment / trait / monster / quest / map / recipe
    uint32_t id;      // explicit id, or 0 to auto-allocate the lowest free id in the kind's range
    const char *json; // optional metadata descriptor (NULL/empty allowed)
    uint32_t *out_id; // required: receives the claimed/allocated id
} RmNativeContentClaimV1;

typedef int (*RmNativeContentClaimFn)(const struct RmHostApi *api, const RmNativeContentClaimV1 *spec);
typedef int (*RmNativeContentMetaSetFn)(const struct RmHostApi *api, const char *kind, uint32_t id, const char *json);

// Claim/allocate (returns 0 on success, <0 on conflict/invalid args) and update metadata for an ID already claimed by
// this mod (returns 0 on success, <0 otherwise). Errors are available via rmod_last_error()/host log.
int rm_native_content_claim_v1(const struct RmHostApi *api, const RmNativeContentClaimV1 *spec);
int rm_native_content_meta_set_v1(const struct RmHostApi *api, const char *kind, uint32_t id, const char *json);

// P2.1 native instance API (independent export, version 1): global equipment/content instances created by native mods
// and shared with Lua/other mods. Owner-only update/remove; released on unload. create/update/remove take the caller's
// RmHostApi pointer; get/count/at are read-only and need no api.
typedef struct RmNativeInstanceV1 {
    uint32_t size;    // sizeof(RmNativeInstanceV1)
    uint32_t version; // 1
    int (*create)(const struct RmHostApi *api, const char *kind, uint32_t content_id, uint32_t level, const char *json, uint32_t *out_id);
    int (*get)(uint32_t id, char *kind, uint32_t kind_cap, uint32_t *content_id, uint32_t *level, char *owner, uint32_t owner_cap, char *json, uint32_t json_cap);
    int (*count)(const char *kind); // NULL/"" = all kinds
    int (*at)(uint32_t index, const char *kind, uint32_t *id, char *kind_out, uint32_t kind_cap, uint32_t *content_id, uint32_t *level,
              char *owner, uint32_t owner_cap, char *json, uint32_t json_cap);
    int (*update)(const struct RmHostApi *api, uint32_t id, uint32_t level, const char *json);
    int (*remove)(const struct RmHostApi *api, uint32_t id);
} RmNativeInstanceV1;

typedef const RmNativeInstanceV1 *(*RmNativeInstanceFn)(void);
const RmNativeInstanceV1 *rm_native_instance_v1(void);

#ifdef __cplusplus
}
#endif
#endif
