/*
 * Geforce NV2A PGRAPH Vulkan Renderer
 *
 * Copyright (c) 2024-2025 Matt Borgerson
 *
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation; either
 * version 2 of the License, or (at your option) any later version.
 *
 * This library is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Lesser General Public License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public
 * License along with this library; if not, see <http://www.gnu.org/licenses/>.
 */

#include "renderer.h"
#include "hw/xbox/nv2a/pgraph/glsl/motion.h"
#include "hw/xbox/nv2a/pgraph/spv/display.h"
#include "hw/xbox/nv2a/pgraph/swizzle.h"
#include "ui/libretro-crosshair.h"
#include <math.h>

/* On the device the libretro core shares with its frontend, the display image
 * is a plain image: it is not exported to GL or to a second device */
static inline bool on_frontend_device(void)
{
    return xemu_libretro_vk.active;
}

static uint8_t *convert_texture_data__CR8YB8CB8YA8(uint8_t *data_out,
                                                   const uint8_t *data_in,
                                                   unsigned int width,
                                                   unsigned int height,
                                                   unsigned int pitch)
{
    for (unsigned y = 0; y < height; y++) {
        pgraph_yuv422_to_rgba(data_out + (size_t)y * width * 4,
                             data_in + (size_t)y * pitch, width, false);
    }
    return data_out;
}

static float pvideo_calculate_scale(unsigned int din_dout,
                                    unsigned int output_size)
{
    float calculated_in = din_dout * (output_size - 1);
    calculated_in = floorf(calculated_in / (1 << 20) + 0.5f);
    return (calculated_in + 1.0f) / output_size;
}

static void destroy_pvideo_image(PGRAPHState *pg)
{
    PGRAPHVkState *r = pg->vk_renderer_state;
    PGRAPHVkDisplayState *d = &r->display;

    if (d->pvideo.sampler != VK_NULL_HANDLE) {
        vkDestroySampler(r->device, d->pvideo.sampler, NULL);
        d->pvideo.sampler = VK_NULL_HANDLE;
    }

    memset(d->pvideo.convert.output, 0, sizeof(d->pvideo.convert.output));
    if (d->pvideo.image_view != VK_NULL_HANDLE) {
        vkDestroyImageView(r->device, d->pvideo.image_view, NULL);
        d->pvideo.image_view = VK_NULL_HANDLE;
    }

    if (d->pvideo.image != VK_NULL_HANDLE) {
        xemu_vk_destroy_image(r->allocator, d->pvideo.image, d->pvideo.allocation);
        d->pvideo.image = VK_NULL_HANDLE;
        d->pvideo.allocation = VK_NULL_HANDLE;
    }
}

/* Transfer ownership to fence-based retirement; the replacement can be
 * allocated and uploaded while the old image is still being consumed. */
static void retire_pvideo_image(PGRAPHVkState *r)
{
    PGRAPHVkDisplayState *d = &r->display;
    /* Uploads and display reads may still refer to the old image.
     * Retire it without draining GPU work on the CPU. */
    struct XemuVkTrashEntry old = {
        .image_view = d->pvideo.image_view,
        .image = d->pvideo.image,
        .allocation = d->pvideo.allocation,
        .image_ci = d->pvideo.image_ci,
        .pool_ok = true,
        .pool_view = true,
        .aux_after = r->aux_submitted,
    };
    pgraph_vk_trash_push(r, &old);
    d->pvideo.image_view = VK_NULL_HANDLE;
    d->pvideo.image = VK_NULL_HANDLE;
    d->pvideo.allocation = VK_NULL_HANDLE;
    memset(d->pvideo.convert.output, 0, sizeof(d->pvideo.convert.output));
}

/* Reused allocations have fresh-image semantics: upload every pixel and
 * transition from UNDEFINED, never preserve a previous video's contents. */
static void acquire_pvideo_image(PGRAPHVkState *r, const VkImageCreateInfo *ci)
{
    PGRAPHVkDisplayState *d = &r->display;
    d->pvideo.image_ci = *ci;
    if (!pgraph_vk_image_pool_get_with_view(r, ci, &d->pvideo.image,
                                &d->pvideo.allocation, &d->pvideo.image_view)) {
        XemuVkMemoryRequest alloc_create_info = {
            .host = false,
        };
        VK_CHECK(xemu_vk_create_image(r->allocator, ci,
                               &alloc_create_info, &d->pvideo.image,
                               &d->pvideo.allocation));
    }
}

static void create_pvideo_sampler(PGRAPHState *pg)
{
    PGRAPHVkState *r = pg->vk_renderer_state;
    PGRAPHVkDisplayState *d = &r->display;
    /* Sampling state is independent of image dimensions. */
    if (d->pvideo.sampler == VK_NULL_HANDLE) {
        VkSamplerCreateInfo sampler_create_info = {
            .sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO,
            .magFilter = VK_FILTER_LINEAR,
            .minFilter = VK_FILTER_NEAREST,
            .addressModeU = VK_SAMPLER_ADDRESS_MODE_REPEAT,
            .addressModeV = VK_SAMPLER_ADDRESS_MODE_REPEAT,
            .addressModeW = VK_SAMPLER_ADDRESS_MODE_REPEAT,
            .borderColor = VK_BORDER_COLOR_INT_OPAQUE_WHITE,
            .mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST,
        };
        VK_CHECK(vkCreateSampler(r->device, &sampler_create_info, NULL,
                                 &d->pvideo.sampler));
    }
}

static bool create_pvideo_image(PGRAPHState *pg, int width, int height)
{
    PGRAPHVkState *r = pg->vk_renderer_state;
    PGRAPHVkDisplayState *d = &r->display;

    if (d->pvideo.image != VK_NULL_HANDLE && d->pvideo.width == width &&
        d->pvideo.height == height) {
        return false;
    }
    if (d->pvideo.image != VK_NULL_HANDLE) {
        retire_pvideo_image(r);
    }

    VkImageCreateInfo image_create_info = {
        .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
        .imageType = VK_IMAGE_TYPE_2D,
        .extent.width = width,
        .extent.height = height,
        .extent.depth = 1,
        .mipLevels = 1,
        .arrayLayers = 1,
        .format = VK_FORMAT_R8G8B8A8_UNORM,
        .tiling = VK_IMAGE_TILING_OPTIMAL,
        .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED,
        .usage = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT |
                 (d->pvideo.storage ? VK_IMAGE_USAGE_STORAGE_BIT : 0),
        .samples = VK_SAMPLE_COUNT_1_BIT,
        .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
        .flags = 0,
    };
    acquire_pvideo_image(r, &image_create_info);

    if (d->pvideo.image_view == VK_NULL_HANDLE) {
        VkImageViewCreateInfo image_view_create_info = {
            .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
            .image = d->pvideo.image,
            .viewType = VK_IMAGE_VIEW_TYPE_2D,
            .format = VK_FORMAT_R8G8B8A8_UNORM,
            .subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
            .subresourceRange.baseMipLevel = 0,
            .subresourceRange.levelCount = image_create_info.mipLevels,
            .subresourceRange.baseArrayLayer = 0,
            .subresourceRange.layerCount = image_create_info.arrayLayers,
        };
        VK_CHECK(vkCreateImageView(r->device, &image_view_create_info, NULL,
                                   &d->pvideo.image_view));
    }
    d->pvideo.seq = ++r->texture_binding_seq;
    d->pvideo.width = width;
    d->pvideo.height = height;
    return true;
}

void pgraph_vk_mark_pvideo_source_dirty(NV2AState *d, hwaddr addr, hwaddr size)
{
    PGRAPHVkDisplayState *disp = &d->pgraph.vk_renderer_state->display;
    if (!disp->pvideo.upload_valid || !size) {
        return;
    }
    hwaddr begin = disp->pvideo.upload_addr;
    hwaddr span = (hwaddr)(disp->pvideo.upload_height - 1) *
                  disp->pvideo.upload_pitch +
                  ((hwaddr)disp->pvideo.upload_width + 1) / 2 * 4;
    hwaddr end = begin + span;
    if (addr >= end) {
        return;
    }
    hwaddr lo = MAX(addr, begin);
    hwaddr prefix = lo - addr;
    if (size > prefix) {
        memory_region_set_client_dirty(d->vram, lo,
            MIN(size - prefix, end - lo), DIRTY_MEMORY_NV2A_PVIDEO);
    }
}

/* Independent of texture/VGA consumers: they must not consume our dirty bit.
 * Clear before reading RAM so a write during conversion survives for next time. */
static bool pvideo_upload_required(NV2AState *d, const PvideoState *state,
                                   bool created)
{
    PGRAPHVkDisplayState *disp = &d->pgraph.vk_renderer_state->display;
    hwaddr ram_size = memory_region_size(d->vram);
    if (state->in_width <= 0 || state->in_height <= 0 || state->pitch <= 0 ||
        state->base > ram_size || state->offset > ram_size - state->base) {
        return true;
    }
    hwaddr addr = state->base + state->offset;
    /* The last odd pixel still consumes both chroma bytes of its pair. */
    hwaddr row_bytes = ((hwaddr)state->in_width + 1) / 2 * 4;
    hwaddr span = (hwaddr)(state->in_height - 1) * state->pitch + row_bytes;
    if (span > ram_size - addr) {
        return true;
    }
    bool dirty = memory_region_test_and_clear_dirty(
        d->vram, addr, span, DIRTY_MEMORY_NV2A_PVIDEO);
    return created || !disp->pvideo.upload_valid ||
           disp->pvideo.upload_addr != addr ||
           disp->pvideo.upload_width != state->in_width ||
           disp->pvideo.upload_height != state->in_height ||
           disp->pvideo.upload_pitch != state->pitch ||
           disp->pvideo.upload_format != state->format || dirty;
}

static void upload_pvideo_image(PGRAPHState *pg, PvideoState state)
{
    NV2AState *d = container_of(pg, NV2AState, pgraph);
    PGRAPHVkState *r = pg->vk_renderer_state;
    PGRAPHVkDisplayState *disp = &r->display;

    bool created = create_pvideo_image(pg, state.in_width, state.in_height);

    if (!pvideo_upload_required(d, &state, created)) {
        return;
    }

    // FIXME: Merge with display renderer command buffer

    VkCommandBuffer cmd = pgraph_vk_begin_single_time_commands(pg);

    if (pgraph_vk_pvideo_convert(pg, cmd,
        d->vram_ptr + state.base + state.offset, state.in_width,
        state.in_height, state.pitch, created)) {
        /* Compute wrote the existing image directly; no conversion buffer
         * or buffer-to-image copy. Preserve the original native sampler. */
        pgraph_vk_end_single_time_commands_async(pg, cmd);
        goto uploaded;
    }
    /* Storage-image/range limits retain the original CPU upload path. */
    uint8_t *staged;
    size_t staged_size = (size_t)state.in_width * state.in_height * 4;
    VkDeviceSize staged_offset = pgraph_vk_staging_alloc(pg, staged_size, 16, &staged);
    convert_texture_data__CR8YB8CB8YA8(staged,
        d->vram_ptr + state.base + state.offset,
        state.in_width, state.in_height, state.pitch);
    pgraph_vk_staging_flush(pg, staged_offset, staged_size);

    /* Host staging writes become visible at the auxiliary queue submission. */

    pgraph_vk_transition_image_layout(
        pg, cmd, disp->pvideo.image, VK_FORMAT_R8G8B8A8_UNORM,
        created ? VK_IMAGE_LAYOUT_UNDEFINED : VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
        VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);

    VkBufferImageCopy region = {
        .bufferOffset = staged_offset,
        .bufferRowLength = 0,
        .bufferImageHeight = 0,
        .imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
        .imageSubresource.mipLevel = 0,
        .imageSubresource.baseArrayLayer = 0,
        .imageSubresource.layerCount = 1,
        .imageOffset = (VkOffset3D){ 0, 0, 0 },
        .imageExtent = (VkExtent3D){ state.in_width, state.in_height, 1 },
    };
    vkCmdCopyBufferToImage(cmd, r->storage_buffers[BUFFER_STAGING_SRC].buffer,
                           disp->pvideo.image,
                           VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);

    pgraph_vk_transition_image_layout(pg, cmd, disp->pvideo.image,
                                      VK_FORMAT_R8G8B8A8_UNORM,
                                      VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                                      VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    /* Upload only: the following display submission consumes it in queue
     * order; the aux fence protects staging reuse without a CPU drain. */
    pgraph_vk_end_single_time_commands_async(pg, cmd);
uploaded:
    disp->pvideo.upload_addr = state.base + state.offset;
    disp->pvideo.upload_pitch = state.pitch;
    disp->pvideo.upload_format = state.format;
    disp->pvideo.upload_width = state.in_width;
    disp->pvideo.upload_height = state.in_height;
    disp->pvideo.upload_valid = true;
}

static void create_descriptor_pool(PGRAPHState *pg)
{
    PGRAPHVkState *r = pg->vk_renderer_state;

    VkDescriptorPoolSize pool_sizes[] = {
        { VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 2 * PGRAPH_VK_DISPLAY_SETS },
        { VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, PGRAPH_GAMMA_SLOTS },
    };

    VkDescriptorPoolCreateInfo pool_info = {
        .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
        .poolSizeCount = ARRAY_SIZE(pool_sizes),
        .pPoolSizes = pool_sizes,
        .maxSets = PGRAPH_VK_DISPLAY_SETS + PGRAPH_GAMMA_SLOTS,
        .flags = VK_DESCRIPTOR_POOL_CREATE_FREE_DESCRIPTOR_SET_BIT,
    };
    VK_CHECK(vkCreateDescriptorPool(r->device, &pool_info, NULL,
                                    &r->display.descriptor_pool));
}

static void destroy_descriptor_pool(PGRAPHState *pg)
{
    PGRAPHVkState *r = pg->vk_renderer_state;

    vkDestroyDescriptorPool(r->device, r->display.descriptor_pool, NULL);
    r->display.descriptor_pool = VK_NULL_HANDLE;
}

static void create_descriptor_set_layout(PGRAPHState *pg)
{
    PGRAPHVkState *r = pg->vk_renderer_state;

    VkDescriptorSetLayoutBinding bindings[2];

    for (int i = 0; i < ARRAY_SIZE(bindings); i++) {
        bindings[i] = (VkDescriptorSetLayoutBinding){
            .binding = i,
            .descriptorCount = 1,
            .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
            .stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT,
        };
    }
    VkDescriptorSetLayoutCreateInfo layout_info = {
        .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
        .bindingCount = ARRAY_SIZE(bindings),
        .pBindings = bindings,
    };
    VK_CHECK(vkCreateDescriptorSetLayout(r->device, &layout_info, NULL,
                                         &r->display.descriptor_set_layout));
    VkDescriptorSetLayoutBinding gamma = {
        .binding = 0, .descriptorCount = 1,
        .descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,
        .stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT,
    };
    layout_info.bindingCount = 1;
    layout_info.pBindings = &gamma;
    VK_CHECK(vkCreateDescriptorSetLayout(r->device, &layout_info, NULL,
                                        &r->display.gamma_set_layout));
}

static void destroy_descriptor_set_layout(PGRAPHState *pg)
{
    PGRAPHVkState *r = pg->vk_renderer_state;

    vkDestroyDescriptorSetLayout(r->device, r->display.descriptor_set_layout,
                                 NULL);
    r->display.descriptor_set_layout = VK_NULL_HANDLE;
    vkDestroyDescriptorSetLayout(r->device, r->display.gamma_set_layout, NULL);
    r->display.gamma_set_layout = VK_NULL_HANDLE;
}

static void create_descriptor_sets(PGRAPHState *pg)
{
    PGRAPHVkState *r = pg->vk_renderer_state;

    VkDescriptorSetLayout layouts[PGRAPH_VK_DISPLAY_SETS];
    for (int i = 0; i < PGRAPH_VK_DISPLAY_SETS; i++) {
        layouts[i] = r->display.descriptor_set_layout;
    }

    VkDescriptorSetAllocateInfo alloc_info = {
        .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
        .descriptorPool = r->display.descriptor_pool,
        .descriptorSetCount = PGRAPH_VK_DISPLAY_SETS,
        .pSetLayouts = layouts,
    };
    VK_CHECK(vkAllocateDescriptorSets(r->device, &alloc_info,
                                      r->display.descriptor_sets));
    VkDescriptorSetLayout gamma_layouts[PGRAPH_GAMMA_SLOTS];
    VkDescriptorBufferInfo gamma_buffers[PGRAPH_GAMMA_SLOTS];
    VkWriteDescriptorSet gamma_writes[PGRAPH_GAMMA_SLOTS];
    for (unsigned i = 0; i < PGRAPH_GAMMA_SLOTS; i++) {
        gamma_layouts[i] = r->display.gamma_set_layout;
    }
    alloc_info.descriptorSetCount = PGRAPH_GAMMA_SLOTS;
    alloc_info.pSetLayouts = gamma_layouts;
    VK_CHECK(vkAllocateDescriptorSets(r->device, &alloc_info, r->display.gamma_sets));
    size_t stride = pgraph_gamma_stride(
        r->device_props.limits.minUniformBufferOffsetAlignment,
        r->device_props.limits.nonCoherentAtomSize);
    for (unsigned i = 0; i < PGRAPH_GAMMA_SLOTS; i++) {
        gamma_buffers[i] = (VkDescriptorBufferInfo){
            r->storage_buffers[BUFFER_DISPLAY_GAMMA].buffer,
            i * stride, sizeof(r->display.gamma.ramp),
        };
        gamma_writes[i] = (VkWriteDescriptorSet){
            .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
            .dstSet = r->display.gamma_sets[i], .dstBinding = 0,
            .descriptorCount = 1, .descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,
            .pBufferInfo = &gamma_buffers[i],
        };
    }
    vkUpdateDescriptorSets(r->device, PGRAPH_GAMMA_SLOTS, gamma_writes, 0, NULL);
    r->display.descriptor_index = 0;
}

static void create_render_pass(PGRAPHState *pg)
{
    PGRAPHVkState *r = pg->vk_renderer_state;

    VkAttachmentDescription attachment;

    VkAttachmentReference color_reference;
    attachment = (VkAttachmentDescription){
        .format = VK_FORMAT_R8G8B8A8_UNORM,
        .samples = VK_SAMPLE_COUNT_1_BIT,
        .loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE,
        .storeOp = VK_ATTACHMENT_STORE_OP_STORE,
        .stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE,
        .stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE,
        .initialLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
        .finalLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
    };
    color_reference = (VkAttachmentReference){
        0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL
    };

    VkSubpassDependency dependency = {
        .srcSubpass = VK_SUBPASS_EXTERNAL,
    };

    dependency.srcStageMask |=
        VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    dependency.dstStageMask |=
        VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    dependency.dstAccessMask |= VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;

    VkSubpassDescription subpass = {
        .pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS,
        .colorAttachmentCount = 1,
        .pColorAttachments = &color_reference,
    };

    VkRenderPassCreateInfo renderpass_create_info = {
        .sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO,
        .attachmentCount = 1,
        .pAttachments = &attachment,
        .subpassCount = 1,
        .pSubpasses = &subpass,
        .dependencyCount = 1,
        .pDependencies = &dependency,
    };
    VK_CHECK(vkCreateRenderPass(r->device, &renderpass_create_info, NULL,
                                &r->display.render_pass));
}

static void destroy_render_pass(PGRAPHState *pg)
{
    PGRAPHVkState *r = pg->vk_renderer_state;
    vkDestroyRenderPass(r->device, r->display.render_pass, NULL);
    r->display.render_pass = VK_NULL_HANDLE;
}

static void create_display_pipeline(PGRAPHState *pg)
{
    PGRAPHVkState *r = pg->vk_renderer_state;

    SpvDisplayShader byte_shader = pgraph_spv_display(true, pgraph_vk_spirv_1_6);
    SpvDisplayShader native_shader = pgraph_spv_display(false, pgraph_vk_spirv_1_6);
    r->display.display_frag = pgraph_vk_create_static_shader_module(
        r, byte_shader.module.words, byte_shader.module.num_words,
        byte_shader.push_constants, byte_shader.num_push_constants,
        byte_shader.push_constant_size);
    r->display.native_frag = pgraph_vk_create_static_shader_module(
        r, native_shader.module.words, native_shader.module.num_words,
        native_shader.push_constants, native_shader.num_push_constants,
        native_shader.push_constant_size);

    VkPipelineShaderStageCreateInfo shader_stages[] = {
        (VkPipelineShaderStageCreateInfo){
            .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
            .stage = VK_SHADER_STAGE_VERTEX_BIT,
            .module = r->quad_vert_module,
            .pName = "main",
        },
        (VkPipelineShaderStageCreateInfo){
            .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
            .stage = VK_SHADER_STAGE_FRAGMENT_BIT,
            .module = r->display.native_frag->module,
            .pName = "main",
        },
     };

    VkPipelineVertexInputStateCreateInfo vertex_input = {
        .sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO,
    };

    VkPipelineInputAssemblyStateCreateInfo input_assembly = {
        .sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO,
        .topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST,
        .primitiveRestartEnable = VK_FALSE,
    };

    VkPipelineViewportStateCreateInfo viewport_state = {
        .sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO,
        .viewportCount = 1,
        .scissorCount = 1,
    };

    VkPipelineRasterizationStateCreateInfo rasterizer = {
        .sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO,
        .depthClampEnable = VK_FALSE,
        .rasterizerDiscardEnable = VK_FALSE,
        .polygonMode = VK_POLYGON_MODE_FILL,
        .lineWidth = 1.0f,
        .cullMode = VK_CULL_MODE_BACK_BIT,
        .frontFace = VK_FRONT_FACE_CLOCKWISE,
        .depthBiasEnable = VK_FALSE,
    };

    VkPipelineMultisampleStateCreateInfo multisampling = {
        .sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO,
        .sampleShadingEnable = VK_FALSE,
        .rasterizationSamples = VK_SAMPLE_COUNT_1_BIT,
    };

    VkPipelineDepthStencilStateCreateInfo depth_stencil = {
        .sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO,
        .depthTestEnable = VK_FALSE,
        .depthCompareOp = VK_COMPARE_OP_ALWAYS,
        .depthBoundsTestEnable = VK_FALSE,
    };

    VkPipelineColorBlendAttachmentState color_blend_attachment = {
        .colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
                          VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT,
        .blendEnable = VK_FALSE,
    };

    VkPipelineColorBlendStateCreateInfo color_blending = {
        .sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO,
        .logicOpEnable = VK_FALSE,
        .logicOp = VK_LOGIC_OP_COPY,
        .attachmentCount = 1,
        .pAttachments = &color_blend_attachment,
    };

    VkDynamicState dynamic_states[] = { VK_DYNAMIC_STATE_VIEWPORT,
                                        VK_DYNAMIC_STATE_SCISSOR };
    VkPipelineDynamicStateCreateInfo dynamic_state = {
        .sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO,
        .dynamicStateCount = 2,
        .pDynamicStates = dynamic_states,
    };

    assert(r->display.display_frag->push_constants.total_size <=
           r->device_props.limits.maxPushConstantsSize);
    VkPushConstantRange push_constant_range = {
        .stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT,
        .offset = 0,
        .size = r->display.display_frag->push_constants.total_size,
    };

    VkDescriptorSetLayout set_layouts[] = {
        r->display.descriptor_set_layout, r->display.gamma_set_layout,
    };
    VkPipelineLayoutCreateInfo pipeline_layout_info = {
        .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
        .setLayoutCount = ARRAY_SIZE(set_layouts),
        .pSetLayouts = set_layouts,
        .pushConstantRangeCount = 1,
        .pPushConstantRanges = &push_constant_range,
    };
    VK_CHECK(vkCreatePipelineLayout(r->device, &pipeline_layout_info, NULL,
                                    &r->display.pipeline_layout));

    VkGraphicsPipelineCreateInfo pipeline_info = {
        .sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO,
        .stageCount = ARRAY_SIZE(shader_stages),
        .pStages = shader_stages,
        .pVertexInputState = &vertex_input,
        .pInputAssemblyState = &input_assembly,
        .pViewportState = &viewport_state,
        .pRasterizationState = &rasterizer,
        .pMultisampleState = &multisampling,
        .pDepthStencilState = r->zeta_binding ? &depth_stencil : NULL,
        .pColorBlendState = &color_blending,
        .pDynamicState = &dynamic_state,
        .layout = r->display.pipeline_layout,
        .renderPass = r->display.render_pass,
        .subpass = 0,
        .basePipelineHandle = VK_NULL_HANDLE,
    };
    VK_CHECK(vkCreateGraphicsPipelines(r->device, r->vk_pipeline_cache, 1,
                                       &pipeline_info, NULL,
                                       &r->display.pipeline));
    /* The ordinary pipeline has no byte addressing/conversion/discard work. */
    shader_stages[1].module = r->display.display_frag->module;
    VK_CHECK(vkCreateGraphicsPipelines(r->device, r->vk_pipeline_cache, 1,
        &pipeline_info, NULL, &r->display.byte_pipeline));
}

static void destroy_display_pipeline(PGRAPHState *pg)
{
    PGRAPHVkState *r = pg->vk_renderer_state;

    vkDestroyPipeline(r->device, r->display.pipeline, NULL);
    r->display.pipeline = VK_NULL_HANDLE;
    vkDestroyPipeline(r->device, r->display.byte_pipeline, NULL);
    r->display.byte_pipeline = VK_NULL_HANDLE;

    vkDestroyPipelineLayout(r->device, r->display.pipeline_layout, NULL);
    r->display.pipeline_layout = VK_NULL_HANDLE;

    pgraph_vk_destroy_shader_module(r, r->display.display_frag);
    r->display.display_frag = NULL;
    pgraph_vk_destroy_shader_module(r, r->display.native_frag);
    r->display.native_frag = NULL;
}

static void create_frame_buffer(PGRAPHState *pg)
{
    PGRAPHVkState *r = pg->vk_renderer_state;

    VkFramebufferCreateInfo create_info = {
        .sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO,
        .renderPass = r->display.render_pass,
        .attachmentCount = 1,
        .pAttachments = &r->display.image_view,
        .width = r->display.width,
        .height = r->display.height,
        .layers = 1,
    };
    VK_CHECK(vkCreateFramebuffer(r->device, &create_info, NULL,
                                 &r->display.framebuffer));
}

static void destroy_frame_buffer(PGRAPHState *pg)
{
    PGRAPHVkState *r = pg->vk_renderer_state;
    vkDestroyFramebuffer(r->device, r->display.framebuffer, NULL);
    r->display.framebuffer = NULL;
}

static void destroy_current_display_image(PGRAPHState *pg)
{
    PGRAPHVkState *r = pg->vk_renderer_state;
    PGRAPHVkDisplayState *d = &r->display;

    if (d->image == VK_NULL_HANDLE) {
        return;
    }

    destroy_frame_buffer(pg);

#if HAVE_EXTERNAL_MEMORY
    if (!on_frontend_device()) {
    glDeleteTextures(1, &d->gl_texture_id);
    d->gl_texture_id = 0;

    glDeleteMemoryObjectsEXT(1, &d->gl_memory_obj);
    d->gl_memory_obj = 0;

#ifdef WIN32
    CloseHandle(d->handle);
    d->handle = 0;
#else
    // Not taken by the frontend: nobody else will close it.
    if (d->frontend_fd_plus1) {
        close(d->frontend_fd_plus1 - 1);
        d->frontend_fd_plus1 = 0;
    }
#endif
    }
#endif

    vkDestroyImageView(r->device, d->image_view, NULL);
    d->image_view = VK_NULL_HANDLE;

    vkDestroyImage(r->device, d->image, NULL);
    d->image = VK_NULL_HANDLE;

    vkFreeMemory(r->device, d->memory, NULL);
    d->memory = VK_NULL_HANDLE;

    d->draw_time = 0;
}

// FIXME: We may need to use two images. One for actually rendering display,
// and another for GL in the correct tiling mode

static void create_display_image(PGRAPHState *pg, int width, int height)
{
    PGRAPHVkState *r = pg->vk_renderer_state;
    PGRAPHVkDisplayState *d = &r->display;

    if (r->display.image != VK_NULL_HANDLE) {
        destroy_current_display_image(pg);
    }

    const GLint gl_internal_format = GL_RGBA8;
    bool use_optimal_tiling = true;

#if HAVE_EXTERNAL_MEMORY
    if (!on_frontend_device()) {
    GLint num_tiling_types;
    glGetInternalformativ(GL_TEXTURE_2D, gl_internal_format,
                          GL_NUM_TILING_TYPES_EXT, 1, &num_tiling_types);
    // XXX: Apparently on AMD GL_OPTIMAL_TILING_EXT is reported to be
    // supported, but doesn't work? On nVidia, GL_LINEAR_TILING_EXT may not
    // be supported so we must use optimal. Default to optimal unless
    // linear is explicitly specified...
    GLint tiling_types[num_tiling_types];
    glGetInternalformativ(GL_TEXTURE_2D, gl_internal_format,
                          GL_TILING_TYPES_EXT, num_tiling_types, tiling_types);
    for (int i = 0; i < num_tiling_types; i++) {
        if (tiling_types[i] == GL_LINEAR_TILING_EXT) {
            use_optimal_tiling = false;
            break;
        }
    }
    }
#endif

    // Create image
    VkImageCreateInfo image_create_info = {
        .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
        .flags = VK_IMAGE_CREATE_MUTABLE_FORMAT_BIT,
        .imageType = VK_IMAGE_TYPE_2D,
        .extent.width = width,
        .extent.height = height,
        .extent.depth = 1,
        .mipLevels = 1,
        .arrayLayers = 1,
        .format = VK_FORMAT_R8G8B8A8_UNORM,
        .tiling = use_optimal_tiling ? VK_IMAGE_TILING_OPTIMAL : VK_IMAGE_TILING_LINEAR,
        .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED,
        .usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT,
        .samples = VK_SAMPLE_COUNT_1_BIT,
        .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
    };

    VkExternalMemoryImageCreateInfo external_memory_image_create_info = {
        .sType = VK_STRUCTURE_TYPE_EXTERNAL_MEMORY_IMAGE_CREATE_INFO,
#ifdef WIN32
        .handleTypes = VK_EXTERNAL_MEMORY_HANDLE_TYPE_OPAQUE_WIN32_BIT,
#else
        .handleTypes = VK_EXTERNAL_MEMORY_HANDLE_TYPE_OPAQUE_FD_BIT_KHR,
#endif
    };
    if (!on_frontend_device()) {
        image_create_info.pNext = &external_memory_image_create_info;
    }

    VK_CHECK(vkCreateImage(r->device, &image_create_info, NULL, &d->image));

    // Allocate and bind image memory
    VkMemoryRequirements memory_requirements;
    vkGetImageMemoryRequirements(r->device, d->image, &memory_requirements);

    VkMemoryAllocateInfo alloc_info = {
        .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
        .allocationSize = memory_requirements.size,
        .memoryTypeIndex =
            pgraph_vk_get_memory_type(pg, memory_requirements.memoryTypeBits,
                                      VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT),
    };

    VkExportMemoryAllocateInfo export_memory_alloc_info = {
        .sType = VK_STRUCTURE_TYPE_EXPORT_MEMORY_ALLOCATE_INFO,
        .handleTypes =
#ifdef WIN32
            VK_EXTERNAL_MEMORY_HANDLE_TYPE_OPAQUE_WIN32_BIT_KHR
#else
            VK_EXTERNAL_MEMORY_HANDLE_TYPE_OPAQUE_FD_BIT
#endif
            ,
    };
    if (!on_frontend_device()) {
        alloc_info.pNext = &export_memory_alloc_info;
    }

    VK_CHECK(vkAllocateMemory(r->device, &alloc_info, NULL, &d->memory));
    VK_CHECK(vkBindImageMemory(r->device, d->image, d->memory, 0));

    // Create Image View
    VkImageViewCreateInfo image_view_create_info = {
        .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
        .image = d->image,
        .viewType = VK_IMAGE_VIEW_TYPE_2D,
        .format = image_create_info.format,
        .subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
        .subresourceRange.levelCount = 1,
        .subresourceRange.layerCount = 1,
    };
    VK_CHECK(vkCreateImageView(r->device, &image_view_create_info, NULL,
                               &d->image_view));

#if HAVE_EXTERNAL_MEMORY
    if (!on_frontend_device()) {

#ifdef WIN32

    VkMemoryGetWin32HandleInfoKHR handle_info = {
        .sType = VK_STRUCTURE_TYPE_MEMORY_GET_WIN32_HANDLE_INFO_KHR,
        .memory = d->memory,
        .handleType = VK_EXTERNAL_MEMORY_HANDLE_TYPE_OPAQUE_WIN32_BIT_KHR
    };
    VK_CHECK(vkGetMemoryWin32HandleKHR(r->device, &handle_info, &d->handle));

    glCreateMemoryObjectsEXT(1, &d->gl_memory_obj);
    glImportMemoryWin32HandleEXT(d->gl_memory_obj, memory_requirements.size, GL_HANDLE_TYPE_OPAQUE_WIN32_EXT, d->handle);
    assert(glGetError() == GL_NO_ERROR);

#else

    VkMemoryGetFdInfoKHR fd_info = {
        .sType = VK_STRUCTURE_TYPE_MEMORY_GET_FD_INFO_KHR,
        .memory = d->memory,
        .handleType = VK_EXTERNAL_MEMORY_HANDLE_TYPE_OPAQUE_FD_BIT,
    };
    VK_CHECK(vkGetMemoryFdKHR(r->device, &fd_info, &d->fd));

    glCreateMemoryObjectsEXT(1, &d->gl_memory_obj);
    glImportMemoryFdEXT(d->gl_memory_obj, memory_requirements.size,
                        GL_HANDLE_TYPE_OPAQUE_FD_EXT, d->fd);
    assert(glIsMemoryObjectEXT(d->gl_memory_obj));
    assert(glGetError() == GL_NO_ERROR);

    int frontend_fd = -1;
    VK_CHECK(vkGetMemoryFdKHR(r->device, &fd_info, &frontend_fd));
    if (d->frontend_fd_plus1) {
        close(d->frontend_fd_plus1 - 1);
    }
    d->frontend_fd_plus1 = frontend_fd + 1;

#endif // WIN32

    glGenTextures(1, &d->gl_texture_id);
    glBindTexture(GL_TEXTURE_2D, d->gl_texture_id);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_TILING_EXT,
                    use_optimal_tiling ? GL_OPTIMAL_TILING_EXT :
                                         GL_LINEAR_TILING_EXT);
    glTexStorageMem2DEXT(GL_TEXTURE_2D, 1, gl_internal_format,
                         image_create_info.extent.width,
                         image_create_info.extent.height, d->gl_memory_obj, 0);
    assert(glGetError() == GL_NO_ERROR);

    }
#endif // HAVE_EXTERNAL_MEMORY

    d->width = image_create_info.extent.width;
    d->height = image_create_info.extent.height;

    create_frame_buffer(pg);
}

static void update_descriptor_set(PGRAPHState *pg, SurfaceBinding *surface)
{
    PGRAPHVkState *r = pg->vk_renderer_state;

    VkDescriptorImageInfo image_infos[2];
    VkWriteDescriptorSet descriptor_writes[2];

    // Display surface
    image_infos[0] = (VkDescriptorImageInfo){
        .imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
        .imageView = surface->image_view,
        .sampler = r->display.sampler,
    };
    descriptor_writes[0] = (VkWriteDescriptorSet){
        .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
        .dstSet = r->display.descriptor_sets[r->display.descriptor_index],
        .dstBinding = 0,
        .dstArrayElement = 0,
        .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
        .descriptorCount = 1,
        .pImageInfo = &image_infos[0],
    };

    // FIXME: PVIDEO Overlay
    if (r->display.pvideo.state.enabled) {
        assert(r->display.pvideo.image_view != VK_NULL_HANDLE);
        assert(r->display.pvideo.sampler != VK_NULL_HANDLE);
        image_infos[1] = (VkDescriptorImageInfo){
            .imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
            .imageView = r->display.pvideo.image_view,
            .sampler = r->display.pvideo.sampler,
        };
    } else {
        image_infos[1] = (VkDescriptorImageInfo){
            .imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
            .imageView = r->dummy_texture.image_view,
            .sampler = r->dummy_texture.sampler,
        };
    }
    descriptor_writes[1] = (VkWriteDescriptorSet){
        .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
        .dstSet = r->display.descriptor_sets[r->display.descriptor_index],
        .dstBinding = 1,
        .dstArrayElement = 0,
        .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
        .descriptorCount = 1,
        .pImageInfo = &image_infos[1],
    };

    PGRAPHVkDisplayState *disp = &r->display;
    unsigned index = disp->descriptor_index;
    uint64_t video_seq = disp->pvideo.state.enabled ? disp->pvideo.seq : 0;
    if (disp->descriptor_keys[index].source == image_infos[0].imageView &&
        disp->descriptor_keys[index].source_seq == surface->image_seq &&
        disp->descriptor_keys[index].video == image_infos[1].imageView &&
        disp->descriptor_keys[index].video_seq == video_seq) {
        return;
    }
    vkUpdateDescriptorSets(r->device, ARRAY_SIZE(descriptor_writes),
                           descriptor_writes, 0, NULL);
    disp->descriptor_keys[index].source = image_infos[0].imageView;
    disp->descriptor_keys[index].source_seq = surface->image_seq;
    disp->descriptor_keys[index].video = image_infos[1].imageView;
    disp->descriptor_keys[index].video_seq = video_seq;
}

static PvideoState get_pvideo_state(PGRAPHState *pg)
{
    NV2AState *d = container_of(pg, NV2AState, pgraph);
    PvideoState state;

    // FIXME: This check against PVIDEO_SIZE_IN does not match HW behavior.
    // Many games seem to pass this value when initializing or tearing down
    // PVIDEO. On its own, this generally does not result in the overlay being
    // hidden, however there are certain games (e.g., Ultimate Beach Soccer)
    // that use an unknown mechanism to hide the overlay without explicitly
    // stopping it.
    // Since the value seems to be set to 0xFFFFFFFF only in cases where the
    // content is not valid, it is probably good enough to treat it as an
    // implicit stop.
    state.enabled = (d->pvideo.regs[NV_PVIDEO_BUFFER] & NV_PVIDEO_BUFFER_0_USE)
        && d->pvideo.regs[NV_PVIDEO_SIZE_IN] != 0xFFFFFFFF;
    if (!state.enabled) {
        return state;
    }

    state.base = d->pvideo.regs[NV_PVIDEO_BASE];
    state.limit = d->pvideo.regs[NV_PVIDEO_LIMIT];
    state.offset = d->pvideo.regs[NV_PVIDEO_OFFSET];

    state.pitch =
        GET_MASK(d->pvideo.regs[NV_PVIDEO_FORMAT], NV_PVIDEO_FORMAT_PITCH);
    state.format =
        GET_MASK(d->pvideo.regs[NV_PVIDEO_FORMAT], NV_PVIDEO_FORMAT_COLOR);

    /* TODO: support other color formats */
    assert(state.format == NV_PVIDEO_FORMAT_COLOR_LE_CR8YB8CB8YA8);

    state.in_width =
        GET_MASK(d->pvideo.regs[NV_PVIDEO_SIZE_IN], NV_PVIDEO_SIZE_IN_WIDTH);
    state.in_height =
        GET_MASK(d->pvideo.regs[NV_PVIDEO_SIZE_IN], NV_PVIDEO_SIZE_IN_HEIGHT);

    state.out_width =
        GET_MASK(d->pvideo.regs[NV_PVIDEO_SIZE_OUT], NV_PVIDEO_SIZE_OUT_WIDTH);
    state.out_height =
        GET_MASK(d->pvideo.regs[NV_PVIDEO_SIZE_OUT], NV_PVIDEO_SIZE_OUT_HEIGHT);

    state.in_s = GET_MASK(d->pvideo.regs[NV_PVIDEO_POINT_IN],
                        NV_PVIDEO_POINT_IN_S);
    state.in_t = GET_MASK(d->pvideo.regs[NV_PVIDEO_POINT_IN],
                        NV_PVIDEO_POINT_IN_T);

    uint32_t ds_dx = d->pvideo.regs[NV_PVIDEO_DS_DX];
    uint32_t dt_dy = d->pvideo.regs[NV_PVIDEO_DT_DY];
    state.scale_x = ds_dx == NV_PVIDEO_DIN_DOUT_UNITY ?
                        1.0f :
                        pvideo_calculate_scale(ds_dx, state.out_width);
    state.scale_y = dt_dy == NV_PVIDEO_DIN_DOUT_UNITY ?
                        1.0f :
                        pvideo_calculate_scale(dt_dy, state.out_height);

    // On HW, setting NV_PVIDEO_SIZE_IN larger than NV_PVIDEO_SIZE_OUT results
    // in them being capped to the output size, content is not scaled. This is
    // particularly important as NV_PVIDEO_SIZE_IN may be set to 0xFFFFFFFF
    // during initialization or teardown.
    if (state.in_width > state.out_width) {
        state.in_width = floorf((float)state.out_width * state.scale_x + 0.5f);
    }
    if (state.in_height > state.out_height) {
        state.in_height = floorf((float)state.out_height * state.scale_y + 0.5f);
    }

    state.out_x =
        GET_MASK(d->pvideo.regs[NV_PVIDEO_POINT_OUT], NV_PVIDEO_POINT_OUT_X);
    state.out_y =
        GET_MASK(d->pvideo.regs[NV_PVIDEO_POINT_OUT], NV_PVIDEO_POINT_OUT_Y);

    state.color_key_enabled =
        GET_MASK(d->pvideo.regs[NV_PVIDEO_FORMAT], NV_PVIDEO_FORMAT_DISPLAY);

    // Note: PVIDEO color keying ignores alpha.
    state.color_key = d->pvideo.regs[NV_PVIDEO_COLOR_KEY] & 0xFFFFFF;

    assert(state.offset + state.pitch * state.in_height <= state.limit);
    hwaddr end = state.base + state.offset + state.pitch * state.in_height;
    assert(end <= memory_region_size(d->vram));

    return state;
}

static bool update_gamma(PGRAPHVkDisplayState *disp)
{
    uint32_t ramp[256];
    if (!nv2a_get_dac_palette_snapshot(ramp, !disp->gamma.version) ||
        !pgraph_gamma_update(&disp->gamma, ramp)) {
        return false;
    }
    if (disp->gamma.version == 1) {
        memset(disp->gamma_uploaded, 0, sizeof(disp->gamma_uploaded));
    }
    return true;
}


static void update_uniforms(PGRAPHState *pg, SurfaceBinding *surface)
{
    NV2AState *d = container_of(pg, NV2AState, pgraph);
    PGRAPHVkState *r = pg->vk_renderer_state;
    ShaderUniformLayout *l = &r->display.display_frag->push_constants;

    uniform4f(l, uniform_index(l, "source_transform"), 0, 0, 0, 0);
    int display_size_loc = uniform_index(l, "display_size");  // FIXME: Cache
    uniform2f(l, display_size_loc, r->display.width, r->display.height);

    VGADisplayParams vga_display_params;
    d->vga.get_params(&d->vga, &vga_display_params);
    int line_offset = vga_display_params.line_offset ?
                          surface->pitch / vga_display_params.line_offset :
                          1;
    int line_offset_loc = uniform_index(l, "line_offset");
    uniform1f(l, line_offset_loc, line_offset);

    PvideoState *pvideo = &r->display.pvideo.state;
    uniform1i(l, uniform_index(l, "pvideo_enable"), pvideo->enabled);
    if (pvideo->enabled) {
        uniform1i(l, uniform_index(l, "pvideo_color_key_enable"),
                  pvideo->color_key_enabled);
        uniform3f(
            l, uniform_index(l, "pvideo_color_key"),
            GET_MASK(pvideo->color_key, NV_PVIDEO_COLOR_KEY_RED) / 255.0,
            GET_MASK(pvideo->color_key, NV_PVIDEO_COLOR_KEY_GREEN) / 255.0,
            GET_MASK(pvideo->color_key, NV_PVIDEO_COLOR_KEY_BLUE) / 255.0);
        uniform2f(l, uniform_index(l, "pvideo_in_pos"), pvideo->in_s / 16.f,
                  pvideo->in_t / 8.f);
        uniform4f(l, uniform_index(l, "pvideo_pos"), pvideo->out_x,
                  pvideo->out_y, pvideo->out_width, pvideo->out_height);
        uniform4f(l, uniform_index(l, "pvideo_scale"), pvideo->scale_x,
                  pvideo->scale_y, 1.0f / pg->surface_scale_factor, 1.0);
    }
    /* w is unused by overlay coordinates; keep the existing 128-byte push ABI. */
    float *scale = uniform_ptr(l, uniform_index(l, "pvideo_scale"));
    scale[3] = r->display.gamma.enabled ? 1.0f : 0.0f;
}

static void destroy_frame_image(PGRAPHVkState *r, struct PGRAPHVkFrameImage *f)
{
    if (f->image == VK_NULL_HANDLE) {
        return;
    }
    vkDestroyFramebuffer(r->device, f->framebuffer, NULL);
    vkDestroyImageView(r->device, f->view, NULL);
    vkDestroyImage(r->device, f->image, NULL);
    vkFreeMemory(r->device, f->memory, NULL);
    if (f->mv_image != VK_NULL_HANDLE) {
        vkDestroyImageView(r->device, f->mv_view, NULL);
        vkDestroyImage(r->device, f->mv_image, NULL);
        vkFreeMemory(r->device, f->mv_memory, NULL);
    }
    if (f->depth_image != VK_NULL_HANDLE) {
        vkDestroyImageView(r->device, f->depth_view, NULL);
        vkDestroyImage(r->device, f->depth_image, NULL);
        vkFreeMemory(r->device, f->depth_memory, NULL);
    }
    memset(f, 0, sizeof(*f));
}

/* One of a frame's images for the frontend's temporal upscaler: the size
 * of the frame, copied into and then sampled */
static void create_input_image(PGRAPHState *pg, int width, int height,
                               VkFormat format, VkImageAspectFlags aspect,
                               VkImage *image, VkDeviceMemory *memory,
                               VkImageView *view)
{
    PGRAPHVkState *r = pg->vk_renderer_state;
    VkImageCreateInfo image_create_info = {
        .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
        .imageType = VK_IMAGE_TYPE_2D,
        .extent.width = width,
        .extent.height = height,
        .extent.depth = 1,
        .mipLevels = 1,
        .arrayLayers = 1,
        .format = format,
        .tiling = VK_IMAGE_TILING_OPTIMAL,
        .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED,
        /* copied into; the frontend samples it or copies it out */
        .usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT |
                 VK_IMAGE_USAGE_TRANSFER_SRC_BIT,
        .samples = VK_SAMPLE_COUNT_1_BIT,
        .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
    };
    VkMemoryRequirements memory_requirements;
    VK_CHECK(vkCreateImage(r->device, &image_create_info, NULL, image));
    vkGetImageMemoryRequirements(r->device, *image, &memory_requirements);
    VkMemoryAllocateInfo alloc_info = {
        .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
        .allocationSize = memory_requirements.size,
        .memoryTypeIndex =
            pgraph_vk_get_memory_type(pg, memory_requirements.memoryTypeBits,
                                      VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT),
    };
    VK_CHECK(vkAllocateMemory(r->device, &alloc_info, NULL, memory));
    VK_CHECK(vkBindImageMemory(r->device, *image, *memory, 0));
    VkImageViewCreateInfo image_view_create_info = {
        .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
        .image = *image,
        .viewType = VK_IMAGE_VIEW_TYPE_2D,
        .format = format,
        /* of a depth image, its depth */
        .subresourceRange.aspectMask = aspect,
        .subresourceRange.levelCount = 1,
        .subresourceRange.layerCount = 1,
    };
    VK_CHECK(vkCreateImageView(r->device, &image_view_create_info, NULL,
                               view));
}

static void create_frame_image(PGRAPHState *pg, struct PGRAPHVkFrameImage *f,
                               int width, int height)
{
    PGRAPHVkState *r = pg->vk_renderer_state;

    VkImageCreateInfo image_create_info = {
        .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
        .imageType = VK_IMAGE_TYPE_2D,
        .extent.width = width,
        .extent.height = height,
        .extent.depth = 1,
        .mipLevels = 1,
        .arrayLayers = 1,
        .format = VK_FORMAT_R8G8B8A8_UNORM,
        .tiling = VK_IMAGE_TILING_OPTIMAL,
        .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED,
        /* Display/crosshair render target, frontend texture and capture source. */
        .usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT |
                 VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT,
        .samples = VK_SAMPLE_COUNT_1_BIT,
        .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
    };
    VK_CHECK(vkCreateImage(r->device, &image_create_info, NULL, &f->image));

    VkMemoryRequirements memory_requirements;
    vkGetImageMemoryRequirements(r->device, f->image, &memory_requirements);
    VkMemoryAllocateInfo alloc_info = {
        .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
        .allocationSize = memory_requirements.size,
        .memoryTypeIndex =
            pgraph_vk_get_memory_type(pg, memory_requirements.memoryTypeBits,
                                      VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT),
    };
    VK_CHECK(vkAllocateMemory(r->device, &alloc_info, NULL, &f->memory));
    VK_CHECK(vkBindImageMemory(r->device, f->image, f->memory, 0));

    VkImageViewCreateInfo image_view_create_info = {
        .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
        .image = f->image,
        .viewType = VK_IMAGE_VIEW_TYPE_2D,
        .format = image_create_info.format,
        .subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
        .subresourceRange.levelCount = 1,
        .subresourceRange.layerCount = 1,
    };
    VK_CHECK(vkCreateImageView(r->device, &image_view_create_info, NULL,
                               &f->view));
    VkFramebufferCreateInfo framebuffer_info = {
        .sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO,
        .renderPass = r->display.render_pass,
        .attachmentCount = 1,
        .pAttachments = &f->view,
        .width = width,
        .height = height,
        .layers = 1,
    };
    VK_CHECK(vkCreateFramebuffer(r->device, &framebuffer_info, NULL,
                                 &f->framebuffer));
    f->width = width;
    f->height = height;
}

/*
 * The frame's command buffer, fence and semaphores, one set for each of
 * the frontend's sync indices (renderer.h PGRAPHVkFrameSync).
 */
static void create_frame_sync(PGRAPHState *pg)
{
    PGRAPHVkState *r = pg->vk_renderer_state;
    PGRAPHVkDisplayState *disp = &r->display;

    pgraph_vk_frame_handoff_init(&disp->handoff);

    VkCommandPoolCreateInfo pool_info = {
        .sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO,
        .flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT,
        .queueFamilyIndex = xemu_libretro_vk.queue_family,
    };
    VK_CHECK(vkCreateCommandPool(r->device, &pool_info, NULL,
                                 &disp->frame_pool));
    VkCommandBuffer cmds[XEMU_LIBRETRO_VK_FRAMES];
    VkCommandBufferAllocateInfo alloc_info = {
        .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
        .commandPool = disp->frame_pool,
        .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY,
        .commandBufferCount = XEMU_LIBRETRO_VK_FRAMES,
    };
    VK_CHECK(vkAllocateCommandBuffers(r->device, &alloc_info, cmds));
    VkFenceCreateInfo fence_info = {
        .sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO,
    };
    VkSemaphoreCreateInfo sem_info = {
        .sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO,
    };
    for (int i = 0; i < XEMU_LIBRETRO_VK_FRAMES; i++) {
        struct PGRAPHVkFrameSync *s = &disp->sync[i];
        s->cmd = cmds[i];
        VK_CHECK(vkCreateFence(r->device, &fence_info, NULL, &s->fence));
        s->pending = false;
        if (!xemu_libretro_vk.queue_shared) {
            VK_CHECK(vkCreateSemaphore(r->device, &sem_info, NULL,
                                       &s->drawn));
            VK_CHECK(vkCreateSemaphore(r->device, &sem_info, NULL,
                                       &s->shown));
        }
    }
}

/* Shutdown drain: retire the slot's last submission before destroying its
 * resources. Drawing uses try_frame_sync instead and never waits here. */
static void wait_frame_sync(PGRAPHVkState *r, struct PGRAPHVkFrameSync *s)
{
    if (s->pending) {
        /* A completed later fence on this same display queue also proves
         * this submission complete. Reset still belongs to slot reuse. */
        if (s->serial > r->display.settled) {
            VK_CHECK(vkWaitForFences(r->device, 1, &s->fence, VK_TRUE,
                                     UINT64_MAX));
        }
        VK_CHECK(vkResetFences(r->device, 1, &s->fence));
        s->pending = false;
        r->display.settled = MAX(r->display.settled, s->serial);
    }
}

/* Drawing must not wait for slot reuse. Keep the previous image published
 * while this slot is busy; only reset a fence once completion is established. */
static bool try_frame_sync(PGRAPHVkState *r, struct PGRAPHVkFrameSync *s)
{
    if (s->pending) {
        if (s->serial > r->display.settled) {
            VkResult status = vkGetFenceStatus(r->device, s->fence);
            if (status == VK_NOT_READY) {
                return false;
            }
            VK_CHECK(status);
        }
        VK_CHECK(vkResetFences(r->device, 1, &s->fence));
        s->pending = false;
        r->display.settled = MAX(r->display.settled, s->serial);
    }
    return true;
}

/* Render-thread retirement query, never a CPU wait. The display can use
 * surface inputs after the main draw slots have already retired. */
void pgraph_vk_poll_display_retired(PGRAPHVkState *r)
{
    PGRAPHVkDisplayState *disp = &r->display;
    /* All display submissions use the same queue. A newer fence includes
     * earlier fence signals, so probe newest first and stop on completion.
     * If it is busy, older work can still release borrowed surface inputs. */
    uint64_t upper = UINT64_MAX;
    for (unsigned n = 0; n < ARRAY_SIZE(disp->sync); n++) {
        struct PGRAPHVkFrameSync *newest = NULL;
        for (unsigned i = 0; i < ARRAY_SIZE(disp->sync); i++) {
            struct PGRAPHVkFrameSync *sync = &disp->sync[i];
            if (sync->pending && sync->serial > disp->settled &&
                sync->serial <= upper &&
                (!newest || sync->serial > newest->serial)) {
                newest = sync;
            }
        }
        if (!newest) return;
        if (vkGetFenceStatus(r->device, newest->fence) == VK_SUCCESS) {
            disp->settled = newest->serial;
            return;
        }
        upper = newest->serial - 1;
    }
}

static void destroy_frame_sync(PGRAPHState *pg)
{
    PGRAPHVkState *r = pg->vk_renderer_state;
    PGRAPHVkDisplayState *disp = &r->display;

    if (disp->frame_pool == VK_NULL_HANDLE) {
        return;
    }
    /* These submissions share one display queue, including when it differs
     * from the renderer queue. Retire the newest unproved submission first
     * so teardown does not wait separately on each older fence. */
    struct PGRAPHVkFrameSync *first = disp->sync;
    uint64_t newest = disp->settled;
    for (int i = 0; i < XEMU_LIBRETRO_VK_FRAMES; i++) {
        struct PGRAPHVkFrameSync *s = &disp->sync[i];
        if (s->pending && s->serial > newest) {
            first = s;
            newest = s->serial;
        }
    }
    struct PGRAPHVkFrameSync *s = first;
    do {
        wait_frame_sync(r, s);
        vkDestroyFence(r->device, s->fence, NULL);
        if (s->drawn != VK_NULL_HANDLE) {
            vkDestroySemaphore(r->device, s->drawn, NULL);
            vkDestroySemaphore(r->device, s->shown, NULL);
        }
        if (++s == disp->sync + XEMU_LIBRETRO_VK_FRAMES) {
            s = disp->sync;
        }
    } while (s != first);
    vkDestroyCommandPool(r->device, disp->frame_pool, NULL);
    memset(disp->sync, 0, sizeof(disp->sync));
    disp->frame_pool = VK_NULL_HANDLE;
    disp->shown_pending = VK_NULL_HANDLE;
}

static void frame_image_barrier(VkCommandBuffer cmd, VkImage image,
                                VkImageLayout from, VkImageLayout to,
                                VkAccessFlags src_access,
                                VkAccessFlags dst_access,
                                VkPipelineStageFlags src_stage,
                                VkPipelineStageFlags dst_stage)
{
    VkImageMemoryBarrier barrier = {
        .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
        .srcAccessMask = src_access,
        .dstAccessMask = dst_access,
        .oldLayout = from,
        .newLayout = to,
        .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
        .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
        .image = image,
        .subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
        .subresourceRange.levelCount = 1,
        .subresourceRange.layerCount = 1,
    };
    vkCmdPipelineBarrier(cmd, src_stage, dst_stage, 0, 0, NULL, 0, NULL, 1,
                         &barrier);
}

/* Solid crosshair rectangles are attachment clears inside the display
 * pass. Rasterization order preserves outline/player overlap without a
 * staging allocation, buffer copies or transfer-layout transitions. */
static const VkClearColorValue crosshair_colors[3] = {
    { .float32 = { 0, 0, 0, 1 } },
    { .float32 = { 1, 40.0f / 255, 40.0f / 255, 1 } },
    { .float32 = { 40.0f / 255, 140.0f / 255, 1, 1 } },
};

/* One bar, clipped to the render area. Clear rectangles ignore the
 * pipeline's scissor, which may still cover only the last scanout tile. */
static void crosshair_bar(VkCommandBuffer cmd, int width, int height,
                          int x, int y, int w, int h, int color)
{
    int x0 = MAX(x, 0), y0 = MAX(y, 0);
    int x1 = MIN(x + w, width), y1 = MIN(y + h, height);
    if (x1 <= x0 || y1 <= y0) return;
    VkClearAttachment attachment = {
        .aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
        .colorAttachment = 0,
        .clearValue.color = crosshair_colors[color],
    };
    VkClearRect rect = {
        .rect = { { x0, y0 }, { x1 - x0, y1 - y0 } },
        .layerCount = 1,
    };
    vkCmdClearAttachments(cmd, 1, &attachment, 1, &rect);
}

/* Black outlines first, then player 1's red and player 2's blue. */
static void draw_crosshairs(VkCommandBuffer cmd, int width, int height)
{
    const int arm = MIN(MAX(height / 40, 6), 40);
    const int thick = MIN(MAX(height / 240, 2), 6);
    for (int pass = 0; pass < 2; pass++) {
        for (int p = 0; p < 2; p++) {
            const XemuLibretroCrosshair *c = &xemu_libretro_crosshairs[p];
            if (!c->shown) continue;
            const int cx = (int)(c->x * width), cy = (int)(c->y * height);
            const int edge = pass ? 0 : 1;
            const int color = pass ? 1 + p : 0;
            const int len = 2 * arm + 1 + 2 * edge, t = thick + 2 * edge;
            crosshair_bar(cmd, width, height, cx - arm - edge,
                          cy - t / 2, len, t, color);
            crosshair_bar(cmd, width, height, cx - t / 2,
                          cy - arm - edge, t, len, color);
        }
    }
}

/*
 * The display is drawn, on this thread, when the guest moves the scanout
 * (PCRTC_START) or the frontend asks for another look, into the next of
 * the renderer's own frame images, and published (display.published);
 * retro_run takes the last published one with no wait and no lock
 * (nv2a_vk_libretro_get_frame). The GPU is not waited for: the command
 * buffer starts with a barrier after any fragment reads of the image
 * (the frontend's earlier submissions on the shared queue) and ends with
 * the barrier to SHADER_READ_ONLY, which orders the frontend's later
 * submission after the draw. Where the renderer has a queue of its own
 * (ui/libretro.c), the frame's command buffer runs on the frontend's
 * queue instead, after a semaphore the renderer's queue signals once the
 * frame's draws are in, and the renderer's next submission waits for the
 * frame to have been drawn before it draws to the surface again
 * (pgraph_vk_queue_submit). A slot is drawn again only after every other
 * has been and the frontend holds neither a current nor an acquiring claim
 * on it. Resized images retire against the replacement submission serial.
 */
/* A frame drawn without a depth surface goes to the frontend's upscaler
 * with one at the far plane, in this format */
#define MOTION_FLAT_DEPTH_FORMAT VK_FORMAT_D16_UNORM

static struct PGRAPHVkFrameImage *frame_image_for_slot(PGRAPHState *pg,
                                                       unsigned slot)
{
    PGRAPHVkState *r = pg->vk_renderer_state;
    PGRAPHVkDisplayState *disp = &r->display;
    struct PGRAPHVkFrameImage *f = &disp->frames[slot];

    for (int i = 0; i < ARRAY_SIZE(disp->retired); i++) {
        if (disp->retired[i].image != VK_NULL_HANDLE &&
            disp->settled >= disp->retired[i].retire_at) {
            destroy_frame_image(r, &disp->retired[i]);
        }
    }

    if (f->image != VK_NULL_HANDLE &&
        (f->width != disp->width || f->height != disp->height ||
         (f->depth_format && disp->motion_depth_format &&
          f->depth_format != disp->motion_depth_format))) {
        /* The frontend's last sampling commands precede the replacement
         * display submission. Retire against its fence serial, not age. */
        bool kept = false;
        for (int i = 0; i < ARRAY_SIZE(disp->retired) && !kept; i++) {
            if (disp->retired[i].image == VK_NULL_HANDLE) {
                disp->retired[i] = *f;
                disp->retired[i].retire_at =
                    disp->submitted + 1;
                kept = true;
            }
        }
        if (!kept) {
            return NULL; /* bounded retirement storage: defer, never destroy live data */
        }
        memset(f, 0, sizeof(*f));
    }
    if (f->image == VK_NULL_HANDLE) {
        create_frame_image(pg, f, disp->width, disp->height);
    }
    disp->frame_count++;
    return f;
}

/* After the display pass (including crosshairs), publish shader reads. */
static void frame_image_finish(VkCommandBuffer cmd,
                               struct PGRAPHVkFrameImage *f)
{
    frame_image_barrier(cmd, f->image,
                        VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                        VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                        VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
                        VK_ACCESS_SHADER_READ_BIT,
                        VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                        VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT);
}

/* The frame's command buffer, submitted: on the shared queue as any other
 * submission; on the frontend's queue, between the two semaphores, where
 * the renderer draws on a queue of its own */
static void submit_frame(PGRAPHVkState *r, struct PGRAPHVkFrameSync *s)
{
    VkSubmitInfo submit = {
        .sType = VK_STRUCTURE_TYPE_SUBMIT_INFO,
        .commandBufferCount = 1,
        .pCommandBuffers = &s->cmd,
    };

    if (xemu_libretro_vk.queue_shared) {
        pgraph_vk_queue_submit(r, 1, &submit, s->fence);
    } else {
        /* the renderer's queue: everything submitted so far, then the
         * signal */
        VkSubmitInfo drawn = {
            .sType = VK_STRUCTURE_TYPE_SUBMIT_INFO,
            .signalSemaphoreCount = 1,
            .pSignalSemaphores = &s->drawn,
        };
        pgraph_vk_queue_submit(r, 1, &drawn, VK_NULL_HANDLE);

        VkPipelineStageFlags wait_stage = VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;
        submit.waitSemaphoreCount = 1;
        submit.pWaitSemaphores = &s->drawn;
        submit.pWaitDstStageMask = &wait_stage;
        submit.signalSemaphoreCount = 1;
        submit.pSignalSemaphores = &s->shown;
        xemu_libretro_vk_lock_frontend_queue();
        VK_CHECK(vkQueueSubmit(xemu_libretro_vk.frontend_queue, 1, &submit,
                               s->fence));
        xemu_libretro_vk_unlock_frontend_queue();
        /* the renderer's next submission waits for this one */
        r->display.shown_pending = s->shown;
    }
    nv2a_profile_inc_counter(NV2A_PROF_QUEUE_SUBMIT_5);
    s->serial = ++r->display.submitted;
    s->pending = true;
}

static void destroy_frame_images(PGRAPHState *pg)
{
    PGRAPHVkState *r = pg->vk_renderer_state;

    for (int i = 0; i < ARRAY_SIZE(r->display.frames); i++) {
        destroy_frame_image(r, &r->display.frames[i]);
    }
    for (int i = 0; i < ARRAY_SIZE(r->display.retired); i++) {
        destroy_frame_image(r, &r->display.retired[i]);
    }
}

static void input_image_barrier(VkCommandBuffer cmd, VkImage image,
                                VkImageAspectFlags aspect,
                                VkImageLayout from, VkImageLayout to,
                                VkAccessFlags src_access,
                                VkAccessFlags dst_access,
                                VkPipelineStageFlags src_stage,
                                VkPipelineStageFlags dst_stage)
{
    VkImageMemoryBarrier barrier = {
        .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
        .srcAccessMask = src_access,
        .dstAccessMask = dst_access,
        .oldLayout = from,
        .newLayout = to,
        .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
        .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
        .image = image,
        .subresourceRange.aspectMask = aspect,
        .subresourceRange.levelCount = 1,
        .subresourceRange.layerCount = 1,
    };
    vkCmdPipelineBarrier(cmd, src_stage, dst_stage, 0, 0, NULL, 0, NULL, 1,
                         &barrier);
}

/* The depth surface the frame's motion vectors go to the frontend's
 * upscaler with: the one last drawn with the colour, of its size and at
 * rest as an attachment. NULL when the frame was drawn without. */
static SurfaceBinding *motion_depth_surface(NV2AState *d, SurfaceBinding *s)
{
    SurfaceBinding *z;

    if (!s->mv_zeta) {
        return NULL;
    }
    z = pgraph_vk_surface_get(d, s->mv_zeta_addr);
    if (!z || z->color || !z->image || z->in_shader_read ||
        z->image_ci.extent.width != s->image_ci.extent.width ||
        z->image_ci.extent.height != s->image_ci.extent.height) {
        return NULL;
    }
    return z;
}

/* The frame's motion vectors and depth into its slot's own images: the
 * surfaces are drawn into again while the frontend reads. In the frame's
 * command buffer, ahead of the display pass; the frontend's earlier reads
 * of the slot's images come before on the queue. */
static void motion_frame_inputs(PGRAPHState *pg, VkCommandBuffer cmd,
                                struct PGRAPHVkFrameImage *f,
                                SurfaceBinding *s, SurfaceBinding *z)
{
    PGRAPHVkState *r = pg->vk_renderer_state;
    VkFormat zf = z ? z->host_fmt.vk_format : MOTION_FLAT_DEPTH_FORMAT;
    VkImageAspectFlags za = z ? z->host_fmt.aspect : VK_IMAGE_ASPECT_DEPTH_BIT;
    VkImageCopy region = {
        .srcSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 },
        .dstSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 },
        .extent = { f->width, f->height, 1 },
    };

    if (f->mv_image == VK_NULL_HANDLE) {
        create_input_image(pg, f->width, f->height, PGRAPH_VK_MOTION_FORMAT,
                           VK_IMAGE_ASPECT_COLOR_BIT, &f->mv_image,
                           &f->mv_memory, &f->mv_view);
    }
    if (f->depth_image == VK_NULL_HANDLE) {
        create_input_image(pg, f->width, f->height, zf,
                           VK_IMAGE_ASPECT_DEPTH_BIT, &f->depth_image,
                           &f->depth_memory, &f->depth_view);
        f->depth_format = zf;
    }

    input_image_barrier(cmd, f->mv_image, VK_IMAGE_ASPECT_COLOR_BIT,
                        VK_IMAGE_LAYOUT_UNDEFINED,
                        VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 0,
                        VK_ACCESS_TRANSFER_WRITE_BIT,
                        VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,
                        VK_PIPELINE_STAGE_TRANSFER_BIT);
    input_image_barrier(cmd, f->depth_image, za, VK_IMAGE_LAYOUT_UNDEFINED,
                        VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 0,
                        VK_ACCESS_TRANSFER_WRITE_BIT,
                        VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,
                        VK_PIPELINE_STAGE_TRANSFER_BIT);
    input_image_barrier(cmd, s->mv_image, VK_IMAGE_ASPECT_COLOR_BIT,
                        VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                        VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                        VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
                        VK_ACCESS_TRANSFER_READ_BIT,
                        VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                        VK_PIPELINE_STAGE_TRANSFER_BIT);
    vkCmdCopyImage(cmd, s->mv_image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                   f->mv_image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1,
                   &region);
    if (z) {
        input_image_barrier(cmd, z->image, za,
                            VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
                            VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                            VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
                            VK_ACCESS_TRANSFER_READ_BIT,
                            VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT |
                                VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT,
                            VK_PIPELINE_STAGE_TRANSFER_BIT);
        region.srcSubresource.aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT;
        region.dstSubresource.aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT;
        vkCmdCopyImage(cmd, z->image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                       f->depth_image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                       1, &region);
        input_image_barrier(cmd, z->image, za,
                            VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                            VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
                            VK_ACCESS_TRANSFER_READ_BIT,
                            VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT |
                                VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
                            VK_PIPELINE_STAGE_TRANSFER_BIT,
                            VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT |
                                VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT);
    } else {
        static const VkClearDepthStencilValue far_plane = { 1.0f, 0 };
        VkImageSubresourceRange all = {
            .aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT,
            .levelCount = 1,
            .layerCount = 1,
        };
        vkCmdClearDepthStencilImage(cmd, f->depth_image,
                                    VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                                    &far_plane, 1, &all);
    }
    input_image_barrier(cmd, s->mv_image, VK_IMAGE_ASPECT_COLOR_BIT,
                        VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                        VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                        VK_ACCESS_TRANSFER_READ_BIT,
                        VK_ACCESS_COLOR_ATTACHMENT_READ_BIT |
                            VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
                        VK_PIPELINE_STAGE_TRANSFER_BIT,
                        VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT);
    input_image_barrier(cmd, f->mv_image, VK_IMAGE_ASPECT_COLOR_BIT,
                        VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                        VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                        VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT,
                        VK_PIPELINE_STAGE_TRANSFER_BIT,
                        VK_PIPELINE_STAGE_ALL_COMMANDS_BIT);
    input_image_barrier(cmd, f->depth_image, za,
                        VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                        VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                        VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT,
                        VK_PIPELINE_STAGE_TRANSFER_BIT,
                        VK_PIPELINE_STAGE_ALL_COMMANDS_BIT);
    f->jitter_x = s->mv_jitter[0];
    f->jitter_y = s->mv_jitter[1];
    f->inputs = r->motion_reset ? 2 : 1;
    r->motion_reset = false;
}

static void render_display(PGRAPHState *pg, SurfaceBinding *surface)
{
    NV2AState *d = container_of(pg, NV2AState, pgraph);
    PGRAPHVkState *r = pg->vk_renderer_state;
    PGRAPHVkDisplayState *disp = &r->display;

    unsigned slot = 0;
    struct PGRAPHVkFrameSync *sync = NULL;
    if (on_frontend_device()) {
        /* Skip frontend-held slots rather than forcing a frame of latency
         * just because the ring cursor caught the displayed image. This is
         * a bounded capacity search, not a wait or repeated fence poll. */
        bool owned = false;
        for (unsigned n = 0; n < XEMU_LIBRETRO_VK_FRAMES; n++) {
            slot = (disp->next_slot + n) % XEMU_LIBRETRO_VK_FRAMES;
            if (pgraph_vk_frame_write_begin(&disp->handoff, slot)) {
                owned = true;
                break;
            }
        }
        if (!owned) {
            disp->retry_pending = true;
            return;
        }
        sync = &disp->sync[slot];
        if (!try_frame_sync(r, sync)) {
            pgraph_vk_frame_write_end(&disp->handoff);
            /* Retain a retry even when only the display mode changed and
             * present_scanout has already refreshed its mode cache. */
            disp->retry_pending = true;
            return;
        }
        disp->retry_pending = false;
    }

    struct PGRAPHVkScanoutMode *mode = &r->scanout_modes[r->scanout_mode];
    bool direct = r->scanout_active && surface == &mode->out;
    unsigned layer_count = direct ? r->scanout_layer_count : 0;
    bool layers_pending = false;
    for (unsigned i = 0; i < layer_count; i++) {
        SurfaceBinding *s = r->scanout_layers[i].surface;
        /* Packed spans split into consecutive scissors sharing one image. */
        if (i && r->scanout_layers[i - 1].surface == s) continue;
        layers_pending |= s->draw_time >= r->command_buffer_start_time ||
                          pgraph_vk_surface_borrow_pending(r, s);
    }
    /* the frame's motion vectors go to the frontend's upscaler where the
     * frame is one surface as it was drawn, with the depth drawn with it */
    disp->motion_inputs = r->motion && !direct && surface->mv_image &&
        surface->image_ci.extent.width == disp->width &&
        surface->image_ci.extent.height == disp->height;
    disp->motion_depth = disp->motion_inputs ?
        motion_depth_surface(d, surface) : NULL;
    /* (a slot whose depth image is of another format is retired whole,
     * frame_image_for_slot) */
    disp->motion_depth_format = !disp->motion_inputs ? VK_FORMAT_UNDEFINED :
        disp->motion_depth ? disp->motion_depth->host_fmt.vk_format :
                             MOTION_FLAT_DEPTH_FORMAT;
    if (r->in_command_buffer &&
        (surface->draw_time >= r->command_buffer_start_time ||
         pgraph_vk_surface_borrow_pending(r, surface) || layers_pending ||
         (disp->motion_depth &&
          disp->motion_depth->draw_time >= r->command_buffer_start_time))) {
        pgraph_vk_finish(pg, VK_FINISH_REASON_PRESENTING);
    }

    pgraph_vk_upload_surface_data(d, surface, !tcg_enabled());
    if (direct) mode->aux_after = r->aux_submitted;

    disp->pvideo.state = get_pvideo_state(pg);
    if (disp->pvideo.state.enabled) {
        upload_pvideo_image(pg, disp->pvideo.state);
    }

    update_gamma(disp);
    update_uniforms(pg, surface);

    /* The render target: the display image, or on the frontend's device
     * the frame image of its current sync index, in that index's own
     * command buffer */
    VkImage target = disp->image;
    VkFramebuffer framebuffer = disp->framebuffer;
    VkCommandBuffer cmd;
    struct PGRAPHVkFrameImage *f = NULL;
    if (on_frontend_device()) {
        f = frame_image_for_slot(pg, slot);
        if (!f) {
            disp->retry_pending = true;
            pgraph_vk_frame_write_end(&disp->handoff);
            return;
        }
        if (surface->vram_addr != disp->last_surface_addr ||
            surface->draw_time != disp->draw_time) {
            disp->guest_frame_count++;
            if (r->motion) {
                /* a frame of a game that does not flip (renderer.c
                 * pgraph_vk_flip_stall): its draws become the ones before */
                if (!r->motion_flipped) {
                    pgraph_motion_frame(r->mo);
                }
                r->motion_flipped = false;
            }
        }
        disp->last_surface_addr = surface->vram_addr;
        disp->next_slot = (slot + 1) % XEMU_LIBRETRO_VK_FRAMES;
        target = f->image;
        framebuffer = f->framebuffer;
        cmd = sync->cmd;
        VkCommandBufferBeginInfo begin_info = {
            .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
            .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT,
        };
        VK_CHECK(vkBeginCommandBuffer(cmd, &begin_info));
    } else
    {
        cmd = pgraph_vk_begin_single_time_commands(pg);
    }
    pgraph_vk_begin_debug_marker(r, cmd, RGBA_YELLOW,
        "Display Surface %08"HWADDR_PRIx, surface->vram_addr);

    /* In-place sampling: a surface sampled in place is read and left in
     * SHADER_READ, the layout its recorded draws expect. */
    bool sampled_in_place = surface->in_shader_read;
    if (!sampled_in_place) {
        pgraph_vk_transition_image_layout(
            pg, cmd, surface->image, surface->host_fmt.vk_format,
            pgraph_vk_surface_base_layout(surface),
            VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    }
    for (unsigned i = 0; i < layer_count; i++) {
        SurfaceBinding *s = r->scanout_layers[i].surface;
        /* Packed spans split into consecutive scissors sharing one image. */
        if (i && r->scanout_layers[i - 1].surface == s) continue;
        if (!s->in_shader_read) {
            pgraph_vk_transition_image_layout(pg, cmd, s->image,
                s->host_fmt.vk_format, pgraph_vk_surface_base_layout(s),
                VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        }
    }
    if (f) {
        f->inputs = 0;
        if (disp->motion_inputs) {
            motion_frame_inputs(pg, cmd, f, surface, disp->motion_depth);
        } else if (r->motion) {
            r->motion_reset = true;
        }
    }
    if (f) {
        /* after the frontend's fragment reads of the slot's last frame,
         * earlier on the queue */
        frame_image_barrier(cmd, target, VK_IMAGE_LAYOUT_UNDEFINED,
                            VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                            VK_ACCESS_SHADER_READ_BIT,
                            VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
                            VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                            VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT);
    } else {
        pgraph_vk_transition_image_layout(
            pg, cmd, target, VK_FORMAT_R8G8B8A8_UNORM,
            VK_IMAGE_LAYOUT_UNDEFINED,
            VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
    }

    VkRenderPassBeginInfo render_pass_begin_info = {
        .sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO,
        .renderPass = disp->render_pass,
        .framebuffer = framebuffer,
        .renderArea.extent.width = disp->width,
        .renderArea.extent.height = disp->height,
    };
    vkCmdBeginRenderPass(cmd, &render_pass_begin_info,
                         VK_SUBPASS_CONTENTS_INLINE);
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS,
                      disp->pipeline);

    VkViewport viewport = {
        .width = disp->width,
        .height = disp->height,
        .minDepth = 0.0,
        .maxDepth = 1.0,
    };
    vkCmdSetViewport(cmd, 0, 1, &viewport);

    VkRect2D scissor = {
        .extent.width = disp->width,
        .extent.height = disp->height,
    };

    ShaderUniformLayout *uniforms = &disp->display_frag->push_constants;
    int source_loc = uniform_index(uniforms, "source_transform");
    /* Each source has its own descriptor set, reserved at init for eight
     * worst-case frames. Its background rectangles share immutable bindings. */
    const unsigned sets_per_frame = PGRAPH_VK_SCANOUT_DIRECT_LAYERS + 1;
    unsigned set_base = ((disp->descriptor_index / sets_per_frame + 1) % PGRAPH_GAMMA_SLOTS) *
                        sets_per_frame;
    unsigned gamma_slot = set_base / sets_per_frame;
    /* This ring has the same lifetime protection as the existing immutable
     * display descriptors: at most eight display submissions are in flight.
     * Atom-aligned strides keep noncoherent flushes off neighboring snapshots. */
    if (disp->gamma.enabled &&
        disp->gamma_uploaded[gamma_slot] != disp->gamma.version) {
        StorageBuffer *buffer = &r->storage_buffers[BUFFER_DISPLAY_GAMMA];
        size_t offset = gamma_slot * pgraph_gamma_stride(
            r->device_props.limits.minUniformBufferOffsetAlignment,
            r->device_props.limits.nonCoherentAtomSize);
        memcpy(buffer->mapped + offset, disp->gamma.ramp, sizeof(disp->gamma.ramp));
        VK_CHECK(xemu_vk_flush_allocation(r->allocator, buffer->allocation,
                                         offset, sizeof(disp->gamma.ramp)));
        disp->gamma_uploaded[gamma_slot] = disp->gamma.version;
    }
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS,
        disp->pipeline_layout, 1, 1, &disp->gamma_sets[gamma_slot], 0, NULL);
    VkPipeline bound = disp->pipeline;
    for (unsigned i = 0; i <= layer_count; i++) {
        VkPipeline pipeline = i && r->scanout_layers[i - 1].reinterpret ?
                              disp->byte_pipeline : disp->pipeline;
        if (pipeline != bound) {
            vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);
            bound = pipeline;
        }
        SurfaceBinding *source = surface;
        if (i) {
            struct PGRAPHVkScanoutLayer *layer = &r->scanout_layers[i - 1];
            PGRAPHScanoutRect *p = &layer->rect;
            source = layer->surface;
            unsigned scale = pg->surface_scale_factor;
            scissor.offset = (VkOffset2D){ p->dx * scale, p->dy * scale };
            scissor.extent = (VkExtent2D){ p->width * scale, p->height * scale };
            uniform4f(uniforms, source_loc,
                ((float)p->sx - p->dx) * scale,
                ((float)p->sy - p->dy) * scale, 1, 1);
            if (layer->reinterpret) {
                const PGRAPHScanout *scan = &mode->cache.scan;
                uint32_t mx = 0, my = 0, mz;
                if (source->swizzle) generate_swizzle_masks(source->width,
                    source->height, 1, &mx, &my, &mz);
                unsigned src_kind = source->host_fmt.vk_format == VK_FORMAT_B8G8R8A8_UNORM ? 1 :
                    source->host_fmt.vk_format == VK_FORMAT_R5G6B5_UNORM_PACK16 ? 2 :
                    source->host_fmt.vk_format == VK_FORMAT_A1R5G5B5_UNORM_PACK16 ? 3 :
                    source->host_fmt.vk_format == VK_FORMAT_R8_UNORM ? 4 : 5;
                unsigned dst_kind = scan->bpp == 4 ? 1 :
                    mode->out.host_fmt.vk_format == VK_FORMAT_R5G6B5_UNORM_PACK16 ? 2 : 3;
                uint32_t bytes[4] = { (uint32_t)(source->vram_addr - scan->start),
                    source->swizzle ? mx : source->pitch, my,
                    src_kind | (dst_kind << 8) | (source->swizzle ? 65536 : 0) |
                        (layer->holes ? 131072 : 0) };
                memcpy(uniform_ptr(uniforms, uniform_index(uniforms, "source_bytes")),
                    bytes, sizeof(bytes));
                uniform4f(uniforms, source_loc, scan->pitch, 0, scale, -1);
            }
        } else if (direct) {
            float inv_scale = 1.0f / pg->surface_scale_factor;
            uniform4f(uniforms, source_loc, 0, 0, inv_scale, inv_scale);
        }
        if (i || !direct || !mode->trim_background) {
            vkCmdSetScissor(cmd, 0, 1, &scissor);
        }
        disp->descriptor_index = set_base + i;
        update_descriptor_set(pg, source);
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS,
            disp->pipeline_layout, 0, 1,
            &disp->descriptor_sets[disp->descriptor_index], 0, NULL);
        vkCmdPushConstants(cmd, disp->pipeline_layout, VK_SHADER_STAGE_FRAGMENT_BIT,
            0, uniforms->total_size, uniforms->allocation);
        if (!i && direct && mode->trim_background) {
            /* Later opaque tile draws cover the excluded pixels. Absolute
             * shader coordinates keep PVIDEO keying identical at every edge.
             * All rectangles share this source's descriptor/push constants. */
            for (unsigned j = 0; j < mode->uncovered.count; j++) {
                PGRAPHScanoutRect *p = &mode->uncovered.rects[j];
                unsigned scale = pg->surface_scale_factor;
                scissor.offset = (VkOffset2D){ p->dx * scale, p->dy * scale };
                scissor.extent = (VkExtent2D){ p->width * scale, p->height * scale };
                vkCmdSetScissor(cmd, 0, 1, &scissor);
                vkCmdDraw(cmd, 3, 1, 0, 0);
            }
        } else {
            vkCmdDraw(cmd, 3, 1, 0, 0);
        }
    }

    if (f) draw_crosshairs(cmd, disp->width, disp->height);
    vkCmdEndRenderPass(cmd);

    if (!sampled_in_place) {
        pgraph_vk_transition_image_layout(
            pg, cmd, surface->image, surface->host_fmt.vk_format,
            VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
            pgraph_vk_surface_base_layout(surface));
    }

    for (unsigned i = 0; i < layer_count; i++) {
        SurfaceBinding *s = r->scanout_layers[i].surface;
        /* Packed spans split into consecutive scissors sharing one image. */
        if (i && r->scanout_layers[i - 1].surface == s) continue;
        if (!s->in_shader_read) {
            pgraph_vk_transition_image_layout(pg, cmd, s->image,
                s->host_fmt.vk_format, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                pgraph_vk_surface_base_layout(s));
        }
    }
    if (f) {
        frame_image_finish(cmd, f);
        pgraph_vk_end_debug_marker(r, cmd);
        VK_CHECK(vkEndCommandBuffer(cmd));
        submit_frame(r, sync);
        if (direct) mode->display_after = sync->serial;
        f->ready = true;
        /* Publish before dropping the write marker: even if a protected
         * slot was skipped and the previous published slot is reused, a
         * reader can never accept new metadata under an old generation. */
        retro_atomic_store_release_64(&disp->published,
            (int64_t)(((uint64_t)disp->frame_count << 8) | slot));
        pgraph_vk_frame_write_end(&disp->handoff);
    } else
    {
        pgraph_vk_transition_image_layout(pg, cmd, disp->image,
                                          VK_FORMAT_R8G8B8_UNORM,
                                          VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                                          VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        pgraph_vk_end_debug_marker(r, cmd);
        pgraph_vk_end_single_time_commands(pg, cmd);
        if (direct) mode->aux_after = r->aux_submitted;
        nv2a_profile_inc_counter(NV2A_PROF_QUEUE_SUBMIT_5);
    }

    disp->draw_time = surface->draw_time;
}

static void create_surface_sampler(PGRAPHState *pg)
{
    PGRAPHVkState *r = pg->vk_renderer_state;

    VkSamplerCreateInfo sampler_create_info = {
        .sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO,
        .magFilter = VK_FILTER_NEAREST,
        .minFilter = VK_FILTER_NEAREST,
        .addressModeU = VK_SAMPLER_ADDRESS_MODE_REPEAT,
        .addressModeV = VK_SAMPLER_ADDRESS_MODE_REPEAT,
        .addressModeW = VK_SAMPLER_ADDRESS_MODE_REPEAT,
        .anisotropyEnable = VK_FALSE,
        .borderColor = VK_BORDER_COLOR_INT_OPAQUE_WHITE,
        .unnormalizedCoordinates = VK_FALSE,
        .compareEnable = VK_FALSE,
        .compareOp = VK_COMPARE_OP_ALWAYS,
        .mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST,
    };

    VK_CHECK(vkCreateSampler(r->device, &sampler_create_info, NULL,
                             &r->display.sampler));
}

static void destroy_surface_sampler(PGRAPHState *pg)
{
    PGRAPHVkState *r = pg->vk_renderer_state;

    vkDestroySampler(r->device, r->display.sampler, NULL);
    r->display.sampler = VK_NULL_HANDLE;
}

void pgraph_vk_init_display(PGRAPHState *pg)
{
    PGRAPHVkState *r = pg->vk_renderer_state;
    memset(&r->display.gamma, 0, sizeof(r->display.gamma));
    memset(r->display.gamma_uploaded, 0, sizeof(r->display.gamma_uploaded));
    create_descriptor_pool(pg);
    create_descriptor_set_layout(pg);
    create_descriptor_sets(pg);
    create_render_pass(pg);
    create_display_pipeline(pg);
    create_surface_sampler(pg);
    /* Compile fixed overlay work and allocate descriptors before gameplay;
     * source/image bindings remain deferred until the first upload. */
    pgraph_vk_pvideo_init(pg);
    create_pvideo_sampler(pg);
    /* Fixed-size sync resources do not depend on the first frame's mode. */
    if (on_frontend_device()) {
        create_frame_sync(pg);
    }
}

void pgraph_vk_finalize_display(PGRAPHState *pg)
{
    PGRAPHVkState *r = pg->vk_renderer_state;

    /* Retire display reads before destroying any of their input images. */
    destroy_frame_sync(pg);
    pgraph_vk_pvideo_finalize(pg);
    destroy_pvideo_image(pg);

    if (r->display.image != VK_NULL_HANDLE) {
        destroy_current_display_image(pg);
    }
    destroy_frame_images(pg);

    destroy_surface_sampler(pg);
    destroy_display_pipeline(pg);
    destroy_render_pass(pg);
    destroy_descriptor_set_layout(pg);
    destroy_descriptor_pool(pg);
}


/* The scanout moved (PCRTC_START), or the frontend found nothing new and
 * asks for another look: the display is drawn again when the front buffer
 * is another surface, or one drawn to since, or carries the video
 * overlay (read from guest RAM at each draw). On this thread, from
 * process_pending. */
void pgraph_vk_present_scanout(NV2AState *d)
{
    PGRAPHState *pg = &d->pgraph;
    PGRAPHVkState *r = pg->vk_renderer_state;
    PGRAPHVkDisplayState *disp = &r->display;

    if (!on_frontend_device() || pfifo_scanout_held(d)) {
        return;
    }
    VGADisplayParams vga_display_params;
    d->vga.get_params(&d->vga, &vga_display_params);
    SurfaceBinding *surface = pgraph_vk_surface_get_within(
        d, d->pcrtc.start + vga_display_params.line_offset);
    if (surface == NULL || !surface->color) {
        surface = pgraph_vk_compose_scanout(d);
    }
    if (surface == NULL || !surface->color || !surface->width ||
        !surface->height) {
        return;
    }
    /* On screen: not an old surface to expire (expire_old_surfaces), even
     * when the game shows it without drawing to it - a loading screen, a
     * movie the CPU writes. The display path of retro_run did this at each
     * frame before the display was drawn here. */
    surface->frame_time = pg->frame_time;

    if (r->motion && !surface->native_resolution) {
        /* The picture at the scale nearest the height the frontend's
         * upscaler asks for, whatever the Internal Resolution option says:
         * every surface over again at that scale, when it changes
         * (surface.c pgraph_vk_reload_surface_scale_factor) */
        unsigned lines = (unsigned)retro_atomic_load_relaxed_int(
                             &xemu_libretro_vk_render_dims) & 0xffff;
        unsigned want = r->motion_scale;

        if (lines) {
            unsigned most = (unsigned)retro_atomic_load_relaxed_int(
                                &xemu_libretro_vk_render_max);

            want = (lines + surface->height / 2) / surface->height;
            want = MIN(MAX(want, 1), r->reserved_surface_scale);
            /* a frame larger than the upscaler takes is shown as it is */
            while (want > 1 && most &&
                   (surface->width * want > most >> 16 ||
                    surface->height * want > (most & 0xffff))) {
                want--;
            }
        }
        if (want != r->motion_scale) {
            r->motion_scale = want;
            r->motion_reset = true;
            if (want != pg->surface_scale_factor) {
                retro_atomic_store_relaxed_int(&pg->flush_pending, 1);
            }
        }
    }

    /* The same picture as the last one drawn: the same surface, nothing
     * drawn to it nor written by the CPU since, the same display mode, no
     * video overlay (read from guest RAM at each draw) in it or in the
     * one before */
    unsigned int width = 0, height = 0;
    d->vga.get_resolution(&d->vga, (int *)&width, (int *)&height);
    const bool interlaced = d->vga.cr[NV_PRMCIO_INTERLACE_MODE] !=
                            NV_PRMCIO_INTERLACE_MODE_DISABLED;
    bool gamma_changed = update_gamma(disp);
    if (!gamma_changed && !disp->retry_pending &&
        surface->vram_addr == disp->last_surface_addr &&
        surface->draw_time == disp->draw_time &&
        !surface->upload_pending &&
        vga_display_params.line_offset == disp->last_line_offset &&
        width == disp->last_mode_width && height == disp->last_mode_height &&
        interlaced == disp->last_interlaced &&
        pg->surface_scale_factor == disp->last_scale &&
        !disp->last_pvideo && !get_pvideo_state(pg).enabled) {
        return;
    }
    disp->last_pvideo = get_pvideo_state(pg).enabled;
    disp->last_line_offset = vga_display_params.line_offset;
    disp->last_mode_width = width;
    disp->last_mode_height = height;
    disp->last_interlaced = interlaced;
    disp->last_scale = pg->surface_scale_factor;
    pgraph_vk_render_display(pg, surface);
}

void pgraph_vk_render_display(PGRAPHState *pg, SurfaceBinding *surface)
{
    NV2AState *d = container_of(pg, NV2AState, pgraph);
    PGRAPHVkState *r = pg->vk_renderer_state;

    VGADisplayParams vga_display_params;
    d->vga.get_params(&d->vga, &vga_display_params);

    if (!surface) {
        surface = pgraph_vk_surface_get_within(
            d, d->pcrtc.start + vga_display_params.line_offset);
    }
    if (surface == NULL || !surface->color) {
        surface = pgraph_vk_compose_scanout(d);
    }
    if (surface == NULL || !surface->color || !surface->width ||
        !surface->height) {
        return;
    }

    unsigned int width = 0, height = 0;
    d->vga.get_resolution(&d->vga, (int *)&width, (int *)&height);

    /* Adjust viewport height for interlaced mode, used only in 1080i */
    if (d->vga.cr[NV_PRMCIO_INTERLACE_MODE] != NV_PRMCIO_INTERLACE_MODE_DISABLED) {
        height *= 2;
    }

    /* Clamp display to surface dimensions when CRTC area exceeds the
     * framebuffer (e.g. PAL 720x576 CRTC with 640x480 render target).
     * On real hardware the TV encoder fills the overscan with black;
     * xemu has no TV encoder so we just match the surface size. */
    if (width > surface->width)   width  = surface->width;
    if (height > surface->height) height = surface->height;

    pgraph_apply_scaling_factor(pg, &width, &height);
    if (r->motion && surface->mv_image) {
        /* the frame as large as it was drawn, as its motion vectors and
         * depth are: the frontend's upscaler takes the three together */
        width = surface->image_ci.extent.width;
        height = surface->image_ci.extent.height;
    }

    PGRAPHVkDisplayState *disp = &r->display;
    if (on_frontend_device()) {
        /* no display image: the frame images are the render targets */
        disp->width = width;
        disp->height = height;
        assert(disp->frame_pool != VK_NULL_HANDLE);
    } else
    if (!disp->image || disp->width != width || disp->height != height) {
        create_display_image(pg, width, height);
    }

    render_display(pg, surface);
}
