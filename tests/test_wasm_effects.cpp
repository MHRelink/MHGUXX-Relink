// Lua and WAMR -> production playback mailbox. Simulate only the render owner's
// loading/priming, staged commit and retirement. No SDK, device or game data.
#define rm_native_effects_v1 test_playback_table
#include "effects/mailbox.inc"
#include <cassert>
extern "C" {
#include "runtime_mod_wasm.h"
#include "runtime_mod_effects.h"
}

namespace relink_efk {
static bool materialPairs(const Pack &p) {
    return p.files.count("g0/test.efkefc") != 0;
}
} // namespace relink_efk

// Keep the normal headless suite backend-free, including capability queries.
static const RmEffectsPlayback *playback = [] {
    auto *saved = rm_effects_playback();
    rm_effects_playback_install(nullptr);
    rm_effects_owner_install(nullptr);
    return saved;
}();

#include "test_lua_effects.inc"

#ifdef RM_USE_WAMR
extern "C" void test_wasm_service_config(void);
static void load(RmMod *mod) {
    char err[300]{};
    assert(rm_wasm_init(mod, err, sizeof err) == 0);
    rm_wasm_start_services(mod);
}
static void frame(RmMod *mod, const char *name, bool trap = false) {
    char err[300]{};
    void *fn = rm_wasm_lookup(mod, name);
    assert(fn);
    int rc = rm_wasm_call_event(mod, fn, 1, err, sizeof err);
    if (rc && !trap) std::fprintf(stderr, "%s: %s\n", name, err);
    assert((rc != 0) == trap);
}

extern "C" void test_wasm_effects_invalid(RmMod *mod, int badFiles) {
    rm_effects_owner_install(&effectsOwnerOps);
    rm_effects_playback_install(playback);
    load(mod);
    frame(mod, badFiles ? "missing" : "off");
    rm_wasm_close(mod);
    assert(!rm_effects_owner_count() && fxlab8_status() == F8_EMPTY);
    rm_effects_playback_install(nullptr);
    rm_effects_owner_install(nullptr);
}

extern "C" void test_wasm_effects(RmMod *a, RmMod *b, RmMod *missing) {
    using namespace relink_efk;
    auto &m = mail();
    assert(!rm_effects_playback() && playback);
    load(a);
    frame(a, "off");
    rm_wasm_close(a);
    rm_effects_owner_install(&effectsOwnerOps);
    rm_effects_playback_install(playback);
    test_wasm_service_config();
    load(missing);
    frame(missing, "missing");
    rm_wasm_close(missing);

    load(a);
    load(b);
    frame(a, "no_view");
    frame(a, "bad_view");
    frame(a, "too_fast");
    assert(m.status == F8_EMPTY && !m.valid);
    frame(a, "early");
    assert(m.status == F8_LOADING && m.valid && m.camera.age == 1 && !m.slots[0].id);
    m.status = F8_PRIME;
    frame(a, "frame");
    assert(m.camera.age == 2);
    frame(a, "paused");
    assert(m.camera.age == 2);
    m.status = F8_READY;
    frame(a, "frame");
    frame(b, "frame");
    assert(m.busy && m.camera.age == 3 && !m.slots[0].id);
    void *tags[2]{};
    assert(rm_effects_owner_snapshot(tags, 2) == 2 && tags[0] == a && tags[1] == b);
    auto *c = client(m, m.job.owner);
    assert(c && c->tag == b && c->ticket && c->ticket == m.job.ticket);
    c->routes[0] = c->destination = 1;
    m.external[1].owner = c->token;
    c->answer = 1;
    m.job = {};
    m.busy = false;
    frame(b, "frame");
    frame(a, "bad");
    frame(a, "oversized");
    frame(a, "wrong_slot");
    frame(a, "wrong_op");
    frame(a, "wrong_port");
    frame(b, "stale");
    assert(!m.slots[0].id);
    for (auto &slot : m.slots) slot.id = 77;
    frame(a, "full");
    for (auto &slot : m.slots) slot = {};
    frame(a, "start");
    frame(a, "repeat");
    frame(a, "duplicate");
    assert(m.slots[0].id && !m.slots[1].id);
    frame(b, "start");
    auto &x = m.slots[0], &y = m.slots[1];
    assert(x.owner != y.owner && x.key == 0 && y.key == 1 && x.seed == 42);
    assert(x.rgb[0] == 255 && !x.rgb[1] && x.inputs[1] == 4);
    frame(a, "edit");
    assert(x.oriented && x.pose.x == 88 && x.inputs[0] == 7 && x.pending[2] && x.pause && !y.pause);
    frame(a, "tail");
    assert(!x.oriented && x.pose.x == 21 && x.tail && !x.pause && !y.tail);
    frame(a, "cancel");
    assert(x.stop && !y.stop);
    rm_script_fx_disable(a);
    assert(rm_effects_owner_count() == 1 && m.status == F8_READY && !y.stop);
    rm_wasm_close(a);
    float age = m.camera.age;
    frame(b, "frame");
    assert(m.camera.age == age + 1);
    frame(b, "jump");
    frame(b, "invalid");
    assert(y.stop && !rm_effects_owner_count() && m.status == F8_DRAIN);
    rm_wasm_close(b);

    // New generation. Trap after acceptance must revoke this owner and stop the play.
    m.status = F8_EMPTY;
    load(a);
    frame(a, "frame");
    m.status = F8_READY;
    frame(a, "broken", true);
    assert(m.slots[0].stop && !rm_effects_owner_count() && m.status == F8_DRAIN);
    frame(a, "lost");
    rm_wasm_close(a);

    m.status = F8_EMPTY;
    load(a);
    frame(a, "frame");
    m.status = F8_READY;
    frame(a, "fault", true);
    frame(a, "lost");
    assert(!m.slots[0].id && !rm_effects_owner_count() && m.status == F8_DRAIN);
    rm_wasm_close(a);

    // Foreign provider: do not tick, release, or leave a pending job on unload.
    m.status = F8_READY;
    load(b);
    age = m.camera.age;
    m.busy = true;
    frame(b, "frame");
    assert(!m.job.ticket);
    m.busy = false;
    frame(b, "frame");
    assert(m.busy && m.job.ticket && m.camera.age == age);
    rm_wasm_close(b);
    assert(!m.busy && !rm_effects_owner_count() && m.status == F8_READY);
    m.status = F8_EMPTY;
    rm_effects_playback_install(nullptr);
    rm_effects_owner_install(nullptr);
    std::puts("PASS WASM effects: real mailbox, receipts, ownership, staging and fallback");
}
#endif
