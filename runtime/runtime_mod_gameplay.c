// L1 MHGU Gameplay Framework implementation (moved out of L0 runtime_mod.c).
//
// Owns: MHGU named-point addresses (game.*), P5 hit/apply tracking state + structured hit_context, equip icon
// hook gating, and the WASM game.* event kind map. Talks to L0 only through runtime_mod_gameplay.h services;
// no RmHostApi/v17 layout, loader/manifest/panel logic or guest dispatch lives here.
#include <stdint.h>
#include <stddef.h>
#include <string.h>

#include "cpu.h"
#include "rt.h"
#include "runtime_mod_gameplay.h"

typedef struct RmGameplay {
    // P5 hit settlement (feedback v1 #2): per-hit accumulation at game.hit.damage (0x29d6f8); HP confirmed at
    // game.hit.settle (0x297ddc, alias of game.monster.apply).
    int track_enabled;
    uint32_t track_hit_addr, track_damage_addr, track_apply_addr, track_update_addr;
    uint32_t hit_settle_point_id, hit_damage_point_id;
    RmHitDetailV1 dmg_detail, apply_detail;
    struct { RmHitDetailV1 detail; uint32_t attack, owner, target, attack_number, motion_value, attack_kind, attack_type, shooter;
             uint32_t seq, instance, contact_tick; int used; } hit_tracks[8];  // used: 0 free, 1 pending, 2 consumed
    int nhit_tracks, hit_track_next;
    uint32_t hit_track_seq;
    struct { RmHitDetailV1 detail; uint32_t enemy, part, damage, kind; uint32_t attack, owner, attack_number, motion_value, attack_kind;
             uint32_t attack_type, shooter, instance, contact_tick, pending_id; int attr, used; } pending_hits[16];
    int npending, pending_next, pending_seq;
    uint32_t logic_tick, settle_seq, attack_seq, inst_hit_count, inst_hit_last, last_attack_ptr, last_attack_num;
    // Per-attack-instance settled-hit counters (feedback #3: interleaved attacks must not reset each other's
    // hit_index). Kept while the instance is the current attack or still has pending hits; aggregate applies use 0.
    uint32_t inst_cnt_id[32], inst_cnt_n[32];
    // per-apply snapshot (game.monster.apply / game.hit.settle entry, before hooks)
    uint32_t apply_enemy, apply_hp_before, apply_hp_valid, apply_now_id, apply_now_tick;
    uint32_t apply_pending_count, apply_aggregate, apply_hit_index, apply_contact_tick, apply_part, apply_damage, apply_kind, apply_attr;
    uint32_t apply_attack, apply_owner, apply_num, apply_motion, apply_ackind, apply_atype, apply_shooter, apply_instance;
    int apply_attacker_slot, apply_is_local;
    // per-hit snapshot at game.hit.damage (0x29d6f8; HP not applied yet)
    uint32_t dmg_enemy, dmg_part, dmg_damage, dmg_kind, dmg_contact_tick, dmg_attack, dmg_owner, dmg_num, dmg_motion;
    uint32_t dmg_ackind, dmg_atype, dmg_shooter, dmg_instance, dmg_attr;
    int dmg_attacker_slot, dmg_is_local;
} RmGameplay;
static RmGameplay G;
static __thread uint32_t t_contact_seq; // innermost live game.hit on this thread, zero outside

// Keep pending hit / damage-stage snapshot arguments in sync when terminal args change.
void rm_gameplay_sync_call(uint32_t addr, const uint32_t args[4]) {
    if (!G.track_damage_addr || addr != G.track_damage_addr) return;
    int pi = (G.pending_next - 1) & 15;
    if (G.pending_hits[pi].used == 1) {
        G.pending_hits[pi].part = args[1];
        G.pending_hits[pi].damage = args[2];
        G.pending_hits[pi].kind = args[3];
    }
    G.dmg_part = args[1];
    G.dmg_damage = args[2];
    G.dmg_kind = args[3];
}


static void hit_player_match(uint32_t owner, int *slot, int *is_local) {
    *slot = -1; *is_local = 0;
    uint32_t sp = kernel_mapped(0x1a85b58u, 4) ? LD32(0x1a85b58u) : 0;
    uint32_t gc = kernel_mapped(0x1a8ca48u, 4) ? LD32(0x1a8ca48u) : 0;
    uint32_t myslot = gc && kernel_mapped(gc + 0x30u, 4) ? LD32(gc + 0x30u) : 0xffffffffu;
    if (sp && kernel_mapped(sp + 0x1c, 16))
        for (int s = 0; s < 4; s++)
            if (owner && owner == LD32(sp + 0x1c + 4u * (uint32_t)s)) {
                *slot = s;
                if (myslot < 4 && (uint32_t)s == myslot) *is_local = 1;
            }
}


static void contact_position(RmHitDetailV1 *d, uint32_t at) {
    d->flags &= ~RM_HIT_POSITION;
    memcpy(d->world_pos, G2H(at + 32), sizeof d->world_pos);
    for (int i = 0; i < 3; i++)
        if (!(d->world_pos[i] >= -1000000 && d->world_pos[i] <= 1000000)) return;
    d->flags |= RM_HIT_POSITION;
}

// 170968 argument seven is the live hurt descriptor. Capture here, never
// dereference the attack or its owner later at the HP settlement point.
static RmHitDetailV1 contact_detail(uint32_t at, uint32_t enemy, uint32_t sp) {
    RmHitDetailV1 d = {.size = sizeof d, .version = 1};
    contact_position(&d, at);
    uint32_t owner = LD32(at + 12);
    int slot, local;
    hit_player_match(owner, &slot, &local);
    if (slot < 0 || !kernel_mapped(owner + 1204, 80) || LD8(at + 109) != 1) return d;
    d.motion_id = LD16(owner + 1204);
    memcpy(&d.motion_frame, G2H(owner + 1280), sizeof(float));
    if (d.motion_frame >= 0 && d.motion_frame <= 65535) d.flags |= RM_HIT_MOTION;
    if (!enemy || !kernel_mapped(enemy + 46576, 2) || !kernel_mapped(enemy + 5160, 4)) return d;
    d.target_kind = LD16(enemy + 46576);
    if (d.target_kind) d.flags |= RM_HIT_TARGET;
    if (!sp || !kernel_mapped(sp, 12)) return d;
    uint32_t part = LD32(sp + 8), status = LD32(enemy + 5160), flags = LD32(at + 48);
    if (!part || !kernel_mapped(part, 9) || !status || !kernel_mapped(status + 1048, 32) || !(flags & 0x21)) return d;
    uint32_t zone = LD8(part + 6);
    if (zone >= 8) return d; // GU BAB60 uses a species-specific virtual call for other slots.
    uint32_t row = LD32(status + 1048 + 4 * zone);
    if (!row || !kernel_mapped(row, 3)) return d;
    if (flags & 1) d.hitzone = LD8(row + 2);
    else {
        if (!kernel_mapped(owner + 11120, 2)) return d;
        uint32_t cut = LD8(row), blunt = LD8(row + 1);
        d.hitzone = cut * LD8(owner + 11120) > blunt * LD8(owner + 11121) ? cut : blunt;
    }
    d.flags |= RM_HIT_ZONE;
    return d;
}

// Structured hit context for the active call (pending damage stage or confirmed apply stage).
int rm_gameplay_hit_context(uint32_t addr, int after, const uint32_t args[4], RmHitInfo *out, RmHitDetailV1 *detail) {
    if (!out || !addr) return -1;
    if (addr == G.track_damage_addr && args[0] == G.dmg_enemy) {
        if (detail) *detail = G.dmg_detail;
    } else if (addr == G.track_apply_addr && args[0] == G.apply_enemy) {
        if (detail) *detail = G.apply_detail;
    } else return -1;
    memset(out, 0, sizeof *out);
    if (G.track_damage_addr && addr == G.track_damage_addr) {
        // pending per-hit context (damage accumulated; HP not applied yet)
        uint32_t en = args[0], part = args[1], dmg = args[2], kind = args[3];
        uint32_t st = kernel_mapped(en + 0x1428u, 4) ? LD32(en + 0x1428u) : 0;
        out->target = en;
        out->target_id = st && kernel_mapped(st + 0x1b6u, 2) ? LD16(st + 0x1b6u) : 0;
        out->part = part; out->damage = dmg; out->kind = kind;
        out->attacker = G.dmg_owner;
        out->attacker_is_player = G.dmg_attacker_slot >= 0 ? 1 : 0;
        out->is_local = (uint32_t)G.dmg_is_local;
        out->attacker_slot = G.dmg_attacker_slot;
        out->attack = G.dmg_attack;
        out->attack_number = G.dmg_num;
        out->motion_value = (int32_t)G.dmg_motion;
        out->attack_kind = G.dmg_ackind;
        out->attack_type = G.dmg_atype;
        out->attack_shooter = G.dmg_shooter;
        out->attack_instance_id = G.dmg_instance;
        out->contact_tick = G.dmg_contact_tick;
        out->settle_id = 0; out->settle_tick = 0; out->hit_index = 0;
        out->attribution = (int)G.dmg_attr;
        out->pending = 1; out->pending_count = 1;
        return 0;
    }
    // apply stage (game.monster.apply / game.hit.settle)
    uint32_t en = G.apply_enemy;
    uint32_t st = kernel_mapped(en + 0x1428u, 4) ? LD32(en + 0x1428u) : 0;
    int hp_ok = st && kernel_mapped(st + 0x370u, 4);
    uint32_t hp = hp_ok ? LD32(st + 0x370u) : 0;
    int before_ok = G.apply_hp_valid && G.apply_enemy == en;
    out->target = en;
    out->target_id = st && kernel_mapped(st + 0x1b6u, 2) ? LD16(st + 0x1b6u) : 0;
    out->part = G.apply_part; out->damage = G.apply_damage; out->kind = G.apply_kind;
    out->attack = G.apply_attack; out->attacker = G.apply_owner;
    out->attack_number = G.apply_num; out->motion_value = (int32_t)G.apply_motion;
    out->attack_kind = G.apply_ackind; out->attack_type = G.apply_atype; out->attack_shooter = G.apply_shooter;
    out->attack_instance_id = G.apply_instance; out->hit_index = G.apply_hit_index;
    out->contact_tick = G.apply_contact_tick; out->settle_tick = G.apply_now_tick; out->settle_id = G.apply_now_id;
    out->attacker_slot = G.apply_attacker_slot;
    out->attacker_is_player = G.apply_attacker_slot >= 0 ? 1 : 0;
    out->is_local = (uint32_t)G.apply_is_local;
    out->attribution = (int)G.apply_attr;
    out->aggregate = G.apply_aggregate; out->pending_count = G.apply_pending_count; out->pending = 0;
    out->hp_known = (uint32_t)(before_ok && hp_ok);
    out->hp_confirmed = (uint32_t)(after && before_ok && hp_ok);
    out->hp_before = before_ok ? G.apply_hp_before : 0;
    out->hp_after = after && hp_ok ? hp : (before_ok ? G.apply_hp_before : 0);
    out->hp_loss = (after && before_ok && hp_ok && G.apply_hp_before >= hp) ? G.apply_hp_before - hp : 0;
    out->positive = (out->hp_confirmed && out->hp_loss > 0) ? 1 : 0;
    out->settled = (out->hp_confirmed && G.apply_pending_count > 0) ? 1 : 0;
    return 0;
}


static int inst_cnt_find(uint32_t inst) {
    for (int i = 0; i < 32; i++)
        if (G.inst_cnt_id[i] == inst) return i;
    return -1;
}

static int inst_cnt_has_pending(uint32_t inst) {
    int n = G.npending < 16 ? G.npending : 16;
    for (int k = 0; k < n; k++) {
        int i = (G.pending_next - n + k) & 15;
        if (G.pending_hits[i].used == 1 && G.pending_hits[i].instance == inst) return 1;
    }
    // A tracked contact whose damage has not arrived yet (game.hit was seen, game.hit.damage not yet) still owns its
    // instance's counter: another attack contacting a target in between must not reset it (feedback #3).
    int tn = G.nhit_tracks < 8 ? G.nhit_tracks : 8;
    for (int k = 0; k < tn; k++) {
        int i = (G.hit_track_next - tn + k) & 7;
        if (G.hit_tracks[i].used == 1 && G.hit_tracks[i].instance == inst) return 1;
    }
    return 0;
}

static int inst_cnt_slot(uint32_t inst, int create) {
    int i = inst_cnt_find(inst);
    if (i >= 0 || !create) return i;
    for (int s = 0; s < 32; s++)
        if (G.inst_cnt_id[s] == 0 || (G.inst_cnt_id[s] != G.attack_seq && !inst_cnt_has_pending(G.inst_cnt_id[s]))) {
            G.inst_cnt_id[s] = inst;
            G.inst_cnt_n[s] = 0;
            return s;
        }
    i = (int)(inst & 31u);
    G.inst_cnt_id[i] = inst;
    G.inst_cnt_n[i] = 0;
    return i;
}

static uint32_t inst_cnt_next(uint32_t inst) {
    int i = inst_cnt_slot(inst, 1);
    return ++G.inst_cnt_n[i];
}


int rm_gameplay_hook_save(uint32_t addr, uint32_t *previous) {
    if (addr != G.track_hit_addr) return 0;
    *previous = t_contact_seq;
    t_contact_seq = 0;
    return 1;
}

void rm_gameplay_hook_restore(uint32_t previous) { t_contact_seq = previous; }

void rm_gameplay_hook_enter(const uint32_t args[4], uint32_t addr, uint32_t sp) {
    // P5: track context before any early return (works even when no mod hooks the point itself)
    if (addr) {
        if (addr == G.track_update_addr) {
            G.logic_tick++;
        } else if (addr == G.track_hit_addr) {
            uint32_t at = args[1], tgt = args[2];
            if (at && kernel_mapped(at, 0x78)) {
                int i = G.hit_track_next & 7;
                uint32_t num = LD16(at + 0x34);
                G.hit_tracks[i].detail = contact_detail(at, tgt, sp);
                G.hit_tracks[i].used = 1;
                G.hit_tracks[i].attack = at;
                G.hit_tracks[i].owner = LD32(at + 0x0c);
                G.hit_tracks[i].target = tgt;
                G.hit_tracks[i].attack_number = num;
                G.hit_tracks[i].motion_value = (uint32_t)(int32_t)(int16_t)LD16(at + 0x38);
                G.hit_tracks[i].attack_kind = LD8(at + 0x6d);
                G.hit_tracks[i].attack_type = LD8(at + 0x3a);
                G.hit_tracks[i].shooter = LD32(at + 0x70);
                if (!++G.hit_track_seq) ++G.hit_track_seq;
                G.hit_tracks[i].seq = t_contact_seq = G.hit_track_seq;
                G.hit_tracks[i].contact_tick = G.logic_tick;
                // instance: new when the attack pointer or its number (+0x34, the per-swing attack number) changes
                if (!G.attack_seq || at != G.last_attack_ptr || num != G.last_attack_num) {
                    G.attack_seq++;
                    G.inst_hit_count = 0;
                    G.inst_hit_last = G.attack_seq;
                    G.last_attack_ptr = at;
                    G.last_attack_num = num;
                    int cs = inst_cnt_slot(G.attack_seq, 1);  // fresh counter for the new instance
                    if (cs >= 0) G.inst_cnt_n[cs] = 0;
                }
                G.hit_tracks[i].instance = G.attack_seq;
                G.hit_track_next++;
                if (G.nhit_tracks < 8) G.nhit_tracks++;
            }
        } else if (addr == G.track_damage_addr) {
            // 0x29d6f8: per-hit accumulation (part/status); match the oldest pending attack track for this target
            uint32_t en = args[0], part = args[1], dmg = args[2], kind = args[3];
            int n = G.nhit_tracks < 8 ? G.nhit_tracks : 8, match = -1, extra = 0;
            for (int k = 0; k < n; k++) {
                int i = (G.hit_track_next - n + k) & 7;
                if (!G.hit_tracks[i].used || G.hit_tracks[i].used == 2 || G.hit_tracks[i].target != en) continue;
                if (match < 0) match = i; else extra = 1;
            }
            G.dmg_enemy = en; G.dmg_part = part; G.dmg_damage = dmg; G.dmg_kind = kind;
            G.dmg_contact_tick = G.dmg_attack = G.dmg_owner = G.dmg_num = G.dmg_motion = 0;
            G.dmg_ackind = G.dmg_atype = G.dmg_shooter = G.dmg_instance = G.dmg_attr = 0;
            G.dmg_attacker_slot = -1; G.dmg_is_local = 0;
            G.dmg_detail = (RmHitDetailV1){.size = sizeof G.dmg_detail, .version = 1};
            if (match >= 0) {
                if (!extra) {
                    G.dmg_detail = G.hit_tracks[match].detail;
                    // GU fills the impact inside game.hit. Re-sample only at
                    // nested damage for this exact contact, never from a
                    // previous packet retained for delayed attribution.
                    if (t_contact_seq && t_contact_seq == G.hit_tracks[match].seq) {
                        uint32_t at = G.hit_tracks[match].attack;
                        if (kernel_mapped(at, 0x78) && LD32(at + 12) == G.hit_tracks[match].owner &&
                            LD16(at + 0x34) == G.hit_tracks[match].attack_number)
                            contact_position(&G.dmg_detail, at);
                        else G.dmg_detail.flags &= ~RM_HIT_POSITION;
                    }
                }
                G.hit_tracks[match].used = 2;
                G.dmg_attr = extra ? 2 : 1;
                G.dmg_contact_tick = G.hit_tracks[match].contact_tick;
                G.dmg_attack = G.hit_tracks[match].attack;
                G.dmg_owner = G.hit_tracks[match].owner;
                G.dmg_num = G.hit_tracks[match].attack_number;
                G.dmg_motion = G.hit_tracks[match].motion_value;
                G.dmg_ackind = G.hit_tracks[match].attack_kind;
                G.dmg_atype = G.hit_tracks[match].attack_type;
                G.dmg_shooter = G.hit_tracks[match].shooter;
                G.dmg_instance = G.hit_tracks[match].instance;
                hit_player_match(G.dmg_owner, &G.dmg_attacker_slot, &G.dmg_is_local);
            }
            int pi = G.pending_next & 15;
            memset(&G.pending_hits[pi], 0, sizeof G.pending_hits[pi]);
            G.pending_hits[pi].detail = G.dmg_detail;
            G.pending_hits[pi].used = 1;
            G.pending_hits[pi].enemy = en; G.pending_hits[pi].part = part;
            G.pending_hits[pi].damage = dmg; G.pending_hits[pi].kind = kind;
            G.pending_hits[pi].attack = G.dmg_attack; G.pending_hits[pi].owner = G.dmg_owner;
            G.pending_hits[pi].attack_number = G.dmg_num; G.pending_hits[pi].motion_value = G.dmg_motion;
            G.pending_hits[pi].attack_kind = G.dmg_ackind; G.pending_hits[pi].attack_type = G.dmg_atype;
            G.pending_hits[pi].shooter = G.dmg_shooter; G.pending_hits[pi].instance = G.dmg_instance;
            G.pending_hits[pi].contact_tick = G.dmg_contact_tick; G.pending_hits[pi].pending_id = ++G.pending_seq;
            G.pending_hits[pi].attr = (int)G.dmg_attr;
            G.pending_next++;
            if (G.npending < 16) G.npending++;
        } else if (addr == G.track_apply_addr) {
            // 0x297ddc: actual HP/part/KO application; consume pending hits for this enemy, snapshot HP before
            uint32_t en = args[0];
            uint32_t st = kernel_mapped(en + 0x1428u, 4) ? LD32(en + 0x1428u) : 0;
            G.apply_enemy = en;
            G.apply_hp_valid = (st && kernel_mapped(st + 0x370u, 4)) ? 1 : 0;
            G.apply_hp_before = G.apply_hp_valid ? LD32(st + 0x370u) : 0;
            G.apply_now_tick = G.logic_tick;
            G.apply_now_id = 0; G.apply_pending_count = 0; G.apply_aggregate = 0; G.apply_hit_index = 0;
            G.apply_detail = (RmHitDetailV1){.size = sizeof G.apply_detail, .version = 1};
            G.apply_contact_tick = 0; G.apply_part = 0; G.apply_damage = 0; G.apply_kind = 0; G.apply_attr = 0;
            G.apply_attack = G.apply_owner = G.apply_num = G.apply_motion = 0;
            G.apply_ackind = G.apply_atype = G.apply_shooter = G.apply_instance = 0;
            G.apply_attacker_slot = -1; G.apply_is_local = 0;
            int n = G.npending < 16 ? G.npending : 16;
            int cnt = 0, first = -1, anymatched = 0;
            uint32_t sumdmg = 0, earliest = 0xffffffffu;
            for (int k = 0; k < n; k++) {
                int i = (G.pending_next - n + k) & 15;
                if (!G.pending_hits[i].used || G.pending_hits[i].used != 1 || G.pending_hits[i].enemy != en) continue;
                if (first < 0) first = i;
                cnt++;
                sumdmg += G.pending_hits[i].damage;
                if (G.pending_hits[i].contact_tick < earliest) earliest = G.pending_hits[i].contact_tick;
                if (G.pending_hits[i].attr >= 1) anymatched = 1;
            }
            for (int k = 0; k < n; k++) {
                int i = (G.pending_next - n + k) & 15;
                if (G.pending_hits[i].used == 1 && G.pending_hits[i].enemy == en) G.pending_hits[i].used = 2;
            }
            if (cnt > 0) {
                G.apply_pending_count = (uint32_t)cnt;
                G.apply_now_id = ++G.settle_seq;
                G.apply_contact_tick = earliest == 0xffffffffu ? 0 : earliest;
                if (cnt == 1) {
                    typeof(G.pending_hits[0]) *ph = &G.pending_hits[first];
                    G.apply_detail = ph->detail;
                    G.apply_attr = (uint32_t)ph->attr;
                    G.apply_part = ph->part; G.apply_damage = ph->damage; G.apply_kind = ph->kind;
                    G.apply_attack = ph->attack; G.apply_owner = ph->owner; G.apply_num = ph->attack_number;
                    G.apply_motion = ph->motion_value; G.apply_ackind = ph->attack_kind; G.apply_atype = ph->attack_type;
                    G.apply_shooter = ph->shooter; G.apply_instance = ph->instance;
                    if (ph->instance) {
                        // Count per instance, not "last instance": an interleaved attack B settling first must not
                        // reset A's count while A still has pending hits (feedback #3).
                        G.apply_hit_index = inst_cnt_next(ph->instance);
                        G.inst_hit_last = ph->instance;
                        G.inst_hit_count = G.apply_hit_index;
                    }
                    hit_player_match(G.apply_owner, &G.apply_attacker_slot, &G.apply_is_local);
                } else {
                    G.apply_aggregate = 1;
                    G.apply_attr = anymatched ? 2 : 0;
                    G.apply_damage = sumdmg;
                }
            }
        }
    }
}

// ---- event helpers / L1 initialization ----

// WASM event callback kinds for MHGU points (host.frame=1 / host.settings_save=2 are handled by L0).
int rm_gameplay_event_kind(const char *name) {
    if (!name) return 9;
    if (!strcmp(name, "game.update")) return 3;
    if (!strcmp(name, "game.hit")) return 4;
    if (!strcmp(name, "game.monster.apply")) return 5;
    if (!strcmp(name, "game.monster.aggro")) return 6;
    if (!strcmp(name, "game.reaction.rank")) return 7;
    if (!strcmp(name, "game.net.action")) return 8;
    if (!strcmp(name, "game.equip.lookup")) return 9;
    if (!strcmp(name, "game.hit.damage")) return 10;
    if (!strcmp(name, "game.equip.icon_rect")) return 11;
    if (!strcmp(name, "game.equip.icon_set")) return 12;
    if (!strcmp(name, "game.hit.settle")) return 13;
    if (!strcmp(name, "game.model.draw")) return 14;
    return 9;
}

int rm_gameplay_is_tracking_addr(uint32_t addr) {
    return addr && (addr == G.track_update_addr || addr == G.track_hit_addr || addr == G.track_damage_addr ||
                    addr == G.track_apply_addr);
}

int rm_gameplay_is_apply_addr(uint32_t addr) { return addr && addr == G.track_apply_addr; }
int rm_gameplay_apply_pending(void) { return G.apply_pending_count > 0; }

// L0 already checks active/addr/mod_skip; L1 adds the MHGU settle alias rule (game.hit.settle only when pending).
int rm_gameplay_hook_allowed(uint32_t point_id, int is_apply, int apply_pending) {
    if (is_apply && point_id == G.hit_settle_point_id && !apply_pending) return 0;
    return 1;
}

// MHGU apply point emits game.monster.apply and (when pending hits were consumed) the game.hit.settle alias.
int rm_gameplay_event_names(uint32_t addr, int apply_pending, const char **out, int max) {
    if (addr && addr == G.track_apply_addr) {
        int n = 0;
        if (max > 0) out[n++] = "game.monster.apply";
        if (apply_pending && n < max) out[n++] = "game.hit.settle";
        return n;
    }
    return -1;
}

void rm_gameplay_reset(void) { memset(&G, 0, sizeof G); t_contact_seq = 0; }

// Register the MHGU 1.4.0 named points with the generic L0 point table (base 0x200000; offsets from main text).
void rm_gameplay_init(void) {
    rm_gameplay_reset();
    G.track_update_addr = rm_host_point_register("game.update", 0x3DA8FCu, 1);
    G.track_hit_addr = rm_host_point_register("game.hit", 0x170968u, 2);
    G.track_apply_addr = rm_host_point_register("game.monster.apply", 0x97DDCu, 3);
    rm_host_point_register("game.monster.aggro", 0x9DD40u, 4);
    rm_host_point_register("game.reaction.rank", 0x67254u, 5);
    rm_host_point_register("game.net.action", 0x1FF308u, 6);
    rm_host_point_register("game.equip.lookup", 0x13C208u, 7);
    G.track_damage_addr = rm_host_point_register("game.hit.damage", 0x9D6F8u, 8);
    rm_host_point_register("game.equip.icon_rect", 0x560918u, 9);
    rm_host_point_register("game.equip.icon_set", 0x56E6A8u, 10);
    rm_host_point_register("game.hit.settle", 0x97DDCu, 11);
    rm_host_point_register("game.model.draw", 0x894FF0u, 12);
    rm_host_point_register("game.model.before_draw", 0x894FF0u, 13);
    rm_host_point_register("game.model.after_draw", 0x894FF0u, 14);
    rm_host_point_register("game.model.stage_draw", 0x51BED0u, 15);
    // Render/model/actor functions used by the external MHGURecomp Multiplayer Visual Sync Forge plugin (run190).
    rm_host_point_register("game.model.draw_model", 0x93B124u, 16);
    rm_host_point_register("game.model.pose_a", 0x955C84u, 17);
    rm_host_point_register("game.model.pose_b", 0x956AA0u, 18);
    rm_host_point_register("game.actor.draw", 0x539DA4u, 19);
    rm_host_point_register("game.item.effect", 0x2FAFC4u, 20);
    rm_host_point_register("game.model.start_clip", 0x954640u, 21);
    G.hit_damage_point_id = 8;
    G.hit_settle_point_id = 11;
    G.track_enabled = (G.track_hit_addr && G.track_damage_addr && G.track_apply_addr) ? 1 : 0;
}

void rm_gameplay_enable_tracking(void) {
    if (!G.track_enabled) return;
    rm_host_enable_tracking(G.track_hit_addr);
    rm_host_enable_tracking(G.track_damage_addr);
    rm_host_enable_tracking(G.track_apply_addr);
    rm_host_enable_tracking(G.track_update_addr);
}

