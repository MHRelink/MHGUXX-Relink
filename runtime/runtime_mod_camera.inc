// Included by runtime_mod.c. Share the existing scene/FSR capture with mods.
// No new camera hooks, jitter changes, or guest reads from a mod callback.
#include <math.h>
#ifdef _WIN32
#undef near
#undef far
#endif

_Static_assert(sizeof(RmCameraV1) == 200 && offsetof(RmCameraV1, view) == 24, "camera snapshot layout");

static bool camera_watched;
static uint64_t camera_start_seq, camera_pump;
static RmCameraV1 camera_snapshot;
static pthread_mutex_t camera_mu = PTHREAD_MUTEX_INITIALIZER;

int rm_host_camera_watch(RmMod *mod) {
    if (!mod || mod->active || mod->failed || mod->rollback_done ||
        H->shutting_down || g_stage != RM_STAGE_REGISTER) return -1;
    mod->camera_watch = true;
    return 0;
}

static void camera_start(void) {
    for (int i = 0; i < H->nmods; ++i) {
        RmMod *m = H->mods[i];
        if (mod_skip(m) || !m->camera_watch) continue;
        camera_start_seq = camjit_seq();
        camjit_watch_scene(); // idempotent, respects other detours
        camera_watched = true;
        return;
    }
}

static void camera_reset(void) {
    camera_watched = false;
    pthread_mutex_lock(&camera_mu);
    camera_snapshot = (RmCameraV1){0};
    pthread_mutex_unlock(&camera_mu);
}

static bool camera_recent(uint64_t now, uint64_t then) {
    return now >= then && now - then <= 1;
}

static int camera_decode(const CamRecord *c, uint64_t now, RmCameraV1 *out) {
    if (c->seq <= camera_start_seq || !camera_recent(now, c->present) ||
        !(c->near > 0 && c->far > c->near && isfinite(c->far)) ||
        !(c->proj[0] > 0 && c->proj[5] > 0 && c->proj[11] < 0 && c->proj[14] < 0) ||
        !(c->fovy > 0 && c->fovy < 3.141593f)) return 0;
    for (int i = 0; i < 16; ++i)
        if (!isfinite(c->view[i]) || !isfinite(c->proj[i])) return 0;

    // GU uses row vectors. The view columns are right, up and back.
    // Only invert a rigid view. Translation lives in its final row.
    const float *m = c->view;
    for (int i = 0; i < 3; ++i) {
        for (int j = 0; j <= i; ++j) {
            float dot = m[i]*m[j] + m[i+4]*m[j+4] + m[i+8]*m[j+8];
            if (!(fabsf(dot - (i == j)) < .002f)) return 0;
        }
        const float *row = m + 4*i;
        out->eye[i] = -(row[0]*m[12] + row[1]*m[13] + row[2]*m[14]);
        if (!isfinite(out->eye[i])) return 0;
        out->forward[i] = -row[2];
        out->up[i] = row[1];
    }
    memcpy(out->view, m, sizeof out->view);
    memcpy(out->proj, c->proj, sizeof out->proj);
    out->near_z = c->near;
    out->far_z = c->far;
    out->fovy = c->fovy;
    out->sequence = c->seq;
    out->present = c->present;
    return 1;
}

static void camera_frame(void) {
    CamRecord c;
    RmCameraV1 snapshot = {.size = sizeof snapshot, .version = 1};
    uint64_t now = g_present_count;
    if (!camjit_latest(&c) || !camera_decode(&c, now, &snapshot))
        snapshot = (RmCameraV1){.size = sizeof snapshot, .version = 1};
    pthread_mutex_lock(&camera_mu);
    camera_snapshot = snapshot;
    camera_pump = now;
    pthread_mutex_unlock(&camera_mu);
}

// Read a private copy. A capture at N-1 can be sampled at N and used by
// gameplay callbacks just before the N+1 pump. Never cache across a gap.
int rm_host_camera_read(RmMod *mod, RmCameraV1 *out) {
    if (!out || out->size < sizeof *out || out->version != 1) return -1;
    *out = (RmCameraV1){.size = sizeof *out, .version = 1};
    if (!mod || !mod->camera_watch || mod->failed || mod->rollback_done || H->shutting_down) return -1;
    if (mod_skip(mod)) return 1;
    pthread_mutex_lock(&camera_mu);
    if (camera_snapshot.sequence && camera_recent(g_present_count, camera_pump))
        *out = camera_snapshot;
    pthread_mutex_unlock(&camera_mu);
    return out->sequence ? 0 : 1;
}
