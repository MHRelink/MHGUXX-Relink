// WASM backend (WAMR) for Runtime Mods — Phase 2 MVP.
#pragma once
#include <stddef.h>
#include <stdint.h>
typedef struct RmMod RmMod;
int rm_wasm_available(void);
int rm_wasm_init(RmMod *mod, char *err, size_t errsz);
void rm_wasm_close(RmMod *mod);
void rm_wasm_effects_disable(RmMod *mod);
void rm_wasm_effects_shutdown(void);
void *rm_wasm_lookup(RmMod *mod, const char *export_name);
int rm_wasm_call_hook(RmMod *mod, void *fn, uint32_t call_id, int point_id, char *err, size_t errsz);
int rm_wasm_call_event(RmMod *mod, void *fn, int kind, char *err, size_t errsz);
int rm_wasm_call_action(RmMod *mod, void *fn, char *err, size_t errsz);
struct RmHudFrame;
int rm_wasm_call_hud(RmMod *mod, void *fn, const struct RmHudFrame *frame, char *err, size_t errsz);
