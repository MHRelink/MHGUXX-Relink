// Included by runtime_mod_wasm.c, only with WAMR. The guest exports a buffer,
// never an engine callback. No optional DLL, symbol lookup or renderer headers.
#include "effects_owner.h"
#include "mod_native_effects.h"
#include "../sdk/runtime-mod/wasm/rmod_wasm_effects.h"

_Static_assert(sizeof(RmFxPortV1) == 1036 && sizeof(RmFxFileV1) == 164, "wasm32 playback layout");
_Static_assert(RM_FX_PORTS == F8_MAX_EFFECTS && RM_FX_SLOTS == F8_CAP && RM_FX_FILES == F8_MAX_ASSETS,
               "playback limits");

typedef struct {
    RmFxFileV1 names[RM_FX_FILES];
    F8Asset items[RM_FX_FILES];
    uint32_t count, bytes;
} FxFiles;

typedef struct RmWasmFx {
    uint32_t offset;
    wasm_function_inst_t complete;
    const RmEffectsPlayback *service;
    F21Api client;
    F22Api staging;
    FxFiles *files;
    uint32_t ports, next, retries, delay;
    uint64_t owner, ticket, ids[RM_FX_SLOTS];
    int attached, initial;
    RmFxReplyV1 reply;
} RmWasmFx;

// Only the host which actually installed a bank may tick or release it.
// Serialise teardown (including callback-error disable) with the frame pump.
// Never hold this lock across entry to guest code.
static pthread_mutex_t fx_mu = PTHREAD_MUTEX_INITIALIZER;
static struct {
    const RmNativeEffectsV1 *bank;
    RmWasmFx *camera;
    uint32_t attached, pending_bytes;
    float age;
} fx_shared;

static void fx_free_files(RmWasmFx *f) {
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

// Read once during opt-in. Never accept arbitrary guest bytes, shader paths or
// addresses. These are trusted, prevalidated mod assets, as with Native F8.
static int fx_files(RmWasm *w, RmWasmFx *f, const RmFxPortV1 *port) {
    uint32_t n = port->file_count;
    if (!n || n > RM_FX_FILES || (port->files & 3)) return 0;
    const void *names = wasm_buffer(w, port->files, n * sizeof(RmFxFileV1));
    if (!names || !(f->files = calloc(1, sizeof(FxFiles)))) return 0;
    FxFiles *p = f->files;
    memcpy(p->names, names, n * sizeof(RmFxFileV1));
    uint32_t roots = 0;
    for (uint32_t i = 0; i < n; ++i) {
        const RmFxFileV1 *a = &p->names[i];
        int root = fx_file_type(a->name);
        if (root < 0 || a->port >= RM_FX_PORTS || a->port > f->ports ||
            (i && a->port < p->names[i - 1].port)) return 0;
        if (a->port == f->ports) ++f->ports;
        if (root) {
            if (roots & (1u << a->port)) return 0;
            roots |= 1u << a->port;
        }
        for (uint32_t j = 0; j < i; ++j)
            if (a->port == p->names[j].port && !strcmp(a->name, p->names[j].name)) return 0;
        p->items[i] = (F8Asset){a->port, (uint32_t)root, a->name, NULL, 0};
    }
    if (roots != (1u << f->ports) - 1) return 0;
    for (uint32_t i = 0; i < n; ++i) {
        F8Asset *a = &p->items[i];
        char path[192];
        snprintf(path, sizeof path, "effects/%u/%s", a->group, a->name);
        void *data = NULL;
        int len = 0;
        if (strlen(w->owner->dir) + 2 + strlen(path) > PATH_MAX ||
            rm_host_asset_read(w->owner, path, &data, &len)) return 0;
        if (len <= 0 || len > 4 * 1024 * 1024 || fx_shared.pending_bytes + len > 16u * 1024 * 1024 ||
            (!a->root && (len < 8 || memcmp(data, "\x89PNG\r\n\x1a\n", 8)))) {
            rm_host_asset_free(data);
            return 0;
        }
        a->data = data;
        a->bytes = (uint32_t)len;
        p->bytes += a->bytes;
        fx_shared.pending_bytes += a->bytes;
        ++p->count;
    }
    return 1;
}

// Native clients may close after the last WASM client. Retry a deferred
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

static void fx_detach(RmWasm *w, int reason) {
    RmWasmFx *f = w->fx;
    if (f->owner) rm_effects_owner_revoke_tag(w->owner);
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

__attribute__((visibility("hidden"))) void rm_wasm_effects_disable(RmMod *mod) {
    RmWasm *w = mod ? mod->wasm_priv : NULL;
    if (!w || !w->fx) return;
    pthread_mutex_lock(&fx_mu);
    fx_detach(w, RM_FX_UNAVAILABLE);
    pthread_mutex_unlock(&fx_mu);
}

__attribute__((visibility("hidden"))) void rm_wasm_effects_shutdown(void) {
    pthread_mutex_lock(&fx_mu);
    fx_release();
    pthread_mutex_unlock(&fx_mu);
}

// A frame or receipt trap can happen after memory.grow. Invalidate the
// guest's last ready mask before the next event, using the new address.
static void fx_trap(RmWasm *w) {
    RmWasmFx *f = w->fx;
    RmFxPortV1 *port = wasm_buffer(w, f->offset, sizeof *port);
    pthread_mutex_lock(&fx_mu);
    fx_detach(w, RM_FX_UNAVAILABLE);
    if (port) memcpy(&port->reply, &f->reply, sizeof f->reply);
    pthread_mutex_unlock(&fx_mu);
}

// F22 accepts one group at a time. Check before asking it to copy any
// bytes. Back off only if a concurrent submit still wins the race.
static void fx_stage(RmWasmFx *f) {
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

static int fx_view(RmWasmFx *f, const RmFxViewV1 *v, F8Frame *frame) {
    if (!(v->step >= 0 && v->step <= 6)) return 0;
    *frame = (F8Frame){.bytes = sizeof *frame, .age = fx_shared.age + v->step,
                       .nearZ = v->near_z, .farZ = v->far_z, .sx = v->sx, .sy = v->sy};
    memcpy(frame->eye, v->eye, sizeof frame->eye);
    memcpy(frame->forward, v->forward, sizeof frame->forward);
    memcpy(frame->up, v->up, sizeof frame->up);
    return f->service->valid_view(frame);
}

static void fx_advance(RmWasm *w, const F8Frame *view) {
    RmWasmFx *f = w->fx;
    const RmNativeEffectsV1 *fx = f->service->api;
    int state = fx->status();
    if (state == F8_EMPTY && !f->attached) {
        // Joining an existing provider never requires a camera. A module
        // without one cannot bootstrap a bank and strand it in PRIME.
        f->reply.needs_view = 1;
        if (!view) return;
        int rc = fx->bank(f->files->items, f->files->count);
        if (rc == -5) return; // another provider won the race
        if (rc) { fx_detach(w, RM_FX_BAD_FILES); return; }
        fx_free_files(f);
        f->initial = 1;
        fx_shared.bank = fx;
        state = fx->status();
    }
    if ((state != F8_LOADING && state != F8_PRIME && state != F8_READY) ||
        (f->owner && state != F8_READY)) {
        fx_detach(w, RM_FX_UNAVAILABLE);
        return;
    }
    if (!f->attached) {
        f->attached = 1;
        ++fx_shared.attached;
    }
    f->reply.needs_view = fx_shared.bank && (!fx_shared.camera || fx_shared.camera == f);
    if (f->reply.needs_view) {
        if (!view) fx_shared.camera = NULL;
        else if (fx->tick(view)) { fx_detach(w, RM_FX_UNAVAILABLE); return; }
        else {
            fx_shared.age = view->age;
            fx_shared.camera = f;
        }
    }
    if (state != F8_READY) return;
    if (!f->owner) {
        f->owner = f->service->open_tagged(w->owner);
        if (!f->owner) { fx_detach(w, RM_FX_UNAVAILABLE); return; }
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
    else if (f->next == f->ports) fx_detach(w, RM_FX_UNAVAILABLE);
}

static void fx_poll(RmWasmFx *f) {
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

static int fx_command(RmWasmFx *f, const RmFxCommandV1 *c) {
    if (!f->owner) return RM_FX_NOT_READY;
    uint64_t id = f->ids[c->slot];
    F8Pose pose = {c->x, c->y, c->z, c->yaw, c->scale, c->gain, c->speed};
    if (c->op == RM_FX_PLAY) {
        if (!(f->reply.ready_ports & (1u << c->index)) ||
            (fx_shared.bank && !fx_shared.camera)) return RM_FX_NOT_READY;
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

// Reject a malformed optional export without invoking a mismatched signature.
static wasm_function_inst_t fx_export(RmWasm *w, const char *name, int completion) {
    wasm_function_inst_t fn = wasm_runtime_lookup_function(w->inst, name);
    if (!fn || wasm_func_get_param_count(fn, w->inst) != (uint32_t)completion ||
        wasm_func_get_result_count(fn, w->inst) != (uint32_t)!completion) return NULL;
    wasm_valkind_t type;
    if (completion) wasm_func_get_param_types(fn, w->inst, &type);
    else wasm_func_get_result_types(fn, w->inst, &type);
    return type == WASM_I32 ? fn : NULL;
}

static void fx_init(RmWasm *w) {
    const RmEffectsPlayback *service = rm_effects_playback();
    if (!service || !service->api || !service->open_tagged || !service->valid_view || !service->staging_busy) return;
    const RmNativeEffectsV1 *fx = service->api;
    if (fx->size < sizeof *fx || fx->abi != RM_EFFECTS_ABI_V1) return;
    wasm_function_inst_t get = fx_export(w, "rmod_fx_port_v1", 0);
    if (!get) return;
    uint32_t argv[4] = {0};
    char err[256];
    if (wasm_invoke(w, get, 0, argv, NULL, err, sizeof err) || !argv[0] || (argv[0] & 3)) return;
    RmFxPortV1 *port = wasm_buffer(w, argv[0], sizeof *port);
    if (!port || port->size != sizeof *port || port->abi != RM_FX_ABI_V1) return;
    RmWasmFx *f = calloc(1, sizeof *f);
    if (!f) return;
    w->fx = f;
    f->service = service;
    f->offset = argv[0];
    f->complete = fx_export(w, "rmod_fx_complete_v1", 1);
    f->client = (F21Api){.bytes = sizeof f->client, .abi = 1};
    f->staging = (F22Api){.bytes = sizeof f->staging, .abi = 1};
    pthread_mutex_lock(&fx_mu);
    if (fx->clients(&f->client) || fx->staging(&f->staging)) fx_detach(w, RM_FX_UNAVAILABLE);
    else if (!fx_files(w, f, port)) fx_detach(w, RM_FX_BAD_FILES);
    else {
        f->reply.state = RM_FX_WAITING;
        f->reply.needs_view = fx->status() == F8_EMPTY;
    }
    memcpy(&port->reply, &f->reply, sizeof f->reply);
    pthread_mutex_unlock(&fx_mu);
    if (f->reply.state < 0) {
        free(f);
        w->fx = NULL;
    }
}

// Only host.frame participates. Snapshot a complete batch before any side
// effect. Ignore duplicates; never buffer a failed play for a later frame.
static int fx_flush(RmWasm *w, char *err, size_t errsz) {
    RmWasmFx *f = w->fx;
    RmFxPortV1 *port = wasm_buffer(w, f->offset, sizeof *port);
    uint32_t ack = 0;
    pthread_mutex_lock(&fx_mu);
    if (f->reply.state <= 0) goto done;
    if (!port || port->size != sizeof *port || port->abi != RM_FX_ABI_V1) {
        fx_detach(w, RM_FX_BAD_PORT);
        goto done;
    }
    if (port->sequence == f->reply.completed) goto done;
    RmFxPortV1 p;
    memcpy(&p, port, offsetof(RmFxPortV1, commands));
    uint32_t next = f->reply.completed == UINT32_MAX ? 1 : f->reply.completed + 1;
    if (p.sequence != next) {
        fx_detach(w, RM_FX_BAD_PORT);
        goto done;
    }
    F8Frame view;
    int valid = p.count <= RM_FX_BATCH && p.has_view <= 1 && (!p.has_view || fx_view(f, &p.view, &view));
    if (valid && p.count) memcpy(p.commands, port->commands, p.count * sizeof p.commands[0]);
    for (uint32_t i = 0; valid && i < p.count; ++i)
        valid = fx_valid_command(&p.commands[i]);
    if (valid) fx_advance(w, p.has_view ? &view : NULL);
    if (f->owner) fx_poll(f);
    for (uint32_t i = 0; i < RM_FX_BATCH; ++i)
        f->reply.result[i] = i >= p.count ? 0 : valid ? fx_command(f, &p.commands[i]) : RM_FX_INVALID;
    f->reply.completed = p.sequence;
    if (p.count && f->complete) ack = p.sequence;
done:
    if (port) memcpy(&port->reply, &f->reply, sizeof f->reply);
    pthread_mutex_unlock(&fx_mu);
    // No guest pointer is retained across this call (it can grow memory).
    if (ack && wasm_call(w, f->complete, ack, NULL, err, errsz)) {
        fx_trap(w);
        return -1;
    }
    return 0;
}
