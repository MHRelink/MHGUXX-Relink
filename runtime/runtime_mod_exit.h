// Process exit only. The window thread must not restore an instruction or
// close a module while the gameplay thread is still executing its last frame.
// Acknowledging a request commits the game thread to staying parked until
// _exit. This is deliberately separate from mod rollback and host reset.
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <stdatomic.h>
#include <time.h>

typedef struct { atomic_int state; } RmFrameExit;
enum { RM_EXIT_OFF, RM_EXIT_ACTIVE, RM_EXIT_REQUESTED, RM_EXIT_PARKED };

static inline bool rm_frame_exit_arrive(RmFrameExit *gate) {
    if (atomic_load_explicit(&gate->state, memory_order_acquire) != RM_EXIT_REQUESTED) return false;
    atomic_store_explicit(&gate->state, RM_EXIT_PARKED, memory_order_release);
    return true;
}

// Return 0 if no RM session is active, 1 on acknowledgement and -1 on
// timeout. The request stays set on timeout so a late frame still parks.
static inline int rm_frame_exit_wait(RmFrameExit *gate, uint64_t (*now)(void), uint64_t budget_ns) {
    int state = RM_EXIT_ACTIVE;
    if (!atomic_compare_exchange_strong(&gate->state, &state, RM_EXIT_REQUESTED)) return 0;
    uint64_t start = now();
    while (atomic_load_explicit(&gate->state, memory_order_acquire) != RM_EXIT_PARKED) {
        if (now() - start >= budget_ns) return -1;
        const struct timespec delay = {0, 1000000};
        nanosleep(&delay, NULL);
    }
    return 1;
}
