// Included by runtime_mod.c, shared by Lua and WASM even when WAMR is disabled.
#include <math.h>
#include "mod_native_effects.h"
#include "runtime_mod_effects.h"

_Static_assert(sizeof(RmFxPortV1) == 1036 && sizeof(RmFxFileV1) == 164, "wasm32 playback layout");
_Static_assert(RM_FX_PORTS == F8_MAX_EFFECTS && RM_FX_SLOTS == F8_CAP && RM_FX_FILES == F8_MAX_ASSETS,
               "playback limits");

typedef struct {
    RmFxFileV1 names[RM_FX_FILES];
    F8Asset items[RM_FX_FILES];
    uint32_t count, bytes;
} FxFiles;

typedef struct RmScriptFx {
    RmMod *auto_camera; // subscriber, or NULL for an explicit WASM view
    uint32_t handles[RM_FX_SLOTS];
    F8Pose poses[RM_FX_SLOTS];
    const RmEffectsPlayback *service;
    F21Api client;
    F22Api staging;
    FxFiles *files;
    uint32_t ports, next, retries, delay;
    uint64_t owner, ticket, ids[RM_FX_SLOTS];
    int attached, initial;
    RmFxReplyV1 reply;
} RmScriptFx;

// Only the host which actually installed a bank may tick or release it.
// Serialise teardown (including callback-error disable) with the frame pump.
// Never hold this lock across entry to guest code.
static bool fx_auto_camera;
static pthread_mutex_t fx_mu = PTHREAD_MUTEX_INITIALIZER;
static struct {
    const RmNativeEffectsV1 *bank;
    RmScriptFx *camera;
    uint32_t attached, pending_bytes, serial;
    float age;
} fx_shared = {.serial = RM_FX_PORTS};  // keep Lua handles distinct from effect keys

static void fx_free_files(RmScriptFx *f) {
    FxFiles *p = f->files;
    if (!p) return;
    for (uint32_t i = 0; i < p->count; ++i)
        rm_host_asset_free((void *)p->items[i].data);
    fx_shared.pending_bytes -= p->bytes;
    free(p);
    f->files = NULL;
}

static int fx_file_type(const char name[160]) {
    if (!memchr(name, 0, 160) || !name[0] || name[0] == '/' || name[0] == '.' ||
        strstr(name, "..") || strstr(name, "/.") || strstr(name, "//")) return -1;
    for (const char *c = name; *c; ++c)
        if (!((*c >= 'a' && *c <= 'z') || (*c >= 'A' && *c <= 'Z') ||
              (*c >= '0' && *c <= '9') || strchr("-_./", *c))) return -1;
    const char *ext = strrchr(name, '.');
    if (ext && !strcmp(ext, ".efkefc")) return 1;
    return ext && !strcmp(ext, ".png") ? 0 : -1;
}

// Only read trusted, prevalidated resources during registration. WASM supplies
// all groups in one manifest. Lua appends one group per load, relative to the
// directory of its root. A rejected group never invalidates an earlier load.
static int fx_files(RmMod *mod, RmScriptFx *f, const RmFxFileV1 *names, uint32_t n, const char *dir) {
    if (!names || !n || n > RM_FX_FILES || f->ports >= RM_FX_PORTS) return 0;
    if (dir) {
        char full[160];
        if (!memchr(names[0].name, 0, sizeof names[0].name)) return 0;
        int len = snprintf(full, sizeof full, "%s%s", dir, names[0].name);
        if (len < 0 || (size_t)len >= sizeof full || fx_file_type(full) != 1) return 0;
    }
    if (!f->files && !(f->files = calloc(1, sizeof(FxFiles)))) return 0;
    FxFiles *p = f->files;
    uint32_t first = p->count, groups = 0, roots = 0, bytes = 0;
    if (n > RM_FX_FILES - first) return 0;
    memcpy(p->names + first, names, n * sizeof(RmFxFileV1));
    for (uint32_t i = first; i < first + n; ++i) {
        RmFxFileV1 *a = &p->names[i];
        int root = fx_file_type(a->name);
        if (root < 0 || (dir && a->port) || a->port >= RM_FX_PORTS - f->ports || a->port > groups ||
            (i > first && a->port + f->ports < p->names[i - 1].port)) return 0;
        if (a->port == groups) ++groups;
        if (root) {
            if (roots & (1u << a->port)) return 0;
            roots |= 1u << a->port;
        }
        a->port += f->ports;
        for (uint32_t j = first; j < i; ++j)
            if (a->port == p->names[j].port && !strcmp(a->name, p->names[j].name)) return 0;
        p->items[i] = (F8Asset){a->port, (uint32_t)root, a->name, NULL, 0};
    }
    if (roots != (1u << groups) - 1) return 0;
    for (uint32_t i = first; i < first + n; ++i) {
        F8Asset *a = &p->items[i];
        char path[352];
        int k = dir ? snprintf(path, sizeof path, "effects/%s%s", dir, a->name)
                    : snprintf(path, sizeof path, "effects/%u/%s", a->group, a->name);
        void *data = NULL;
        int len = 0;
        if (k < 0 || (size_t)k >= sizeof path || strlen(mod->dir) + 2 + (size_t)k > PATH_MAX ||
            rm_host_asset_read(mod, path, &data, &len)) goto reject;
        if (len <= 0 || len > 4 * 1024 * 1024 || fx_shared.pending_bytes + bytes + len > 16u * 1024 * 1024 ||
            (!a->root && (len < 8 || memcmp(data, "\x89PNG\r\n\x1a\n", 8)))) {
            rm_host_asset_free(data);
            goto reject;
        }
        a->data = data;
        a->bytes = (uint32_t)len;
        bytes += a->bytes;
        ++p->count;
    }
    p->bytes += bytes;
    fx_shared.pending_bytes += bytes;
    f->ports += groups;
    return 1;
reject:
    while (p->count != first) rm_host_asset_free((void *)p->items[--p->count].data);
    return 0;
}

// Native clients may close after the last script client. Retry a deferred
// release at host shutdown, never release a bank installed by another provider.
static void fx_release(void) {
    const RmNativeEffectsV1 *fx = fx_shared.bank;
    if (!fx || fx_shared.attached) return;
    if (fx->release() != -4) {
        fx_shared.bank = NULL;
        fx_shared.camera = NULL;
        fx_shared.age = 0;
    }
}

static void fx_detach(RmMod *mod, int reason) {
    RmScriptFx *f = mod->effects;
    if (f->owner) rm_effects_owner_revoke_tag(mod);
    f->owner = f->ticket = 0;
    fx_free_files(f);
    if (fx_shared.camera == f) fx_shared.camera = NULL;
    if (f->attached) --fx_shared.attached;
    f->attached = 0;
    f->reply.state = reason;
    f->reply.needs_view = f->reply.ready_ports = f->reply.active_slots = 0;
    memset(f->reply.result, 0, sizeof f->reply.result);
    fx_release();
}

static const RmNativeEffectsV1 *fx_api(void) {
    const RmEffectsPlayback *s = rm_effects_playback();
    if (!s || !s->api || !s->open_tagged || !s->valid_view || !s->staging_busy) return NULL;
    const RmNativeEffectsV1 *fx = s->api;
    return fx->size >= sizeof *fx && fx->abi == RM_EFFECTS_ABI_V1 ? fx : NULL;
}

int rm_script_fx_available(void) { return fx_api() != NULL; }

// A script cannot publish resources once its registration window has ended.
// Lua supplies a directory and a single group. WASM supplies its complete table.
int rm_script_fx_load(RmMod *mod, const RmFxFileV1 *names, uint32_t n, const char *dir, RmFxReplyV1 *reply) {
    const RmNativeEffectsV1 *fx = fx_api();
    if (!fx || !mod || mod->active || mod->failed || mod->rollback_done) return RM_FX_UNAVAILABLE;
    int result = RM_FX_BAD_FILES;
    pthread_mutex_lock(&fx_mu);
    RmScriptFx *f = mod->effects;
    if (!f) {
        if (!(f = calloc(1, sizeof *f))) { result = RM_FX_UNAVAILABLE; goto done; }
        f->auto_camera = dir ? mod : NULL;
        f->service = rm_effects_playback();
        f->client = (F21Api){.bytes = sizeof f->client, .abi = 1};
        f->staging = (F22Api){.bytes = sizeof f->staging, .abi = 1};
        if (fx->clients(&f->client) || fx->staging(&f->staging)) { result = RM_FX_UNAVAILABLE; goto done; }
        f->reply.state = RM_FX_WAITING;
        f->reply.needs_view = fx->status() == F8_EMPTY;
    } else if (!dir || f->attached || f->reply.state <= 0) goto done;
    if (!fx_files(mod, f, names, n, dir)) goto done;
    if (f->auto_camera && !mod->effects && rm_host_camera_watch(mod)) goto done;
    mod->effects = f;
    result = (int)f->ports;
done:
    if (reply) *reply = result > 0 ? f->reply : (RmFxReplyV1){.state = result};
    if (f && !mod->effects) {
        fx_free_files(f);
        free(f);
    }
    pthread_mutex_unlock(&fx_mu);
    return result;
}

void rm_script_fx_disable(RmMod *mod) {
    if (!mod || !mod->effects) return;
    pthread_mutex_lock(&fx_mu);
    fx_detach(mod, RM_FX_UNAVAILABLE);
    pthread_mutex_unlock(&fx_mu);
}

void rm_script_fx_close(RmMod *mod) {
    rm_script_fx_disable(mod);
    free(mod->effects);
    mod->effects = NULL;
}

static void fx_shutdown(void) {
    pthread_mutex_lock(&fx_mu);
    fx_release();
    pthread_mutex_unlock(&fx_mu);
    fx_auto_camera = false;
}

// F22 accepts one group at a time. Check before asking it to copy any
// bytes. Back off only if a concurrent submit still wins the race.
static void fx_stage(RmScriptFx *f) {
    if (f->next == f->ports) return;
    if (f->delay) { --f->delay; return; }
    if (!f->ticket) {
        if (f->service->staging_busy()) return;
        FxFiles *p = f->files;
        uint32_t i = 0, n = 0;
        while (i < p->count && p->names[i].port != f->next) ++i;
        while (i + n < p->count && p->names[i + n].port == f->next)
            p->items[i + n++].group = 0;
        int rc = f->staging.stage(f->owner, f->next, &p->items[i], n, &f->ticket);
        if (rc == -11 && f->retries < 4) {
            f->delay = 8u << f->retries++;
            return;
        }
        if (!rc && f->ticket) return;
        f->reply.failed_ports |= 1u << f->next;
    } else {
        uint32_t dest = 0;
        int rc = f->staging.result(f->owner, f->ticket, &dest);
        if (!rc) return;
        if (rc == 1 && dest < RM_FX_PORTS) f->reply.ready_ports |= 1u << f->next;
        else f->reply.failed_ports |= 1u << f->next;
    }
    f->ticket = 0;
    f->retries = 0;
    if (++f->next == f->ports) fx_free_files(f);
}

static int fx_view(RmScriptFx *f, const RmFxViewV1 *v, F8Frame *frame) {
    if (!(v->step >= 0 && v->step <= 6)) return 0;
    *frame = (F8Frame){.bytes = sizeof *frame, .age = fx_shared.age + v->step,
                       .nearZ = v->near_z, .farZ = v->far_z, .sx = v->sx, .sy = v->sy};
    memcpy(frame->eye, v->eye, sizeof frame->eye);
    memcpy(frame->forward, v->forward, sizeof frame->forward);
    memcpy(frame->up, v->up, sizeof frame->up);
    return f->service->valid_view(frame);
}

static void fx_advance(RmMod *mod, const F8Frame *view) {
    RmScriptFx *f = mod->effects;
    const RmNativeEffectsV1 *fx = f->service->api;
    int state = fx->status();
    if (state == F8_EMPTY && !f->attached) {
        // Joining an existing provider never requires a camera. A module
        // without one cannot bootstrap a bank and strand it in PRIME.
        f->reply.needs_view = 1;
        if (!view) return;
        int rc = fx->bank(f->files->items, f->files->count);
        if (rc == -5) return; // another provider won the race
        if (rc) { fx_detach(mod, RM_FX_BAD_FILES); return; }
        fx_free_files(f);
        f->initial = 1;
        fx_shared.bank = fx;
        state = fx->status();
    }
    if ((state != F8_LOADING && state != F8_PRIME && state != F8_READY) ||
        (f->owner && state != F8_READY)) {
        fx_detach(mod, RM_FX_UNAVAILABLE);
        return;
    }
    if (!f->attached) {
        f->attached = 1;
        ++fx_shared.attached;
    }
    f->reply.needs_view = fx_shared.bank && (!fx_shared.camera || fx_shared.camera == f);
    if (f->reply.needs_view) {
        if (!view) fx_shared.camera = NULL;
        else if (fx->tick(view)) { fx_detach(mod, RM_FX_UNAVAILABLE); return; }
        else {
            fx_shared.age = view->age;
            fx_shared.camera = f;
        }
    }
    if (state != F8_READY) return;
    if (!f->owner) {
        f->owner = f->service->open_tagged(mod);
        if (!f->owner) { fx_detach(mod, RM_FX_UNAVAILABLE); return; }
        if (f->initial) {
            for (uint32_t i = 0; i < f->ports; ++i) {
                if (!f->client.bind(f->owner, i, i)) f->reply.ready_ports |= 1u << i;
                else f->reply.failed_ports |= 1u << i;
            }
            f->next = f->ports;
        }
    }
    fx_stage(f);
    if (f->reply.ready_ports) f->reply.state = RM_FX_READY;
    else if (f->next == f->ports) fx_detach(mod, RM_FX_UNAVAILABLE);
}

static void fx_poll(RmScriptFx *f) {
    f->reply.active_slots = 0;
    for (unsigned i = 0; i < RM_FX_SLOTS; ++i) {
        if (!f->ids[i]) continue;
        F8Query q;
        if (f->client.poll(f->owner, f->ids[i], &q)) f->ids[i] = 0;
        else f->reply.active_slots |= 1u << i;
    }
}

static int fx_valid_command(const RmFxCommandV1 *c) {
    if (c->slot >= RM_FX_SLOTS || c->op < RM_FX_PLAY || c->op > RM_FX_TRANSFORM) return 0;
    if (c->op == RM_FX_PLAY) {
        if (c->index >= RM_FX_PORTS || (c->flags & ~(RM_FX_WITH_INPUTS | RM_FX_WITH_TINT))) return 0;
    } else if (c->flags || (c->op == RM_FX_TRIGGER && c->index >= 4)) return 0;
    if (c->op == RM_FX_PLAY || c->op == RM_FX_MOVE || c->op == RM_FX_TRANSFORM) {
        if (!isfinite(c->x) || !isfinite(c->y) || !isfinite(c->z) || !isfinite(c->yaw) ||
            !isfinite(c->scale) || !isfinite(c->gain) || !isfinite(c->speed)) return 0;
    }
    if (c->op == RM_FX_INPUTS || (c->flags & RM_FX_WITH_INPUTS))
        for (int i = 0; i < 4; ++i) if (!isfinite(c->inputs[i])) return 0;
    if (c->flags & RM_FX_WITH_TINT)
        for (int i = 0; i < 3; ++i) if (!isfinite(c->rgb[i])) return 0;
    if (c->op == RM_FX_TRANSFORM)
        for (int i = 0; i < 3; ++i)
            for (int j = 0; j < 3; ++j) if (!isfinite(c->axes[i][j])) return 0;
    return 1;
}

static bool fx_has_camera(void) {
    RmScriptFx *c = fx_shared.camera;
    if (!fx_shared.bank) return true; // Native provider owns its clock.
    if (!c) return false;
    if (!c->auto_camera) return true;
    // The frame pump invalidates the snapshot before host.frame, but ticks
    // the effects bank afterwards. A recent tick alone can already be stale.
    RmCameraV1 view = {.size = sizeof view, .version = 1};
    return rm_host_camera_read(c->auto_camera, &view) == 0;
}

static int fx_command(RmScriptFx *f, const RmFxCommandV1 *c) {
    if (!f->owner) return RM_FX_NOT_READY;
    uint64_t id = f->ids[c->slot];
    F8Pose pose = {c->x, c->y, c->z, c->yaw, c->scale, c->gain, c->speed};
    if (c->op == RM_FX_PLAY) {
        if (!(f->reply.ready_ports & (1u << c->index)) || !fx_has_camera()) return RM_FX_NOT_READY;
        if (id) return RM_FX_BUSY;
        const float *inputs = c->flags & RM_FX_WITH_INPUTS ? c->inputs : NULL;
        if (c->flags & RM_FX_WITH_TINT) {
            F25Tint tint = {sizeof tint, c->rgb[0], c->rgb[1], c->rgb[2]};
            id = f->service->api->play_tinted(f->owner, c->index, c->seed, &pose, inputs, &tint);
        } else id = f->client.play(f->owner, c->index, c->seed, &pose, inputs);
        if (!id) return RM_FX_DECLINED;
        f->ids[c->slot] = id;
        f->reply.active_slots |= 1u << c->slot;
        return RM_FX_ACCEPTED;
    }
    if (!id) return RM_FX_STALE;
    int rc;
    if (c->op == RM_FX_TRANSFORM) {
        F30Transform t = {.bytes = sizeof t, .pose = pose};
        memcpy(t.axes, c->axes, sizeof t.axes);
        rc = f->service->api->transform(f->owner, id, &t);
    } else if (c->op == RM_FX_INPUTS) rc = f->client.inputs(f->owner, id, c->inputs);
    else if (c->op == RM_FX_TRIGGER) rc = f->client.trigger(f->owner, id, c->index);
    else {
        static const uint32_t ops[] = {0, 0, F8_MOVE, F8_PAUSE, F8_RESUME, F8_TAIL, F8_STOP};
        rc = f->client.edit(f->owner, id, ops[c->op], c->op == RM_FX_MOVE ? &pose : NULL);
    }
    return rc ? RM_FX_DECLINED : RM_FX_ACCEPTED;
}

// Only host.frame participates. Snapshot a complete batch before any side
// effect. Ignore duplicates; never buffer a failed play for a later frame.
uint32_t rm_script_fx_batch(RmMod *mod, RmFxPortV1 *port) {
    RmScriptFx *f = mod->effects;
    uint32_t ack = 0;
    pthread_mutex_lock(&fx_mu);
    if (f->reply.state <= 0) goto done;
    if (!port || port->size != sizeof *port || port->abi != RM_FX_ABI_V1) {
        fx_detach(mod, RM_FX_BAD_PORT);
        goto done;
    }
    if (port->sequence == f->reply.completed) goto done;
    RmFxPortV1 p;
    memcpy(&p, port, offsetof(RmFxPortV1, commands));
    uint32_t next = f->reply.completed == UINT32_MAX ? 1 : f->reply.completed + 1;
    if (p.sequence != next) {
        fx_detach(mod, RM_FX_BAD_PORT);
        goto done;
    }
    F8Frame view;
    int valid = p.count <= RM_FX_BATCH && p.has_view <= 1 && (!p.has_view || fx_view(f, &p.view, &view));
    if (valid && p.count) memcpy(p.commands, port->commands, p.count * sizeof p.commands[0]);
    for (uint32_t i = 0; valid && i < p.count; ++i)
        valid = fx_valid_command(&p.commands[i]);
    if (valid) fx_advance(mod, p.has_view ? &view : NULL);
    if (f->owner) fx_poll(f);
    for (uint32_t i = 0; i < RM_FX_BATCH; ++i)
        f->reply.result[i] = i >= p.count ? 0 : valid ? fx_command(f, &p.commands[i]) : RM_FX_INVALID;
    f->reply.completed = p.sequence;
    if (p.count) ack = p.sequence;
done:
    if (port) memcpy(&port->reply, &f->reply, sizeof f->reply);
    pthread_mutex_unlock(&fx_mu);
    return ack;
}

// Consume the same validated snapshot as rm.camera(), without entering Lua.
static bool fx_camera(RmMod *mod, RmFxViewV1 *view, float dt) {
    RmCameraV1 c = {.size = sizeof c, .version = 1};
    if (rm_host_camera_read(mod, &c)) return false;
    *view = (RmFxViewV1){.step = dt, .near_z = c.near_z, .far_z = c.far_z, .sx = c.proj[0], .sy = c.proj[5]};
    memcpy(view->eye, c.eye, sizeof view->eye);
    memcpy(view->up, c.up, sizeof view->up);
    memcpy(view->forward, c.forward, sizeof view->forward);
    return true;
}

// Called after host.frame so existing explicit clocks keep priority. Only
// one automatic provider can advance the shared bank. No Lua callback, file
// or resource allocation is needed just to drive the camera each frame.
static void fx_frame(float dt) {
    if (!fx_auto_camera) return;
    RmFxViewV1 v;
    bool sampled = false, captured = false;
    pthread_mutex_lock(&fx_mu);
    for (int i = 0; i < H->nmods; ++i) {
        RmMod *mod = H->mods[i];
        if (!mod || !mod->effects || mod->is_wasm || mod_skip(mod)) continue;
        RmScriptFx *f = mod->effects;
        if (f->reply.state <= 0) continue;
        F8Frame frame;
        bool candidate = !fx_shared.camera || fx_shared.camera == f;
        if (candidate && !sampled) {
            captured = fx_camera(mod, &v, dt);
            sampled = true;
        }
        bool use = candidate && captured && fx_view(f, &v, &frame);
        fx_advance(mod, use ? &frame : NULL);
        if (f->owner) fx_poll(f);
    }
    pthread_mutex_unlock(&fx_mu);
}

static int fx_ready(RmScriptFx *f, uint32_t effect) {
    if (!f || !effect || effect > f->ports) return RM_FX_INVALID;
    if (f->reply.state <= 0 || (f->reply.failed_ports & (1u << (effect - 1)))) return RM_FX_DECLINED;
    if (!(f->reply.ready_ports & (1u << (effect - 1))) || f->service->api->status() != F8_READY)
        return RM_FX_NOT_READY;
    if (!fx_has_camera()) return RM_FX_NOT_READY;
    return RM_FX_ACCEPTED;
}

int rm_script_fx_ready(RmMod *mod, uint32_t effect) {
    pthread_mutex_lock(&fx_mu);
    int rc = fx_ready(mod->effects, effect);
    pthread_mutex_unlock(&fx_mu);
    return rc;
}

// Lua numbers must never carry engine IDs. Issue positive, non-reused
// 31-bit handles and look them up only in this mod. NULL is a liveness query.
int rm_script_fx_op(RmMod *mod, uint32_t handle, RmFxCommandV1 *c) {
    int rc = RM_FX_STALE;
    pthread_mutex_lock(&fx_mu);
    RmScriptFx *f = mod->effects;
    if (!f || f->reply.state <= 0 || H->shutting_down) goto done;
    uint32_t i = 0;
    if (c && c->op == RM_FX_PLAY) {
        rc = fx_ready(f, handle);
        if (rc == RM_FX_ACCEPTED && (!f->owner || mod_skip(mod))) rc = RM_FX_NOT_READY;
        if (rc != RM_FX_ACCEPTED) goto done;
        while (i < RM_FX_SLOTS && f->ids[i]) ++i;
        if (i == RM_FX_SLOTS || fx_shared.serial == INT32_MAX) { rc = RM_FX_BUSY; goto done; }
        c->index = handle - 1;
    } else {
        if (!f->owner || mod_skip(mod)) goto done;
        while (i < RM_FX_SLOTS && (!f->ids[i] || f->handles[i] != handle)) ++i;
        if (i == RM_FX_SLOTS) goto done;
        if (!c) {
            F8Query q;
            if (!f->client.poll(f->owner, f->ids[i], &q)) rc = RM_FX_ACCEPTED;
            else f->ids[i] = 0;
            goto done;
        }
        if (c->op == RM_FX_MOVE) {
            c->scale = f->poses[i].scale;
            c->gain = f->poses[i].gain;
            c->speed = f->poses[i].speed;
            if (isnan(c->yaw)) c->yaw = f->poses[i].yaw;
        }
    }
    c->slot = i;
    rc = fx_valid_command(c) ? fx_command(f, c) : RM_FX_INVALID;
    if (rc != RM_FX_ACCEPTED) goto done;
    if (c->op == RM_FX_PLAY || c->op == RM_FX_MOVE)
        f->poses[i] = (F8Pose){c->x, c->y, c->z, c->yaw, c->scale, c->gain, c->speed};
    if (c->op == RM_FX_PLAY) rc = (int)(f->handles[i] = ++fx_shared.serial);
done:
    pthread_mutex_unlock(&fx_mu);
    return rc;
}
