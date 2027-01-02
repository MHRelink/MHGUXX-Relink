// Lazy optional ray queries against a view-space depth mesh. No CPU depth readback.
// One graphics+compute queue owns the buffers. Mesh size is independent of render scale.
#pragma once
enum { SRQ_X = 384, SRQ_Y = 240, SRQ_TRIS = 2 * SRQ_X * SRQ_Y };

typedef struct {
    VkBuffer handle;
    VmaAllocation mem;
    VkDeviceAddress address;
} SceneBuffer;

typedef struct {
    SceneBuffer storage;
    VkAccelerationStructureKHR handle;
    VkAccelerationStructureGeometryKHR geometry;
    VkAccelerationStructureBuildGeometryInfoKHR build;
    VkAccelerationStructureBuildRangeInfoKHR range;
} SceneAS;

static struct {
    bool tried, active;
    PFN_vkCreateAccelerationStructureKHR create;
    PFN_vkDestroyAccelerationStructureKHR destroy;
    PFN_vkGetAccelerationStructureBuildSizesKHR sizes;
    PFN_vkGetAccelerationStructureDeviceAddressKHR as_address;
    PFN_vkGetBufferDeviceAddress buffer_address;
    PFN_vkCmdBuildAccelerationStructuresKHR build;
    SceneBuffer vertices, instance, scratch;
    SceneAS bottom, top;
    VkDescriptorSetLayout mesh_ds, ds;
    VkPipelineLayout mesh_layout, layout;
    VkPipeline mesh, half;
} srq;

// Points spanning silhouettes are not connected. Invalid triangles collapse to
// a point so the GPU build has a fixed primitive count even for the sky.
static const char scene_mesh_shader[] =
    "#version 450\n"
    "layout(local_size_x=8,local_size_y=8) in;\n"
    "layout(set=0,binding=0) uniform sampler2D depth;\n"
    "layout(std430,set=0,binding=1) writeonly buffer Mesh { vec4 v[]; };\n"
    "layout(push_constant) uniform View { vec4 proj; } pc;\n"
    "vec3 pointAt(ivec2 i,ivec2 grid) {\n"
    "  ivec2 sz=textureSize(depth,0);\n"
    "  ivec2 p=(i*(sz-1)+grid/2)/grid;\n"
    "  float d=texelFetch(depth,p,0).x;\n"
    "  float z=pc.proj.z/max(1.0-d*(1.0-pc.proj.z/pc.proj.w),1e-7);\n"
    "  if(d<=0.0 || d>=0.999999 || z>16000.0) return vec3(0);\n"
    "  return z*vec3(((vec2(p)+0.5)/vec2(sz)*2.0-1.0)*pc.proj.xy,1.0);\n"
    "}\n"
    "void tri(int k,vec3 a,vec3 b,vec3 c) {\n"
    "  float lo=min(a.z,min(b.z,c.z)), hi=max(a.z,max(b.z,c.z));\n"
    "  if(lo<=0.0 || hi-lo>max(3.0,lo*0.049)) a=b=c=vec3(0);\n"
    "  v[k]=vec4(a,1); v[k+1]=vec4(b,1); v[k+2]=vec4(c,1);\n"
    "}\n"
    "void main() {\n"
    "  ivec2 p=ivec2(gl_GlobalInvocationID.xy), grid=ivec2(gl_NumWorkGroups.xy)*8;\n"
    "  int k=6*(p.y*grid.x+p.x);\n"
    "  vec3 a=pointAt(p,grid), b=pointAt(p+ivec2(1,0),grid);\n"
    "  vec3 c=pointAt(p+ivec2(0,1),grid), d=pointAt(p+ivec2(1,1),grid);\n"
    "  if(abs(a.z-d.z)<abs(b.z-c.z)) { tri(k,a,b,d); tri(k+3,a,d,c); }\n"
    "  else { tri(k,a,b,c); tri(k+3,b,d,c); }\n"
    "}\n";

static bool scene_query_buffer(SceneBuffer *b, VkDeviceSize bytes, VkBufferUsageFlags usage, const void *data) {
    VkBufferCreateInfo bi = {.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, .size = bytes,
        .usage = usage | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT};
    VmaAllocationCreateInfo ai = {.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE};
    if (data) ai.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT;
    VmaAllocationInfo info;
    if (vmaCreateBuffer(g_vk.vma, &bi, &ai, &b->handle, &b->mem, &info) != VK_SUCCESS) return false;
    if (data) {
        if (!info.pMappedData) return false;
        memcpy(info.pMappedData, data, (size_t)bytes);
        if (vmaFlushAllocation(g_vk.vma, b->mem, 0, bytes) != VK_SUCCESS) return false;
    }
    VkBufferDeviceAddressInfo addr = {.sType = VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO, .buffer = b->handle};
    b->address = srq.buffer_address(g_vk.dev, &addr);
    return b->address != 0;
}

static bool scene_query_as(SceneAS *as, VkAccelerationStructureTypeKHR type, uint32_t count, VkDeviceSize *scratch) {
    as->range.primitiveCount = count;
    as->build = (VkAccelerationStructureBuildGeometryInfoKHR){
        .sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_GEOMETRY_INFO_KHR,
        .type = type, .flags = VK_BUILD_ACCELERATION_STRUCTURE_PREFER_FAST_BUILD_BIT_KHR,
        .mode = VK_BUILD_ACCELERATION_STRUCTURE_MODE_BUILD_KHR, .geometryCount = 1, .pGeometries = &as->geometry};
    VkAccelerationStructureBuildSizesInfoKHR size = {
        .sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_SIZES_INFO_KHR};
    srq.sizes(g_vk.dev, VK_ACCELERATION_STRUCTURE_BUILD_TYPE_DEVICE_KHR, &as->build, &count, &size);
    if (!size.accelerationStructureSize || !scene_query_buffer(&as->storage, size.accelerationStructureSize,
        VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_STORAGE_BIT_KHR, NULL)) return false;
    VkAccelerationStructureCreateInfoKHR ci = {.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_CREATE_INFO_KHR,
        .type = type, .buffer = as->storage.handle, .size = size.accelerationStructureSize};
    if (srq.create(g_vk.dev, &ci, NULL, &as->handle) != VK_SUCCESS) return false;
    as->build.dstAccelerationStructure = as->handle;
    if (size.buildScratchSize > *scratch) *scratch = size.buildScratchSize;
    return true;
}

static bool scene_query_layout(bool mesh) {
    VkShaderStageFlags stage = mesh ? VK_SHADER_STAGE_COMPUTE_BIT : VK_SHADER_STAGE_FRAGMENT_BIT;
    VkDescriptorSetLayoutBinding bindings[] = {
        {0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, stage, NULL},
        {1, mesh ? VK_DESCRIPTOR_TYPE_STORAGE_BUFFER : VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, stage, NULL},
        {2, VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR, 1, stage, NULL},
        {3, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, NULL},
        {4, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, NULL},
        {5, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, NULL},
        {6, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, NULL}};
    VkDescriptorSetLayoutCreateInfo di = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
        .bindingCount = mesh ? 2 : (sf.baking ? 7 : sf.environment ? 6 : sf.normal ? 4 : 3), .pBindings = bindings};
    VkDescriptorSetLayout *ds = mesh ? &srq.mesh_ds : &srq.ds;
    if (vkCreateDescriptorSetLayout(g_vk.dev, &di, NULL, ds) != VK_SUCCESS) return false;
    VkPushConstantRange pc = {stage, 0, mesh ? 4 * sizeof(float) : sizeof(SceneConstants)};
    VkPipelineLayoutCreateInfo li = {.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, .setLayoutCount = 1,
        .pSetLayouts = ds, .pushConstantRangeCount = 1, .pPushConstantRanges = &pc};
    return vkCreatePipelineLayout(g_vk.dev, &li, NULL, mesh ? &srq.mesh_layout : &srq.layout) == VK_SUCCESS;
}

// Called only for unsuccessful initialization, before recording any use of these resources.
static void scene_query_discard(void) {
    if (srq.mesh) vkDestroyPipeline(g_vk.dev, srq.mesh, NULL);
    if (srq.layout) vkDestroyPipelineLayout(g_vk.dev, srq.layout, NULL);
    if (srq.mesh_layout) vkDestroyPipelineLayout(g_vk.dev, srq.mesh_layout, NULL);
    if (srq.ds) vkDestroyDescriptorSetLayout(g_vk.dev, srq.ds, NULL);
    if (srq.mesh_ds) vkDestroyDescriptorSetLayout(g_vk.dev, srq.mesh_ds, NULL);
    if (srq.top.handle) srq.destroy(g_vk.dev, srq.top.handle, NULL);
    if (srq.bottom.handle) srq.destroy(g_vk.dev, srq.bottom.handle, NULL);
    SceneBuffer *buffers[] = {&srq.top.storage, &srq.bottom.storage, &srq.vertices, &srq.instance, &srq.scratch};
    for (unsigned i = 0; i < sizeof buffers / sizeof *buffers; ++i)
        if (buffers[i]->handle) vmaDestroyBuffer(g_vk.vma, buffers[i]->handle, buffers[i]->mem);
}

static bool scene_query_init(void) {
#define SRQ_LOAD(field, name) do { \
    srq.field = (PFN_##name)vkGetDeviceProcAddr(g_vk.dev, #name); \
    if (!srq.field) return false; \
} while (0)
    SRQ_LOAD(create, vkCreateAccelerationStructureKHR);
    SRQ_LOAD(destroy, vkDestroyAccelerationStructureKHR);
    SRQ_LOAD(sizes, vkGetAccelerationStructureBuildSizesKHR);
    SRQ_LOAD(as_address, vkGetAccelerationStructureDeviceAddressKHR);
    SRQ_LOAD(buffer_address, vkGetBufferDeviceAddress);
    SRQ_LOAD(build, vkCmdBuildAccelerationStructuresKHR);
#undef SRQ_LOAD
    VkPhysicalDeviceAccelerationStructurePropertiesKHR caps = {
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_PROPERTIES_KHR};
    VkPhysicalDeviceProperties2 prop = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, .pNext = &caps};
    vkGetPhysicalDeviceProperties2(g_vk.phys, &prop);
    VkFormatProperties fmt;
    vkGetPhysicalDeviceFormatProperties(g_vk.phys, VK_FORMAT_R32G32B32_SFLOAT, &fmt);
    if (caps.maxPrimitiveCount < SRQ_TRIS || caps.maxInstanceCount < 1 ||
        !(fmt.bufferFeatures & VK_FORMAT_FEATURE_ACCELERATION_STRUCTURE_VERTEX_BUFFER_BIT_KHR)) return false;
    if (!scene_query_layout(true) || !scene_query_layout(false)) return false;
    VkShaderModule cs = vk_compile_glsl(scene_mesh_shader, STAGE_COMPUTE, "scene.depth.mesh");
    if (!cs) return false;
    VkComputePipelineCreateInfo ci = {.sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO,
        .stage = {.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_COMPUTE_BIT,
            .module = cs, .pName = "main"}, .layout = srq.mesh_layout};
    VkResult created = vkCreateComputePipelines(g_vk.dev, g_vk.pcache, 1, &ci, NULL, &srq.mesh);
    vkDestroyShaderModule(g_vk.dev, cs, NULL);
    if (created != VK_SUCCESS) return false;

    VkDeviceSize scratch = 0;
    VkBufferUsageFlags input = VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_BUILD_INPUT_READ_ONLY_BIT_KHR;
    if (!scene_query_buffer(&srq.vertices, SRQ_TRIS*3*16, input | VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, NULL)) return false;
    srq.bottom.geometry = (VkAccelerationStructureGeometryKHR){
        .sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_KHR, .geometryType = VK_GEOMETRY_TYPE_TRIANGLES_KHR,
        .flags = VK_GEOMETRY_OPAQUE_BIT_KHR,
        .geometry.triangles = {.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_TRIANGLES_DATA_KHR,
            .vertexFormat = VK_FORMAT_R32G32B32_SFLOAT, .vertexData.deviceAddress = srq.vertices.address,
            .vertexStride = 16, .maxVertex = SRQ_TRIS*3-1, .indexType = VK_INDEX_TYPE_NONE_KHR}};
    if (!scene_query_as(&srq.bottom, VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR, SRQ_TRIS, &scratch)) return false;
    VkAccelerationStructureDeviceAddressInfoKHR addr = {
        .sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_DEVICE_ADDRESS_INFO_KHR,
        .accelerationStructure = srq.bottom.handle};
    VkAccelerationStructureInstanceKHR instance = {
        .transform.matrix = {{1,0,0,0},{0,1,0,0},{0,0,1,0}}, .mask = 255,
        .flags = VK_GEOMETRY_INSTANCE_TRIANGLE_FACING_CULL_DISABLE_BIT_KHR,
        .accelerationStructureReference = srq.as_address(g_vk.dev, &addr)};
    if (!instance.accelerationStructureReference ||
        !scene_query_buffer(&srq.instance, sizeof instance, input, &instance) || srq.instance.address % 16) return false;
    srq.top.geometry = (VkAccelerationStructureGeometryKHR){
        .sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_KHR, .geometryType = VK_GEOMETRY_TYPE_INSTANCES_KHR,
        .geometry.instances = {.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_INSTANCES_DATA_KHR,
            .data.deviceAddress = srq.instance.address}};
    if (!scene_query_as(&srq.top, VK_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL_KHR, 1, &scratch)) return false;
    VkDeviceSize align = caps.minAccelerationStructureScratchOffsetAlignment;
    if (!align || !scene_query_buffer(&srq.scratch, scratch+align, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, NULL)) return false;
    srq.top.build.scratchData.deviceAddress = srq.bottom.build.scratchData.deviceAddress =
        (srq.scratch.address+align-1) & ~(align-1);
    return true;
}

static void scene_query_sync(VkCommandBuffer cb, VkPipelineStageFlags src, VkAccessFlags writes,
                             VkPipelineStageFlags dst, VkAccessFlags reads) {
    VkMemoryBarrier b = {.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER, .srcAccessMask = writes, .dstAccessMask = reads};
    vkCmdPipelineBarrier(cb, src, dst, 0, 1, &b, 0, NULL, 0, NULL);
}

static void scene_query_build(VkImageView depth, const float projection[4]) {
    VkCommandBuffer cb = vk_cmd();
    VkDescriptorSet ds = vk_alloc_set(srq.mesh_ds);
    VkDescriptorImageInfo scene_z = {vk_default_sampler(false), depth, VK_IMAGE_LAYOUT_GENERAL};
    VkDescriptorBufferInfo verts = {srq.vertices.handle, 0, VK_WHOLE_SIZE};
    VkWriteDescriptorSet wr[] = {
        {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = ds, .dstBinding = 0, .descriptorCount = 1,
         .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, .pImageInfo = &scene_z},
        {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = ds, .dstBinding = 1, .descriptorCount = 1,
         .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, .pBufferInfo = &verts}};
    vkUpdateDescriptorSets(g_vk.dev, 2, wr, 0, NULL);
    const VkPipelineStageFlags build = VK_PIPELINE_STAGE_ACCELERATION_STRUCTURE_BUILD_BIT_KHR;
    const VkAccessFlags read = VK_ACCESS_ACCELERATION_STRUCTURE_READ_BIT_KHR;
    const VkAccessFlags write = VK_ACCESS_ACCELERATION_STRUCTURE_WRITE_BIT_KHR;
    // Previous frame's mesh reads and fragment queries must finish before overwriting shared storage.
    scene_query_sync(cb, build | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT |
        VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT, write | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
        VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | build, VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT | read | write);
    vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_COMPUTE, srq.mesh);
    vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_COMPUTE, srq.mesh_layout, 0, 1, &ds, 0, NULL);
    vkCmdPushConstants(cb, srq.mesh_layout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(float)*4, projection);
    vkCmdDispatch(cb, SRQ_X/8, SRQ_Y/8, 1);
    scene_query_sync(cb, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_SHADER_WRITE_BIT,
                     build, VK_ACCESS_SHADER_READ_BIT | read);
    const VkAccelerationStructureBuildRangeInfoKHR *range = &srq.bottom.range;
    srq.build(cb, 1, &srq.bottom.build, &range);
    // Same scratch allocation for both builds.
    scene_query_sync(cb, build, write, build, read | write);
    range = &srq.top.range;
    srq.build(cb, 1, &srq.top.build, &range);
    scene_query_sync(cb, build, write, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, read);
}
