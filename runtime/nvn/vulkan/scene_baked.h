// CPU snapshots cross the mailbox once. All Vulkan work stays on the recording thread.
#pragma once
#include "probe_bake.h"

static struct {
    VkImage image;
    VmaAllocation mem;
    VkImageView view;
    unsigned stage, revision;
    uint64_t start, ready, full;
    float grid[4], center[3];
    int state;
    bool upload_failed;
} baked;

static bool scene_baked_upload(const LrVolume *vol) {
    _Static_assert(LR_HEIGHT*2 == LR_WIDTH, "two stacked 64x64x32 fields");
    VkExtent3D size = {LR_WIDTH, LR_WIDTH, 2*LR_HEIGHT};
    VkCommandBuffer cmd = vk_cmd();
    if (!baked.view) {
        VkImageCreateInfo ci = {.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, .imageType = VK_IMAGE_TYPE_3D,
            .format = VK_FORMAT_R8G8B8A8_UNORM, .extent = size, .mipLevels = 1, .arrayLayers = 1,
            .samples = VK_SAMPLE_COUNT_1_BIT, .tiling = VK_IMAGE_TILING_OPTIMAL,
            .usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT};
        VmaAllocationCreateInfo ai = {.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE};
        if (vmaCreateImage(g_vk.vma, &ci, &ai, &baked.image, &baked.mem, NULL) != VK_SUCCESS) return false;
        VkImageViewCreateInfo vi = {.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO, .image = baked.image,
            .viewType = VK_IMAGE_VIEW_TYPE_3D, .format = ci.format, .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1}};
        if (vkCreateImageView(g_vk.dev, &vi, NULL, &baked.view) != VK_SUCCESS) {
            vmaDestroyImage(g_vk.vma, baked.image, baked.mem);
            baked.image = VK_NULL_HANDLE;
            return false;
        }
        vk_image_init_layout(cmd, baked.image, VK_IMAGE_ASPECT_COLOR_BIT);
    } else {
        // Order against previous samples without waiting for an idle queue.
        vk_full_barrier(cmd);
    }
    VkSpan src = vk_staging_copy(vol->field, sizeof vol->field, 16);
    VkBufferImageCopy copy = {.bufferOffset = src.off,
        .imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, .imageExtent = size};
    vkCmdCopyBufferToImage(cmd, src.buf, baked.image, VK_IMAGE_LAYOUT_GENERAL, 1, &copy);
    vk_full_barrier(cmd);
    return true;
}

static void scene_baked_update(SceneEnvironment *env, unsigned stage, const float *s) {
    LrArea a = {0};
    if (s[43] > 0 && s[44] > 0 && s[35] > 0 && env->stage[0] &&
        isfinite(env->right[3]) && isfinite(env->down[3]) && isfinite(env->forward[3])) {
        a = (LrArea){(unsigned)env->stage[0], (unsigned)env->stage[1], (unsigned)env->stage[2],
            (unsigned)env->stage[3], {env->right[3], env->down[3], env->forward[3]}, false};
    } else stage = 0;
    unsigned revision = rm_scene_bake_revision();
    uint64_t now = plat_now_ns();
    bool changed = stage != baked.stage || revision != baked.revision;
    if (changed) {
        baked.stage = stage;
        baked.revision = revision;
        baked.ready = baked.full = 0;
        baked.start = now;
        baked.upload_failed = false;
        memcpy(baked.center, a.eye, sizeof a.eye);
    }
    int state;
    LrVolume *data = lr_poll(&a, revision, &state);
    if (data) {
        baked.upload_failed = !scene_baked_upload(data);
        if (!baked.upload_failed) {
            memcpy(baked.grid, data->origin, sizeof data->origin);
            baked.grid[3] = data->spacing;
            if (!baked.ready) baked.ready = now;
            if (state != LR_NEAR) baked.full = now;
        }
        free(data);
    }
    if (baked.upload_failed) state = LR_FAILED;
    if (state != baked.state || changed) {
        const char *label = state == LR_HIT ? "hit" : state == LR_BAKED ? "baked" : state == LR_NEAR ? "near" :
            state == LR_VOLATILE ? "volatile" : state == LR_BUSY ? "busy" : state == LR_NO_MAP ? "absent" :
            state == 0 ? "off" : "failed";
        float *g = baked.grid;
        float k = baked.ready ? 1.f/g[3] : 0.f;
        LOG("[scene-bake] %s kind=%u map=%u area=%u night=%u ms=%.2f frame=%llu view=%g step=%.0f eye=(%.1f %.1f %.1f)\n",
            label, a.kind, a.map, a.area, a.night, (now-baked.start)/1e6, (unsigned long long)g_present_count, s[4],
            baked.ready ? g[3] : 0.f, (a.eye[0]-g[0])*k, (a.eye[1]-g[1])*k, (a.eye[2]-g[2])*k);
        baked.state = state;
        rm_scene_bake_report(state);
    }
    if (state < LR_NEAR || !baked.ready) return;
    memcpy(env->baked, baked.grid, sizeof baked.grid);
    env->bake_ctrl[0] = s[44]*fminf(1.f,(now-baked.ready)/380000000.f);
    env->bake_ctrl[1] = baked.full ? fminf(1.f,(now-baked.full)/380000000.f) : 0.f;
    if (baked.full == baked.ready) env->bake_ctrl[1] = 1.f;
    for (int i = 0; i < 3; ++i) {
        float p = (baked.center[i]-baked.grid[i])/baked.grid[3];
        env->bake_center[i] = fmaxf(0.f,fminf(i == 1 ? LR_HEIGHT-1 : LR_WIDTH-1,roundf(p)));
    }
}
