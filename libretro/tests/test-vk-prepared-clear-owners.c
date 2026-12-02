/* SPDX-License-Identifier: GPL-2.0-or-later */
#define VK_NO_PROTOTYPES
#include <vulkan/vulkan.h>
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "hw/xbox/nv2a/nv2a_regs.h"
#include "hw/xbox/nv2a/pgraph/spv/clear.h"
#undef assert
#define assert(x) CHECK(x)
#define CHECK(x)                                       \
    do {                                               \
        if (!(x)) {                                    \
            fprintf(stderr, "Clear owners: %s\n", #x); \
            exit(1);                                   \
        }                                              \
    } while (0)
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
typedef struct Surface {
    bool initialized, in_shader_read;
} Surface;
typedef struct {
    VkRenderPass render_pass;
} PipelineBinding;
typedef struct {
    VkDevice device;
    VkCommandBuffer command_buffer;
    Surface *color_binding, *zeta_binding;
    VkShaderModule quad_vert_module, solid_frag_module;
    bool in_command_buffer, in_render_pass, framebuffer_dirty,
        shader_bindings_changed;
    VkRenderPass render_pass;
    VkFramebuffer framebuffer;
    PipelineBinding *pipeline_binding;
    uint32_t submit_count, settled_submit, clear_parameter;
    uint64_t next_shader_module_identity;
    struct {
        bool valid;
    } dyn_last, vi_last;
    struct {
        bool enabled, draw, bound, rendering, clear_ready;
        VkPhysicalDeviceFeatures features;
        ShaderModuleInfo *clear_vertex, *clear_fragment, *gpu_owners;
        unsigned live_objects;
    } shader_objects;
} PGRAPHVkState;
typedef struct {
    PGRAPHVkState *vk_renderer_state;
    bool clearing;
    struct {
        unsigned width, height;
    } surface_binding_dim;
    unsigned scale;
} PGRAPHState;
typedef struct {
    int unused;
} RenderPassState;
static unsigned allocations, frees, native_creations, native_destroys,
    module_creations, module_destroys, classic_creations, fail_stage;
static unsigned last_n, commands;
static VkShaderStageFlagBits last_stages[5];
static VkShaderEXT last_objects[5];
static VkColorComponentFlags captured_mask;
static VkViewport captured_viewport;
static void *allocate(size_t n)
{
    allocations++;
    return calloc(1, n);
}
static void release(void *p)
{
    frees++;
    free(p);
}
#define g_malloc0 allocate
#define g_free release
static void pgraph_vk_destroy_shader_module(PGRAPHVkState *r,
                                            ShaderModuleInfo *m);
static void pgraph_vk_shader_layouts_unref(void *p)
{
    CHECK(!p);
}
static VkShaderModule
pgraph_vk_create_shader_module_from_words(PGRAPHVkState *r,
                                          const uint32_t *words, size_t n)
{
    CHECK(words && n > 5 && words[0] == 0x07230203);
    module_creations++;
    return (VkShaderModule)(uintptr_t)(1000 + module_creations);
}
static VkResult vkCreateShadersEXT(VkDevice device, uint32_t count,
                                   const VkShaderCreateInfoEXT *ci,
                                   const VkAllocationCallbacks *a,
                                   VkShaderEXT *out)
{
    CHECK(count == 1 && ci->codeType == VK_SHADER_CODE_TYPE_SPIRV_EXT &&
          !ci->setLayoutCount && !ci->pushConstantRangeCount);
    SpvStaticModule expected = ci->stage == VK_SHADER_STAGE_VERTEX_BIT ?
                                   pgraph_spv_fullscreen_vertex() :
                                   pgraph_spv_solid_fragment();
    CHECK(ci->pCode == expected.words &&
          ci->codeSize == expected.num_words * 4);
    native_creations++;
    *out = (VkShaderEXT)(uintptr_t)(2000 + native_creations);
    return native_creations == fail_stage ? VK_ERROR_UNKNOWN : VK_SUCCESS;
}
static void vkDestroyShaderEXT(VkDevice d, VkShaderEXT o,
                               const VkAllocationCallbacks *a)
{
    CHECK(o);
    native_destroys++;
}
static void vkDestroyShaderModule(VkDevice d, VkShaderModule m,
                                  const VkAllocationCallbacks *a)
{
    CHECK(m);
    module_destroys++;
}
static void pgraph_apply_scaling_factor(PGRAPHState *p, unsigned *w,
                                        unsigned *h)
{
    *w *= p->scale;
    *h *= p->scale;
}
static void vkCmdBindShadersEXT(VkCommandBuffer c, uint32_t n,
                                const VkShaderStageFlagBits *stages,
                                const VkShaderEXT *objects)
{
    CHECK(n <= 5);
    last_n = n;
    memcpy(last_stages, stages, n * sizeof(*stages));
    memcpy(last_objects, objects, n * sizeof(*objects));
    commands++;
}
static void vkCmdSetViewportWithCountEXT(VkCommandBuffer c, uint32_t n,
                                         const VkViewport *v)
{
    CHECK(n == 1);
    captured_viewport = *v;
    commands++;
}
static void
vkCmdSetVertexInputEXT(VkCommandBuffer c, uint32_t n,
                       const VkVertexInputBindingDescription2EXT *b, uint32_t a,
                       const VkVertexInputAttributeDescription2EXT *v)
{
    CHECK(!n && !a);
    commands++;
}
#define CMD(name, type, value)                  \
    static void name(VkCommandBuffer c, type v) \
    {                                           \
        CHECK(v == (value));                    \
        commands++;                             \
    }
CMD(vkCmdSetPrimitiveTopologyEXT, VkPrimitiveTopology,
    VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST)
CMD(vkCmdSetPrimitiveRestartEnableEXT, VkBool32, VK_FALSE)
CMD(vkCmdSetRasterizerDiscardEnableEXT, VkBool32, VK_FALSE)
CMD(vkCmdSetPolygonModeEXT, VkPolygonMode, VK_POLYGON_MODE_FILL)
CMD(vkCmdSetCullModeEXT, VkCullModeFlags, VK_CULL_MODE_NONE)
CMD(vkCmdSetFrontFaceEXT, VkFrontFace, VK_FRONT_FACE_CLOCKWISE)
CMD(vkCmdSetLineWidth, float, 1.0f)
CMD(vkCmdSetDepthBiasEnableEXT, VkBool32, VK_FALSE)
CMD(vkCmdSetDepthClampEnableEXT, VkBool32, VK_FALSE)
CMD(vkCmdSetRasterizationSamplesEXT, VkSampleCountFlagBits,
    VK_SAMPLE_COUNT_1_BIT)
CMD(vkCmdSetAlphaToCoverageEnableEXT, VkBool32, VK_FALSE)
CMD(vkCmdSetAlphaToOneEnableEXT, VkBool32, VK_FALSE)
CMD(vkCmdSetDepthTestEnableEXT, VkBool32, VK_FALSE)
CMD(vkCmdSetDepthWriteEnableEXT, VkBool32, VK_FALSE)
CMD(vkCmdSetDepthCompareOpEXT, VkCompareOp, VK_COMPARE_OP_ALWAYS)
CMD(vkCmdSetDepthBoundsTestEnableEXT, VkBool32, VK_FALSE)
CMD(vkCmdSetStencilTestEnableEXT, VkBool32, VK_FALSE)
CMD(vkCmdSetLogicOpEnableEXT, VkBool32, VK_FALSE)
CMD(vkCmdSetLogicOpEXT, VkLogicOp, VK_LOGIC_OP_COPY)
static void vkCmdSetDepthBias(VkCommandBuffer c, float a, float b, float d)
{
    CHECK(a == 0 && b == 0 && d == 0);
    commands++;
}
static void vkCmdSetSampleMaskEXT(VkCommandBuffer c, VkSampleCountFlagBits n,
                                  const VkSampleMask *m)
{
    CHECK(n == VK_SAMPLE_COUNT_1_BIT && *m == ~0u);
    commands++;
}
static void vkCmdSetDepthBounds(VkCommandBuffer c, float a, float b)
{
    CHECK(a == 0 && b == 1);
    commands++;
}
static void vkCmdSetColorWriteMaskEXT(VkCommandBuffer c, uint32_t first,
                                      uint32_t n,
                                      const VkColorComponentFlags *mask)
{
    CHECK(first == 0 && n == 1);
    captured_mask = *mask;
    commands++;
}
static void vkCmdSetColorBlendEnableEXT(VkCommandBuffer c, uint32_t first,
                                        uint32_t n, const VkBool32 *b)
{
    CHECK(first == 0 && n == 1 && *b);
    commands++;
}
static void vkCmdSetColorBlendEquationEXT(VkCommandBuffer c, uint32_t first,
                                          uint32_t n,
                                          const VkColorBlendEquationEXT *e)
{
    CHECK(first == 0 && n == 1 &&
          e->srcColorBlendFactor == VK_BLEND_FACTOR_CONSTANT_COLOR &&
          e->dstColorBlendFactor == VK_BLEND_FACTOR_ZERO &&
          e->colorBlendOp == VK_BLEND_OP_ADD &&
          e->srcAlphaBlendFactor == VK_BLEND_FACTOR_CONSTANT_ALPHA &&
          e->dstAlphaBlendFactor == VK_BLEND_FACTOR_ZERO &&
          e->alphaBlendOp == VK_BLEND_OP_ADD);
    commands++;
}
static PipelineBinding fallback = { (VkRenderPass)(uintptr_t)7 };
static bool ordinary_ready;
static void pgraph_vk_reclaim_command_buffer(PGRAPHState *p, bool wait)
{
    CHECK(wait);
}
static void pgraph_vk_surface_ensure_attachment_layout(PGRAPHState *p,
                                                       Surface *s)
{
    s->in_shader_read = false;
}
static void init_render_pass_state(PGRAPHState *p, RenderPassState *s)
{
    s->unused = 0;
}
static VkRenderPass get_render_pass(PGRAPHVkState *r, RenderPassState *s)
{
    return fallback.render_pass;
}
static void create_clear_pipeline(PGRAPHState *p)
{
    classic_creations++;
    p->vk_renderer_state->pipeline_binding = &fallback;
}
static void create_pipeline(PGRAPHState *p)
{
    p->vk_renderer_state->shader_objects.draw = ordinary_ready;
    p->vk_renderer_state->pipeline_binding = &fallback;
}
static void pgraph_vk_ensure_not_in_render_pass(PGRAPHState *p)
{
    p->vk_renderer_state->in_render_pass = false;
    p->vk_renderer_state->shader_objects.rendering = false;
}
static void pgraph_vk_ensure_command_buffer(PGRAPHState *p)
{
    p->vk_renderer_state->in_command_buffer = true;
}
static void create_frame_buffer(PGRAPHState *p)
{
    p->vk_renderer_state->framebuffer = (VkFramebuffer)(uintptr_t)8;
}
static void pgraph_vk_update_descriptor_sets(PGRAPHState *p)
{
}
/* PRODUCTION */
int main(void)
{
    unsigned cases = 0;
    for (unsigned enabled = 0; enabled < 2; enabled++)
        for (unsigned failed = 0; failed < 3; failed++) {
            PGRAPHVkState r = { .shader_objects.enabled = enabled };
            PGRAPHState p = { .vk_renderer_state = &r, .scale = 1 };
            native_creations = native_destroys = allocations = frees =
                module_creations = module_destroys = 0;
            fail_stage = failed;
            init_clear_shaders(&p);
            if (!enabled)
                CHECK(!native_creations && !allocations &&
                      !r.shader_objects.clear_ready);
            else if (failed)
                CHECK(!r.shader_objects.clear_ready &&
                      !r.shader_objects.live_objects);
            else
                CHECK(r.shader_objects.clear_ready &&
                      r.shader_objects.live_objects == 2);
            finalize_clear_shaders(&p);
            CHECK(native_creations == native_destroys && allocations == frees &&
                  module_creations == module_destroys);
            cases++;
        }
    for (unsigned features = 0; features < 64; features++)
        for (unsigned scale = 1; scale <= 3; scale++) {
            PGRAPHVkState r = { .shader_objects.enabled = true };
            Surface color = { .initialized = true },
                    zeta = { .initialized = true };
            PGRAPHState p = { .vk_renderer_state = &r,
                              .clearing = true,
                              .surface_binding_dim = { 32, 24 },
                              .scale = scale };
            r.color_binding = &color;
            r.zeta_binding = &zeta;
            fail_stage = 0;
            native_creations = native_destroys = allocations = frees =
                module_creations = module_destroys = 0;
            VkPhysicalDeviceFeatures *f = &r.shader_objects.features;
            f->geometryShader = features & 1;
            f->tessellationShader = !!(features & 2);
            f->depthClamp = !!(features & 4);
            f->depthBounds = !!(features & 8);
            f->alphaToOne = !!(features & 16);
            f->logicOp = !!(features & 32);
            init_clear_shaders(&p);
            CHECK(r.shader_objects.clear_ready);
            unsigned before_native = native_creations,
                     before_alloc = allocations,
                     before_classic = classic_creations;
            for (unsigned mask = 1; mask < 15; mask++)
                for (unsigned repeat = 0; repeat < 3; repeat++) {
                    r.clear_parameter = mask << 4;
                    r.dyn_last.valid = r.vi_last.valid = true;
                    r.shader_bindings_changed = false;
                    begin_pre_draw(&p);
                    CHECK(r.shader_objects.draw);
                    r.shader_objects.rendering = r.in_render_pass = true;
                    shader_objects_bind_clear(&p);
                    CHECK(classic_creations == before_classic);
                    CHECK(native_creations == before_native &&
                          allocations == before_alloc);
                    CHECK(captured_mask == mask);
                    CHECK(captured_viewport.width == 32 * scale &&
                          captured_viewport.height == 24 * scale);
                    CHECK(last_stages[0] == VK_SHADER_STAGE_VERTEX_BIT &&
                          last_objects[0] ==
                              r.shader_objects.clear_vertex->shader_object);
                    CHECK(last_stages[last_n - 1] ==
                              VK_SHADER_STAGE_FRAGMENT_BIT &&
                          last_objects[last_n - 1] ==
                              r.shader_objects.clear_fragment->shader_object);
                    for (unsigned stage = 1; stage + 1 < last_n; stage++)
                        CHECK(last_objects[stage] == VK_NULL_HANDLE);
                    CHECK(r.shader_objects.clear_vertex->refcnt == 2 &&
                          r.shader_objects.clear_fragment->refcnt == 2);
                    CHECK(r.shader_bindings_changed && !r.dyn_last.valid &&
                          !r.vi_last.valid);
                    cases++;
                }
            /* The published utility can disappear while its recording still
             * owns it. */
            finalize_clear_shaders(&p);
            CHECK(r.shader_objects.live_objects == 2);
            pgraph_vk_shader_objects_retire(&r);
            CHECK(r.shader_objects.live_objects == 2);
            r.submit_count = 1;
            r.settled_submit = 1;
            pgraph_vk_shader_objects_retire(&r);
            CHECK(!r.shader_objects.live_objects && allocations == frees &&
                  native_creations == native_destroys);
            r.clear_parameter = NV097_CLEAR_SURFACE_R;
            r.shader_objects.rendering = r.in_render_pass = true;
            begin_pre_draw(&p);
            CHECK(!r.shader_objects.draw && !r.shader_objects.rendering);
            CHECK(classic_creations == before_classic + 1);
            for (unsigned mask = 0; mask <= 15; mask += 15) {
                r.clear_parameter = mask << 4;
                unsigned old = classic_creations;
                begin_pre_draw(&p);
                CHECK(classic_creations == old);
            }
        }
    printf(
        "PREPARED_CLEAR_CPU_PASS %u first-use/reuse cases, optional startup "
        "failures, exact stage/mask captures and deferred owner retirement\n",
        cases);
    return 0;
}
