// Host-facing bridge for the optional EFFEKSEER=1 effects owner table (see runtime/effects_owner.h).
// Plain C, no dependencies: linked into every host build and into the host-only tests. Without the effects
// module no ops are installed and every call is an inert 0 / -1 (no ownership is counted).
#include "../effects_owner.h"

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

static const RmEffectsOwnerOpsV1 *g_effects_owner_ops;
static const RmEffectsPlayback *g_effects_playback;
static void *(*g_effects_owner_host_tag)(void);

static void *effects_owner_bridge_tag(void) {
    return g_effects_owner_host_tag ? g_effects_owner_host_tag() : NULL;
}

void rm_effects_owner_install(const RmEffectsOwnerOpsV1 *ops) {
    if (!ops) {
        g_effects_owner_ops = NULL;
        return;
    }
    if (ops->size < sizeof(*ops) || ops->version != 1 || !ops->owner_count || !ops->state_count ||
        !ops->revoke_tag || !ops->snapshot || !ops->set_tag_getter) return;
    g_effects_owner_ops = ops;
    ops->set_tag_getter(effects_owner_bridge_tag);
}

void rm_effects_owner_set_host_tag(void *(*getter)(void)) {
    g_effects_owner_host_tag = getter;
}

// Keep the internal service out of the desktop host's automatic exports.
__attribute__((visibility("hidden"))) void rm_effects_playback_install(const RmEffectsPlayback *service) {
    g_effects_playback = service;
}

__attribute__((visibility("hidden"))) const RmEffectsPlayback *rm_effects_playback(void) {
    return g_effects_owner_ops ? g_effects_playback : NULL;
}

int rm_effects_owner_count(void) {
    return g_effects_owner_ops ? g_effects_owner_ops->owner_count() : 0;
}

int rm_effects_owner_state_count(void) {
    return g_effects_owner_ops ? g_effects_owner_ops->state_count() : 0;
}

int rm_effects_owner_revoke_tag(void *tag) {
    return g_effects_owner_ops ? g_effects_owner_ops->revoke_tag(tag) : 0;
}

int rm_effects_owner_snapshot(void **tags, int max) {
    return g_effects_owner_ops ? g_effects_owner_ops->snapshot(tags, max) : 0;
}

#ifdef __cplusplus
}
#endif
