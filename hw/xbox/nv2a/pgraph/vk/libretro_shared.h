/*
 * The Vulkan device the libretro core shares with its frontend
 *
 * RetroArch lets a core make the device it then draws with (context
 * negotiation). ui/libretro.c makes it with what RetroArch asks for and what
 * this renderer needs, and the renderer takes it over here in place of an
 * instance and device of its own - so a frame is handed to RetroArch as an
 * image on the same device, without exporting memory to a second one.
 *
 * Include after the Vulkan headers (vk_dispatch.h or libretro_vulkan.h).
 *
 * This work is licensed under the terms of the GNU GPL, version 2 or later.
 * See the COPYING file in the top-level directory.
 */

#ifndef HW_XBOX_NV2A_PGRAPH_VK_LIBRETRO_SHARED_H
#define HW_XBOX_NV2A_PGRAPH_VK_LIBRETRO_SHARED_H


#include <stdbool.h>
#include <stdint.h>
#include <retro_atomic.h>

/* A frame's image for each of the frontend's sync indices at most */
#define XEMU_LIBRETRO_VK_FRAMES 8

typedef struct XemuLibretroVk {
    /* Set by create_device (ui/libretro.c) once the device is made; the
     * renderer starts after it */
    bool active;

    PFN_vkGetInstanceProcAddr get_instance_proc_addr;
    VkInstance instance;
    VkPhysicalDevice gpu;
    VkDevice device;
    uint32_t api_version;

    /* The renderer's queue: one of its own where the family has two, else
     * the frontend's, taken under its lock. The frontend's queue itself,
     * for the frame's draw where the renderer's is its own (display.c) */
    uint32_t queue_family;
    VkQueue queue;
    bool queue_shared;
    VkQueue frontend_queue;

    /* Core-requested enabled base features. The frontend wrapper preserves
     * these; queried hardware support alone must never populate this record. */
    VkPhysicalDeviceFeatures features;
    bool custom_border_color;
    bool memory_budget;
    bool external_memory_host;
    /* and the fast paths' extensions and features (create_logical_device
     * decides the same for a device of the renderer's own) */
    bool dyn_cull_front, dyn_blend, dyn_vertex_input;
    bool pipeline_library;
    bool host_query_reset;
    bool shader_demote;
    /* Optional object route: true only for a requested, enabled device
     * feature with its complete required command set. The base feature
     * flags above describe enabled geometry/depthClamp/etc, not support. */
    bool shader_object;
    bool dynamic_rendering;
} XemuLibretroVk;

/* The frontend's context is set up (context_reset has run): the renderer
 * starts only then, as the emulation thread is started before the frontend
 * has made its device. Not part of the struct, which create_device clears. */
extern retro_atomic_int_t xemu_libretro_vk_context_ready;

extern XemuLibretroVk xemu_libretro_vk;

/* The frontend's temporal upscaler takes the frames: the renderer starts
 * with motion vectors drawn beside the colour (PGRAPHVkState.motion), and
 * the glue starts it over when this changes. With it the render size asked
 * for and the largest taken, each (width << 16) | height, read by the
 * renderer as it presents, and the texture LOD bias in 1/256. Outside the
 * struct, as above. */
extern retro_atomic_int_t xemu_libretro_vk_upscale;
extern retro_atomic_int_t xemu_libretro_vk_render_dims;
extern retro_atomic_int_t xemu_libretro_vk_render_max;
extern retro_atomic_int_t xemu_libretro_vk_lod_bias8;

/* The frontend's queue lock, around every use of a shared queue; no-ops
 * while the renderer has a queue of its own */
void xemu_libretro_vk_lock_queue(void);
void xemu_libretro_vk_unlock_queue(void);
/* and around every use of the frontend's queue itself */
void xemu_libretro_vk_lock_frontend_queue(void);
void xemu_libretro_vk_unlock_frontend_queue(void);

/* The last frame the renderer's thread drew and published: an image on the
 * shared device, in SHADER_READ_ONLY_OPTIMAL (ui/libretro.c hands it to
 * the frontend). Its GPU work is submitted, not finished: the frontend's
 * own submission on its queue comes after it. *count is the number of the
 * frame the caller has: false, and the renderer asked to look at the
 * scanout again, when no newer one was published; else *count is the new
 * frame's number. No wait and no lock. */
/* The count of pictures handed over that showed another guest frame than the
 * one before them */
uint64_t nv2a_vk_libretro_guest_frames(void);
bool nv2a_vk_libretro_get_frame(VkImage *image, VkImageView *view,
                                VkFormat *format, int *width, int *height,
                                uint64_t *count);
typedef struct XemuLibretroVkInputs {
    VkImage motion, depth;
    VkImageView motion_view, depth_view;
    VkFormat depth_format;
    int width, height;
    bool reset;
    float jitter_x, jitter_y;
} XemuLibretroVkInputs;
bool nv2a_vk_libretro_frame_inputs(XemuLibretroVkInputs *in);
void nv2a_vk_libretro_frame_presented(void);


#endif
