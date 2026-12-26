// Graphics Accelerate Kit frame generation (超帧, Vulkan interpolation mode) for HarmonyOS.
//
//   MHGU_FRAMEGEN=1   turn it on (default off: with the variable unset this file resolves nothing and logs
//                     nothing, so every other platform and every existing OHOS build is bit-for-bit unchanged)
//
// Status: PHASE 1 ONLY. The library is resolved with dlopen/dlsym and a real FG_Context_VK is created from
// the live VkInstance/VkPhysicalDevice/VkDevice, configured, activated and destroyed again. Nothing is
// hooked: backend_present still shows exactly the frame it showed before, and the generated frame is
// never shown. This exists so the handle chain can be proven on the real phone (SGT-AL10, Maleoon 935)
// without any of the risk of taking over presentation.
//
// Phase 2 (taking over backend_present) is blocked by two facts about this codebase, not by the kit:
//   1. No depth image is reachable. HMS_FG_Dispatch_VK requires the real frame's depth-stencil image
//      (FG_ImageInfo_VK.inputDepthStencilInfo, plus its VkFormat in FG_ImageFormat_VK), but the frame's
//      depth target is only tracked by fsr.c's file-static depths[]/scene_depth(), which this change is
//      not allowed to touch ("严禁碰 fsr.c"). backend_present receives a colour NvnTexture and nothing
//      else. Guessing a depth image would hand the kit the wrong surface - a black or torn frame on the
//      phone, which is worse than not being wired at all.
//   2. The camera matrices are gated on FSR. camera_jitter.h does expose CamRecord (view/proj), but
//      camjit_init() returns immediately unless [Upscaler] FSR is On (camera_jitter.c:214), and exec.c
//      only fills FsrDraw (which drives the depth capture) when g_fsr_on || hdr tracking. So with FSR
//      off there is no capture at all, and with FSR on this feature would be an FSR passenger.
// Both need edits outside this change's write scope (fsr.c / exec.c / camera_jitter.c), so phase 2 stops
// here rather than shipping a plausible-looking dispatch that cannot produce a correct frame.
//
// The header is not in the OHOS native sysroot and libframegeneration.so is not in the SDK, so every type
// below is declared here from the published reference (docs/ohos-accel/ga-ref.md + fg-vk.md). Keeping the
// mirror local to this file is deliberate: nothing else compiles against these layouts, so a wrong guess
// can never corrupt another translation unit's idea of the ABI.
//
// The kit is opened with dlopen, never linked: libframegeneration.so is absent from many images (TVs, the
// 2in1 emulator, anything outside mainland China) and a DT_NEEDED entry would stop libmhgucore.so from
// loading at all on those. Verified with: readelf -d build-ohos/lib/libmhgucore.so | grep framegeneration

#ifdef MHGU_OHOS

#include <dlfcn.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "vk.h"
#include "vk_driver.h"
#include "../../log.h"
#include "framegen.h"

// ============================================================ frame_generation_base.h / _vk.h, restated
// Opaque to the caller.
typedef struct FG_Context_VK FG_Context_VK;
typedef struct FG_Image_VK FG_Image_VK;

// FG_ErrorCode, from ga-ref.md's enum table (lines 110-121, which carry the values the per-struct pages
// omit). Named here so every failure log says which condition it hit instead of a bare number.
typedef enum {
    FG_SUCCESS = 0,
    FG_INVALID_PARAMETER = 401,
    FG_CONTEXT_NOT_CONFIG = 1009500001,
    FG_CONTEXT_NOT_ACTIVE = 1009500002,
    // Dispatch's "still gathering history" answer, not a failure: the kit needs several real frames before
    // it can predict one. Never returned by Activate (it is a Dispatch-time code), so it cannot change this
    // probe's verdict; named here so phase 2's logs read correctly and it is not mistaken for an error.
    FG_COLLECTING_PREVIOUS_FRAMES = 1009500003,
} FG_ErrorCode;

// FG_PredictionMode (ga-ref.md:114): the kit generates N-0.5 from the real frames N-1 and N.
enum { FG_PREDICTION_MODE_INTERPOLATION = 0, FG_PREDICTION_MODE_EXTRAPOLATION = 1 };

// FG_MeMode (ga-ref.md:115): motion from colour + depth + camera matrices, with no per-draw vertex marking
// needed (ENHANCED would require the renderer to mark its Draw Calls).
enum { FG_ME_MODE_BASIC = 0, FG_ME_MODE_ENHANCED = 1 };

// FG_CvvZSemantic (ga-ref.md:117). Which one applies is decided by the game's own depth convention, and
// this renderer keeps that in nvn_depth_mode(): the guest's projection leaves clip z in [-1, 1] and the
// vertex shader converts it (translate.c:2014, "(z + w) * 0.5"), and CamRecord stores the guest's matrix
// unchanged (camera_jitter.c:161), so the matrices the kit would receive are in [-1, 1]. Only when the game
// asks for near-is-zero (depth mode 1) are they already in [0, 1] and the conversion is skipped.
enum {
    FG_CVV_Z_SEMANTIC_MINUS_ONE_TO_ONE_FORWARD_Z = 0,
    FG_CVV_Z_SEMANTIC_ZERO_TO_ONE_REVERSE_Z = 1,
    FG_CVV_Z_SEMANTIC_MINUS_ONE_TO_ONE_REVERSE_Z = 2,
    FG_CVV_Z_SEMANTIC_ZERO_TO_ONE_FORWARD_Z = 3,
};

// nvnDepthModeGet / the guest's setter live in runtime/nvn/objects.c; exec.c already reaches it the same way.
uint32_t nvn_depth_mode(void);

typedef struct {
    uint32_t width, height;
} FG_Dimension2D;

// Column-major, as a1..a44 laid out a11,a21,a31,a41,a12,... (ga-ref.md).
typedef struct {
    float data[16];
} FG_Mat4x4;

typedef struct {
    VkInstance vkInstance;
    VkPhysicalDevice vkPhysicalDevice;
    VkDevice vkDevice;
    uint8_t framesInFlight;  // [1, 2]. 0 is FG_INVALID_PARAMETER.
    PFN_vkGetInstanceProcAddr fnVulkanLoaderFunction;
} FG_ContextDescription_VK;

typedef struct {
    int predictionMode;  // FG_PredictionMode
    int meMode;          // FG_MeMode
} FG_AlgorithmModeInfo;

typedef struct {
    FG_Dimension2D inputColorResolution;
    FG_Dimension2D inputDepthStencilResolution;  // 0,0: the kit uses inputColorResolution
    FG_Dimension2D outputColorResolution;        // 0,0: the kit uses inputColorResolution
} FG_ResolutionInfo;

typedef struct {
    VkFormat inputColorFormat;
    VkFormat inputDepthStencilFormat;
    VkFormat outputColorFormat;
} FG_ImageFormat_VK;

// The image's sync state before / after HMS_FG_Dispatch_VK: the kit inserts its own barrier to it.
typedef struct {
    VkAccessFlagBits accessMask;
    VkImageLayout layout;
    VkPipelineStageFlagBits stages;
} FG_ImageSync_VK;

typedef struct {
    FG_Image_VK *image;
    FG_ImageSync_VK initialSync, finalSync;
} FG_ImageInfo_VK;

// Extracted verbatim from fg-vk.md's dispatch example (lines 199-256). Declared in full even though phase
// 1 never calls Dispatch: it is the contract phase 2 has to satisfy, written down here so phase 2 does not
// have to re-derive it (and so a reviewer can check the mirror against the doc without the doc open).
typedef struct {
    FG_ImageInfo_VK inputColorInfo;         // the real frame's colour buffer
    FG_ImageInfo_VK inputDepthStencilInfo;  // the real frame's depth-stencil buffer
    FG_ImageInfo_VK outputColorInfo;        // the predicted frame's colour buffer
    FG_Mat4x4 viewProj;                     // the real frame's world -> clip
    FG_Mat4x4 invViewProj;                  // its inverse
    VkCommandBuffer vkCommandBuffer;        // where the kit records its draws
    uint32_t frameIdx;                      // < framesInFlight
} FG_DispatchDescription_VK;

// ============================================================ the library's entry points
typedef struct {
    void *lib;
    FG_Context_VK *(*create_context)(const FG_ContextDescription_VK *);
    FG_ErrorCode (*set_algorithm_mode)(FG_Context_VK *, const FG_AlgorithmModeInfo *);
    FG_ErrorCode (*set_resolution)(FG_Context_VK *, const FG_ResolutionInfo *);
    FG_ErrorCode (*set_image_format)(FG_Context_VK *, const FG_ImageFormat_VK *);
    FG_ErrorCode (*set_cvv_z_semantic)(FG_Context_VK *, int);
    FG_ErrorCode (*set_depth_stencil_y_inverted)(FG_Context_VK *, bool);
    FG_ErrorCode (*activate)(FG_Context_VK *);
    FG_Image_VK *(*create_image)(FG_Context_VK *, VkImage, VkImageView);
    FG_ErrorCode (*dispatch)(FG_Context_VK *, const FG_DispatchDescription_VK *);
    // (ga-ref.md: DestroyImage takes the context too - the one signature to get wrong by copying a
    //  summary. Phase 1 creates no image, but the pointer is resolved so phase 2 cannot silently mis-call
    //  a missing symbol.)
    FG_ErrorCode (*destroy_image)(FG_Context_VK *, FG_Image_VK *);
    FG_ErrorCode (*destroy_context)(FG_Context_VK **);
} FgApi;

// dlsym into a function pointer without the ISO C object/function pointer cast warning.
#define FG_RESOLVE(field, name)                                     \
    do {                                                            \
        *(void **)(&g_fg.field) = dlsym(g_fg.lib, name);            \
        if (!g_fg.field) {                                          \
            LOG("[framegen] off: %s missing from libframegeneration.so\n", name); \
            return false;                                           \
        }                                                           \
    } while (0)

static FgApi g_fg;
static bool g_fg_init_done;  // resolve attempted (success or not): never retried, never logged twice

// Resolves the library and every symbol phase 1 or phase 2 needs. False: the feature is off and the
// reason has been logged once.
static bool fg_load(void) {
    if (g_fg_init_done) return g_fg.lib != NULL;
    g_fg_init_done = true;
    // RTLD_NOW: a partially bound kit would fail on some later frame on the phone, inside the render
    // loop, where there is no way back. Fail here instead, where it is free.
    g_fg.lib = dlopen("libframegeneration.so", RTLD_NOW | RTLD_LOCAL);
    if (!g_fg.lib) {
        LOG("[framegen] off: libframegeneration.so not on this image\n");
        return false;
    }
    FG_RESOLVE(create_context, "HMS_FG_CreateContext_VK");
    FG_RESOLVE(set_algorithm_mode, "HMS_FG_SetAlgorithmMode_VK");
    FG_RESOLVE(set_resolution, "HMS_FG_SetResolution_VK");
    FG_RESOLVE(set_image_format, "HMS_FG_SetImageFormat_VK");
    FG_RESOLVE(set_cvv_z_semantic, "HMS_FG_SetCvvZSemantic_VK");
    FG_RESOLVE(set_depth_stencil_y_inverted, "HMS_FG_SetDepthStencilYDirectionInverted_VK");
    FG_RESOLVE(activate, "HMS_FG_Activate_VK");
    FG_RESOLVE(create_image, "HMS_FG_CreateImage_VK");
    FG_RESOLVE(dispatch, "HMS_FG_Dispatch_VK");
    FG_RESOLVE(destroy_image, "HMS_FG_DestroyImage_VK");
    FG_RESOLVE(destroy_context, "HMS_FG_DestroyContext_VK");
    return true;
}

// ============================================================ phase 1: the handle chain
// The colour format the kit is told about. The presented texture's own format is the honest answer, but
// phase 1 runs before any frame exists, so the swapchain's is used: it is what a predicted frame would
// eventually be written to.
static VkFormat fg_color_format(void) {
    if (g_vk.sc_format != VK_FORMAT_UNDEFINED) return g_vk.sc_format;
    return VK_FORMAT_B8G8R8A8_UNORM;  // (the swapchain is not up yet: the kit only validates, never renders)
}

// Creates, configures and activates a context from the live handles, then destroys it. False: not
// possible on this device, with one line saying which step refused. Nothing is left behind either way.
static struct {
    bool tried, on;                 // setup attempted / dispatches running
    FG_Context_VK *ctx;
    FG_Image_VK *cin, *din, *cout;  // the kit's handles over our images
    VkImage out_image; VkImageView out_view; VmaAllocation out_mem;
    uint32_t w, h;                  // the sizes the handles were made for
    VkImage cin_image, din_image; VkImageView cin_view, din_view; VkDeviceMemory cin_mem, din_mem;
    VkFormat cin_fmt, din_fmt;
    uint64_t seq;                   // timeline value this frame's main submit signals
    bool dispatch_ok;               // a dispatch was recorded (and accepted) this frame
    int ok_streak;                  // frames of pacing grace since the last accepted dispatch
    bool tried_but_never_ok;        // the kit refused every dispatch this session (stop submitting)
    TexBackend *last;               // this frame's colour target (the kit's input)
    VkCommandPool pool; VkCommandBuffer cb;
    VkSemaphore acq[4], done[4];    // the second present's own semaphore pairs
    uint32_t slot; int fails; bool ok_logged;
} g_fgp;

static bool fg_run_once(void) {
    if (g_fgp.ctx) return true;  // (kept from the probe: the kit allows one context, a second is refused)
    // framesInFlight 1: this renderer waits for the presented frame before drawing the next one, which is
    // exactly the kit's documented meaning of 1 (its own example passes FRAMES_IN_FLIGHT for the same
    // reason). 2 would let the kit run a frame ahead of a renderer that never does.
    FG_ContextDescription_VK cd;
    memset(&cd, 0, sizeof cd);
    cd.vkInstance = g_vk.inst;
    cd.vkPhysicalDevice = g_vk.phys;
    cd.vkDevice = g_vk.dev;
    cd.framesInFlight = 1;
    // The loader the kit must go through to reach this device's own entry points: the custom driver's on
    // Android, the system's everywhere else (vk_driver.c). Using the global vkGetInstanceProcAddr would
    // work on OHOS today and would quietly break the moment this port gains a custom driver path.
    cd.fnVulkanLoaderFunction = vk_driver_gipa();
    if (!cd.fnVulkanLoaderFunction) cd.fnVulkanLoaderFunction = vkGetInstanceProcAddr;

    // nullptr back is the kit's documented "this hardware cannot" answer, not an error to retry.
    FG_Context_VK *ctx = g_fg.create_context(&cd);
    if (!ctx) {
        LOG("[framegen] off: HMS_FG_CreateContext_VK refused this device\n");
        return false;
    }

    // Interpolation (N-0.5 from N-1 and N) with basic motion estimation: the mode SGT-AL10 was measured to
    // accept, and the one that needs no per-draw vertex marking from the renderer.
    FG_AlgorithmModeInfo am;
    memset(&am, 0, sizeof am);
    am.predictionMode = FG_PREDICTION_MODE_INTERPOLATION;
    am.meMode = FG_ME_MODE_BASIC;
    FG_ErrorCode ec = g_fg.set_algorithm_mode(ctx, &am);
    if (ec != FG_SUCCESS) {
        LOG("[framegen] off: HMS_FG_SetAlgorithmMode_VK failed (%d)\n", (int)ec);
        g_fg.destroy_context(&ctx);
        return false;
    }

    // The swapchain's size for all three: phase 1 has no render-size depth image to describe, and the kit
    // defaults the depth and output sizes to the colour size when they are 0.
    FG_ResolutionInfo ri;
    memset(&ri, 0, sizeof ri);
    ri.inputColorResolution.width = g_vk.sc_extent.width;
    ri.inputColorResolution.height = g_vk.sc_extent.height;
    ec = g_fg.set_resolution(ctx, &ri);
    if (ec != FG_SUCCESS) {
        LOG("[framegen] off: HMS_FG_SetResolution_VK failed (%d)\n", (int)ec);
        g_fg.destroy_context(&ctx);
        return false;
    }

    // Depth format: DEPTH24_STENCIL8 as this renderer actually makes it, which is the format the game's
    // depth target will have - D24S8 except where the driver promotes it (vk_depth24_stencil8, D32 on AMD).
    FG_ImageFormat_VK fmt;
    memset(&fmt, 0, sizeof fmt);
    fmt.inputColorFormat = fg_color_format();
    fmt.inputDepthStencilFormat = vk_depth24_stencil8();
    fmt.outputColorFormat = fg_color_format();
    ec = g_fg.set_image_format(ctx, &fmt);
    if (ec != FG_SUCCESS) {
        LOG("[framegen] off: HMS_FG_SetImageFormat_VK failed (%d)\n", (int)ec);
        g_fg.destroy_context(&ctx);
        return false;
    }

    // The depth convention the camera matrices carry, taken from the running game rather than assumed: the
    // guest's projection leaves clip z in [-1, 1] unless the game asked for near-is-zero (nvn_depth_mode 1),
    // so this is the one setting phase 2 cannot get wrong without producing a subtly wrong prediction.
    // Logged because it is the value a real-device run has to be checked against.
    int cvvz = nvn_depth_mode() == 0 ? FG_CVV_Z_SEMANTIC_MINUS_ONE_TO_ONE_FORWARD_Z
                                     : FG_CVV_Z_SEMANTIC_ZERO_TO_ONE_FORWARD_Z;
    ec = g_fg.set_cvv_z_semantic(ctx, cvvz);
    if (ec != FG_SUCCESS) {
        LOG("[framegen] off: HMS_FG_SetCvvZSemantic_VK failed (%d)\n", (int)ec);
        g_fg.destroy_context(&ctx);
        return false;
    }
    LOG("[framegen] CvvZ semantic %d (game depth mode %u)\n", cvvz, (unsigned)nvn_depth_mode());

    // The colour and depth images have the same orientation here: the renderer draws both into the same
    // framebuffer with one viewport, so nothing is flipped between them.
    ec = g_fg.set_depth_stencil_y_inverted(ctx, false);
    if (ec != FG_SUCCESS) {
        LOG("[framegen] off: HMS_FG_SetDepthStencilYDirectionInverted_VK failed (%d)\n", (int)ec);
        g_fg.destroy_context(&ctx);
        return false;
    }

    // Activate is where the kit allocates and validates for real: a failure here is the honest "cannot
    // run on this device" verdict, and it is still free because nothing has been hooked.
    ec = g_fg.activate(ctx);
    if (ec != FG_SUCCESS) {
        LOG("[framegen] off: HMS_FG_Activate_VK failed (%d)\n", (int)ec);
        g_fg.destroy_context(&ctx);
        return false;
    }

    // Phase 2 keeps the activated context: dispatches run per frame from vk_framegen_present.
    g_fgp.ctx = ctx;
    LOG("[framegen] context created and activated\n");
    return true;
}

// ---- phase 2: per-frame dispatch + the extra (generated-frame) present -----------------------------
//
// The wiring, in present order:
//   1. backend_present calls vk_framegen_present(t) BEFORE the window draw: it records the kit's
//      Dispatch_VK into the frame's main command buffer (real colour + scene depth + camera matrices ->
//      the generated frame image). Ordered by the main submit, no extra sync.
//   2. frame_end shows the real frame as always.
//   3. backend_present then calls vk_framegen_second_present(): a second swapchain image is acquired, and
//      a small command buffer (blit generated -> window image, present) is submitted - waiting on the
//      acquire AND the timeline value the main submit signals, so the blit reads what the dispatch wrote.
//   Two presents per game frame: on a 60 Hz panel the game loop's own acquire then blocks every other
//   frame, which is the frame-rate doubling working (30 Hz rendered + 30 Hz generated = 60 shown).
//
// Layouts stay GENERAL end to end: the kit receives and leaves every image in GENERAL (the sync contract's
// initialSync/finalSync carry the state), so the renderer's GENERAL-everywhere invariant never breaks.
// Every failure path ends in fgp_disable(): MHGU_FRAMEGEN=0 or a broken kit costs nothing.

static void fgp_disable(const char *why) {
    if (!g_fgp.on && g_fgp.tried) return;
    LOG("[framegen] disabled (%s)\n", why);
    g_fgp.on = false;
    g_fgp.tried = true;
    // reclaim what was built before the failure (the device is alive; a later resize may re-run setup)
    if (g_fgp.cin) g_fg.destroy_image(g_fgp.ctx, g_fgp.cin), g_fgp.cin = NULL;
    if (g_fgp.din) g_fg.destroy_image(g_fgp.ctx, g_fgp.din), g_fgp.din = NULL;
    if (g_fgp.cout) g_fg.destroy_image(g_fgp.ctx, g_fgp.cout), g_fgp.cout = NULL;
    if (g_fgp.cin_view) vkDestroyImageView(g_vk.dev, g_fgp.cin_view, NULL), g_fgp.cin_view = VK_NULL_HANDLE;
    if (g_fgp.din_view) vkDestroyImageView(g_vk.dev, g_fgp.din_view, NULL), g_fgp.din_view = VK_NULL_HANDLE;
    if (g_fgp.out_view) vkDestroyImageView(g_vk.dev, g_fgp.out_view, NULL), g_fgp.out_view = VK_NULL_HANDLE;
    if (g_fgp.out_image) vmaDestroyImage(g_vk.vma, g_fgp.out_image, g_fgp.out_mem), g_fgp.out_image = VK_NULL_HANDLE;
    g_fgp.cin_image = g_fgp.din_image = VK_NULL_HANDLE;
    if (g_fgp.cb) vkResetCommandBuffer(g_fgp.cb, 0);
}

static void fgp_sem_make(VkSemaphore *s) {
    VkSemaphoreCreateInfo ci = {.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
    if (vkCreateSemaphore(g_vk.dev, &ci, NULL, s) != VK_SUCCESS) *s = VK_NULL_HANDLE;
}

// First present after the device exists: build the context (the old probe), the generated-frame image,
// the kit's FG_Image handles over all three pictures, and the second-present plumbing.
static void fgp_setup(TexBackend *b) {
    g_fgp.tried = true;
    if (!fg_run_once() || !g_fgp.ctx) { fgp_disable("context refused"); return; }
    g_fgp.w = b->width, g_fgp.h = b->height;
    // the generated frame: same size and format as the real one, written by the kit, blitted by us
    VkImageCreateInfo ci = {.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, .imageType = VK_IMAGE_TYPE_2D,
                            .format = b->format, .extent = {b->width, b->height, 1}, .mipLevels = 1, .arrayLayers = 1,
                            .samples = VK_SAMPLE_COUNT_1_BIT, .tiling = VK_IMAGE_TILING_OPTIMAL,
                            .usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT,
                            .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED};
    VmaAllocationCreateInfo ai = {.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE};
    if (vmaCreateImage(g_vk.vma, &ci, &ai, &g_fgp.out_image, &g_fgp.out_mem, NULL) != VK_SUCCESS) {
        fgp_disable("generated-frame allocation failed"); return;
    }
    static const VkComponentMapping id = {0};
    VkImageViewCreateInfo vi = {.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO, .image = g_fgp.out_image,
                                .viewType = VK_IMAGE_VIEW_TYPE_2D, .format = b->format,
                                .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1}};
    if (vkCreateImageView(g_vk.dev, &vi, NULL, &g_fgp.out_view) != VK_SUCCESS) {
        fgp_disable("generated-frame view failed"); return;
    }
    vk_image_init_layout(vk_cmd(), g_fgp.out_image, VK_IMAGE_ASPECT_COLOR_BIT);  // UNDEFINED -> GENERAL
    // the kit binds concrete images at FG_CreateImage time: this frame's colour and depth targets (and
    // rebuilt when the game moves to different ones - see fgp_rebind). The generated frame is our own image.
    g_fgp.cout = g_fg.create_image(g_fgp.ctx, g_fgp.out_image, g_fgp.out_view);
    if (!g_fgp.cout) { fgp_disable("FG_CreateImage failed"); return; }
    for (int i = 0; i < 4; i++) fgp_sem_make(&g_fgp.acq[i]), fgp_sem_make(&g_fgp.done[i]);
    VkCommandPoolCreateInfo pi = {.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO, .queueFamilyIndex = g_vk.qfam,
                                  .flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT};
    if (vkCreateCommandPool(g_vk.dev, &pi, NULL, &g_fgp.pool) != VK_SUCCESS) { fgp_disable("command pool failed"); return; }
    VkCommandBufferAllocateInfo ai2 = {.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, .commandPool = g_fgp.pool,
                                       .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY, .commandBufferCount = 1};
    if (vkAllocateCommandBuffers(g_vk.dev, &ai2, &g_fgp.cb) != VK_SUCCESS) { fgp_disable("command buffer failed"); return; }
    g_fgp.on = true;
    LOG("[framegen] wired: dispatch every frame, the generated frame as a second present\n");
}

// The kit's dispatch, recorded into the SECOND present's own command buffer (never into the frame's main
// buffer: that one still has the game's render pass open at present time, and the kit's commands must run
// outside any pass). Its write of the generated image is what the blit in the same buffer then reads.
static void fgp_generate(VkCommandBuffer cb, TexBackend *b) {
    g_fgp.dispatch_ok = false;
    float vp[16], ivp[16];
    if (!vk_fsr_framegen_camera(vp, ivp)) return;  // (no camera this frame - event camera, menu: just skip; the
    // kit's own history does not lose anything from a gap, and a title screen has nothing to interpolate)
    uint32_t dw, dh;
    // (rebind the colour handle whenever the game draws into a different image). The views handed to the
    // kit are this file's OWN creations - not the shared view cache's (textures.c): a cached entry can be
    // evicted while the kit still holds its FG_Image, and the manual destroy here would pull the cache's
    // handle out from under the renderer.
    if (g_fgp.cin_image != b->image || g_fgp.cin_fmt != b->format) {
        if (g_fgp.cin) g_fg.destroy_image(g_fgp.ctx, g_fgp.cin), g_fgp.cin = NULL;
        if (g_fgp.cin_view) vkDestroyImageView(g_vk.dev, g_fgp.cin_view, NULL), g_fgp.cin_view = VK_NULL_HANDLE;
        VkImageViewCreateInfo vi = {.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO, .image = b->image,
                                    .viewType = VK_IMAGE_VIEW_TYPE_2D, .format = b->format,
                                    .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1}};
        if (vkCreateImageView(g_vk.dev, &vi, NULL, &g_fgp.cin_view) != VK_SUCCESS) {
            fgp_disable("colour view rebind failed"); return;
        }
        g_fgp.cin_image = b->image, g_fgp.cin_fmt = b->format;
        g_fgp.cin = g_fg.create_image(g_fgp.ctx, g_fgp.cin_image, g_fgp.cin_view);
        if (!g_fgp.cin) { fgp_disable("colour FG_CreateImage rebind failed"); return; }
        LOG("[framegen] colour input rebound (%p %ux%u fmt %d)\n", (void *)b->image, b->width, b->height, (int)b->format);
    }
    // depth handle: bound once; the render-size depth target is stable in this renderer
    if (!g_fgp.din) {
        void *dimg;
        int dfmt;
        if (!vk_fsr_framegen_depth(&dimg, &dw, &dh, &dfmt)) return;  // (image + format only; the view is ours)
        VkImageViewCreateInfo vi = {.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO, .image = (VkImage)dimg,
                                    .viewType = VK_IMAGE_VIEW_TYPE_2D, .format = (VkFormat)dfmt,
                                    .subresourceRange = {VK_IMAGE_ASPECT_DEPTH_BIT, 0, 1, 0, 1}};
        if (vkCreateImageView(g_vk.dev, &vi, NULL, &g_fgp.din_view) != VK_SUCCESS) return;
        g_fgp.din_image = (VkImage)dimg;
        g_fgp.din = g_fg.create_image(g_fgp.ctx, g_fgp.din_image, g_fgp.din_view);
        if (!g_fgp.din) { fgp_disable("depth FG_CreateImage failed"); return; }
        LOG("[framegen] depth input bound (%p %ux%u fmt %d)\n", dimg, dw, dh, dfmt);
    }
    FG_DispatchDescription_VK dd;
    memset(&dd, 0, sizeof dd);
    FG_ImageSync_VK sync_g = {VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT, VK_IMAGE_LAYOUT_GENERAL, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT};
    dd.inputColorInfo.image = g_fgp.cin, dd.inputColorInfo.initialSync = sync_g, dd.inputColorInfo.finalSync = sync_g;
    dd.inputDepthStencilInfo.image = g_fgp.din, dd.inputDepthStencilInfo.initialSync = sync_g, dd.inputDepthStencilInfo.finalSync = sync_g;
    dd.outputColorInfo.image = g_fgp.cout, dd.outputColorInfo.initialSync = sync_g, dd.outputColorInfo.finalSync = sync_g;
    memcpy(dd.viewProj.data, vp, sizeof vp);
    memcpy(dd.invViewProj.data, ivp, sizeof ivp);
    dd.vkCommandBuffer = cb;
    dd.frameIdx = 0;  // framesInFlight 1
    FG_ErrorCode ec = g_fg.dispatch(g_fgp.ctx, &dd);
    if (ec != FG_SUCCESS) {
        if (ec != FG_COLLECTING_PREVIOUS_FRAMES) {
            if (++g_fgp.fails >= 5) { g_fgp.tried_but_never_ok = true; fgp_disable("HMS_FG_Dispatch_VK keeps failing"); }
            else if (g_fgp.fails < 3) LOG("[framegen] dispatch error %d (retrying)\n", (int)ec);
        }
        return;
    }
    g_fgp.fails = 0;
    g_fgp.dispatch_ok = true;
    if (!g_fgp.ok_logged) {
        g_fgp.ok_logged = true;
        LOG("[framegen] first dispatch accepted: colour %ux%u, depth %ux%u\n", b->width, b->height, dw, dh);
    }
    vk_full_barrier(cb);  // the generated image is complete before this buffer's blit reads it
}

// The generated frame as a second present (see the block comment at the struct for the whole flow).
// backend_present (device.c) hands every frame here, before the window draw. The real frame is always
// returned - it is this present - and the generated frame is shown by vk_framegen_second_present, which
// backend_present calls right after frame_end.
NvnTexture *vk_framegen_present(NvnTexture *t) {
    TexBackend *tb = t ? (TexBackend *)t->backend : NULL;
    if (!tb || !tb->image) return t;
    static int wanted = -1;
    if (wanted < 0) {
        const char *e = getenv("MHGU_FRAMEGEN");
        wanted = e && e[0] && e[0] != '0';  // opt-in (see the probe's comment)
    }
    if (!wanted) return t;
    if (!g_fgp.tried) fgp_setup(tb);
    if (!g_fgp.on) return t;
    // the second present's submit waits on the timeline value THIS frame's main submit will signal
    g_fgp.seq = vk_pending_seq();
    g_fgp.last = tb;
    return t;
}

// One frame's dispatch, recorded into the main command buffer (before the window draw of this frame).
// Returns after having either recorded a dispatch (g_fgp.dispatch_ok set) or decided there is nothing to
// draw this frame. Never returns the generated frame here: the extra present shows it.
int vk_framegen_pacing(void) {
    // The pacing answer vi.c needs (see the struct's block comment): while the second present is enabled
    // AND the kit actually generated the last frame, the game must render at half its configured rate so
    // the two presents land one per vsync. Any other frame (menus, event cameras, disabled) runs full
    // rate and presents once - vi.c flaps between the two at scene boundaries, which is a mild cadence
    // change there, not a queue scramble.
    static int shown = -1;
    if (shown < 0) {
        const char *e = getenv("MHGU_FRAMEGEN_PRESENT");
        shown = e && e[0] == '1';  // explicit opt-in only
    }
    return shown && g_fgp.on && (g_fgp.dispatch_ok || g_fgp.ok_streak > 0);  // (ok_streak is ticked in second_present)
}

void vk_framegen_second_present(void) {
    // The generate-then-show order: dispatch runs here FIRST (its input state - this frame's colour, depth
    // and camera - is complete and idle now, and its recording must be outside the game's render pass),
    // and only an accepted dispatch acquires a window image and shows the result. The old gate (pacing
    // checked before generating) was a deadlock: pacing reads dispatch_ok, which only a generate sets.
    static int shown = -1;
    if (shown < 0) {
        const char *e = getenv("MHGU_FRAMEGEN_PRESENT");
        shown = e && e[0] == '1';  // explicit opt-in only
        if (shown) LOG("[framegen] second present on (MHGU_FRAMEGEN_PRESENT=1)\n");
    }
    if (!shown || !g_fgp.on || !g_fgp.last || g_fgp.tried_but_never_ok) {
        if (g_fgp.ok_streak > 0) g_fgp.ok_streak--;
        return;
    }
    uint32_t slot = g_fgp.slot = (g_fgp.slot + 1) & 3;
    if (!g_fgp.acq[slot] || !g_fgp.done[slot]) { fgp_disable("semaphores missing"); return; }
    VkCommandBuffer cb = g_fgp.cb;
    VK_CHECK(vkResetCommandBuffer(cb, 0));
    VkCommandBufferBeginInfo bi = {.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
                                   .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT};
    VK_CHECK(vkBeginCommandBuffer(cb, &bi));
    // the dispatch first (its submit waits on the main submit's timeline value, so this frame's colour and
    // depth - read as the kit's inputs - are already complete), then the blit of what it wrote
    fgp_generate(cb, g_fgp.last);
    if (!g_fgp.dispatch_ok) {
        vkResetCommandBuffer(cb, 0);  // (no camera this frame, or the kit refused: nothing to show)
        if (g_fgp.ok_streak > 0) g_fgp.ok_streak--;
        return;
    }
    g_fgp.ok_streak = 30;  // pacing stays engaged across up to 30 camera-less frames (menus, cutscenes)
    // Acquire AFTER the dispatch is accepted: an acquired image that is never presented (camera-less frame,
    // refused dispatch) is never returned to the swapchain, and the next acquire blocks the present thread
    // (seen on device: 1 fps + a swapchain rebuild every few seconds).
    uint32_t img;
    VkResult r = vkAcquireNextImageKHR(g_vk.dev, g_vk.swapchain, UINT64_MAX, g_fgp.acq[slot], VK_NULL_HANDLE, &img);
    if (r != VK_SUCCESS && r != VK_SUBOPTIMAL_KHR) {
        vkResetCommandBuffer(cb, 0);
        fgp_disable("swapchain acquire failed");
        return;
    }
    // generated: GENERAL -> TRANSFER_SRC (contents matter); window: contents discarded -> TRANSFER_DST
    VkImageMemoryBarrier gb = {.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
                               .srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT, .dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT,
                               .oldLayout = VK_IMAGE_LAYOUT_GENERAL, .newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                               .image = g_fgp.out_image, .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1}};
    VkImageMemoryBarrier wb = {.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
                               .srcAccessMask = 0, .dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT,
                               .oldLayout = VK_IMAGE_LAYOUT_UNDEFINED, .newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                               .image = g_vk.sc_images[img], .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1}};
    vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, NULL, 0, NULL, 2,
                         (VkImageMemoryBarrier[]){gb, wb});
    VkImageBlit bl = {.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, .dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
                      .srcOffsets = {{0, 0, 0}, {(int)g_fgp.w, (int)g_fgp.h, 1}},
                      .dstOffsets = {{0, 0, 0}, {(int)g_vk.sc_extent.width, (int)g_vk.sc_extent.height, 1}}};
    vkCmdBlitImage(cb, g_fgp.out_image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, g_vk.sc_images[img],
                   VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &bl, VK_FILTER_LINEAR);
    VkImageMemoryBarrier wb2 = {.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
                                .srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT, .dstAccessMask = 0,
                                .oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, .newLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR,
                                .image = g_vk.sc_images[img], .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1}};
    VkImageMemoryBarrier gb2 = gb;
    gb2.srcAccessMask = VK_ACCESS_TRANSFER_READ_BIT, gb2.dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
    gb2.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, gb2.newLayout = VK_IMAGE_LAYOUT_GENERAL;
    vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, NULL, 0, NULL, 2,
                         (VkImageMemoryBarrier[]){gb2, wb2});
    VK_CHECK(vkEndCommandBuffer(cb));
    uint64_t wait_val = g_fgp.seq;  // the dispatch's main submit signals this
    VkPipelineStageFlags stages = VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;  // (the kit's ME pass is compute: the wait must cover it)
    VkSemaphore waits[2] = {g_fgp.acq[slot], g_vk.timeline};
    VkTimelineSemaphoreSubmitInfo ts = {.sType = VK_STRUCTURE_TYPE_TIMELINE_SEMAPHORE_SUBMIT_INFO,
                                        .waitSemaphoreValueCount = 2, .pWaitSemaphoreValues = (uint64_t[]){0, wait_val}};
    VkSubmitInfo si = {.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO, .pNext = &ts,
                       .waitSemaphoreCount = 2, .pWaitSemaphores = waits, .pWaitDstStageMask = &stages,
                       .commandBufferCount = 1, .pCommandBuffers = &cb,
                       .signalSemaphoreCount = 1, .pSignalSemaphores = &g_fgp.done[slot]};
    if (vkQueueSubmit(g_vk.queue, 1, &si, VK_NULL_HANDLE) != VK_SUCCESS) { fgp_disable("second submit failed"); return; }
    VkPresentInfoKHR pi = {.sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR, .waitSemaphoreCount = 1,
                           .pWaitSemaphores = &g_fgp.done[slot], .swapchainCount = 1, .pSwapchains = &g_vk.swapchain,
                           .pImageIndices = &img};
    r = vkQueuePresentKHR(g_vk.queue, &pi);
    if (r != VK_SUCCESS && r != VK_SUBOPTIMAL_KHR) fgp_disable("second present failed");
}

void vk_framegen_probe(void) {
    // Off unless asked for by name. Reading this before anything else is what keeps the default path
    // untouched: no dlopen, no log line, no state.
    static int wanted = -1;
    if (wanted < 0) {
        const char *e = getenv("MHGU_FRAMEGEN");
        // Default off again: with the dispatch actually running, the second present cannot be paced reliably
        // against the game's own frame limiter + mailbox swapchain (the display drops/interleaves the two
        // images -> flicker, seen on device). MHGU_FRAMEGEN=1 opts in for experiments.
        wanted = e && e[0] && e[0] != '0';
        if (wanted) LOG("[framegen] frame generation probe (MHGU_FRAMEGEN set)\n");
    }
    if (!wanted) return;
    // The kit needs live handles; without a device there is nothing to ask and nothing to say.
    if (!g_vk.inst || !g_vk.phys || !g_vk.dev) {
        LOG("[framegen] off: no Vulkan device yet\n");
        return;
    }
    if (!fg_load()) return;
    fg_run_once();
}

#endif  // MHGU_OHOS
