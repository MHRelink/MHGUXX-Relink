// Optional Runtime Mod filter with a shared normal prepass, between the 3D scene and the game's post chain.
// Optional color snapshot for full-resolution lighting. Never sample the active output.
#pragma once
#include "../../camera_jitter.h"

static VkPipeline fullscreen_pipeline(VkRenderPass rp, VkPipelineLayout layout, VkShaderModule frag, bool composite);

typedef struct {
    float projection[4]; // inverse x/y focal lengths, near and far
    float values[20]; // scene_20 and scene_22 use the fourth components of up and sun
    float up[4], sun[4];  // world directions in view coordinates (+y down, +z forward)
} SceneConstants;
_Static_assert(sizeof(SceneConstants) == 128, "match the portable Vulkan push constant budget");

typedef struct {
    VkImage image;
    VmaAllocation mem;
    VkImageView view;
    VkFormat format;
    uint32_t w, h;
} SceneTarget;

// std140 binding 5 for scene filters, set 1 binding 24 for material hooks.
// Keep all colour choices and light transport in the Runtime Mod.
typedef struct {
    float right[4], down[4], forward[4]; // xyz basis, w camera's world x, y, z respectively
    float stage[4];    // kind, map/town, area, night
    float delta[4];    // movement in world cells, previous cache valid
    float light[4];    // scene_35..38
    float material[4]; // scene_39..41, material split in framebuffer pixels
    float key[4];      // world x,y,z of main light, scene_42
    float lens[4];     // projection scales, jitter uv
    float baked[4], bake_ctrl[4], bake_center[4]; // volume origin/spacing, blend weights, initial subset
} SceneEnvironment;
_Static_assert(sizeof(SceneEnvironment) == 12 * 16, "std140 scene environment");

static void scene_environment_init(SceneEnvironment *env, const CamRecord *cam, const float *s) {
    for (int i = 0; i < 3; ++i) {
        const float *axis = &cam->view[4*i];
        env->right[i] = axis[0];
        env->down[i] = -axis[1];
        env->forward[i] = -axis[2];
        float eye = -(axis[0]*cam->view[12] + axis[1]*cam->view[13] + axis[2]*cam->view[14]);
        if (i == 0) env->right[3] = eye;
        else if (i == 1) env->down[3] = eye;
        else env->forward[3] = eye;
    }
    env->stage[0] = cam->scene_kind;
    env->stage[1] = cam->scene_location % 100;
    env->stage[2] = cam->scene_area;
    env->stage[3] = cam->scene_location >= 100;
    memcpy(env->light, s+35, sizeof env->light);
    memcpy(env->material, s+39, 3*sizeof(float));
    float a = fmodf(s[21], 360.f) * (3.14159265f / 180.f);
    env->key[0] = 0.80f*cosf(a) + 0.49f*sinf(a);
    env->key[1] = 0.75f + (s[16] == 1 ? 0.31f : s[16] == 2 ? -0.36f : 0.f);
    env->key[2] = 0.80f*sinf(a) - 0.49f*cosf(a);
    env->key[3] = s[42];
    env->lens[0] = 1.f / cam->proj[0];
    env->lens[1] = 1.f / cam->proj[5];
    env->lens[2] = -0.5f*cam->gpu8;
    env->lens[3] = 0.5f*cam->gpu9;
}

static struct {
    bool environment, baking;
    VkPipeline probe;
    SceneTarget cache[2];
    unsigned front;
    VkDescriptorBufferInfo context;
    bool failed;
    VkDescriptorSetLayout ds;
    VkPipelineLayout layout;
    VkPipeline normal, half, mix[4], post[4];
    bool post_failed[4], post_active;
    VkRenderPass half_rp, mix_rp[4];
    SceneTarget normals, irradiance, snapshot;
    bool read_color;
} sf;

#include "scene_baked.h"
#include "scene_ray_query.h"

static VkPipeline scene_filter_pipeline(VkRenderPass rp, const char *src, bool composite, bool rt) {
    const RmSceneFilter *rule = rm_scene_filter();
    bool post = src == rule->post;
    bool probe = src == rule->probes;
    bool env = sf.environment && !post && src != rule->normal;
    bool read_color = composite && !post && sf.read_color;
    static const char version[] = "#version 450\n";
    static const char query[] =
        "#extension GL_EXT_ray_query : require\n"
        "#define RELINK_RAY_QUERY 1\n"
        "layout(set=0,binding=2) uniform accelerationStructureEXT sceneAS;\n";
    static const char original[] = "layout(set=0,binding=2) uniform sampler2D sceneColor;\n";
    // The normal pipeline itself and legacy two-pass mods never read binding 3.
    static const char normal[] = "layout(set=0,binding=3) uniform sampler2D sceneNormals;\n";
    static const char prefix[] =
        "layout(set=0,binding=0) uniform sampler2D inputImage;\n"
        "layout(set=0,binding=1) uniform sampler2D sceneDepth;\n"
        "layout(push_constant) uniform Scene { vec4 projection; vec4 p; vec4 q; vec4 r; vec4 s; vec4 t; vec4 up; vec4 sun; } scene;\n"
        "layout(location=0) out vec4 result;\n"
        "#line 1 1\n";
    static const char suffix[] = "\nvoid main() { result = relink_filter(ivec2(gl_FragCoord.xy)); }\n";
    static const char weather[] =
        "#define RELINK_ENVIRONMENT 1\n"
        "layout(set=0,binding=4) uniform sampler2D sceneProbes;\n"
        "layout(std140,set=0,binding=5) uniform Environment { vec4 right,down,forward,stage,delta,light,material,key,lens,baked,bakeCtrl,bakeCenter; } env;\n";
    static const char volume[] =
        "#define RELINK_BAKED_PROBES 1\n"
        "layout(set=0,binding=6) uniform sampler3D sceneBaked;\n";
    size_t n = sizeof volume + sizeof weather + (env ? strlen(rule->environment) : 0) + 32 + sizeof version + sizeof query + sizeof original + sizeof normal + sizeof prefix + strlen(src) + sizeof suffix;
    char *glsl = malloc(n);
    if (!glsl) return VK_NULL_HANDLE;
    snprintf(glsl, n, "%s%s%s%s%s%s%s%s%s%s", rt ? "#version 460\n" : version, rt ? query : read_color ? original : "",
             sf.normal && !probe ? normal : "", prefix, env ? weather : "", env && sf.baking ? volume : "", env ? rule->environment : "",
             "\n#line 1 2\n", src, suffix);
    size_t words;
    const char *name = probe ? "scene.probes" : post ? "scene.post" : composite ? "scene.mix" : src == rule->normal ? "scene.normal" : "scene.half";
    uint32_t *spv = vk_glsl_to_spirv(glsl, STAGE_FRAGMENT, name, &words);
    free(glsl);
    if (!spv) return VK_NULL_HANDLE;
    VkBindingInfo b[8];
    int count = vk_reflect(spv, words, b, 8);
    if (count < 0 || count > 7) { free(spv); return VK_NULL_HANDLE; }
    unsigned used = 0;
    for (int i = 0; i < count; ++i) {
        bool accel = rt && b[i].binding == 2 && b[i].type == VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR;
        bool extra = env && (((b[i].binding == 4 || (sf.baking && b[i].binding == 6)) && b[i].type == VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER) ||
                             (b[i].binding == 5 && b[i].type == VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER));
        bool sampler = (b[i].binding <= (read_color ? 2u : 1u) ||
                        (sf.normal && !probe && b[i].binding == 3)) && b[i].type == VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        if (b[i].set || (!extra && !accel && !sampler) ||
            (used & (1u << b[i].binding))) {
            free(spv);
            return VK_NULL_HANDLE;
        }
        used |= 1u << b[i].binding;
    }
    if (rt && !(used & 4u)) { free(spv); return VK_NULL_HANDLE; }
    VkShaderModule fs = vk_module(spv, words);
    free(spv);
    if (!fs) return VK_NULL_HANDLE;
    VkPipeline pipe = fullscreen_pipeline(rp, rt ? srq.layout : sf.layout, fs, composite);
    vkDestroyShaderModule(g_vk.dev, fs, NULL);
    return pipe;
}

static const VkFormat half_format = VK_FORMAT_R16G16B16A16_SFLOAT;

static bool scene_filter_init(const RmSceneFilter *rule) {
    VkFormatProperties props;
    vkGetPhysicalDeviceFormatProperties(g_vk.phys, half_format, &props);
    VkFormatFeatureFlags features = VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BIT | VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT;
    if ((props.optimalTilingFeatures & features) != features) return false;
    sf.environment = rule->environment != NULL;
    sf.baking = sf.environment && strstr(rule->environment, "RELINK_BAKED_PROBES");
    sf.read_color = strstr(rule->mix, "sceneColor") != NULL;
    VkDescriptorSetLayoutBinding bindings[] = {
        {0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, NULL},
        {1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, NULL},
        {2, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, NULL},
        {3, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, NULL},
        {4, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, NULL},
        {5, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, NULL},
        {6, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, NULL}};
    VkDescriptorSetLayoutCreateInfo di = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
        .bindingCount = sf.baking ? 7 : sf.environment ? 6 : rule->normal ? 4 : (sf.read_color ? 3 : 2), .pBindings = bindings};
    if (vkCreateDescriptorSetLayout(g_vk.dev, &di, NULL, &sf.ds) != VK_SUCCESS) return false;
    VkPushConstantRange pc = {VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(SceneConstants)};
    VkPipelineLayoutCreateInfo li = {.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, .setLayoutCount = 1,
        .pSetLayouts = &sf.ds, .pushConstantRangeCount = 1, .pPushConstantRanges = &pc};
    if (vkCreatePipelineLayout(g_vk.dev, &li, NULL, &sf.layout) != VK_SUCCESS) return false;
    sf.half_rp = vk_render_pass(&half_format, 1, VK_FORMAT_UNDEFINED, 1);
    if (rule->normal) {
        sf.normal = scene_filter_pipeline(sf.half_rp, rule->normal, false, false);
        if (!sf.normal) return false;
    }
    if (sf.environment && rule->probes &&
        (props.optimalTilingFeatures & VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT)) {
        sf.probe = scene_filter_pipeline(sf.half_rp, rule->probes, false, false);
        if (!sf.probe) LOG("[shader-mod] scene probes unavailable, using direct environment only\n");
    }
    sf.half = scene_filter_pipeline(sf.half_rp, rule->half, false, false);
    return sf.half != VK_NULL_HANDLE;
}

static bool scene_filter_target_size(SceneTarget *target, VkFormat format, uint32_t w, uint32_t h, bool copy) {
    if (target->view && target->w == w && target->h == h && target->format == format) return true;
    VkImageCreateInfo ci = {.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, .imageType = VK_IMAGE_TYPE_2D,
        .format = format, .extent = {w,h,1}, .mipLevels = 1, .arrayLayers = 1,
        .samples = VK_SAMPLE_COUNT_1_BIT, .tiling = VK_IMAGE_TILING_OPTIMAL,
        .usage = VK_IMAGE_USAGE_SAMPLED_BIT | (copy ? VK_IMAGE_USAGE_TRANSFER_DST_BIT : VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT)};
    VmaAllocationCreateInfo ai = {.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE};
    VkImage img;
    VmaAllocation mem;
    if (vmaCreateImage(g_vk.vma, &ci, &ai, &img, &mem, NULL) != VK_SUCCESS) return false;
    VkImageViewCreateInfo vi = {.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO, .image = img,
        .viewType = VK_IMAGE_VIEW_TYPE_2D, .format = ci.format, .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1}};
    VkImageView view;
    if (vkCreateImageView(g_vk.dev, &vi, NULL, &view) != VK_SUCCESS) {
        vmaDestroyImage(g_vk.vma, img, mem);
        return false;
    }
    if (target->view) vk_defer_view(target->view);
    if (target->image) vk_defer_image(target->image, target->mem);
    *target = (SceneTarget){img, mem, view, format, w, h};
    vk_image_init_layout(vk_cmd(), img, VK_IMAGE_ASPECT_COLOR_BIT);
    return true;
}

static void scene_filter_pass(VkRenderPass rp, VkPipeline pipe, VkImageView in, VkImageView depth, VkImageView out,
                              uint32_t w, uint32_t h, const SceneConstants *args) {
    VkCommandBuffer cb = vk_cmd();
    bool rt = pipe == srq.half;
    VkPipelineLayout layout = rt ? srq.layout : sf.layout;
    VkDescriptorSet set = vk_alloc_set(rt ? srq.ds : sf.ds);
    VkDescriptorImageInfo images[] = {{vk_default_sampler(in == sf.snapshot.view), in, VK_IMAGE_LAYOUT_GENERAL},
                                      {vk_default_sampler(false), depth, VK_IMAGE_LAYOUT_GENERAL}};
    VkWriteDescriptorSet wr[7];
    unsigned count = 2;
    for (unsigned i = 0; i < 2; i++)
        wr[i] = (VkWriteDescriptorSet){.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = set, .dstBinding = i,
            .descriptorCount = 1, .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, .pImageInfo = images+i};
    VkWriteDescriptorSetAccelerationStructureKHR as = {
        .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET_ACCELERATION_STRUCTURE_KHR,
        .accelerationStructureCount = 1, .pAccelerationStructures = &srq.top.handle};
    if (rt) wr[count++] = (VkWriteDescriptorSet){.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .pNext = &as,
        .dstSet = set, .dstBinding = 2, .descriptorCount = 1, .descriptorType = VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR};
    bool original = sf.read_color && in == sf.irradiance.view;
    VkDescriptorImageInfo snapshot = {images[0].sampler, sf.snapshot.view, VK_IMAGE_LAYOUT_GENERAL};
    if (original) wr[count++] = (VkWriteDescriptorSet){.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
        .dstSet = set, .dstBinding = 2, .descriptorCount = 1, .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
        .pImageInfo = &snapshot};
    VkDescriptorImageInfo normal = {vk_default_sampler(false), sf.normals.view, VK_IMAGE_LAYOUT_GENERAL};
    if (sf.normal && pipe != sf.normal && pipe != sf.probe) wr[count++] = (VkWriteDescriptorSet){.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
        .dstSet = set, .dstBinding = 3, .descriptorCount = 1, .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
        .pImageInfo = &normal};
    VkDescriptorImageInfo cache = {0}, volume = {0};
    if (sf.environment && pipe != sf.normal) {
        bool ready = sf.probe && sf.cache[1].view;
        cache = (VkDescriptorImageInfo){vk_default_sampler(ready),
            ready ? sf.cache[sf.front].view : in, VK_IMAGE_LAYOUT_GENERAL};
        wr[count++] = (VkWriteDescriptorSet){.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
            .dstSet = set, .dstBinding = 4, .descriptorCount = 1, .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
            .pImageInfo = &cache};
        wr[count++] = (VkWriteDescriptorSet){.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
            .dstSet = set, .dstBinding = 5, .descriptorCount = 1, .descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,
            .pBufferInfo = &sf.context};
        if (sf.baking) {
            volume = (VkDescriptorImageInfo){vk_default_sampler(true),
                baked.view ? baked.view : vk_dummy_view(TEXTYPE_3D), VK_IMAGE_LAYOUT_GENERAL};
            wr[count++] = (VkWriteDescriptorSet){.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
                .dstSet = set, .dstBinding = 6, .descriptorCount = 1, .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
                .pImageInfo = &volume};
        }
    }
    vkUpdateDescriptorSets(g_vk.dev, count, wr, 0, NULL);
    VkRect2D scissor = {{0,0}, {w,h}};
    VkViewport vp = {0,0,(float)w,(float)h,0,1};
    VkRenderPassBeginInfo bi = {.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO, .renderPass = rp,
        .framebuffer = vk_framebuffer(rp, &out, 1, w, h), .renderArea = scissor};
    vkCmdBeginRenderPass(cb, &bi, VK_SUBPASS_CONTENTS_INLINE);
    vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, pipe);
    vkCmdSetViewport(cb, 0, 1, &vp);
    vkCmdSetScissor(cb, 0, 1, &scissor);
    vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, layout, 0, 1, &set, 0, NULL);
    vkCmdPushConstants(cb, layout, VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof *args, args);
    vkCmdDraw(cb, 3, 1, 0, 0);
    vkCmdEndRenderPass(cb);
}

// The same allocation can hold the original colour for mix, then the lit colour for post.
static void scene_filter_copy(VkImage image, uint32_t w, uint32_t h) {
    VkCommandBuffer cb = vk_cmd();
    VkImageCopy region = {.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
        .dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, .extent = {w, h, 1}};
    vk_full_barrier(cb);
    vkCmdCopyImage(cb, image, VK_IMAGE_LAYOUT_GENERAL, sf.snapshot.image, VK_IMAGE_LAYOUT_GENERAL, 1, &region);
    vk_full_barrier(cb);
}

#ifdef MHGU_SCENE_NR_033
#include "scene_nr.h"
#endif

// Two compact RGBA16F atlases. The shader reprojects texels by integral
// world-cell offsets, so changes in view direction never scroll the cache.
static void scene_environment_update(const SceneConstants *args, const CamRecord *cam, const float *s,
                                     VkImageView color, VkImageView depth) {
    static float previous[3];
    static unsigned last_stage = UINT32_MAX;
    static uint64_t last_update = UINT64_MAX;
    SceneEnvironment env = {0};
    scene_environment_init(&env, cam, s);
    unsigned stage = cam->scene_kind << 16 | cam->scene_location << 8 | cam->scene_area;
    bool changed = stage != last_stage;
    bool use_cache = (env.key[3] > 0 && s[4] != 1) || (s[0] > 0 && s[4] != 7);
    bool run = sf.probe && use_cache && env.light[0] > 0 && env.light[3] > 0 && cam->scene_kind &&
               (s[4] == 0 || s[4] == 1 || s[4] == 3 || s[4] == 7);
    if (run && !sf.cache[1].view) {
        for (unsigned i = 0; i < 2; ++i)
            if (!scene_filter_target_size(&sf.cache[i], half_format, 512, 192, false)) {
                LOG("[shader-mod] scene probe allocation failed, using direct environment only\n");
                vkDestroyPipeline(g_vk.dev, sf.probe, NULL);
                sf.probe = VK_NULL_HANDLE;
                run = false;
                break;
            }
    }
    float eye[] = {env.right[3], env.down[3], env.forward[3]};
    env.delta[3] = run && !changed && last_update != UINT64_MAX && g_present_count == last_update + 1;
    for (unsigned i = 0; i < 3; ++i) {
        float cell = floorf(eye[i] / 128.f);
        env.delta[i] = cell - previous[i];
        if (!isfinite(cell) || fabsf(env.delta[i]) >= 20) env.delta[3] = 0;
        if (!isfinite(cell)) run = false;
        previous[i] = cell;
    }
    if (!run) env.light[3] = 0.f;
    if (sf.baking) scene_baked_update(&env, stage, s);
    VkSpan data = vk_transient_copy(&env, sizeof env, 256);
    sf.context = (VkDescriptorBufferInfo){data.buf, data.off, sizeof env};
    if (run) {
        SceneTarget *out = &sf.cache[sf.front ^ 1];
        // vk_render_pass orders previous attachment writes and fragment
        // samples in both external dependencies. No transfer or compute here.
        scene_filter_pass(sf.half_rp, sf.probe, color, depth, out->view, out->w, out->h, args);
        sf.front ^= 1;
    }
    if (changed || (run && last_update == UINT64_MAX))
        LOG("[shader-mod] environment kind=%u map=%u area=%u night=%u probes=%d mode=%g\n",
            cam->scene_kind, cam->scene_location%100, cam->scene_area, cam->scene_location>=100, run, s[35]);
    last_update = run ? g_present_count : UINT64_MAX;
    last_stage = stage;
}

static bool scene_filter_draw(VkFormat fmt, VkImage image, VkImageView color, VkImageView depth, uint32_t w, uint32_t h) {
    static uint64_t last = UINT64_MAX;
    const RmSceneFilter *rule = rm_scene_filter();
    uint64_t frame = g_present_count;
    SceneConstants args;
    float settings[RM_SCENE_PARAMS];
    CamRecord cam;
    if (!rule || sf.failed || last == frame || vk_exiting() || !rm_render_scene_options(settings) ||
        !camjit_latest(&cam) || frame > cam.present + 1 || !(cam.near > 0 && cam.far > cam.near) ||
        !(cam.proj[0] > 0 && cam.proj[5] > 0)) return false;
    memcpy(args.values, settings, sizeof args.values);
    args.projection[0] = 1.f / cam.proj[0];
    args.projection[1] = 1.f / cam.proj[5];
    args.projection[2] = cam.near;
    args.projection[3] = cam.far;
    // Transform the same world-space light as the camera turns. The game uses Y up.
    float angle = fmodf(settings[21], 360.f) * (3.14159265f / 180.f);
    float x = 0.80f*cosf(angle) + 0.49f*sinf(angle);
    float z = 0.80f*sinf(angle) - 0.49f*cosf(angle);
    for (unsigned i = 0; i < 3; ++i) {
        float sign = i == 0 ? 1.f : -1.f;
        args.up[i] = sign * cam.view[4+i];
        args.sun[i] = sign * (x*cam.view[i] + 0.75f*cam.view[4+i] + z*cam.view[8+i]);
    }
    args.up[3] = settings[20];
    // Two independent comparison checkboxes share the existing selector.
    // The second comparison takes priority when both are checked.
    args.sun[3] = settings[25] > 0.5f ? 2.0f : settings[22];
    // Preflight all pipelines and targets before touching scene colour.
    if (!sf.half && !scene_filter_init(rule)) goto failed;
    // Lua choices allow eight entries. Keep the two optional volume views
    // separate from the existing eight scene modes, and skip unused stages.
    if (sf.baking && settings[43] > 0 && settings[44] > 0 && settings[35] > 0 && settings[45] > 0) {
        args.values[4] = settings[4] = settings[45] == 1 ? 8 : 9;
        args.values[7] = settings[26] = 0;
    }
    VkRenderPass rp = vk_render_pass(&fmt, 1, VK_FORMAT_UNDEFINED, 1);
    unsigned i = 0;
    while (i < 4 && sf.mix_rp[i] && sf.mix_rp[i] != rp) i++;
    if (i == 4) goto failed;
    if (!sf.mix_rp[i]) {
        sf.mix_rp[i] = rp;
        sf.mix[i] = scene_filter_pipeline(rp, rule->mix, true, false);
        if (!sf.mix[i]) goto failed;
    }
    if (sf.read_color && !image) return false;
    if (!scene_filter_target_size(&sf.irradiance, half_format, (w+1)/2, (h+1)/2, false)) goto failed;
    if (sf.normal && !scene_filter_target_size(&sf.normals, half_format, (w+1)/2, (h+1)/2, false)) goto failed;
    if (sf.read_color && !scene_filter_target_size(&sf.snapshot, fmt, w, h, true)) goto failed;
    // The optional post stage reads a separate snapshot of the lit scene, never the HUD.
    bool post = rule->post && image && settings[26] > 0 && settings[28] > 0 && !sf.post_failed[i];
    if (post && !sf.post[i]) {
        VkFormatProperties props;
        vkGetPhysicalDeviceFormatProperties(g_vk.phys, fmt, &props);
        if (props.optimalTilingFeatures & VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT)
            sf.post[i] = scene_filter_pipeline(rp, rule->post, true, false);
    }
    if (post && (!sf.post[i] || !scene_filter_target_size(&sf.snapshot, fmt, w, h, true))) {
        sf.post_failed[i] = true;
        post = false;
        LOG("[shader-mod] scene post unavailable, keeping lighting\n");
    }
    // The ordinary pipeline stays usable after any optional RT initialization failure.
    bool requested = args.values[7] > 0.5f && strstr(rule->half, "RELINK_RAY_QUERY");
    bool rt = requested;
    if (rt && !srq.tried) {
        srq.tried = true;
        if (g_vk.ray_query && scene_query_init())
            srq.half = scene_filter_pipeline(sf.half_rp, rule->half, false, true);
        if (!srq.half) {
            scene_query_discard();
            LOG("[shader-mod] ray query unavailable, using screen-space lighting\n");
        }
    }
    rt = rt && srq.half;
    if (requested && !rt) args.values[7] = 0;
    if (rt) scene_query_build(depth, args.projection);
    if (srq.active != rt) {
        srq.active = rt;
        LOG("[shader-mod] scene ray query %s\n", rt ? "active (depth mesh BLAS + TLAS)" : "off");
    }
    if (sf.environment) scene_environment_update(&args, &cam, settings, color, depth);
    // Keep the original texels for full-res material detail, including on the split comparison.
    SceneTarget *half = &sf.irradiance;
    // Reuse phase-local slots to stay within the portable 128-byte push limit.
    if (sf.normal) {
        SceneConstants pre = args;
        pre.values[19] = settings[23];
        scene_filter_pass(sf.half_rp, sf.normal, color, depth, sf.normals.view, half->w, half->h, &pre);
        vk_full_barrier(vk_cmd());
    }
    scene_filter_pass(sf.half_rp, rt ? srq.half : sf.half, color, depth, half->view, half->w, half->h, &args);
    if (sf.read_color) scene_filter_copy(image, w, h);
    if (sf.normal) args.values[8] = settings[24];
    scene_filter_pass(rp, sf.mix[i], half->view, depth, color, w, h, &args);
    bool nr_split = false;
#ifdef MHGU_SCENE_NR_033
    // NR receives scene RGB and depth, never the overlay. Focus blur follows reconstruction.
    if (sf.read_color && settings[30] > 0 && settings[31] > 0 && settings[4] == 0 &&
        settings[25] == 0 && settings[22] == 0 && !strcmp(rule->owner, "diffuse-gi")) {
        bool drawn = scene_nr_draw(image, color, depth, w, h, &cam, settings, rp, i, &args);
        nr_split = drawn && settings[30] == 2;
    }
#endif
    if (post) {
        SceneConstants final = args;
        memcpy(final.values, settings + 26, 4 * sizeof(float));
        final.values[8] = cam.target_distance;
        if (nr_split) final.sun[3] = 2;  // keep depth-of-field taps on the correct side
        scene_filter_copy(image, w, h);
        scene_filter_pass(rp, sf.post[i], sf.snapshot.view, depth, color, w, h, &final);
    }
    if (sf.post_active != post) {
        sf.post_active = post;
        LOG("[shader-mod] scene post %s mode %g distance %g strength %g range %g target %g\n",
            post ? "active" : "off", settings[26], settings[27], settings[28], settings[29], cam.target_distance);
    }
    if (last == UINT64_MAX)
        LOG("[shader-mod] %s scene filter applied %ux%u -> %ux%u -> RGB, camera %g..%g, FOV %g, format %d, snapshot %d, normals %d\n",
            rule->owner, w, h, half->w, half->h, cam.near, cam.far, cam.fovy, fmt, sf.read_color, sf.normal != VK_NULL_HANDLE);
    static int log_camera = -1;
    if (log_camera < 0) log_camera = !!getenv("MHGU_SCENE_CAMERA_LOG");
    if (log_camera && (last == UINT64_MAX || frame % 120 == 0))
        LOG("[shader-mod] up %.2f %.2f %.2f sun %.2f %.2f %.2f right %.2f %.2f %.2f target %.2f\n",
            args.up[0], args.up[1], args.up[2], args.sun[0], args.sun[1], args.sun[2],
            cam.view[0],cam.view[4],cam.view[8],cam.target_distance);
    last = frame;
    return true;
failed:
    sf.failed = true;
    LOG("[shader-mod] %s scene filter unavailable, keeping original colour\n", rule->owner);
    return false;
}
