// XEngine spatial upscale on HarmonyOS (runtime/nvn/vulkan/xeg_upscale.h): the port's upscaler instead of FSR 3.1.
//
// Why it sits where it does: fsr.c owns the step that turns the game's full-screen image H into the output-size H'
// (hud_start -> run_fsr) and the stand-in images everything else is redirected onto (st_h / st_p / st_d). XEngine's
// spatial upscale is input image -> output image and nothing else, so it replaces only the filler of H'; the redirect,
// the present hook and plain scaling stay FSR's. That keeps the two paths on one skeleton and means a device without
// the kit loses nothing - it just runs FSR, as before.
//
// Why dlopen: libxengine.so is a system library of the XEngine Kit (SystemCapability.Graphic.XEngine), present only on
// Maleoon GPUs, mainland-China images, API 12+. Linking it would make the whole runtime fail to load on every other
// device, so it is opened at first use and every entry point is optional - the same shape as ohos_xengine.c's probe.
//
// Why the sharpness is part of the instance key: HMS_XEG_CreateSpatialUpscale bakes it into the object ("当结构体中的
// 信息变化时，需要创建新的XEG_SpatialUpscale对象"), and [Upscaler] Sharpness can change while the game runs.
#define _GNU_SOURCE
#include "xeg_upscale.h"

#ifdef MHGU_OHOS
#include <dlfcn.h>
#include <stdlib.h>
#include <string.h>

#include "../../config.h"
#include "../../rt.h"
#include "../../platform/ohos_xengine.h"
#include "xeg_ai_upscale.h"

// ---- xeg_vulkan_spatial_upscale.h, restated ---------------------------------------------------------------
// The header is not in this SDK's sysroot (26.0.0 native), and the kit is opened at run time anyway, so the three
// declarations it needs are mirrored here, signature for signature from the API reference (docs/ohos-accel/xeg.md).
// Note CmdRenderSpatialUpscale and DestroySpatialUpscale return void, unlike most Vk-style entry points.

typedef struct XEG_SpatialUpscale_T *XEG_SpatialUpscale;  // VK_DEFINE_HANDLE

typedef struct {
    VkExtent2D inputSize;    // must equal the input view's size
    VkRect2D inputRegion;    // the part of the input that is sampled
    VkExtent2D outputSize;   // must equal the output view's size
    VkRect2D outputRegion;   // the part of the output that is written
    VkFormat format;         // the input image's format
    float sharpness;         // 0.0 - 1.0 (over-sharpening shows as noise)
} XEG_SpatialUpscaleCreateInfo;

typedef struct {
    VkImageView inputImage;
    VkImageView outputImage;
} XEG_SpatialUpscaleDescription;

// xeg_vulkan_extension.h: what HMS_XEG_EnumerateDeviceExtensionProperties fills (Vulkan's own shape, 256-byte name).
typedef struct {
    char extensionName[256];
    uint32_t version;
} XegExtensionProperties;

#define XEG_SPATIAL_UPSCALE_EXTENSION_NAME "XEG_spatial_upscale"

typedef VkResult (*PfnCreate)(VkDevice, const XEG_SpatialUpscaleCreateInfo *, XEG_SpatialUpscale *);
typedef void (*PfnCmdRender)(VkCommandBuffer, XEG_SpatialUpscale, XEG_SpatialUpscaleDescription *);
typedef void (*PfnDestroy)(XEG_SpatialUpscale);
typedef VkResult (*PfnEnumerate)(VkPhysicalDevice, uint32_t *, XegExtensionProperties *);

// ---- state ------------------------------------------------------------------------------------------------
// One instance at a time: the port upscales one picture per frame, and a second instance would only be a cache for
// settings nobody toggles mid-frame.
static struct {
    int mode;             // XEG_SR_*, decided once by xeg_sr_mode
    bool decided;
    void *lib;            // libxengine.so
    PfnCreate create;
    PfnCmdRender cmd_render;
    PfnDestroy destroy;
    PfnEnumerate enumerate;
    XEG_SpatialUpscale inst;
    // what the live instance was made for: any change means recreate
    uint32_t in_w, in_h, out_w, out_h;
    VkFormat format;
    float sharpness;
    bool atexit_done;
} g_xr = {.mode = XEG_SR_FSR};

// The kit's own extension list decides whether this GPU takes spatial upscale. ohos_xengine.c logs the same list at
// start-up, but it only caches a count, and that probe runs from the frame generation path - so ask here as well
// rather than depend on another feature having been probed first.
static bool has_spatial_upscale(VkPhysicalDevice phys) {
    if (!g_xr.enumerate || phys == VK_NULL_HANDLE) return false;
    uint32_t n = 0;
    if (g_xr.enumerate(phys, &n, NULL) != VK_SUCCESS || n == 0) return false;
    if (n > 64) n = 64;  // (the kit advertises a handful; a wild count is a broken answer)
    static XegExtensionProperties props[64];
    uint32_t got = n;
    if (g_xr.enumerate(phys, &got, props) != VK_SUCCESS) return false;
    for (uint32_t i = 0; i < got; i++)
        if (strcmp(props[i].extensionName, XEG_SPATIAL_UPSCALE_EXTENSION_NAME) == 0) return true;
    return false;
}

// Opens the kit and resolves the three entry points, as a set: a partial library is one this image cannot use, and
// pretending otherwise would fail later inside a command buffer.
static const char *load_kit(void) {
    if (g_xr.create) return NULL;
    if (!g_xr.lib) g_xr.lib = dlopen("libxengine.so", RTLD_NOW | RTLD_LOCAL);
    if (!g_xr.lib) return "no libxengine.so";
    *(void **)&g_xr.create = dlsym(g_xr.lib, "HMS_XEG_CreateSpatialUpscale");
    *(void **)&g_xr.cmd_render = dlsym(g_xr.lib, "HMS_XEG_CmdRenderSpatialUpscale");
    *(void **)&g_xr.destroy = dlsym(g_xr.lib, "HMS_XEG_DestroySpatialUpscale");
    *(void **)&g_xr.enumerate = dlsym(g_xr.lib, "HMS_XEG_EnumerateDeviceExtensionProperties");
    if (!g_xr.create || !g_xr.cmd_render || !g_xr.destroy || !g_xr.enumerate) return "libxengine.so lacks the spatial upscale entry points";
    return NULL;
}

static void destroy_instance(void) {
    if (g_xr.inst && g_xr.destroy) {
        // A resolution change rebuilds while the previous instance's frames may still be in flight, and the exit
        // path has the same question; one wait covers both. It is cheap in practice: a rebuild happens on a size or
        // sharpness change, not per frame.
        if (!vk_exiting() && g_vk.dev) vkDeviceWaitIdle(g_vk.dev);
        g_xr.destroy(g_xr.inst);
        LOG("[xeg-sr] instance destroyed\n");
    }
    g_xr.inst = NULL;
    g_xr.in_w = g_xr.in_h = g_xr.out_w = g_xr.out_h = 0;
    g_xr.format = VK_FORMAT_UNDEFINED;
}

int xeg_sr_mode(void) {
    if (g_xr.decided) return g_xr.mode;
    g_xr.decided = true;
    // [Graphics] AccelPreset is the single user-facing choice; env overrides remain for testing.
    if (g_config.accel_preset == ACCEL_OFF || (getenv("MHGU_UPSCALER") && !strcmp(getenv("MHGU_UPSCALER"), "off"))) {
        LOG("[xeg-sr] off: the picture is only scaled\n");
        return g_xr.mode = XEG_SR_OFF;
    }
    const char *e = getenv("MHGU_UPSCALER");
    // MHGU_UPSCALER is config.c's [Upscaler] Method (fsr3 / sgsr2) as well: those spellings, and no value at all,
    // keep the port exactly as it was. Only "xeg" and "off" are this file's, and neither is a Method config_parse
    // accepts, so the two meanings cannot collide.
    if (!e || !*e) e = "xeg";  // ACCEL-ON default: XEngine spatial upscale when nothing else says otherwise
    if (strcmp(e, "off") == 0) {
        LOG("[xeg-sr] off: the picture is only scaled\n");
        return g_xr.mode = XEG_SR_OFF;
    }
#ifdef MHGU_OHOS
    // OHOS routing: the game's [Upscaler] Method (fsr3 / sgsr2 / fsr) all mean "the hardware upscaler" here -
    // XEngine replaces FSR entirely on HarmonyOS (FSR 3.1 cannot even create its context on Maleoon 935).
    // PC and Android keep FSR untouched: this file is MHGU_OHOS-only, so the routing below never compiles there.
    if (strcmp(e, "xeg") != 0)
        LOG("[xeg-sr] routing %s -> XEG (OHOS)\n", e);
    e = "xeg";
#endif
    if (strcmp(e, "xeg") != 0) return g_xr.mode = XEG_SR_FSR;  // fsr, fsr3, sgsr2: FSR's own choice, untouched
    const char *why = load_kit();
    if (why) {
        LOG("[xeg-sr] absent (%s), falling back to FSR\n", why);
        return g_xr.mode = XEG_SR_FSR;
    }
    // Cheap pre-check through the port's own probe (it logs the library's presence), then the real question: does
    // this GPU advertise the feature. Both are needed - a loaded library on a non-Maleoon GPU answers no extensions.
    ohos_accel_probe();
    if (!has_spatial_upscale(g_vk.phys)) {
        LOG("[xeg-sr] absent (this GPU does not advertise %s), falling back to FSR\n", XEG_SPATIAL_UPSCALE_EXTENSION_NAME);
        return g_xr.mode = XEG_SR_FSR;
    }
    LOG("[xeg-sr] XEngine spatial upscale available\n");
    return g_xr.mode = XEG_SR_XEG;
}

// Builds the instance for this frame's sizes, or rebuilds it when they (or the format / sharpness) changed.
// Returns false with g_xr.mode dropped to FSR: a kit that refuses one picture will refuse the next.
static bool ensure_instance(uint32_t iw, uint32_t ih, uint32_t ow, uint32_t oh, VkFormat fmt, float sharpness) {
    if (g_xr.inst && g_xr.in_w == iw && g_xr.in_h == ih && g_xr.out_w == ow && g_xr.out_h == oh && g_xr.format == fmt &&
        g_xr.sharpness == sharpness)
        return true;
    if (g_xr.inst) {
        destroy_instance();  // resolution change: the old object's sizes are baked in
        LOG("[xeg-sr] rebuilding for %ux%u -> %ux%u\n", iw, ih, ow, oh);
    }
    if (!g_xr.atexit_done) {
        g_xr.atexit_done = true;
        // device.c's exit handler waits for the device and then _exit()s, so this only has to cover the paths that
        // leave through exit() without a device wait: freeing before that is the kit's business, not the driver's.
        atexit(destroy_instance);
    }
    XEG_SpatialUpscaleCreateInfo ci = {
        .inputSize = {iw, ih},
        .inputRegion = {{0, 0}, {(int32_t)iw, (int32_t)ih}},
        .outputSize = {ow, oh},
        .outputRegion = {{0, 0}, {(int32_t)ow, (int32_t)oh}},
        .format = fmt,
        .sharpness = sharpness,
    };
    XEG_SpatialUpscale inst = NULL;
    VkResult r = g_xr.create(g_vk.dev, &ci, &inst);
    if (r != VK_SUCCESS || !inst) {
        LOG("[xeg-sr] absent (CreateSpatialUpscale failed: %d), falling back to FSR\n", (int)r);
        g_xr.mode = XEG_SR_FSR;
        return false;
    }
    g_xr.inst = inst;
    g_xr.in_w = iw, g_xr.in_h = ih, g_xr.out_w = ow, g_xr.out_h = oh, g_xr.format = fmt, g_xr.sharpness = sharpness;
    LOG("[xeg-sr] active %ux%u -> %ux%u sharpness=%.2f\n", iw, ih, ow, oh, (double)sharpness);
    return true;
}

bool xeg_sr_run(NvnTexture *in, NvnTexture *out, float sharpness) {
    if (xeg_sr_mode() != XEG_SR_XEG) return false;
    if (xeg_ai_sr_run(in, out, sharpness)) return true;  // Quality preset: AI spatial upscale, GPU spatial as fallback
    if (!in || !out || !in->backend || !out->backend) return false;
    TexBackend *ib = in->backend, *ob = out->backend;
    // The kit takes colour views only; a depth stand-in or a multisampled image would be undefined behaviour there.
    if (!(ib->aspect & VK_IMAGE_ASPECT_COLOR_BIT) || !(ob->aspect & VK_IMAGE_ASPECT_COLOR_BIT)) return false;
    if (ib->samples != 1 || ob->samples != 1) return false;
    // inputSize / outputSize must equal the views' sizes exactly, so a stand-in of an unexpected size is a hard no.
    if (ib->width != in->width || ib->height != in->height || ob->width != out->width || ob->height != out->height)
        return false;
    static const VkComponentMapping id = {0};
    VkImageView in_view = vk_image_view(ib, VK_IMAGE_VIEW_TYPE_2D, ib->format, 0, 1, 0, 1, id, VK_IMAGE_ASPECT_COLOR_BIT);
    VkImageView out_view = vk_image_view(ob, VK_IMAGE_VIEW_TYPE_2D, ob->format, 0, 1, 0, 1, id, VK_IMAGE_ASPECT_COLOR_BIT);
    if (!in_view || !out_view) return false;
    if (!ensure_instance(in->width, in->height, out->width, out->height, ib->format, sharpness)) return false;
    VkCommandBuffer cb = vk_cmd();  // outside any render pass: fsr.c's hud_start ends one before upscaling
    vk_full_barrier(cb);            // H is written by the draws before it, read here
    XEG_SpatialUpscaleDescription d = {.inputImage = in_view, .outputImage = out_view};
    g_xr.cmd_render(cb, g_xr.inst, &d);  // void: the kit records the command, it reports nothing
    vk_full_barrier(cb);                 // and the HUD drawn into H' after it must see the result
    return true;
}

#endif  // MHGU_OHOS
