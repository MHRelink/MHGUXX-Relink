// nn::vi (display / layer) and nv:: (graphics driver init), implemented on the host.
#include <stdlib.h>
#include <string.h>

#include "../hle.h"
#include "../config.h"
#include "../kernel.h"
#ifdef MHGU_OHOS
#include "../platform/ohos_sched.h"
#include "../platform/ohos_perf.h"
#include "../power_tier.h"
#endif

static uint32_t vsync_r, vsync_w;
static KEvent *vsync_event;
uint32_t vi_vsync_handle(void) { return vsync_r; }
volatile uint64_t g_vsync_count;
uint32_t g_native_window;

// Frame rate. The engine paces itself (frame limiter at main 0xda5d00: sleeps until a frame period has passed, then
// derives its frame delta, which game logic scales by): the target is a float at +0x3c of its main system object
// (pointer in the global at 0x2326764, the same field theboy181's 60fps patch sets). The game puts 30.0 there at
// start and resets it at some transitions, so every presented frame writes the chosen rate back (the 90 / 120 fps
// cheat codes write this same field). The frame delta is in 60 fps frames, measured: walking speed is the same at 30,
// 60 and ~135 fps. The settings' FPS (mhguxx-relink.ini: 30..240, default 60); MHGU_FRAMERATE supplies the initial override. Above the
// monitor's refresh rate the settings' VSync must be Off (immediate present): FIFO / mailbox wait for the display.
#define FPS_OBJ_GLOBAL 0x2326764u
static float framerate(void) { return config_live_fps(); }
void vi_apply_framerate(void) {  // (also called per presented frame: runtime/nvn/vulkan/device.c)
#ifdef MHGU_OHOS
    power_tier_tick();  // idle/menu frame-rate tiers (runtime/power_tier.c); input lifts them at once
#endif
    float want = framerate();
    float display = want;
#ifdef MHGU_OHOS
    // Frame generation (framegen.c): while the generated frame is shown, the game renders at half the
    // display rate and the second present fills the other vsync - 30 rendered + 30 generated = 60 shown.
    // The display rate is capped at 60 here: a 240 fps ini would otherwise mean 120 renders + 120
    // generated per second (measured: power up, fps down), and frame generation's whole point is reach
    // the display rate from half the renders, not to drive a 60 Hz panel at 240 presents. The engine's
    // own limiter takes the halved number; its frame delta scales, so game speed is unchanged (vi.c's
    // own comment: walking speed is the same at 30 and 60).
    extern int vk_framegen_pacing(void);
    if (vk_framegen_pacing()) {
        if (want > 60.0f) want = want > 60.0f ? 60.0f : want;
        display = want;
        want = want * 0.5f;
    }
#endif
    uint32_t obj = LD32(FPS_OBJ_GLOBAL);
    if (obj < HEAP_BASE || obj >= HEAP_BASE + HEAP_MAX) return;  // (not created yet)
    float cur = LDF(obj + 0x3c);
    if (cur != want) STF(obj + 0x3c, want);
#ifdef MHGU_OHOS
    // GamePerformance scene heartbeat: once a second; `idle` carries the power tier down to the system's
    // resource plan (shadows and particles off with the frame rate), not just the number here.
    ohos_perf_tick((int)(display + 0.5f), power_tier_idle());
    if (display > 120) display = 120;    // (the panel's max; a 240-fps ini must not overflow the soloist hint)
    ohos_rate_hint_set(display);         // (DisplaySoloist expected frame rate: the game paces itself, no vi vsync)
#endif
}

static void vsync_step(void) {
    vi_apply_framerate();
    __atomic_add_fetch(&g_vsync_count, 1, __ATOMIC_RELAXED);
    pthread_mutex_lock(&g_klock);
    kernel_signal(vsync_event);
    pthread_mutex_unlock(&g_klock);
}

// The display's vsync event: 60 Hz, or the frame rate target when that is higher (the game waits for it per frame).
static void *vsync_thread(void *arg) {
    (void)arg;
#ifdef MHGU_OHOS
    ohos_qos_set(OHOS_QOS_DEADLINE_REQUEST);  // the frame clock: this thread's wake latency is the frame pacing
#endif
    uint64_t next = plat_now_ns();
    for (;;) {
        float fr = framerate();
        const float rate = fr > 60.0f ? fr : 60.0f;  // (the vsync rate)
#ifdef MHGU_OHOS
        // Display-synced ticks up to 120 Hz: the system's DisplaySoloist also tells the system the frame rate the
        // game wants (its expected frame rate range). Above 120 Hz it cannot help and the timer below paces.
        if (rate <= 120.0f && ohos_frame_wait((int)(rate + 0.5f))) {
            vsync_step();
            next = plat_now_ns();
            continue;
        }
        ohos_frame_stop();  // (leaving the DisplaySoloist path for the timer, or it was not running)
#endif
        const uint64_t period = (uint64_t)(1e9 / rate);
        next += period;
        plat_sleep_until_ns(next);
        uint64_t now = plat_now_ns();
        if (now > next + period * 3) next = now;  // don't burst-signal to catch up
        vsync_step();
    }
    return NULL;
}
HLE_FUNC("_ZN2nn2vi10InitializeEv", vi_initialize) { (void)c; }
HLE_FUNC("_ZN2nn2vi8FinalizeEv", vi_finalize) { (void)c; }

HLE_FUNC("_ZN2nn2vi18OpenDefaultDisplayEPPNS0_7DisplayE", vi_open_default_display) {
    ST32(ARG(0), hle_alloc(0x100));
    RET(0);
}

HLE_FUNC("_ZN2nn2vi12ListDisplaysEPNS0_11DisplayInfoEi", vi_list_displays) {  // DisplayInfo: name[64], ...
    if (ARG(0) && (int32_t)ARG(1) > 0) {
        memset(ARGP(0), 0, 0x60);
        strcpy((char *)ARGP(0), "Default");
        RET(1);
    } else {
        RET(0);
    }
}

HLE_FUNC("_ZN2nn2vi12CloseDisplayEPNS0_7DisplayE", vi_close_display) { (void)c; }

HLE_FUNC("_ZN2nn2vi11CreateLayerEPPNS0_5LayerEPNS0_7DisplayE", vi_create_layer) {
    ST32(ARG(0), hle_alloc(0x100));
    RET(0);
}

HLE_FUNC("_ZN2nn2vi12DestroyLayerEPNS0_5LayerE", vi_destroy_layer) { (void)c; }
HLE_FUNC("_ZN2nn2vi12SetLayerCropEPNS0_5LayerEiiii", vi_set_layer_crop) { RET(0); }
HLE_FUNC("_ZN2nn2vi19SetLayerScalingModeEPNS0_5LayerENS0_11ScalingModeE", vi_set_layer_scaling) { RET(0); }

HLE_FUNC("_ZN2nn2vi15GetNativeWindowEPPvPNS0_5LayerE", vi_get_native_window) {
    if (!g_native_window) g_native_window = hle_alloc(0x100);
    ST32(ARG(0), g_native_window);
    RET(0);
}

HLE_FUNC("_ZN2nn2vi20GetDisplayVsyncEventEPNS_2os15SystemEventTypeEPNS0_7DisplayE", vi_get_vsync_event) {
    if (!vsync_event) {
        vsync_event = kernel_create_event_pair(&vsync_w, &vsync_r);
        pthread_t t;
        pthread_create(&t, NULL, vsync_thread, NULL);
    }
    // nn::os::AttachReadableHandleToSystemEvent(event, handle, managed=false, clear_mode=AutoClear)
    c->r[1] = vsync_r;
    c->r[2] = 0;
    c->r[3] = 1;
    guest_call(c, guest_sym("_ZN2nn2os33AttachReadableHandleToSystemEventEPNS0_15SystemEventTypeEjbNS0_14EventClearModeE"));
    RET(0);
}

HLE_FUNC("_ZN2nv18InitializeGraphicsEPvj", nv_initialize_graphics) { (void)c; }
HLE_FUNC("_ZN2nv16FinalizeGraphicsEv", nv_finalize_graphics) { (void)c; }
HLE_FUNC("_ZN2nv20SetGraphicsAllocatorEPFPvjjS0_EPFvS0_S0_EPFS0_S0_jS0_ES0_", nv_set_allocator) { (void)c; }
HLE_FUNC("_ZN2nv28SetGraphicsDevtoolsAllocatorEPFPvjjS0_EPFvS0_S0_EPFS0_S0_jS0_ES0_", nv_set_dt_allocator) { (void)c; }
