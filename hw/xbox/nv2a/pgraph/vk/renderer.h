/*
 * Geforce NV2A PGRAPH Vulkan Renderer
 *
 * Copyright (c) 2024-2025 Matt Borgerson
 * Copyright (c) 2026 Réda Chérif-Touil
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

#ifndef HW_XBOX_NV2A_PGRAPH_VK_RENDERER_H
#define HW_XBOX_NV2A_PGRAPH_VK_RENDERER_H

#include "qemu/osdep.h"
#include "hw/xbox/nv2a/pgraph/spv/utility.h"
#include "qemu/thread.h"
#include "qemu/queue.h"
#include "qemu/lru.h"
#include "hw/hw.h"
#include "hw/xbox/nv2a/nv2a_int.h"
#include "hw/xbox/nv2a/nv2a_regs.h"
#include "hw/xbox/nv2a/pgraph/cost.h"
#include "hw/xbox/nv2a/pgraph/gamma.h"
#include "hw/xbox/nv2a/pgraph/surface.h"
#include "hw/xbox/nv2a/pgraph/scanout.h"
#include "hw/xbox/nv2a/pgraph/texture.h"
#include "hw/xbox/nv2a/pgraph/glsl/shaders.h"
#include "hw/xbox/nv2a/pgraph/glsl/motion.h"
#include "hw/xbox/nv2a/pgraph/pool.h"
#include "hw/xbox/nv2a/pgraph/glsl/uniform-cache.h"

#include <vulkan/vulkan.h>
#include <vk_dispatch.h>
#include "memory.h"
#include "frame-handoff.h"

#include "libretro_shared.h"

#include "debug.h"
#include "constants.h"
#include "glsl.h"
#include "vertex-format.h"

#define HAVE_EXTERNAL_MEMORY 1

typedef struct MemorySyncRequirement {
    hwaddr addr, size;
} MemorySyncRequirement;

/* One cached copy-on-write snapshot of vertex RAM (sync_vertex_ram_buffer). */
typedef struct VertexCowCacheEntry {
    hwaddr addr;
    VkDeviceSize size;
    VkDeviceSize arena_offset;
    uint32_t epoch;
    uint32_t ahead; /* ahead.serial, made ahead of a flip then; or 0 */
    uint8_t slot;
    bool valid;
} VertexCowCacheEntry;

typedef struct RenderPassState {
    VkFormat color_format;
    VkFormat zeta_format;
} RenderPassState;

typedef struct RenderPass {
    RenderPassState state;
    VkRenderPass render_pass;
} RenderPass;

typedef struct PipelineKey {
    bool clear;
    RenderPassState render_pass_state;
    ShaderState shader_state;
    uint32_t regs[9];
    VkVertexInputBindingDescription binding_descriptions[NV2A_VERTEXSHADER_ATTRIBUTES];
    VkVertexInputAttributeDescription attribute_descriptions[NV2A_VERTEXSHADER_ATTRIBUTES];
    uint32_t prepared_vertex; /* zero ordinary; explicit prepared bank identity */
} PipelineKey;

typedef struct PipelineBinding {
    LruNode node;
    PipelineKey key;
    VkPipelineLayout layout; /* borrowed from renderer graphics/clear table */
    VkPipeline pipeline;
    VkRenderPass render_pass;
    unsigned int draw_time;
    bool has_dynamic_line_width;
} PipelineBinding;

enum Buffer {
    BUFFER_STAGING_DST,
    BUFFER_STAGING_SRC,
    BUFFER_COMPUTE_DST,
    BUFFER_COMPUTE_SRC,
    BUFFER_INDEX,
    BUFFER_INDEX_STAGING,
    BUFFER_VERTEX_RAM,
    BUFFER_VERTEX_INLINE,
    BUFFER_VERTEX_INLINE_STAGING,
    BUFFER_UNIFORM,
    BUFFER_UNIFORM_STAGING,
    /* the GPU unswizzle's output ring (unswizzle.c) */
    BUFFER_UNSWIZZLE_OUT,
    BUFFER_DISPLAY_GAMMA,
    BUFFER_COUNT
};

/* Each staging buffer and the device buffer its sync copy fills, in the
 * order of alt_staging[] and alt_device[] (buffer.c). */
typedef struct StagedBuffer {
    int staging, device;
} StagedBuffer;
extern const StagedBuffer pgraph_vk_staged_buffers[3];

typedef struct StorageBuffer {
    VkBuffer buffer;
    VkBufferUsageFlags usage;
    XemuVkMemoryRequest alloc_info;
    XemuVkAllocation allocation;
    VkMemoryPropertyFlags properties;
    size_t buffer_offset;
    size_t buffer_size;
    uint8_t *mapped;
} StorageBuffer;

typedef struct SurfaceBinding {
    QTAILQ_ENTRY(SurfaceBinding) entry;
    MemAccessCallback *access_cb;

    hwaddr vram_addr;

    SurfaceShape shape;
    uintptr_t dma_addr;
    uintptr_t dma_len;
    bool color;
    bool swizzle;
    bool native_resolution; /* display background, independent of render scale */

    unsigned int width;
    unsigned int height;
    unsigned int pitch;
    size_t size;

    bool cleared;
    int frame_time;
    int draw_time;
    bool draw_dirty;
    bool download_pending;
    bool upload_pending;
    /* Guest CPU reads of this surface's RAM; consumed by the eviction
     * dead-writeback predicate (pgraph_writeback_dead). */
    unsigned int cpu_reads;
    /* Lazy writeback: eviction writeback owed, run only if a texture
     * load, CPU access or savevm reads that RAM (image kept meanwhile). */
    bool writeback_owed;
    /* In-place sampling: set while the image rests in SHADER_READ_ONLY
     * (sampled in place); a writer transitions it out and clears this. */
    bool in_shader_read;
    /* submit_count when the borrow transition was recorded: while equal, the
     * image still rests in its attachment layout (open recording). */
    uint32_t borrow_submit;

    BasicSurfaceFormatInfo fmt;
    SurfaceFormatInfo host_fmt;

    VkImage image;
    VkImageView image_view;
    uint64_t image_seq; /* distinguishes recycled view handles in display sets */
    XemuVkAllocation allocation;
    /* How the images were created: the image pool's exact keys
     * when they retire (surface.c destroy_surface_image) */
    VkImageCreateInfo image_ci, scratch_ci;

    /* For an upload (the CPU's data goes through it) and a downscaled
     * read-back; made the first time one needs it (surface.c
     * ensure_surface_scratch), so a surface only drawn has none */
    VkImage image_scratch;
    VkImageLayout image_scratch_current_layout;
    XemuVkAllocation allocation_scratch;

    /* A colour surface's motion vectors, while the frontend's temporal
     * upscaler takes the frames (PGRAPHVkState.motion): drawn beside the
     * colour, in COLOR_ATTACHMENT_OPTIMAL between uses; and the depth
     * surface last bound with it (draw.c create_frame_buffer) */
    VkImage mv_image;
    VkImageView mv_view;
    XemuVkAllocation mv_allocation;
    VkImageCreateInfo mv_ci;
    bool mv_zeta;
    hwaddr mv_zeta_addr;
    float mv_jitter[2]; /* its last draw's sub-pixel offset, in pixels */

    bool initialized;
} SurfaceBinding;

#define PGRAPH_VK_MOTION_FORMAT VK_FORMAT_R16G16_SFLOAT

/* Immutable same-device creation inputs. A worker job owns this snapshot
 * through the driver's synchronous create call; lifecycle quiescence pins
 * the device/layout, and metadata publication remains render-thread-only. */
typedef struct VkShaderObjectCreateContext {
    VkDevice device;
    VkDescriptorSetLayout layout;
    uint64_t generation;
    bool push_constants, geometry_shader;
} VkShaderObjectCreateContext;

typedef struct ShaderModuleInfo {
    int refcnt;
    /* Unique in this renderer, including after a driver handle is reused. */
    uint64_t identity;
    VkShaderModule module; /* native PSO/utility owner, zero for shader objects */
    VkShaderEXT shader_object;
    VkShaderStageFlagBits stage;
    struct ShaderModuleInfo *object_gpu_next;
    uint32_t object_retire_after;
    bool object_gpu_ref;
    ShaderLayouts *layouts;
    ShaderUniformLayout uniforms;
    ShaderUniformLayout push_constants;
    SpvReads reads; /* what the stage reads of uniforms */
    VshLitReads lit; /* ... of a vertex stage's, with the lights that are on */
    /* Packed uniforms are the comparison cache; only generations remain. */
    uint64_t uniform_epoch;
    unsigned uniform_sec_gen[UNISEC__COUNT];
    VshRows uniform_rows; /* the constants a vertex stage reads */
    bool uniform_valid;
    UniformInputs uniform_inputs; /* of the values not in sections */
    /* Immutable UBO snapshot in the current staging generation. */
    VkDeviceSize uniform_staged_offset;
    uint64_t uniform_staged_epoch;
    bool uniform_staged_valid;
    /* a vertex stage that writes motion vectors (shaders.c
     * vk_motion_map): its own constants end at mv_own */
    struct {
        uint32_t to, from, bytes;
    } mv_map[VshUniform__COUNT];
    uint32_t mv_own, mv_jitter;
    uint16_t mv_members;
    bool mv_mapped;
    PgraphMotionLast mv_last;
    uint16_t ready_vertex_index; /* bank slot+1, zero for ordinary modules */
    uint8_t ready_geometry_index; /* finite GS slot+1, zero for ordinary owners */
    uint8_t ready_fragment_index; /* finite 2D FS slot+1, zero for ordinary owners */
} ShaderModuleInfo;

enum VkReadyVertexKind { VK_READY_VERTEX_NONE, VK_READY_VERTEX_PROGRAMMABLE, VK_READY_VERTEX_FF };
#define VK_READY_VERTEX_VERSION 2u
#define VK_READY_VERTEX_STAGES 120u
#define VK_READY_GEOMETRY_STAGES 16u
#define VK_READY_GEOMETRY_VERSION 2u
#define VK_READY_GEOMETRY_BYTES 32u
#define VK_READY_FRAGMENT_STAGES 4u
#define VK_READY_FRAGMENT_VERSION 1u
#define VK_READY_FRAGMENT_OFFSET 1616u
#define VK_READY_FRAGMENT_BYTES 32u
#define VK_READY_FRAGMENT_TOTAL 1648u

typedef struct ShaderModuleCacheKey {
    VkShaderStageFlagBits kind;
    uint32_t native_kind; /* 0 VkShaderModule, 1 VkShaderEXT; never persistent pointers */
    union {
        struct {
            uint16_t ready_kind, ready_version;
            bool ready_float32;
            /* the stage also writes motion vectors (motion.c); in the
             * padding here, as below: the key keeps its size */
            bool motion;
            VshState state;
            GenVshGlslOptions glsl_opts;
        } vsh;
        struct {
            GeomState state;
            GenGeomGlslOptions glsl_opts;
            uint16_t ready_kind, ready_version;
            bool motion;
        } geom;
        struct {
            PshState state;
            GenPshGlslOptions glsl_opts;
            uint16_t ready_kind, ready_version;
            bool motion;
        } psh;
    };
} ShaderModuleCacheKey;

typedef struct ShaderModuleCacheEntry {
    LruNode node;
    ShaderModuleCacheKey key;
    ShaderModuleInfo *module_info;
} ShaderModuleCacheEntry;

typedef struct ShaderBinding {
    LruNode node;
    bool ready_vertex_route; /* independent of the unmodified guest state */
    bool ready_fragment_route;
    bool shader_object_route;
    ShaderState state;
    struct {
        ShaderModuleInfo *module_info;
        VshUniformLocs uniform_locs;
    } vsh;
    struct {
        ShaderModuleInfo *module_info;
    } geom;
    struct {
        ShaderModuleInfo *module_info;
        PshUniformLocs uniform_locs;
    } psh;
} ShaderBinding;

typedef struct TextureKey {
    TextureShape state;
    hwaddr texture_vram_offset;
    hwaddr texture_length;
    hwaddr palette_vram_offset;
    hwaddr palette_length;
    float scale;
    bool byte_reinterpret; /* private native-size GPU snapshot, not RAM data */
    uint32_t filter;
    uint32_t address;
    uint32_t border_color;
    uint32_t max_anisotropy;
} TextureKey;

typedef struct TextureBinding {
    LruNode node;
    TextureKey key;
    VkImage image;
    VkImageLayout current_layout;
    VkImageView image_view;
    XemuVkAllocation allocation;
    VkSampler sampler;
    bool possibly_dirty;
    uint64_t hash;
    unsigned int draw_time;
    uint32_t submit_time;
    bool image_referenced; /* current image has recorded draw references */
    unsigned int sampled_frame; /* last bind use, including the fast path */
    /* Monotonic creation id: tells a recreated texture apart from the one
     * previously in this node even if the driver recycled the Vk handles. */
    uint64_t seq;
    /* Last content validation frame. Dirty-page and GPU-write invalidation
     * reset this stamp so later draws can revalidate immediately. */
    unsigned int validation_frame;
    /* In-place sampling: the image is the surface's own (never destroy it);
     * image_view is a private view on it, owned by this binding. */
    bool s2t_borrowed;
    bool depth_source_copy; /* draw_time identifies a GPU depth snapshot */
    unsigned int cube_source_draw_time[6];
    unsigned int cube_source_mask; /* bit per GPU-produced cube face */
    bool logo; /* doge mode: the SEGABOOT logo replaced */
    VkImageCreateInfo image_ci; /* creation parameters (image pool key) */
} TextureBinding;

#define PGRAPH_VK_MAX_QUERIES 1024

typedef struct QueryReport {
    QSIMPLEQ_ENTRY(QueryReport) entry;
    bool clear;
    uint32_t parameter;
    unsigned int query_count;
} QueryReport;

typedef struct PvideoState {
    bool enabled;
    hwaddr base;
    hwaddr limit;
    hwaddr offset;

    int pitch;
    int format;

    int in_width;
    int in_height;
    int out_width;
    int out_height;

    int in_s;
    int in_t;
    int out_x;
    int out_y;

    float scale_x;
    float scale_y;

    bool color_key_enabled;
    uint32_t color_key;
} PvideoState;

/* Single-time command buffers in flight at most (renderer.h aux). */
#define PGRAPH_VK_AUX_SLOTS 8

typedef struct PGRAPHVkDisplayState {
    ShaderModuleInfo *display_frag, *native_frag;
    PGRAPHGammaState gamma;
    uint64_t gamma_uploaded[PGRAPH_GAMMA_SLOTS];
    VkDescriptorSetLayout gamma_set_layout;
    VkDescriptorSet gamma_sets[PGRAPH_GAMMA_SLOTS];

    VkDescriptorPool descriptor_pool;
    VkDescriptorSetLayout descriptor_set_layout;
    /* One set per source, eight worst-case presentations in flight.
     * Background rectangles share one set without rewriting its bindings. */
#define PGRAPH_VK_SCANOUT_DIRECT_LAYERS PGRAPH_SCANOUT_LAYERS
#define PGRAPH_VK_DISPLAY_SETS (PGRAPH_GAMMA_SLOTS * (PGRAPH_VK_SCANOUT_DIRECT_LAYERS + 1))
    VkDescriptorSet descriptor_sets[PGRAPH_VK_DISPLAY_SETS];
    int descriptor_index;
    struct {
        VkImageView source, video;
        uint64_t source_seq, video_seq;
    } descriptor_keys[PGRAPH_VK_DISPLAY_SETS];

    VkPipelineLayout pipeline_layout;
    VkPipeline pipeline, byte_pipeline;

    VkRenderPass render_pass;
    VkFramebuffer framebuffer;

    VkImage image;
    VkImageView image_view;
    VkDeviceMemory memory;
    VkSampler sampler;

    struct {
        PvideoState state;
        /* Last uploaded source; destination/crop changes reuse its pixels. */
        bool upload_valid;
        hwaddr upload_addr;
        int upload_pitch, upload_format, upload_width, upload_height;
        uint64_t seq;
        int width, height;
        VkImage image;
        VkImageView image_view;
        XemuVkAllocation allocation;
        VkSampler sampler;
        bool storage;
        VkImageCreateInfo image_ci; /* exact key for retired allocation reuse */
        struct {
            VkDescriptorPool pool;
            VkDescriptorSetLayout set_layout;
            VkDescriptorSet sets[PGRAPH_VK_AUX_SLOTS];
            VkPipelineLayout layout;
            VkPipeline pipeline;
            VkBuffer source[PGRAPH_VK_AUX_SLOTS];
            VkDeviceSize source_offset[PGRAPH_VK_AUX_SLOTS];
            VkDeviceSize source_range[PGRAPH_VK_AUX_SLOTS];
            VkImageView output[PGRAPH_VK_AUX_SLOTS];
        } convert;
    } pvideo;

    int width, height;
    int draw_time;

    // OpenGL Interop
#ifdef WIN32
    HANDLE handle;
#else
    int fd;
    // A second fd of the memory, for the libretro frontend's device (the
    // first one belongs to GL once imported). Stored plus one, so the
    // zero-initialised state means "none". Taken by
    // nv2a_take_vk_display_fd(), which hands over its ownership.
    int frontend_fd_plus1;
#endif
    GLuint gl_memory_obj;
    GLuint gl_texture_id;

    // On the device shared with the frontend (libretro_shared.h): the frame
    // handed over, one image for each of the frontend's sync indices - the
    // display is drawn into the current one - and the ones replaced at a
    // resize, destroyed once no frame can still be using them.
    struct PGRAPHVkFrameImage {
        VkImage image;
        VkDeviceMemory memory;
        VkImageView view;
        VkFramebuffer framebuffer;
        int width, height;
        bool ready;
        /* the frame's motion vectors and depth for the frontend's
         * upscaler, copies the surfaces are drawn past: inputs 0 none,
         * 1 with them, 2 and nothing before this frame applies */
        VkImage mv_image, depth_image;
        VkDeviceMemory mv_memory, depth_memory;
        VkImageView mv_view, depth_view;
        VkFormat depth_format;
        int inputs;
        float jitter_x, jitter_y;
        uint64_t retire_at; /* display submission serial protecting last frontend read */
    } frames[XEMU_LIBRETRO_VK_FRAMES], retired[XEMU_LIBRETRO_VK_FRAMES * 2];
    // Each sync index's command buffer, fence and, where the renderer has a
    // queue of its own, the semaphores between its queue and the
    // frontend's (display.c submit_frame)
    struct PGRAPHVkFrameSync {
        VkCommandBuffer cmd;
        VkFence fence;
        bool pending;
        uint64_t serial;
        VkSemaphore drawn, shown;
    } sync[XEMU_LIBRETRO_VK_FRAMES];
    VkCommandPool frame_pool;
    // The last frame's `shown`, for the renderer's next submission to wait
    // for (pgraph_vk_queue_submit); none while the queue is shared
    VkSemaphore shown_pending;
    uint64_t frame_count;
    uint64_t submitted, settled; /* display reads protecting retired inputs */
    /* How many of the pictures rendered were another guest frame than the
     * one before: another surface, or one drawn to since */
    uint64_t guest_frame_count;
    hwaddr last_surface_addr;
    /* The frame image the last display render went into and its number,
     * one word for the frontend's thread (display.c): the slot in the low
     * byte, the count above it. The slots are this thread's ring, filled
     * in turn, so a slot the frontend holds is not drawn again until every
     * other has been. */
    retro_atomic_64_t published;
    PGRAPHVkFrameHandoff handoff;
    unsigned next_slot;
    /* the frame being drawn goes to the frontend's upscaler with its
     * motion vectors, and the depth surface drawn with it or NULL
     * (display.c) */
    struct SurfaceBinding *motion_depth;
    bool motion_inputs;
    VkFormat motion_depth_format; /* 0: the frame goes without */
    /* The display mode the last frame was drawn in (present_scanout) */
    uint32_t last_line_offset;
    unsigned int last_mode_width, last_mode_height, last_scale;
    bool last_pvideo; /* the picture drawn last has the overlay in it */
    bool last_interlaced;
    bool retry_pending; /* next display slot was busy: do not lose mode-only redraw */
    /* The frontend found nothing new: look at the scanout again (a front
     * buffer drawn to in place, the video overlay) */
    retro_atomic_int_t check_pending;
} PGRAPHVkDisplayState;

typedef struct PGRAPHVkComputeState {
    VkDescriptorPool descriptor_pool;
    VkDescriptorSetLayout descriptor_set_layout;
    /* Fixed device-pack, host-pack and unpack sets; refreshed after their
     * buffers are recreated (surface-compute.c write_descriptor_sets). */
    VkDescriptorSet set_pack, set_unpack, set_pack_readback;
    VkPipelineLayout pipeline_layout;
    /* Two formats, pack/unpack: prepared before gameplay, no LRU misses. */
    VkPipeline pipelines[2][2];
    uint32_t workgroup_size;
} PGRAPHVkComputeState;

/* Main command buffers in the ring: a slot is recorded again two submissions
 * after its own, once its fence has settled. */
#define PGRAPH_VK_SLOTS 2
/* the rings they allocate from: staging, the unswizzle's output */
#define PGRAPH_VK_RING_STAGING 0
#define PGRAPH_VK_RING_UNSWIZZLE 1
#define PGRAPH_VK_RINGS 2

/* One sampler state of the sampler cache (texture.c). */
typedef struct VkSamplerCacheKey {
    uint32_t filter;
    uint32_t address;
    uint32_t border_color;
    uint32_t max_anisotropy;
    uint8_t color_format;
    uint8_t dimensionality;
    uint8_t levels;
    uint8_t min_mip, max_mip;
    uint8_t cubemap, border;
} VkSamplerCacheKey;

#define VK_SAMPLER_CACHE_SIZE 512

typedef struct PipelineLibraryLookup {
    uint64_t hash;
    unsigned index_plus_one; /* zero means no cached entry */
} PipelineLibraryLookup;

#define PGRAPH_VK_DESCRIPTOR_SETS 8192
#define PGRAPH_VK_DESCRIPTOR_HASHES 1024 /* a power of two */

typedef struct DescriptorSetKey {
    VkImageView views[NV2A_MAX_TEXTURES];
    VkSampler samplers[NV2A_MAX_TEXTURES];
    VkBuffer buffer;
    VkDeviceSize sizes[3];
} DescriptorSetKey;

typedef struct PGRAPHVkState {
    uint32_t vk_api_version;
    VkInstance instance;
    VkDebugUtilsMessengerEXT debug_messenger;
    int debug_depth;

    bool debug_utils_extension_enabled;
    bool custom_border_color_extension_enabled;
    bool memory_budget_extension_enabled;
    bool external_memory_host_extension_enabled;
    bool pipeline_library_extension_enabled;
    bool pipeline_library;
    bool host_query_reset;
    /* Vulkan 1.3 shaderDemoteToHelperInvocation enabled: SPIR-V 1.6 may
     * lower discard to OpDemoteToHelperInvocation. Else SPIR-V 1.5. */
    bool shader_demote;
    bool eds_extension_enabled;
    bool eds3_extension_enabled;
    bool vertex_input_dynamic_extension_enabled;

    /* Resolved dynamic-state capabilities (extension + feature bit). */
    bool dyn_cull_front;
    bool dyn_blend;
    bool dyn_vertex_input;
    /* Pipeline libraries: shader halves compiled once, linked per draw,
     * kept for the renderer's life (draw.c). */
    GArray *gpl_pre, *gpl_frag;
    PipelineLibraryLookup gpl_lookup_cache[2][64];
    /* Pump known native render passes round-robin (draw.c), retaining the
     * next seed state and states whose SPIR-V was not ready yet per pass.
     * These owners die with the renderer, so a new renderer pumps again. */
    struct {
        RenderPassState rp[4];
        unsigned n, pos[4], rpos[4];
          unsigned next_pass;
        GArray *retry[4];
        uint64_t *state_hash;
        const ShaderState *state_hash_base;
        unsigned state_hash_n;
    } pump;

    /* What draws have set in this command buffer, so that each command goes
     * out only when its own value changes. A bind of another draw's pipeline
     * leaves it be: they all have the same dynamic states, but for the line
     * width. Not valid: nothing of it is known (a clear's pipeline has static
     * states, shader objects others). */
    struct {
        bool valid;
        uint32_t blend, blendcolor, control_0, setupraster;
        uint32_t control_1, control_2, topology;
        float margin, margin_slope;
        VkPipeline pipeline;
        VkExtent2D viewport;
        VkRect2D scissor;
        bool line_width_known;
        float line_width;
    } dyn_last;
    /* The same for what draws bind and push; no clear touches these. */
    struct {
        VkBuffer index;
        VkIndexType index_type;
        VkPipelineLayout sets_layout, push_layout;
        VkDescriptorSet set;
        uint32_t offsets[3];
        unsigned vertex_n, push_n;
        VkBuffer vertex[NV2A_VERTEXSHADER_ATTRIBUTES];
        VkDeviceSize vertex_at[NV2A_VERTEXSHADER_ATTRIBUTES];
        float push[NV2A_VERTEXSHADER_ATTRIBUTES][4];
    } bound;
    /* Vertex input last set in this command buffer: vkCmdSetVertexInputEXT
     * rebuilds fetch state on some drivers (MEASURED on AMD Windows). */
    struct {
        bool valid;
        int nb, na;
        VkVertexInputBindingDescription bind[NV2A_VERTEXSHADER_ATTRIBUTES];
        VkVertexInputAttributeDescription attr[NV2A_VERTEXSHADER_ATTRIBUTES];
    } vi_last;

    VkPhysicalDevice physical_device;
    VkPhysicalDeviceFeatures enabled_physical_device_features;
    VkPhysicalDeviceProperties device_props;
    VkDevice device;
    XemuVkAllocator allocator;
    unsigned int reserved_surface_scale;
    uint32_t allocator_last_submit_index;

    VkQueue queue;
    VkCommandPool command_pool;
    /* The mains and the syncs (one of each per slot), then the aux ring. */
    VkCommandBuffer command_buffers[2 * PGRAPH_VK_SLOTS + PGRAPH_VK_AUX_SLOTS];

    VkCommandBuffer command_buffer;
    bool budget_check_pending;
    unsigned int command_buffer_start_time;
    bool in_command_buffer;
    uint32_t submit_count;
    /* submit_count at the last teardown_after_settle: every submission at or
     * below it has retired. */
    uint32_t settled_submit;

    /* The aux ring (command.c): single-time command buffers - texture and
     * surface uploads, the display - submitted without a wait, each with a
     * fence of its own and the range of the staging ring it reads. A slot
     * is reused once its fence has signalled, PGRAPH_VK_AUX_SLOTS
     * submissions later. */
    struct PGRAPHVkAuxSlot {
        VkCommandBuffer cmd;
        VkFence fence;
        uint64_t serial;
        bool pending;
        /* A full wrapped recording has the same head as its start; track
         * use explicitly instead of treating equal positions as empty. */
        bool ring_used[PGRAPH_VK_RINGS];
        /* First reserved byte in each ring. Only the oldest live start is
         * needed to bound free space; per-submission ends are redundant. */
        size_t ring_start[PGRAPH_VK_RINGS];
    } aux[PGRAPH_VK_AUX_SLOTS];
    int aux_slot;           /* the slot recording, or the next to record */
    int aux_oldest;         /* the oldest pending slot */
    int aux_npending;
    uint64_t aux_submitted, aux_settled;
    bool in_aux_command_buffer;
    /* The rings the single-time command buffers use (command.c
     * pgraph_vk_ring_alloc): the staging ring in BUFFER_STAGING_SRC
     * (persistently mapped) and the GPU unswizzle's output ring in
     * BUFFER_UNSWIZZLE_OUT; the next byte to hand out of each */
    size_t ring_head[PGRAPH_VK_RINGS];

    /* The GPU unswizzle and swizzle (unswizzle.c): a compute pipeline
     * each, fixed ring/packed/depth descriptors and fused depth pipelines,
     * made at init. */
    struct {
        VkDescriptorPool pool;
        VkDescriptorSetLayout set_layout;
        VkDescriptorSet set, packed_set, depth_set;
        VkDescriptorSetLayout depth_set_layout;
        VkPipelineLayout depth_layout;
        VkPipeline depth_pipelines[2];
        VkPipelineLayout layout;
        VkPipeline pipeline;
        VkPipeline swizzle_pipeline;
        bool ready;
    } unswizzle;

    /* Read-backs recorded into one single-time command buffer and waited
     * for once (surface.c readback_batch_*): open while a loop reads back
     * surfaces; the surfaces recorded, settled after the wait */
    struct {
        bool open;
        bool recording;
        VkCommandBuffer cmd;
        int n;
        SurfaceBinding *surfaces[64];
    } readback_batch;

    struct {
        bool enabled;
        uint8_t pending_mask; /* render-thread only; existing handle padding */
        VkDescriptorSetLayout set_layout;
        VkPipelineLayout layout;
        VkPipeline pipelines[2]; /* 2D array layer, 3D */
        unsigned format_count;
        struct {
            VkImageType type;
            VkImageTiling tiling;
            VkImageUsageFlags usage;
            VkImageCreateFlags flags;
            VkImageFormatProperties props;
        } formats[8];
        struct S3TCDecodeSlot {
            VkDescriptorPool pool;
            VkDescriptorSet sets[96];
            VkImageView views[96];
            unsigned used;
        } slots[PGRAPH_VK_AUX_SLOTS];
    } s3tc_decode;

    /* Rotation: an async finish submits this slot and records on into the
     * next without waiting. */
    int slot;
    /* submit_count at each slot's last submission: retired in order, a
     * slot's fence retires every submission up to it */
    uint32_t slot_submit[PGRAPH_VK_SLOTS];
    VkCommandBuffer slot_main[PGRAPH_VK_SLOTS];
    VkCommandBuffer slot_sync[PGRAPH_VK_SLOTS];
    VkFence slot_fence[PGRAPH_VK_SLOTS];
    bool slot_fence_pending[PGRAPH_VK_SLOTS];
    /* Second set of the staged buffers and of their device destinations,
     * swapped in at rotation after a submission that staged data: Vulkan
     * orders no memory between submissions, so the next sync copy must not
     * overwrite what a main still reads. */
    StorageBuffer alt_staging[3];
    StorageBuffer alt_device[3];

    /* Deferred destruction of what a slot or the open recording may still
     * use (pipelines, framebuffers, and the images, views and samplers that
     * textures and surfaces retire), drained once all has settled: at a
     * synchronous finish, the flip's at the latest. */
    struct XemuVkTrashEntry {
        VkPipeline pipeline;
        VkPipelineLayout layout;
        VkSampler sampler;
        VkFramebuffer framebuffer;
        VkImageView image_view;
        VkImage image;
        XemuVkAllocation allocation;
        VkImageCreateInfo image_ci; /* pooled image creation key */
        bool pool_ok;
        bool pool_view; /* retain the overlay's canonical 2D view with its image */
        /* the submission that may last use it: destroyed once it has
         * retired (pgraph_vk_slot_retired) */
        uint32_t retire_after;
        uint64_t display_after;
        uint64_t aux_after;
    } *trash;                       /* grown as needed: it never overflows */
    int trash_n, trash_cap;
    /* Retired texture, surface and overlay images kept for reuse
     * (pgraph_vk_image_pool_put). */
    struct XemuVkPooledImage {
        VkImage image;
        VkImageView view; /* optional canonical overlay view; never a texture view */
        XemuVkAllocation allocation;
        VkImageCreateInfo ci;
        size_t bytes;
        uint32_t heap;
        uint64_t seq;
    } image_pool[48];
    int image_pool_n;
    size_t image_pool_bytes;
    uint64_t image_pool_seq;

    /* Framebuffers cached by attachment views, render pass and size, so a
     * switch back to a live target reuses its framebuffer. Entries retire
     * through the trash when a view dies or the cache is full. */
    struct XemuVkFramebufferEntry {
        VkImageView color, zeta;
        VkRenderPass render_pass;
        uint32_t width, height;
        VkFramebuffer framebuffer;
        uint64_t last_use;
    } framebuffer_cache[64];
    int framebuffer_cache_n;
    uint64_t framebuffer_use_counter;
    VkFramebuffer framebuffer; /* the bound one; VK_NULL_HANDLE when stale */
    bool framebuffer_dirty;
    /* surface_update fast path (as GL): the write masks and surface type
     * of the last full pass. */
    bool last_color_write, last_zeta_write;
    unsigned int last_surface_type;
    /* Dropped when the surface leaves the valid list. */
    PGRAPHRtMemo rt_memo;
    /* Surface expiry is frame-granular: run it once per frame. */
    unsigned int expire_frame_time;
    /* Eager submission at render-target switches (surface.c): how many
     * a frame is decided from the previous frame's switch count. */
    unsigned rt_switches;
    unsigned eager_interval, eager_count;
    unsigned eager_draw_count; /* draws since the last eager submit */
    VkRenderPass render_pass;
    GArray *render_passes; // RenderPass
    bool in_render_pass;

    /* The frontend's temporal upscaler takes the frames (motion.c): fixed
     * for the renderer's life. Every stage also writes motion vectors,
     * into a second colour target. */
    bool motion;
    bool motion_reset;       /* the next frame has none before it */
    bool motion_flipped;     /* a flip ended the frame being shown */
    unsigned motion_scale;   /* the surface scale its render size asks */
    int motion_lod_bias8;    /* the texture LOD bias it asks, in 1/256 */
    struct PgraphMotion *mo; /* the constants of the frame before */
    bool in_draw;

    /* Exact graphics-layout owners; jobs/cache entries borrow until teardown. */
    VkPipelineLayout graphics_pipeline_layouts[NV2A_VERTEXSHADER_ATTRIBUTES + 1];
    VkPipelineLayout clear_pipeline_layout;
    Lru pipeline_cache;
    VkPipelineCache vk_pipeline_cache;
    /* Pipeline cache persistence helper (pgraph_vk_save_pipeline_cache) */
    struct VkPCacheWorker *pcache_worker;
    char *pcache_path;
    size_t pcache_saved_len;
    void *pcache_blob;
    size_t pcache_blob_capacity;
    PipelineBinding *pipeline_cache_entries;
    PipelineBinding *pipeline_binding;
    bool pipeline_binding_changed;
    /* A state met for the first time, drawn as its dynamic sibling this
     * draw: the draw path hands its pipeline to the worker (draw.c,
     * pipeline_ahead), under this draw's key. Set by pgraph_vk_bind_shaders,
     * taken by create_pipeline. */
    ShaderState ahead_state;
    uint64_t ahead_hash;
    /* Retry identity, never a retained ring/cache-node pointer. */
    unsigned sibling_ticket, sibling_generation;
    bool ahead_valid;
    bool sibling_retry;

    VkDescriptorPool descriptor_pool;
    VkDescriptorSetLayout descriptor_set_layout;
    /* One set per draw, sized so a full frame of a draw-heavy game (Silent
     * Scope Complete, MEASURED) fits without a mid-frame finish. */
    /* Each slot writes its own half of these, from descriptor_set_base,
     * once its last submission has retired (pgraph_vk_begin_command_buffer):
     * the other half may be read by the submission in flight. */
    VkDescriptorSet descriptor_sets[PGRAPH_VK_DESCRIPTOR_SETS];
    int descriptor_set_base;
    int descriptor_set_index;
    int descriptor_set_bound; /* the draw's: written now or before */
    /* What the sets of the open recording were written with, by their place
     * in its half, and by a hash the last of them, then the one before (1 +
     * its place, 0: none). Views and samplers live as long as the recording
     * (pgraph_vk_trash_push), so a handle means one of them all along. */
    DescriptorSetKey descriptor_keys[PGRAPH_VK_DESCRIPTOR_SETS /
                                     PGRAPH_VK_SLOTS];
    uint16_t descriptor_before[PGRAPH_VK_DESCRIPTOR_SETS / PGRAPH_VK_SLOTS];
    uint16_t descriptor_last[PGRAPH_VK_DESCRIPTOR_HASHES];

    StorageBuffer storage_buffers[BUFFER_COUNT];
    bool vertex_ram_coherent;
    /* Non-coherent mirror writes awaiting visibility at submission. */
    MemorySyncRequirement vertex_ram_dirty;

    MemorySyncRequirement vertex_ram_buffer_syncs[NV2A_VERTEXSHADER_ATTRIBUTES];
    size_t num_vertex_ram_buffer_syncs;
    /* Vertex RAM copy on write. A page's last submission that reads it in the
     * mirror (its number; submit_count + 1 is the open recording): not
     * overwritten there until that has run. stale: mirror pages behind guest RAM (after
     * a COW, or when another consumer took the NV2A dirty bit). New content
     * of such a page goes to an arena, for the draw being built only. */
    uint32_t *vertex_mirror_reader;
    unsigned long *vertex_stale_bitmap;
    size_t bitmap_size;
    /* Pages of vertices the game writes every frame (vertex.c
     * pgraph_vk_vertex_range_dirty): not write protected, compared. */
    struct {
        unsigned long *map; /* pages that are */
        uint16_t *slot;     /* a page's, in what is below */
        struct VertexHotSeen {
            int frame; /* it was last found written in */
            unsigned run; /* of frames one after another it was */
        } *seen;
        uint8_t *data; /* what each held when it was last looked at */
        struct VertexHotSlot {
            unsigned put, kicks; /* the guest's, as it was looked at */
            int frame;
            unsigned quiet; /* frames it was looked at and as before */
        } *slots;
        uint16_t *free;
        unsigned nfree;
    } vertex_hot;
    hwaddr vertex_hot_base; /* of the pages being asked about */
    StorageBuffer vertex_arena[2];
    bool vertex_arena_coherent[2];
    /* First unflushed non-coherent write; UINT64_MAX means clean. */
    VkDeviceSize vertex_arena_dirty_start[2];
    unsigned vertex_arena_pending; /* a bit each: cow staged, bind not
                                    * recorded yet */
    unsigned vertex_arena_cur;  /* the one written to */
    uint32_t vertex_arena_reader[2]; /* the last submission that binds it */
    /* Vertices of the draws ahead of a flip (pfifo.c pfifo_go_ahead),
     * recorded and not submitted: the guest may write them until the flip,
     * and what they are then is what is drawn (pgraph_vk_ahead_latch). */
    struct {
        unsigned long *read;    /* pages they read */
        unsigned long *changed; /* of these, written after the first one */
        unsigned long *mirror;  /* of these, in the mirror for them alone */
        unsigned long *late;    /* written after a draw some time: these get
                                 * a snapshot each frame, never one that a
                                 * submission reads already */
        size_t lo, hi;          /* the bitmaps' pages in use */
        unsigned n;
        struct {
            hwaddr addr;
            VkDeviceSize size, offset;
            unsigned slot;
        } copies[2048]; /* snapshots made for them */
        unsigned serial;        /* counts the times ahead */
    } ahead;
    bool vertex_arena_used;    /* current recording binds arena content */
    MemorySyncRequirement vertex_attr_span[NV2A_VERTEXSHADER_ATTRIBUTES];
    bool vertex_attr_cow[NV2A_VERTEXSHADER_ATTRIBUTES];
    uint8_t vertex_attr_cow_slot[NV2A_VERTEXSHADER_ATTRIBUTES];
    VkDeviceSize vertex_attr_cow_offset[NV2A_VERTEXSHADER_ATTRIBUTES];
    /* Snapshots reused by later draws of unchanged content; an entry dies on
     * a newer guest or mirror write, a stale mark, or its arena's reset. */
    VertexCowCacheEntry vertex_cow_cache[512];
    /* For each page of RAM: 0, no usable entry has bytes of it; or the
     * index plus one of the last that had, with VERTEX_COW_SHARED when
     * others may too. The entry may be gone since: it is looked at. */
#define VERTEX_COW_SHARED 0x8000u
    uint16_t *vertex_cow_page;
    /* Indices plus one, never pointers: validity/arena epoch are checked
     * on each hit, including after invalidation or arena recycling. */
    unsigned vertex_cow_recent[4];
    unsigned vertex_cow_tail[2]; /* last allocation cache index plus one */
    unsigned vertex_cow_cache_rr;
    uint32_t vertex_arena_epoch[2];

    VkVertexInputAttributeDescription vertex_attribute_descriptions[NV2A_VERTEXSHADER_ATTRIBUTES];
    int vertex_attribute_to_description_location[NV2A_VERTEXSHADER_ATTRIBUTES];
    int num_active_vertex_attribute_descriptions;

    VkVertexInputBindingDescription vertex_binding_descriptions[NV2A_VERTEXSHADER_ATTRIBUTES];
    int num_active_vertex_binding_descriptions;
    hwaddr vertex_attribute_offsets[NV2A_VERTEXSHADER_ATTRIBUTES];
    /* Immutable for this device, populated before rendering begins. */
    bool vertex_conversion_required;
    bool vertex_native_bgra;
    uint8_t vertex_format_conversion[VK_FORMAT_R32G32B32A32_SFLOAT + 1];

    QTAILQ_HEAD(, SurfaceBinding) surfaces;
    QTAILQ_HEAD(, SurfaceBinding) invalid_surfaces;
    /* The bindings themselves and the swizzled download's staging, kept:
     * no allocation when a surface is met or written back (pool.h) */
    ObjPool surface_pool;
    struct PGRAPHVkScanoutMode {
        SurfaceBinding out;
        unsigned scale;
        uint64_t last_used;
        /* Private backgrounds are referenced only by aux uploads and display. */
        uint64_t aux_after, display_after;
        bool trim_background;
        PGRAPHScanoutCache cache;
        PGRAPHScanoutBackground background;
        PGRAPHScanoutRegions uncovered;
    } scanout_modes[8];
    uint64_t scanout_mode_clock;
    struct PGRAPHVkScanoutLayer {
        SurfaceBinding *surface;
        PGRAPHScanoutRect rect;
        bool reinterpret, holes;
    } scanout_layers[PGRAPH_VK_SCANOUT_DIRECT_LAYERS];
    unsigned scanout_layer_count;
    unsigned scanout_mode;
    bool scanout_active;
    SurfaceBinding *color_binding, *zeta_binding;
    retro_eventcount_t downloads_complete;
    retro_atomic_int_t download_dirty_surfaces_pending;
    retro_eventcount_t dirty_surfaces_download_complete; // common

    Lru texture_cache;
    TextureBinding *texture_cache_entries;
    TextureBinding *texture_bindings[NV2A_MAX_TEXTURES];
    /* Split samplers: sampler state leaves the image cache key; each
     * unit's sampler is resolved at bind time. */
    VkSampler texture_unit_sampler[NV2A_MAX_TEXTURES];
    /* The renderer's samplers: a handful of distinct sampler states per
     * game, tiny objects, never evicted (destroyed at finalize). */
    struct {
        bool used;
        VkSamplerCacheKey key;
        VkSampler sampler;
    } sampler_cache[VK_SAMPLER_CACHE_SIZE];
    unsigned sampler_cache_n;
    TextureBinding dummy_texture;
    bool texture_bindings_changed;
    uint64_t texture_binding_seq;
    /* The Xbox's RAM as a Vulkan buffer (VK_EXT_external_memory_host,
     * buffer.c): a texture level or a surface the GPU can take as it is
     * is copied straight from it, with no pass through the CPU.
     * VK_NULL_HANDLE where the device cannot import it. */
    VkBuffer vram_buffer;
    VkDeviceMemory vram_memory;
    VkFormatProperties *texture_format_properties;
    /* S3TC textures uploaded as BC1/2/3, their blocks as they are: the
     * device has textureCompressionBC and samples and copies into the
     * three formats (else they are decoded to RGBA8 on the CPU) */
    bool bc_native;
    /* D16 UNORM can replace a copied R16 UNORM sampling image. */
    bool d16_sampling;
    /* Native blit permission: device capabilities, with optional depth
     * reduction disabled at initialization by the depth texture policy. */
    struct {
        VkFormat format;
        bool ok;
    } blit_formats[8];
    int blit_formats_n;

    Lru shader_cache;
    ShaderBinding *shader_cache_entries;
    ShaderBinding *shader_binding;
    VkShaderModule quad_vert_module, solid_frag_module;
    bool shader_bindings_changed;
    bool use_push_constants_for_uniform_attrs;

    struct {
        bool enabled, failed, draw, rendering, bound;
        bool clear_draw, clear_used;
        VkShaderEXT clear_vertex, clear_fragment;
        bool ordinary_lookup;
        uint16_t waiting_fragment; /* demanded-record index+1, render owned */
        uint64_t generation;
        VkPhysicalDeviceFeatures features; /* actual frontend-enabled features */
        ShaderModuleInfo *gpu_owners;
        unsigned live_objects;
    } shader_objects;
    struct {
        bool ready, route;
        ShaderModuleCacheEntry *stages; /* reserved inside the existing pool */
        struct {
            uint32_t values[NV2A_VERTEXSHADER_ATTRIBUTES][4];
            uint16_t mask, count;
            bool valid;
            int code_loc, flags_loc;
            VkDeviceSize suffix_offset, upload_extent;
        } payload[VK_READY_VERTEX_STAGES];
    } ready_vertex;
    /* Immutable descriptor ABI, retained even if optional preparation declines. */
    bool has_gs_ubo_binding;
    struct {
        bool ready;
        ShaderModuleCacheEntry *stages;
        /* No native object or allocation: renderer-owned absent-GS upload. */
        ShaderModuleInfo zero_uniform;
        uint32_t zero_values[VK_READY_GEOMETRY_BYTES / 4];
    } ready_geometry;
    struct {
        bool ready, route;
        ShaderModuleCacheEntry *stages; /* four existing pool positions */
    } ready_fragment;
    Lru shader_module_cache;
    uint64_t next_shader_module_identity; /* render-thread cache owner only */
    ShaderModuleCacheEntry *shader_module_cache_entries;

    // FIXME: Merge these into a structure
    size_t uniform_buffer_offsets[3];
    VkBuffer descriptor_uniform_buffer;
    VkDeviceSize descriptor_uniform_sizes[3];
    uint8_t uniforms_changed; /* bit 0: vertex, bit 1: fragment, bit 2: geometry */
    /* Tracked uniforms (shaders.c): canonical packed values belong to each
     * module; epochs invalidate their sources and staged snapshots. Stage
     * selection changes resolve the new modules' immutable upload offsets. */
    VshUniformSource vsh_uni_src;
    uint64_t uniform_epoch;
    uint64_t uniform_upload_epoch;
    const ShaderModuleInfo *uni_last_pushed[3];

    VkQueryPool query_pool;
    int max_queries_in_flight;
    int num_queries_in_flight;
    /* Query slots ended in a submitted command buffer, and slots counted into
     * zpass_pixel_count_result (reports read at availability, no WAIT). */
    int queries_submitted;
    int queries_read;
    /* Value/availability pairs, written directly by vkGetQueryPoolResults.
     * Report processing is serialized with the renderer; no per-poll copy. */
    uint64_t query_results[2 * PGRAPH_VK_MAX_QUERIES];
    /* The idle poll writes directly here; a one-slot poll borrows the pair. */
    uint64_t waited_query_result[2];
    int waited_query_slot;
    bool waited_query_valid;
    bool new_query_needed;
    bool query_in_flight;
    bool query_in_render_pass;
    uint32_t zpass_pixel_count_result;
    QSIMPLEQ_HEAD(, QueryReport) report_queue;
    ObjPool report_pool;

    /* Cost-model fragment counting (pgraph/cost.c): per cost segment, a
     * pipeline-statistics query (fragment shader invocations) and a precise
     * occlusion query (samples passed), begun late in begin_draw (draw.c). */
    VkQueryPool cost_stats_pool; /* VK_NULL_HANDLE if unsupported */
    VkQueryPool cost_occl_pool;
    bool cost_pools_reset;  /* this command buffer recorded the slot resets */
    int cost_pending_slot;                /* -1 = none */
    bool cost_pending_samples;
    bool cost_recording;                  /* our queries begun in this cmdbuf */
    bool cost_recording_samples;
    int cost_recording_slot;
    bool cost_seg_recorded[XEMU_COST_SEGS];         /* begun+ended: readable */
    bool cost_seg_recorded_samples[XEMU_COST_SEGS];

    SurfaceFormatInfo kelvin_surface_zeta_vk_map[3];

    uint32_t clear_parameter;

    /* Native depth: native-size scratch images for zeta surface-to-texture
     * copies, one per format and size; freed at finalize only, since
     * in-flight submissions may use them. */
    struct {
        VkImage image;
        XemuVkAllocation allocation;
        VkFormat format;
        unsigned int width, height;
    } znative_scratch[4];

    /* Seed learning: the learnt shader seed is written back at
     * shutdown, on the pfifo thread. */
    retro_atomic_int_t seed_writeback_pending;
    retro_eventcount_t seed_writeback_complete;

    PGRAPHVkDisplayState display;
    PGRAPHVkComputeState compute;
} PGRAPHVkState;

// renderer.c
void pgraph_vk_save_pipeline_cache(PGRAPHState *pg, bool sync);
bool pgraph_vk_image_pool_put(PGRAPHVkState *r, VkImage image,
                              XemuVkAllocation allocation,
                              const VkImageCreateInfo *ci);
bool pgraph_vk_image_pool_get(PGRAPHVkState *r, const VkImageCreateInfo *ci,
                              VkImage *image, XemuVkAllocation *allocation);
bool pgraph_vk_image_pool_put_with_view(PGRAPHVkState *r, VkImage image,
    XemuVkAllocation allocation, const VkImageCreateInfo *ci, VkImageView view);
bool pgraph_vk_image_pool_get_with_view(PGRAPHVkState *r,
    const VkImageCreateInfo *ci, VkImage *image, XemuVkAllocation *allocation,
    VkImageView *view);
void pgraph_vk_image_pool_flush(PGRAPHVkState *r);
void pgraph_vk_check_memory_budget(PGRAPHState *pg);

// debug.c
#define RGBA_RED     (float[4]){1,0,0,1}
#define RGBA_YELLOW  (float[4]){1,1,0,1}
#define RGBA_GREEN   (float[4]){0,1,0,1}
#define RGBA_BLUE    (float[4]){0,0,1,1}
#define RGBA_PINK    (float[4]){1,0,1,1}
#define RGBA_DEFAULT (float[4]){0,0,0,0}

void pgraph_vk_debug_init(void);
void pgraph_vk_insert_debug_marker(PGRAPHVkState *r, VkCommandBuffer cmd,
                                   float color[4], const char *format, ...) G_GNUC_PRINTF(4, 5);
void pgraph_vk_begin_debug_marker(PGRAPHVkState *r, VkCommandBuffer cmd,
                                  float color[4], const char *format, ...) G_GNUC_PRINTF(4, 5);
void pgraph_vk_end_debug_marker(PGRAPHVkState *r, VkCommandBuffer cmd);

// instance.c
void pgraph_vk_init_instance(PGRAPHState *pg, Error **errp);
void pgraph_vk_finalize_instance(PGRAPHState *pg);
uint32_t pgraph_vk_get_memory_type(PGRAPHState *pg, uint32_t type_bits,
                                   VkMemoryPropertyFlags properties);

// glsl.c
extern bool pgraph_vk_spirv_1_6;
extern bool pgraph_vk_preserve_float32;
ShaderSource *pgraph_vk_compile_shader(VkShaderStageFlagBits stage,
                                      const char *glsl_source);
/* Words are borrowed for the synchronous Vulkan call, never retained. */
VkShaderModule pgraph_vk_create_shader_module_from_words(
    PGRAPHVkState *r, const uint32_t *words, size_t num_words);
/* Only for fixed programs whose descriptor/push layout is defined by the host. */
VkShaderModule pgraph_vk_create_utility_shader_module(
    PGRAPHVkState *r, enum SpvUtilityShader shader);
ShaderModuleInfo *pgraph_vk_create_shader_module_from_spirv(PGRAPHVkState *r,
                                                             ShaderSource *spirv);
ShaderModuleInfo *pgraph_vk_create_shader_module_from_glsl(
    PGRAPHVkState *r, VkShaderStageFlagBits stage, const char *glsl);
/* Static metadata must belong to the core image through module destruction. */
ShaderModuleInfo *pgraph_vk_create_static_shader_module(
    PGRAPHVkState *r, const uint32_t *words, size_t num_words,
    const ShaderUniform *push_constants, size_t count, size_t size);
void pgraph_vk_ref_shader_module(ShaderModuleInfo *info);
void pgraph_vk_unref_shader_module(PGRAPHVkState *r, ShaderModuleInfo *info);
void pgraph_vk_destroy_shader_module(PGRAPHVkState *r, ShaderModuleInfo *info);

// buffer.c
void pgraph_vk_init_buffers(NV2AState *d);
void pgraph_vk_finalize_buffers(NV2AState *d);
void pgraph_vk_buffer_ensure_capacity(PGRAPHState *pg, int index,
                                      VkDeviceSize needed);
bool pgraph_vk_buffer_has_space_for(PGRAPHState *pg, int index,
                                    VkDeviceSize size,
                                    VkDeviceAddress alignment);
VkDeviceSize pgraph_vk_append_to_buffer(PGRAPHState *pg, int index, void **data,
                                        VkDeviceSize *sizes, size_t count,
                                        VkDeviceAddress alignment);

// command.c
void pgraph_vk_init_command_buffers(PGRAPHState *pg);
void pgraph_vk_finalize_command_buffers(PGRAPHState *pg);
VkCommandBuffer pgraph_vk_begin_single_time_commands(PGRAPHState *pg);
void pgraph_vk_end_single_time_commands(PGRAPHState *pg, VkCommandBuffer cmd);
void pgraph_vk_queue_submit(PGRAPHVkState *r, uint32_t count,
                            const VkSubmitInfo *submits, VkFence fence);
void pgraph_vk_queue_submit_and_wait(PGRAPHVkState *r, uint32_t count,
                                     const VkSubmitInfo *submits);
void pgraph_vk_end_single_time_commands_async(PGRAPHState *pg,
                                              VkCommandBuffer cmd);
void pgraph_vk_wait_for_aux(PGRAPHState *pg);
/* A range of the staging ring (BUFFER_STAGING_SRC) for the open single-time
 * command buffer to read: its offset in the buffer, and the mapped pointer
 * to write it through; flushed before the submission */
bool pgraph_vk_staging_try_alloc(PGRAPHState *pg, size_t size, size_t alignment,
                                 VkDeviceSize *offset, uint8_t **ptr);
VkDeviceSize pgraph_vk_staging_alloc(PGRAPHState *pg, size_t size,
                                     size_t alignment, uint8_t **ptr);
void pgraph_vk_staging_flush(PGRAPHState *pg, VkDeviceSize offset,
                             size_t size);
void pgraph_vk_upload_source_barrier(PGRAPHState *pg, VkCommandBuffer cmd,
                                     bool from_vram, VkDeviceSize offset,
                                     VkDeviceSize size);
/* A range of one of the rings for the open single-time command buffer;
 * false when the range does not fit the ring at all (only the staging ring
 * grows) */
bool pgraph_vk_ring_alloc(PGRAPHState *pg, int ring, size_t size,
                          size_t alignment, VkDeviceSize *offset);

// unswizzle.c
void pgraph_vk_unswizzle_packed_buffer_changed(PGRAPHState *pg);
bool pgraph_vk_swizzle_packed_possible(PGRAPHState *pg, hwaddr dst_offset,
    unsigned width, unsigned height, unsigned bpp);
void pgraph_vk_swizzle_packed_to_ram(PGRAPHState *pg, VkCommandBuffer cmd,
    hwaddr dst_offset, unsigned width, unsigned height, unsigned bpp);
bool pgraph_vk_pack_depth_swizzled_possible(PGRAPHState *pg, SurfaceBinding *surface);
void pgraph_vk_pack_depth_swizzled(PGRAPHState *pg, SurfaceBinding *surface,
                                   VkCommandBuffer cmd);
void pgraph_vk_init_unswizzle(PGRAPHState *pg);
void pgraph_vk_finalize_unswizzle(PGRAPHState *pg);
/* A swizzled level of the Xbox's RAM unswizzled by the GPU into the output
 * ring, in the open single-time command buffer: its offset there, laid out
 * as the copy to the image reads it (x fastest, bpp bytes a texel, or 4
 * through the palette at palette_offset for an 8-bit palette texture).
 * False where the GPU cannot do it (no RAM buffer, or the level is too
 * large for the ring): the CPU does. */
bool pgraph_vk_unswizzle(PGRAPHState *pg, VkCommandBuffer cmd,
                         hwaddr src_offset, unsigned int width,
                         unsigned int height, unsigned int depth,
                         unsigned int bpp, hwaddr palette_offset,
                         VkDeviceSize *out_offset);
/* Before the copies that read the output ring: the dispatches' writes */
void pgraph_vk_unswizzle_done(PGRAPHState *pg, VkCommandBuffer cmd);
/* Whether a width x height surface of bpp bytes a texel at dst_offset in
 * the RAM can be swizzled into it by the GPU */
bool pgraph_vk_swizzle_possible(PGRAPHState *pg, hwaddr dst_offset,
                                unsigned int width, unsigned int height,
                                unsigned int bpp);
/* A surface copied linear into the ring at src_offset (x fastest, rows
 * packed) swizzled by the GPU into the RAM at dst_offset, in the open
 * single-time command buffer; pgraph_vk_swizzle_possible said yes. The
 * caller orders the RAM's earlier readers before it and the host after. */
void pgraph_vk_swizzle_to_ram(PGRAPHState *pg, VkCommandBuffer cmd,
                              VkDeviceSize src_offset, hwaddr dst_offset,
                              unsigned int width, unsigned int height,
                              unsigned int bpp);

// image.c
void pgraph_vk_transition_image_layout(PGRAPHState *pg, VkCommandBuffer cmd,
                                       VkImage image, VkFormat format,
                                       VkImageLayout oldLayout,
                                       VkImageLayout newLayout);

// vertex.c
void pgraph_vk_init_vertex_formats(PGRAPHState *pg, Error **errp);
void pgraph_vk_bind_vertex_attributes(NV2AState *d, unsigned int min_element,
                                      unsigned int max_element,
                                      bool inline_data,
                                      unsigned int inline_stride,
                                      unsigned int provoking_element);
void pgraph_vk_bind_vertex_attributes_inline(NV2AState *d);
void pgraph_vk_update_vertex_ram_buffer(PGRAPHState *pg, hwaddr offset, void *data,
                                    VkDeviceSize size);
void pgraph_vk_vertex_hot_init(PGRAPHVkState *r);
void pgraph_vk_vertex_hot_finalize(PGRAPHVkState *r);
void pgraph_vk_ahead_latch(NV2AState *d);
bool pgraph_vk_vertex_range_dirty(NV2AState *d, hwaddr addr, hwaddr size,
                                  bool again);
void pgraph_vk_vertex_mark_stale(PGRAPHState *pg, hwaddr addr,
                                 VkDeviceSize size);
/* A draw of the open recording reads pages of the mirror; and whether any
 * that has not run yet reads one of them (asks the GPU, does not wait). */
void pgraph_vk_vertex_mirror_read(PGRAPHVkState *r, size_t page, size_t end);
bool pgraph_vk_vertex_mirror_busy(PGRAPHVkState *r, size_t page, size_t end);
void pgraph_vk_poll_submissions(PGRAPHVkState *r);
void pgraph_vk_vertex_cow_cache_invalidate(PGRAPHVkState *r, hwaddr addr,
                                           VkDeviceSize size);
VkDeviceSize pgraph_vk_update_index_buffer(PGRAPHState *pg, void *data,
                                           VkDeviceSize size);
VkDeviceSize pgraph_vk_update_index_buffer_u16(PGRAPHState *pg,
                                               const uint32_t *indices,
                                               size_t count);
uint32_t *pgraph_vk_inline_array_begin(NV2AState *d);
bool pgraph_vk_commit_inline_array(PGRAPHState *pg, VkDeviceSize size,
                                  VkDeviceSize *offset);
VkDeviceSize pgraph_vk_update_vertex_inline_buffer(PGRAPHState *pg, void **data,
                                                   VkDeviceSize *sizes,
                                                   size_t count);

// surface.c
SurfaceBinding *pgraph_vk_compose_scanout(NV2AState *d);
void pgraph_vk_init_surfaces(PGRAPHState *pg);
void pgraph_vk_finalize_surfaces(PGRAPHState *pg);
void pgraph_vk_surface_flush(NV2AState *d);
void pgraph_vk_process_pending_downloads(NV2AState *d);
void pgraph_vk_cpu_access_service(NV2AState *d);
void pgraph_vk_cpu_ahead_refresh(NV2AState *d);
void pgraph_vk_surface_download_if_dirty(NV2AState *d, SurfaceBinding *surface);
SurfaceBinding *pgraph_vk_surface_get_within(NV2AState *d, hwaddr addr);
void pgraph_vk_wait_for_download(NV2AState *d, hwaddr addr, hwaddr len);
void pgraph_vk_download_dirty_surfaces(NV2AState *d);
void pgraph_vk_download_surfaces_in_range_if_dirty(PGRAPHState *pg, hwaddr start, hwaddr size);
/* Ordered producer ranges share the existing bounded readback batch. */
void pgraph_vk_download_surface_ranges_if_dirty(
    PGRAPHState *pg, const MemorySyncRequirement *ranges, unsigned int count);
void pgraph_vk_upload_surface_data(NV2AState *d, SurfaceBinding *surface,
                                   bool force);
void pgraph_vk_surface_update(NV2AState *d, bool upload, bool color_write,
                              bool zeta_write);
SurfaceBinding *pgraph_vk_surface_get(NV2AState *d, hwaddr addr);
void pgraph_vk_set_surface_dirty(PGRAPHState *pg, bool color, bool zeta);
void pgraph_vk_set_surface_scale_factor(NV2AState *d, unsigned int scale);
unsigned int pgraph_vk_get_surface_scale_factor(NV2AState *d);
void pgraph_vk_reload_surface_scale_factor(PGRAPHState *pg);

// surface-compute.c
void pgraph_vk_init_compute(PGRAPHState *pg);
/* After BUFFER_COMPUTE_DST/SRC are recreated, nothing in flight: the
 * pack and unpack sets point at the new buffers */
void pgraph_vk_compute_buffers_changed(PGRAPHState *pg);
void pgraph_vk_finalize_compute(PGRAPHState *pg);
void pgraph_vk_pack_depth_stencil(PGRAPHState *pg, SurfaceBinding *surface,
                                  VkCommandBuffer cmd, VkBuffer src,
                                  VkBuffer dst, bool downscale);
void pgraph_vk_pack_depth_stencil_dims(PGRAPHState *pg,
                                       SurfaceBinding *surface,
                                       VkCommandBuffer cmd, VkBuffer src,
                                       VkBuffer dst, unsigned int in_w,
                                       unsigned int in_h, unsigned int out_w,
                                       unsigned int out_h);
void pgraph_vk_unpack_depth_stencil(PGRAPHState *pg, SurfaceBinding *surface,
                                    VkCommandBuffer cmd, VkBuffer src,
                                    VkBuffer dst);

// display.c
void pgraph_vk_init_display(PGRAPHState *pg);
void pgraph_vk_finalize_display(PGRAPHState *pg);
void pgraph_vk_render_display(PGRAPHState *pg, SurfaceBinding *surface);
void pgraph_vk_present_scanout(NV2AState *d);
/* A CPU-executed GPU write only dirties the cached PVIDEO source it overlaps. */
void pgraph_vk_mark_pvideo_source_dirty(NV2AState *d, hwaddr addr, hwaddr size);
void pgraph_vk_poll_display_retired(PGRAPHVkState *r);

// texture.c
void pgraph_vk_init_textures(PGRAPHState *pg);
void pgraph_vk_finalize_textures(PGRAPHState *pg);
void pgraph_vk_bind_textures(NV2AState *d);
void pgraph_vk_mark_textures_possibly_dirty(NV2AState *d, hwaddr addr,
                                            hwaddr size);
void pgraph_vk_invalidate_textures_from_gpu(NV2AState *d, hwaddr addr, hwaddr size);
void pgraph_vk_invalidate_bound_textures(PGRAPHState *pg, hwaddr addr, hwaddr size);
void pgraph_vk_trim_texture_cache(PGRAPHState *pg);

// shaders.c
#include "ready-config.h"
ShaderModuleInfo *pgraph_vk_create_shader_object_from_spirv(PGRAPHVkState *r,
                                       VkShaderStageFlagBits stage, ShaderSource *source,
                                       bool optional);
VkResult pgraph_vk_create_shader_object_handle(const VkShaderObjectCreateContext *context,
    VkShaderStageFlagBits stage, const ShaderSource *source, VkShaderEXT *object);
ShaderModuleInfo *pgraph_vk_prepare_shader_object_metadata(
    VkShaderStageFlagBits stage, ShaderSource *source, VkShaderEXT object);
ShaderModuleInfo *pgraph_vk_install_shader_object_metadata(PGRAPHVkState *r,
                                                         ShaderModuleInfo *info);
void pgraph_vk_discard_shader_object_metadata(VkDevice device,
                                             ShaderModuleInfo *info);
void pgraph_vk_service_native_fragments(PGRAPHState *pg);
ShaderModuleInfo *pgraph_vk_adopt_shader_object_from_spirv(PGRAPHVkState *r,
    VkShaderStageFlagBits stage, ShaderSource *source, VkShaderEXT object);
void pgraph_vk_fragment_native_draw(PGRAPHState *pg);
void pgraph_vk_shader_object_use(PGRAPHVkState *r, ShaderModuleInfo *module);
void pgraph_vk_shader_objects_retire(PGRAPHVkState *r);
void pgraph_vk_shader_objects_disable(PGRAPHState *pg);
bool pgraph_vk_prepared_vertex_supported(PGRAPHVkState *r);
ShaderModuleInfo *pgraph_vk_create_optional_vertex_module(PGRAPHVkState *r, const char *glsl, bool preserve_float32);
ShaderModuleInfo *pgraph_vk_create_optional_geometry_module(PGRAPHVkState *r, const char *glsl);
ShaderModuleInfo *pgraph_vk_create_optional_fragment_module(PGRAPHVkState *r, const char *glsl);
VkDeviceSize pgraph_vk_reserve_buffer(PGRAPHState *pg, int index, VkDeviceSize size,
                                      VkDeviceAddress alignment, void **destination);
uint32_t pgraph_vk_ready_vertex_identity(const ShaderModuleInfo *module);
VkDeviceSize pgraph_vk_ready_vertex_upload_extent(PGRAPHVkState *r, ShaderModuleInfo *module);
void pgraph_vk_ready_vertex_upload(PGRAPHState *pg, ShaderModuleInfo *module, void *destination);
void pgraph_vk_ready_vertex_input(PGRAPHState *pg);
void pgraph_vk_init_shaders(PGRAPHState *pg);
void pgraph_vk_finalize_shaders(PGRAPHState *pg);
void pgraph_vk_shader_seed_writeback(PGRAPHState *pg);
void pgraph_vk_update_descriptor_sets(PGRAPHState *pg);
void pgraph_vk_uniform_sources_invalidate(PGRAPHVkState *r);

ShaderBinding *pgraph_vk_ready_shader_binding(PGRAPHVkState *r,
                                              const ShaderState *state,
                                              uint64_t hash);
ShaderBinding *pgraph_vk_materialize_ready_shader_binding(PGRAPHVkState *r,
                                  const ShaderState *state, uint64_t hash);
void pgraph_vk_use_ready_shader_binding(PGRAPHState *pg, ShaderBinding *binding);
/* Render-thread key lend: consume before draining or cache initialization. */
const ShaderState *pgraph_vk_pending_shader_state(PGRAPHState *pg,
                                                  uint64_t *hash);
void pgraph_vk_bind_shaders(PGRAPHState *pg);
void pgraph_vk_prewarm_shaders(NV2AState *d);
void pgraph_vk_ref_pre_state_modules(PGRAPHVkState *r, const ShaderState *st,
                                     ShaderModuleInfo **geom,
                                     ShaderModuleInfo **vsh);
void pgraph_vk_ref_state_modules(PGRAPHVkState *r, const ShaderState *st,
                                 ShaderModuleInfo **geom,
                                 ShaderModuleInfo **vsh,
                                 ShaderModuleInfo **psh);

#define VSH_UBO_BINDING 0
#define PSH_UBO_BINDING 1
#define PSH_TEX_BINDING 2
/* Leave bindings 2..13 available for three typed sampler namespaces. */
#define GSH_UBO_BINDING (PSH_TEX_BINDING + 3 * NV2A_MAX_TEXTURES)

// reports.c
void pgraph_vk_init_reports(PGRAPHState *pg);
void pgraph_vk_finalize_reports(PGRAPHState *pg);
void pgraph_vk_clear_report_value(NV2AState *d);
void pgraph_vk_get_report(NV2AState *d, uint32_t parameter);
void pgraph_vk_process_pending_reports(NV2AState *d);
void pgraph_vk_process_pending_reports_internal(NV2AState *d);
int pgraph_vk_poll_pending_report(NV2AState *d);

typedef enum FinishReason {
    VK_FINISH_REASON_VERTEX_BUFFER_DIRTY,
    VK_FINISH_REASON_SURFACE_CREATE,
    VK_FINISH_REASON_SURFACE_DOWN,
    VK_FINISH_REASON_NEED_BUFFER_SPACE,
    VK_FINISH_REASON_FRAMEBUFFER_DIRTY,
    VK_FINISH_REASON_PRESENTING,
    VK_FINISH_REASON_FLIP_STALL,
    VK_FINISH_REASON_FLUSH,
    VK_FINISH_REASON_STALLED,
    VK_FINISH_REASON_SURFACE_UP,
    VK_FINISH_REASON_TEXTURE_UP,
    VK_FINISH_REASON_EAGER,
} FinishReason;

// draw.c
void pgraph_vk_init_pipelines(PGRAPHState *pg);
void pgraph_vk_libpump_step(PGRAPHState *pg);
/* Immutable upload-time raster metadata; no guest or descriptor pointers. */
typedef struct VkPrewarmState {
    RenderPassState render_pass;
    VkPipelineRasterizationStateCreateInfo raster;
    VkPipelineInputAssemblyStateCreateInfo ia;
    VkDynamicState dynamic_states[24];
    uint32_t num_dynamic, push_size;
} VkPrewarmState;
bool pgraph_vk_queue_pre_modules(PGRAPHState *pg, const ShaderState *state,
                                  const VkPrewarmState *pipeline);
bool pgraph_vk_pre_library_ready(PGRAPHState *pg, const VkPrewarmState *pipeline,
                                  ShaderModuleInfo *vsh, ShaderModuleInfo *geom);
void pgraph_vk_seed_service(PGRAPHState *pg);
void pgraph_vk_service_seed_words(PGRAPHState *pg);
const ShaderState *pgraph_vk_seed_pump_states(unsigned *count);
bool pgraph_vk_seed_spv_ready_hash(uint64_t hash);
void pgraph_vk_spec_pipeline_queued(uint64_t state_hash);
void pgraph_vk_spec_pipeline_landed(uint64_t state_hash);
void pgraph_vk_finalize_pipelines(PGRAPHState *pg);
void pgraph_vk_quiesce_pipeline_worker(PGRAPHState *pg);
bool pgraph_vk_s3tc_pipeline_ready(PGRAPHState *pg, unsigned volume);
bool pgraph_vk_s3tc_pipeline_uncovered(PGRAPHState *pg, unsigned volume);
void pgraph_vk_clear_surface(NV2AState *d, uint32_t parameter);
void pgraph_vk_draw_begin(NV2AState *d);
void pgraph_vk_draw_end(NV2AState *d);
extern const XemuCostQueryOps pgraph_vk_cost_ops;
void pgraph_vk_finish(PGRAPHState *pg, FinishReason why);
void pgraph_vk_settle_reports(PGRAPHState *pg);
void pgraph_vk_reclaim_command_buffer(PGRAPHState *pg, bool reuse);
void pgraph_vk_reclaim_retired_images(PGRAPHVkState *r);
void pgraph_vk_framebuffer_drop_view(PGRAPHVkState *r, VkImageView view);
void pgraph_vk_eager_frame_update(PGRAPHState *pg);
void pgraph_vk_wait_all_slots(PGRAPHVkState *r);
void pgraph_vk_settle_all_slots(PGRAPHState *pg);
void pgraph_vk_trash_push(PGRAPHVkState *r,
                          const struct XemuVkTrashEntry *e);
void pgraph_vk_trash_drain(PGRAPHVkState *r);
void pgraph_vk_poll_aux_retired(PGRAPHVkState *r);
/* A slot's submission has retired (its fence signalled): what it alone
 * held is released; everything up to it has run */
void pgraph_vk_slot_retired(PGRAPHState *pg, int slot);
/* Slots whose fences have signalled, retired without waiting, and the
 * global teardown when none is left in flight */
void pgraph_vk_settle_poll(PGRAPHState *pg);
bool pgraph_vk_next_slot_free(PGRAPHState *pg);
void pgraph_vk_flush_draw(NV2AState *d);
void pgraph_vk_begin_command_buffer(PGRAPHState *pg);
void pgraph_vk_ensure_command_buffer(PGRAPHState *pg);
void pgraph_vk_ensure_not_in_render_pass(PGRAPHState *pg);

VkCommandBuffer pgraph_vk_begin_nondraw_commands(PGRAPHState *pg);
void pgraph_vk_end_nondraw_commands(PGRAPHState *pg, VkCommandBuffer cmd);

/* In-place sampling (texture.c): drop every texture binding that borrows
 * this surface's image, before that image changes owner or dies. */
void pgraph_vk_texture_drop_borrowed(NV2AState *d, SurfaceBinding *surface);
/* Clears in_shader_read and re-dirties the bindings that borrow the image. */
void pgraph_vk_surface_left_shader_read(PGRAPHState *pg,
                                        SurfaceBinding *surface);
/* Layout the surface image actually rests in outside a render pass. */
static inline VkImageLayout pgraph_vk_surface_base_layout(
    const SurfaceBinding *s)
{
    if (s->in_shader_read) {
        return VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    }
    return s->color ? VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL :
                      VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
}
/* True while the borrow transition is still in the open recording: an aux
 * submission would run ahead of it, so such paths finish first. */
static inline bool pgraph_vk_surface_borrow_pending(const PGRAPHVkState *r,
                                                    const SurfaceBinding *s)
{
    return s->in_shader_read && r->in_command_buffer &&
           s->borrow_submit == r->submit_count;
}
/* Return a surface sampled in place to its attachment layout, in the main
 * command buffer: the transition orders earlier reads before later draws. */
void pgraph_vk_surface_ensure_attachment_layout(PGRAPHState *pg,
                                                SurfaceBinding *surface);

// blit.c
void pgraph_vk_image_blit(NV2AState *d);

// gpuprops.c
void pgraph_vk_determine_gpu_properties(NV2AState *d);
GPUProperties *pgraph_vk_get_gpu_properties(void);

/* Snapshot packed YUY2 into the staging ring and convert into the existing
 * overlay image directly. False leaves the original CPU conversion available. */
bool pgraph_vk_pvideo_convert(PGRAPHState *pg, VkCommandBuffer cmd,
    const uint8_t *source, unsigned width, unsigned height, unsigned pitch,
    bool created);
void pgraph_vk_pvideo_init(PGRAPHState *pg);
void pgraph_vk_pvideo_finalize(PGRAPHState *pg);

#endif
