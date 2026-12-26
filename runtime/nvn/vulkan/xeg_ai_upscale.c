// XEngine AI spatial upscale (XEngine Kit 空域AI超分, XEG_neural_upscale) on HarmonyOS.
// Plugs into xeg_upscale.c's xeg_sr_run(), i.e. the same H -> H' step as the GPU spatial upscale: the Quality
// preset runs this first and falls back to the GPU spatial upscale if the kit rejects it. Mirrored from the
// DevEco SDK's xeg_vulkan_neural_upscale.h (since 26.0.0) and opened with dlopen, like xeg_upscale.c.

#ifdef MHGU_OHOS

#include <dlfcn.h>
#include <stdlib.h>
#include <string.h>

#include "../../config.h"
#include "../../rt.h"
#include "xeg_ai_upscale.h"

typedef struct XEG_NeuralUpscale_T *XEG_NeuralUpscale;

typedef struct {
    int sType;  // XEG_STRUCTURE_TYPE_NEURAL_UPSCALE_CREATE_INFO = 8
    const void *pNext;
    VkExtent2D inputSize;
    VkRect2D inputRegion;
    VkExtent2D outputSize;
    VkRect2D outputRegion;
    VkFormat outputFormat;
} XEG_NeuralUpscaleCreateInfo;

typedef struct {
    int sType;  // XEG_STRUCTURE_TYPE_NEURAL_UPSCALE_DESCRIPTION = 9
    const void *pNext;
    VkImageView inputImage;
    VkImageView outputImage;
    float sharpness;
} XEG_NeuralUpscaleDescription;

typedef struct {
    char extensionName[256];
    uint32_t version;
} XegExtensionProperties;

#define XEG_NEURAL_UPSCALE_EXTENSION_NAME "XEG_neural_upscale"
#define XEG_STRUCTURE_TYPE_NEURAL_UPSCALE_CREATE_INFO 8
#define XEG_STRUCTURE_TYPE_NEURAL_UPSCALE_DESCRIPTION 9

typedef VkResult (*PfnCreate)(VkDevice, const XEG_NeuralUpscaleCreateInfo *, XEG_NeuralUpscale *);
typedef VkResult (*PfnCmdRender)(VkCommandBuffer, XEG_NeuralUpscale, const XEG_NeuralUpscaleDescription *);
typedef void (*PfnDestroy)(XEG_NeuralUpscale);
typedef VkResult (*PfnEnumerate)(VkPhysicalDevice, uint32_t *, XegExtensionProperties *);

static struct {
    bool decided, ok;
    bool failed;             // Create / CmdRender refused: do not retry every frame
    void *lib;
    PfnCreate create;
    PfnCmdRender cmd_render;
    PfnDestroy destroy;
    PfnEnumerate enumerate;
    XEG_NeuralUpscale inst;
    uint32_t in_w, in_h, out_w, out_h;
    VkFormat out_fmt;
    float sharpness;
    bool atexit_done;
} g_ai;

static void destroy_instance(void) {
    if (g_ai.inst && g_ai.destroy) {
        if (!vk_exiting() && g_vk.dev) vkDeviceWaitIdle(g_vk.dev);
        g_ai.destroy(g_ai.inst);
        LOG("[xeg-ai] instance destroyed\n");
    }
    g_ai.inst = NULL;
    g_ai.in_w = g_ai.in_h = g_ai.out_w = g_ai.out_h = 0;
    g_ai.out_fmt = VK_FORMAT_UNDEFINED;
}

static bool load_kit(void) {
    if (g_ai.create && g_ai.enumerate) return true;
    if (!g_ai.lib) g_ai.lib = dlopen("libxengine.so", RTLD_NOW | RTLD_LOCAL);
    if (!g_ai.lib) return false;
    *(void **)&g_ai.create = dlsym(g_ai.lib, "HMS_XEG_CreateNeuralUpscale");
    *(void **)&g_ai.cmd_render = dlsym(g_ai.lib, "HMS_XEG_CmdRenderNeuralUpscale");
    *(void **)&g_ai.destroy = dlsym(g_ai.lib, "HMS_XEG_DestroyNeuralUpscale");
    *(void **)&g_ai.enumerate = dlsym(g_ai.lib, "HMS_XEG_EnumerateDeviceExtensionProperties");
    return g_ai.create && g_ai.cmd_render && g_ai.destroy && g_ai.enumerate;
}

bool xeg_ai_available(void) {
    if (g_ai.decided) return g_ai.ok;
    g_ai.decided = true;
    if (g_config.accel_preset != ACCEL_QUALITY) return false;
    if (!load_kit()) {
        LOG("[xeg-ai] absent (libxengine.so lacks the neural upscale entry points), falling back to XEG spatial upscale\n");
        return false;
    }
    uint32_t n = 0;
    if (g_ai.enumerate(g_vk.phys, &n, NULL) != VK_SUCCESS || n == 0 || n > 64) return false;
    static XegExtensionProperties props[64];
    uint32_t got = n;
    if (g_ai.enumerate(g_vk.phys, &got, props) != VK_SUCCESS) return false;
    for (uint32_t i = 0; i < got; i++)
        if (!strcmp(props[i].extensionName, XEG_NEURAL_UPSCALE_EXTENSION_NAME))
            return g_ai.ok = true;
    LOG("[xeg-ai] absent (this GPU does not advertise %s), falling back to XEG spatial upscale\n",
        XEG_NEURAL_UPSCALE_EXTENSION_NAME);
    return false;
}

static bool ensure_instance(uint32_t iw, uint32_t ih, uint32_t ow, uint32_t oh, VkFormat ofmt, float sharpness) {
    if (g_ai.inst && g_ai.in_w == iw && g_ai.in_h == ih && g_ai.out_w == ow && g_ai.out_h == oh &&
        g_ai.out_fmt == ofmt && g_ai.sharpness == sharpness)
        return true;
    if (g_ai.inst) destroy_instance();
    if (!g_ai.atexit_done) {
        g_ai.atexit_done = true;
        atexit(destroy_instance);
    }
    XEG_NeuralUpscaleCreateInfo ci = {
        .sType = XEG_STRUCTURE_TYPE_NEURAL_UPSCALE_CREATE_INFO,
        .inputSize = {iw, ih},
        .inputRegion = {{0, 0}, {(int32_t)iw, (int32_t)ih}},
        .outputSize = {ow, oh},
        .outputRegion = {{0, 0}, {(int32_t)ow, (int32_t)oh}},
        .outputFormat = ofmt,
    };
    XEG_NeuralUpscale inst = NULL;
    VkResult r = g_ai.create(g_vk.dev, &ci, &inst);
    if (r != VK_SUCCESS || !inst) {
        LOG("[xeg-ai] CreateNeuralUpscale failed (%d), falling back to XEG spatial upscale\n", (int)r);
        g_ai.failed = true;
        return false;
    }
    g_ai.inst = inst;
    g_ai.in_w = iw, g_ai.in_h = ih, g_ai.out_w = ow, g_ai.out_h = oh, g_ai.out_fmt = ofmt, g_ai.sharpness = sharpness;
    LOG("[xeg-ai] active %ux%u -> %ux%u format=%d sharpness=%.2f\n", iw, ih, ow, oh, (int)ofmt, (double)sharpness);
    return true;
}

bool xeg_ai_sr_run(NvnTexture *in, NvnTexture *out, float sharpness) {
    if (g_ai.failed || !xeg_ai_available()) return false;
    if (!in || !out || !in->backend || !out->backend) return false;
    TexBackend *ib = in->backend, *ob = out->backend;
    if (!(ib->aspect & VK_IMAGE_ASPECT_COLOR_BIT) || !(ob->aspect & VK_IMAGE_ASPECT_COLOR_BIT)) return false;
    if (ib->samples != 1 || ob->samples != 1) return false;
    if (ib->width != in->width || ib->height != in->height || ob->width != out->width || ob->height != out->height)
        return false;
    if (!ensure_instance(in->width, in->height, out->width, out->height, ob->format, sharpness)) return false;
    static const VkComponentMapping id = {0};
    VkImageView in_view = vk_image_view(ib, VK_IMAGE_VIEW_TYPE_2D, ib->format, 0, 1, 0, 1, id, VK_IMAGE_ASPECT_COLOR_BIT);
    VkImageView out_view = vk_image_view(ob, VK_IMAGE_VIEW_TYPE_2D, ob->format, 0, 1, 0, 1, id, VK_IMAGE_ASPECT_COLOR_BIT);
    if (!in_view || !out_view) return false;
    VkCommandBuffer cb = vk_cmd();
    vk_full_barrier(cb);
    XEG_NeuralUpscaleDescription d = {
        .sType = XEG_STRUCTURE_TYPE_NEURAL_UPSCALE_DESCRIPTION,
        .inputImage = in_view,
        .outputImage = out_view,
        .sharpness = sharpness,
    };
    VkResult r = g_ai.cmd_render(cb, g_ai.inst, &d);
    vk_full_barrier(cb);
    if (r != VK_SUCCESS) {
        LOG("[xeg-ai] CmdRenderNeuralUpscale failed (%d), falling back to XEG spatial upscale\n", (int)r);
        g_ai.failed = true;
        return false;
    }
    return true;
}

#endif  // MHGU_OHOS
