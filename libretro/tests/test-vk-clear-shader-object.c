/* SPDX-License-Identifier: GPL-2.0-or-later */
#define VK_NO_PROTOTYPES
#include <vulkan/vulkan.h>
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "hw/xbox/nv2a/nv2a_regs.h"
#include "hw/xbox/nv2a/pgraph/spv/clear.h"
#define ARRAY_SIZE(a) (sizeof(a) / sizeof((a)[0]))
typedef struct ShaderModuleInfo {
    VkShaderEXT shader_object;
    unsigned uses;
} ShaderModuleInfo;
typedef struct ShaderBinding {
    struct {
        ShaderModuleInfo *module_info;
    } vsh, geom, psh;
    struct {
        struct {
            unsigned polygon_front_mode;
        } geom;
    } state;
    bool shader_object_route;
} ShaderBinding;
typedef struct Surface {
    unsigned unused;
} Surface;
typedef struct PGRAPHVkState {
    VkDevice device;
    VkCommandBuffer command_buffer;
    VkShaderModule quad_vert_module, solid_frag_module;
    ShaderBinding *shader_binding;
    Surface *zeta_binding;
    uint32_t clear_parameter;
    struct {
        bool enabled, bound, draw, rendering, clear_draw, clear_used;
        VkShaderEXT clear_vertex, clear_fragment;
        VkPhysicalDeviceFeatures features;
        void *gpu_owners;
    } shader_objects;
    struct {
        bool valid;
    } dyn_last, vi_last;
    bool shader_bindings_changed, in_command_buffer;
} PGRAPHVkState;
typedef struct PGRAPHState {
    PGRAPHVkState *vk_renderer_state;
    struct {
        unsigned width, height;
    } surface_binding_dim;
    struct {
        unsigned clip_x, clip_y, clip_width, clip_height;
    } surface_shape;
    float line_width, surface_scale_factor;
    bool host_flip_pending;
} PGRAPHState;
typedef struct NV2AState {
    PGRAPHState pgraph;
} NV2AState;
static const VkPolygonMode pgraph_polygon_mode_vk_map[] = {
    VK_POLYGON_MODE_FILL, VK_POLYGON_MODE_LINE
};
static PGRAPHVkState *active;
static PGRAPHState *active_pg;
static uint64_t states;
static unsigned scene, commands, creates, destroys, live, create_failure,
    descriptor_calls, push_calls, finish_calls, retire_calls, module_creates,
    module_destroys;
static bool failure_handle, drained, inflight, expect_force;
static VkShaderStageFlagBits stages_seen[5];
static VkShaderEXT objects_seen[5];
static unsigned stages_n;
static VkCommandBuffer current;
static uintptr_t next_handle = 100;
static bool handles[1024];
static void record(VkCommandBuffer cmd, unsigned bit)
{
    assert(cmd == current);
    states |= UINT64_C(1) << bit;
    commands++;
}
#define CAP(name, bit, type, expected)            \
    static void name(VkCommandBuffer cmd, type v) \
    {                                             \
        assert(v == (expected));                  \
        record(cmd, bit);                         \
    }
CAP(vkCmdSetRasterizerDiscardEnableEXT, 0, VkBool32, VK_FALSE)
CAP(vkCmdSetPrimitiveRestartEnableEXT, 1, VkBool32, VK_FALSE)
CAP(vkCmdSetPolygonModeEXT, 2, VkPolygonMode,
    scene ? VK_POLYGON_MODE_LINE : VK_POLYGON_MODE_FILL)
CAP(vkCmdSetRasterizationSamplesEXT, 3, VkSampleCountFlagBits,
    VK_SAMPLE_COUNT_1_BIT)
/* what is drawn has the margin of depth-margin.h, a clear none */
CAP(vkCmdSetDepthBiasEnableEXT, 5, VkBool32, scene ? VK_TRUE : VK_FALSE)
CAP(vkCmdSetAlphaToCoverageEnableEXT, 7, VkBool32, VK_FALSE)
CAP(vkCmdSetDepthClampEnableEXT, 8, VkBool32, scene ? VK_TRUE : VK_FALSE)
CAP(vkCmdSetAlphaToOneEnableEXT, 10, VkBool32, VK_FALSE)
CAP(vkCmdSetLogicOpEnableEXT, 11, VkBool32, VK_FALSE)
CAP(vkCmdSetLogicOpEXT, 12, VkLogicOp, VK_LOGIC_OP_COPY)
CAP(vkCmdSetPrimitiveTopologyEXT, 14, VkPrimitiveTopology,
    VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST)
CAP(vkCmdSetCullModeEXT, 15, VkCullModeFlags, VK_CULL_MODE_BACK_BIT)
CAP(vkCmdSetFrontFaceEXT, 16, VkFrontFace, VK_FRONT_FACE_CLOCKWISE)
CAP(vkCmdSetDepthTestEnableEXT, 17, VkBool32, active->zeta_binding != NULL)
CAP(vkCmdSetDepthWriteEnableEXT, 18, VkBool32,
    active->zeta_binding && !!(active->clear_parameter & NV097_CLEAR_SURFACE_Z))
CAP(vkCmdSetDepthCompareOpEXT, 19, VkCompareOp, VK_COMPARE_OP_ALWAYS)
CAP(vkCmdSetDepthBoundsTestEnableEXT, 20, VkBool32, VK_FALSE)
CAP(vkCmdSetStencilTestEnableEXT, 21, VkBool32,
    active->zeta_binding &&
        !!(active->clear_parameter & NV097_CLEAR_SURFACE_STENCIL))
static void vkCmdSetSampleMaskEXT(VkCommandBuffer c, VkSampleCountFlagBits n,
                                  const VkSampleMask *m)
{
    assert(n == VK_SAMPLE_COUNT_1_BIT && *m == ~0u);
    record(c, 4);
}
static void vkCmdSetDepthBias(VkCommandBuffer c, float a, float b, float d)
{
    assert(a == 0 && b == 0 && d == 0);
    record(c, 6);
}
static void vkCmdSetDepthBounds(VkCommandBuffer c, float a, float b)
{
    assert(active->shader_objects.features.depthBounds && a == 0 && b == 1);
    record(c, 9);
}
static void vkCmdSetLineWidth(VkCommandBuffer c, float w)
{
    assert(w == 1);
    record(c, 13);
}
static void
vkCmdSetVertexInputEXT(VkCommandBuffer c, uint32_t n,
                       const VkVertexInputBindingDescription2EXT *b, uint32_t m,
                       const VkVertexInputAttributeDescription2EXT *a)
{
    assert(!n && !b && !m && !a);
    record(c, 22);
}
static void vkCmdSetStencilOpEXT(VkCommandBuffer c, VkStencilFaceFlags f,
                                 VkStencilOp fail, VkStencilOp pass,
                                 VkStencilOp zfail, VkCompareOp compare)
{
    assert(f == VK_STENCIL_FACE_FRONT_AND_BACK &&
           fail == VK_STENCIL_OP_REPLACE && pass == fail && zfail == fail &&
           compare == VK_COMPARE_OP_ALWAYS);
    record(c, 23);
}
#define STENCIL(name, bit)                                                \
    static void name(VkCommandBuffer c, VkStencilFaceFlags f, uint32_t v) \
    {                                                                     \
        assert(f == VK_STENCIL_FACE_FRONT_AND_BACK && v == 0xff);         \
        record(c, bit);                                                   \
    }
STENCIL(vkCmdSetStencilCompareMask, 24)
STENCIL(vkCmdSetStencilWriteMask, 25)
STENCIL(vkCmdSetStencilReference, 26)
static VkColorComponentFlags expected_mask(void)
{
    VkColorComponentFlags m = 0;
    if (active->clear_parameter & NV097_CLEAR_SURFACE_R)
        m |= VK_COLOR_COMPONENT_R_BIT;
    if (active->clear_parameter & NV097_CLEAR_SURFACE_G)
        m |= VK_COLOR_COMPONENT_G_BIT;
    if (active->clear_parameter & NV097_CLEAR_SURFACE_B)
        m |= VK_COLOR_COMPONENT_B_BIT;
    if (active->clear_parameter & NV097_CLEAR_SURFACE_A)
        m |= VK_COLOR_COMPONENT_A_BIT;
    return m;
}
static void vkCmdSetColorWriteMaskEXT(VkCommandBuffer c, uint32_t first,
                                      uint32_t n,
                                      const VkColorComponentFlags *m)
{
    assert(!first && n == 1 && *m == expected_mask());
    record(c, 27);
}
static void vkCmdSetColorBlendEnableEXT(VkCommandBuffer c, uint32_t first,
                                        uint32_t n, const VkBool32 *b)
{
    assert(!first && n == 1 && *b == VK_TRUE);
    record(c, 28);
}
static void vkCmdSetColorBlendEquationEXT(VkCommandBuffer c, uint32_t first,
                                          uint32_t n,
                                          const VkColorBlendEquationEXT *q)
{
    assert(!first && n == 1 &&
           q->srcColorBlendFactor == VK_BLEND_FACTOR_CONSTANT_COLOR &&
           q->dstColorBlendFactor == VK_BLEND_FACTOR_ZERO &&
           q->colorBlendOp == VK_BLEND_OP_ADD &&
           q->srcAlphaBlendFactor == VK_BLEND_FACTOR_CONSTANT_ALPHA &&
           q->dstAlphaBlendFactor == VK_BLEND_FACTOR_ZERO &&
           q->alphaBlendOp == VK_BLEND_OP_ADD);
    record(c, 29);
}
static void vkCmdSetViewportWithCountEXT(VkCommandBuffer c, uint32_t n,
                                         const VkViewport *v)
{
    assert(n == 1 &&
           v->width == active_pg->surface_binding_dim.width *
                           active_pg->surface_scale_factor &&
           v->height == active_pg->surface_binding_dim.height *
                            active_pg->surface_scale_factor &&
           v->minDepth == 0 && v->maxDepth == 1);
    record(c, 30);
}
static void vkCmdSetScissorWithCountEXT(VkCommandBuffer c, uint32_t n,
                                        const VkRect2D *v)
{
    assert(n == 1);
    if (!scene)
        assert(v->offset.x == 0 && v->offset.y == 0 &&
               v->extent.width == active_pg->surface_binding_dim.width *
                                      active_pg->surface_scale_factor &&
               v->extent.height == active_pg->surface_binding_dim.height *
                                       active_pg->surface_scale_factor);
    record(c, 31);
}
static void vkCmdBindShadersEXT(VkCommandBuffer c, uint32_t n,
                                const VkShaderStageFlagBits *s,
                                const VkShaderEXT *o)
{
    assert(n <= 5);
    memcpy(stages_seen, s, n * sizeof(*s));
    memcpy(objects_seen, o, n * sizeof(*o));
    stages_n = n;
    inflight = true;
    drained = false;
    record(c, 32);
}
static void pgraph_apply_scaling_factor(PGRAPHState *p, unsigned *w,
                                        unsigned *h)
{
    *w *= p->surface_scale_factor;
    *h *= p->surface_scale_factor;
}
static void pgraph_apply_anti_aliasing_factor(PGRAPHState *p, unsigned *w,
                                              unsigned *h)
{
    (void)p;
    (void)w;
    (void)h;
}
static bool dynamic_line_width(PGRAPHVkState *r, const void *s)
{
    (void)r;
    (void)s;
    return false;
}
static float clamp_line_width_to_device_limits(PGRAPHState *p, float w)
{
    (void)p;
    return w;
}
static void pgraph_vk_shader_object_use(PGRAPHVkState *r, ShaderModuleInfo *m)
{
    (void)r;
    m->uses++;
}
static void emit_dynamic_state(PGRAPHState *p, bool force)
{
    assert(force == expect_force);
    p->vk_renderer_state->dyn_last.valid = true;
}
static void emit_dynamic_vertex_input(PGRAPHState *p)
{
    (void)p;
}
static void bind_descriptor_sets(PGRAPHState *p)
{
    (void)p;
    descriptor_calls++;
}
static void push_vertex_attr_values(PGRAPHState *p)
{
    (void)p;
    push_calls++;
}
static VkResult VKAPI_CALL fixture_create(VkDevice device, uint32_t n,
                                          const VkShaderCreateInfoEXT *i,
                                          const VkAllocationCallbacks *a,
                                          VkShaderEXT *out)
{
    (void)device;
    assert(n == 1 && !a &&
           i->sType == VK_STRUCTURE_TYPE_SHADER_CREATE_INFO_EXT && !i->pNext &&
           !i->flags && !strcmp(i->pName, "main") &&
           i->codeType == VK_SHADER_CODE_TYPE_SPIRV_EXT && !i->setLayoutCount &&
           !i->pSetLayouts && !i->pushConstantRangeCount &&
           !i->pPushConstantRanges && !i->pSpecializationInfo);
    creates++;
    unsigned stage = (creates - 1) % 2;
    SpvStaticModule code =
        stage ? pgraph_spv_solid_fragment() : pgraph_spv_fullscreen_vertex();
    assert(i->pCode == code.words && i->codeSize == code.num_words * 4 &&
           i->stage == (stage ? VK_SHADER_STAGE_FRAGMENT_BIT :
                                VK_SHADER_STAGE_VERTEX_BIT) &&
           i->nextStage == (stage ? 0 : VK_SHADER_STAGE_FRAGMENT_BIT));
    *out = VK_NULL_HANDLE;
    if (creates != create_failure || failure_handle) {
        assert(next_handle < 1024);
        handles[next_handle] = true;
        live++;
        *out = (VkShaderEXT)next_handle++;
    }
    return creates == create_failure ? VK_ERROR_OUT_OF_HOST_MEMORY : VK_SUCCESS;
}
static void VKAPI_CALL fixture_destroy(VkDevice device, VkShaderEXT s,
                                       const VkAllocationCallbacks *a)
{
    (void)device;
    assert(!a && s && handles[(uintptr_t)s] && (!inflight || drained));
    handles[(uintptr_t)s] = false;
    live--;
    destroys++;
}
static PFN_vkCreateShadersEXT vkCreateShadersEXT = fixture_create;
static PFN_vkDestroyShaderEXT vkDestroyShaderEXT = fixture_destroy;
static VkShaderModule
pgraph_vk_create_shader_module_from_words(PGRAPHVkState *r, const uint32_t *w,
                                          size_t n)
{
    (void)r;
    assert(w && n);
    module_creates++;
    return (VkShaderModule)(uintptr_t)(700 + module_creates);
}
static void vkDestroyShaderModule(VkDevice d, VkShaderModule s,
                                  const VkAllocationCallbacks *a)
{
    (void)d;
    (void)a;
    if (s)
        module_destroys++;
}
#define VK_FINISH_REASON_FLUSH 1
static void pgraph_vk_finish(PGRAPHState *p, int why)
{
    assert(why == 1);
    finish_calls++;
    drained = true;
    inflight = false;
    p->vk_renderer_state->in_command_buffer = false;
}
static void pgraph_vk_shader_objects_retire(PGRAPHVkState *r)
{
    assert(drained);
    retire_calls++;
    r->shader_objects.gpu_owners = NULL;
}
static void pgraph_vk_finalize_pipelines(PGRAPHState *p);
#define FINALIZE(name)               \
    static void name(PGRAPHState *p) \
    {                                \
        (void)p;                     \
    }
FINALIZE(pgraph_vk_finalize_display)
FINALIZE(pgraph_vk_finalize_unswizzle) FINALIZE(pgraph_vk_finalize_compute)
    FINALIZE(pgraph_vk_finalize_reports) FINALIZE(
        pgraph_vk_finalize_textures) FINALIZE(pgraph_vk_finalize_shaders)
        FINALIZE(pgraph_vk_finalize_surfaces) FINALIZE(
            pgraph_vk_finalize_command_buffers)
            FINALIZE(pgraph_vk_finalize_instance) static void pgraph_vk_finalize_buffers(
                NV2AState *d)
{
    (void)d;
}
static void pgraph_vk_image_pool_flush(PGRAPHVkState *r)
{
    (void)r;
}
#define g_free(p) ((void)(p))
/* PRODUCTION */
static void pgraph_vk_finalize_pipelines(PGRAPHState *p)
{
    finalize_clear_shaders(p);
}
static void reset_capture(void)
{
    states = commands = descriptor_calls = push_calls = 0;
}
static void stage_tuple(PGRAPHVkState *r, ShaderModuleInfo *v,
                        ShaderModuleInfo *g, ShaderModuleInfo *f, bool clear)
{
    unsigned n = 0;
    assert(stages_seen[n] == VK_SHADER_STAGE_VERTEX_BIT &&
           objects_seen[n++] ==
               (clear ? r->shader_objects.clear_vertex : v->shader_object));
    if (r->shader_objects.features.tessellationShader) {
        assert(stages_seen[n] == VK_SHADER_STAGE_TESSELLATION_CONTROL_BIT &&
               !objects_seen[n]);
        n++;
        assert(stages_seen[n] == VK_SHADER_STAGE_TESSELLATION_EVALUATION_BIT &&
               !objects_seen[n]);
        n++;
    }
    if (r->shader_objects.features.geometryShader) {
        assert(stages_seen[n] == VK_SHADER_STAGE_GEOMETRY_BIT &&
               objects_seen[n] == (clear ? VK_NULL_HANDLE : g->shader_object));
        n++;
    }
    assert(stages_seen[n] == VK_SHADER_STAGE_FRAGMENT_BIT &&
           objects_seen[n++] ==
               (clear ? r->shader_objects.clear_fragment : f->shader_object) &&
           n == stages_n);
}
static uint64_t clear_states(PGRAPHVkState *r)
{
    uint64_t all = (UINT64_C(1) << 33) - 1;
    if (!r->shader_objects.features.depthClamp)
        all &= ~(UINT64_C(1) << 8);
    if (!r->shader_objects.features.depthBounds)
        all &= ~((UINT64_C(1) << 9) | (UINT64_C(1) << 20));
    if (!r->shader_objects.features.alphaToOne)
        all &= ~(UINT64_C(1) << 10);
    if (!r->shader_objects.features.logicOp)
        all &= ~((UINT64_C(1) << 11) | (UINT64_C(1) << 12));
    return all;
}
int main(void)
{
    PGRAPHVkState r = { 0 };
    PGRAPHState p = { .vk_renderer_state = &r,
                      .surface_binding_dim = { 32, 24 },
                      .surface_shape = { 1, 2, 7, 5 },
                      .surface_scale_factor = 2 };
    active = &r;
    active_pg = &p;
    for (unsigned failure = 0; failure < 5; failure++) {
        creates = destroys = live = 0;
        inflight = drained = false;
        r.shader_objects.enabled = true;
        create_failure = failure ? ((failure + 1) / 2) : 0;
        failure_handle = failure && !(failure & 1);
        init_clear_shaders(&p);
        assert(r.shader_objects.enabled);
        assert(live == (failure ? 0u : 2u));
        assert(creates == (failure <= 2 && failure ? 1u : 2u));
        if (failure)
            assert(!r.shader_objects.clear_vertex &&
                   !r.shader_objects.clear_fragment);
        finalize_clear_shaders(&p);
        assert(!live && !r.shader_objects.clear_draw &&
               !r.shader_objects.clear_used);
    }
    for (unsigned absent = 0; absent < 3; absent++) {
        r.shader_objects.enabled = absent != 0;
        vkCreateShadersEXT = absent == 1 ? NULL : fixture_create;
        vkDestroyShaderEXT = absent == 2 ? NULL : fixture_destroy;
        creates = 0;
        init_clear_shaders(&p);
        assert(!creates && !r.shader_objects.clear_vertex &&
               !r.shader_objects.clear_fragment);
        finalize_clear_shaders(&p);
    }
    vkCreateShadersEXT = fixture_create;
    vkDestroyShaderEXT = fixture_destroy;
    r.shader_objects.enabled = true;
    create_failure = 0;
    creates = 0;
    init_clear_shaders(&p);
    assert(live == 2);
    ShaderModuleInfo v = { (VkShaderEXT)(uintptr_t)11, 0 },
                     g = { (VkShaderEXT)(uintptr_t)12, 0 },
                     f = { (VkShaderEXT)(uintptr_t)13, 0 };
    ShaderBinding binding = { .vsh.module_info = &v,
                              .geom.module_info = &g,
                              .psh.module_info = &f,
                              .state.geom.polygon_front_mode = 1,
                              .shader_object_route = true };
    r.shader_binding = &binding;
    Surface z;
    unsigned cases = 0;
    for (unsigned features = 0; features < 64; features++)
        for (unsigned mask = 1; mask < 16; mask++)
            for (unsigned zs = 0; zs < 4; zs++) {
                VkPhysicalDeviceFeatures *cap = &r.shader_objects.features;
                cap->tessellationShader = features & 1;
                cap->geometryShader = !!(features & 2);
                cap->depthClamp = !!(features & 4);
                cap->depthBounds = !!(features & 8);
                cap->alphaToOne = !!(features & 16);
                cap->logicOp = !!(features & 32);
                binding.geom.module_info = cap->geometryShader ? &g : NULL;
                r.zeta_binding = zs ? &z : NULL;
                r.clear_parameter =
                    (mask << 4) | ((zs & 1) ? NV097_CLEAR_SURFACE_Z : 0) |
                    ((zs & 2) ? NV097_CLEAR_SURFACE_STENCIL : 0);
                r.shader_objects.draw = r.shader_objects.rendering = true;
                r.shader_objects.clear_draw = false;
                scene = 1;
                expect_force = true;
                r.shader_objects.bound = false;
                r.dyn_last.valid = false;
                current = r.command_buffer =
                    (VkCommandBuffer)(uintptr_t)(1 + cases);
                shader_objects_bind_draw(&p);
                stage_tuple(&r, &v, &g, &f, false);
                for (unsigned fresh = 0; fresh < 2; fresh++) {
                    if (fresh) {
                        r.dyn_last.valid = r.vi_last.valid = true;
                        new_command_state_boundary(&r);
                        assert(!r.dyn_last.valid && !r.vi_last.valid);
                    }
                    current = r.command_buffer =
                        (VkCommandBuffer)(uintptr_t)(10000 + cases * 2 + fresh);
                    r.shader_objects.clear_draw = true;
                    r.dyn_last.valid = r.vi_last.valid = true;
                    scene = 0;
                    reset_capture();
                    shader_objects_bind_clear(&p);
                    stage_tuple(&r, &v, &g, &f, true);
                    assert(creates == 2 && states == clear_states(&r) &&
                           !r.dyn_last.valid && !r.vi_last.valid &&
                           r.shader_objects.bound &&
                           r.shader_objects.clear_used && !descriptor_calls &&
                           !push_calls);
                }
                scene = 1;
                r.shader_objects.clear_draw = false;
                expect_force = true;
                shader_objects_bind_draw(&p);
                stage_tuple(&r, &v, &g, &f, false);
                assert(r.dyn_last.valid);
                shader_objects_unbind(&r);
                for (unsigned j = 0; j < stages_n; j++)
                    assert(!objects_seen[j]);
                cases++;
            }
    /* Execute the full renderer finalizer for unused, clear-only,
     * ordinary-only, and mixed in-flight owners; the optional stage destructor
     * checks the drain. */
    r.shader_objects.gpu_owners = NULL;
    inflight = true;
    drained = false;
    finish_calls = retire_calls = 0;
    NV2AState used = { .pgraph = p };
    pgraph_vk_finalize(&used);
    assert(finish_calls == 1 && retire_calls == 1 && !live &&
           !used.pgraph.vk_renderer_state);
    for (unsigned owners = 0; owners < 4; owners++) {
        memset(&r, 0, sizeof(r));
        r.shader_objects.enabled = true;
        creates = 0;
        init_clear_shaders(&p);
        r.shader_objects.gpu_owners =
            (owners & 2) ? (void *)(uintptr_t)1 : NULL;
        r.shader_objects.clear_used = owners & 1;
        inflight = owners != 0;
        drained = false;
        finish_calls = retire_calls = 0;
        NV2AState d = { .pgraph = p };
        pgraph_vk_finalize(&d);
        assert(finish_calls == !!owners && retire_calls == !!owners && !live &&
               !d.pgraph.vk_renderer_state);
    }
    assert(module_creates == module_destroys);
    printf("Clear SO CPU: %u exact feature/mask/zeta schedules, fresh command "
           "state, ordinary/clear stage transitions, optional failure rollback "
           "and full renderer drain PASS\n",
           cases);
    return 0;
}
