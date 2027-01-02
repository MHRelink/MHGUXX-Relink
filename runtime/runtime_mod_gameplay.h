// L1 MHGU Gameplay Framework <-> L0 host boundary (internal, not a mod-facing ABI).
//
// L0 (runtime/runtime_mod.c) owns the generic hook/event/point dispatch, guest access, settings/UI and ABI tables.
// L1 (runtime/runtime_mod_gameplay.c) owns MHGU semantics: the game.* named-point addresses, P5 hit settlement
// tracking / rm.hit_context, equip icon hooks and their pending/apply tracking state. Dependency direction is
// L1 -> L0 only; L0 calls the rm_gameplay_* entry points below and exposes only the generic services it needs here.
// docs/RUNTIME-MODS-ARCHITECTURE.md; no RmHostApi/v17 layout change.
#pragma once
#include <stdint.h>
#include "mod_native_gameplay.h"

#ifdef __cplusplus
extern "C" {
#endif

// ---- L0 services used by L1 (implemented in runtime/runtime_mod.c) ----
// Register a generic named point: resolves main_text + off through dispatch_lookup and returns the address (0 if not
// a recompiled function in this build). L0 owns the point table/lookup; the MHGU names/offsets/IDs live in L1.
uint32_t rm_host_point_register(const char *name, uint32_t off, int id);
// Opt a named point into the host's "tracking-only interception" / fnhook update path (tracking while mods load).
void rm_host_enable_tracking(uint32_t addr);

// ---- L1 entry points called by L0 ----
void rm_gameplay_reset(void);
void rm_gameplay_init(void);             // registers MHGU named points + resets hit tracking state
void rm_gameplay_enable_tracking(void);  // installs fnhook tracking after the host is active
int rm_gameplay_is_tracking_addr(uint32_t addr);
int rm_gameplay_is_apply_addr(uint32_t addr);
int rm_gameplay_apply_pending(void);
// Scope tracking across both subscribed and tracking-only dispatch. Internal to the host.
__attribute__((visibility("hidden"))) int rm_gameplay_hook_save(uint32_t addr, uint32_t *previous);
__attribute__((visibility("hidden"))) void rm_gameplay_hook_restore(uint32_t previous);
void rm_gameplay_hook_enter(const uint32_t args[4], uint32_t addr, uint32_t sp);  // tracking before hook dispatch
void rm_gameplay_sync_call(uint32_t addr, const uint32_t args[4]);   // keep pending hit args in sync with terminal args
int rm_gameplay_hook_allowed(uint32_t point_id, int is_apply, int apply_pending);
// Event names to emit at an address after hooks: returns count (0..2) for MHGU special points (monster.apply and the
// game.hit.settle alias) or -1 to let L0 use the generic point name.
int rm_gameplay_event_names(uint32_t addr, int apply_pending, const char **out, int max);
// WASM event callback kind for a game.* event name (3..15); L0 handles host.frame/host.settings_save itself.
int rm_gameplay_event_kind(const char *name);
// Fill the structured hit context for the active call (game.hit.damage pending / apply-stage settle).
int rm_gameplay_hit_context(uint32_t addr, int after, const uint32_t args[4], RmHitInfo *out, RmHitDetailV1 *detail);

#ifdef __cplusplus
}
#endif
