// Mono one-shots. Voice and bank memory are owned by the host. The audio
// thread performs no I/O, callback, allocation or disposal.
#include "runtime_mod_pcm.h"
#include <math.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>
enum { PCM_PAGES = 96, PCM_VOICES = 96, PCM_PAGE_LIMIT = 4 * 1024 * 1024 };
typedef struct {
    const void *owner;
    uint32_t page, count;
    int16_t *data;
} RmPcmPage;
typedef struct {
    const void *owner;
    uint32_t actor, tag, count;
    const int16_t *data;
    double at;
    float left, right;
    uint32_t rate;
    bool spatial, updated;
    float next_left, next_right, low_hz, high_hz;
    float lp, hp, wet, low_state, high_state, next_lp, next_hp, next_wet;
    uint32_t mix_rate, ramp;
    struct PcmActorBus *bus;
    float send[2], target_send[2];
} RmPcmVoice;
static RmPcmPage pcm_pages[PCM_PAGES];
static RmPcmVoice pcm_voices[PCM_VOICES];
static atomic_bool pcm_ready;
static pthread_mutex_t pcm_lock = PTHREAD_MUTEX_INITIALIZER;

// Optional PCM actor buses. All storage is bounded and built into the host.
// Commands and the callback share pcm_lock. A bus can only receive sources
// submitted by its own owner/actor, never GU, music or another mod's output.
enum {
    PCM_BLOCK = 240,
    PCM_BUSES = 6,
    PCM_LINES = 12,
    PCM_MAX_HZ = 96000,
    PCM_LINE = 3072,
    PCM_PRE = 7680,
    PCM_LOOK = 1920,
    PCM_TAPS = 16,
    PCM_PHASE = 128,
    PCM_BANDS = 17
};

typedef struct {
    float line[PCM_LINES][PCM_LINE], pre[PCM_PRE];
    float low[PCM_LINES], feedback[PCM_LINES], hf[PCM_LINES], pole, wet;
    uint32_t pos[PCM_LINES], length[PCM_LINES], before, prepos, elapsed;
    uint32_t tail, remaining;
} RmPcmTank;
typedef struct PcmActorBus {
    const void *owner;
    uint32_t actor, rate;
    RmPcmRoomV1 room[2];
    float threshold, slope, attack_s, release_s, output;
    float release, goal, look[PCM_LOOK][2];
    // At long release times the remaining increment can be below one float
    // ULP well before the gain reaches unity. Keep the accumulator in double.
    double gain;
    uint32_t delay, hold, cursor, flush;
    RmPcmTank tank[2];
    float input[PCM_BLOCK][4]; // L, R, aux 0, aux 1
    bool has_input, guarded;
    float guard_gain, guard_step;
} RmPcmBus;

static RmPcmBus pcm_buses[PCM_BUSES];
static float pcm_sinc[PCM_BANDS][PCM_PHASE][PCM_TAPS];
static pthread_once_t pcm_table_once = PTHREAD_ONCE_INIT;

// Prepared once by a game-thread configuration call. Downsampling uses a
// lower cutoff to avoid folding high frequencies back into the audible band.
static void pcm_prepare_sinc(void) {
    for (int b = 0; b < PCM_BANDS; b++) {
        const double cutoff = 1. / (1. + b * .125);
        for (int p = 0; p < PCM_PHASE; p++) {
            float *row = pcm_sinc[b][p];
            double sum = 0.;
            for (int t = 0; t < PCM_TAPS; t++) {
                double x = (t - (PCM_TAPS / 2 - 1) - p / (double)PCM_PHASE) * 3.141592653589793;
                double w = .42 + .50 * cos(x / 8.) + .08 * cos(x / 4.);
                row[t] = (float)(w * (x == 0. ? cutoff : sin(x * cutoff) / x));
                sum += row[t];
            }
            for (int t = 0; t < PCM_TAPS; t++) row[t] /= (float)sum;
        }
    }
}
static float pcm_resample(const int16_t *data, uint32_t count, double at, int band) {
    int mid = (int)at;
    int phase = (int)((at - mid) * PCM_PHASE + .5);
    if (phase == PCM_PHASE) {
        phase = 0;
        mid++;
    }
    if (!phase && !band) return (uint32_t)mid < count ? data[mid] : 0.f;
    int off = mid - (PCM_TAPS / 2 - 1);
    const float *weights = pcm_sinc[band][phase];
    float value = 0.f;
    if (off >= 0 && (uint32_t)(off + PCM_TAPS) <= count) {
        for (int t = 0; t < PCM_TAPS; t++) value += weights[t] * data[off + t];
    } else {
        for (int t = 0; t < PCM_TAPS; t++)
            if ((uint32_t)(off + t) < count) value += weights[t] * data[off + t];
    }
    return value;
}
static RmPcmBus *pcm_bus_for(const void *owner, uint32_t actor) {
    for (int i = 0; i < PCM_BUSES; i++)
        if (pcm_buses[i].owner == owner && pcm_buses[i].actor == actor) return pcm_buses + i;
    return NULL;
}
static void pcm_drop_bus(const void *owner, uint32_t actor) {
    for (int i = 0; i < PCM_BUSES; i++)
        if (pcm_buses[i].owner == owner && (!actor || pcm_buses[i].actor == actor)) pcm_buses[i].owner = NULL;
}
static int pcm_config_bus(const void *owner, const RmPcmMixConfigV1 *c) {
    if (!c->base.actor || c->base.tag || c->base.samples ||
        !(c->threshold_db >= -24.f && c->threshold_db <= 0.f && c->ratio >= 1.f && c->ratio <= 100.f &&
          c->lookahead_s >= 0.f && c->lookahead_s <= .020f && c->release_s >= .01f && c->release_s <= 2.f &&
          c->output_db >= -36.f && c->output_db <= 0.f))
        return -1;
    for (int s = 0; s < 2; s++) {
        const RmPcmRoomV1 *r = c->room + s;
        if (r->decay_s == 0.f) continue;
        if (!(r->decay_s >= .1f && r->decay_s <= 8.f && r->hf_ratio >= 1.f && r->hf_ratio <= 8.f &&
              r->predelay_s >= 0.f && r->predelay_s <= .08f && r->wet >= 0.f && r->wet <= 1.f))
            return -1;
        for (int k = 0; k < PCM_LINES; k++)
            if (!(r->delay_ms[k] >= 4.f && r->delay_ms[k] <= 32.f)) return -1;
    }
    // Do not hold the renderer lock during coefficient generation.
    pthread_once(&pcm_table_once, pcm_prepare_sinc);
    int rc = -1;
    pthread_mutex_lock(&pcm_lock);
    if (!pcm_bus_for(owner, c->base.actor)) {
        for (int i = 0; i < PCM_BUSES; i++) {
            RmPcmBus *b = pcm_buses + i;
            if (b->owner) continue;
            // Old delay memory is deliberately left alone. Validity counters
            // in the new rate/room state exclude every stale sample.
            b->owner = owner;
            b->actor = c->base.actor;
            b->guarded = c->base.op == RM_PCM_SET_MIX_GUARDED;
            b->rate = 0;
            b->threshold = powf(10.f, c->threshold_db * .05f);
            b->slope = 1.f - 1.f / c->ratio;
            b->attack_s = c->lookahead_s;
            b->release_s = c->release_s;
            b->output = powf(10.f, c->output_db * .05f);
            for (int j = 0; j < 2; j++) b->room[j] = c->room[j];
            rc = 0;
            break;
        }
    }
    pthread_mutex_unlock(&pcm_lock);
    return rc;
}
static void pcm_bus_rate(RmPcmBus *b, uint32_t rate) {
    b->rate = rate;
    b->cursor = b->hold = b->flush = 0;
    b->gain = b->goal = 1.f;
    b->guard_gain = 1.f;
    b->guard_step = 200.f / rate;  // full recovery in at most 5 ms
    b->release = 1.f - expf(-1.f / (rate * b->release_s));
    b->delay = rate > PCM_MAX_HZ ? 0u : (uint32_t)(rate * b->attack_s + .5f);
    if (b->delay) memset(b->look, 0, b->delay * sizeof b->look[0]);
    for (int j = 0; j < 2; j++) {
        const RmPcmRoomV1 *r = b->room + j;
        RmPcmTank *t = b->tank + j;
        t->remaining = t->tail = 0;
        if (!r->decay_s || rate > PCM_MAX_HZ || rate < 4000) continue;
        t->before = (uint32_t)(rate * r->predelay_s + .5f);
        t->tail = (uint32_t)((r->decay_s + r->predelay_s + .032f) * rate);
        t->wet = r->wet * .2886751346f;
        t->pole = 1.f - expf(-6.283185307f * 3100.f / rate);
        for (int i = 0; i < PCM_LINES; i++) {
            t->length[i] = (uint32_t)(rate * r->delay_ms[i] * .001f + .5f);
            float g = powf(.001f, t->length[i] / (rate * r->decay_s));
            t->feedback[i] = g;
            t->hf[i] = powf(g, r->hf_ratio);
        }
    }
}
static void pcm_tank(RmPcmTank *t, float input, float *left, float *right) {
    if (!t->tail || (!input && !t->remaining)) return;
    if (!t->remaining) {
        t->elapsed = t->prepos = 0;
        memset(t->pos, 0, sizeof t->pos);
        memset(t->low, 0, sizeof t->low);
    }
    if (input != 0.f)
        t->remaining = t->tail;
    else
        --t->remaining;
    if (t->before) {
        float next = t->elapsed < t->before ? 0.f : t->pre[t->prepos];
        t->pre[t->prepos] = input;
        if (++t->prepos == t->before) t->prepos = 0;
        input = next;
    }
    // Twelve unequal delays. A Householder reflection preserves energy
    // before frequency-dependent feedback loss. Orthogonal sign vectors
    // give different late reflections in the two ears.
    float y[PCM_LINES], sum = 0.f, l = 0.f, r = 0.f;
    uint32_t valid = t->elapsed >= t->before ? t->elapsed - t->before : 0u;
    for (int i = 0; i < PCM_LINES; i++) {
        float x = valid < t->length[i] ? 0.f : t->line[i][t->pos[i]];
        t->low[i] += t->pole * (x - t->low[i]);
        y[i] = x * t->hf[i] + t->low[i] * (t->feedback[i] - t->hf[i]);
        sum += y[i];
        l += (i & 1) ? -x : x;
        r += (i & 2) ? -x : x;
    }
    sum *= 2.f / PCM_LINES;
    for (int i = 0; i < PCM_LINES; i++) {
        float x = y[i] - sum + ((i % 3 == 1) ? -input : input);
        t->line[i][t->pos[i]] = fabsf(x) < 1.e-18f ? 0.f : x;
        if (++t->pos[i] == t->length[i]) t->pos[i] = 0;
    }
    if (t->elapsed < PCM_PRE + PCM_LINE) ++t->elapsed;
    float wet = t->wet * fminf(1.f, t->remaining / 256.f);
    *left += wet * l;
    *right += wet * r;
}
static void pcm_limit_stereo(RmPcmBus *b, float *l, float *r) {
    float peak = fmaxf(fabsf(*l), fabsf(*r));
    if (peak > b->threshold) {
        float goal = fminf(powf(b->threshold / peak, b->slope), .999f / (b->output * peak));
        if (goal < b->goal || !b->hold) {
            b->goal = goal;
            b->hold = b->delay + 1;
        }
    }
    if (b->hold) {
        if (b->gain > b->goal) b->gain += (b->goal - b->gain) / b->hold;
        --b->hold;
    } else {
        b->gain += (1.f - b->gain) * b->release;
        b->goal = 1.f;
    }
    if (b->delay) {
        float *p = b->look[b->cursor];
        float a = p[0], c = p[1];
        p[0] = *l;
        p[1] = *r;
        *l = a;
        *r = c;
        if (++b->cursor == b->delay) b->cursor = 0;
    }
    // Guarantee channel linking if a second, larger transient entered
    // during the first attack ramp.
    peak = fmaxf(fabsf(*l), fabsf(*r));
    if (peak > b->threshold) b->gain = fminf(b->gain, powf(b->threshold / peak, b->slope));
    float scale = b->gain * b->output;
    if (peak * scale > .999f) scale = .999f / peak;
    *l *= scale;
    *r *= scale;
}
// Bound the new contribution, never the existing signal. Opposite signs
// may cancel even when the input alone would already clip on that output.
static float pcm_headroom(float front, float folded, float add) {
    if (add == 0.f) return 1.f;
    float base = add > 0.f ? fmaxf(front, folded) : -fminf(front, folded);
    float magnitude = fabsf(add);
    if (base + magnitude <= .999f) return 1.f;
    return fminf(1.f, fmaxf(0.f, .999f - base) / magnitude);
}

static void pcm_guard_pair(RmPcmBus *b, const float *sink, float *l, float *r) {
    // Match services/audio.c to_device for both output modes. The device
    // can change while a voice is playing. Link channels to preserve pan.
    float center = .707f * sink[2] + .251f * sink[3];
    float left = pcm_headroom(sink[0], sink[0] + center + .707f * sink[4], *l);
    float right = pcm_headroom(sink[1], sink[1] + center + .707f * sink[5], *r);
    b->guard_gain = fminf(b->guard_gain + b->guard_step, fminf(left, right));
    *l *= b->guard_gain;
    *r *= b->guard_gain;
}

static bool pcm_bus_flush(RmPcmBus *b, float *sink, uint32_t frames, float *trace_peak) {
    if (!b->has_input && !b->flush && !b->tank[0].remaining && !b->tank[1].remaining && !b->hold &&
        b->gain == 1. && b->guard_gain == 1.f)
        return false;
    for (uint32_t i = 0; i < frames; i++) {
        float *a = b->input[i], l = a[0], r = a[1];
        pcm_tank(b->tank, a[2], &l, &r);
        pcm_tank(b->tank + 1, a[3], &l, &r);
        if (l || r)
            b->flush = b->delay;
        else if (b->flush)
            --b->flush;
        pcm_limit_stereo(b, &l, &r);
        if (b->guarded) pcm_guard_pair(b, sink + 6 * i, &l, &r);
        sink[6 * i] += l;
        sink[6 * i + 1] += r;
        if (trace_peak) *trace_peak = fmaxf(*trace_peak, fmaxf(fabsf(l), fabsf(r)));
    }
    bool pending = b->flush || b->tank[0].remaining || b->tank[1].remaining;
    // Finish a release even if a short clip ended on the loudest sample.
    if (b->hold || b->gain < .9999f || b->guard_gain < 1.f) pending = true;
    if (!pending) b->gain = b->goal = 1.f;
    return pending;
}

static void pcm_set_spatial(RmPcmVoice *v, const RmPcmSpatialV1 *sp, const RmPcmMixedV1 *mx) {
    if (mx)
        for (int j = 0; j < 2; j++) v->target_send[j] = mx->send[j] / 32768.f;
    v->spatial = true;
    v->updated = true;
    v->next_left = sp->base.left / 32768.f;
    v->next_right = sp->base.right / 32768.f;
    v->low_hz = sp->lowpass_hz;
    v->high_hz = sp->highpass_hz;
}
int rm_pcm_command(const void *owner, const RmPcmV1 *c) {
    if (!owner || !c || c->size < sizeof *c || c->reserved) return -1;
    const RmPcmSpatialV1 *sp = NULL;
    const RmPcmMixedV1 *mx = NULL;
    if (c->op == RM_PCM_SET_MIX || c->op == RM_PCM_SET_MIX_GUARDED) {
        if (c->size != sizeof(RmPcmMixConfigV1)) return -1;
        return pcm_config_bus(owner, (const RmPcmMixConfigV1 *)c);
    }
    if (c->op == RM_PCM_PLAY_MIX || c->op == RM_PCM_UPDATE_MIX) {
        if (c->size != sizeof *mx) return -1;
        mx = (const RmPcmMixedV1 *)c;
        for (int s = 0; s < 2; s++)
            if (!(mx->send[s] >= 0.f && mx->send[s] <= 4.f)) return -1;
    }
    if (mx || c->op == RM_PCM_PLAY_SPATIAL || c->op == RM_PCM_UPDATE_SPATIAL) {
        if ((!mx && c->size != sizeof *sp) || !c->actor || !c->tag) return -1;
        sp = (const RmPcmSpatialV1 *)c;
        if (!(c->left >= 0.f && c->left <= 4.f && c->right >= 0.f && c->right <= 4.f && sp->lowpass_hz >= 0.f &&
              sp->lowpass_hz <= 24000.f && sp->highpass_hz >= 0.f && sp->highpass_hz <= 24000.f))
            return -1;
        if (c->op == RM_PCM_UPDATE_SPATIAL || c->op == RM_PCM_UPDATE_MIX) {
            int status = 1;
            pthread_mutex_lock(&pcm_lock);
            for (int i = 0; i < PCM_VOICES; i++) {
                RmPcmVoice *v = pcm_voices + i;
                if (v->owner == owner && v->spatial && v->actor == c->actor && v->tag == c->tag) {
                    if ((v->bus != NULL) != (mx != NULL)) {
                        status = -1;
                        break;
                    }
                    pcm_set_spatial(v, sp, mx);
                    status = 0;
                    break;
                }
            }
            pthread_mutex_unlock(&pcm_lock);
            return status;
        }
    } else if (c->size != sizeof *c)
        return -1;
    if (c->op == RM_PCM_QUERY_SPATIAL || c->op == RM_PCM_QUERY_MIX) return 0;
    if (c->op == RM_PCM_STOP) {
        if (!c->actor) return -1;
        pthread_mutex_lock(&pcm_lock);
        for (int i = 0; i < PCM_VOICES; i++) {
            RmPcmVoice *v = &pcm_voices[i];
            if (v->owner == owner && v->actor == c->actor && (!c->tag || v->tag == c->tag)) v->owner = NULL;
        }
        if (!c->tag && c->actor) pcm_drop_bus(owner, c->actor);
        pthread_mutex_unlock(&pcm_lock);
        return 0;
    }
    if (c->op != RM_PCM_STORE && c->op != RM_PCM_PLAY && !sp) return -1;
    if (!c->count || c->count > PCM_PAGE_LIMIT) return -1;
    int16_t *copy = NULL;
    if (c->op == RM_PCM_STORE) {
        if (!c->samples || c->first) return -1;
        copy = malloc(c->count * sizeof *copy);
        if (!copy) return -1;
        memcpy(copy, c->samples, c->count * sizeof *copy);
    } else if (!c->actor || c->rate < 4000 || c->rate > 192000 ||
               !(c->left >= 0 && c->left <= 4 && c->right >= 0 && c->right <= 4 && c->delay >= 0 && c->delay <= 10))
        return -1;
    int rc = -1;
    pthread_mutex_lock(&pcm_lock);
    RmPcmPage *bank = NULL, *slot = NULL;
    for (int i = 0; i < PCM_PAGES; i++) {
        RmPcmPage *p = &pcm_pages[i];
        if (!p->owner && !slot) slot = p;
        if (p->owner == owner && p->page == c->page) {
            bank = p;
            break;
        }
    }
    if (copy) {
        if (!bank && slot) {
            *slot = (RmPcmPage){owner, c->page, c->count, copy};
            copy = NULL;
            rc = 0;
        }
    } else if (bank && c->first <= bank->count && c->count <= bank->count - c->first) {
        int free_voice = -1;
        for (int i = 0; i < PCM_VOICES; i++) {
            RmPcmVoice *v = pcm_voices + i;
            if (!v->owner && free_voice < 0) free_voice = i;
            if (sp && v->owner == owner && v->spatial && v->actor == c->actor && v->tag == c->tag) {
                free_voice = -1;
                break;
            }
        }
        RmPcmBus *bus = mx ? pcm_bus_for(owner, c->actor) : NULL;
        if (free_voice >= 0 && (!mx || bus)) {
            RmPcmVoice *v = pcm_voices + free_voice;
            *v = (RmPcmVoice){.owner = owner,
                              .actor = c->actor,
                              .tag = c->tag,
                              .count = c->count,
                              .data = bank->data + c->first,
                              .at = -(double)c->delay * c->rate,
                              .left = c->left / 32768.f,
                              .right = c->right / 32768.f,
                              .rate = c->rate};
            v->bus = bus;
            if (sp) pcm_set_spatial(v, sp, mx);
            atomic_store_explicit(&pcm_ready, true, memory_order_release);
            rc = 0;
        }
    }
    pthread_mutex_unlock(&pcm_lock);
    free(copy);
    return rc;
}

static int pcm_render_chunk(float *sink, uint32_t frames, uint32_t rate, float *trace_peak) {
    int active = 0;
    for (int s = 0; s < PCM_BUSES; s++) {
        RmPcmBus *b = pcm_buses + s;
        if (!b->owner) continue;
        if (b->rate != rate) pcm_bus_rate(b, rate);
        b->has_input = false;
        memset(b->input, 0, frames * sizeof b->input[0]);
    }
    for (int i = 0; i < PCM_VOICES; i++) {
        RmPcmVoice *v = &pcm_voices[i];
        if (!v->owner) continue;
        // Keep all coefficients and filter histories private to the voice.
        // Recompute at most once per callback, never per input sample.
        if (v->spatial && (v->updated || v->mix_rate != rate)) {
            v->next_lp = v->low_hz > 0.f ? 1.f - expf(-6.28318531f * v->low_hz / rate) : 1.f;
            v->next_hp = 1.f - expf(-6.28318531f * fmaxf(v->high_hz, 20.f) / rate);
            v->next_wet = v->high_hz > 0.f ? 1.f : 0.f;
            if (!v->mix_rate || v->at <= 0.) {
                v->left = v->next_left;
                v->right = v->next_right;
                v->lp = v->next_lp;
                v->hp = v->next_hp;
                v->wet = v->next_wet;
                v->ramp = 0;
                if (v->bus) memcpy(v->send, v->target_send, sizeof v->send);
            } else
                v->ramp = rate / 100u + 1u;
            v->mix_rate = rate;
            v->updated = false;
        }
        const double step = (double)v->rate / rate;
        int band = (int)fmin(PCM_BANDS - 1, fmax(0., (step - 1.) * 8. + .5));
        if (v->bus) v->bus->has_input = true;
        for (uint32_t j = 0; j < frames && v->at < v->count; ++j, v->at += step) {
            if (v->at < 0) continue;
            uint32_t pos = (uint32_t)v->at;
            float value;
            if (v->bus)
                value = pcm_resample(v->data, v->count, v->at, band);
            else {
                float a = v->data[pos], b = pos + 1 < v->count ? v->data[pos + 1] : 0.f;
                value = a + (b - a) * (float)(v->at - pos);
            }
            if (v->spatial) {
                if (v->ramp) {
                    float t = 1.f / v->ramp--;
                    v->left += (v->next_left - v->left) * t;
                    v->right += (v->next_right - v->right) * t;
                    v->lp += (v->next_lp - v->lp) * t;
                    v->hp += (v->next_hp - v->hp) * t;
                    v->wet += (v->next_wet - v->wet) * t;
                    if (v->bus)
                        for (int s = 0; s < 2; s++) v->send[s] += (v->target_send[s] - v->send[s]) * t;
                }
                v->low_state += v->lp * (value - v->low_state);
                value = v->low_state;
                v->high_state += v->hp * (value - v->high_state);
                value -= v->wet * v->high_state;
            }
            if (v->bus) {
                float *a = v->bus->input[j];
                a[0] += value * v->left;
                a[1] += value * v->right;
                a[2] += value * v->send[0];
                a[3] += value * v->send[1];
                continue;
            }
            sink[j * 6] += value * v->left;
            sink[j * 6 + 1] += value * v->right;
            if (trace_peak) {
                float peak = (value < 0 ? -value : value) * (v->left > v->right ? v->left : v->right);
                if (peak > *trace_peak) *trace_peak = peak;
            }
        }
        if (v->at >= v->count)
            v->owner = NULL;
        else
            active++;
    }
    // Keep the original sum (including non-opted-in buses) intact. Each
    // guarded bus sees what is already present, in stable bus slot order.
    for (int guarded = 0; guarded <= 1; guarded++) {
        for (int i = 0; i < PCM_BUSES; i++) {
            RmPcmBus *b = pcm_buses + i;
            if (b->owner && b->guarded == guarded && pcm_bus_flush(b, sink, frames, trace_peak)) active++;
        }
    }
    return active;
}
void rm_pcm_mix(float *sink, uint32_t frames, uint32_t rate, float *trace_peak) {
    if (!sink || !rate || !frames || !atomic_load_explicit(&pcm_ready, memory_order_acquire)) return;
    pthread_mutex_lock(&pcm_lock);
    while (frames) {
        uint32_t n = frames > PCM_BLOCK ? PCM_BLOCK : frames;
        if (!pcm_render_chunk(sink, n, rate, trace_peak)) {
            atomic_store_explicit(&pcm_ready, false, memory_order_release);
            break;
        }
        frames -= n;
        sink += n * 6;
    }
    pthread_mutex_unlock(&pcm_lock);
}
void rm_pcm_drop_owner(const void *owner) {
    if (!owner) return;
    int16_t *release[PCM_PAGES];
    // Retire this owner only after acquiring the mixer lock.
    int n = 0;
    pthread_mutex_lock(&pcm_lock);
    pcm_drop_bus(owner, 0);
    for (int i = 0; i < PCM_VOICES; i++)
        if (pcm_voices[i].owner == owner) pcm_voices[i].owner = NULL;
    for (int i = 0; i < PCM_PAGES; i++) {
        if (pcm_pages[i].owner != owner) continue;
        release[n++] = pcm_pages[i].data;
        pcm_pages[i] = (RmPcmPage){0};
    }
    pthread_mutex_unlock(&pcm_lock);
    for (int i = 0; i < n; i++) free(release[i]);
}
