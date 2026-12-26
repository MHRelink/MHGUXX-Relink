// OHOS Graphics Accelerate Kit (游戏渲染加速服务) capability probe: frame generation (超帧/插帧) and
// XEngine Kit super resolution (超分). See runtime/platform/ohos_xengine.c.
//
// Both kits are optional system libraries that only some HarmonyOS images carry:
//   - libframegeneration.so: SystemCapability.GraphicsGame.RenderAccelerate, API 12+,
//     Phone/Tablet only (TV from 6.1.0(23)), China region.
//   - libxengine.so: SystemCapability.Graphic.XEngine, API 12+, Maleoon GPU only (Huawei's own),
//     China region, no emulator.
// The kits are opened with dlopen at first use, so an image without them (or a device whose GPU is
// not supported) loses the feature and nothing else - the same shape as ohos_sched.c's QoS and
// DisplaySoloist hints.
//
// This header is the probe only: it answers "would this device run them", with one log line, so the
// decision to wire frame generation into the render loop can be made from evidence on the real phone.
#pragma once
#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    // libframegeneration.so present and every documented entry point resolved.
    bool fg_library;
    // FG_Context_VK* HMS_FG_CreateContext_VK() returned non-null: the hardware accepts frame
    // generation. Needs a real VkInstance/VkDevice, so this is only known once the renderer is up.
    bool fg_supported;
    // Frame rate the kit reports as its own limit, 0 when unknown.
    int fg_max_fps;
    // libxengine.so present and the extension query resolved.
    bool xeg_library;
    // Number of HMS_XEG_* device extensions the GPU advertises (0: the GPU is not a Maleoon or the
    // kit refuses this app). The names are logged once.
    int xeg_extensions;
} OhosAccelCaps;

// Probes what the image provides without touching Vulkan (library + symbol resolution only). Safe
// to call before the renderer exists; the result is cached.
const OhosAccelCaps *ohos_accel_probe(void);

// Asks the frame generation kit whether this GPU/device accepts a context. Requires the renderer's
// handles; called once after the Vulkan device is created. Logs the answer. Cached like the probe.
bool ohos_accel_probe_framegen(void *vk_instance, void *vk_physical_device, void *vk_device,
                               void *vk_get_instance_proc_addr);

// ---- XEngine adaptive VRS (XEG_adaptive_vrs) -----------------------------------------------------
// The kit's own Vulkan entry points, resolved through the same dlopen'd libxengine.so. Kept as void* here
// so this header stays free of Vulkan types; ohos_xengine_vrs.c casts them to XEG_'s signatures. NULL in
// every field means the image has no usable VRS entry point.
typedef struct {
    void *create;    // VkResult HMS_XEG_CreateAdaptiveVRS(VkDevice, const XEG_AdaptiveVRSCreateInfo *, XEG_AdaptiveVRS *)
    void *dispatch;  // void HMS_XEG_CmdDispatchAdaptiveVRS(VkCommandBuffer, XEG_AdaptiveVRS, XEG_AdaptiveVRSDescription *)
    void *destroy;   // void HMS_XEG_DestroyAdaptiveVRS(XEG_AdaptiveVRS)
} OhosXegVrsApi;

// The resolved entry points (cached; resolves on first call, so call it after ohos_accel_probe()).
const OhosXegVrsApi *ohos_xeg_vrs_api(void);

// The XEngine device-extension list read early (before the Vulkan device exists): device.c calls this with
// the physical device so ohos_xeg_vrs_extension() is already true when it picks extensions. Idempotent;
// the later full probe does not read the list twice.
void ohos_xeg_probe_extensions(void *vk_physical_device);
void probe_xengine_extensions(void *vk_physical_device);  // (the file-static reader, exposed for the early path)

// Whether the physical device advertised XEG_adaptive_vrs. True after ohos_xeg_probe_extensions() or
// ohos_accel_probe_framegen()
// has read the extension list; false before that. Cached.
bool ohos_xeg_vrs_extension(void);

// Whether the feature passes every gate (library, entry points, extension, MHGU_XEG_VRS=1) and therefore
// may run. Logs one line either way. Requires the renderer to have probed already.
bool ohos_xeg_vrs_available(void);

// The renderer's call, right before the main pass begins: creates the kit's object on first use (and again
// after a resize), then records the kit's dispatch (previous frame's colour + this frame's depth -> the rate
// image). width/height are the pass size; color_view / depth_view / rate_view are VkImageViews in GENERAL;
// reprojection a 4x4 column-major matrix or NULL. Returns whether it recorded a dispatch. exec.c only calls
// it for passes that declare the rate image as a fragment shading rate attachment (device.c enables
// VK_KHR_fragment_shading_rate for exactly that).
bool ohos_xeg_vrs_dispatch(void *vk_device, uint32_t width, uint32_t height, void *vk_command_buffer,
                           void *color_view, void *depth_view, void *rate_view, const float *reprojection);

// Destroys the object. Call before the VkDevice goes away.
void ohos_xeg_vrs_teardown(void);

#ifdef __cplusplus
}
#endif
