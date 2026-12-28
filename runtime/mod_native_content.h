#ifndef MOD_NATIVE_CONTENT_H
#define MOD_NATIVE_CONTENT_H
// P2.1 independent native export: read-only query over the global Runtime Mods content catalog
// (weapon_piece / style_id / icon_slot / model_id / item / equipment / trait / monster / quest / map / recipe).
// Lua, WASM and Native share the catalog. Claims are freed on mod rollback/unload/shutdown.
// Versioned structure: check size >= sizeof and version == 1 before calling. All strings are UTF-8, NUL-terminated and
// truncated to the caller's buffer; meta_get/meta_at return the number of bytes written (excluding NUL), or <= 0 when
// not found / invalid. meta_count returns the number of catalog entries with metadata for kind (0 for unknown kind).
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

struct RmHostApi;
// Startup only. The host copies 1..65536 UTF-8 JSON bytes, excluding NUL. 0 = queued, -1 = rejected.
// Look up "rm_native_register_content_v1" dynamically; final GU registration is reported in the host log.
typedef int (*RmNativeRegisterContentFn)(const struct RmHostApi *api, const char *json, uint32_t len);
typedef RmNativeRegisterContentFn RmNativeForgeContentFn;  // old symbol remains an alias

// Optional rm_native_register_style_module_v1. Trusted guest code only. One style manifest
// and RMS1 image copied at init in place of register_content. See sdk/runtime-mod/style.
typedef int (*RmNativeRegisterStyleModuleV1)(const struct RmHostApi *api, const char *json, uint32_t len,
                                              const void *image, uint32_t bytes);

// Optional, independent "rm_native_register_monsters_v1" export. Same once-at-init
// batch as register_content. Requires controller.callback=true (legacy: native=true).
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
