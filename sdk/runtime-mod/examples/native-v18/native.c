// Minimal Native ABI V18 example (kind=native):
//   - Declares ABI range [18, 18] via exports (rmod_abi_min/rmod_abi_max) and mod.ini.
//   - Probes required/optional capabilities via api->capability_query.
//   - Queries runtime environment via api->environment_get (RM_ENV_CLIENT).
//   - Registers SETUP / READY / SHUTDOWN lifecycle hooks via api->lifecycle_register.
//   - Resolves optional host exports rm_mod_ready_v1 / rm_mod_state_v1 via rm_native_lookup.h.
//
// Build (Linux):   cc -std=c11 -O2 -fPIC -shared -I../../../../runtime native.c -o native-v18.so
// Test (offline):  cc -std=c11 -O1 -Wall -Wextra -Werror -I../../../../runtime test.c -o native-v18-test && ./native-v18-test
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "mod_native.h"
#include "mod_native_lookup.h"

static const RmHostApi *g_api;
static const char *g_err;
static int g_stage_seen[5];

static int query_cap(const RmHostApi *api, uint32_t cap_id, RmCapabilityQueryV1 *out) {
    memset(out, 0, sizeof *out);
    out->size = sizeof *out;
    out->version = RM_NATIVE_CAPABILITY_V1;
    out->capability_id = cap_id;
    return api->capability_query(api, out);
}

static void on_lifecycle_stage(const RmHostApi *api, void *user, int stage) {
    (void)user;
    if (stage >= 0 && stage < 5) g_stage_seen[stage]++;
    if (!api || !api->log) return;
    static const char *const names[5] = {"pre_register", "register", "setup", "ready", "shutdown"};
    const char *name = (stage >= 0 && stage < 5) ? names[stage] : "unknown";
    char msg[128];
    snprintf(msg, sizeof msg, "native-v18: lifecycle stage=%s", name);
    api->log(api, 0, msg);
}

RM_NATIVE_EXPORT uint32_t rmod_abi_min(void) { return 18; }
RM_NATIVE_EXPORT uint32_t rmod_abi_max(void) { return 18; }
RM_NATIVE_EXPORT const char *rmod_last_error(void) { return g_err ? g_err : "native-v18 init failed"; }

RM_NATIVE_EXPORT int rmod_init(const RmHostApi *api) {
    g_api = api;
    g_err = NULL;
    memset(g_stage_seen, 0, sizeof g_stage_seen);

    if (!api || api->version < 18 || api->size < sizeof(RmHostApi)) {
        g_err = "native-v18 requires RmHostApi v18 (1016 bytes)";
        return 1;
    }
    if (!api->capability_query || !api->lifecycle_register || !api->environment_get) {
        g_err = "native-v18: missing v18 host table pointers";
        return 2;
    }

    // 1. Verify required v18 capabilities.
    RmCapabilityQueryV1 cap;
    if (query_cap(api, RM_CAP_LIFECYCLE_V1, &cap) != 0 || !cap.supported || cap.capability_version < 1) {
        g_err = "native-v18: lifecycle capability (0x0001) unavailable";
        return 3;
    }
    if (query_cap(api, RM_CAP_ENVIRONMENT_V1, &cap) != 0 || !cap.supported || cap.capability_version < 1) {
        g_err = "native-v18: environment capability (0x0002) unavailable";
        return 4;
    }

    // 2. Query runtime environment (currently RM_ENV_CLIENT = 1).
    RmEnvironmentV1 env;
    memset(&env, 0, sizeof env);
    env.size = sizeof env;
    env.version = RM_NATIVE_ENVIRONMENT_V1;
    if (api->environment_get(api, &env) != 0 || env.mode != RM_ENV_CLIENT) {
        g_err = "native-v18: unsupported runtime environment";
        return 5;
    }

    // 3. Probe optional capabilities (icon16, render.effects, content32.catalog).
    RmCapabilityQueryV1 c_icon, c_fx, c_cat32;
    int has_icon16 = query_cap(api, RM_CAP_ICON16_V1, &c_icon) == 0 && c_icon.supported;
    int has_fx = query_cap(api, RM_CAP_RENDER_EFFECTS_V1, &c_fx) == 0 && c_fx.supported;
    int has_cat32 = query_cap(api, RM_CAP_CONTENT32_CATALOG_V1, &c_cat32) == 0 && c_cat32.supported;

    // 4. Register lifecycle callbacks (SETUP -> READY -> SHUTDOWN).
    static const int stages[3] = {RM_STAGE_SETUP, RM_STAGE_READY, RM_STAGE_SHUTDOWN};
    for (int i = 0; i < 3; i++) {
        RmLifecycleOpsV1 reg;
        memset(&reg, 0, sizeof reg);
        reg.size = sizeof reg;
        reg.version = RM_NATIVE_LIFECYCLE_V1;
        reg.stage = (uint32_t)stages[i];
        reg.flags = 0;
        reg.fn = on_lifecycle_stage;
        reg.user = NULL;
        if (api->lifecycle_register(api, &reg) != 0) {
            g_err = "native-v18: lifecycle_register failed";
            return 6;
        }
    }

    // 5. Optional readiness/state export lookup (non-fatal if absent in a minimal fake host).
    int (*p_ready)(const RmHostApi *, const char *) =
        (int (*)(const RmHostApi *, const char *))rm_native_lookup(api, "rm_mod_ready_v1");
    int ready_now = p_ready ? p_ready(api, "native-v18") : -1;

    if (api->log) {
        char msg[192];
        snprintf(msg, sizeof msg,
                 "native-v18 loaded (env=client icon16=%d effects=%d content32.catalog=%d ready=%d)",
                 has_icon16, has_fx, has_cat32, ready_now);
        api->log(api, 0, msg);
    }
    return 0;
}

RM_NATIVE_EXPORT void rmod_shutdown(void) {
    if (g_api && g_api->log) g_api->log(g_api, 0, "native-v18 shutdown");
}
