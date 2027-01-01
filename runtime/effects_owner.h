// V18/U32 host-facing effects owner bridge (internal; not a mod API).
//
// The optional EFFEKSEER=1 Windows build compiles runtime/effects/mailbox.inc into the host; mailbox.inc
// installs an RmEffectsOwnerOpsV1 table here at static-initialization time. Default builds (Linux, Windows
// without EFFEKSEER=1) never install ops, so every query below reports 0 / -1 and nothing is counted.
//
// An "owner" is one live F21 client token (opened with F21Api.open()). open() captures an opaque host tag from
// the getter installed with rm_effects_owner_set_host_tag() -- the host returns the native mod currently
// running on this thread (rmod_init / rmod_shutdown / hook / event callbacks). Revoking a tag closes only the
// owners opened under that tag: their plays are stopped, an in-flight staged route is cancelled and the client
// slot is cleared; other tags keep running. Committed F22 residents are reclaimed by the render side after
// their last GPU use retires (hot22), so effects_owner_state_count() stays non-zero until then.
#ifndef MHGU_EFFECTS_OWNER_H
#define MHGU_EFFECTS_OWNER_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct RmEffectsOwnerOpsV1 {
    uint32_t size;    // sizeof(RmEffectsOwnerOpsV1)
    uint32_t version; // 1
    int (*owner_count)(void);                      // live F21 owner tokens (open clients)
    int (*state_count)(void);                      // owners + pending staged job + committed F22 residents
    int (*revoke_tag)(void *tag);                  // close every owner tagged tag; -1 for NULL tag, else revoked count
    int (*snapshot)(void **tags, int max);         // tags of live owners ordered by token; returns total owners
    void (*set_tag_getter)(void *(*getter)(void)); // host getter for the currently running native mod (lock-free)
} RmEffectsOwnerOpsV1;

// Implemented in runtime/effects/owner_bridge.c (always linked). Called by the effects module once at startup
// (ops != NULL) or by tests to replace/clear the table (ops == NULL clears it).
void rm_effects_owner_install(const RmEffectsOwnerOpsV1 *ops);

// Host: getter returns the opaque tag of the native mod currently running on this thread, or NULL.
void rm_effects_owner_set_host_tag(void *(*getter)(void));

// Internal, optional playback service. WASM has no native callback context:
// pass the owning RmMod explicitly, without changing the native tag getter.
struct RmNativeEffectsV1;
struct F8Frame;
typedef struct RmEffectsPlayback {
    const struct RmNativeEffectsV1 *api;
    uint64_t (*open_tagged)(void *tag);
    int (*valid_view)(const struct F8Frame *view);
    int (*staging_busy)(void);
} RmEffectsPlayback;
void rm_effects_playback_install(const RmEffectsPlayback *service);
const RmEffectsPlayback *rm_effects_playback(void);

int rm_effects_owner_count(void);
int rm_effects_owner_state_count(void);
int rm_effects_owner_revoke_tag(void *tag);
// Returns the total number of live owners; writes up to `max` tags (ordered by token) when tags != NULL.
int rm_effects_owner_snapshot(void **tags, int max);

#ifdef __cplusplus
}
#endif

#endif
