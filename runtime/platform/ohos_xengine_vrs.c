// OHOS XEngine Kit adaptive VRS (自适应可变速率着色, XEG_adaptive_vrs): capability gate, dlopen'd entry
// points, handle lifecycle, and the one call the renderer makes at the end of a pass.
//
// XEngine's adaptive VRS watches the previous frame's colour and this frame's depth, then writes a shading
// rate image: flat, low-contrast tiles are shaded coarser, so the GPU spends its samples where they show.
// Vulkan only consumes such an image one way - declared on the render pass itself as a fragment shading
// rate attachment (VkRenderPassFragmentShadingRateAttachmentInfoKHR). device.c enables
// VK_KHR_fragment_shading_rate (attachment feature only) and exec.c declares the attachment on the game's
// full-size pass (the rate image itself is exec.c's too, VMA-allocated R8_UINT). This file owns the kit:
//
//   - every gate (library, entry points, XEG_adaptive_vrs in the device's list, MHGU_XEG_VRS);
//   - a real XEG_AdaptiveVRS created against the live VkDevice, re-created when the size changes;
//   - the dispatch (previous frame's colour + this frame's depth -> the rate image), recorded into the
//     pass's command buffer just before the pass begins.
//
// Everything is optional and silent: no libxengine.so, no entry point, no extension, or MHGU_XEG_VRS
// unset, and the renderer runs exactly as before. Same shape as ohos_xengine.c and ohos_sched.c.
//
//   MHGU_XEG_VRS=1             enable (default: off - unmeasured on a real phone)
//   MHGU_XEG_VRS_SENSITIVITY=  errorSensitivity, 0.0-1.0 (default 0.5, the kit's own default)
//   MHGU_XEG_VRS_TILE=         16 or 8 (default 16: bigger tiles save more and cost more picture)
#ifdef MHGU_OHOS

#include "ohos_xengine.h"

#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <vulkan/vulkan.h>

#include "../config.h"
#include "../log.h"

// ---- xeg_vulkan_adaptive_vrs.h: restated ---------------------------------------------------------
// The header is not in this SDK's sysroot, so the handle and the two structs are mirrored from the API
// reference (docs/ohos-accel/xeg.md, docs/ohos-accel/xeg-adaptivevrsdescription.md). Both pages list a
// struct's members twice: a summary table, and per-member sections the generator sorts alphabetically.
// The order below follows the summary tables (CreateInfo's reads inputSize, inputRegion, adaptiveTileSize,
// errorSensitivity, flip - which is not alphabetical, so the table is declaration order). Every
// XEG_AdaptiveVRSDescription member is a pointer, which makes a wrong order invisible to sizeof: it would
// silently hand the kit a colour view where the matrix belongs. Unverified against a real header - the
// first on-device run that dispatches is the check.

VK_DEFINE_HANDLE(XEG_AdaptiveVRS)

typedef struct XEG_AdaptiveVRSCreateInfo {
    VkExtent2D inputSize;        // the previous frame's final colour render, in pixels
    VkRect2D inputRegion;        // the region of it the kit may read
    int32_t adaptiveTileSize;    // 16 or 8; bigger is faster and coarser
    float errorSensitivity;      // 0.0-1.0; higher shades coarser
    bool flip;                   // whether the kit flips the image top-to-bottom
} XEG_AdaptiveVRSCreateInfo;

typedef struct XEG_AdaptiveVRSDescription {
    float *reprojectionMatrix;           // 4x4 column-major, may be NULL (then no reprojection)
    VkImageView inputColorImage;         // previous frame's final colour attachment
    VkImageView inputDepthImage;         // this frame's depth attachment
    VkImageView outputShadingRateImage;  // caller-made rate image (2D, depth 1, 1 mip, 1 layer)
} XEG_AdaptiveVRSDescription;

typedef VkResult (*PfnXegCreateVrs)(VkDevice, const XEG_AdaptiveVRSCreateInfo *, XEG_AdaptiveVRS *);
typedef void (*PfnXegDispatchVrs)(VkCommandBuffer, XEG_AdaptiveVRS, XEG_AdaptiveVRSDescription *);
// (HMS_XEG_DestroyAdaptiveVRS returns void, not VkResult: docs/ohos-accel/xeg.md PFN_HMS_XEG_DestroyAdaptiveVRS.)
typedef void (*PfnXegDestroyVrs)(XEG_AdaptiveVRS);

static struct {
    pthread_mutex_t lock;    // guards creation / destruction (renderer init and teardown both reach it)
    int state;               // 0 not tried, 1 enabled, -1 absent (reason in `absent`)
    const char *absent;      // why it is off, for the one log line
    XEG_AdaptiveVRS vrs;     // the kit's object; NULL unless state == 1 and one was made
    uint32_t width, height;  // the size it was made for - a resize means a new object
    int tile;
    float sensitivity;
    PfnXegCreateVrs create;
    PfnXegDispatchVrs dispatch;
    PfnXegDestroyVrs destroy;
} g_vrs = {.lock = PTHREAD_MUTEX_INITIALIZER};

static int env_int(const char *name, int def, int lo, int hi) {
    const char *s = getenv(name);
    if (!s || !*s) return def;
    char *end;
    long v = strtol(s, &end, 10);
    if (end == s || v < lo || v > hi) return def;
    return (int)v;
}

static float env_float(const char *name, float def) {
    const char *s = getenv(name);
    if (!s || !*s) return def;
    char *end;
    float v = strtof(s, &end);
    if (end == s || !(v >= 0.0f && v <= 1.0f)) return def;  // (also turns NaN away)
    return v;
}

// Resolves the three entry points once. libxengine.so is dlopen'd, never DT_NEEDED: an image without it must
// still start this runtime, and a hard link would fail at load time instead.
static bool resolve(void) {
    const OhosXegVrsApi *api = ohos_xeg_vrs_api();
    if (!api->create || !api->dispatch || !api->destroy) return false;
    g_vrs.create = (PfnXegCreateVrs)api->create;
    g_vrs.dispatch = (PfnXegDispatchVrs)api->dispatch;
    g_vrs.destroy = (PfnXegDestroyVrs)api->destroy;
    return true;
}

// Every gate but the VkDevice: the library, its entry points, the extension the GPU advertises (read by the
// probe, which needs the physical device) and the user's switch. Cached, and logs one line either way.
static bool available(void) {
    pthread_mutex_lock(&g_vrs.lock);
    if (g_vrs.state) {
        bool on = g_vrs.state > 0;
        pthread_mutex_unlock(&g_vrs.lock);
        return on;
    }
    g_vrs.state = -1;  // (absent until every gate below passes)
    const char *want = getenv("MHGU_XEG_VRS");
    if (g_config.accel_preset == ACCEL_OFF) {  // the Off preset turns off both upscale and adaptive VRS
        g_vrs.absent = "acceleration preset Off";
    } else if (want && *want && !strcmp(want, "0")) {
        g_vrs.absent = "MHGU_XEG_VRS off";
    } else if (!resolve()) {
        g_vrs.absent = "no libxengine.so or no HMS_XEG_AdaptiveVRS entry points";
    } else if (!ohos_xeg_vrs_extension()) {
        g_vrs.absent = "XEG_adaptive_vrs not advertised";
    } else {
        g_vrs.tile = env_int("MHGU_XEG_VRS_TILE", 16, 8, 16);
        if (g_vrs.tile != 16 && g_vrs.tile != 8) g_vrs.tile = 16;  // (the kit documents these two, nothing else)
        g_vrs.sensitivity = env_float("MHGU_XEG_VRS_SENSITIVITY", 0.5f);
        g_vrs.state = 1;
    }
    bool on = g_vrs.state > 0;
    pthread_mutex_unlock(&g_vrs.lock);
    if (!on) rt_log("[xeg-vrs] absent (%s)\n", g_vrs.absent);
    else rt_log("[xeg-vrs] enabled: tile=%d sensitivity=%.2f\n", g_vrs.tile, g_vrs.sensitivity);
    return on;
}

bool ohos_xeg_vrs_available(void) { return available(); }

// The kit binds a VRS object to the size it was made for, so a resize means a new one. Creating is the only
// call here that can fail for a reason worth reporting (the GPU refusing the tile size or sensitivity), and
// it happens once per size, not per frame.
static bool make_handle(void *vk_device, uint32_t width, uint32_t height) {
    if (!vk_device || !width || !height) return false;
    pthread_mutex_lock(&g_vrs.lock);
    bool ok = true;
    if (g_vrs.vrs && (g_vrs.width != width || g_vrs.height != height)) {
        g_vrs.destroy(g_vrs.vrs);  // (the old size's object is useless once the region changes)
        g_vrs.vrs = NULL;
    }
    if (!g_vrs.vrs) {
        XEG_AdaptiveVRSCreateInfo ci;
        memset(&ci, 0, sizeof ci);
        ci.inputSize.width = width;
        ci.inputSize.height = height;
        ci.inputRegion.extent.width = width;
        ci.inputRegion.extent.height = height;
        ci.adaptiveTileSize = g_vrs.tile;
        ci.errorSensitivity = g_vrs.sensitivity;
        ci.flip = false;  // (the renderer's targets are already the way round the pass writes them)
        VkResult r = g_vrs.create((VkDevice)vk_device, &ci, &g_vrs.vrs);
        ok = r == VK_SUCCESS && g_vrs.vrs;
        if (!ok) {
            g_vrs.vrs = NULL;
            // Refused once is refused for this size: stop trying rather than per-pass, and say so.
            g_vrs.state = -1;
            g_vrs.absent = "HMS_XEG_CreateAdaptiveVRS refused";
        } else {
            g_vrs.width = width;
            g_vrs.height = height;
        }
    }
    pthread_mutex_unlock(&g_vrs.lock);
    if (!ok) rt_log("[xeg-vrs] absent (%s)\n", g_vrs.absent);
    return ok;
}

// The renderer's single entry point (exec.c begin_pass, right before its full-size pass begins). Returns
// whether it recorded a dispatch.
bool ohos_xeg_vrs_dispatch(void *vk_device, uint32_t width, uint32_t height, void *vk_command_buffer,
                           void *color_view, void *depth_view, void *rate_view, const float *reprojection) {
    if (!available()) return false;
    if (!g_vrs.vrs && !make_handle(vk_device, width, height)) return false;
    if (!vk_command_buffer || !rate_view || !color_view || !depth_view) return false;
    XEG_AdaptiveVRSDescription d;
    memset(&d, 0, sizeof d);
    d.reprojectionMatrix = (float *)reprojection;  // (NULL is allowed and means "no reprojection")
    d.inputColorImage = (VkImageView)color_view;
    d.inputDepthImage = (VkImageView)depth_view;
    d.outputShadingRateImage = (VkImageView)rate_view;
    g_vrs.dispatch((VkCommandBuffer)vk_command_buffer, g_vrs.vrs, &d);
    return true;
}

// Destroys the object. Belongs next to the VkDevice's creation (device.c, outside this file's write domain),
// so nothing calls it yet; the object dies with the process, which is what a shutdown-time leak is worth.
void ohos_xeg_vrs_teardown(void) {
    pthread_mutex_lock(&g_vrs.lock);
    if (g_vrs.vrs) {
        g_vrs.destroy(g_vrs.vrs);
        g_vrs.vrs = NULL;
    }
    g_vrs.width = g_vrs.height = 0;
    pthread_mutex_unlock(&g_vrs.lock);
}

#endif  // MHGU_OHOS
