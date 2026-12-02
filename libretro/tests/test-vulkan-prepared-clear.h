/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Shared oracle's native mode types/dispatch, followed by modeled callers. */
typedef struct ShaderModuleInfo {
    int refcnt;
    uint64_t identity;
    VkShaderModule module;
    VkShaderEXT shader_object;
    VkShaderStageFlagBits stage;
    struct ShaderModuleInfo *object_gpu_next;
    uint32_t object_retire_after;
    bool object_gpu_ref;
    void *layouts;
} ShaderModuleInfo;
typedef struct {
    bool shader_object_route;
    struct {
        ShaderModuleInfo *module_info;
    } vsh, geom, psh;
    struct {
        struct {
            unsigned polygon_front_mode;
        } geom;
    } state;
} ShaderBinding;
#define g_malloc0(n) calloc(1, (n))
#define g_free free
static PFN_vkCmdBeginRendering native_vkCmdBeginRendering;
#define vkCmdBeginRendering native_vkCmdBeginRendering
static PFN_vkCmdBindShadersEXT native_vkCmdBindShadersEXT;
#define vkCmdBindShadersEXT native_vkCmdBindShadersEXT
static PFN_vkCmdSetAlphaToCoverageEnableEXT
    native_vkCmdSetAlphaToCoverageEnableEXT;
#define vkCmdSetAlphaToCoverageEnableEXT native_vkCmdSetAlphaToCoverageEnableEXT
static PFN_vkCmdSetAlphaToOneEnableEXT native_vkCmdSetAlphaToOneEnableEXT;
#define vkCmdSetAlphaToOneEnableEXT native_vkCmdSetAlphaToOneEnableEXT
static PFN_vkCmdSetColorBlendEnableEXT native_vkCmdSetColorBlendEnableEXT;
#define vkCmdSetColorBlendEnableEXT native_vkCmdSetColorBlendEnableEXT
static PFN_vkCmdSetColorBlendEquationEXT native_vkCmdSetColorBlendEquationEXT;
#define vkCmdSetColorBlendEquationEXT native_vkCmdSetColorBlendEquationEXT
static PFN_vkCmdSetColorWriteMaskEXT native_vkCmdSetColorWriteMaskEXT;
#define vkCmdSetColorWriteMaskEXT native_vkCmdSetColorWriteMaskEXT
static PFN_vkCmdSetCullModeEXT native_vkCmdSetCullModeEXT;
#define vkCmdSetCullModeEXT native_vkCmdSetCullModeEXT
static PFN_vkCmdSetDepthBiasEnableEXT native_vkCmdSetDepthBiasEnableEXT;
#define vkCmdSetDepthBiasEnableEXT native_vkCmdSetDepthBiasEnableEXT
static PFN_vkCmdSetDepthBoundsTestEnableEXT
    native_vkCmdSetDepthBoundsTestEnableEXT;
#define vkCmdSetDepthBoundsTestEnableEXT native_vkCmdSetDepthBoundsTestEnableEXT
static PFN_vkCmdSetDepthClampEnableEXT native_vkCmdSetDepthClampEnableEXT;
#define vkCmdSetDepthClampEnableEXT native_vkCmdSetDepthClampEnableEXT
static PFN_vkCmdSetDepthCompareOpEXT native_vkCmdSetDepthCompareOpEXT;
#define vkCmdSetDepthCompareOpEXT native_vkCmdSetDepthCompareOpEXT
static PFN_vkCmdSetDepthTestEnableEXT native_vkCmdSetDepthTestEnableEXT;
#define vkCmdSetDepthTestEnableEXT native_vkCmdSetDepthTestEnableEXT
static PFN_vkCmdSetDepthWriteEnableEXT native_vkCmdSetDepthWriteEnableEXT;
#define vkCmdSetDepthWriteEnableEXT native_vkCmdSetDepthWriteEnableEXT
static PFN_vkCmdSetFrontFaceEXT native_vkCmdSetFrontFaceEXT;
#define vkCmdSetFrontFaceEXT native_vkCmdSetFrontFaceEXT
static PFN_vkCmdSetLogicOpEXT native_vkCmdSetLogicOpEXT;
#define vkCmdSetLogicOpEXT native_vkCmdSetLogicOpEXT
static PFN_vkCmdSetLogicOpEnableEXT native_vkCmdSetLogicOpEnableEXT;
#define vkCmdSetLogicOpEnableEXT native_vkCmdSetLogicOpEnableEXT
static PFN_vkCmdSetPolygonModeEXT native_vkCmdSetPolygonModeEXT;
#define vkCmdSetPolygonModeEXT native_vkCmdSetPolygonModeEXT
static PFN_vkCmdSetPrimitiveRestartEnableEXT
    native_vkCmdSetPrimitiveRestartEnableEXT;
#define vkCmdSetPrimitiveRestartEnableEXT \
    native_vkCmdSetPrimitiveRestartEnableEXT
static PFN_vkCmdSetPrimitiveTopologyEXT native_vkCmdSetPrimitiveTopologyEXT;
#define vkCmdSetPrimitiveTopologyEXT native_vkCmdSetPrimitiveTopologyEXT
static PFN_vkCmdSetRasterizationSamplesEXT
    native_vkCmdSetRasterizationSamplesEXT;
#define vkCmdSetRasterizationSamplesEXT native_vkCmdSetRasterizationSamplesEXT
static PFN_vkCmdSetRasterizerDiscardEnableEXT
    native_vkCmdSetRasterizerDiscardEnableEXT;
#define vkCmdSetRasterizerDiscardEnableEXT \
    native_vkCmdSetRasterizerDiscardEnableEXT
static PFN_vkCmdSetSampleMaskEXT native_vkCmdSetSampleMaskEXT;
#define vkCmdSetSampleMaskEXT native_vkCmdSetSampleMaskEXT
static PFN_vkCmdSetScissorWithCountEXT native_vkCmdSetScissorWithCountEXT;
#define vkCmdSetScissorWithCountEXT native_vkCmdSetScissorWithCountEXT
static PFN_vkCmdSetStencilTestEnableEXT native_vkCmdSetStencilTestEnableEXT;
#define vkCmdSetStencilTestEnableEXT native_vkCmdSetStencilTestEnableEXT
static PFN_vkCmdSetVertexInputEXT native_vkCmdSetVertexInputEXT;
#define vkCmdSetVertexInputEXT native_vkCmdSetVertexInputEXT
static PFN_vkCmdSetViewportWithCountEXT native_vkCmdSetViewportWithCountEXT;
#define vkCmdSetViewportWithCountEXT native_vkCmdSetViewportWithCountEXT
static PFN_vkCreateShadersEXT native_vkCreateShadersEXT;
#define vkCreateShadersEXT native_vkCreateShadersEXT
static PFN_vkDestroyShaderEXT native_vkDestroyShaderEXT;
#define vkDestroyShaderEXT native_vkDestroyShaderEXT
static VkShaderEXT last_bound_vertex;
static void counted_native_bind(VkCommandBuffer cmd, uint32_t count,
                                const VkShaderStageFlagBits *stages,
                                const VkShaderEXT *objects)
{
    for (unsigned i = 0; i < count; i++)
        if (stages[i] == VK_SHADER_STAGE_VERTEX_BIT)
            last_bound_vertex = objects[i];
    native_vkCmdBindShadersEXT(cmd, count, stages, objects);
}
#undef vkCmdBindShadersEXT
#define vkCmdBindShadersEXT counted_native_bind
static unsigned native_creations, native_attempts, fail_native;
static VkResult counted_native_create(VkDevice device, uint32_t count,
                                      const VkShaderCreateInfoEXT *info,
                                      const VkAllocationCallbacks *allocator,
                                      VkShaderEXT *objects)
{
    native_attempts++;
    if (fail_native && native_attempts == fail_native)
        return VK_ERROR_OUT_OF_HOST_MEMORY;
    native_creations += count;
    return native_vkCreateShadersEXT(device, count, info, allocator, objects);
}
#undef vkCreateShadersEXT
#define vkCreateShadersEXT counted_native_create
static void load_dispatch(VkDevice device)
{
    native_vkCmdBeginRendering = (PFN_vkCmdBeginRendering)vkGetDeviceProcAddr(
        device, "vkCmdBeginRendering");
    if (!native_vkCmdBeginRendering)
        abort();
    native_vkCmdBindShadersEXT = (PFN_vkCmdBindShadersEXT)vkGetDeviceProcAddr(
        device, "vkCmdBindShadersEXT");
    if (!native_vkCmdBindShadersEXT)
        abort();
    native_vkCmdSetAlphaToCoverageEnableEXT =
        (PFN_vkCmdSetAlphaToCoverageEnableEXT)vkGetDeviceProcAddr(
            device, "vkCmdSetAlphaToCoverageEnableEXT");
    if (!native_vkCmdSetAlphaToCoverageEnableEXT)
        abort();
    native_vkCmdSetAlphaToOneEnableEXT =
        (PFN_vkCmdSetAlphaToOneEnableEXT)vkGetDeviceProcAddr(
            device, "vkCmdSetAlphaToOneEnableEXT");
    if (!native_vkCmdSetAlphaToOneEnableEXT)
        abort();
    native_vkCmdSetColorBlendEnableEXT =
        (PFN_vkCmdSetColorBlendEnableEXT)vkGetDeviceProcAddr(
            device, "vkCmdSetColorBlendEnableEXT");
    if (!native_vkCmdSetColorBlendEnableEXT)
        abort();
    native_vkCmdSetColorBlendEquationEXT =
        (PFN_vkCmdSetColorBlendEquationEXT)vkGetDeviceProcAddr(
            device, "vkCmdSetColorBlendEquationEXT");
    if (!native_vkCmdSetColorBlendEquationEXT)
        abort();
    native_vkCmdSetColorWriteMaskEXT =
        (PFN_vkCmdSetColorWriteMaskEXT)vkGetDeviceProcAddr(
            device, "vkCmdSetColorWriteMaskEXT");
    if (!native_vkCmdSetColorWriteMaskEXT)
        abort();
    native_vkCmdSetCullModeEXT = (PFN_vkCmdSetCullModeEXT)vkGetDeviceProcAddr(
        device, "vkCmdSetCullModeEXT");
    if (!native_vkCmdSetCullModeEXT)
        abort();
    native_vkCmdSetDepthBiasEnableEXT =
        (PFN_vkCmdSetDepthBiasEnableEXT)vkGetDeviceProcAddr(
            device, "vkCmdSetDepthBiasEnableEXT");
    if (!native_vkCmdSetDepthBiasEnableEXT)
        abort();
    native_vkCmdSetDepthBoundsTestEnableEXT =
        (PFN_vkCmdSetDepthBoundsTestEnableEXT)vkGetDeviceProcAddr(
            device, "vkCmdSetDepthBoundsTestEnableEXT");
    if (!native_vkCmdSetDepthBoundsTestEnableEXT)
        abort();
    native_vkCmdSetDepthClampEnableEXT =
        (PFN_vkCmdSetDepthClampEnableEXT)vkGetDeviceProcAddr(
            device, "vkCmdSetDepthClampEnableEXT");
    if (!native_vkCmdSetDepthClampEnableEXT)
        abort();
    native_vkCmdSetDepthCompareOpEXT =
        (PFN_vkCmdSetDepthCompareOpEXT)vkGetDeviceProcAddr(
            device, "vkCmdSetDepthCompareOpEXT");
    if (!native_vkCmdSetDepthCompareOpEXT)
        abort();
    native_vkCmdSetDepthTestEnableEXT =
        (PFN_vkCmdSetDepthTestEnableEXT)vkGetDeviceProcAddr(
            device, "vkCmdSetDepthTestEnableEXT");
    if (!native_vkCmdSetDepthTestEnableEXT)
        abort();
    native_vkCmdSetDepthWriteEnableEXT =
        (PFN_vkCmdSetDepthWriteEnableEXT)vkGetDeviceProcAddr(
            device, "vkCmdSetDepthWriteEnableEXT");
    if (!native_vkCmdSetDepthWriteEnableEXT)
        abort();
    native_vkCmdSetFrontFaceEXT = (PFN_vkCmdSetFrontFaceEXT)vkGetDeviceProcAddr(
        device, "vkCmdSetFrontFaceEXT");
    if (!native_vkCmdSetFrontFaceEXT)
        abort();
    native_vkCmdSetLogicOpEXT = (PFN_vkCmdSetLogicOpEXT)vkGetDeviceProcAddr(
        device, "vkCmdSetLogicOpEXT");
    if (!native_vkCmdSetLogicOpEXT)
        abort();
    native_vkCmdSetLogicOpEnableEXT =
        (PFN_vkCmdSetLogicOpEnableEXT)vkGetDeviceProcAddr(
            device, "vkCmdSetLogicOpEnableEXT");
    if (!native_vkCmdSetLogicOpEnableEXT)
        abort();
    native_vkCmdSetPolygonModeEXT =
        (PFN_vkCmdSetPolygonModeEXT)vkGetDeviceProcAddr(
            device, "vkCmdSetPolygonModeEXT");
    if (!native_vkCmdSetPolygonModeEXT)
        abort();
    native_vkCmdSetPrimitiveRestartEnableEXT =
        (PFN_vkCmdSetPrimitiveRestartEnableEXT)vkGetDeviceProcAddr(
            device, "vkCmdSetPrimitiveRestartEnableEXT");
    if (!native_vkCmdSetPrimitiveRestartEnableEXT)
        abort();
    native_vkCmdSetPrimitiveTopologyEXT =
        (PFN_vkCmdSetPrimitiveTopologyEXT)vkGetDeviceProcAddr(
            device, "vkCmdSetPrimitiveTopologyEXT");
    if (!native_vkCmdSetPrimitiveTopologyEXT)
        abort();
    native_vkCmdSetRasterizationSamplesEXT =
        (PFN_vkCmdSetRasterizationSamplesEXT)vkGetDeviceProcAddr(
            device, "vkCmdSetRasterizationSamplesEXT");
    if (!native_vkCmdSetRasterizationSamplesEXT)
        abort();
    native_vkCmdSetRasterizerDiscardEnableEXT =
        (PFN_vkCmdSetRasterizerDiscardEnableEXT)vkGetDeviceProcAddr(
            device, "vkCmdSetRasterizerDiscardEnableEXT");
    if (!native_vkCmdSetRasterizerDiscardEnableEXT)
        abort();
    native_vkCmdSetSampleMaskEXT =
        (PFN_vkCmdSetSampleMaskEXT)vkGetDeviceProcAddr(device,
                                                       "vkCmdSetSampleMaskEXT");
    if (!native_vkCmdSetSampleMaskEXT)
        abort();
    native_vkCmdSetScissorWithCountEXT =
        (PFN_vkCmdSetScissorWithCountEXT)vkGetDeviceProcAddr(
            device, "vkCmdSetScissorWithCountEXT");
    if (!native_vkCmdSetScissorWithCountEXT)
        abort();
    native_vkCmdSetStencilTestEnableEXT =
        (PFN_vkCmdSetStencilTestEnableEXT)vkGetDeviceProcAddr(
            device, "vkCmdSetStencilTestEnableEXT");
    if (!native_vkCmdSetStencilTestEnableEXT)
        abort();
    native_vkCmdSetVertexInputEXT =
        (PFN_vkCmdSetVertexInputEXT)vkGetDeviceProcAddr(
            device, "vkCmdSetVertexInputEXT");
    if (!native_vkCmdSetVertexInputEXT)
        abort();
    native_vkCmdSetViewportWithCountEXT =
        (PFN_vkCmdSetViewportWithCountEXT)vkGetDeviceProcAddr(
            device, "vkCmdSetViewportWithCountEXT");
    if (!native_vkCmdSetViewportWithCountEXT)
        abort();
    native_vkCreateShadersEXT = (PFN_vkCreateShadersEXT)vkGetDeviceProcAddr(
        device, "vkCreateShadersEXT");
    if (!native_vkCreateShadersEXT)
        abort();
    native_vkDestroyShaderEXT = (PFN_vkDestroyShaderEXT)vkGetDeviceProcAddr(
        device, "vkDestroyShaderEXT");
    if (!native_vkDestroyShaderEXT)
        abort();
}
/* METHODS */
static void pgraph_vk_unref_shader_module(PGRAPHVkState *r,
                                          ShaderModuleInfo *owner);
static void shader_objects_bind_clear(PGRAPHState *pg);
static void shader_objects_bind_draw(PGRAPHState *pg);
static const VkPolygonMode pgraph_polygon_mode_vk_map[] = {
    VK_POLYGON_MODE_FILL
};
static bool dynamic_line_width(PGRAPHVkState *r, const void *state)
{
    return false;
}
static float clamp_line_width_to_device_limits(PGRAPHState *pg, float width)
{
    return width;
}
static void emit_dynamic_vertex_input(PGRAPHState *pg)
{
    vkCmdSetVertexInputEXT(pg->vk_renderer_state->command_buffer, 0, NULL, 0,
                           NULL);
}
static void bind_descriptor_sets(PGRAPHState *pg)
{
}
static void push_vertex_attr_values(PGRAPHState *pg)
{
}
/* Deterministic guest register model consumed by the actual ordinary binder. */
static void emit_dynamic_state(PGRAPHState *pg, bool force)
{
    PGRAPHVkState *r = pg->vk_renderer_state;
    assert(force); /* Utilities must invalidate the ordinary state snapshot. */
    VkCommandBuffer cmd = r->command_buffer;
    vkCmdSetCullModeEXT(cmd, VK_CULL_MODE_NONE);
    vkCmdSetFrontFaceEXT(cmd, VK_FRONT_FACE_CLOCKWISE);
    vkCmdSetDepthTestEnableEXT(cmd, VK_FALSE);
    vkCmdSetDepthWriteEnableEXT(cmd, VK_FALSE);
    vkCmdSetDepthCompareOpEXT(cmd, VK_COMPARE_OP_ALWAYS);
    if (r->shader_objects.features.depthBounds)
        vkCmdSetDepthBoundsTestEnableEXT(cmd, VK_FALSE);
    vkCmdSetStencilTestEnableEXT(cmd, VK_FALSE);
    vkCmdSetPrimitiveTopologyEXT(cmd, VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST);
    VkColorComponentFlags all = 15;
    VkBool32 blend = VK_TRUE;
    VkColorBlendEquationEXT equation = {
        .srcColorBlendFactor = VK_BLEND_FACTOR_CONSTANT_COLOR,
        .dstColorBlendFactor = VK_BLEND_FACTOR_ZERO,
        .colorBlendOp = VK_BLEND_OP_ADD,
        .srcAlphaBlendFactor = VK_BLEND_FACTOR_CONSTANT_ALPHA,
        .dstAlphaBlendFactor = VK_BLEND_FACTOR_ZERO,
        .alphaBlendOp = VK_BLEND_OP_ADD
    };
    vkCmdSetColorWriteMaskEXT(cmd, 0, 1, &all);
    vkCmdSetColorBlendEnableEXT(cmd, 0, 1, &blend);
    vkCmdSetColorBlendEquationEXT(cmd, 0, 1, &equation);
    float color[] = { pg->fixture_after ? 1 : 0, 1, 1,
                      pg->fixture_after ? 1 : 0 };
    vkCmdSetBlendConstants(cmd, color);
    r->dyn_last.valid = true;
}
static void shader_objects_begin_rendering(PGRAPHState *pg, unsigned w,
                                           unsigned h);
static void shader_objects_unbind(PGRAPHVkState *r);
static void pgraph_vk_destroy_shader_module(PGRAPHVkState *r,
                                            ShaderModuleInfo *owner);
static void pgraph_vk_shader_layouts_unref(void *layouts)
{
    assert(!layouts);
}
static VkShaderModule
pgraph_vk_create_shader_module_from_words(PGRAPHVkState *r,
                                          const uint32_t *words, size_t count)
{
    VkShaderModuleCreateInfo ci = {
        .sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO,
        .codeSize = count * sizeof(*words),
        .pCode = words
    };
    VkShaderModule module;
    VK_CHECK(vkCreateShaderModule(r->device, &ci, NULL, &module));
    return module;
}
static bool clear_needs_color_draw(PGRAPHVkState *r);
static void begin_draw(PGRAPHState *pg)
{
    PGRAPHVkState *r = pg->vk_renderer_state;
    assert(pg->clearing);
    pgraph_vk_ensure_not_in_render_pass(pg);
    begin_render_pass(pg);
    if (r->shader_objects.draw) {
        shader_objects_bind_clear(pg);
        assert(last_bound_vertex ==
               r->shader_objects.clear_vertex->shader_object);
    } else {
        assert(!clear_needs_color_draw(r));
        r->dyn_last.valid = r->vi_last.valid = false;
    }
}
static void end_draw(PGRAPHState *pg)
{
    pgraph_vk_ensure_not_in_render_pass(pg);
}
/* Actual ordinary binding/state dispatch with a deterministic guest register
 * model. The shaders have distinct native owners but share immutable test
 * words; no claim of guest shader translation or gameplay coverage is made. */
static void fixture_ordinary(PGRAPHState *pg, bool after)
{
    PGRAPHVkState *r = pg->vk_renderer_state;
    assert(!r->in_render_pass && !pg->clearing);
    pg->fixture_after = after;
    pg->surface_shape.clip_width = after ? 1 : pg->surface_binding_dim.width;
    pg->surface_shape.clip_height = after ? 1 : pg->surface_binding_dim.height;
    r->shader_objects.draw = true;
    shader_objects_begin_rendering(pg,
                                   pg->surface_binding_dim.width * pg->scale,
                                   pg->surface_binding_dim.height * pg->scale);
    shader_objects_bind_draw(pg);
    assert(last_bound_vertex ==
           r->shader_binding->vsh.module_info->shader_object);
    vkCmdDraw(r->command_buffer, 3, 1, 0, 0);
    r->shader_bindings_changed = false;
    pgraph_vk_ensure_not_in_render_pass(pg);
}
/* Releasing renderer publication cannot destroy recorded native consumers.
 * Bind without a draw so this lifecycle check does not alter the image oracle.
 */
static void fixture_release_inflight_clear(PGRAPHState *pg)
{
    PGRAPHVkState *r = pg->vk_renderer_state;
    pg->clearing = true;
    r->shader_objects.draw = true;
    shader_objects_begin_rendering(pg,
                                   pg->surface_binding_dim.width * pg->scale,
                                   pg->surface_binding_dim.height * pg->scale);
    shader_objects_bind_clear(pg);
    pgraph_vk_ensure_not_in_render_pass(pg);
    pg->clearing = false;
    ShaderModuleInfo *vertex = r->shader_objects.clear_vertex;
    ShaderModuleInfo *fragment = r->shader_objects.clear_fragment;
    r->shader_objects.clear_ready = false;
    r->shader_objects.clear_vertex = r->shader_objects.clear_fragment = NULL;
    pgraph_vk_unref_shader_module(r, vertex);
    pgraph_vk_unref_shader_module(r, fragment);
    assert(vertex->object_gpu_ref && fragment->object_gpu_ref);
    assert(vertex->refcnt == 1 && fragment->refcnt == 1);
    assert(r->shader_objects.live_objects == 4);
}
