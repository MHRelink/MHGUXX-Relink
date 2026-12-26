// OHOS Graphics Accelerate Kit / XEngine Kit capability probe (runtime/platform/ohos_xengine.h).
//
// HarmonyOS ships two GPU-side accelerators the port can use, both optional and both region- and
// hardware-limited:
//
//   libframegeneration.so (Graphics Accelerate Kit, SystemCapability.GraphicsGame.RenderAccelerate,
//   API 12+): frame generation - interpolate or extrapolate a predicted frame between two rendered
//   ones. Vulkan entry points are HMS_FG_*_VK (frame_generation_vk.h). Phone/Tablet only.
//
//   libxengine.so (XEngine Kit, SystemCapability.Graphic.XEngine, API 12+): super resolution
//   (empty/spatial GPU, spatial AI, temporal AI), adaptive VRS, subpass shading, ray tracing. Maleoon
//   GPUs only - Huawei's own. Vulkan side is queried through
//   HMS_XEG_EnumerateDeviceExtensionProperties.
//
// Neither library is in this SDK's sysroot, and a device that lacks one (or whose GPU is not a
// Maleoon, or an image outside mainland China) must lose only the feature. So both are dlopen'd and
// every entry point is optional, the same way ohos_sched.c treats libqos.so and DisplaySoloist.
//
// This file only probes. Wiring frame generation into the render loop means taking over present
// (predicted/real frames alternating, with the depth and camera matrices handed to the kit), which is
// a change to runtime/nvn/vulkan/device.c and worth doing only once a phone is known to accept it.
#define _GNU_SOURCE
#include "ohos_xengine.h"

#include <dlfcn.h>
#include <stdio.h>
#include <string.h>

#include "../log.h"

// ---- frame_generation_vk.h: the opaque types, restated -------------------------------------------
// The header is not in the sysroot and its structs are simple, so only the members this probe needs
// are mirrored. FG_ContextDescription_VK is passed to HMS_FG_CreateContext_VK; the probe fills the
// Vulkan handles and leaves framesInFlight at 1 (one frame in flight: the kit's documented minimum).

typedef struct FG_Context_VK FG_Context_VK;

typedef struct {
    void *vkInstance;          // VkInstance
    void *vkPhysicalDevice;    // VkPhysicalDevice
    void *vkDevice;            // VkDevice
    uint8_t framesInFlight;    // 1..2
    void *fnVulkanLoaderFunction;  // PFN_vkGetInstanceProcAddr
} FG_ContextDescription_VK;

// ---- XEngine: HMS_XEG_EnumerateDeviceExtensionProperties ------------------------------------------
// The Vulkan extension query every XEngine feature goes through. Its VkExtensionProperties layout is
// Vulkan's own (a 256-byte name plus a version), restated here because the probe must not pull in the
// Vulkan headers just for this.

typedef struct {
    char extensionName[256];
    uint32_t specVersion;
} XegExtensionProperties;

typedef int (*XegEnumerateFn)(void *physical_device, uint32_t *count, XegExtensionProperties *props);

static struct {
    int probed;
    OhosAccelCaps caps;
    // libframegeneration.so
    FG_Context_VK *(*fg_create)(const FG_ContextDescription_VK *);
    int (*fg_destroy)(FG_Context_VK **);
    // libxengine.so
    XegEnumerateFn xeg_enumerate;
    int fg_checked;  // 0 not asked, 1 asked (caps.fg_supported holds the answer)
    // adaptive VRS (ohos_xengine_vrs.c): the three entry points, all-or-nothing like the kits above, and
    // whether the device's extension list named XEG_adaptive_vrs (the only place it says it accepts it).
    OhosXegVrsApi vrs;
    int vrs_extension;
} g_accel;

// ---- library loading -----------------------------------------------------------------------------
// One dlopen each, resolved to a complete set or none: a partial library is a library this image
// cannot use, and pretending otherwise would fail later at the first call.

static void load_framegeneration(void) {
    void *h = dlopen("libframegeneration.so", RTLD_NOW | RTLD_LOCAL);
    if (!h) return;
    *(void **)&g_accel.fg_create = dlsym(h, "HMS_FG_CreateContext_VK");
    *(void **)&g_accel.fg_destroy = dlsym(h, "HMS_FG_DestroyContext_VK");
    if (!g_accel.fg_create || !g_accel.fg_destroy) {
        g_accel.fg_create = NULL;
        g_accel.fg_destroy = NULL;
        return;
    }
    g_accel.caps.fg_library = true;
}

static void load_xengine(void) {
    void *h = dlopen("libxengine.so", RTLD_NOW | RTLD_LOCAL);
    if (!h) return;
    *(void **)&g_accel.xeg_enumerate = dlsym(h, "HMS_XEG_EnumerateDeviceExtensionProperties");
    if (!g_accel.xeg_enumerate) return;
    g_accel.caps.xeg_library = true;
    // Adaptive VRS rides on the same library and is resolved with it, but stays a separate set: an image
    // with the query and no VRS entry points is a library this feature cannot use, not a broken library.
    *(void **)&g_accel.vrs.create = dlsym(h, "HMS_XEG_CreateAdaptiveVRS");
    *(void **)&g_accel.vrs.dispatch = dlsym(h, "HMS_XEG_CmdDispatchAdaptiveVRS");
    *(void **)&g_accel.vrs.destroy = dlsym(h, "HMS_XEG_DestroyAdaptiveVRS");
}

const OhosXegVrsApi *ohos_xeg_vrs_api(void) {
    ohos_accel_probe();
    return &g_accel.vrs;
}

bool ohos_xeg_vrs_extension(void) { return g_accel.vrs_extension != 0; }

// The XEngine device-extension list read early: device.c must know whether XEG_adaptive_vrs is advertised
// BEFORE the Vulkan device is created (it enables VK_KHR_fragment_shading_rate for it there), while the
// full frame generation probe only runs after the device exists. Idempotent.
void ohos_xeg_probe_extensions(void *vk_physical_device) {
    static int done;
    if (done || !vk_physical_device) return;
    ohos_accel_probe();
    if (!g_accel.caps.xeg_library) return;
    done = 1;
    probe_xengine_extensions(vk_physical_device);
}

const OhosAccelCaps *ohos_accel_probe(void) {
    if (g_accel.probed) return &g_accel.caps;
    g_accel.probed = 1;
    g_accel.caps.fg_max_fps = 0;
    load_framegeneration();
    load_xengine();
    // One line each way: a log then says which accelerators this image even carries, before anything
    // tries to use one.
    rt_log("[ohos] graphics accelerate: frame generation %s, xengine %s\n",
           g_accel.caps.fg_library ? "yes" : "absent (no libframegeneration.so)",
           g_accel.caps.xeg_library ? "yes" : "absent (no libxengine.so)");
    return &g_accel.caps;
}

// XEngine: ask the GPU which of its Vulkan extensions it advertises. The names are the kit's feature
// identifiers (VK_HMS_XEG_spatial_upscale, ..._temporal_upscale, ..._adaptive_vrs, ..._rt_reflection, ...),
// and the list is what decides whether super resolution is worth wiring in at all. Logged once, in
// full, because the set differs per Maleoon chip.
void probe_xengine_extensions(void *vk_physical_device) {
    if (!g_accel.caps.xeg_library || !g_accel.xeg_enumerate || !vk_physical_device) return;
    uint32_t n = 0;
    if (g_accel.xeg_enumerate(vk_physical_device, &n, NULL) != 0 || n == 0) {
        rt_log("[ohos] xengine: reports no device extensions\n");
        return;
    }
    if (n > 32) n = 32;  // (the kit has well under this; a wild count would be a broken answer)
    XegExtensionProperties props[32];
    uint32_t got = n;
    if (g_accel.xeg_enumerate(vk_physical_device, &got, props) != 0) got = 0;
    g_accel.caps.xeg_extensions = (int)got;
    char list[512];
    size_t o = 0;
    list[0] = 0;
    for (uint32_t i = 0; i < got; i++) {
        const char *name = props[i].extensionName;
        // The one gate adaptive VRS has: the kit documents this query as the way to know whether the GPU
        // accepts XEG_adaptive_vrs, so the answer is kept rather than re-derived from the count.
        if (!strcmp(name, "XEG_adaptive_vrs")) g_accel.vrs_extension = 1;
        int w = snprintf(list + o, sizeof list - o, "%s%s", i ? ", " : "", name);
        if (w < 0 || (size_t)w >= sizeof list - o) break;
        o += (size_t)w;
    }
    rt_log("[ohos] xengine: %u device extension(s): %s\n", got, list);
}

bool ohos_accel_probe_framegen(void *vk_instance, void *vk_physical_device, void *vk_device,
                               void *vk_get_instance_proc_addr) {
    ohos_accel_probe();
    // The XEngine list only needs the physical device, so it is read even when frame generation is
    // absent (the two kits are independent).
    probe_xengine_extensions(vk_physical_device);
    if (!g_accel.caps.fg_library) return false;
    if (g_accel.fg_checked) return g_accel.caps.fg_supported;
    g_accel.fg_checked = 1;
    if (!vk_instance || !vk_physical_device || !vk_device || !vk_get_instance_proc_addr) {
        rt_log("[ohos] frame generation: not asked (no Vulkan device yet)\n");
        return false;
    }
    FG_ContextDescription_VK desc;
    memset(&desc, 0, sizeof desc);
    desc.vkInstance = vk_instance;
    desc.vkPhysicalDevice = vk_physical_device;
    desc.vkDevice = vk_device;
    desc.framesInFlight = 1;
    desc.fnVulkanLoaderFunction = vk_get_instance_proc_addr;
    // nullptr back is the documented "not supported on this hardware" answer, not an error to retry.
    FG_Context_VK *ctx = g_accel.fg_create(&desc);
    g_accel.caps.fg_supported = ctx != NULL;
    if (ctx) g_accel.fg_destroy(&ctx);
    rt_log("[ohos] frame generation: %s\n",
           g_accel.caps.fg_supported ? "supported by this device"
                                     : "refused (absent support, unsupported GPU, or outside mainland China)");
    return g_accel.caps.fg_supported;
}
