// Exercise the mixer with synthetic impulses. No GU files, mods or sound device required.
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdbool.h>
#include <stdatomic.h>
#include <pthread.h>
// Inspect bounded voice/page lifetime as well as rendered samples.
#include "runtime_mod_pcm.c"
#define LENGTH(a) (sizeof(a) / sizeof((a)[0]))

static void mixer_cases(void) {
    char a = 0, b = 0;
    int16_t samples[] = {8192, 16384, -8192, 8192};
    RmPcmV1 c = {.size = sizeof c, .op = RM_PCM_STORE, .samples = samples, .page = 1, .count = 4};
    assert(!rm_pcm_command(&a, &c) && rm_pcm_command(&a, &c) < 0);
    assert(!rm_pcm_command(&b, &c));
    c.op = RM_PCM_PLAY;
    c.samples = NULL;
    c.left = 1;
    c.right = .5f;
    c.actor = 7;
    c.tag = 9;
    memset(samples, 0, sizeof samples);
    c.rate = 3999;
    assert(rm_pcm_command(&a, &c) < 0);
    c.rate = 48000;
    c.first = UINT32_MAX;
    assert(rm_pcm_command(&a, &c) < 0);
    c.first = 1;
    assert(rm_pcm_command(&a, &c) < 0);
    c.first = 0;
    c.delay = NAN;
    assert(rm_pcm_command(&a, &c) < 0);
    c.delay = 1.f / 1024;
    assert(!rm_pcm_command(&a, &c));
    float bus[6 * 48] = {0}, peak = 0;
    rm_pcm_mix(bus, 46, 48000, &peak);
    assert(!peak);
    rm_pcm_mix(bus, 5, 48000, &peak);
    assert(peak > .4f && peak <= .5f && bus[0] == 0 && bus[6] > 0 && bus[6] == bus[7] * 2);
    for (unsigned i = 0; i < 5; ++i)
        for (unsigned j = 2; j < 6; ++j) assert(bus[i * 6 + j] == 0);
    assert(!atomic_load(&pcm_ready));
    c.delay = 0;
    assert(!rm_pcm_command(&a, &c) && !rm_pcm_command(&b, &c));
    c.op = RM_PCM_STOP;
    assert(!rm_pcm_command(&a, &c));
    rm_pcm_drop_owner(&a);
    memset(bus, 0, sizeof bus);
    rm_pcm_mix(bus, 4, 48000, NULL);
    assert(bus[0] == .25f && bus[6] == .50f && bus[12] == -.25f && !atomic_load(&pcm_ready));
    c.op = RM_PCM_PLAY;
    assert(rm_pcm_command(&a, &c) < 0);
    for (int i = 0; i < PCM_VOICES; i++) assert(!rm_pcm_command(&b, &c));
    assert(rm_pcm_command(&b, &c) < 0);
    rm_pcm_drop_owner(&b);
    rm_pcm_mix(bus, 1, 48000, &peak);
    assert(!atomic_load(&pcm_ready));
    for (int i = 0; i < PCM_PAGES; i++) assert(!pcm_pages[i].owner && !pcm_pages[i].data);
    puts("PCM: bounds, delayed resampling, mix, per-owner stop, saturation and retirement OK");
}

static void spatial_cases(void) {
    char owner = 1, other = 2;
    int16_t wave[2048];
    for (size_t i = 0; i < LENGTH(wave); i++) wave[i] = 8192;
    RmPcmV1 c = {.size = sizeof c, .op = RM_PCM_QUERY_SPATIAL};
    assert(!rm_pcm_command(&owner, &c));
    c.op = RM_PCM_STORE;
    c.page = 2;
    c.count = LENGTH(wave);
    c.samples = wave;
    assert(!rm_pcm_command(&owner, &c));
    c.samples = NULL;
    c.op = RM_PCM_PLAY_SPATIAL;
    c.tag = 77;
    c.actor = 2;
    c.rate = 48000;
    c.left = 1.f;
    assert(rm_pcm_command(&owner, &c) < 0);
    RmPcmSpatialV1 a = {.base = c};
    a.base.size = sizeof a;
    a.lowpass_hz = NAN;
    assert(rm_pcm_command(&owner, &a.base) < 0);
    a.lowpass_hz = 0.f;
    assert(!rm_pcm_command(&owner, &a.base) && rm_pcm_command(&owner, &a.base) < 0);
    float buf[6 * 1024] = {0};
    rm_pcm_mix(buf, 32, 48000, NULL);
    assert(buf[0] == .25f && !buf[1]);
    a.base.op = RM_PCM_UPDATE_SPATIAL;
    a.base.left = 0.f;
    a.base.right = 1.f;
    assert(rm_pcm_command(&other, &a.base) == 1);
    a.base.actor = 3;
    assert(rm_pcm_command(&owner, &a.base) == 1);
    a.base.actor = 2;
    assert(!rm_pcm_command(&owner, &a.base));
    memset(buf, 0, sizeof buf);
    rm_pcm_mix(buf, 512, 48000, NULL);
    assert(buf[0] > .24f && buf[1] > 0 && buf[1] < .001f);
    assert(buf[6 * 250] > .11f && buf[6 * 250 + 1] > .11f);
    assert(buf[6 * 511] == 0 && buf[6 * 511 + 1] == .25f);
    a.highpass_hz = 400.f;
    a.lowpass_hz = 1200.f;
    assert(!rm_pcm_command(&owner, &a.base));
    memset(buf, 0, sizeof buf);
    rm_pcm_mix(buf, 1024, 48000, NULL);
    assert(fabsf(buf[1023 * 6 + 1]) < .0001f);
    rm_pcm_mix(buf, 1024, 48000, NULL);
    assert(rm_pcm_command(&owner, &a.base) == 1 && !atomic_load(&pcm_ready));
    rm_pcm_drop_owner(&owner);
}

// The extension is optional. Synthetic impulses isolate the delay taps,
// peak limiter and resampler from event selection and from the device.
static void bus_cases(void) {
    char a = 0, b = 0;
    int16_t data[4000] = {24576};
    RmPcmV1 q = {.size = sizeof q, .op = RM_PCM_QUERY_MIX};
    assert(!rm_pcm_command(&a, &q));
    RmPcmMixConfigV1 bus = {.base = {.size = sizeof bus, .op = RM_PCM_SET_MIX, .actor = 8},
                            .threshold_db = -.5f,
                            .ratio = 10.f,
                            .lookahead_s = .01f,
                            .release_s = .16f,
                            .output_db = -2.f};
    bus.room[0] = (RmPcmRoomV1){
        .decay_s = .4f,
        .predelay_s = .05f,
        .wet = .05f,
        .hf_ratio = 2.f,
        .delay_ms = {16.3f, 15.8f, 17.52f, 22.02f, 20.83f, 22.6f, 24.05f, 24.78f, 25.8f, 27.f, 26.55f, 26.91f}};
    bus.room[1] = bus.room[0];
    bus.room[1].predelay_s = 0.f;
    bus.room[0].delay_ms[0] = NAN;
    assert(rm_pcm_command(&a, &bus.base) < 0);
    bus.room[0].delay_ms[0] = 16.3f;
    bus.lookahead_s = .04f;
    assert(rm_pcm_command(&a, &bus.base) < 0);
    bus.lookahead_s = .01f;
    bus.base.size = sizeof q;
    assert(rm_pcm_command(&a, &bus.base) < 0);
    bus.base.size = sizeof bus;
    assert(!rm_pcm_command(&a, &bus.base) && rm_pcm_command(&a, &bus.base) < 0);
    RmPcmV1 load = {.size = sizeof load, .op = RM_PCM_STORE, .samples = data, .count = LENGTH(data)};
    assert(!rm_pcm_command(&a, &load) && !rm_pcm_command(&b, &load));
    RmPcmMixedV1 x = {
        .sp.base = {.size = sizeof x, .op = RM_PCM_PLAY_MIX, .actor = 8, .count = 1, .tag = 4, .rate = 48000}};
    q = (RmPcmV1){.op = RM_PCM_STOP, .size = sizeof q, .actor = 8};
    x.send[0] = -1.f;
    assert(rm_pcm_command(&a, &x.sp.base) < 0);
    x.send[0] = 1.f;
    assert(rm_pcm_command(&b, &x.sp.base) < 0);
    assert(!rm_pcm_command(&a, &x.sp.base));
    static float stream[6 * 32768];
    float peak = 0.f;
    rm_pcm_mix(stream, 32768, 48000, &peak);
    unsigned first = 32768, late = 0;
    double early_energy = 0., late_energy = 0., diff = 0.;
    for (unsigned i = 0; i < 32768; i++) {
        const float *z = stream + i * 6;
        assert(isfinite(z[0]) && isfinite(z[1]) && !z[2] && !z[3] && !z[4] && !z[5]);
        if (fabsf(z[0]) > 1.e-6f) {
            if (i < first) first = i;
            late = i;
        }
        if (i < 7500) early_energy += z[0] * z[0];
        if (i >= 14500) late_energy += z[0] * z[0];
        diff += fabsf(z[0] - z[1]);
    }
    assert(first == 2400 + 758 + 480 && peak > 0.f && peak < .05f && late > 12500 && late < 26000);
    assert(diff > .05 && late_energy > 0 && early_energy > late_energy * 20.);
    assert(!atomic_load(&pcm_ready));
    x.send[0] = 0.f;
    x.send[1] = .75f;
    assert(!rm_pcm_command(&a, &x.sp.base));
    memset(stream, 0, sizeof stream);
    rm_pcm_mix(stream, 2500, 48000, NULL);
    assert(stream[6 * (480 + 758)] != 0.f && atomic_load(&pcm_ready));
    assert(!rm_pcm_command(&b, &q) && pcm_bus_for(&a, 8));
    assert(!rm_pcm_command(&a, &q) && !pcm_bus_for(&a, 8));
    // Reuse the same slot at a different rate without leaking old delay lines.
    assert(!rm_pcm_command(&b, &bus.base));
    x.send[1] = 0.f;
    assert(!rm_pcm_command(&b, &x.sp.base));
    memset(stream, 0, sizeof stream);
    rm_pcm_mix(stream, 8192, 44100, NULL);
    for (unsigned i = 0; i < 6 * 8192; i++) assert(!stream[i]);
    assert(!atomic_load(&pcm_ready));
    x.sp.base.left = 4.f;
    x.sp.base.right = 2.f;
    x.sp.base.count = 4000;
    x.sp.base.rate = 42000;
    assert(!rm_pcm_command(&b, &x.sp.base));
    x.sp.base.tag = 7;
    assert(!rm_pcm_command(&b, &x.sp.base));
    x.sp.base.op = RM_PCM_UPDATE_MIX;
    assert(rm_pcm_command(&a, &x.sp.base) == 1 && !rm_pcm_command(&b, &x.sp.base));
    x.sp.base.op = RM_PCM_UPDATE_SPATIAL;
    x.sp.base.size = sizeof x.sp;
    assert(rm_pcm_command(&b, &x.sp.base) < 0);
    memset(stream, 0, sizeof stream);
    peak = 0.f;
    rm_pcm_mix(stream, 2048, 48000, &peak);
    assert(peak > .8f && peak <= 1.f && stream[480 * 6] == peak);
    assert(fabsf(stream[480 * 6] - 2.f * stream[480 * 6 + 1]) < 1.e-7f);
    assert(!stream[479 * 6]);
    rm_pcm_drop_owner(&a);
    rm_pcm_drop_owner(&b);
    rm_pcm_mix(stream, 1, 48000, NULL);
    assert(!atomic_load(&pcm_ready));
    assert(!pcm_bus_for(&b, 8));
    puts("Actor buses: ownership, late stereo energy, pre-delay, stop/reuse, limiter, resampling and legacy "
         "updates OK");
}

// A single loud frame must not leave the next quiet source attenuated
// indefinitely when the last source has already gone silent.
static void release_case(void) {
    int owner = 0;
    const int16_t samples[] = {32767, 8192};
    RmPcmV1 load = {.size = sizeof load, .op = RM_PCM_STORE, .samples = samples, .count = 2};
    RmPcmMixConfigV1 config = {.base = {.size = sizeof config, .op = RM_PCM_SET_MIX, .actor = 4},
                               .threshold_db = -6.f,
                               .ratio = 20.f,
                               .release_s = .02f};
    assert(!rm_pcm_command(&owner, &load));
    assert(!rm_pcm_command(&owner, &config.base));
    RmPcmMixedV1 play = {.sp.base = {.size = sizeof play,
                                     .op = RM_PCM_PLAY_MIX,
                                     .tag = 1,
                                     .actor = 4,
                                     .count = 1,
                                     .rate = 48000,
                                     .left = 4.f}};
    assert(!rm_pcm_command(&owner, &play.sp.base));
    static float buf[6 * 12000];
    rm_pcm_mix(buf, 12000, 48000, NULL);
    assert(buf[0] > 0.f && buf[0] < .75f);
    play.sp.base.first = 1;
    play.sp.base.left = 1.f;
    assert(!rm_pcm_command(&owner, &play.sp.base));
    buf[0] = 0.f;
    rm_pcm_mix(buf, 1, 48000, NULL);
    assert(fabsf(buf[0] - .25f) < .0001f);
    rm_pcm_drop_owner(&owner);
}

// A loud game transient and an independently limited actor can still clip
// at the final fold. The opt-in bus must yield without changing the game.
static void headroom_cases(void) {
    int owner = 0;
    int16_t samples[] = {16384, -16384, 8192};
    RmPcmV1 store = {.size = sizeof store, .op = RM_PCM_STORE, .count = 3, .samples = samples};
    RmPcmMixConfigV1 bus = {.base = {.size = sizeof bus, .op = RM_PCM_SET_MIX_GUARDED, .actor = 1},
                            .ratio = 1, .release_s = .1f};
    RmPcmMixedV1 hit = {.sp.base = {.size = sizeof hit, .op = RM_PCM_PLAY_MIX, .actor = 1,
                                    .tag = 1, .count = 1, .rate = 48000, .left = 1, .right = .5f}};
    RmPcmV1 stop = {.size = sizeof stop, .op = RM_PCM_STOP, .actor = 1};
    assert(!rm_pcm_command(&owner, &store));
    bus.base.size--;
    assert(rm_pcm_command(&owner, &bus.base) < 0);
    bus.base.size++;
    bus.base.tag = 1;
    assert(rm_pcm_command(&owner, &bus.base) < 0);
    bus.base.tag = 0;
    assert(!rm_pcm_command(&owner, &bus.base));
    assert(!rm_pcm_command(&owner, &hit.sp.base));
    float fold[6] = {.24f, 0, .5f, .25f, .1f, -.125f};
    float peak = 0;
    rm_pcm_mix(fold, 1, 48000, &peak);
    float l = fold[0] - .24f;
    assert(fabsf(fold[0] + .707f * .5f + .251f * .25f + .707f * .1f - .999f) < 1.e-6f);
    assert(l > 0 && l < .5f && fabsf(l - peak) < 1.e-6f && fabsf(l - 2 * fold[1]) < 1.e-6f);
    assert(fold[2] == .5f && fold[3] == .25f && fold[4] == .1f && fold[5] == -.125f);
    // Recover smoothly across mix calls, then play at unity again.
    float quiet[241 * 6] = {0};
    assert(!rm_pcm_command(&owner, &hit.sp.base));
    rm_pcm_mix(quiet, 241, 48000, NULL);
    assert(quiet[0] > l && quiet[0] < .5f);
    assert(!rm_pcm_command(&owner, &hit.sp.base));
    quiet[0] = quiet[1] = 0.f;
    rm_pcm_mix(quiet, 1, 48000, NULL);
    assert(fabsf(quiet[0] - .5f) < 1.e-6f && fabsf(quiet[1] - .25f) < 1.e-6f);
    assert(!rm_pcm_command(&owner, &stop));
    // Right front is near -1. A cancelling center masks it in stereo.
    assert(!rm_pcm_command(&owner, &bus.base));
    hit.sp.base.first = 1;
    assert(!rm_pcm_command(&owner, &hit.sp.base));
    float front[6] = {0, -.875f, .625f};
    rm_pcm_mix(front, 1, 48000, NULL);
    assert(fabsf(front[1] + .999f) < 1.e-6f && fabsf(front[0] + .248f) < 1.e-6f);
    assert(!rm_pcm_command(&owner, &stop));
    // A pre-existing overload cannot be fixed by rewriting the dry mix.
    assert(pcm_headroom(1.2f, 1.2f, .5f) == 0.f);
    assert(pcm_headroom(1.2f, 1.2f, -.5f) == 1.f);
    // Reserve the guarded bus first. A legacy bus must still mix in full
    // before it. The right channel exposes the linked amount of reduction.
    assert(!rm_pcm_command(&owner, &bus.base));
    hit.sp.base.first = 0;
    assert(!rm_pcm_command(&owner, &hit.sp.base));
    bus.base.op = RM_PCM_SET_MIX;
    bus.base.actor = hit.sp.base.actor = 2;
    hit.sp.base.right = 0;
    assert(!rm_pcm_command(&owner, &bus.base));
    assert(!rm_pcm_command(&owner, &hit.sp.base));
    float pair[6] = {.25f};
    rm_pcm_mix(pair, 1, 48000, NULL);
    assert(fabsf(pair[0] - .999f) < 1.e-6f && fabsf(pair[1] - .1245f) < 1.e-6f);
    assert(!rm_pcm_command(&owner, &stop));
    // Opting out retains the former additive behavior.
    assert(!rm_pcm_command(&owner, &hit.sp.base));
    pair[0] = .75f;
    rm_pcm_mix(pair, 1, 48000, NULL);
    assert(fabsf(pair[0] - 1.25f) < 1.e-6f);
    rm_pcm_drop_owner(&owner);
    puts("Guarded PCM: fold, front pair, linked release, cancellation, bus order and opt-out OK");
}

int main(void) {
    mixer_cases();
    spatial_cases();
    bus_cases();
    release_case();
    headroom_cases();
    puts("test-runtime-pcm: OK");
    return 0;
}
