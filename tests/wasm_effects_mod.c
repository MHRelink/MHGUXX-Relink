// Freestanding guest for test_wasm_effects.cpp. This same binary must also
// instantiate without a playback service. No imports, not even a logger.
#include "rmod_wasm.h"
#include "rmod_wasm_effects.h"

#define EXPORT(name) __attribute__((export_name(#name))) void name(int kind)
#define CHECK(expr) do { if (!(expr)) __builtin_trap(); } while (0)
static RmFxPortV1 port;
#if FX_NEGATIVE == 1
// A wrapped offset must not poison the next guest call.
RM_EXPORT("rmod_fx_port_v1") uint32_t invalid_port(void) { return 0xfffffffcu; }
#elif FX_NEGATIVE == 2
// Never enter a mis-typed export.
RM_EXPORT("rmod_fx_port_v1") uint32_t invalid_type(int unused) { __builtin_trap(); }
#elif FX_NEGATIVE == 3
RM_EXPORT("rmod_fx_port_v1") uint32_t invalid_files(void) {
    port.size = sizeof port;
    port.abi = RM_FX_ABI_V1;
    port.files = 0xfffffffcu;
    port.file_count = 2;
    return (uint32_t)(uintptr_t)&port;
}
#elif FX_NEGATIVE == 4
static const RmFxFileV1 files[] = {{0, "../test.efkefc"}};
RM_FX_EXPORT_V1(port, files)
#else
static const RmFxFileV1 files[] = {{0, "test.efkefc"}};
RM_FX_EXPORT_V1(port, files)
#endif

__attribute__((export_name("rmod_init"))) int rmod_init(void) { return 0; }

static int expect, trap;
static uint32_t ack;
EXPORT(rmod_fx_complete_v1) {
    CHECK(!trap && (uint32_t)kind == port.sequence && port.reply.completed == port.sequence);
    CHECK(ack != port.sequence && port.reply.result[0] == expect);
    CHECK(rm_fx_accepted_v1(&port, kind, 0) == (expect == RM_FX_ACCEPTED));
    CHECK(!rm_fx_accepted_v1(&port, kind - 1, 0) && !rm_fx_accepted_v1(&port, kind, RM_FX_BATCH));
    ack = port.sequence;
}

static void begin(uint32_t count, int result) {
    CHECK(port.sequence == port.reply.completed);
    if (port.count) CHECK(ack == port.sequence);
    port.has_view = 1;
    port.view = (RmFxViewV1){1, {3,4,5}, {0,0,-1}, {0,1,0}, 1, 1000, 1, 1};
    CHECK(rm_fx_submit_v1(&port, count) && !rm_fx_submit_v1(&port, 0));
    expect = result;
}

static void play(int result) {
    begin(1, result);
    port.commands[0] = (RmFxCommandV1){.op = RM_FX_PLAY, .seed = 42, .x = 12,
        .scale = 1, .gain = 1, .speed = 1, .flags = RM_FX_WITH_INPUTS | RM_FX_WITH_TINT,
        .inputs = {3,4,5,6}, .rgb = {1,0,0}};
}
EXPORT(off) { CHECK(port.reply.state == RM_FX_OFF && !rm_fx_submit_v1(&port, 0)); }
EXPORT(lost) { CHECK(port.reply.state == RM_FX_UNAVAILABLE && !port.reply.ready_ports && !port.reply.active_slots); }
EXPORT(missing) { CHECK(port.reply.state == RM_FX_BAD_FILES); }
EXPORT(frame) { begin(0, 0); }
EXPORT(no_view) { begin(0, 0); port.has_view = 0; }
EXPORT(bad_view) { play(RM_FX_INVALID); port.view.forward[0] = 1; }
EXPORT(too_fast) { play(RM_FX_INVALID); port.view.step = 7; }
EXPORT(paused) { begin(0, 0); port.view.step = 0; }
EXPORT(early) { play(RM_FX_NOT_READY); }
EXPORT(start) {
    CHECK(port.reply.ready_ports == 1 && port.reply.state == RM_FX_READY);
    CHECK(__builtin_wasm_memory_grow(0, 1) != (unsigned long)-1);
    play(RM_FX_ACCEPTED);
}
EXPORT(repeat) { CHECK(ack == port.sequence && port.reply.active_slots == 1); }
EXPORT(duplicate) { play(RM_FX_BUSY); }
EXPORT(full) { play(RM_FX_DECLINED); }
EXPORT(bad) {
    play(RM_FX_INVALID);
    port.count = 2;
    port.commands[1] = (RmFxCommandV1){.op = RM_FX_MOVE, .x = __builtin_nanf("")};
}
EXPORT(wrong_slot) { play(RM_FX_INVALID); port.commands[0].slot = RM_FX_SLOTS; }
EXPORT(wrong_op) { play(RM_FX_INVALID); port.commands[0].op = 0xffffffffu; }
EXPORT(wrong_port) { play(RM_FX_INVALID); port.commands[0].index = RM_FX_PORTS; }
EXPORT(oversized) {
    CHECK(!rm_fx_submit_v1(&port, RM_FX_BATCH + 1));
    begin(0, RM_FX_INVALID);
    port.count = RM_FX_BATCH + 1;
}
EXPORT(edit) {
    begin(4, RM_FX_ACCEPTED);
    port.commands[0] = (RmFxCommandV1){.op = RM_FX_TRANSFORM, .x = 88, .scale = 1,
        .gain = 1, .speed = 1, .axes = {{1,0,0},{0,1,0},{0,0,1}}};
    port.commands[1] = (RmFxCommandV1){.op = RM_FX_INPUTS, .inputs = {7}};
    port.commands[2] = (RmFxCommandV1){.op = RM_FX_TRIGGER, .index = 2};
    port.commands[3] = (RmFxCommandV1){.op = RM_FX_PAUSE};
}
EXPORT(tail) {
    begin(3, RM_FX_ACCEPTED);
    port.commands[0] = (RmFxCommandV1){.op = RM_FX_MOVE, .x = 21, .scale = 1, .gain = 1, .speed = 1};
    port.commands[1] = (RmFxCommandV1){.op = RM_FX_RESUME};
    port.commands[2] = (RmFxCommandV1){.op = RM_FX_TAIL};
}
EXPORT(cancel) { begin(1, RM_FX_ACCEPTED); port.commands[0] = (RmFxCommandV1){.op = RM_FX_STOP}; }
EXPORT(stale) { begin(1, RM_FX_STALE); port.commands[0] = (RmFxCommandV1){.op = RM_FX_STOP}; }
EXPORT(broken) { play(RM_FX_ACCEPTED); trap = 1; }
EXPORT(fault) { play(RM_FX_ACCEPTED); __builtin_trap(); }
EXPORT(jump) { port.sequence += 2; }
EXPORT(invalid) { CHECK(port.reply.state == RM_FX_BAD_PORT); }
