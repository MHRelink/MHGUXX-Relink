// No game, GPU, SDK or third-party mod needed.
#include <stdlib.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>

#include "runtime_mod_exit.h"

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "FAIL at %d: %s\n", __LINE__, #x); abort(); } } while (0)

static RmFrameExit gate;
static uint32_t live_instruction;
static uint64_t clock_ns(void) {
    struct timespec t;
    CHECK(!clock_gettime(CLOCK_MONOTONIC, &t));
    return (uint64_t)t.tv_sec * 1000000000ull + (uint64_t)t.tv_nsec;
}
static void *update(void *unused) {
    (void)unused;
    // Model an update that still needs the patched instruction when the
    // window closes. Acknowledgement must follow the final guest access.
    while (atomic_load(&gate.state) != RM_EXIT_REQUESTED) {
        const struct timespec delay = {0, 1000000};
        nanosleep(&delay, NULL);
    }
    CHECK(live_instruction == 1);
    live_instruction = 2;
    CHECK(rm_frame_exit_arrive(&gate));
    return NULL;
}

int main(void) {
    CHECK(rm_frame_exit_wait(&gate, clock_ns, 0) == 0);
    CHECK(!rm_frame_exit_arrive(&gate));

    atomic_store(&gate.state, RM_EXIT_ACTIVE);
    CHECK(!rm_frame_exit_arrive(&gate));
    live_instruction = 1;
    pthread_t game;
    CHECK(!pthread_create(&game, NULL, update, NULL));
    CHECK(rm_frame_exit_wait(&gate, clock_ns, 3000000000ull) == 1);
    CHECK(live_instruction == 2);
    live_instruction = 0;
    CHECK(!pthread_join(game, NULL));

    // No frame (paused, loading or lost device). Do not stall teardown,
    // and still stop an update that arrives after the wait expired.
    atomic_store(&gate.state, RM_EXIT_ACTIVE);
    CHECK(rm_frame_exit_wait(&gate, clock_ns, 0) == -1);
    CHECK(rm_frame_exit_arrive(&gate));
    puts("frame exit: inactive, guest acknowledgement, timeout and late frame OK");
    return 0;
}
