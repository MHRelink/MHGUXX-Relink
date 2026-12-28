// L1 MHGU Gameplay Framework native structures (shared with L0 only through the frozen v17 ABI/host exports).
// Split out of mod_native.h (which includes this header for compatibility); host code treats these as opaque values.
#pragma once
#include <stdint.h>

// P5: structured hit settlement context (rm.hit_context / game.hit.settle); same layout as the Lua table fields.
// Owned by the MHGU gameplay layer (runtime/runtime_mod_gameplay.c); see docs/RUNTIME-MODS-ARCHITECTURE.md.
#ifndef RM_HIT_INFO_DEFINED
#define RM_HIT_INFO_DEFINED
typedef struct {
    uint32_t attacker, attacker_is_player, is_local, target, target_id, part, damage, kind;
    uint32_t hp_before, hp_after, hp_loss, hp_known;
    uint32_t attack, attack_number, attack_kind, attack_type, attack_shooter;
    uint32_t settle_id, attack_instance_id, hit_index, contact_tick, settle_tick;
    int32_t attacker_slot, motion_value;
    int32_t attribution;  // 0 unknown, 1 matched, 2 ambiguous
    uint32_t hp_confirmed;   // 1: HP before/after actually measured at apply (AFTER)
    uint32_t settled;        // 1: apply-stage with pending hit(s) and confirmed HP
    uint32_t positive;       // 1: settled && hp_loss > 0
    uint32_t aggregate;      // 1: >1 pending hits in one apply (do not attribute hp_loss to one hit)
    uint32_t pending_count;  // apply: number of pending hits consumed; damage-stage: 1
    uint32_t pending;        // 1: game.hit.damage stage (HP not applied yet; hp_* nil)
} RmHitInfo;
#endif

// Optional contact-time snapshot; an aggregate or ambiguous attribution has no detail.
enum { RM_HIT_MOTION = 1, RM_HIT_POSITION = 2, RM_HIT_TARGET = 4, RM_HIT_ZONE = 8 };
typedef struct RmHitDetailV1 {
    uint32_t size, version, flags, motion_id, target_kind, hitzone;
    float motion_frame, world_pos[3];
} RmHitDetailV1;
