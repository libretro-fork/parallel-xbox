/* SPDX-License-Identifier: LGPL-2.1-or-later */
/* Immutable descriptor-free clear stages live until drained renderer teardown.
 * Creation is optional and confined to initialization, never a clear/draw. */
static void shader_objects_clear_finish(PGRAPHVkState *r)
{
    if (r->shader_objects.clear_vertex)
        vkDestroyShaderEXT(r->device, r->shader_objects.clear_vertex, NULL);
    if (r->shader_objects.clear_fragment)
        vkDestroyShaderEXT(r->device, r->shader_objects.clear_fragment, NULL);
    r->shader_objects.clear_vertex = r->shader_objects.clear_fragment = VK_NULL_HANDLE;
    r->shader_objects.clear_draw = r->shader_objects.clear_used = false;
}

static void shader_objects_clear_init(PGRAPHVkState *r)
{
    if (!r->shader_objects.enabled || !vkCreateShadersEXT || !vkDestroyShaderEXT)
        return;
    SpvStaticModule words[2] = { pgraph_spv_fullscreen_vertex(),
                                 pgraph_spv_solid_fragment() };
    VkShaderEXT *objects[2] = { &r->shader_objects.clear_vertex,
                               &r->shader_objects.clear_fragment };
    for (unsigned i = 0; i < 2; i++) {
        VkShaderCreateInfoEXT info = {
            .sType = VK_STRUCTURE_TYPE_SHADER_CREATE_INFO_EXT,
            .stage = i ? VK_SHADER_STAGE_FRAGMENT_BIT : VK_SHADER_STAGE_VERTEX_BIT,
            .nextStage = i ? 0 : VK_SHADER_STAGE_FRAGMENT_BIT,
            .codeType = VK_SHADER_CODE_TYPE_SPIRV_EXT,
            .codeSize = words[i].num_words * sizeof(uint32_t),
            .pCode = words[i].words, .pName = "main",
        };
        if (vkCreateShadersEXT(r->device, 1, &info, NULL, objects[i]) != VK_SUCCESS) {
            shader_objects_clear_finish(r);
            return;
        }
    }
}

/* Match create_clear_pipeline, not guest drawing registers. In particular its
 * triangle also writes depth/stencil before the explicit attachment clears. */
static void shader_objects_bind_clear(PGRAPHState *pg)
{
    PGRAPHVkState *r = pg->vk_renderer_state;
    VkCommandBuffer cmd = r->command_buffer;
    assert(r->shader_objects.clear_draw && r->shader_objects.rendering);
    VkShaderStageFlagBits stages[5];
    VkShaderEXT objects[5];
    unsigned n = 0;
    stages[n] = VK_SHADER_STAGE_VERTEX_BIT;
    objects[n++] = r->shader_objects.clear_vertex;
    if (r->shader_objects.features.tessellationShader) {
        stages[n] = VK_SHADER_STAGE_TESSELLATION_CONTROL_BIT;
        objects[n++] = VK_NULL_HANDLE;
        stages[n] = VK_SHADER_STAGE_TESSELLATION_EVALUATION_BIT;
        objects[n++] = VK_NULL_HANDLE;
    }
    if (r->shader_objects.features.geometryShader) {
        stages[n] = VK_SHADER_STAGE_GEOMETRY_BIT;
        objects[n++] = VK_NULL_HANDLE;
    }
    stages[n] = VK_SHADER_STAGE_FRAGMENT_BIT;
    objects[n++] = r->shader_objects.clear_fragment;
    vkCmdBindShadersEXT(cmd, n, stages, objects);
    r->shader_objects.bound = true;
    r->shader_objects.clear_used = true;

    unsigned width = pg->surface_binding_dim.width;
    unsigned height = pg->surface_binding_dim.height;
    pgraph_apply_scaling_factor(pg, &width, &height);
    VkViewport viewport = { .width = width, .height = height, .minDepth = 0, .maxDepth = 1 };
    VkRect2D scissor = { .extent = { width, height } };
    vkCmdSetViewportWithCountEXT(cmd, 1, &viewport);
    vkCmdSetScissorWithCountEXT(cmd, 1, &scissor);
    vkCmdSetVertexInputEXT(cmd, 0, NULL, 0, NULL);
    vkCmdSetPrimitiveTopologyEXT(cmd, VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST);
    vkCmdSetPrimitiveRestartEnableEXT(cmd, VK_FALSE);
    vkCmdSetRasterizerDiscardEnableEXT(cmd, VK_FALSE);
    vkCmdSetPolygonModeEXT(cmd, VK_POLYGON_MODE_FILL);
    vkCmdSetCullModeEXT(cmd, VK_CULL_MODE_BACK_BIT);
    vkCmdSetFrontFaceEXT(cmd, VK_FRONT_FACE_CLOCKWISE);
    vkCmdSetLineWidth(cmd, 1.0f);
    vkCmdSetDepthBiasEnableEXT(cmd, VK_FALSE);
    vkCmdSetDepthBias(cmd, 0, 0, 0);
    if (r->shader_objects.features.depthClamp)
        vkCmdSetDepthClampEnableEXT(cmd, VK_FALSE);
    vkCmdSetRasterizationSamplesEXT(cmd, VK_SAMPLE_COUNT_1_BIT);
    VkSampleMask sample_mask = ~0u;
    vkCmdSetSampleMaskEXT(cmd, VK_SAMPLE_COUNT_1_BIT, &sample_mask);
    vkCmdSetAlphaToCoverageEnableEXT(cmd, VK_FALSE);
    if (r->shader_objects.features.alphaToOne)
        vkCmdSetAlphaToOneEnableEXT(cmd, VK_FALSE);
    if (r->shader_objects.features.logicOp) {
        vkCmdSetLogicOpEnableEXT(cmd, VK_FALSE);
        vkCmdSetLogicOpEXT(cmd, VK_LOGIC_OP_COPY);
    }
    vkCmdSetDepthTestEnableEXT(cmd, r->zeta_binding != NULL);
    vkCmdSetDepthWriteEnableEXT(cmd, r->zeta_binding &&
        (r->clear_parameter & NV097_CLEAR_SURFACE_Z));
    vkCmdSetDepthCompareOpEXT(cmd, VK_COMPARE_OP_ALWAYS);
    if (r->shader_objects.features.depthBounds) {
        vkCmdSetDepthBoundsTestEnableEXT(cmd, VK_FALSE);
        vkCmdSetDepthBounds(cmd, 0, 1);
    }
    bool stencil = r->zeta_binding &&
        (r->clear_parameter & NV097_CLEAR_SURFACE_STENCIL);
    vkCmdSetStencilTestEnableEXT(cmd, stencil);
    vkCmdSetStencilOpEXT(cmd, VK_STENCIL_FACE_FRONT_AND_BACK,
        VK_STENCIL_OP_REPLACE, VK_STENCIL_OP_REPLACE, VK_STENCIL_OP_REPLACE,
        VK_COMPARE_OP_ALWAYS);
    vkCmdSetStencilCompareMask(cmd, VK_STENCIL_FACE_FRONT_AND_BACK, 0xff);
    vkCmdSetStencilWriteMask(cmd, VK_STENCIL_FACE_FRONT_AND_BACK, 0xff);
    vkCmdSetStencilReference(cmd, VK_STENCIL_FACE_FRONT_AND_BACK, 0xff);
    VkColorComponentFlags mask = 0;
    if (r->clear_parameter & NV097_CLEAR_SURFACE_R) mask |= VK_COLOR_COMPONENT_R_BIT;
    if (r->clear_parameter & NV097_CLEAR_SURFACE_G) mask |= VK_COLOR_COMPONENT_G_BIT;
    if (r->clear_parameter & NV097_CLEAR_SURFACE_B) mask |= VK_COLOR_COMPONENT_B_BIT;
    if (r->clear_parameter & NV097_CLEAR_SURFACE_A) mask |= VK_COLOR_COMPONENT_A_BIT;
    VkBool32 blend = VK_TRUE;
    VkColorBlendEquationEXT equation = {
        .srcColorBlendFactor = VK_BLEND_FACTOR_CONSTANT_COLOR,
        .dstColorBlendFactor = VK_BLEND_FACTOR_ZERO,
        .colorBlendOp = VK_BLEND_OP_ADD,
        .srcAlphaBlendFactor = VK_BLEND_FACTOR_CONSTANT_ALPHA,
        .dstAlphaBlendFactor = VK_BLEND_FACTOR_ZERO,
        .alphaBlendOp = VK_BLEND_OP_ADD,
    };
    vkCmdSetColorWriteMaskEXT(cmd, 0, 1, &mask);
    vkCmdSetColorBlendEnableEXT(cmd, 0, 1, &blend);
    vkCmdSetColorBlendEquationEXT(cmd, 0, 1, &equation);
    /* The clear command supplies its exact rectangle and blend constants.
     * Force all guest state back on the next ordinary draw. */
    r->dyn_last.valid = r->vi_last.valid = false;
}
