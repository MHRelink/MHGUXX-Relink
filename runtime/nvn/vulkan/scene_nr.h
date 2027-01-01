// Optional Win64 add-on for Light Reconstruction. The driver and the two
// user-supplied 033 7.0.8 runtime files are NOT part of Relink.
#pragma once
#include <windows.h>
#include <bcrypt.h>
#include <wchar.h>
#undef near
#undef far

bool vk_scene_reprojection(const CamRecord *, const CamRecord *, float[16]);

typedef struct {
    VkImageView view;
    VkImage image;
    VkImageSubresourceRange range;
    VkFormat format;
    unsigned width, height, type, writable;
} NrImage;
_Static_assert(sizeof(NrImage) == 56, "NGX Vulkan image descriptor, Windows x64");
typedef unsigned (*NrInit)(const wchar_t *, const wchar_t *, VkInstance, VkPhysicalDevice, VkDevice);
typedef void *(*NrCreate)(VkCommandBuffer, void *, unsigned, unsigned, unsigned, float, unsigned,
                          float, float, float, unsigned, unsigned, float, unsigned *);
typedef unsigned (*NrEval)(VkCommandBuffer, void *, void *, NrImage *, NrImage *, NrImage *, NrImage *,
                           unsigned, unsigned, unsigned, unsigned, unsigned, unsigned,
                           float, unsigned, float, float, float, unsigned, float, float, float);
typedef unsigned (*NrRelease)(void *);
typedef unsigned (*NrCoreInit)(uint64_t, const wchar_t *, VkInstance, VkPhysicalDevice, VkDevice,
                               PFN_vkGetInstanceProcAddr, PFN_vkGetDeviceProcAddr, unsigned, void *);
typedef unsigned (*NrAllocate)(void **);

static struct {
    bool ready, failed, active;
    HMODULE core, bridge;
    void *params, *feature;
    NrCreate create;
    NrEval eval;
    NrRelease release;
    NrRelease destroy;
    VkDescriptorSetLayout ds;
    VkPipelineLayout layout;
    VkPipeline prep, mix[4];
    SceneTarget input[4]; // display colour, linear depth-buffer sample, camera motion, result
    CamRecord previous;
    uint64_t last, submitted;
    uint32_t w, h;
} nr;

static bool nr_file(const wchar_t *path, const char *expected) {
    HANDLE file = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, NULL);
    if (file == INVALID_HANDLE_VALUE) return false;
    BCRYPT_ALG_HANDLE algorithm = NULL;
    BCRYPT_HASH_HANDLE hash = NULL;
    unsigned char digest[32], tmp[16384];
    DWORD count;
    bool ok = false;
    if (BCryptOpenAlgorithmProvider(&algorithm, BCRYPT_SHA256_ALGORITHM, NULL, 0) < 0 ||
        BCryptCreateHash(algorithm, &hash, NULL, 0, NULL, 0, 0) < 0) goto done;
    for (;;) {
        if (!ReadFile(file, tmp, sizeof tmp, &count, NULL)) goto done;
        if (!count) break;
        if (BCryptHashData(hash, tmp, count, 0) < 0) goto done;
    }
    if (BCryptFinishHash(hash, digest, sizeof digest, 0) < 0) goto done;
    const char *hex = "0123456789abcdef";
    for (int i = 0; i < 32; i++)
        if (hex[digest[i] >> 4] != expected[i*2] || hex[digest[i] & 15] != expected[i*2+1]) goto done;
    ok = true;
done:
    if (hash) BCryptDestroyHash(hash);
    if (algorithm) BCryptCloseAlgorithmProvider(algorithm, 0);
    CloseHandle(file);
    return ok;
}

static bool nr_open(void) {
    if (!g_vk.scene_nr || !strstr(g_vk.props.deviceName, "RTX 50")) {
        rm_scene_nr_report(-2);
        LOG("[scene-nr] unavailable: need an RTX 50 GPU and NVIDIA Vulkan extensions\n");
        return false;
    }
    wchar_t path[2048], model[2048], dir[2048];
    DWORD n = GetModuleFileNameW(NULL, dir, 2048);
    if (!n || n >= 1900 || !wcsrchr(dir, L'\\')) return false;
    *wcsrchr(dir, L'\\') = 0;
    wcscat(dir, L"\\LightReconstruction\\NR");
    swprintf(path, 2048, L"%ls\\nvngx.dll_033vk.dll", dir);
    swprintf(model, 2048, L"%ls\\nvngx_dlssnr.dll", dir);
    // Pin the tested private ABI. Never search PATH or execute an installer.
    if (!nr_file(path, "ff02fbe2536bf7a8bad8e19efd7533a4c1ae2f7782def3934fc300d1289684d2") ||
        !nr_file(model, "cdfa6c1ec784867182164c7836f324f087b5c9f374d0c9fe46f54999feabf3ed")) {
        rm_scene_nr_report(-1);
        LOG("[scene-nr] missing or incompatible 033 7.0.8 components under LightReconstruction/NR\n");
        return false;
    }
    DWORD bytes = sizeof(path)-64;
    if (RegGetValueW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\NVIDIA Corporation\\Global\\NGXCore", L"FullPath",
                     RRF_RT_REG_SZ, NULL, path, &bytes) != ERROR_SUCCESS || !path[0]) return false;
    wcscat(path, L"\\_nvngx.dll");
    DWORD flags = LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32;
    nr.core = LoadLibraryExW(path, NULL, flags);
    if (!nr.core) return false;
    NrCoreInit core_init = (NrCoreInit)GetProcAddress(nr.core,"NVSDK_NGX_VULKAN_Init_Ext2");
    NrAllocate allocate = (NrAllocate)GetProcAddress(nr.core,"NVSDK_NGX_VULKAN_AllocateParameters");
    nr.destroy = (NrRelease)GetProcAddress(nr.core,"NVSDK_NGX_VULKAN_DestroyParameters");
    if (!core_init || !allocate || !nr.destroy) return false;
    unsigned rc = core_init(0,dir,g_vk.inst,g_vk.phys,g_vk.dev,vkGetInstanceProcAddr,vkGetDeviceProcAddr,0x13,NULL);
    if (rc != 1 || allocate(&nr.params) != 1 || !nr.params) {
        LOG("[scene-nr] NGX parameters unavailable: %08x\n",rc);
        return false;
    }
    swprintf(path,2048,L"%ls\\nvngx.dll_033vk.dll",dir);
    nr.bridge = LoadLibraryExW(path, NULL, flags);
    if (!nr.bridge) return false;
    NrInit init = (NrInit)GetProcAddress(nr.bridge,"nr033vk_init");
    nr.create = (NrCreate)GetProcAddress(nr.bridge,"nr033vk_create");
    nr.release = (NrRelease)GetProcAddress(nr.bridge,"nr033vk_release");
    nr.eval = (NrEval)GetProcAddress(nr.bridge,"nr033vk_evaluate");
    if (!init || !nr.create || !nr.eval || !nr.release) return false;
    rc = init(model,dir,g_vk.inst,g_vk.phys,g_vk.dev);
    LOG("[scene-nr] 033 Vulkan init %08x\n",rc);
    return rc == 1;
}

void vk_scene_nr_idle(void) {
    // Called with the render thread parked and GPU idle. Relink exits via _exit.
    if (nr.feature) nr.release(nr.feature);
    if (nr.params) nr.destroy(nr.params);
    nr.feature = nr.params = NULL;
}

static bool nr_target(SceneTarget *t, VkFormat fmt, uint32_t w, uint32_t h) {
    if (t->view && t->w == w && t->h == h) return true;
    VkFormatProperties props;
    vkGetPhysicalDeviceFormatProperties(g_vk.phys, fmt, &props);
    VkFormatFeatureFlags need = VK_FORMAT_FEATURE_STORAGE_IMAGE_BIT | VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT;
    if ((props.optimalTilingFeatures & need) != need) return false;
    VkImageCreateInfo ci = {.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, .imageType = VK_IMAGE_TYPE_2D,
        .format = fmt, .extent = {w,h,1}, .mipLevels = 1, .arrayLayers = 1,
        .samples = VK_SAMPLE_COUNT_1_BIT, .tiling = VK_IMAGE_TILING_OPTIMAL,
        .usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT |
                 VK_IMAGE_USAGE_TRANSFER_DST_BIT};
    VmaAllocationCreateInfo ai = {.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE};
    VkImage img;
    VmaAllocation mem;
    if (vmaCreateImage(g_vk.vma,&ci,&ai,&img,&mem,NULL) != VK_SUCCESS) return false;
    VkImageViewCreateInfo vi = {.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO, .image = img,
        .viewType = VK_IMAGE_VIEW_TYPE_2D, .format = fmt, .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1}};
    VkImageView view;
    if (vkCreateImageView(g_vk.dev,&vi,NULL,&view) != VK_SUCCESS) {
        vmaDestroyImage(g_vk.vma,img,mem);
        return false;
    }
    if (t->view) vk_defer_view(t->view);
    if (t->image) vk_defer_image(t->image,t->mem);
    *t = (SceneTarget){img,mem,view,fmt,w,h};
    vk_image_init_layout(vk_cmd(),img,VK_IMAGE_ASPECT_COLOR_BIT);
    return true;
}

// GU stores pre-exposure colour. Use a soft shoulder for bright emitters
// and preserve the full original range when transferring the model delta.
#define NR_DISPLAY "vec3 display(vec3 c){vec3 x=2.1*max(c,vec3(0));return x/(1.0+max(x-0.78,vec3(0)));}\n"
static const char nr_compute_src[] =
    "#version 450\n"
    "layout(local_size_x=8,local_size_y=8) in;\n"
    "layout(binding=0)uniform sampler2D rgb;\n"
    "layout(binding=1)uniform sampler2D z;\n"
    "layout(binding=2,rgba16f)writeonly uniform image2D col;\n"
    "layout(binding=3,r32f)writeonly uniform image2D dep;\n"
    "layout(binding=4,rg32f)writeonly uniform image2D mv;\n"
    "layout(push_constant)uniform C{mat4 reproj;vec4 reset;} pc;\n"
    NR_DISPLAY
    "void main(){ivec2 p=ivec2(gl_GlobalInvocationID.xy),s=imageSize(dep);"
    "if(any(greaterThanEqual(p,s)))return;"
    "float d=texelFetch(z,p,0).r;vec2 uv=(vec2(p)+0.5)/vec2(s);"
    "vec4 q=pc.reproj*vec4(uv*vec2(2,-2)+vec2(-1,1),d,1);"
    "vec2 v=vec2(0);if(pc.reset.x==0.0 && q.w>1e-6){"
    "v=clamp((q.xy/q.w)*vec2(0.5,-0.5)+0.5-uv,vec2(-1),vec2(1));}"
    "imageStore(mv,p,vec4(v,0,0));imageStore(dep,p,vec4(d,0,0,0));"
    "imageStore(col,p,vec4(display(texelFetch(rgb,p,0).rgb),1));}\n";

static const char nr_mix_src[] =
    "#version 450\n"
    "layout(binding=0)uniform sampler2D result;\n"
    "layout(binding=1)uniform sampler2D base;\n"
    "layout(push_constant)uniform C{vec4 ctl;} pc;\n"
    "layout(location=0)out vec4 color;\n"
    NR_DISPLAY
    "void main(){ivec2 p=ivec2(gl_FragCoord.xy);"
    "if(pc.ctl.x>1.5 && p.x<textureSize(base,0).x/2){color=vec4(0);return;}"
    "vec3 c=texelFetch(base,p,0).rgb;vec3 n=texelFetch(result,p,0).rgb;"
    "if(any(isnan(n))||any(isinf(n))){color=vec4(0);return;}"
    "vec3 delta=(clamp(n,vec3(0),vec3(1))-display(c))/2.1;"
    "color=vec4(max(vec3(0),c+delta),1);}\n";
#undef NR_DISPLAY

static bool nr_pipelines(void) {
    VkDescriptorSetLayoutBinding bindings[5];
    for (unsigned i = 0; i < 5; i++)
        bindings[i] = (VkDescriptorSetLayoutBinding){i, i<2 ? VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER :
            VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT, NULL};
    VkDescriptorSetLayoutCreateInfo ds = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
        .bindingCount = 5, .pBindings = bindings};
    if (vkCreateDescriptorSetLayout(g_vk.dev,&ds,NULL,&nr.ds) != VK_SUCCESS) return false;
    VkPushConstantRange pc = {VK_SHADER_STAGE_COMPUTE_BIT,0,80};
    VkPipelineLayoutCreateInfo layout = {.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
        .setLayoutCount = 1, .pSetLayouts = &nr.ds, .pushConstantRangeCount = 1, .pPushConstantRanges = &pc};
    if (vkCreatePipelineLayout(g_vk.dev,&layout,NULL,&nr.layout) != VK_SUCCESS) return false;
    VkShaderModule cs = vk_compile_glsl(nr_compute_src,STAGE_COMPUTE,"nr.prep");
    if (!cs) return false;
    VkComputePipelineCreateInfo create = {.sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO,
        .stage = {.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
                  .stage = VK_SHADER_STAGE_COMPUTE_BIT, .module = cs, .pName = "main"}, .layout = nr.layout};
    VkResult rc = vkCreateComputePipelines(g_vk.dev,g_vk.pcache,1,&create,NULL,&nr.prep);
    vkDestroyShaderModule(g_vk.dev,cs,NULL);
    return rc == VK_SUCCESS;
}

static void nr_prepare(VkCommandBuffer cb, VkImageView depth, float *constants) {
    VkDescriptorSet set = vk_alloc_set(nr.ds);
    VkImageView views[] = {sf.snapshot.view,depth,nr.input[0].view,nr.input[1].view,nr.input[2].view};
    VkDescriptorImageInfo images[5];
    VkWriteDescriptorSet wr[5];
    for (unsigned i = 0; i < 5; i++) {
        images[i] = (VkDescriptorImageInfo){i < 2 ? vk_default_sampler(false) : VK_NULL_HANDLE,
                                             views[i], VK_IMAGE_LAYOUT_GENERAL};
        wr[i] = (VkWriteDescriptorSet){.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
            .dstSet = set, .dstBinding = i, .descriptorCount = 1, .pImageInfo = &images[i],
            .descriptorType = i<2 ? VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER : VK_DESCRIPTOR_TYPE_STORAGE_IMAGE};
    }
    vkUpdateDescriptorSets(g_vk.dev,5,wr,0,NULL);
    vkCmdBindPipeline(cb,VK_PIPELINE_BIND_POINT_COMPUTE,nr.prep);
    vkCmdBindDescriptorSets(cb,VK_PIPELINE_BIND_POINT_COMPUTE,nr.layout,0,1,&set,0,NULL);
    vkCmdPushConstants(cb,nr.layout,VK_SHADER_STAGE_COMPUTE_BIT,0,80,constants);
    vkCmdDispatch(cb,(nr.w+7)/8,(nr.h+7)/8,1);
    vk_full_barrier(cb);
}

static bool scene_nr_draw(VkImage image, VkImageView color, VkImageView depth, unsigned w, unsigned h,
                          const CamRecord *cam, const float *s, VkRenderPass rp, unsigned index,
                          const SceneConstants *args) {
    if (nr.failed || !image || !w || !h) return false;
    if (sf.snapshot.format != VK_FORMAT_R8G8B8A8_UNORM) {
        rm_scene_nr_report(-4);
        return false;
    }
    if (!nr.ready) {
        if (!nr_open() || !nr_pipelines()) goto failed;
        nr.ready = true;
    }
    if (!nr.mix[index]) {
        VkShaderModule fs = vk_compile_glsl(nr_mix_src,STAGE_FRAGMENT,"nr.mix");
        if (!fs) goto failed;
        nr.mix[index] = fullscreen_pipeline(rp,sf.layout,fs,true);
        vkDestroyShaderModule(g_vk.dev,fs,NULL);
        if (!nr.mix[index]) goto failed;
    }
    if (nr.feature && (nr.w != w || nr.h != h)) {
        if (nr.submitted > vk_completed_seq()) { rm_scene_nr_report(0); return false; }
        nr.release(nr.feature);
        nr.feature = NULL;
        nr.active = false;
    }
    VkCommandBuffer cb = vk_cmd();
    unsigned rc = 0;
    if (!nr.feature) {
        const VkFormat formats[] = {half_format,VK_FORMAT_R32_SFLOAT,VK_FORMAT_R32G32_SFLOAT,half_format};
        for (unsigned i = 0; i < 4; ++i)
            if (!nr_target(nr.input+i,formats[i],w,h)) goto failed;
        nr.w = w;
        nr.h = h;
        nr.feature = nr.create(cb,nr.params,w,h,1,s[31],0,s[32],s[33],s[34],1,0,s[33],&rc);
        LOG("[scene-nr] create %ux%u %08x\n",w,h,rc);
        if (!nr.feature || rc != 1) goto failed;
    }
    float pc[20] = {0};
    bool reset = !nr.active || nr.last+1 != g_present_count || cam->cam != nr.previous.cam ||
                 fabsf(cam->fovy-nr.previous.fovy) > 0.1f ||
                 !vk_scene_reprojection(cam,&nr.previous,pc);
    for (int i = 12; i < 15; ++i)
        if (fabsf(cam->view[i]-nr.previous.view[i]) > 500.f) reset = true;
    pc[16] = reset;
    scene_filter_copy(image,w,h);
    nr_prepare(cb,depth,pc);
    NrImage inputs[4];
    for (unsigned i = 0; i < 4; ++i) {
        SceneTarget *t = nr.input+i;
        inputs[i] = (NrImage){t->view,t->image,{VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1},t->format,w,h,0,i==3};
    }
    nr.submitted = vk_pending_seq();
    rc = nr.eval(cb,nr.feature,nr.params,inputs,inputs+1,inputs+2,inputs+3,w,h,w,h,
                 0,reset,s[31],0,s[32],s[33],s[34],1,(float)w,(float)h,s[33]);
    vk_full_barrier(cb);
    if (rc != 1) {
        LOG("[scene-nr] evaluate failed %08x\n",rc);
        goto failed;
    }
    SceneConstants ctl = *args;
    ctl.projection[0] = s[30];
    scene_filter_pass(rp,nr.mix[index],nr.input[3].view,sf.snapshot.view,color,w,h,&ctl);
    if (!nr.active) LOG("[scene-nr] DLSSNR evaluated %ux%u, native resolution, camera motion\n",w,h);
    if (rm_scene_nr_status() != 1) rm_scene_nr_report(1);
    nr.active = true;
    nr.previous = *cam;
    nr.last = g_present_count;
    return true;
failed:
    if (rm_scene_nr_status() >= 0 || rm_scene_nr_status() == -4) rm_scene_nr_report(-3);
    nr.failed = true;
    LOG("[scene-nr] unavailable; keeping original lighting\n");
    return false;
}
