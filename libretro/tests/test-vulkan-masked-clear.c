/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <vulkan/vulkan.h>
#include "hw/xbox/nv2a/nv2a_regs.h"
#include "hw/xbox/nv2a/pgraph/spv/clear.h"
#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif
static void masked_clear_fail(void)
{
    fflush(stderr);
#ifdef _WIN32
    /* Standalone negative fixture only: avoid driver DLL-detach deadlocks.
     * This never runs in the emulator or controls any other process. */
    TerminateProcess(GetCurrentProcess(), 1);
#endif
    _Exit(1);
}
#undef assert
#define assert(x)                                                             \
    do {                                                                      \
        if (!(x)) {                                                           \
            fprintf(stderr, "FAIL masked-clear line %d: %s\n", __LINE__, #x); \
            masked_clear_fail();                                              \
        }                                                                     \
    } while (0)
#define VK_CHECK(x) assert((x) == VK_SUCCESS)
#define MIN(a, b) ((a) < (b) ? (a) : (b))
#define MAX(a, b) ((a) > (b) ? (a) : (b))
#define ARRAY_SIZE(a) (sizeof(a) / sizeof((a)[0]))
#define ctz32(v) __builtin_ctz(v)
#define NV2A_VK_DPRINTF(...) ((void)0)
#define NV2A_VK_DGROUP_BEGIN(...) ((void)0)
#define NV2A_VK_DGROUP_END() ((void)0)
#define nv2a_profile_inc_counter(...) ((void)0)
#define pgraph_vk_begin_debug_marker(...) ((void)0)
#define pgraph_vk_end_debug_marker(...) ((void)0)
typedef struct {
    VkFormat color_format, zeta_format;
} RenderPassState;
typedef struct {
    bool clear;
    RenderPassState render_pass_state;
    uint32_t regs[1];
} PipelineKey;
typedef struct {
    unsigned unused;
} LruNode;
typedef struct {
    LruNode node;
    PipelineKey key;
    VkPipeline pipeline;
    VkPipelineLayout layout;
    VkRenderPass render_pass;
    unsigned draw_time;
} PipelineBinding;
typedef struct {
    PipelineBinding entries[64];
    unsigned n;
} PipelineCache;
#define container_of(p, t, m) ((t *)((char *)(p) - offsetof(t, m)))
static uint64_t xxh3_64(const void *p, size_t n, uint64_t seed)
{
    assert(n == sizeof(PipelineKey));
    return 1; /* Force exact-key collision handling. */
}
static LruNode *lru_lookup(PipelineCache *cache, uint64_t hash,
                           const PipelineKey *key)
{
    for (unsigned i = 0; i < cache->n; i++)
        if (!memcmp(&cache->entries[i].key, key, sizeof(*key)))
            return &cache->entries[i].node;
    assert(cache->n < ARRAY_SIZE(cache->entries));
    PipelineBinding *entry = &cache->entries[cache->n++];
    entry->key = *key;
    return &entry->node;
}
typedef struct {
    unsigned width, height;
    bool initialized, in_shader_read;
    struct {
        VkImageAspectFlags aspect;
        VkFormat vk_format;
    } host_fmt;
    VkImageView image_view;
    /* the renderer keeps motion vectors beside a colour surface while the
     * frontend's upscaler takes the frames: not here */
    VkImageView mv_view;bool mv_zeta;uint64_t mv_zeta_addr,vram_addr;
} SurfaceBinding;
#define PGRAPH_VK_MOTION_FORMAT VK_FORMAT_R16G16_SFLOAT
struct XemuVkFramebufferEntry {
    VkImageView color, zeta;
    VkRenderPass render_pass;
    unsigned width, height, last_use;
    VkFramebuffer framebuffer;
};
typedef struct {
    VkDevice device;
    VkRenderPass render_pass;
    VkFramebuffer framebuffer;
    VkCommandBuffer command_buffer;
    VkPipelineCache vk_pipeline_cache;
    VkPipelineLayout clear_pipeline_layout;
    VkShaderModule quad_vert_module, solid_frag_module;
    PipelineCache pipeline_cache;
    PipelineBinding *pipeline_binding;
    bool pipeline_binding_changed;
    SurfaceBinding *color_binding, *zeta_binding;
    bool in_command_buffer, in_render_pass, framebuffer_dirty;
    unsigned clear_parameter, framebuffer_use_counter;
    int framebuffer_cache_n;
    struct XemuVkFramebufferEntry framebuffer_cache[4];
    struct {
        bool valid;
    } dyn_last;
    struct {
        bool enabled, draw, bound, rendering, clear_draw, clear_used;
        VkShaderEXT clear_vertex, clear_fragment;
        unsigned unbinds;
    } shader_objects;
    bool motion;
} PGRAPHVkState;
typedef struct {
    PGRAPHVkState *vk_renderer_state;
    unsigned scale, draw_time;
    bool clearing;
    struct {
        unsigned width, height;
    } surface_binding_dim;
    uint32_t rect_x, rect_y;
} PGRAPHState;
typedef struct {
    PGRAPHState pgraph;
} NV2AState;
static int pgraph_vk_cost_ops;
static bool xemu_cost_blit_suspend(NV2AState *d, int *ops)
{
    return false;
}
static void xemu_cost_blit_resume(NV2AState *d, int *ops)
{
    assert(false);
}
static void retire_framebuffer_entry(PGRAPHVkState *r, int i)
{
    assert(false);
}
static void pgraph_apply_scaling_factor(PGRAPHState *pg, unsigned *w,
                                        unsigned *h)
{
    *w *= pg->scale;
    *h *= pg->scale;
}
static void pgraph_apply_anti_aliasing_factor(PGRAPHState *pg, unsigned *w,
                                              unsigned *h)
{
}
static uint32_t pgraph_reg_r(PGRAPHState *pg, unsigned reg)
{
    assert(reg == NV_PGRAPH_CLEARRECTX || reg == NV_PGRAPH_CLEARRECTY);
    return reg == NV_PGRAPH_CLEARRECTX ? pg->rect_x : pg->rect_y;
}
static void pgraph_vk_surface_update(NV2AState *d, bool upload, bool color,
                                     bool zeta)
{
    PGRAPHVkState *r = d->pgraph.vk_renderer_state;
    assert(upload && r->zeta_binding && r->color_binding);
}
static void pgraph_get_clear_color(PGRAPHState *pg, float *c)
{
    c[0] = 1;
    c[1] = c[2] = 0;
    c[3] = 1;
}
static void pgraph_get_clear_depth_stencil_value(PGRAPHState *pg, float *depth,
                                                 int *stencil)
{
    *depth = 0.25f;
    *stencil = 0x3c;
}
static void pgraph_vk_set_surface_dirty(PGRAPHState *pg, bool color, bool zeta)
{
    assert(pg->clearing);
}
static void create_frame_buffer(PGRAPHState *pg);
static void begin_render_pass(PGRAPHState *pg);
static void create_clear_pipeline(PGRAPHState *pg);
static void begin_pre_draw(PGRAPHState *pg);
/* Actual command recording is owned by this standalone fixture. The imported
 * pre-draw function must not rotate it, enter an ordinary draw, or acquire
 * descriptors. Surface layout transitions are established explicitly below. */
static void pgraph_vk_reclaim_command_buffer(PGRAPHState *pg, bool wait)
{
    assert(wait && pg->vk_renderer_state->in_command_buffer);
}
static void pgraph_vk_ensure_command_buffer(PGRAPHState *pg)
{
    assert(pg->vk_renderer_state->in_command_buffer);
}
static void pgraph_vk_ensure_not_in_render_pass(PGRAPHState *pg)
{
    PGRAPHVkState *r = pg->vk_renderer_state;
    if (r->in_render_pass) {
        assert(!r->shader_objects.rendering);
        vkCmdEndRenderPass(r->command_buffer);
        r->in_render_pass = false;
    }
}
static void pgraph_vk_surface_ensure_attachment_layout(PGRAPHState *pg,
                                                       SurfaceBinding *binding)
{
    assert(!"unexpected surface layout transition in clear oracle");
}
static void create_pipeline(PGRAPHState *pg)
{
    assert(!"clear entered ordinary draw pipeline creation");
}
static void pgraph_vk_update_descriptor_sets(PGRAPHState *pg)
{
    assert(!"clear acquired ordinary draw descriptors");
}
static void begin_draw(PGRAPHState *pg)
{
    PGRAPHVkState *r = pg->vk_renderer_state;
    assert(pg->clearing && !r->shader_objects.draw);
    begin_render_pass(pg);
    unsigned mask = r->clear_parameter & NV097_CLEAR_SURFACE_COLOR;
    if (mask && mask != NV097_CLEAR_SURFACE_COLOR) {
        assert(r->pipeline_binding);
        vkCmdBindPipeline(r->command_buffer, VK_PIPELINE_BIND_POINT_GRAPHICS,
                          r->pipeline_binding->pipeline);
    }
    VkViewport viewport = { .width = pg->surface_binding_dim.width * pg->scale,
                            .height =
                                pg->surface_binding_dim.height * pg->scale,
                            .minDepth = 0,
                            .maxDepth = 1 };
    vkCmdSetViewport(r->command_buffer, 0, 1, &viewport);
}
static void end_draw(PGRAPHState *pg)
{
    vkCmdEndRenderPass(pg->vk_renderer_state->command_buffer);
    pg->vk_renderer_state->in_render_pass = false;
}
#if VK_CLEAR_SHADER_OBJECT_ROUTE
/* Model the binding transition only. Dynamic draw execution is outside this
 * classic-clear image oracle and must fail if a clear dispatches there. */
static void shader_objects_begin_rendering(PGRAPHState *pg, unsigned w,
                                           unsigned h)
{
    assert(!"clear entered dynamic draw rendering");
}
static void shader_objects_unbind(PGRAPHVkState *r)
{
    assert(r->shader_objects.bound);
    r->shader_objects.bound = false;
    r->shader_objects.unbinds++;
}
#endif
static void init_render_pass_state(PGRAPHState *pg, RenderPassState *s)
{
    PGRAPHVkState *r = pg->vk_renderer_state;
    s->color_format = r->color_binding->host_fmt.vk_format;
    s->zeta_format = r->zeta_binding->host_fmt.vk_format;
}
static VkRenderPass get_render_pass(PGRAPHVkState *r, RenderPassState *s)
{
    assert(s->color_format == r->color_binding->host_fmt.vk_format &&
           s->zeta_format == r->zeta_binding->host_fmt.vk_format);
    return r->render_pass;
}
static void prepare_object_binding(PGRAPHVkState *r)
{
#if VK_CLEAR_SHADER_OBJECT_ROUTE
    r->shader_objects.enabled = true;
    r->shader_objects.draw = r->shader_objects.bound = true;
#endif
}
static void check_object_unbound(PGRAPHVkState *r, unsigned count)
{
#if VK_CLEAR_SHADER_OBJECT_ROUTE
    assert(!r->shader_objects.bound && r->shader_objects.unbinds == count);
#endif
}
static unsigned pipeline_creations;
static VkResult
counted_create_pipelines(VkDevice device, VkPipelineCache cache, uint32_t count,
                         const VkGraphicsPipelineCreateInfo *info,
                         const VkAllocationCallbacks *allocator,
                         VkPipeline *pipelines)
{
    pipeline_creations += count;
    return vkCreateGraphicsPipelines(device, cache, count, info, allocator,
                                     pipelines);
}
#define vkCreateGraphicsPipelines counted_create_pipelines
/* This numeric oracle intentionally has no native clear shader objects.
 * Extension dispatch is therefore forbidden, not a loader dependency. */
#if VK_CLEAR_OPTIONAL_OBJECTS
static void fixture_clear_scissor_count(VkCommandBuffer cmd, uint32_t n,
                                         const VkRect2D *rect)
{
    (void)cmd; (void)n; (void)rect;
    assert(!"classic fallback entered native clear objects");
}
#define vkCmdSetScissorWithCountEXT fixture_clear_scissor_count
#endif
/* PRODUCTION */
#undef vkCreateGraphicsPipelines
static VkDevice device;
static VkPhysicalDeviceMemoryProperties memory_properties;
static unsigned errors;
static unsigned memory_type(unsigned bits, VkMemoryPropertyFlags flags)
{
    for (unsigned i = 0; i < memory_properties.memoryTypeCount; i++)
        if ((bits & (1u << i)) &&
            (memory_properties.memoryTypes[i].propertyFlags & flags) == flags)
            return i;
    abort();
}
typedef struct {
    VkImage handle;
    VkImageView view;
    VkDeviceMemory memory;
} Image;
static Image image(unsigned w, unsigned h, VkFormat format,
                   VkImageAspectFlags aspect)
{
    Image out = { 0 };
    VkImageCreateInfo ci = {
        .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
        .imageType = VK_IMAGE_TYPE_2D,
        .format = format,
        .extent = { w, h, 1 },
        .mipLevels = 1,
        .arrayLayers = 1,
        .samples = VK_SAMPLE_COUNT_1_BIT,
        .tiling = VK_IMAGE_TILING_OPTIMAL,
        .usage = VK_IMAGE_USAGE_TRANSFER_SRC_BIT |
                 VK_IMAGE_USAGE_TRANSFER_DST_BIT |
                 (aspect == VK_IMAGE_ASPECT_COLOR_BIT ?
                      VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT :
                      VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT)
    };
    VK_CHECK(vkCreateImage(device, &ci, NULL, &out.handle));
    VkMemoryRequirements req;
    vkGetImageMemoryRequirements(device, out.handle, &req);
    VkMemoryAllocateInfo ai = { .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
                                .allocationSize = req.size,
                                .memoryTypeIndex =
                                    memory_type(req.memoryTypeBits, 0) };
    VK_CHECK(vkAllocateMemory(device, &ai, NULL, &out.memory));
    VK_CHECK(vkBindImageMemory(device, out.handle, out.memory, 0));
    VkImageViewCreateInfo vi = { .sType =
                                     VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
                                 .image = out.handle,
                                 .viewType = VK_IMAGE_VIEW_TYPE_2D,
                                 .format = format,
                                 .subresourceRange = { aspect, 0, 1, 0, 1 } };
    VK_CHECK(vkCreateImageView(device, &vi, NULL, &out.view));
    return out;
}
static void barrier(VkCommandBuffer cmd, Image img, VkImageAspectFlags aspect,
                    VkImageLayout old, VkImageLayout next,
                    VkPipelineStageFlags src, VkPipelineStageFlags dst,
                    VkAccessFlags read, VkAccessFlags write)
{
    VkImageMemoryBarrier b = { .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
                               .srcAccessMask = read,
                               .dstAccessMask = write,
                               .oldLayout = old,
                               .newLayout = next,
                               .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                               .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                               .image = img.handle,
                               .subresourceRange = { aspect, 0, 1, 0, 1 } };
    vkCmdPipelineBarrier(cmd, src, dst, 0, 0, NULL, 0, NULL, 1, &b);
}
static VKAPI_ATTR VkBool32 VKAPI_CALL
validation(VkDebugUtilsMessageSeverityFlagBitsEXT severity,
           VkDebugUtilsMessageTypeFlagsEXT type,
           const VkDebugUtilsMessengerCallbackDataEXT *data, void *user)
{
    if (severity & VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT) {
        errors++;
        fprintf(stderr, "%s\n", data->pMessage);
    }
    return VK_FALSE;
}
int main(void)
{
    const char *layer = "VK_LAYER_KHRONOS_validation";
    const char *extensions[] = { VK_EXT_DEBUG_UTILS_EXTENSION_NAME,
                                 VK_EXT_VALIDATION_FEATURES_EXTENSION_NAME };
    VkValidationFeatureEnableEXT feature =
        VK_VALIDATION_FEATURE_ENABLE_SYNCHRONIZATION_VALIDATION_EXT;
    VkValidationFeaturesEXT vf = {
        .sType = VK_STRUCTURE_TYPE_VALIDATION_FEATURES_EXT,
        .enabledValidationFeatureCount = 1,
        .pEnabledValidationFeatures = &feature
    };
    VkApplicationInfo app = { .sType = VK_STRUCTURE_TYPE_APPLICATION_INFO,
                              .apiVersion = VK_API_VERSION_1_1 };
    bool validation_enabled = !getenv("VK_CLEAR_NO_VALIDATION");
    VkInstanceCreateInfo ici = {
        .sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO,
        .pNext = validation_enabled ? &vf : NULL,
        .pApplicationInfo = &app,
        .enabledLayerCount = validation_enabled ? 1 : 0,
        .ppEnabledLayerNames = &layer,
        .enabledExtensionCount = validation_enabled ? 2 : 0,
        .ppEnabledExtensionNames = extensions
    };
    VkInstance instance;
    VK_CHECK(vkCreateInstance(&ici, NULL, &instance));
    PFN_vkCreateDebugUtilsMessengerEXT create = (void *)vkGetInstanceProcAddr(
        instance, "vkCreateDebugUtilsMessengerEXT");
    PFN_vkDestroyDebugUtilsMessengerEXT destroy = (void *)vkGetInstanceProcAddr(
        instance, "vkDestroyDebugUtilsMessengerEXT");
    VkDebugUtilsMessengerCreateInfoEXT mi = {
        .sType = VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT,
        .messageSeverity = VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT,
        .messageType = 7,
        .pfnUserCallback = validation
    };
    VkDebugUtilsMessengerEXT messenger = VK_NULL_HANDLE;
    if (validation_enabled)
        VK_CHECK(create(instance, &mi, NULL, &messenger));
    uint32_t n = 1;
    VkPhysicalDevice gpu;
    VK_CHECK(vkEnumeratePhysicalDevices(instance, &n, &gpu));
    vkGetPhysicalDeviceMemoryProperties(gpu, &memory_properties);
    VkPhysicalDeviceProperties props;
    vkGetPhysicalDeviceProperties(gpu, &props);
    printf("%s; validation=%d\n", props.deviceName, validation_enabled);
    uint32_t nq = 32;
    VkQueueFamilyProperties families[32];
    vkGetPhysicalDeviceQueueFamilyProperties(gpu, &nq, families);
    unsigned family = 0;
    while (family < nq &&
           !(families[family].queueFlags & VK_QUEUE_GRAPHICS_BIT))
        family++;
    assert(family < nq);
    float priority = 1;
    VkDeviceQueueCreateInfo qi = {
        .sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO,
        .queueFamilyIndex = family,
        .queueCount = 1,
        .pQueuePriorities = &priority
    };
    VkDeviceCreateInfo di = { .sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO,
                              .queueCreateInfoCount = 1,
                              .pQueueCreateInfos = &qi };
    VK_CHECK(vkCreateDevice(gpu, &di, NULL, &device));
    VkQueue queue;
    vkGetDeviceQueue(device, family, 0, &queue);
    VkCommandPoolCreateInfo pi = {
        .sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO,
        .flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT,
        .queueFamilyIndex = family
    };
    VkCommandPool pool;
    VK_CHECK(vkCreateCommandPool(device, &pi, NULL, &pool));
    VkCommandBufferAllocateInfo ca = {
        .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
        .commandPool = pool,
        .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY,
        .commandBufferCount = 1
    };
    VkCommandBuffer cmd;
    VK_CHECK(vkAllocateCommandBuffers(device, &ca, &cmd));
    const VkImageAspectFlags ds =
        VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT;

    const unsigned scales[] = { 1, 2, 4 };
    const VkFormat formats[] = { VK_FORMAT_R8G8B8A8_UNORM,
                                 VK_FORMAT_B8G8R8A8_UNORM };
    unsigned cases = 0, pixel_checks = 0;
    for (unsigned si = 0; si < 3; si++)
        for (unsigned format = 0; format < 2; format++) {
            unsigned scale = scales[si], w = 8 * scale, h = 6 * scale;
            size_t pixels = w * h;
            Image depth = image(w, h, VK_FORMAT_D32_SFLOAT_S8_UINT, ds);
            Image color =
                image(w, h, formats[format], VK_IMAGE_ASPECT_COLOR_BIT);
            SurfaceBinding c = { .width = 8,
                                 .height = 6,
                                 .image_view = color.view,
                                 .host_fmt = { VK_IMAGE_ASPECT_COLOR_BIT,
                                               formats[format] } };
            SurfaceBinding z = { .width = 8,
                                 .height = 6,
                                 .image_view = depth.view,
                                 .host_fmt = { ds,
                                               VK_FORMAT_D32_SFLOAT_S8_UINT } };
            c.initialized = z.initialized = true;
            PGRAPHVkState r = { .device = device,
                                .command_buffer = cmd,
                                .color_binding = &c,
                                .zeta_binding = &z,
                                .in_command_buffer = true };
            NV2AState d = { .pgraph = { .vk_renderer_state = &r,
                                        .scale = scale,
                                        .surface_binding_dim = { 8, 6 } } };
            RenderPassState state = { formats[format],
                                      VK_FORMAT_D32_SFLOAT_S8_UINT };
            r.render_pass = create_render_pass(&r, &state);
            VkPipelineLayoutCreateInfo pli = {
                .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO
            };
            VK_CHECK(vkCreatePipelineLayout(device, &pli, NULL,
                                            &r.clear_pipeline_layout));
            SpvStaticModule modules[] = { pgraph_spv_fullscreen_vertex(),
                                          pgraph_spv_solid_fragment() };
            VkShaderModule *names[] = { &r.quad_vert_module,
                                        &r.solid_frag_module };
            for (unsigned i = 0; i < 2; i++) {
                VkShaderModuleCreateInfo sm = {
                    .sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO,
                    .codeSize = modules[i].num_words * 4,
                    .pCode = modules[i].words
                };
                VK_CHECK(vkCreateShaderModule(device, &sm, NULL, names[i]));
            }
            VkBuffer buffer;
            VkBufferCreateInfo bi = { .sType =
                                          VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,
                                      .size = pixels * 9,
                                      .usage =
                                          VK_BUFFER_USAGE_TRANSFER_DST_BIT };
            VK_CHECK(vkCreateBuffer(device, &bi, NULL, &buffer));
            VkMemoryRequirements req;
            vkGetBufferMemoryRequirements(device, buffer, &req);
            VkMemoryAllocateInfo ai = {
                .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
                .allocationSize = req.size,
                .memoryTypeIndex =
                    memory_type(req.memoryTypeBits,
                                VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                                    VK_MEMORY_PROPERTY_HOST_COHERENT_BIT)
            };
            VkDeviceMemory mem;
            VK_CHECK(vkAllocateMemory(device, &ai, NULL, &mem));
            VK_CHECK(vkBindBufferMemory(device, buffer, mem, 0));
            unsigned unbinds = 0;
            for (unsigned mask = 0; mask < 16; mask++)
                for (unsigned flags = 0; flags < 4; flags++)
                    for (unsigned rectangle = 0; rectangle < 2; rectangle++) {
                        VkCommandBufferBeginInfo begin = {
                            .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO
                        };
                        VK_CHECK(vkBeginCommandBuffer(cmd, &begin));
                        barrier(cmd, depth, ds, VK_IMAGE_LAYOUT_UNDEFINED,
                                VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                                VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
                                VK_PIPELINE_STAGE_TRANSFER_BIT, 0,
                                VK_ACCESS_TRANSFER_WRITE_BIT);
                        VkClearDepthStencilValue initial = { 0.75f, 0xa5 };
                        VkImageSubresourceRange dr = { ds, 0, 1, 0, 1 };
                        vkCmdClearDepthStencilImage(
                            cmd, depth.handle,
                            VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &initial, 1,
                            &dr);
                        barrier(
                            cmd, depth, ds,
                            VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                            VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
                            VK_PIPELINE_STAGE_TRANSFER_BIT,
                            VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT |
                                VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT,
                            VK_ACCESS_TRANSFER_WRITE_BIT,
                            VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT |
                                VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT);
                        barrier(cmd, color, VK_IMAGE_ASPECT_COLOR_BIT,
                                VK_IMAGE_LAYOUT_UNDEFINED,
                                VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                                VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
                                VK_PIPELINE_STAGE_TRANSFER_BIT, 0,
                                VK_ACCESS_TRANSFER_WRITE_BIT);
                        VkClearColorValue original = { { 0, 1, 1, 0 } };
                        VkImageSubresourceRange cr = {
                            VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1
                        };
                        vkCmdClearColorImage(
                            cmd, color.handle,
                            VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &original, 1,
                            &cr);
                        barrier(cmd, color, VK_IMAGE_ASPECT_COLOR_BIT,
                                VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                                VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                                VK_PIPELINE_STAGE_TRANSFER_BIT,
                                VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                                VK_ACCESS_TRANSFER_WRITE_BIT,
                                VK_ACCESS_COLOR_ATTACHMENT_READ_BIT |
                                    VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT);
                        d.pgraph.rect_x =
                            rectangle ? 6 | (12 << 16) : 1 | (5 << 16);
                        d.pgraph.rect_y =
                            rectangle ? 4 | (9 << 16) : 2 | (4 << 16);
                        unsigned parameter =
                            (mask << 4) |
                            (flags & 1 ? NV097_CLEAR_SURFACE_Z : 0) |
                            (flags & 2 ? NV097_CLEAR_SURFACE_STENCIL : 0);
                        /* Parent code defensively excludes clears here. With
                         * optional clear objects, admission owns that decision:
                         * exercise its real no-draw path with stale SO metadata.
                         * Zero color bits create no PSO and preserve the ledger. */
                        prepare_object_binding(&r);
                        create_frame_buffer(&d.pgraph);
                        d.pgraph.clearing = true;
#if VK_CLEAR_OPTIONAL_OBJECTS
                        unsigned saved_clear_parameter = r.clear_parameter;
                        r.clear_parameter = 0;
                        begin_pre_draw(&d.pgraph);
                        r.clear_parameter = saved_clear_parameter;
#endif
                        begin_render_pass(&d.pgraph);
                        end_draw(&d.pgraph);
                        d.pgraph.clearing = false;
                        check_object_unbound(&r, ++unbinds);
                        unsigned before = r.pipeline_cache.n;
                        unsigned native_before = pipeline_creations;
                        prepare_object_binding(&r);
                        pgraph_vk_clear_surface(&d, parameter);
                        check_object_unbound(&r, ++unbinds);
                        unsigned after = r.pipeline_cache.n;
                        assert(after == before + (rectangle == 0 && mask > 0 &&
                                                  mask < 15));
                        assert(pipeline_creations ==
                               native_before +
                                   (rectangle == 0 && mask > 0 && mask < 15));
                        /* A repeated masked clear must reuse the exact pipeline
                         * owner. */
                        prepare_object_binding(&r);
                        pgraph_vk_clear_surface(&d, parameter);
                        check_object_unbound(&r, ++unbinds);
                        assert(r.pipeline_cache.n == after &&
                               r.framebuffer_cache_n == 1);
                        assert(pipeline_creations ==
                               native_before +
                                   (rectangle == 0 && mask > 0 && mask < 15));
                        barrier(
                            cmd, depth, ds,
                            VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
                            VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                            VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT |
                                VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT,
                            VK_PIPELINE_STAGE_TRANSFER_BIT,
                            VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT |
                                VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
                            VK_ACCESS_TRANSFER_READ_BIT);
                        VkBufferImageCopy copies[2] = {
                            { .imageSubresource = { VK_IMAGE_ASPECT_DEPTH_BIT,
                                                    0, 0, 1 },
                              .imageExtent = { w, h, 1 } },
                            { .bufferOffset = pixels * 4,
                              .imageSubresource = { VK_IMAGE_ASPECT_STENCIL_BIT,
                                                    0, 0, 1 },
                              .imageExtent = { w, h, 1 } }
                        };
                        vkCmdCopyImageToBuffer(
                            cmd, depth.handle,
                            VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, buffer, 2,
                            copies);
                        barrier(cmd, color, VK_IMAGE_ASPECT_COLOR_BIT,
                                VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                                VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                                VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                                VK_PIPELINE_STAGE_TRANSFER_BIT,
                                VK_ACCESS_COLOR_ATTACHMENT_READ_BIT |
                                    VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
                                VK_ACCESS_TRANSFER_READ_BIT);
                        VkBufferImageCopy copy = {
                            .bufferOffset = pixels * 5,
                            .imageSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0,
                                                  0, 1 },
                            .imageExtent = { w, h, 1 }
                        };
                        vkCmdCopyImageToBuffer(
                            cmd, color.handle,
                            VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, buffer, 1,
                            &copy);
                        VkBufferMemoryBarrier bb = {
                            .sType = VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER,
                            .srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT,
                            .dstAccessMask = VK_ACCESS_HOST_READ_BIT,
                            .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                            .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                            .buffer = buffer,
                            .size = VK_WHOLE_SIZE
                        };
                        vkCmdPipelineBarrier(cmd,
                                             VK_PIPELINE_STAGE_TRANSFER_BIT,
                                             VK_PIPELINE_STAGE_HOST_BIT, 0, 0,
                                             NULL, 1, &bb, 0, NULL);
                        VK_CHECK(vkEndCommandBuffer(cmd));
                        VkSubmitInfo submit = {
                            .sType = VK_STRUCTURE_TYPE_SUBMIT_INFO,
                            .commandBufferCount = 1,
                            .pCommandBuffers = &cmd
                        };
                        VkFence fence;
                        VkFenceCreateInfo fi = {
                            .sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO
                        };
                        VK_CHECK(vkCreateFence(device, &fi, NULL, &fence));
                        VK_CHECK(vkQueueSubmit(queue, 1, &submit, fence));
                        VK_CHECK(vkWaitForFences(device, 1, &fence, VK_TRUE,
                                                 10000000000ull));
                        uint8_t *mapped;
                        VK_CHECK(vkMapMemory(device, mem, 0, VK_WHOLE_SIZE, 0,
                                             (void **)&mapped));
                        for (unsigned y = 0; y < h; y++)
                            for (unsigned x = 0; x < w; x++) {
                                unsigned gx = x / scale, gy = y / scale;
                                bool inside = rectangle ? (gx >= 6 && gy >= 4) :
                                                          (gx >= 1 && gx <= 5 &&
                                                           gy >= 2 && gy <= 4);
                                float depth_value;
                                memcpy(&depth_value,
                                       mapped + ((size_t)y * w + x) * 4, 4);
                                assert(depth_value ==
                                       (inside && (flags & 1) ? 0.25f : 0.75f));
                                assert(mapped[pixels * 4 + (size_t)y * w + x] ==
                                       (inside && (flags & 2) ? 0x3c : 0xa5));
                                const uint8_t initial_color[] = { 0, 255, 255,
                                                                  0 },
                                              clear_color[] = { 255, 0, 0,
                                                                255 };
                                const uint8_t *pixel = mapped + pixels * 5 +
                                                       ((size_t)y * w + x) * 4;
                                for (unsigned channel = 0; channel < 4;
                                     channel++) {
                                    unsigned logical = format && channel < 3 ?
                                                           2 - channel :
                                                           channel;
                                    unsigned expected =
                                        inside && (mask & (1u << logical)) ?
                                            clear_color[logical] :
                                            initial_color[logical];
                                    assert(pixel[channel] == expected);
                                }
                                pixel_checks += 6;
                            }
                        vkUnmapMemory(device, mem);
                        vkDestroyFence(device, fence, NULL);
                        VK_CHECK(vkResetCommandBuffer(cmd, 0));
                        cases++;
                    }
            assert(r.pipeline_cache.n == 56);
            for (unsigned i = 0; i < r.pipeline_cache.n; i++)
                vkDestroyPipeline(device, r.pipeline_cache.entries[i].pipeline,
                                  NULL);
            vkDestroyPipelineLayout(device, r.clear_pipeline_layout, NULL);
            vkDestroyShaderModule(device, r.quad_vert_module, NULL);
            vkDestroyShaderModule(device, r.solid_frag_module, NULL);
            for (int i = 0; i < r.framebuffer_cache_n; i++)
                vkDestroyFramebuffer(device, r.framebuffer_cache[i].framebuffer,
                                     NULL);
            vkDestroyRenderPass(device, r.render_pass, NULL);
            vkDestroyBuffer(device, buffer, NULL);
            vkFreeMemory(device, mem, NULL);
            Image all[] = { depth, color };
            for (unsigned i = 0; i < 2; i++) {
                vkDestroyImageView(device, all[i].view, NULL);
                vkDestroyImage(device, all[i].handle, NULL);
                vkFreeMemory(device, all[i].memory, NULL);
            }
        }
    vkDestroyCommandPool(device, pool, NULL);
    vkDestroyDevice(device, NULL);
    if (messenger)
        destroy(instance, messenger, NULL);
    vkDestroyInstance(instance, NULL);
    /* Baseline evidence: these are real draw-side classic creations, not a
     * claim that the prepared no-compilation target is already satisfied. */
    assert(pipeline_creations == 336);
    printf("masked clear: %u workloads, %u exact channel/depth/stencil "
           "comparisons; all masks, two formats, 1x/2x/4x, clipped rectangles, "
           "exact pipeline reuse and modeled SO unbind; classic_PSOs=%u; "
           "validation_errors=%u\n",
           cases, pixel_checks, pipeline_creations, errors);
    return errors ? 1 : 0;
}
