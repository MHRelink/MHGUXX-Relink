// Offline fake-host test for sdk/runtime-mod/examples/native-v18/native.c (no game or runtime required).
#include <stdio.h>
#include <string.h>

#include "native.c"

static int g_checks, g_fails;
#define CHECK(cond) do { \
    g_checks++; \
    if (!(cond)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); g_fails++; } \
} while (0)

typedef struct {
    int stage;
    RmLifecycleFn fn;
    void *user;
} FakeHook;

static FakeHook g_hooks[8];
static int g_nhooks;
static char g_last_log[256];

static void fake_log(const RmHostApi *api, int level, const char *msg) {
    (void)api;
    (void)level;
    snprintf(g_last_log, sizeof g_last_log, "%s", msg ? msg : "");
}

static int fake_cap_query(const RmHostApi *api, RmCapabilityQueryV1 *q) {
    (void)api;
    if (!q || q->size < sizeof *q || q->version != RM_NATIVE_CAPABILITY_V1) return -1;
    q->supported = 0;
    q->capability_version = 0;
    q->flags = 0;
    switch (q->capability_id) {
    case RM_CAP_LIFECYCLE_V1:
    case RM_CAP_ENVIRONMENT_V1:
    case RM_CAP_ICON16_V1:
    case RM_CAP_CONTENT32_CATALOG_V1:
        q->supported = 1;
        q->capability_version = 1;
        return 0;
    case RM_CAP_RENDER_EFFECTS_V1:
        return 0;
    default:
        return 0;
    }
}

static int fake_env_get(const RmHostApi *api, RmEnvironmentV1 *out) {
    (void)api;
    if (!out || out->size < sizeof *out || out->version != RM_NATIVE_ENVIRONMENT_V1) return -1;
    out->mode = RM_ENV_CLIENT;
    out->flags = 0;
    return 0;
}

static int fake_lifecycle_reg(const RmHostApi *api, const RmLifecycleOpsV1 *reg) {
    (void)api;
    if (!reg || reg->size < sizeof *reg || reg->version != RM_NATIVE_LIFECYCLE_V1 || !reg->fn) return -1;
    if (g_nhooks >= (int)(sizeof g_hooks / sizeof g_hooks[0])) return -1;
    g_hooks[g_nhooks++] = (FakeHook){(int)reg->stage, reg->fn, reg->user};
    return 0;
}

static void fire_stage(const RmHostApi *api, int stage) {
    for (int i = 0; i < g_nhooks; i++)
        if (g_hooks[i].stage == stage) g_hooks[i].fn(api, g_hooks[i].user, stage);
}

int main(void) {
    CHECK(rmod_abi_min() == 18 && rmod_abi_max() == 18);

    // 1. Old v17 host table must be rejected cleanly.
    RmHostApi old_api;
    memset(&old_api, 0, sizeof old_api);
    old_api.size = 992;
    old_api.version = 17;
    CHECK(rmod_init(&old_api) != 0);
    CHECK(strstr(rmod_last_error(), "v18") != NULL);

    // 2. Valid v18 host table initializes, registers 3 lifecycle hooks, and handles SETUP -> READY -> SHUTDOWN.
    RmHostApi api;
    memset(&api, 0, sizeof api);
    api.size = sizeof api;
    api.version = 18;
    api.log = fake_log;
    api.capability_query = fake_cap_query;
    api.lifecycle_register = fake_lifecycle_reg;
    api.environment_get = fake_env_get;

    g_nhooks = 0;
    CHECK(rmod_init(&api) == 0);
    CHECK(g_nhooks == 3);
    CHECK(strstr(g_last_log, "env=client icon16=1 effects=0 content32.catalog=1") != NULL);

    fire_stage(&api, RM_STAGE_SETUP);
    fire_stage(&api, RM_STAGE_READY);
    fire_stage(&api, RM_STAGE_SHUTDOWN);
    CHECK(g_stage_seen[RM_STAGE_SETUP] == 1);
    CHECK(g_stage_seen[RM_STAGE_READY] == 1);
    CHECK(g_stage_seen[RM_STAGE_SHUTDOWN] == 1);

    rmod_shutdown();
    CHECK(strstr(g_last_log, "native-v18 shutdown") != NULL);

    printf("native-v18-test: %d checks, %d failures\n", g_checks, g_fails);
    return g_fails ? 1 : 0;
}
