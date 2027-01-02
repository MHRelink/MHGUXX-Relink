// Optional WASM playback protocol. Freestanding wasm32, little endian, 4-byte fields.
// No imports. See docs/WASM-EFFECTS.md for the host.frame and fallback contract.
#ifndef RMOD_WASM_EFFECTS_H
#define RMOD_WASM_EFFECTS_H

#include <stdint.h>

enum { RM_FX_ABI_V1 = 1, RM_FX_PORTS = 8, RM_FX_SLOTS = 8, RM_FX_BATCH = 8, RM_FX_FILES = 256 };
enum {
    RM_FX_OFF = 0,          // zero-initialized reply: old host or no renderer
    RM_FX_WAITING = 1,      // no playable route yet
    RM_FX_READY = 2,        // check ready_ports, then the individual receipt
    RM_FX_BAD_FILES = -1, RM_FX_UNAVAILABLE = -2, RM_FX_BAD_PORT = -3
};
enum {
    RM_FX_PLAY = 1, RM_FX_MOVE, RM_FX_PAUSE, RM_FX_RESUME, RM_FX_TAIL, RM_FX_STOP,
    RM_FX_INPUTS, RM_FX_TRIGGER, RM_FX_TRANSFORM
};
enum { RM_FX_WITH_INPUTS = 1, RM_FX_WITH_TINT = 2 };
enum {
    RM_FX_ACCEPTED = 1, RM_FX_INVALID = -1, RM_FX_NOT_READY = -2,
    RM_FX_BUSY = -3, RM_FX_STALE = -4, RM_FX_DECLINED = -5
};

// Files sorted by consecutive port starting at 0. Each group has one .efkefc
// root and optional .png textures. Paths are relative to effects/<port>/.
typedef struct RmFxFileV1 {
    uint32_t port;
    char name[160];
} RmFxFileV1;

typedef struct RmFxViewV1 {
    float step; // elapsed simulation frames at 60 Hz, 0..6, zero during pause
    float eye[3], forward[3], up[3], near_z, far_z, sx, sy;
} RmFxViewV1;

typedef struct RmFxCommandV1 {
    uint32_t op, slot;              // slot is local to this module
    uint32_t index, seed, flags;    // index = port (PLAY) or trigger (0..3)
    float x, y, z, yaw, scale, gain, speed;
    float inputs[4], rgb[3];       // INPUTS or PLAY with the corresponding flags
    float axes[3][3];             // TRANSFORM: right-handed rows, yaw = 0
} RmFxCommandV1;

typedef struct RmFxReplyV1 {
    int32_t state;
    uint32_t ready_ports, failed_ports, active_slots; // bit masks
    uint32_t needs_view;           // this module may supply the shared camera
    uint32_t completed;            // sequence processed, including refusals
    int32_t result[RM_FX_BATCH];   // indexed by command, not by slot
} RmFxReplyV1;

typedef struct RmFxPortV1 {
    uint32_t size, abi, files, file_count; // files = wasm32 offset of RmFxFileV1[]
    uint32_t sequence, count, has_view;
    RmFxViewV1 view;
    RmFxCommandV1 commands[RM_FX_BATCH];
    RmFxReplyV1 reply;              // host writes, guest reads
} RmFxPortV1;

// Publish once per host.frame, including empty batches while warming up.
// Fill the inputs first. Zero means that no batch could be published.
static inline uint32_t rm_fx_submit_v1(RmFxPortV1 *p, uint32_t count) {
    if (!p || p->reply.state <= 0 || p->sequence != p->reply.completed || count > RM_FX_BATCH) return 0;
    p->count = count;
    p->sequence = p->sequence == UINT32_MAX ? 1 : p->sequence + 1;
    return p->sequence;
}

static inline int rm_fx_accepted_v1(const RmFxPortV1 *p, uint32_t sequence, uint32_t command) {
    return p && sequence && p->sequence == sequence && p->reply.completed == sequence && command < RM_FX_BATCH &&
           p->reply.result[command] == RM_FX_ACCEPTED;
}

// In one translation unit, export a stable port after rmod_init. The optional
// rmod_fx_complete_v1(i32 sequence) -> void runs after a non-empty receipt.
#ifdef __wasm__
#define RM_FX_EXPORT_V1(port, manifest)                                                 \
    __attribute__((export_name("rmod_fx_port_v1"))) uint32_t rmod_fx_port_v1(void) {    \
        (port).size = sizeof(RmFxPortV1);                                               \
        (port).abi = RM_FX_ABI_V1;                                                      \
        (port).files = (uint32_t)(uintptr_t)(manifest);                                 \
        (port).file_count = sizeof(manifest) / sizeof((manifest)[0]);                   \
        return (uint32_t)(uintptr_t)&(port);                                           \
    }
#endif
#endif
