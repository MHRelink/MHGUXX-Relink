// Exercise publication and cancellation without a game dump. Keep the
// fake bake at its preview until the test explicitly releases or cancels it.
#include "probe_bake.h"
#include <assert.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static atomic_bool finish_bake;
static atomic_uint cancellations;
static bool stored[100];  // Only the worker thread reads or writes these entries.

bool lr_area_path(const LrArea *area, char path[128]) {
    if (area->kind != 1 || area->area >= 100) return false;
    snprintf(path, 128, "nativeNX/arc/stage/m%02u%c/a%02u.arc",
             area->map, area->night ? 'n' : 'd', area->area);
    return true;
}

const char *romfs_host_path(const char *path) { return path; }

int lr_bake(const LrArea *area, const char *source, const char *cache, LrVolume *out,
            LrCancel cancel, LrPreview preview, void *context) {
    char expected[128];
    assert(lr_area_path(area, expected) && !strcmp(source, expected));
    assert(!strcmp(cache, "cache/light-reconstruction"));
    memset(out, 0, sizeof *out);
    out->origin[0] = (float)area->area;
    if (stored[area->area] && !area->refresh) {
        out->field[1][0][0][0][3] = 255;
        return LR_HIT;
    }
    preview(context, out);
    while (!atomic_load(&finish_bake)) {
        if (cancel(context)) {
            atomic_fetch_add(&cancellations, 1);
            return LR_CANCELLED;
        }
        usleep(1000);
    }
    if (cancel(context)) return LR_CANCELLED;
    out->field[1][0][0][0][3] = 255;
    stored[area->area] = true;
    return LR_BAKED;
}

static LrVolume *await_volume(LrArea area, unsigned revision, int target) {
    for (int i = 0; i < 5000; ++i) {
        int state;
        LrVolume *out = lr_poll(&area, revision, &state);
        assert(state > 0);
        if (out && state == target) {
            assert(out->origin[0] == (float)area.area);
            assert(out->field[1][0][0][0][3] == (target == LR_NEAR ? 0 : 255));
            return out;
        }
        assert(state == LR_BUSY || state == LR_NEAR);
        free(out);
        usleep(1000);
    }
    assert(0 && "worker timeout");
    return NULL;
}

int main(void) {
    LrArea forest = {.kind=1, .map=1, .area=2};
    LrArea night = {.kind=1, .map=1, .area=6, .night=1};
    LrArea off = {0};
    int state;

    free(await_volume(forest, 0, LR_NEAR));
    atomic_store(&finish_bake, true);
    LrVolume *first = await_volume(forest, 0, LR_BAKED);
    atomic_store(&finish_bake, false);

    // Keep the new job in progress until the renderer switches back.
    free(await_volume(night, 0, LR_NEAR));
    LrVolume *hit = await_volume(forest, 0, LR_HIT);
    assert(atomic_load(&cancellations) >= 1 && !memcmp(hit, first, sizeof *hit));
    free(hit);

    for (int i = 0; i < 300; ++i) {
        assert(!lr_poll(&night, 0, &state) && state == LR_BUSY);
        assert(!lr_poll(&off, 0, &state) && state == 0);
    }
    free(await_volume(forest, 1, LR_NEAR));
    atomic_store(&finish_bake, true);
    LrVolume *again = await_volume(forest, 1, LR_BAKED);
    assert(!memcmp(again, first, sizeof *again));
    free(again);
    free(first);

    atomic_store(&finish_bake, false);
    free(await_volume(night, 1, LR_NEAR));
    lr_shutdown();
    assert(!lr_poll(&forest, 2, &state) && state == 0);
    puts("map probe worker: preview, completion, cache hits, refresh, cancellation and shutdown passed");
    return 0;
}
