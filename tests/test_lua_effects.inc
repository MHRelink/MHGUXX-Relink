// Real Lua registration and events against the same mailbox as the WASM tests.
// Only the renderer and camera snapshots are synthetic.
extern "C" {
#include "camera_jitter.h"
extern CamRecord test_camera;
extern int camera_watch_count, camera_reads;
extern volatile uint64_t g_present_count;
void start_lua_effects(const char *first, const char *second);
#include "runtime_mod.h"
}

extern "C" void test_lua_effects(void) {
    using namespace relink_efk;
    auto &m = mail();
    int watches = camera_watch_count;
    start_lua_effects(R"(
        assert(rm.fx.version == 1 and not rm.fx.available())
        assert(not rm.fx.load('effects/test.efkefc') and not rm.fx.ready(1))
    )", nullptr);
    assert(runtime_mods_loaded_count() == 1 && camera_watch_count == watches);
    runtime_mods_shutdown();

    rm_effects_owner_install(&effectsOwnerOps);
    rm_effects_playback_install(playback);
    start_lua_effects("assert(rm.fx.load('effects/test.efkefc')); error('rollback probe')", nullptr);
    assert(runtime_mods_failed_count() == 1 && camera_watch_count == watches);
    runtime_mods_shutdown();

    start_lua_effects(R"(
        local f = rm.fx
        assert(f.available() and not f.ready(1))
        assert(not f.load('test.efkefc') and not f.load('effects/../test.efkefc'))
        assert(not f.load('effects/test.efkefc' .. string.char(0) .. '.png'))
        assert(not f.load('effects/test.efkefc', {'bad.png'}))
        assert(not f.load('effects/test.efkefc', {'../bad.png'}))
        assert(not f.load('effects/test.efkefc', {name='not an array'}))
        local a = assert(f.load('effects/sub/test.efkefc', {'p.png'}))
        assert(not f.load('effects/test.efkefc', {'missing.png'}))
        local b = assert(f.load('effects/test.efkefc'))
        local early, why = f.play(a, {1,2,3})
        assert(a == 1 and b == 2 and not early and why == "not ready")
        local n, h = 0, nil
        assert(rm.event('host.settings_save', function()
            n = n + 1
            assert(not f.load('effects/test.efkefc'))
            if n == 1 then
                assert(f.ready(a) and f.ready(b) and not f.ready(3))
                assert(not f.play(a, {1,2}) and not f.play(a, {0/0,1,2}))
                assert(not f.play(a, {1,2,3}, {seed=-1}))
                assert(not f.play(a, {1,2,3}, {speed=math.huge}))
                assert(not f.play(a, {1,2,3}, {gain=2}))
                assert(not f.play(a, {1,2,3}, {colour={0,1,0}}))
                h = assert(f.play(b, {2,4,6}, {seed=42, scale=2, yaw=1, speed=.5,
                    gain=.5, tint={1,0,0}, inputs={0,1,2,3}}))
                assert(h > 8 and f.alive(h) and not f.alive(a))
            elseif n == 2 then
                assert(f.move(h,{8,9,10}) and f.pause(h))
                assert(f.inputs(h,{4,5,6,7}) and f.trigger(h,2))
                assert(not f.trigger(h,4) and not f.trigger(h,1.5))
            elseif n == 3 then
                assert(f.move(h,{9,10,11},0) and f.resume(h) and f.tail(h) and f.stop(h))
            elseif n == 4 then
                assert(not f.alive(h))
                local other = assert(f.play(a, {1,2,3}))
                assert(other ~= h and not f.stop(h) and f.alive(other))
            elseif n == 5 then
                assert(not f.ready(a) and not f.play(a,{1,2,3}))
            else error('disable owner probe') end
        end))
    )", R"(
        local f = rm.fx
        local key = assert(f.load('effects/test.efkefc'))
        local h
        assert(rm.event('host.frame', function()
            -- A missing camera must be visible before this callback can enqueue a stale flash.
            if h and not rm.camera() then
                assert(not f.ready(key) and not f.play(key,{9,9,9}))
            end
        end))
        assert(rm.event('host.settings_save', function()
            if h then assert(f.alive(h)) return end
            h = assert(f.play(key,{10,11,12}))
            assert(not f.stop(h-1) and not f.alive(h-1))
        end))
    )");
    assert(runtime_mods_loaded_count() == 2 && camera_watch_count == watches + 1);
    int reads = camera_reads;
    auto event = [] { runtime_mods_events_emit("host.settings_save", 0); runtime_mods_events_drain(); };
    auto check = [] {
        assert(!runtime_mods_error_count("lua-fx-a") && !runtime_mods_error_count("lua-fx-b"));
    };
    CamRecord &v = test_camera;
    v = {};
    g_present_count = 5;
    m.status = F8_EMPTY;
    runtime_mods_frame(1); // no capture
    assert(camera_reads == reads + 1);
    v.seq = 1;
    v.present = 3;
    // Rotated view: right +Z, up +Y, back -X, eye (11,22,33).
    v.view[2] = -1; v.view[5] = v.view[8] = v.view[15] = 1;
    v.view[12] = -33; v.view[13] = -22; v.view[14] = 11;
    v.proj[0] = 1; v.proj[5] = 2; v.proj[11] = v.proj[14] = -1; v.fovy = 1;
    v.near = 1; v.far = 1000;
    runtime_mods_frame(1); // stale
    v.present = 5;
    runtime_mods_frame(7); // invalid step
    v.view[5] = 0;
    runtime_mods_frame(1); // singular
    assert(m.status == F8_EMPTY);
    v.view[5] = 1;
    runtime_mods_frame(.5f);
    assert(camera_reads == reads + 5); // One query per pump across both Lua clients.
    assert(m.status == F8_LOADING && m.valid && m.pack.groups == 2 && m.pack.files.count("g0/p.png"));
    const auto &c = m.camera;
    assert(c.eye[0] == 11 && c.eye[1] == 22 && c.eye[2] == 33 && c.age == .5f);
    assert(c.up[1] == 1 && c.forward[0] == 1 && c.sx == 1 && c.sy == 2 && c.nearZ == 1 && c.farZ == 1000);
    m.status = F8_PRIME;
    runtime_mods_frame(0);
    assert(c.age == .5f);
    m.status = F8_READY;
    runtime_mods_frame(1);
    assert(m.busy && c.age == 1.5f && rm_effects_owner_count() == 2);
    auto *other = client(m, m.job.owner);
    assert(other);
    other->routes[0] = other->destination = 2;
    m.external[2].owner = other->token;
    other->answer = 1;
    m.job = {};
    m.busy = false;
    g_present_count = 6; // capture 5, pump 6, next gameplay callback before pump 7
    runtime_mods_frame(1);
    assert(c.age == 2.5f);
    g_present_count = 7;
    event(); check();
    auto &x = m.slots[0], &y = m.slots[1];
    assert(x.seed == 42 && x.key == 1 && y.key == 2 && x.owner != y.owner);
    assert(x.pose.x == 2 && x.inputs[2] == 2 && x.rgb[0] == 255 && !x.rgb[1]);
    event(); check();
    assert(x.pose.x == 8 && x.pose.scale == 2 && x.pose.speed == .5f && x.pose.gain == .5f && x.pose.yaw == 1);
    assert(x.inputs[0] == 4 && x.pending[2] && x.pause && !y.pause);
    event(); check();
    assert(!x.pose.yaw && !x.pause && x.tail && x.stop && !y.stop);
    x = {};
    event(); check();
    assert(x.id && !x.stop && x.key == 0);
    runtime_mods_frame(1); // present 7: last pump was recent, capture 5 has just expired
    event(); check();
    assert(c.age == 2.5f && !m.slots[2].id);
    for (int i = 0; i < 3; ++i) event();
    assert(runtime_mods_error_count("lua-fx-a") == 3 && !runtime_mods_error_count("lua-fx-b"));
    assert(x.stop && !y.stop && rm_effects_owner_count() == 1);
    g_present_count = v.present = 8;
    runtime_mods_frame(1);
    assert(c.age == 3.5f && !y.stop);
    runtime_mods_shutdown();
    assert(!rm_effects_owner_count() && m.status == F8_DRAIN && y.stop);
    m.status = F8_EMPTY;
    m.slots = {};
    m.external = {};
    m.valid = false;
    v = {};
    g_present_count = 0;
    rm_effects_playback_install(nullptr);
    rm_effects_owner_install(nullptr);
    std::puts("PASS Lua effects: registration, camera, playback, stale handles, per-owner teardown");
}
