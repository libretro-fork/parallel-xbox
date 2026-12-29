/*
 * xemu libretro core wrapper
 *
 * Copyright (c) 2025
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 */

#include "qemu/osdep.h"
#include "patches/ngb/xemu-ngb-ram.h"
#include "qemu/error-report.h"
#include "qemu/main-loop.h"
#include "qemu/thread.h"
#include "qemu/rcu.h"
#include "hw/boards.h"
#include "system/system.h"
#include "system/runstate.h"
#include "system/reset.h"
#include "system/memory.h"
#include "system/dma.h"
#include "qapi/error.h"
#include "system/cpus.h"
#include "ui/console.h"
#include "hw/xbox/nv2a/nv2a.h"
#include "hw/xbox/smbus.h"
#include "hw/xbox/chihiro/chihiro.h"
#include "hw/xbox/mcpx/apu/monitor.h"
#include "migration/vmstate.h"
#include "libretro-crosshair.h"
#include "ui/xemu-widescreen.h"
#include "ui/libretro-cadence.h"
#include "system/blockdev.h"
#include "system/block-backend.h"
#include "block/libretro-disk.h"
#include "hw/ide/ide-dev.h"
#include "block/libretro-file.h"
#include "block/libretro-vfs-negotiate.h"
#include "block/qcow2-raw.h"
#include <glib/gstdio.h>
#include "ui/libretro-widescreen-titles.h"
#include "xemu-xbe.h"
#include "hw/xbox/xbe-runtime.h"
#include "patches/doa3/xemu-doa3-expansion-reservation.h"
#include "patches/doa3/xemu-doa3-motion-runtime.h"
#include "patches/doa3/xemu-doa3-ready-lifecycle.h"
#include "patches/doa3/xemu-doa3-sector-cache.h"
#include "qemu/bswap.h"
#include "data/xbox_hdd.qcow2.h"

#include "ui/gl-dispatch.h"
#include "hw/xbox/nv2a/pgraph/gl/ready-config.h"
#include "hw/xbox/nv2a/pgraph/vk/ready-config.h"
#ifndef _WIN32
#include <dlfcn.h>
#endif

#include "libretro.h"
#if defined(_WIN32) && !defined(VK_USE_PLATFORM_WIN32_KHR)
#define VK_USE_PLATFORM_WIN32_KHR
#endif
#include <libretro_vulkan.h>
#ifdef _WIN32
#define COBJMACROS
#include <d3d11.h>
#include <dxgi.h>
#include <libretro_d3d11.h>
#include <libretro_d3d12.h>
#include <d3d9.h>
#include <libretro_d3d9.h>
#include "hw/xbox/nv2a/pgraph/d3d11/libretro_shared.h"
#endif
#ifdef HAVE_METAL
#include <libretro_metal.h>
#include <objc/message.h>
#include "hw/xbox/nv2a/pgraph/d3d11/libretro_shared.h"
#endif
#include "hw/xbox/nv2a/pgraph/vk/libretro_shared.h"
#include "libretro/vk-shader-object.h"
#include "libretro_core_options.h"
#include "libretro-state.h"
#include "libretro-core.h"
#include "tcg/tcg.h" /* tls_key_tcg_ctx */
#include "libretro-rumble.h"
#include "xemu-settings.h"
#include "xemu-version.h"
#include "system/cpu-timers.h"
#include "exec/icount.h"
#include "exec/breakpoint.h"
#include "system/libretro-vcpu.h"
#include "target/i386/direct/xd.h"
#include "qemu/timer.h"
#include "block/aio.h"
#include <retro_atomic.h>

/* ========================================================================= */
/* Libretro callback storage                                                 */
/* ========================================================================= */

static retro_environment_t        environ_cb   = NULL;
static retro_video_refresh_t      video_cb     = NULL;
static retro_audio_sample_t       audio_cb     = NULL;
static retro_audio_sample_batch_t audio_batch_cb = NULL;
static retro_audio_sample_batch_multi_int16_t audio_multi_cb;
static retro_input_poll_t         input_poll_cb  = NULL;
/* the frontend reads a pad's buttons in one call (JOYPAD_MASK) */
static bool input_bitmasks = false;
retro_input_state_t               input_state_cb = NULL; /* non-static: used by libretro-stubs.c */
static retro_log_printf_t         log_cb       = NULL;

/* ========================================================================= */
/* Libretro log wrapper - use this instead of fprintf(stderr, ...)           */
/* ========================================================================= */

#define LRLOG_INFO(...)  do { if (log_cb) log_cb(RETRO_LOG_INFO,  __VA_ARGS__); } while(0)
#define LRLOG_WARN(...)  do { if (log_cb) log_cb(RETRO_LOG_WARN,  __VA_ARGS__); } while(0)
#define LRLOG_ERROR(...) do { if (log_cb) log_cb(RETRO_LOG_ERROR, __VA_ARGS__); } while(0)

#define LRLOG_DEBUG(...) do { if (log_cb) log_cb(RETRO_LOG_DEBUG, __VA_ARGS__); } while(0)

/* ========================================================================= */
/* VFS interface (optional)                                                  */
/* ========================================================================= */

/* also read by block/libretro-vfs.c, the DVD drive's driver for saf:// */
struct retro_vfs_interface *xemu_libretro_vfs = NULL;
retro_vfs_read_at_t xemu_libretro_vfs_read_at = NULL;

/* ========================================================================= */
/* Hardware rendering state                                                  */
/* ========================================================================= */

static struct retro_hw_render_callback hw_render;
/* The largest frame the frontend was told to expect: the Xbox's largest
 * output, 1920x1080, times the Internal Resolution Scale (xemu_max_geometry).
 * Not the 10x of the highest scale for everyone: RetroArch sizes its shader
 * passes' framebuffers by it, and at 6400x4800 a multi-pass preset took
 * gigabytes of video memory (8192x8192 passes; NNshi: Dead or Alive 3 black,
 * Panzer Dragoon Orta stuck loading). */
static unsigned declared_max_width = 1920;
static unsigned declared_max_height = 1080;

static bool use_vulkan = false;
/* Direct3D 11 (Windows): the renderer has a device of its own and hands
 * frames over as shared textures (pgraph/d3d11/libretro_shared.h) */
static bool use_d3d11 = false;
static bool opt_renderer_d3d11 = false;
/* Direct3D 12: the same renderer front over another device (pgraph/d3d12),
 * so every use_d3d11 path is its path too, but for the frames' hand-over */
static bool use_d3d12 = false;
static bool opt_renderer_d3d12 = false;
/* Direct3D 9, for hardware with no Direct3D 11: the same front again over
 * a Direct3D 9 device (pgraph/d3d9) */
static bool use_d3d9 = false;
static bool opt_renderer_d3d9 = false;
/* Metal (macOS): the same front over the frontend's own device and queue
 * (pgraph/metal) */
static bool use_metal = false;
static bool opt_renderer_metal = false;
static bool opt_renderer_auto = true;
#define use_gl (!use_vulkan && !use_d3d11)
static struct retro_rumble_interface rumble;
/* Graphics API option: Vulkan unless set to OpenGL (read at load) */
static bool opt_renderer_vulkan = true;

/* Preparation is an opt-in startup/GPU-work tradeoff, not a live renderer
 * change. The pinned GL machine cannot reload content safely; only process
 * restart clears this latch. Pending frontend updates never mutate its value. */
#if !defined(__ANDROID__) && !defined(XEMU_DISABLE_READY_GL)
static struct {
    bool pending;
    bool latched;
    bool enabled;
} gl_prepared_shaders;
#endif

static void update_gl_prepared_shader_option(void)
{
#if !defined(__ANDROID__) && !defined(XEMU_DISABLE_READY_GL)
    struct retro_variable var = { "xemu_gl_prepared_shaders", NULL };
    gl_prepared_shaders.pending = environ_cb &&
        environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value &&
        !strcmp(var.value, "enabled");
#endif
}

static void latch_gl_prepared_shader_option(void)
{
#if !defined(__ANDROID__) && !defined(XEMU_DISABLE_READY_GL)
    if (use_gl && !gl_prepared_shaders.latched) {
        gl_prepared_shaders.enabled = gl_prepared_shaders.pending;
        gl_prepared_shaders.latched = true;
    }
#endif
}

bool pgraph_gl_prepared_shaders_enabled(void)
{
#if !defined(__ANDROID__) && !defined(XEMU_DISABLE_READY_GL)
    return gl_prepared_shaders.enabled;
#else
    return false;
#endif
}

#if !defined(__ANDROID__) && !defined(XEMU_DISABLE_READY_VK)
static struct { bool pending, latched, enabled; } vk_prepared_vertex;
#endif
static void update_vk_prepared_vertex_option(void)
{
#if !defined(__ANDROID__) && !defined(XEMU_DISABLE_READY_VK)
    struct retro_variable var = { "xemu_vk_prepared_vertex", NULL };
    vk_prepared_vertex.pending = environ_cb &&
        environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value &&
        !strcmp(var.value, "enabled");
#endif
}
static void latch_vk_prepared_vertex_option(void)
{
#if !defined(__ANDROID__) && !defined(XEMU_DISABLE_READY_VK)
    if (use_vulkan && !vk_prepared_vertex.latched) {
        vk_prepared_vertex.enabled = vk_prepared_vertex.pending;
        vk_prepared_vertex.latched = true;
    }
#endif
}
bool pgraph_vk_prepared_vertex_enabled(void)
{
#if !defined(__ANDROID__) && !defined(XEMU_DISABLE_READY_VK)
    return vk_prepared_vertex.enabled;
#else
    return false;
#endif
}

/* Device negotiation itself selects Vulkan, including when a frontend invokes
 * it before context_reset or emulation-thread configuration. */
static void latch_vk_prepared_vertex_device_option(void)
{
#if !defined(__ANDROID__) && !defined(XEMU_DISABLE_READY_VK)
    if (!vk_prepared_vertex.latched) {
        vk_prepared_vertex.enabled = vk_prepared_vertex.pending;
        vk_prepared_vertex.latched = true;
    }
#endif
}

static bool context_ready = false;
static bool game_loaded = false;

/* GL blit shader state */
static GLuint blit_program = 0;
static GLuint blit_vao = 0;
static GLint  blit_tex_loc = -1;

/* Vulkan HW render interface from RetroArch */
static struct retro_hw_render_interface_vulkan *vulkan_if = NULL;

/* The frontend samples renderer-owned images on the negotiated device. */
static struct retro_vulkan_image retro_vk_image;
/* The Vulkan renderer is off the shared device (vk_park_renderer). */
static bool vk_renderer_parked;

/* Standalone GL for VK renderer's internal GL interop (PFIFO thread), and
 * the frontend's current context kept around the machine's commands */
#include "hw/xbox/nv2a/pgraph/thirdparty/gloffscreen/gloffscreen.h"

/* ========================================================================= */
/* Emulation state                                                           */
/* ========================================================================= */

static bool emu_initialized = false;
/* QEMU was started in this process (retro_load_game), and with which
 * renderer: the machine stays built, and the next content runs on it */
static bool emu_started_once = false;
static bool emu_started_vulkan = false;
static bool emu_started_d3d11 = false;
static bool emu_started_d3d12 = false;
static bool emu_started_d3d9 = false;
static bool emu_started_metal = false;
/* and whether that machine is a Chihiro rather than an Xbox, and the
 * Chihiro's game */
static bool emu_started_chihiro = false;
static char emu_started_image[4096];

/* ========================================================================= */
/* Core option values                                                        */
/* ========================================================================= */

static char opt_bootrom_path[4096] = "";
static char opt_bios_path[4096] = "";
static char opt_hdd_path[4096] = "";
/* Trim HDD on Close (hdd_trim) */
static bool opt_hdd_trim = false;
static void hdd_trim(void);
static void hdd_session_begin(void);
static void hdd_session_end(void);
static char opt_eeprom_path[4096] = "";
static char opt_dvd_path[4096] = "";
static char system_dir[4096] = "";
static int  opt_memory_mb = 64;
static bool opt_skip_boot_anim = true;
static bool opt_hard_fpu = true;
/* The fork's CPU boost and smooth first play (Tovarichtch/xemu), on by
 * default there */
static bool opt_cpu_boost = true;
static bool opt_smooth_first_play = true;
static int opt_draw_ahead = -1; /* 0, 1 or by the title */
static bool opt_chihiro_freeplay = true;
/* Video > Vulkan Fast Paths: which of the renderer's fast-path features the
 * shared device may get (xemu_vk_create_device) */
static bool opt_vk_gpl = false, opt_vk_dynamic = true;
static int opt_chihiro_ffb = 100; /* percent, 0 = off */
extern bool libretro_chihiro_aim_stick;   /* libretro-chihiro.c */
extern bool libretro_chihiro_crosshair;
/* APU DSP Emulation: on where the core has the DSP JIT (see the option) */
#if DSPJIT_HOST
static bool opt_use_dsp = true;
#else
static bool opt_use_dsp = false;
#endif
static int  opt_surface_scale = 1;
static int  opt_avpack = CONFIG_SYS_AVPACK_HDTV;
/* OpenGL's shader cache, always on, as Vulkan's is (NNshi): turning it off
 * only made the next start compile everything again */
static const bool opt_cache_shaders = true;
/* audio.use_dsp_jit (on, unlike standalone: see the option), audio.hrtf and
 * audio.vp.num_workers; the JIT and HRTF are read as the audio runs, the
 * threads when the voice processor starts. In builds without the JIT the
 * DSP takes the interpreter whatever this says (dsp_jit_stub.c). */
static bool opt_dsp_jit = true;
static bool opt_hrtf = true;
static int  opt_vp_workers = 0;
static int  opt_audio_volume = 100;
static MCPXAudioSource opt_audio_source;
static bool opt_gp_surround;
static int  opt_network_backend = 0; /* 0=disabled, 1=nat */

/* ========================================================================= */
/* Forward declarations                                                      */
/* ========================================================================= */

/* The machine's commands (lr_command), on the frontend's thread */
enum lr_cmd {
    LR_CMD_START = 1, /* build the machine, or put the new content in it */
    LR_CMD_FRAME,     /* one frame of guest time */
    LR_CMD_SAVE,      /* savestate */
    LR_CMD_LOAD,
    LR_CMD_STOP,      /* the content closes */
    LR_CMD_RENDERER,  /* the Vulkan renderer onto or off the device */
};
static bool lr_command(int cmd);
static int lr_cmd_arg;
/* LR_CMD_SAVE's and LR_CMD_LOAD's buffer, and what LR_CMD_LOAD found */
static void *lr_state_buf;
static size_t lr_state_len;
static bool lr_state_disk_newer;
static void context_reset(void);
static void context_destroy(void);
static void update_variables(void);
static void xemu_max_geometry(int scale, unsigned *width, unsigned *height);
static void create_blit_resources(void);
static void destroy_blit_resources(void);
static void blit_nv2a_texture(GLuint tex, unsigned width, unsigned height, uintptr_t fbo);

/* ========================================================================= */
/* GL Blit Shader (fullscreen triangle, Y-flip for libretro top-left origin) */
/* ========================================================================= */

static const char *blit_vs_src =
    "#version 330 core\n"
    "out vec2 vTexCoord;\n"
    "void main() {\n"
    "    float x = -1.0 + float((gl_VertexID & 1) << 2);\n"
    "    float y = -1.0 + float((gl_VertexID & 2) << 1);\n"
    "    gl_Position = vec4(x, y, 0.0, 1.0);\n"
    "    vTexCoord = vec2((x + 1.0) * 0.5, (y + 1.0) * 0.5);\n"
    "}\n";

static const char *blit_fs_src =
    "#version 330 core\n"
    "in vec2 vTexCoord;\n"
    "uniform sampler2D uTex;\n"
    "out vec4 FragColor;\n"
    "void main() {\n"
    "    FragColor = texture(uTex, vTexCoord);\n"
    "}\n";

static GLuint compile_shader(GLenum type, const char *src)
{
    GLuint shader = glCreateShader(type);
    glShaderSource(shader, 1, &src, NULL);
    glCompileShader(shader);

    GLint status = 0;
    glGetShaderiv(shader, GL_COMPILE_STATUS, &status);
    if (!status) {
        char info[512];
        glGetShaderInfoLog(shader, sizeof(info), NULL, info);
        LRLOG_ERROR("[xemu] Shader compile error: %s\n", info);
        glDeleteShader(shader);
        return 0;
    }
    return shader;
}

static void create_blit_resources(void)
{
    LRLOG_INFO("[xemu] Creating GL blit resources\n");

    GLuint vs = compile_shader(GL_VERTEX_SHADER, blit_vs_src);
    GLuint fs = compile_shader(GL_FRAGMENT_SHADER, blit_fs_src);
    if (!vs || !fs) {
        LRLOG_ERROR("[xemu] Failed to compile blit shaders\n");
        if (vs) glDeleteShader(vs);
        if (fs) glDeleteShader(fs);
        return;
    }

    blit_program = glCreateProgram();
    glAttachShader(blit_program, vs);
    glAttachShader(blit_program, fs);
    glLinkProgram(blit_program);

    GLint status = 0;
    glGetProgramiv(blit_program, GL_LINK_STATUS, &status);
    if (!status) {
        char info[512];
        glGetProgramInfoLog(blit_program, sizeof(info), NULL, info);
        LRLOG_ERROR("[xemu] Shader link error: %s\n", info);
        glDeleteProgram(blit_program);
        blit_program = 0;
    }

    glDeleteShader(vs);
    glDeleteShader(fs);

    blit_tex_loc = glGetUniformLocation(blit_program, "uTex");

    glGenVertexArrays(1, &blit_vao);

    LRLOG_INFO("[xemu] GL blit resources created (program=%u, vao=%u)\n",
               blit_program, blit_vao);
}

static void destroy_blit_resources(void)
{
    if (blit_program) {
        glDeleteProgram(blit_program);
        blit_program = 0;
    }
    if (blit_vao) {
        glDeleteVertexArrays(1, &blit_vao);
        blit_vao = 0;
    }
}

static void blit_nv2a_texture(GLuint tex, unsigned width, unsigned height, uintptr_t fbo)
{
    if (!blit_program || !blit_vao || !tex) return;

    glBindFramebuffer(GL_FRAMEBUFFER, (GLuint)fbo);
    glViewport(0, 0, width, height);

    glDisable(GL_DEPTH_TEST);
    glDisable(GL_STENCIL_TEST);
    glDisable(GL_BLEND);
    glDisable(GL_CULL_FACE);
    glDisable(GL_SCISSOR_TEST);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);

    glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);

    glUseProgram(blit_program);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, tex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glUniform1i(blit_tex_loc, 0);

    glBindVertexArray(blit_vao);
    glDrawArrays(GL_TRIANGLES, 0, 3);

    /* Clean up state per libretro docs */
    glBindVertexArray(0);
    glUseProgram(0);
    glBindTexture(GL_TEXTURE_2D, 0);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
}

/* The gun games' crosshairs (libretro-crosshair.h) over the OpenGL frame, as
 * the Vulkan frame copy draws them (pgraph/vk/display.c): a plus sign with a
 * black outline, player 1 red, player 2 blue. The frame's origin is bottom
 * left. */
static void draw_gl_crosshairs(unsigned width, unsigned height, uintptr_t fbo)
{
    static const float colors[3][3] = {
        { 0.0f, 0.0f, 0.0f }, { 1.0f, 0.16f, 0.16f }, { 0.16f, 0.55f, 1.0f },
    };
    if (!xemu_libretro_crosshairs[0].shown &&
        !xemu_libretro_crosshairs[1].shown) {
        return;
    }
    const int arm = MIN(MAX((int)height / 40, 6), 40);
    const int thick = MIN(MAX((int)height / 240, 2), 6);

    glBindFramebuffer(GL_FRAMEBUFFER, (GLuint)fbo);
    glEnable(GL_SCISSOR_TEST);
    for (int pass = 0; pass < 2; pass++) {
        for (int p = 0; p < 2; p++) {
            const XemuLibretroCrosshair *c = &xemu_libretro_crosshairs[p];
            if (!c->shown) {
                continue;
            }
            const int cx = (int)(c->x * width);
            const int cy = (int)((1.0f - c->y) * height);
            const int edge = pass ? 0 : 1;
            const float *rgb = colors[pass ? 1 + p : 0];
            const int len = 2 * arm + 1 + 2 * edge, t = thick + 2 * edge;
            glClearColor(rgb[0], rgb[1], rgb[2], 1.0f);
            glScissor(cx - arm - edge, cy - t / 2, len, t);
            glClear(GL_COLOR_BUFFER_BIT);
            glScissor(cx - t / 2, cy - arm - edge, t, len);
            glClear(GL_COLOR_BUFFER_BIT);
        }
    }
    glDisable(GL_SCISSOR_TEST);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
}

/* ========================================================================= */
/* Vulkan device negotiation                                                 */
/* ========================================================================= */

XemuLibretroVk xemu_libretro_vk;
retro_atomic_int_t xemu_libretro_vk_context_ready;
retro_atomic_int_t xemu_libretro_vk_upscale;
retro_atomic_int_t xemu_libretro_vk_render_dims;
retro_atomic_int_t xemu_libretro_vk_render_max;
retro_atomic_int_t xemu_libretro_vk_lod_bias8;

/* the instance's Vulkan version: the application info's, or what
 * create_instance (v2) made it */
static uint32_t xemu_vk_instance_api_version = VK_API_VERSION_1_3;

static const VkApplicationInfo xemu_vk_app_info = {
    .sType = VK_STRUCTURE_TYPE_APPLICATION_INFO,
    .pApplicationName = "xemu",
    .pEngineName = "xemu",
    .apiVersion = VK_API_VERSION_1_3,
};

/*
 * The core makes the device RetroArch draws with, and the renderer draws on
 * it too (pgraph/vk/libretro_shared.h): RetroArch's required extensions,
 * layers and features plus the renderer's. A frame is then an image on that
 * one device, handed over as it is - where the renderer had a device of its
 * own, its display image was exported and imported into RetroArch's, with
 * nothing to say when it was complete.
 */
static bool xemu_vk_has_ext(const VkExtensionProperties *props, uint32_t count, const char *name)
{
    for (uint32_t i = 0; i < count; i++) {
        if (!strcmp(props[i].extensionName, name)) {
            return true;
        }
    }
    return false;
}

/* The device, for either version of the negotiation interface: made by
 * the frontend's wrapper where there is one (v2: it adds the frontend's
 * own extensions and features, its low-latency ones among them), else by
 * vkCreateDevice with what the frontend required (v1) */
static bool xemu_vk_make_device(struct retro_vulkan_context *context,
    VkInstance instance, VkPhysicalDevice gpu, VkSurfaceKHR surface,
    PFN_vkGetInstanceProcAddr gipa,
    const char **required_exts, unsigned num_required_exts,
    const char **required_layers, unsigned num_required_layers,
    const VkPhysicalDeviceFeatures *required_features,
    retro_vulkan_create_device_wrapper_t wrapper, void *opaque)
{
#define XEMU_VK_LOAD(name) PFN_##name p_##name = (PFN_##name)gipa(instance, #name)
    XEMU_VK_LOAD(vkEnumeratePhysicalDevices);
    XEMU_VK_LOAD(vkGetPhysicalDeviceFeatures);
    XEMU_VK_LOAD(vkGetPhysicalDeviceQueueFamilyProperties);
    XEMU_VK_LOAD(vkGetPhysicalDeviceSurfaceSupportKHR);
    XEMU_VK_LOAD(vkEnumerateDeviceExtensionProperties);
    XEMU_VK_LOAD(vkCreateDevice);
    XEMU_VK_LOAD(vkGetDeviceProcAddr);
    XEMU_VK_LOAD(vkGetPhysicalDeviceProperties);
    XEMU_VK_LOAD(vkGetPhysicalDeviceFeatures2);
#undef XEMU_VK_LOAD
    memset(&xemu_libretro_vk, 0, sizeof(xemu_libretro_vk));
    if (!p_vkEnumeratePhysicalDevices || !p_vkGetPhysicalDeviceFeatures ||
        !p_vkGetPhysicalDeviceQueueFamilyProperties ||
        !p_vkEnumerateDeviceExtensionProperties || !p_vkCreateDevice || !p_vkGetDeviceProcAddr ||
        !p_vkGetPhysicalDeviceProperties) {
        return false;
    }

    update_vk_prepared_vertex_option();
    latch_vk_prepared_vertex_device_option();
    const bool shader_object_requested = pgraph_vk_prepared_vertex_enabled();

    if (gpu == VK_NULL_HANDLE) {
        uint32_t n = 1;
        if (p_vkEnumeratePhysicalDevices(instance, &n, &gpu) < 0 || n == 0) {
            return false;
        }
    }

    VkPhysicalDeviceProperties props;
    p_vkGetPhysicalDeviceProperties(gpu, &props);
    const uint32_t api = MIN(xemu_vk_instance_api_version, props.apiVersion);

    /* One queue for graphics, compute and, if there is a surface, present */
    uint32_t qcount = 0;
    p_vkGetPhysicalDeviceQueueFamilyProperties(gpu, &qcount, NULL);
    VkQueueFamilyProperties *qprops = g_new0(VkQueueFamilyProperties, qcount);
    p_vkGetPhysicalDeviceQueueFamilyProperties(gpu, &qcount, qprops);
    uint32_t family = UINT32_MAX;
    uint32_t family_queues = 1;
    for (uint32_t i = 0; i < qcount && family == UINT32_MAX; i++) {
        const VkQueueFlags want = VK_QUEUE_GRAPHICS_BIT | VK_QUEUE_COMPUTE_BIT;
        if ((qprops[i].queueFlags & want) != want) {
            continue;
        }
        VkBool32 present = VK_TRUE;
        if (surface != VK_NULL_HANDLE && p_vkGetPhysicalDeviceSurfaceSupportKHR) {
            p_vkGetPhysicalDeviceSurfaceSupportKHR(gpu, i, surface, &present);
        }
        if (present) {
            family = i;
            family_queues = qprops[i].queueCount;
        }
    }
    g_free(qprops);
    if (family == UINT32_MAX) {
        LRLOG_ERROR("[xemu] Vulkan: no queue family for graphics, compute and present\n");
        return false;
    }

    uint32_t ecount = 0;
    p_vkEnumerateDeviceExtensionProperties(gpu, NULL, &ecount, NULL);
    VkExtensionProperties *eprops = g_new0(VkExtensionProperties, ecount);
    p_vkEnumerateDeviceExtensionProperties(gpu, NULL, &ecount, eprops);

    /* The renderer's optional extensions (create_logical_device in
     * pgraph/vk/instance.c) */
    enum {
        EXT_CUSTOM_BORDER, EXT_MEMORY_BUDGET, EXT_EDS, EXT_EDS3,
        EXT_VERTEX_INPUT, EXT_PIPELINE_LIBRARY, EXT_GPL, EXT_HOST_MEMORY,
        EXT_SHADER_OBJECT,
    };
    static const char *const own_exts[] = {
        [EXT_CUSTOM_BORDER] = VK_EXT_CUSTOM_BORDER_COLOR_EXTENSION_NAME,
        [EXT_MEMORY_BUDGET] = VK_EXT_MEMORY_BUDGET_EXTENSION_NAME,
        [EXT_HOST_MEMORY] = VK_EXT_EXTERNAL_MEMORY_HOST_EXTENSION_NAME,
        [EXT_EDS] = VK_EXT_EXTENDED_DYNAMIC_STATE_EXTENSION_NAME,
        [EXT_EDS3] = VK_EXT_EXTENDED_DYNAMIC_STATE_3_EXTENSION_NAME,
        [EXT_VERTEX_INPUT] = VK_EXT_VERTEX_INPUT_DYNAMIC_STATE_EXTENSION_NAME,
        [EXT_PIPELINE_LIBRARY] = VK_KHR_PIPELINE_LIBRARY_EXTENSION_NAME,
        [EXT_GPL] = VK_EXT_GRAPHICS_PIPELINE_LIBRARY_EXTENSION_NAME,
        [EXT_SHADER_OBJECT] = VK_EXT_SHADER_OBJECT_EXTENSION_NAME,
    };
    bool own_ext_enabled[G_N_ELEMENTS(own_exts)] = { false };
    const char **exts = g_new0(const char *, num_required_exts + G_N_ELEMENTS(own_exts));
    uint32_t nexts = 0;
    for (unsigned i = 0; i < num_required_exts; i++) {
        exts[nexts++] = required_exts[i];
    }
    for (unsigned i = 0; i < G_N_ELEMENTS(own_exts); i++) {
        if (i == EXT_SHADER_OBJECT && (!shader_object_requested ||
            api < VK_API_VERSION_1_3 || !p_vkGetPhysicalDeviceFeatures2)) {
            continue;
        }
        bool listed = false;
        for (uint32_t j = 0; j < nexts; j++) {
            listed |= !strcmp(exts[j], own_exts[i]);
        }
        if (listed) {
            own_ext_enabled[i] = true;
            continue;
        }
        if (xemu_vk_has_ext(eprops, ecount, own_exts[i])) {
            exts[nexts++] = own_exts[i];
            own_ext_enabled[i] = true;
        }
    }
    g_free(eprops);

    /* A queue of its own for the renderer where the family has a second
     * one: it submits many times a frame, and the frontend holds its queue's
     * lock while it presents */
    const bool own_queue = family_queues >= 2;
    const float priorities[2] = { 1.0f, 1.0f };
    VkDeviceQueueCreateInfo queue_ci = {
        .sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO,
        .queueFamilyIndex = family,
        .queueCount = own_queue ? 2 : 1,
        .pQueuePriorities = priorities,
    };

    /* The frontend's features and the renderer's (create_logical_device) */
    VkPhysicalDeviceFeatures available = {0};
    p_vkGetPhysicalDeviceFeatures(gpu, &available);
    VkPhysicalDeviceFeatures features = {0};
    if (required_features) {
        features = *required_features;
    }
    bool renderer_features = true;
#define XEMU_VK_FEATURE(name, required) \
    do { \
        if (available.name) { \
            features.name = VK_TRUE; \
        } else if (required) { \
            LRLOG_ERROR("[xemu] Vulkan: the GPU has no " #name "\n"); \
            renderer_features = false; \
        } \
    } while (0)
    XEMU_VK_FEATURE(depthClamp, true);
    XEMU_VK_FEATURE(fillModeNonSolid, true);
    XEMU_VK_FEATURE(geometryShader, true);
    XEMU_VK_FEATURE(occlusionQueryPrecise, true);
    XEMU_VK_FEATURE(samplerAnisotropy, false);
    XEMU_VK_FEATURE(shaderClipDistance, true);
    XEMU_VK_FEATURE(shaderTessellationAndGeometryPointSize, true);
    XEMU_VK_FEATURE(wideLines, false);
    /* motion vectors beside the colour, written and blended apart from
     * it, for the frontend's temporal upscaler (pgraph/vk/draw.c) */
    XEMU_VK_FEATURE(independentBlend, false);
    /* S3TC textures uploaded as they are (pgraph/vk/texture.c) */
    XEMU_VK_FEATURE(textureCompressionBC, false);
#undef XEMU_VK_FEATURE
    if (!renderer_features) {
        g_free(exts);
        return false;
    }

    /* The dynamic states, pipeline libraries and 1.2/1.3 features the
     * renderer's fast paths use, decided as create_logical_device does
     * (pgraph/vk/instance.c): an extension alone does not promise its
     * features. Without them every new state compiled a whole pipeline on
     * the draw path, the shader stutter NNshi measured against standalone. */
    VkPhysicalDeviceShaderObjectFeaturesEXT shader_object_q = {
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_OBJECT_FEATURES_EXT,
    };
    VkPhysicalDeviceExtendedDynamicStateFeaturesEXT eds_q = {
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_EXTENDED_DYNAMIC_STATE_FEATURES_EXT,
        .pNext = own_ext_enabled[EXT_SHADER_OBJECT] ? &shader_object_q : NULL,
    };
    VkPhysicalDeviceExtendedDynamicState3FeaturesEXT eds3_q = {
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_EXTENDED_DYNAMIC_STATE_3_FEATURES_EXT,
        .pNext = &eds_q,
    };
    VkPhysicalDeviceVertexInputDynamicStateFeaturesEXT vids_q = {
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VERTEX_INPUT_DYNAMIC_STATE_FEATURES_EXT,
        .pNext = &eds3_q,
    };
    VkPhysicalDeviceGraphicsPipelineLibraryFeaturesEXT gpl_q = {
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_GRAPHICS_PIPELINE_LIBRARY_FEATURES_EXT,
        .pNext = &vids_q,
    };
    VkPhysicalDeviceHostQueryResetFeatures hqr_q = {
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_HOST_QUERY_RESET_FEATURES,
        .pNext = &gpl_q,
    };
    VkPhysicalDeviceVulkan13Features v13_q = {
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES,
        .pNext = &hqr_q,
    };
    const bool query_v13 = api >= VK_API_VERSION_1_3;
    VkPhysicalDeviceFeatures2 features2_q = {
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2,
        .pNext = query_v13 ? (void *)&v13_q : (void *)&hqr_q,
    };
    if (p_vkGetPhysicalDeviceFeatures2) {
        p_vkGetPhysicalDeviceFeatures2(gpu, &features2_q);
    }
    const bool shader_demote = query_v13 && v13_q.shaderDemoteToHelperInvocation;
    const bool shader_object = shader_object_requested &&
        own_ext_enabled[EXT_SHADER_OBJECT] && query_v13 &&
        shader_object_q.shaderObject && v13_q.dynamicRendering;
    const bool host_query_reset = api >= VK_API_VERSION_1_2 && hqr_q.hostQueryReset;
    const bool dyn_cull_front = opt_vk_dynamic && own_ext_enabled[EXT_EDS] &&
                                eds_q.extendedDynamicState;
    const bool dyn_blend = opt_vk_dynamic && own_ext_enabled[EXT_EDS3] &&
                           eds3_q.extendedDynamicState3ColorBlendEnable &&
                           eds3_q.extendedDynamicState3ColorBlendEquation &&
                           eds3_q.extendedDynamicState3ColorWriteMask;
    const bool dyn_vertex_input = opt_vk_dynamic && own_ext_enabled[EXT_VERTEX_INPUT] &&
                                  vids_q.vertexInputDynamicState;
    const bool pipeline_library = opt_vk_gpl && own_ext_enabled[EXT_PIPELINE_LIBRARY] &&
                                  own_ext_enabled[EXT_GPL] &&
                                  gpl_q.graphicsPipelineLibrary;

    void *next = NULL;
    VkPhysicalDeviceExtendedDynamicStateFeaturesEXT eds_features = {
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_EXTENDED_DYNAMIC_STATE_FEATURES_EXT,
        .extendedDynamicState = VK_TRUE,
    };
    if (dyn_cull_front) {
        eds_features.pNext = next;
        next = &eds_features;
    }
    VkPhysicalDeviceExtendedDynamicState3FeaturesEXT eds3_features = {
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_EXTENDED_DYNAMIC_STATE_3_FEATURES_EXT,
        .extendedDynamicState3ColorBlendEnable = VK_TRUE,
        .extendedDynamicState3ColorBlendEquation = VK_TRUE,
        .extendedDynamicState3ColorWriteMask = VK_TRUE,
    };
    if (dyn_blend) {
        eds3_features.pNext = next;
        next = &eds3_features;
    }
    VkPhysicalDeviceGraphicsPipelineLibraryFeaturesEXT gpl_features = {
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_GRAPHICS_PIPELINE_LIBRARY_FEATURES_EXT,
        .graphicsPipelineLibrary = VK_TRUE,
    };
    if (pipeline_library) {
        gpl_features.pNext = next;
        next = &gpl_features;
    }
    VkPhysicalDeviceVertexInputDynamicStateFeaturesEXT vids_features = {
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VERTEX_INPUT_DYNAMIC_STATE_FEATURES_EXT,
        .vertexInputDynamicState = VK_TRUE,
    };
    if (dyn_vertex_input) {
        vids_features.pNext = next;
        next = &vids_features;
    }
    VkPhysicalDeviceVulkan13Features v13_features = {
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES,
        .shaderDemoteToHelperInvocation = shader_demote,
        .dynamicRendering = shader_object,
    };
    if (shader_demote || shader_object) {
        v13_features.pNext = next;
        next = &v13_features;
    }
    VkPhysicalDeviceShaderObjectFeaturesEXT shader_object_features = {
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_OBJECT_FEATURES_EXT,
        .shaderObject = VK_TRUE,
    };
    if (shader_object) {
        shader_object_features.pNext = next;
        next = &shader_object_features;
    }
    VkPhysicalDeviceHostQueryResetFeatures hqr_features = {
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_HOST_QUERY_RESET_FEATURES,
        .hostQueryReset = VK_TRUE,
    };
    if (host_query_reset) {
        hqr_features.pNext = next;
        next = &hqr_features;
    }
    VkPhysicalDeviceCustomBorderColorFeaturesEXT custom_border_features = {
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_CUSTOM_BORDER_COLOR_FEATURES_EXT,
        .customBorderColors = VK_TRUE,
    };
    if (own_ext_enabled[EXT_CUSTOM_BORDER]) {
        custom_border_features.pNext = next;
        next = &custom_border_features;
    }
    VkDeviceCreateInfo device_ci = {
        .sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO,
        .pNext = next,
        .queueCreateInfoCount = 1,
        .pQueueCreateInfos = &queue_ci,
        .enabledLayerCount = num_required_layers,
        .ppEnabledLayerNames = required_layers,
        .enabledExtensionCount = nexts,
        .ppEnabledExtensionNames = exts,
        .pEnabledFeatures = &features,
    };
    VkDevice device = VK_NULL_HANDLE;
    if (wrapper) {
        device = wrapper(gpu, opaque, &device_ci);
        g_free(exts);
        if (device == VK_NULL_HANDLE) {
            LRLOG_ERROR("[xemu] Vulkan: the frontend's create_device failed\n");
            return false;
        }
    } else {
        VkResult res = p_vkCreateDevice(gpu, &device_ci, NULL, &device);
        g_free(exts);
        if (res != VK_SUCCESS) {
            LRLOG_ERROR("[xemu] Vulkan: vkCreateDevice failed (%d)\n", res);
            return false;
        }
    }

    PFN_vkGetDeviceQueue p_vkGetDeviceQueue =
        (PFN_vkGetDeviceQueue)p_vkGetDeviceProcAddr(device, "vkGetDeviceQueue");
    VkQueue queue = VK_NULL_HANDLE;
    p_vkGetDeviceQueue(device, family, 0, &queue);

    context->gpu = gpu;
    context->device = device;
    context->queue = queue;
    context->queue_family_index = family;
    context->presentation_queue = queue;
    context->presentation_queue_family_index = family;

    /* The renderer takes this device over (pgraph/vk/instance.c) */
    xemu_libretro_vk.get_instance_proc_addr = gipa;
    xemu_libretro_vk.instance = instance;
    xemu_libretro_vk.gpu = gpu;
    xemu_libretro_vk.device = device;
    xemu_libretro_vk.api_version = xemu_vk_instance_api_version;
    xemu_libretro_vk.queue_family = family;
    xemu_libretro_vk.queue = queue;
    xemu_libretro_vk.frontend_queue = queue;
    xemu_libretro_vk.queue_shared = !own_queue;
    if (own_queue) {
        p_vkGetDeviceQueue(device, family, 1, &xemu_libretro_vk.queue);
    }
    xemu_libretro_vk.features = features;
    xemu_libretro_vk.custom_border_color = own_ext_enabled[EXT_CUSTOM_BORDER];
    xemu_libretro_vk.memory_budget = own_ext_enabled[EXT_MEMORY_BUDGET];
    xemu_libretro_vk.external_memory_host = own_ext_enabled[EXT_HOST_MEMORY];
    xemu_libretro_vk.dyn_cull_front = dyn_cull_front;
    xemu_libretro_vk.dyn_blend = dyn_blend;
    xemu_libretro_vk.dyn_vertex_input = dyn_vertex_input;
    xemu_libretro_vk.pipeline_library = pipeline_library;
    xemu_libretro_vk.host_query_reset = host_query_reset;
    xemu_libretro_vk.shader_demote = shader_demote;
    xemu_libretro_vk.dynamic_rendering = shader_object;
    xemu_libretro_vk.shader_object = shader_object &&
        xemu_vk_shader_object_procs_ready(device, p_vkGetDeviceProcAddr, &features);
    xemu_libretro_vk.active = true;

    LRLOG_INFO("[xemu] Vulkan: device shared with the frontend (negotiation %s), queue family %u (%s), %u extensions\n",
               wrapper ? "v2" : "v1", family,
               own_queue ? "a queue of its own" : "the frontend's queue", nexts);
    LRLOG_INFO("[xemu] Vulkan: dynamic state cull/front %d, blend %d, vertex input %d | pipeline library %d | host query reset %d | shader demote %d\n",
               dyn_cull_front, dyn_blend, dyn_vertex_input, pipeline_library,
               host_query_reset, shader_demote);
    LRLOG_INFO("[xemu] Vulkan: shader objects %d | dynamic rendering %d (requested %d)\n",
               xemu_libretro_vk.shader_object, xemu_libretro_vk.dynamic_rendering,
               shader_object_requested);
    return true;
}

/* v1: the device with what the frontend requires */
static bool xemu_vk_create_device(struct retro_vulkan_context *context,
    VkInstance instance, VkPhysicalDevice gpu, VkSurfaceKHR surface,
    PFN_vkGetInstanceProcAddr gipa,
    const char **required_exts, unsigned num_required_exts,
    const char **required_layers, unsigned num_required_layers,
    const VkPhysicalDeviceFeatures *required_features)
{
    return xemu_vk_make_device(context, instance, gpu, surface, gipa,
                               required_exts, num_required_exts,
                               required_layers, num_required_layers,
                               required_features, NULL, NULL);
}

/* v2: the device through the frontend's wrapper, which adds what the
 * frontend requires itself. A GPU of the frontend's choice, or when it
 * leaves the choice to the core (VK_NULL_HANDLE), the first. */
static bool xemu_vk_create_device2(struct retro_vulkan_context *context,
    VkInstance instance, VkPhysicalDevice gpu, VkSurfaceKHR surface,
    PFN_vkGetInstanceProcAddr gipa,
    retro_vulkan_create_device_wrapper_t wrapper, void *opaque)
{
    return xemu_vk_make_device(context, instance, gpu, surface, gipa,
                               NULL, 0, NULL, 0, NULL, wrapper, opaque);
}

/* v2: the instance, through the frontend's wrapper (it adds its own
 * extensions and layers): the core's application info, at the newer of
 * its Vulkan version and the one the frontend asks for at least */
static VkInstance xemu_vk_create_instance(PFN_vkGetInstanceProcAddr gipa,
                                          const VkApplicationInfo *app,
                                          retro_vulkan_create_instance_wrapper_t wrapper,
                                          void *opaque)
{
    VkApplicationInfo info = xemu_vk_app_info;
    if (app && app->apiVersion > info.apiVersion) {
        info.apiVersion = app->apiVersion;
    }
    VkInstanceCreateInfo create_info = {
        .sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO,
        .pApplicationInfo = &info,
    };
    VkInstance instance = wrapper(opaque, &create_info);
    if (instance != VK_NULL_HANDLE) {
        xemu_vk_instance_api_version = info.apiVersion;
    }
    return instance;
}

/* Vulkan 1.3 where there is one: the renderer wants 1.1 at least, and the
 * device's own version caps it */
static const VkApplicationInfo *xemu_vk_get_application_info(void)
{
    xemu_vk_instance_api_version = xemu_vk_app_info.apiVersion;
    return &xemu_vk_app_info;
}

void xemu_libretro_vk_lock_queue(void)
{
    if (xemu_libretro_vk.queue_shared && vulkan_if && vulkan_if->lock_queue) {
        vulkan_if->lock_queue(vulkan_if->handle);
    }
}

void xemu_libretro_vk_unlock_queue(void)
{
    if (xemu_libretro_vk.queue_shared && vulkan_if && vulkan_if->unlock_queue) {
        vulkan_if->unlock_queue(vulkan_if->handle);
    }
}

void xemu_libretro_vk_lock_frontend_queue(void)
{
    if (vulkan_if && vulkan_if->lock_queue) {
        vulkan_if->lock_queue(vulkan_if->handle);
    }
}

void xemu_libretro_vk_unlock_frontend_queue(void)
{
    if (vulkan_if && vulkan_if->unlock_queue) {
        vulkan_if->unlock_queue(vulkan_if->handle);
    }
}

/* Version 2 of the negotiation interface, with the v1 entry points for a
 * frontend that knows only those (it ignores the fields past them):
 * a v2 frontend makes the instance and the device through the core, with
 * the core adding to the frontend's lists rather than the other way round */
static struct retro_hw_render_context_negotiation_interface_vulkan xemu_vk_negotiation = {
    .interface_type = RETRO_HW_RENDER_CONTEXT_NEGOTIATION_INTERFACE_VULKAN,
    .interface_version = RETRO_HW_RENDER_CONTEXT_NEGOTIATION_INTERFACE_VULKAN_VERSION,
    .get_application_info = xemu_vk_get_application_info,
    .create_device = xemu_vk_create_device,
    .destroy_device = NULL, /* nothing of our own on the device */
    .create_instance = xemu_vk_create_instance,
    .create_device2 = xemu_vk_create_device2,
};

/* ========================================================================= */
/* Context callbacks                                                         */
/* ========================================================================= */

#ifdef _WIN32
/* The frontend's side of the Direct3D 11 hand-over: its interface, and the
 * renderer's shared textures as opened on its device */
static struct retro_hw_render_interface_d3d11 *d3d11_if;
static struct {
    void *shared;
    unsigned serial;
    ID3D11Texture2D *tex;
    ID3D11ShaderResourceView *srv;
} d3d11_open[XEMU_D3D11_FRAME_SLOTS];

static void d3d11_close_frames(void)
{
    for (int i = 0; i < XEMU_D3D11_FRAME_SLOTS; i++) {
        if (d3d11_open[i].srv) {
            ID3D11ShaderResourceView_Release(d3d11_open[i].srv);
        }
        if (d3d11_open[i].tex) {
            ID3D11Texture2D_Release(d3d11_open[i].tex);
        }
        memset(&d3d11_open[i], 0, sizeof(d3d11_open[i]));
    }
}

static void d3d11_context_reset(void)
{
    struct retro_hw_render_interface *iface = NULL;
    IDXGIDevice *dxgi = NULL;
    IDXGIAdapter *adapter = NULL;

    d3d11_if = NULL;
    if (!environ_cb(RETRO_ENVIRONMENT_GET_HW_RENDER_INTERFACE, &iface) ||
        !iface || iface->interface_type != RETRO_HW_RENDER_INTERFACE_D3D11) {
        LRLOG_ERROR("[xemu] Failed to get the Direct3D 11 HW render interface\n");
        return;
    }
    d3d11_if = (struct retro_hw_render_interface_d3d11 *)iface;
    /* the renderer's own device goes on the adapter the frontend draws on */
    if (!xemu_libretro_d3d11.adapter && d3d11_if->device &&
        SUCCEEDED(ID3D11Device_QueryInterface(d3d11_if->device,
                                              &xemu_IID_IDXGIDevice,
                                              (void **)&dxgi))) {
        if (SUCCEEDED(IDXGIDevice_GetAdapter(dxgi, &adapter))) {
            xemu_libretro_d3d11.adapter = adapter;
        }
        IDXGIDevice_Release(dxgi);
    }
    static bool renderer_contexts_made = false;
    if (!renderer_contexts_made) {
        nv2a_context_init();
        renderer_contexts_made = true;
    }
    retro_atomic_store_relaxed_int(&xemu_libretro_d3d11.active, 1);
    context_ready = true;
}

/* The newest frame of the renderer as a view on the frontend's device,
 * or its pixels where that device opens no shared texture. */
static bool d3d11_take_frame(ID3D11ShaderResourceView **srv,
                             const uint8_t **pixels, unsigned *width,
                             unsigned *height, int *serial)
{
    XemuD3D11Frame f;
    int latest, slot;

    *srv = NULL;
    *pixels = NULL;
    for (;;) {
        latest = retro_atomic_load_acquire_int(&xemu_libretro_d3d11.latest);
        if (!latest) {
            return false;
        }
        slot = latest & 3;
        f = xemu_libretro_d3d11.frames[slot];
        if (retro_atomic_load_acquire_int(&xemu_libretro_d3d11.latest) ==
            latest) {
            break;
        }
    }
    *serial = latest;
    *width = f.width;
    *height = f.height;
    if (retro_atomic_load_relaxed_int(&xemu_libretro_d3d11.cpu_frames)) {
        *pixels = f.pixels;
        return f.pixels != NULL;
    }
    if (d3d11_open[slot].shared != f.shared ||
        d3d11_open[slot].serial != f.serial || !d3d11_open[slot].srv) {
        ID3D11Texture2D *tex = NULL;
        ID3D11ShaderResourceView *view = NULL;

        if (d3d11_open[slot].srv) {
            ID3D11ShaderResourceView_Release(d3d11_open[slot].srv);
        }
        if (d3d11_open[slot].tex) {
            ID3D11Texture2D_Release(d3d11_open[slot].tex);
        }
        memset(&d3d11_open[slot], 0, sizeof(d3d11_open[slot]));
        if (!f.shared ||
            FAILED(ID3D11Device_OpenSharedResource(
                d3d11_if->device, (HANDLE)f.shared, &xemu_IID_ID3D11Texture2D,
                (void **)&tex)) ||
            FAILED(ID3D11Device_CreateShaderResourceView(
                d3d11_if->device, (ID3D11Resource *)tex, NULL, &view))) {
            if (tex) {
                ID3D11Texture2D_Release(tex);
            }
            /* this device shares nothing: frames as memory from now on */
            LRLOG_INFO("[xemu] Direct3D 11: no shared textures on the frontend's device, frames go through memory\n");
            retro_atomic_store_relaxed_int(&xemu_libretro_d3d11.cpu_frames, 1);
            return false;
        }
        d3d11_open[slot].shared = f.shared;
        d3d11_open[slot].serial = f.serial;
        d3d11_open[slot].tex = tex;
        d3d11_open[slot].srv = view;
    }
    retro_atomic_store_relaxed_int(&xemu_libretro_d3d11.held, (int)slot + 1);
    *srv = d3d11_open[slot].srv;
    return true;
}

static void d3d11_present_video(void)
{
    static int last_serial;
    ID3D11ShaderResourceView *srv;
    const uint8_t *pixels;
    unsigned width = 640, height = 480;
    int serial = 0;

    /* a picture where the guest shows one without flipping: no wait */
    nv2a_trigger_display_render();
    if (!d3d11_if ||
        !d3d11_take_frame(&srv, &pixels, &width, &height, &serial)) {
        video_cb(NULL, 640, 480, 0);
        return;
    }
    if (pixels) {
        if (serial == last_serial) {
            video_cb(NULL, width, height, 0);
        } else {
            video_cb(pixels, width, height, (size_t)width * 4);
        }
        last_serial = serial;
        return;
    }
    last_serial = serial;
    ID3D11DeviceContext_PSSetShaderResources(d3d11_if->context, 0, 1, &srv);
    video_cb(RETRO_HW_FRAME_BUFFER_VALID, width, height, 0);
}

static struct retro_hw_render_interface_d3d12 *d3d12_if;
/* the frontend's temporal upscaler, NULL without one: the renderer then
 * draws as it always has (pgraph/d3d11/motion.c) */
static const struct retro_hw_render_upscaler_interface *d3d12_upscaler;

/* The version 2 interface where the frontend has it: it reads the
 * renderer's texture itself, at a fence value, and says when it is done.
 * Version 1's copies every frame. */
static const struct retro_hw_render_context_negotiation_interface_d3d12
    d3d12_negotiation = {
    .interface_type = RETRO_HW_RENDER_CONTEXT_NEGOTIATION_INTERFACE_D3D12,
    .interface_version =
        RETRO_HW_RENDER_CONTEXT_NEGOTIATION_INTERFACE_D3D12_VERSION,
    .max_render_interface_version = RETRO_HW_RENDER_INTERFACE_D3D12_VERSION_2,
};

/* The renderer's slots the frontend may be reading (libretro_shared.h):
 * one a sync index, where it has several and says itself when it is done
 * with an index; else the last one handed over, and those before it until
 * a signal put on the frontend's queue behind the frame that followed. */
static struct {
    int epoch;                 /* of the renderer's start they are of */
    int by_index[32];          /* slot + 1 */
    int current;               /* slot + 1 */
    struct {
        int slot;              /* slot + 1 */
        UINT64 value;
    } leaving[XEMU_FRAME_SLOTS_MAX];
    ID3D12Fence *done;
    UINT64 value;
} d3d12_held;

static void d3d12_give_back(int *slot)
{
    if (*slot) {
        retro_atomic_fetch_or_int(&xemu_libretro_d3d12.returned,
                                  1 << (*slot - 1));
        *slot = 0;
    }
}

/* all: the frontend has let go of everything */
static void d3d12_collect(bool all)
{
    int epoch = retro_atomic_load_acquire_int(&xemu_libretro_d3d12.epoch);
    UINT64 done = d3d12_held.done
                      ? ID3D12Fence_GetCompletedValue(d3d12_held.done) : 0;
    unsigned i;

    if (epoch != d3d12_held.epoch) {
        /* another start's: its slots are the renderer's already */
        memset(d3d12_held.by_index, 0, sizeof(d3d12_held.by_index));
        memset(d3d12_held.leaving, 0, sizeof(d3d12_held.leaving));
        d3d12_held.current = 0;
        d3d12_held.epoch = epoch;
    }
    for (i = 0; i < XEMU_FRAME_SLOTS_MAX; i++) {
        if (all || done >= d3d12_held.leaving[i].value) {
            d3d12_give_back(&d3d12_held.leaving[i].slot);
        }
    }
    if (all) {
        d3d12_give_back(&d3d12_held.current);
        for (i = 0; i < G_N_ELEMENTS(d3d12_held.by_index); i++) {
            d3d12_give_back(&d3d12_held.by_index[i]);
        }
    }
}

static void d3d12_context_reset(void)
{
    struct retro_hw_render_interface *iface = NULL;

    d3d12_if = NULL;
    if (!environ_cb(RETRO_ENVIRONMENT_GET_HW_RENDER_INTERFACE, &iface) ||
        !iface || iface->interface_type != RETRO_HW_RENDER_INTERFACE_D3D12) {
        LRLOG_ERROR("[xemu] Failed to get the Direct3D 12 HW render interface\n");
        return;
    }
    d3d12_if = (struct retro_hw_render_interface_d3d12 *)iface;
    d3d12_upscaler = NULL;
    if (!environ_cb(RETRO_ENVIRONMENT_GET_HW_RENDER_UPSCALER_INTERFACE,
                    &d3d12_upscaler) ||
        (d3d12_upscaler && d3d12_upscaler->interface_version !=
                               RETRO_HW_RENDER_UPSCALER_INTERFACE_VERSION)) {
        d3d12_upscaler = NULL;
    }
    /* the renderer draws on the frontend's device, with a queue of its
     * own: the device is free-threaded and one per adapter */
    if (!xemu_libretro_d3d12.adapter && d3d12_if->device) {
        ID3D12Device_AddRef(d3d12_if->device);
        xemu_libretro_d3d12.adapter = d3d12_if->device;
    }
    if (!d3d12_held.done && d3d12_if->device) {
        static const GUID iid_fence = {
            0x0a753dcf, 0xc4d8, 0x4b91,
            { 0xad, 0xf6, 0xbe, 0x5a, 0x60, 0xd9, 0x5a, 0x76 }
        };

        if (FAILED(ID3D12Device_CreateFence(d3d12_if->device, 0,
                                            D3D12_FENCE_FLAG_NONE, &iid_fence,
                                            (void **)&d3d12_held.done))) {
            d3d12_held.done = NULL;
        }
    }
    static bool renderer_contexts_made = false;
    if (!renderer_contexts_made) {
        nv2a_context_init();
        renderer_contexts_made = true;
    }
    retro_atomic_store_relaxed_int(&xemu_libretro_d3d12.active, 1);
    context_ready = true;
}

/* The renderer's newest frame, handed over as the texture it is, on the
 * frontend's own device. The frontend's queue waits for the renderer's
 * fence, on the GPU's timeline; nothing is copied and no thread waits,
 * but where the frontend has not come round to a frame of three back
 * (wait_sync_index). */
static void d3d12_present_video(void)
{
    static bool shown;
    static unsigned width = 640, height = 480;
    ID3D12Fence *fence = (ID3D12Fence *)xemu_libretro_d3d12.fence;
    const XemuD3D11Frame *f;
    int latest = 0, *index_slot = NULL;
    struct retro_hw_upscaler_request request;
    static struct retro_hw_upscaler_inputs inputs;
    bool upscale = d3d12_upscaler && d3d12_upscaler->get_request(
                                         d3d12_upscaler->handle, &request);

    /* the renderer draws motion vectors from its next frame on, or stops */
    if (upscale) {
        retro_atomic_store_relaxed_int(
            &xemu_libretro_d3d12.render_dims,
            (int)(((request.render_width & 0xffff) << 16) |
                  (request.render_height & 0xffff)));
        retro_atomic_store_relaxed_int(&xemu_libretro_d3d12.lod_bias8,
                                       (int)(request.mip_bias * 256.0f));
    }
    retro_atomic_store_relaxed_int(&xemu_libretro_d3d12.upscale, upscale);
    nv2a_trigger_display_render();
    d3d12_collect(false);
    if (d3d12_if && fence && d3d12_held.done &&
        retro_atomic_load_relaxed_int(&xemu_libretro_d3d12.latest)) {
        if (d3d12_if->interface_version >=
            RETRO_HW_RENDER_INTERFACE_D3D12_VERSION_2) {
            unsigned mask = d3d12_if->get_sync_index_mask(d3d12_if->handle);

            if (mask & (mask - 1)) {
                index_slot = &d3d12_held.by_index[
                    d3d12_if->get_sync_index(d3d12_if->handle) & 31];
                d3d12_if->wait_sync_index(d3d12_if->handle);
                d3d12_give_back(index_slot);
            }
        }
        /* the front's own from here on */
        latest = retro_atomic_exchange_int(&xemu_libretro_d3d12.latest, 0);
    }
    if (!latest) {
        static unsigned waited;

        /* once, where a black picture has no other word in the log: the
         * renderer has handed no frame over, or the device is gone */
        if (!shown && d3d12_if && ++waited == 600) {
            HRESULT gone = ID3D12Device_GetDeviceRemovedReason(d3d12_if->device);

            LRLOG_ERROR("[xemu] Direct3D 12: no frame from the renderer in 600 presents (fence %s, device removed reason 0x%08lx)\n",
                        fence ? "there" : "none",
                        (unsigned long)gone);
        }
        video_cb(NULL, width, height, 0);
        return;
    }
    f = &xemu_libretro_d3d12.frames[latest & 7];
    if (!shown) {
        LRLOG_INFO("[xemu] Direct3D 12: first frame handed over, %ux%u, interface version %u, required state 0x%x, upscaler %s, device removed reason 0x%08lx\n",
                   f->width, f->height, d3d12_if->interface_version,
                   (unsigned)d3d12_if->required_state,
                   upscale ? "on" : "off",
                   (unsigned long)ID3D12Device_GetDeviceRemovedReason(
                       d3d12_if->device));
    }
    shown = true;
    width = f->width;
    height = f->height;
    if (upscale && f->inputs) {
        memset(&inputs, 0, sizeof(inputs));
        inputs.flags = f->inputs == 2 ? RETRO_HW_UPSCALER_RESET : 0;
        inputs.motion_vectors.image = (uint64_t)(uintptr_t)f->motion;
        inputs.motion_vectors.format = DXGI_FORMAT_R16G16_FLOAT;
        inputs.motion_vectors.state = X12_REST_READ;
        inputs.motion_vectors.width = f->width;
        inputs.motion_vectors.height = f->height;
        inputs.depth.image = (uint64_t)(uintptr_t)f->depth;
        inputs.depth.format = f->depth_format;
        inputs.depth.state = X12_REST_DEPTH;
        inputs.depth.width = f->width;
        inputs.depth.height = f->height;
        inputs.jitter_x = f->jitter_x;
        inputs.jitter_y = f->jitter_y;
        inputs.mv_scale_x = inputs.mv_scale_y = 1.0f;
        d3d12_upscaler->set_inputs(d3d12_upscaler->handle, &inputs);
    }
    if (d3d12_if->interface_version >=
        RETRO_HW_RENDER_INTERFACE_D3D12_VERSION_2) {
        d3d12_if->set_texture_fenced(d3d12_if->handle,
                                     (ID3D12Resource *)f->shared,
                                     DXGI_FORMAT_B8G8R8A8_UNORM, fence,
                                     f->complete);
    } else {
        ID3D12CommandQueue_Wait(d3d12_if->queue, fence, f->complete);
        d3d12_if->set_texture(d3d12_if->handle, (ID3D12Resource *)f->shared,
                              DXGI_FORMAT_B8G8R8A8_UNORM);
    }
    video_cb(RETRO_HW_FRAME_BUFFER_VALID, width, height, 0);
    if (index_slot) {
        *index_slot = (latest & 7) + 1;
        return;
    }
    if (d3d12_held.current) {
        /* everything that reads the frame before this one was submitted
         * by the time video_cb returned, a repeat of it included */
        unsigned i;

        for (i = 0; i < XEMU_FRAME_SLOTS_MAX - 1 &&
                    d3d12_held.leaving[i].slot; i++) {
        }
        ID3D12CommandQueue_Signal(d3d12_if->queue, d3d12_held.done,
                                  ++d3d12_held.value);
        d3d12_held.leaving[i].slot = d3d12_held.current;
        d3d12_held.leaving[i].value = d3d12_held.value;
    }
    d3d12_held.current = (latest & 7) + 1;
}
#endif

#ifdef _WIN32
/* --- Direct3D 9 ------------------------------------------------------------
 * The renderer's device is its own; the frontend's is touched here alone,
 * on the frontend's thread and under its lock, to hand a frame over: as a
 * texture both devices share where both are Direct3D9Ex, as memory where
 * they are not. */
static struct retro_hw_render_interface_d3d9 *d3d9_if;
static struct {
    void *shared;
    unsigned serial;
    IDirect3DTexture9 *tex;
} d3d9_open[XEMU_D3D11_FRAME_SLOTS];

static void d3d9_close_frames(void)
{
    for (int i = 0; i < XEMU_D3D11_FRAME_SLOTS; i++) {
        if (d3d9_open[i].tex) {
            IDirect3DTexture9_Release(d3d9_open[i].tex);
        }
        memset(&d3d9_open[i], 0, sizeof(d3d9_open[i]));
    }
}

/* The Direct3D 9 renderer over again, on a new device of its own: the
 * old one was lost, and with it every surface, texture and buffer on the
 * GPU. What the guest has in memory is drawn from again. */
static void d3d9_restart_renderer(void)
{
    LRLOG_INFO("[xemu] Direct3D 9: the device was lost, the renderer starts over\n");
    retro_atomic_store_relaxed_int(&xemu_libretro_d3d9.lost, 0);
    retro_atomic_store_relaxed_int(&xemu_libretro_d3d9.latest, 0);
    lr_cmd_arg = CONFIG_DISPLAY_RENDERER_NULL;
    if (lr_command(LR_CMD_RENDERER)) {
        lr_cmd_arg = CONFIG_DISPLAY_RENDERER_DIRECT3D9;
        if (!lr_command(LR_CMD_RENDERER)) {
            LRLOG_ERROR("[xemu] Direct3D 9: the renderer did not start over after its device was lost\n");
        }
    }
}

static void d3d9_context_reset(void)
{
    static const GUID iid_ex = {
        0xb18b10ce, 0x2649, 0x405a,
        { 0x87, 0x0f, 0x95, 0xf7, 0x77, 0xd4, 0x31, 0x3a }
    };
    const struct retro_hw_render_interface *iface = NULL;
    D3DDEVICE_CREATION_PARAMETERS cp;
    IUnknown *ex = NULL;

    d3d9_if = NULL;
    if (!environ_cb(RETRO_ENVIRONMENT_GET_HW_RENDER_INTERFACE, &iface) ||
        !iface || iface->interface_type != RETRO_HW_RENDER_INTERFACE_D3D9) {
        LRLOG_ERROR("[xemu] No Direct3D 9 interface from the frontend\n");
        return;
    }
    d3d9_if = (struct retro_hw_render_interface_d3d9 *)iface;
    d3d9_if->lock_context(d3d9_if->handle);
    if (!xemu_libretro_d3d9.adapter && d3d9_if->device &&
        SUCCEEDED(IDirect3DDevice9_GetCreationParameters(d3d9_if->device,
                                                         &cp))) {
        xemu_libretro_d3d9.adapter = (void *)(uintptr_t)(cp.AdapterOrdinal + 1);
    }
    if (d3d9_if->device &&
        SUCCEEDED(IDirect3DDevice9_QueryInterface(d3d9_if->device, &iid_ex,
                                                  (void **)&ex))) {
        IUnknown_Release(ex);
    } else {
        retro_atomic_store_relaxed_int(&xemu_libretro_d3d9.cpu_frames, 1);
    }
    d3d9_if->unlock_context(d3d9_if->handle);
    retro_atomic_store_relaxed_int(&xemu_libretro_d3d9.active, 1);
    context_ready = true;
}

static void d3d9_present_video(void)
{
    static int last_serial;
    XemuD3D11Frame f;
    unsigned slot;
    int latest, tries = 0;

    if (emu_initialized && d3d9_if &&
        retro_atomic_load_relaxed_int(&xemu_libretro_d3d9.lost) == 2) {
        /* the renderer's own device went, and one can be made again */
        d3d9_if->lock_context(d3d9_if->handle);
        d3d9_close_frames();
        d3d9_if->unlock_context(d3d9_if->handle);
        d3d9_restart_renderer();
    }
    nv2a_trigger_display_render();
    do {
        latest = retro_atomic_load_acquire_int(&xemu_libretro_d3d9.latest);
        if (!latest || !d3d9_if) {
            video_cb(NULL, 640, 480, 0);
            return;
        }
        slot = (unsigned)latest & 3;
        f = xemu_libretro_d3d9.frames[slot];
    } while (retro_atomic_load_acquire_int(&xemu_libretro_d3d9.latest) !=
                 latest && ++tries < 4);
    if (retro_atomic_load_relaxed_int(&xemu_libretro_d3d9.cpu_frames) ||
        !f.shared) {
        if (!f.pixels || latest == last_serial) {
            video_cb(NULL, f.width, f.height, 0);
        } else {
            video_cb(f.pixels, f.width, f.height, (size_t)f.width * 4);
        }
        last_serial = latest;
        return;
    }
    last_serial = latest;
    d3d9_if->lock_context(d3d9_if->handle);
    if (d3d9_open[slot].shared != f.shared ||
        d3d9_open[slot].serial != f.serial || !d3d9_open[slot].tex) {
        HANDLE h = (HANDLE)f.shared;

        if (d3d9_open[slot].tex) {
            IDirect3DTexture9_Release(d3d9_open[slot].tex);
        }
        memset(&d3d9_open[slot], 0, sizeof(d3d9_open[slot]));
        if (FAILED(IDirect3DDevice9_CreateTexture(
                d3d9_if->device, f.width, f.height, 1, D3DUSAGE_RENDERTARGET,
                D3DFMT_A8R8G8B8, D3DPOOL_DEFAULT, &d3d9_open[slot].tex,
                &h))) {
            /* not shared after all: memory from the next frame on */
            d3d9_open[slot].tex = NULL;
            retro_atomic_store_relaxed_int(&xemu_libretro_d3d9.cpu_frames, 1);
            d3d9_if->unlock_context(d3d9_if->handle);
            video_cb(NULL, f.width, f.height, 0);
            return;
        }
        d3d9_open[slot].shared = f.shared;
        d3d9_open[slot].serial = f.serial;
    }
    retro_atomic_store_relaxed_int(&xemu_libretro_d3d9.held, (int)slot + 1);
    d3d9_if->set_texture(d3d9_if->handle, d3d9_open[slot].tex);
    d3d9_if->unlock_context(d3d9_if->handle);
    video_cb(RETRO_HW_FRAME_BUFFER_VALID, f.width, f.height, 0);
}
#endif

/* the frontend's temporal upscaler on Vulkan, NULL without one: the
 * renderer then draws as it always has (pgraph/vk/libretro_shared.h) */
static const struct retro_hw_render_upscaler_interface *vk_upscaler;
static int vk_upscale_room; /* the surface scale the renderer started for */

/* What the frontend's upscaler asks of the next frame, for the renderer.
 * True when the renderer has to start over for it: the upscaler came or
 * went (every stage and pipeline is another), it asks another texture LOD
 * bias (every sampler is), or a render size past what the renderer set
 * its buffers up for. */
static bool vk_upscaler_poll(void)
{
    struct retro_hw_upscaler_request request;
    /* (not on a GPU without independent blending, which the motion
     * vectors' target needs: the renderer draws as it always has) */
    bool on = vk_upscaler && xemu_libretro_vk.features.independentBlend &&
              vk_upscaler->get_request(vk_upscaler->handle, &request);
    int bias = 0, room = 0;
    bool changed;

    if (on) {
        /* in quarters: a window being resized does not start it over */
        bias = (int)(request.mip_bias * 4.0f +
                     (request.mip_bias < 0.0f ? -0.5f : 0.5f)) * 64;
        room = MIN(((int)request.render_height + 240) / 480, 8);
        retro_atomic_store_relaxed_int(
            &xemu_libretro_vk_render_dims,
            (int)(((request.render_width & 0xffff) << 16) |
                  (request.render_height & 0xffff)));
        retro_atomic_store_relaxed_int(
            &xemu_libretro_vk_render_max,
            (int)(((request.max_render_width & 0xffff) << 16) |
                  (request.max_render_height & 0xffff)));
    }
    changed = on != (retro_atomic_load_relaxed_int(
                         &xemu_libretro_vk_upscale) != 0) ||
              bias != retro_atomic_load_relaxed_int(
                          &xemu_libretro_vk_lod_bias8) ||
              room > vk_upscale_room;
    if (changed) {
        retro_atomic_store_relaxed_int(&xemu_libretro_vk_upscale, on);
        retro_atomic_store_relaxed_int(&xemu_libretro_vk_lod_bias8, bias);
        vk_upscale_room = room;
    }
    return changed;
}

#ifdef HAVE_METAL
/* --- Metal -----------------------------------------------------------------
 * The renderer draws on the frontend's device and command queue, where work
 * runs in the order it is committed. A frame is the renderer's own texture;
 * the frontend has one a sync index, and each goes back once it has
 * committed what it does with it. */
static struct retro_hw_render_interface_metal *metal_if;
static struct {
    int epoch;        /* of the renderer's start they are of */
    int by_index[32]; /* slot + 1 */
} metal_held;

static id metal_send(id o, const char *what)
{
    return ((id (*)(id, SEL))(void *)objc_msgSend)(o, sel_registerName(what));
}

static void metal_give_back(int *slot)
{
    if (*slot) {
        retro_atomic_fetch_or_int(&xemu_libretro_metal.returned,
                                  1 << (*slot - 1));
        *slot = 0;
    }
}

static void metal_context_reset(void)
{
    struct retro_hw_render_interface *iface = NULL;
    void *had = xemu_libretro_metal.queue;
    static bool renderer_contexts_made = false;

    metal_if = NULL;
    if (!environ_cb(RETRO_ENVIRONMENT_GET_HW_RENDER_INTERFACE, &iface) ||
        !iface || iface->interface_type != RETRO_HW_RENDER_INTERFACE_METAL) {
        LRLOG_ERROR("[xemu] Failed to get the Metal HW render interface\n");
        return;
    }
    metal_if = (struct retro_hw_render_interface_metal *)iface;
    if (had != metal_if->command_queue ||
        xemu_libretro_metal.adapter != metal_if->device) {
        if (had && emu_initialized) {
            /* the frontend's video came back on another device or queue */
            LRLOG_INFO("[xemu] Metal: another device or queue, the renderer starts over\n");
            lr_cmd_arg = CONFIG_DISPLAY_RENDERER_NULL;
            if (!lr_command(LR_CMD_RENDERER)) {
                LRLOG_ERROR("[xemu] Metal: the renderer did not let go of the old device\n");
                metal_if = NULL;
                return;
            }
        }
        if (had) {
            metal_send(xemu_libretro_metal.queue, "release");
            metal_send(xemu_libretro_metal.adapter, "release");
        }
        xemu_libretro_metal.adapter = metal_send(metal_if->device, "retain");
        xemu_libretro_metal.queue = metal_send(metal_if->command_queue,
                                               "retain");
        if (had && emu_initialized) {
            lr_cmd_arg = CONFIG_DISPLAY_RENDERER_METAL;
            if (!lr_command(LR_CMD_RENDERER)) {
                LRLOG_ERROR("[xemu] Metal: the renderer did not start over\n");
            }
        }
    }
    if (!renderer_contexts_made) {
        nv2a_context_init();
        renderer_contexts_made = true;
    }
    retro_atomic_store_relaxed_int(&xemu_libretro_metal.active, 1);
    context_ready = true;
}

static void metal_context_destroy(void)
{
    unsigned i;

    /* it has committed all it was going to of the renderer's */
    if (retro_atomic_load_acquire_int(&xemu_libretro_metal.epoch) ==
        metal_held.epoch) {
        for (i = 0; i < G_N_ELEMENTS(metal_held.by_index); i++) {
            metal_give_back(&metal_held.by_index[i]);
        }
    }
    memset(metal_held.by_index, 0, sizeof(metal_held.by_index));
    metal_if = NULL;
}

static void metal_present_video(void)
{
    static bool shown;
    static unsigned width = 640, height = 480;
    const XemuD3D11Frame *f;
    int latest = 0, epoch, *slot = NULL;

    nv2a_trigger_display_render();
    epoch = retro_atomic_load_acquire_int(&xemu_libretro_metal.epoch);
    if (epoch != metal_held.epoch) {
        /* another start's: its slots are the renderer's already */
        memset(metal_held.by_index, 0, sizeof(metal_held.by_index));
        metal_held.epoch = epoch;
    }
    if (metal_if) {
        /* the front's own from here on */
        latest = retro_atomic_exchange_int(&xemu_libretro_metal.latest, 0);
    }
    if (!latest) {
        static unsigned waited;

        if (!shown && metal_if && ++waited == 600) {
            LRLOG_ERROR("[xemu] Metal: no frame from the renderer in 600 presents\n");
        }
        video_cb(NULL, width, height, 0);
        return;
    }
    slot = &metal_held.by_index[
        metal_if->get_sync_index(metal_if->handle) & 31];
    if (*slot) {
        metal_if->wait_sync_index(metal_if->handle);
        metal_give_back(slot);
    }
    f = &xemu_libretro_metal.frames[latest & 7];
    width = f->width;
    height = f->height;
    if (!shown) {
        LRLOG_INFO("[xemu] Metal: first frame handed over, %ux%u\n", width,
                   height);
        shown = true;
    }
    metal_if->set_texture(metal_if->handle, f->shared);
    video_cb(RETRO_HW_FRAME_BUFFER_VALID, width, height, 0);
    *slot = (latest & 7) + 1;
}
#endif

static void context_reset(void)
{
#ifdef HAVE_METAL
    if (use_metal) {
        metal_context_reset();
        return;
    }
#endif
#ifdef _WIN32
    if (use_d3d9) {
        d3d9_context_reset();
        return;
    }
    if (use_d3d12) {
        d3d12_context_reset();
        return;
    }
    if (use_d3d11) {
        d3d11_context_reset();
        return;
    }
#endif
    if (!use_vulkan) {
#ifdef _WIN32
        if (!xemu_gl_load((rglgen_proc_address_t)hw_render.get_proc_address)) {
            LRLOG_ERROR("[xemu] Failed to resolve OpenGL entry points\n");
            return;
        }
#endif
        LRLOG_INFO("[xemu] OpenGL context ready, creating blit resources\n");
        create_blit_resources();

        libretro_gl_prepare();
        /* Early renderer context setup changes the current context. Restore
         * the frontend's context, whose VAO and FBO names are not shared. */
        GloCurrent gl;
        glo_current_save(&gl);
        nv2a_context_init();
        glo_current_restore(&gl);
    } else {
        if (environ_cb) {
            struct retro_hw_render_interface *iface = NULL;
            if (environ_cb(RETRO_ENVIRONMENT_GET_HW_RENDER_INTERFACE, &iface) && iface &&
                iface->interface_type == RETRO_HW_RENDER_INTERFACE_VULKAN) {
                vulkan_if = (struct retro_hw_render_interface_vulkan *)iface;
                LRLOG_INFO("[xemu] Got Vulkan HW render interface (version %u, device=%p)\n",
                           vulkan_if->interface_version, (void*)vulkan_if->device);
            } else {
                LRLOG_ERROR("[xemu] Failed to get Vulkan HW render interface\n");
                vulkan_if = NULL;
            }
        }

        /* Never start a private-device renderer behind a frontend that ignored
         * negotiation. Its cross-device display path cannot provide the owned,
         * GPU-ordered handoff required by retro_run. */
        if (!vulkan_if || !xemu_libretro_vk.active ||
            vulkan_if->device != xemu_libretro_vk.device ||
            vulkan_if->gpu != xemu_libretro_vk.gpu ||
            vulkan_if->instance != xemu_libretro_vk.instance) {
            LRLOG_ERROR("[xemu] Vulkan requires the negotiated frontend device; use glcore if negotiation is unavailable\n");
            context_ready = false;
            return;
        }

        /* The renderers' contexts are made once: they are the machine's,
         * and it outlives the content and RetroArch's context */
        static bool renderer_contexts_made = false;
        libretro_gl_set_standalone_mode();
        if (!renderer_contexts_made) {
            nv2a_context_init();
            renderer_contexts_made = true;
        }
        /* the frontend's upscaler, and whether it takes the frames: the
         * renderer starts for it or without */
        vk_upscaler = NULL;
        if (!environ_cb(RETRO_ENVIRONMENT_GET_HW_RENDER_UPSCALER_INTERFACE,
                        &vk_upscaler) ||
            (vk_upscaler && vk_upscaler->interface_version !=
                                RETRO_HW_RENDER_UPSCALER_INTERFACE_VERSION)) {
            vk_upscaler = NULL;
        }
        vk_upscale_room = 0;
        vk_upscaler_poll();
        /* the renderer may start now (pgraph_vk_init checks it) */
        retro_atomic_store_relaxed_int(&xemu_libretro_vk_context_ready, 1);

        /* After a context_destroy took the renderer off the old device:
         * back onto this one (no renderer yet at the first reset) */
        if (xemu_libretro_vk.active && vk_renderer_parked) {
            lr_cmd_arg = CONFIG_DISPLAY_RENDERER_VULKAN;
            if (!lr_command(LR_CMD_RENDERER)) {
                LRLOG_ERROR("[xemu] Vulkan: the renderer did not start on the new device\n");
            }
            vk_renderer_parked = false;
        }
    }

    context_ready = true;
}

/* The Vulkan renderer taken off the device shared with the frontend, before
 * the frontend destroys it: its objects are destroyed while the device still
 * exists, and nothing of it runs on a device that is gone */
static void vk_park_renderer(void)
{
    /* A rejected context never started the machine or its command channel. */
    if (!emu_initialized || !xemu_libretro_vk.active || vk_renderer_parked) {
        return;
    }
    lr_cmd_arg = CONFIG_DISPLAY_RENDERER_NULL;
    if (lr_command(LR_CMD_RENDERER)) {
        vk_renderer_parked = true;
    } else if (emu_initialized) {
        LRLOG_ERROR("[xemu] Vulkan: the renderer did not leave the device\n");
    }
}

static void context_destroy(void)
{
    context_ready = false;

#ifdef HAVE_METAL
    if (use_metal) {
        metal_context_destroy();
        return;
    }
#endif
#ifdef _WIN32
    if (use_d3d9) {
        /* the frontend's device goes, and what was opened on it */
        if (d3d9_if) {
            d3d9_if->lock_context(d3d9_if->handle);
            d3d9_if->set_texture(d3d9_if->handle, NULL);
            d3d9_close_frames();
            d3d9_if->unlock_context(d3d9_if->handle);
        }
        d3d9_if = NULL;
        return;
    }
    if (use_d3d12) {
        /* nothing of the frontend's is kept but the device, which stays;
         * it has drawn what it was going to of the renderer's */
        d3d12_collect(true);
        d3d12_if = NULL;
        d3d12_upscaler = NULL;
        retro_atomic_store_relaxed_int(&xemu_libretro_d3d12.upscale, 0);
        return;
    }
    if (use_d3d11) {
        /* the frontend's device goes; the renderer's own stays */
        d3d11_close_frames();
        d3d11_if = NULL;
        return;
    }
#endif
    if (use_vulkan) {
        vk_park_renderer();
        vk_upscaler = NULL;
        xemu_libretro_vk.active = false;
        retro_atomic_store_relaxed_int(&xemu_libretro_vk_context_ready, 0);
    }

    if (!use_vulkan) {
        destroy_blit_resources();
    }

    vulkan_if = NULL;
}

/* ========================================================================= */
/* Core option helpers                                                       */
/* ========================================================================= */

static void get_option_string(const char *key, char *buf, size_t buf_sz)
{
    struct retro_variable var = { key, NULL };
    if (environ_cb && environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value) {
        snprintf(buf, buf_sz, "%s", var.value);
    }
}

/* The Aspect Ratio option: 4:3 and 16:9 say it outright, auto works it out
 * (wants_widescreen) */
static int opt_aspect = 0; /* 0 auto, 1 4:3, 2 16:9 */

/* The running title's ID and the dashboard's video settings, as the guest
 * has them now: read on the emulation thread, which holds the BQL the
 * guest's memory and the EEPROM device need (poll_guest_title) */
static retro_atomic_int_t guest_title_id;
static unsigned opt_doa3_fps;
static bool opt_doa3_expansion_auto = true;
static bool opt_doa3_fast_io = true;
static bool opt_ngb_fast_io = true;
static bool opt_ngb_expansion_auto = true;
static int ngb_expansion_visible = -1;
static int ngb_fast_io_visible = -1;
static int doa3_fast_io_visible = -1;
static retro_atomic_int_t active_memory_mb;
static int doa3_expansion_visible = -1;
static int doa3_patch_visible = -1;
/* Ninja Gaiden Black (USA): Patch Manager > Unlocked FPS, as DOA3's. */
static unsigned opt_ngb_fps;
static int ngb_patch_visible = -1;
static retro_atomic_int_t ngb_supported;
static retro_atomic_int_t doa3_supported, doa3_reset_pending;
/* Owned by the BQL frame runner, including state load and shutdown. */
static CPUBreakpoint doa3_checkpoint;
static CPUState *doa3_checkpoint_cpu;
static bool doa3_clock_recover;

static unsigned libretro_doa3_requested_fps(void)
{
    if (retro_atomic_load_acquire_int(&doa3_supported)) {
        return opt_doa3_fps;
    }
    return retro_atomic_load_acquire_int(&ngb_supported) ? opt_ngb_fps : 0;
}

/* BQL-owned host node only; no guest plan or mapping survives a CPU slice. */
static void libretro_doa3_cancel_checkpoint(void)
{
    if (doa3_checkpoint.flags) {
        g_assert(doa3_checkpoint_cpu);
        cpu_breakpoint_remove_by_ref(doa3_checkpoint_cpu, &doa3_checkpoint);
    }
    doa3_checkpoint_cpu = NULL;
}

static void invalidate_doa3_patch(void)
{
    libretro_doa3_cancel_checkpoint();
    xemu_doa3_fps_invalidate();
    retro_atomic_store_release_int(&doa3_supported, 0);
}

static void update_doa3_patch_visibility(void)
{
    bool visible = retro_atomic_load_acquire_int(&doa3_supported) != 0;
    if (doa3_fast_io_visible != (int)visible) {
        struct retro_core_option_display display = {"xemu_doa3_fast_io", visible};
        environ_cb(RETRO_ENVIRONMENT_SET_CORE_OPTIONS_DISPLAY, &display);
        doa3_fast_io_visible = visible;
    }
    bool expansion = visible && opt_memory_mb == 128 &&
                     retro_atomic_load_acquire_int(&active_memory_mb) == 128;
    if (doa3_expansion_visible != (int)expansion) {
        struct retro_core_option_display display = {"xemu_doa3_expansion_ram", expansion};
        environ_cb(RETRO_ENVIRONMENT_SET_CORE_OPTIONS_DISPLAY, &display);
        doa3_expansion_visible = expansion;
    }
    if (doa3_patch_visible != (int)visible) {
        struct retro_core_option_display display = {"xemu_doa3_unlocked_fps", visible};
        environ_cb(RETRO_ENVIRONMENT_SET_CORE_OPTIONS_DISPLAY, &display);
        doa3_patch_visible = visible;
    }
    visible = retro_atomic_load_acquire_int(&ngb_supported) != 0;
    bool ngb_expansion=visible&&opt_memory_mb==128&&
        retro_atomic_load_acquire_int(&active_memory_mb)==128;
    if(ngb_expansion_visible!=(int)ngb_expansion) {
        struct retro_core_option_display display={"xemu_ngb_expansion_ram",ngb_expansion};
        environ_cb(RETRO_ENVIRONMENT_SET_CORE_OPTIONS_DISPLAY,&display);
        ngb_expansion_visible=ngb_expansion;
    }
    if (ngb_fast_io_visible != (int)visible) {
        struct retro_core_option_display display = {"xemu_ngb_fast_io", visible};
        environ_cb(RETRO_ENVIRONMENT_SET_CORE_OPTIONS_DISPLAY, &display);
        ngb_fast_io_visible = visible;
    }
    if (ngb_patch_visible != (int)visible) {
        struct retro_core_option_display display = {"xemu_ngb_unlocked_fps", visible};
        environ_cb(RETRO_ENVIRONMENT_SET_CORE_OPTIONS_DISPLAY, &display);
        ngb_patch_visible = visible;
    }
}

static retro_atomic_int_t guest_video_flags;

/* The EEPROM's video settings (user section, 0x94), and their Widescreen
 * bit */
#define EEPROM_VIDEO_FLAGS 0x94
#define EEPROM_VIDEO_WIDESCREEN 0x00010000
#define EEPROM_VIDEO_LETTERBOX 0x00100000
/* The user section the video flags are in, and its checksum */
#define EEPROM_USER_CHECKSUM 0x60
#define EEPROM_USER_SECTION 0x64
#define EEPROM_USER_SECTION_LEN 0x5C

/* System Aspect Ratio: what the dashboard's video settings say to the game,
 * set in the emulated EEPROM at each start - 0 as the EEPROM has it, 1 4:3,
 * 2 16:9, 3 letterbox - so that it no longer takes the dashboard to change
 * (NNshi). In memory only: the EEPROM file keeps the dashboard's. */
static int opt_video_aspect = 2;

/* The EEPROM's checksum over a section (eeprom_generation.c) */
static uint32_t eeprom_checksum(const uint8_t *data, size_t len)
{
    uint32_t high = 0, low = 0;
    for (size_t i = 0; i < len / 4; i++) {
        uint32_t val = ldl_le_p(data + i * 4);
        uint64_t sum = ((uint64_t)high << 32) | low;
        high = (sum + val) >> 32;
        low += val;
    }
    return ~(high + low);
}

static void apply_video_aspect(void)
{
    if (opt_video_aspect == 0) {
        return;
    }
    uint8_t user[EEPROM_USER_SECTION_LEN];
    if (!smbus_storage_peek(EEPROM_USER_SECTION, user, sizeof(user))) {
        return;
    }
    uint32_t *flags = (uint32_t *)(user + EEPROM_VIDEO_FLAGS - EEPROM_USER_SECTION);
    uint32_t value = le32_to_cpu(*flags) & ~(EEPROM_VIDEO_WIDESCREEN | EEPROM_VIDEO_LETTERBOX);
    if (opt_video_aspect == 2) {
        value |= EEPROM_VIDEO_WIDESCREEN;
    } else if (opt_video_aspect == 3) {
        value |= EEPROM_VIDEO_LETTERBOX;
    }
    *flags = cpu_to_le32(value);
    uint32_t sum = cpu_to_le32(eeprom_checksum(user, sizeof(user)));
    smbus_storage_poke(EEPROM_USER_SECTION, user, sizeof(user));
    smbus_storage_poke(EEPROM_USER_CHECKSUM, &sum, sizeof(sum));
    LRLOG_INFO("[xemu] System Aspect Ratio: the EEPROM's video settings set to %08X\n", value);
}

static void poll_guest_title(void)
{
    uint32_t flags = 0, title_id = 0;

    if (!xemu_get_xbe_title_id(&title_id)) {
        title_id = 0;
    }
    bool supported = title_id == 0x54430001 && xemu_doa3_fps_supported();
    retro_atomic_store_relaxed_int(&guest_title_id, (int)title_id);
    nv2a_set_title_id(title_id);
    /* (games tested with it: Dead or Alive 3) */
    nv2a_set_draw_ahead(opt_draw_ahead < 0 ? title_id == 0x54430001 :
                                             opt_draw_ahead);
    retro_atomic_store_release_int(&doa3_supported, supported);
    retro_atomic_store_release_int(&ngb_supported,
                                   title_id == 0x5443000d && xemu_ngb_fps_supported());
    if (smbus_storage_peek(EEPROM_VIDEO_FLAGS, &flags, sizeof(flags))) {
        retro_atomic_store_relaxed_int(&guest_video_flags, (int)(le32_to_cpu(flags)));
    }
}

static int compare_title_id(const void *a, const void *b)
{
    const uint32_t x = *(const uint32_t *)a, y = *(const uint32_t *)b;
    return x < y ? -1 : x > y;
}

static bool title_renders_widescreen(uint32_t title_id)
{
    return bsearch(&title_id, libretro_widescreen_titles,
                   ARRAY_SIZE(libretro_widescreen_titles),
                   sizeof(libretro_widescreen_titles[0]),
                   compare_title_id) != NULL;
}

/* Auto: 16:9 with Widescreen on in the dashboard's video settings and a
 * title that renders 16:9 then - one on the list, or one that sets the AV
 * pack's aspect line (acpi_xbox.c), which few do - and 4:3 for the rest
 * and on a Chihiro (NNshi) */
static bool wants_widescreen(void)
{
    if (opt_aspect != 0) {
        return opt_aspect == 2;
    }
    if (emu_started_chihiro ||
        !((uint32_t)retro_atomic_load_relaxed_int(&guest_video_flags) & EEPROM_VIDEO_WIDESCREEN)) {
        return false;
    }
    return title_renders_widescreen((uint32_t)retro_atomic_load_relaxed_int(&guest_title_id)) ||
           xemu_get_widescreen();
}

/* RetroArch is told whenever the aspect changes, as standalone's display
 * follows the title */
static void update_aspect(void)
{
    static int last = -1;
    const int widescreen = wants_widescreen() ? 1 : 0;

    /* What Auto goes by, whenever the title or the settings change */
    static uint32_t last_title = UINT32_MAX, last_flags = UINT32_MAX;
    const uint32_t title = (uint32_t)retro_atomic_load_relaxed_int(&guest_title_id);
    const uint32_t flags = (uint32_t)retro_atomic_load_relaxed_int(&guest_video_flags);
    if (title != last_title || flags != last_flags) {
        last_title = title;
        last_flags = flags;
        LRLOG_INFO("[xemu] Title ID %08X (%s), dashboard video settings "
                   "%08X (Widescreen %s)\n", title,
                   title_renders_widescreen(title) ? "on the 16:9 list"
                                                   : "not on the 16:9 list",
                   flags, flags & EEPROM_VIDEO_WIDESCREEN ? "on" : "off");
    }

    /* What the title writes to the aspect line, whenever it changes: 5 is
     * widescreen, and a log then says why a title stayed at 4:3 */
    static int last_gpio = -1;
    const int gpio = retro_atomic_load_relaxed_int(&xemu_aspect_gpio_value);
    if (gpio != last_gpio) {
        last_gpio = gpio;
        LRLOG_INFO("[xemu] Aspect line (PM GPIO 0x16) written: %d\n", gpio);
    }

    if (widescreen == last) {
        return;
    }
    last = widescreen;

    struct retro_game_geometry geometry = {
        .base_width = 640,
        .base_height = 480,
        .max_width = declared_max_width,
        .max_height = declared_max_height,
        .aspect_ratio = widescreen ? 16.0f / 9.0f : 4.0f / 3.0f,
    };
    environ_cb(RETRO_ENVIRONMENT_SET_GEOMETRY, &geometry);
    LRLOG_INFO("[xemu] Aspect ratio %s\n", widescreen ? "16:9" : "4:3");
}

static void update_variables(void)
{
    struct retro_variable var;

    update_gl_prepared_shader_option();
    update_vk_prepared_vertex_option();

    get_option_string("xemu_bootrom_path", opt_bootrom_path, sizeof(opt_bootrom_path));
    get_option_string("xemu_bios_path", opt_bios_path, sizeof(opt_bios_path));
    get_option_string("xemu_hdd_path", opt_hdd_path, sizeof(opt_hdd_path));
    get_option_string("xemu_eeprom_path", opt_eeprom_path, sizeof(opt_eeprom_path));

    opt_doa3_expansion_auto = true;
    var.key = "xemu_doa3_expansion_ram";
    var.value = NULL;
    if (environ_cb && environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value) {
        opt_doa3_expansion_auto = !strcmp(var.value, "auto");
    }
    opt_doa3_fast_io = true;
    var.key = "xemu_doa3_fast_io";
    var.value = NULL;
    if (environ_cb && environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value) {
        opt_doa3_fast_io = !strcmp(var.value, "enabled");
    }

    opt_doa3_fps = 0;
    var.key = "xemu_doa3_unlocked_fps";
    var.value = NULL;
    if (environ_cb && environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value) {
        if (!strcmp(var.value, "60"))
            opt_doa3_fps = 60;
        else if (!strcmp(var.value, "90"))
            opt_doa3_fps = 90;
        else if (!strcmp(var.value, "120"))
            opt_doa3_fps = 120;
    }

    opt_ngb_expansion_auto = true;
    var.key="xemu_ngb_expansion_ram";var.value=NULL;
    if(environ_cb&&environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE,&var)&&var.value)
        opt_ngb_expansion_auto=!strcmp(var.value,"auto");

    opt_ngb_fast_io = true;
    var.key = "xemu_ngb_fast_io";
    var.value = NULL;
    if (environ_cb && environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value) {
        opt_ngb_fast_io = !strcmp(var.value, "enabled");
    }

    opt_ngb_fps = 0;
    var.key = "xemu_ngb_unlocked_fps";
    var.value = NULL;
    if (environ_cb && environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value) {
        if (!strcmp(var.value, "90"))
            opt_ngb_fps = 90;
        else if (!strcmp(var.value, "120"))
            opt_ngb_fps = 120;
    }

    var.key = "xemu_renderer";
    var.value = NULL;
    if (environ_cb && environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value) {
        opt_renderer_auto = !strcmp(var.value, "auto");
        opt_renderer_d3d12 = !strcmp(var.value, "d3d12");
        opt_renderer_d3d9 = !strcmp(var.value, "d3d9");
        opt_renderer_metal = !strcmp(var.value, "metal");
        opt_renderer_d3d11 = opt_renderer_d3d12 || opt_renderer_d3d9 ||
                             opt_renderer_metal ||
                             !strcmp(var.value, "d3d11");
        opt_renderer_vulkan = !opt_renderer_d3d11 &&
                              strcmp(var.value, "opengl") != 0;
    }

    var.key = "xemu_aspect_ratio";
    var.value = NULL;
    if (environ_cb && environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value) {
        opt_aspect = !strcmp(var.value, "4:3") ? 1 : !strcmp(var.value, "16:9") ? 2 : 0;
    }

    var.key = "xemu_hdd_trim";
    var.value = NULL;
    opt_hdd_trim = environ_cb && environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value &&
                   !strcmp(var.value, "enabled");

    var.key = "xemu_video_aspect";
    var.value = NULL;
    if (environ_cb && environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value) {
        opt_video_aspect = !strcmp(var.value, "4:3") ? 1 : !strcmp(var.value, "16:9") ? 2 :
                           !strcmp(var.value, "letterbox") ? 3 : 0;
    }

    var.key = "xemu_memory";
    var.value = NULL;
    if (environ_cb && environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value) {
        opt_memory_mb = atoi(var.value);
    }

    var.key = "xemu_skip_boot_anim";
    var.value = NULL;
    if (environ_cb && environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value) {
        opt_skip_boot_anim = !strcmp(var.value, "enabled");
    }

    var.key = "xemu_skip_redundant_state";
    var.value = NULL;
    xemu_d3d8_state_filter = environ_cb &&
        environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value &&
        !strcmp(var.value, "enabled");

    var.key = "xemu_runtime_disc_checks";
    var.value = NULL;
    xemu_xbe_runtime_enabled = !(environ_cb &&
        environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value &&
        !strcmp(var.value, "disabled"));

    var.key = "xemu_network_backend";
    var.value = NULL;
    if (environ_cb && environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value) {
        if (!strcmp(var.value, "nat")) opt_network_backend = 1;
        else                           opt_network_backend = 0;
    }

    var.key = "xemu_hard_fpu";
    var.value = NULL;
    if (environ_cb && environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value) {
        opt_hard_fpu = !strcmp(var.value, "enabled");
    }

    /* Internal Resolution Scale (Restart): taken when the content starts
     * only. A scale above the one the frontend was told at the start made it
     * rebuild its video context, which the core crashed in, and declaring the
     * highest scale for everyone costs video memory nobody uses (NNshi). */
    var.key = "xemu_surface_scale";
    var.value = NULL;
    if (!emu_initialized && environ_cb && environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value) {
        opt_surface_scale = atoi(var.value);
        if (opt_surface_scale < 1) opt_surface_scale = 1;
        if (opt_surface_scale > 10) opt_surface_scale = 10;
    }

    /* Texture caches use these settings for the lifetime of the machine. */
    if (!emu_initialized) {
        var.key = "xemu_high_resolution_depth_textures";
        var.value = NULL;
        nv2a_set_high_resolution_depth_textures(environ_cb &&
            environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value &&
            !strcmp(var.value, "enabled"));
        var.key = "xemu_force_texture_lod0";
        var.value = NULL;
        nv2a_set_force_texture_lod0(environ_cb &&
            environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value &&
            !strcmp(var.value, "enabled"));
        var.key = "xemu_force_quality_filtering";
        var.value = NULL;
        nv2a_set_force_quality_filtering(environ_cb &&
            environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value &&
            !strcmp(var.value, "enabled"));
    }

    var.key = "xemu_use_dsp";
    var.value = NULL;
    if (environ_cb && environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value) {
        opt_use_dsp = !strcmp(var.value, "enabled");
    }

    var.key = "xemu_avpack";
    var.value = NULL;
    if (environ_cb && environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value) {
        if (!strcmp(var.value, "hdtv"))           opt_avpack = CONFIG_SYS_AVPACK_HDTV;
        else if (!strcmp(var.value, "composite")) opt_avpack = CONFIG_SYS_AVPACK_COMPOSITE;
        else if (!strcmp(var.value, "svideo"))    opt_avpack = CONFIG_SYS_AVPACK_SVIDEO;
        else if (!strcmp(var.value, "scart"))     opt_avpack = CONFIG_SYS_AVPACK_SCART;
        else if (!strcmp(var.value, "vga"))       opt_avpack = CONFIG_SYS_AVPACK_VGA;
    }

    var.key = "xemu_cpu_boost";
    var.value = NULL;
    if (environ_cb && environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value) {
        opt_cpu_boost = !strcmp(var.value, "enabled");
    }

#if XD_AVAILABLE
    /* CPU Core (Restart): read before the machine is made, as its RAM is
     * allocated for the core chosen */
    var.key = "xemu_cpu_core";
    var.value = NULL;
    if (environ_cb && environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value) {
        xd_request(!strcmp(var.value, "direct"));
    }
#endif

    var.key = "xemu_chihiro_freeplay";
    var.value = NULL;
    if (environ_cb && environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value) {
        opt_chihiro_freeplay = !strcmp(var.value, "enabled");
    }

    var.key = "xemu_vk_fast_paths";
    var.value = NULL;
    if (environ_cb && environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value) {
        opt_vk_gpl = !strcmp(var.value, "all") || !strcmp(var.value, "no_dyn");
        opt_vk_dynamic = !strcmp(var.value, "all") || !strcmp(var.value, "no_gpl");
    }

    var.key = "xemu_chihiro_gun_aim";
    var.value = NULL;
    if (environ_cb && environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value) {
        libretro_chihiro_aim_stick = !strcmp(var.value, "stick");
    }

    var.key = "xemu_chihiro_crosshair";
    var.value = NULL;
    if (environ_cb && environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value) {
        libretro_chihiro_crosshair = strcmp(var.value, "disabled") != 0;
    }

    var.key = "xemu_chihiro_ffb";
    var.value = NULL;
    if (environ_cb && environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value) {
        opt_chihiro_ffb = atoi(var.value);
    }
    /* read by retro_run's rumble (libretro-chihiro.c), so it applies at once */
    g_config.chihiro.settings.force_feedback = opt_chihiro_ffb > 0;
    g_config.chihiro.settings.ffb_strength = opt_chihiro_ffb;

    var.key = "xemu_draw_ahead";
    var.value = NULL;
    if (environ_cb && environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value) {
        opt_draw_ahead = !strcmp(var.value, "enabled") ? 1 :
                         !strcmp(var.value, "disabled") ? 0 : -1;
    }

    var.key = "xemu_smooth_first_play";
    var.value = NULL;
    if (environ_cb && environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value) {
        opt_smooth_first_play = !strcmp(var.value, "enabled");
    }

    var.key = "xemu_dsp_jit";
    var.value = NULL;
    if (environ_cb && environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value) {
        opt_dsp_jit = !strcmp(var.value, "enabled");
    }

    var.key = "xemu_hrtf";
    var.value = NULL;
    if (environ_cb && environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value) {
        opt_hrtf = !strcmp(var.value, "enabled");
    }

    var.key = "xemu_vp_workers";
    var.value = NULL;
    if (environ_cb && environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value) {
        opt_vp_workers = atoi(var.value);
    }

    /* Controls: per player, read by the input and rumble code
     * (libretro-stubs.c) as they run */
    {
        for (unsigned p = 0; p < 2; p++) {
            char key[32];
            snprintf(key, sizeof(key), "xemu_rumble_p%u", p + 1);
            var.key = key;
            var.value = NULL;
            if (environ_cb && environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value) {
                libretro_rumble_enabled[p] = strcmp(var.value, "disabled") != 0;
            }
            snprintf(key, sizeof(key), "xemu_deadzone_p%u", p + 1);
            var.key = key;
            var.value = NULL;
            if (environ_cb && environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value) {
                libretro_deadzone_percent[p] = MIN(MAX(atoi(var.value), 0), 30);
            }
        }
    }

    var.key = "xemu_gp_surround";
    var.value = NULL;
    opt_gp_surround = environ_cb && environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) &&
                      var.value && !strcmp(var.value, "enabled");

    var.key = "xemu_audio_source";
    var.value = NULL;
    if (environ_cb && environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value) {
        if (!strcmp(var.value, "ac97_analog"))
            opt_audio_source = MCPX_AUDIO_AC97_ANALOG;
        else if (!strcmp(var.value, "ac97_pcm"))
            opt_audio_source = MCPX_AUDIO_AC97_PCM;
        else
            opt_audio_source = MCPX_AUDIO_APU;
    }
    libretro_audio_request_aci(opt_audio_source);

    var.key = "xemu_audio_volume";
    var.value = NULL;
    if (environ_cb && environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value) {
        opt_audio_volume = atoi(var.value);
        if (opt_audio_volume < 0) opt_audio_volume = 0;
        if (opt_audio_volume > 100) opt_audio_volume = 100;
    }
    libretro_audio_set_volume(opt_audio_volume / 100.0f);

    LRLOG_INFO("[xemu] Options: memory=%dMB, scale=%d, avpack=%d, cache=%d, volume=%d%%, network=%s\n",
               opt_memory_mb, opt_surface_scale,
               opt_avpack, opt_cache_shaders, opt_audio_volume,
               opt_network_backend == 1 ? "nat" : "disabled");

    /* Apply runtime-safe options */
    if (emu_initialized) {
        g_config.audio.volume_limit = opt_audio_volume / 100.0f;
        g_config.audio.use_dsp = opt_use_dsp;
        g_config.audio.use_dsp_jit = opt_dsp_jit;
        g_config.audio.hrtf = opt_hrtf;
    }
}

/* ========================================================================= */
/* QEMU init helpers                                                         */
/* ========================================================================= */

static void populate_config(const char *dvd_path)
{
    latch_gl_prepared_shader_option();
    latch_vk_prepared_vertex_option();
    LRLOG_INFO("[xemu] Populating g_config from core options\n");

    /* Set file paths in g_config */
    xemu_settings_set_string(&g_config.sys.files.bootrom_path, opt_bootrom_path);
    if (opt_bios_path[0]) {
        xemu_settings_set_string(&g_config.sys.files.flashrom_path, opt_bios_path);
    }
    if (opt_hdd_path[0]) {
        xemu_settings_set_string(&g_config.sys.files.hdd_path, opt_hdd_path);
    }
    if (opt_eeprom_path[0]) {
        xemu_settings_set_string(&g_config.sys.files.eeprom_path, opt_eeprom_path);
    }

    /* Chihiro files live in system/parallel-xbox/Chihiro/. The media board flash and
     * the EEPROMs are found next to the BIOS by their MAME names; only the
     * optional network firmware needs its own path. */
    if (system_dir[0]) {
        char path[sizeof(system_dir) + 64];
        snprintf(path, sizeof(path), "%s/parallel-xbox/Chihiro/chihiro_xbox_bios.bin",
                 system_dir);
        xemu_settings_set_string(&g_config.chihiro.roms.bios_path, path);
        snprintf(path, sizeof(path), "%s/parallel-xbox/Chihiro/ver1305.bin", system_dir);
        if (g_file_test(path, G_FILE_TEST_IS_REGULAR)) {
            xemu_settings_set_string(&g_config.chihiro.roms.net_firmware_path,
                                     path);
        }
    }
    /* The Chihiro settings the machine reads, at config_spec.yml's defaults:
     * g_config starts zeroed in the core (no xemu.toml), which leaves its
     * strings NULL - the snapshot store setup takes strlen of one at a
     * Chihiro boot - and some enums off their default (DIMM size 128 MB
     * rather than auto). */
    {
        const char **paths[] = {
            &g_config.chihiro.roms.mediaboard_path,
            &g_config.chihiro.roms.ic10_path,
            &g_config.chihiro.roms.ic11_path,
            &g_config.chihiro.roms.pc20_path,
            &g_config.chihiro.roms.snapshot_store_path,
            &g_config.chihiro.roms.net_firmware_path,
            &g_config.chihiro.link.host,
            &g_config.chihiro.card_reader.hw210.slot1,
            &g_config.chihiro.card_reader.hw210.slot2,
            &g_config.chihiro.card_reader.hw210.gundam,
            &g_config.chihiro.card_reader.crp1231.mt1,
            &g_config.chihiro.card_reader.crp1231.mt2,
            &g_config.chihiro.card_reader.card1_path,
            &g_config.chihiro.card_reader.card2_path,
        };
        for (size_t i = 0; i < G_N_ELEMENTS(paths); i++) {
            if (!*paths[i]) {
                xemu_settings_set_string(paths[i], "");
            }
        }
        g_config.chihiro.settings.dimm_size = CONFIG_CHIHIRO_SETTINGS_DIMM_SIZE_AUTO;
        g_config.chihiro.settings.freeplay = opt_chihiro_freeplay;
        g_config.chihiro.settings.force_feedback = opt_chihiro_ffb > 0;
        g_config.chihiro.settings.ffb_strength = opt_chihiro_ffb;
        g_config.chihiro.settings.region = CONFIG_CHIHIRO_SETTINGS_REGION_EX;
        g_config.chihiro.card_reader.enable = true;
        g_config.chihiro.link.cabinets = 2;
        g_config.chihiro.link.cabinet = 1;
        g_config.chihiro.link.port = 9100;
    }

    /* also when empty: a load without content after one with it */
    xemu_settings_set_string(&g_config.sys.files.dvd_path, dvd_path ? dvd_path : "");
    /* Xbox or Chihiro and the image, decided for this content (an Xbox disc
     * image boots an Xbox, any other image - a .bin netboot image - a
     * Chihiro; retro_load_game has refused the other machine's content) */
    libretro_chihiro_mode_reset();

    /* Set renderer */
    if (use_metal) {
        g_config.display.renderer = CONFIG_DISPLAY_RENDERER_METAL;
    } else if (use_d3d9) {
        g_config.display.renderer = CONFIG_DISPLAY_RENDERER_DIRECT3D9;
    } else if (use_d3d12) {
        g_config.display.renderer = CONFIG_DISPLAY_RENDERER_DIRECT3D12;
    } else if (use_d3d11) {
        g_config.display.renderer = CONFIG_DISPLAY_RENDERER_DIRECT3D11;
    } else if (use_vulkan) {
        g_config.display.renderer = CONFIG_DISPLAY_RENDERER_VULKAN;
    } else {
        g_config.display.renderer = CONFIG_DISPLAY_RENDERER_OPENGL;
    }

    /* Set memory (mem_limit is an int: 0=64MB, 1=128MB) */
    g_config.sys.mem_limit = (opt_memory_mb == 128) ? 1 : 0;

    /* Critical defaults for libretro mode */
    g_config.general.show_welcome = false;
    g_config.audio.volume_limit = opt_audio_volume / 100.0f;
    g_config.perf.cache_shaders = opt_cache_shaders;

    /* Set other options */
    g_config.general.skip_boot_anim = opt_skip_boot_anim;
    g_config.perf.hard_fpu = opt_hard_fpu;
    g_config.perf.native_sse = opt_cpu_boost;
    g_config.perf.shader_seeding = opt_smooth_first_play;
    /* Real hardware speed paces the machine itself, which in the core is
     * the frontend's job. */
    g_config.perf.real_hw_speed = false;
    g_config.audio.use_dsp = opt_use_dsp;
    g_config.audio.use_dsp_jit = opt_dsp_jit;
    g_config.audio.hrtf = opt_hrtf;
    g_config.audio.vp.num_workers = opt_vp_workers;
    g_config.display.quality.surface_scale = opt_surface_scale;
    g_config.sys.avpack = opt_avpack;

    /* Set network configuration */
    g_config.net.enable = (opt_network_backend == 1);
    if (opt_network_backend == 1) {
        g_config.net.backend = CONFIG_NET_BACKEND_NAT;
    }

    LRLOG_INFO("[xemu] Config populated: bootrom=%s, bios=%s, hdd=%s, dvd=%s\n",
               g_config.sys.files.bootrom_path ? g_config.sys.files.bootrom_path : "(null)",
               g_config.sys.files.flashrom_path ? g_config.sys.files.flashrom_path : "(null)",
               g_config.sys.files.hdd_path ? g_config.sys.files.hdd_path : "(null)",
               g_config.sys.files.dvd_path ? g_config.sys.files.dvd_path : "(null)");
}

/* ========================================================================= */
/* The emulator thread                                                       */
/* ========================================================================= */

/*
 * The frontend's thread runs the machine itself: it is QEMU's main loop and
 * the guest CPU (accel/tcg/tcg-accel-ops-libretro.c). retro_run runs one
 * frame of guest time on it - 1001/60 ms, the frame rate the core declares -
 * with nothing handed to another thread and nothing waited for. Guest time
 * passes only in such a frame: the guest stops between two retro_runs, so
 * the frontend's pacing, menu, pause, fast-forward and slow motion are the
 * guest's. The sound engine's frames are guest time (apu.c), so every video
 * frame has exactly its samples.
 *
 * The machine is built once in a process (see retro_init), on the thread
 * that first runs content, and QEMU keeps that thread's state (the vCPU's
 * TCG context, the main loop's AioContext, RCU): the frontend calls the core
 * from the one thread. Between commands the thread does not hold the BQL.
 */

/* The option/patch owner supplies the requested rate: these are what the
 * frontend took and what the machine runs at. */
static retro_atomic_int_t lr_accepted_fps, lr_effective_fps, lr_guest_candidate_fps;
static retro_atomic_int_t lr_cadence_epoch;
static unsigned lr_frame_grid_fps, lr_guest_grid_fps;
static bool lr_frame_rebase;
static int64_t lr_vblank_next_vt;
static int32_t lr_vblank_rem;
unsigned libretro_doa3_accepted_fps(void)
{
    return (unsigned)retro_atomic_load_acquire_int(&lr_accepted_fps);
}
unsigned libretro_doa3_effective_fps(void)
{
    return (unsigned)retro_atomic_load_acquire_int(&lr_effective_fps);
}
void libretro_doa3_invalidate_cadence(void)
{
    retro_atomic_fetch_add_int(&lr_cadence_epoch, 1);
}
int64_t libretro_guest_vblank_interval_ns(void)
{
    unsigned fps = libretro_doa3_effective_fps();
    return fps ? lr_cadence(fps).ns9 / 9 : 16666666LL;
}

#define LR_FRAME_NS_NUM 50050000LL /* 1001/60 s = 50050000/3 ns */
#define LR_FRAME_NS_DEN 3
/* How long before the frame's end its vblank comes: the time the guest's
 * vblank interrupt takes to flip the frame it has drawn, so that retro_run
 * hands over that frame and not the one before (lr_run_frame) */
#define LR_VBLANK_LEAD_NS 1000000LL


/* the frame clock, on the emulator thread */
static QEMUTimer *lr_frame_timer;
static int64_t lr_frame_end_vt; /* QEMU_CLOCK_VIRTUAL end of the last frame */
/* where the frame loop next has something to do (the vblank, then the
 * frame's end): a waiting guest's time moves on no further */
static int64_t lr_next_stop_vt;
static int32_t lr_frame_rem; /* ninths of a nanosecond */
static int lr_title_poll;
/* Where the 800/801 cadence of a frame's samples is (lr_audio_frames_this_run) */
static int32_t lr_audio_rem; /* fifteenths of a sample */

/* The frame grid and the samples' cadence go with a state: a load puts the
 * frame loop where it was at the save, a frame's end. Without it, Run-Ahead
 * (a load each frame, after hidden runs) found the grid a frame further on
 * than the clock it had loaded, and the next run played two frames' worth
 * of the guest's time; and its hidden runs moved the cadence on. States
 * from before it load with the grid and cadence as the session has them,
 * as before. */
typedef struct LRFrameState {
    int64_t end_vt;
    int32_t frame_rem;
    int32_t audio_rem;
    uint32_t run_fps, guest_fps;
    int32_t frame_rem9, audio_rem15, vblank_rem9;
    int64_t vblank_next_vt;
    bool cadence_loaded; /* decoder bookkeeping, never serialized */
} LRFrameState;
static LRFrameState lr_frame_state;

static int lr_frame_pre_save(void *opaque)
{
    lr_frame_state.end_vt = lr_frame_end_vt;
    lr_frame_state.frame_rem = lr_frame_rem / 3;
    lr_frame_state.audio_rem = lr_audio_rem / 3;
    lr_frame_state.run_fps = lr_frame_grid_fps;
    lr_frame_state.guest_fps = lr_guest_grid_fps;
    lr_frame_state.frame_rem9 = lr_frame_rem;
    lr_frame_state.audio_rem15 = lr_audio_rem;
    lr_frame_state.vblank_rem9 = lr_vblank_rem;
    lr_frame_state.vblank_next_vt = lr_vblank_next_vt;
    return 0;
}

static int lr_frame_pre_load(void *opaque)
{
    LRFrameState *state = opaque;
    state->cadence_loaded = false;
    return 0;
}
static bool lr_frame_cadence_needed(void *opaque)
{
    LRFrameState *state = opaque;
    if (state->run_fps || state->guest_fps || state->frame_rem9 % 3 || state->audio_rem15 % 3)
        return true;
    if (state->end_vt && state->vblank_next_vt) {
        int32_t rem = state->frame_rem9;
        int64_t next = state->end_vt + lr_cadence_step_ns(0, &rem) - LR_VBLANK_LEAD_NS;
        if (next != state->vblank_next_vt || rem != state->vblank_rem9)
            return true;
    }
    return false;
}
static int lr_frame_cadence_post_load(void *opaque, int version_id)
{
    LRFrameState *state = opaque;
    (void)version_id;
    if (!lr_cadence_valid(state->run_fps) || !lr_cadence_valid(state->guest_fps) ||
        (version_id == 1 && state->guest_fps && state->guest_fps != state->run_fps) ||
        state->vblank_next_vt < 0 ||
        state->vblank_next_vt > INT64_MAX - 2 * LR_FRAME_NS_NUM || state->frame_rem9 < 0 ||
        state->frame_rem9 >= 9 || state->audio_rem15 < 0 || state->audio_rem15 >= 15 ||
        state->vblank_rem9 < 0 || state->vblank_rem9 >= 9)
        return -EINVAL;
    state->cadence_loaded = true;
    return 0;
}
static int lr_frame_post_load(void *opaque, int version_id)
{
    LRFrameState *state = opaque;
    (void)version_id;
    if (state->end_vt < 0 || state->end_vt > INT64_MAX - 2 * LR_FRAME_NS_NUM)
        return -EINVAL;
    if (state->cadence_loaded) {
        lr_frame_rem = state->frame_rem9;
        lr_audio_rem = state->audio_rem15;
        lr_frame_grid_fps = state->run_fps;
        lr_guest_grid_fps = state->guest_fps;
        lr_vblank_rem = state->vblank_rem9;
        lr_vblank_next_vt = state->vblank_next_vt;
    } else {
        if (state->frame_rem < 0 || state->frame_rem >= 3 || state->audio_rem < 0 ||
            state->audio_rem >= 5)
            return -EINVAL;
        lr_frame_rem = state->frame_rem * 3;
        lr_audio_rem = state->audio_rem * 3;
        lr_frame_grid_fps = lr_guest_grid_fps = 0;
        lr_vblank_rem = lr_frame_rem;
        lr_vblank_next_vt =
            state->end_vt
                ? state->end_vt + lr_cadence_step_ns(0, &lr_vblank_rem) - LR_VBLANK_LEAD_NS
                : 0;
    }
    doa3_clock_recover = !state->cadence_loaded;
    lr_frame_end_vt = state->end_vt;
    lr_frame_rebase = false;
    libretro_instruction_clock_set_fps(lr_guest_grid_fps);
    retro_atomic_store_release_int(&lr_effective_fps, (int)lr_guest_grid_fps);
    return 0;
}
static const VMStateDescription vmstate_lr_frame_cadence = {
    .name = "libretro-frame/cadence",
    .version_id = 2,
    .minimum_version_id = 1,
    .needed = lr_frame_cadence_needed,
    .post_load = lr_frame_cadence_post_load,
    .fields = (const VMStateField[]){
        VMSTATE_UINT32(run_fps, LRFrameState), VMSTATE_UINT32(guest_fps, LRFrameState),
        VMSTATE_INT32(frame_rem9, LRFrameState), VMSTATE_INT32(audio_rem15, LRFrameState),
        VMSTATE_INT32(vblank_rem9, LRFrameState), VMSTATE_INT64(vblank_next_vt, LRFrameState),
        VMSTATE_END_OF_LIST()}};

static const VMStateDescription vmstate_lr_frame = {
    .name = "libretro-frame",
    .version_id = 1,
    .minimum_version_id = 1,
    .pre_save = lr_frame_pre_save,
    .pre_load = lr_frame_pre_load,
    .post_load = lr_frame_post_load,
    .fields =
        (const VMStateField[]){VMSTATE_INT64(end_vt, LRFrameState),
                               VMSTATE_INT32(frame_rem, LRFrameState),
                               VMSTATE_INT32(audio_rem, LRFrameState), VMSTATE_END_OF_LIST()},
    .subsections = (const VMStateDescription *const[]){&vmstate_lr_frame_cadence, NULL},
};

static void lr_frame_timer_cb(void *opaque)
{
    /* the frame's end: being due wakes the loop, which sees it */
}

/* aio_notify of the main loop's context, from any thread: the guest leaves
 * its translated code so the loop sees the bottom half or timer */
static void lr_main_notify(void)
{
    if (first_cpu) {
        lr_vcpu_exit(first_cpu);
    }
}

/* Whether something the guest may be waiting for is under way on another
 * thread (the GPU) or due (a disk request's completion): then an idle guest
 * waits for it (lr_run_frame), rather than its time moving on to the next
 * deadline past it. Skipping on while the GPU
 * drew ran a game's frame out from under it: Ninja Gaiden Black, waiting
 * on its GPU in a heavy scene, saw its time race to the vblank while the
 * GPU worked, missed its frames and ran in slow motion, with each run
 * taking 1 ms (all its time skipped). */
static bool lr_devices_busy(void)
{
    /* a disk request's completion due (block/libretro-disk.c): it runs at
     * the frame loop's next pass, before the guest's time moves on; the
     * GPU with work the guest gave it */
    return lr_disk_pending > 0 || nv2a_libretro_guest_busy();
}

/* cpu-exec.c has verified a kernel idle loop or repeated device poll.
 * A store-free instruction run alone is not proof of waiting: it may be
 * useful computation. A proven wait moves time on to the next event
 * (a timer: the APU's frame, the frame's end) rather than being spent
 * instruction by instruction, and the slice ends so the event runs.
 * Unless something it may be waiting for is under way on another thread:
 * then it spins on, as the GPU or disk works meanwhile. On the vCPU
 * (emulator) thread, without the BQL. */
/* the guest left its slice waiting on a device (lr_quiet_exit): it is
 * parked, as a halted guest is, until the frame loop is woken */
static bool lr_quiet;
static unsigned lr_gpu_completed_at_slice;

void lr_quiet_exit(CPUState *cpu)
{
    int64_t deadline;

    if (lr_devices_busy() ||
        nv2a_libretro_guest_completed() != lr_gpu_completed_at_slice) {
        /* Pending work or a completion since this slice started invalidates
         * the idle sample. The guest must retry its poll before skipping.
         * The slice ends, and the frame loop waits as for a halted guest,
         * until the GPU parks or anything else wakes it, its time moving
         * on only by the GPU's time (lr_run_frame); then the guest looks
         * again. Spinning on through
         * the translated code instead cost the whole of the host's time
         * (the kernel's idle thread, 7.6 M block exits a second, for the
         * time the GPU drew the frame), and skipping its time on would
         * run the frame out from under the GPU. A guest waiting on its
         * own timer meanwhile waits at most until the GPU's next park. */
        lr_quiet = true;
    } else {
        /* nothing under way: on to the next timer, the thing a waiting
         * guest is most often waiting for (another thread's turn, a tick),
         * or the vblank if that comes first */
        int64_t now = qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL);
        deadline = qemu_clock_deadline_ns_all(QEMU_CLOCK_VIRTUAL,
                                              QEMU_TIMER_ATTR_ALL);
        /* not past the vblank, which is no timer: the frame loop raises
         * it when the guest's time reaches it */
        if (deadline < 0 || now + deadline > lr_next_stop_vt) {
            deadline = lr_next_stop_vt - now;
        }
        if (deadline > 0) {
            icount_skip_to(now + deadline);
        }
    }
    lr_vcpu_exit(cpu);
}

/* Host device completion cannot consume guest time. Dispatch completions
 * and due timers, then let the frame owner retry the guest or skip a
 * proven idle interval to a guest deadline. */
static void lr_wait_for_device(void)
{
    main_loop_wait(false);
}

/* Between two runs of lr_run_to_load(): what the GPU has of the game's is
 * waited for, once, not until it is done: what the GPU's thread asks of the
 * game's CPU the next run sees to. */
static void lr_wait_between_runs(void)
{
    bql_lock();
    /* the handshake of lr_idle_wait */
    retro_atomic_store_relaxed_int(&nv2a_libretro_waiter, 1);
    retro_atomic_thread_fence_seq_cst();
    if (lr_devices_busy()) {
        lr_wait_for_device();
    }
    retro_atomic_store_relaxed_int(&nv2a_libretro_waiter, 0);
    bql_unlock();
}

/* Recheck completion after a parked slice before advancing idle time. */
static void lr_idle_wait(CPUState *cpu, int64_t now, int64_t until)
{
    /* The guest idles: halted, or parked waiting on a device
     * (lr_quiet_exit), for this one wait */
    lr_quiet = false;
    /* the flag, a full fence, then the look at the GPU's thread: a
     * Dekker handshake with its park (pfifo.c pfifo_idle_wait) */
    retro_atomic_store_relaxed_int(&nv2a_libretro_waiter, 1);
    retro_atomic_thread_fence_seq_cst();
    if (lr_devices_busy()) {
        /* Wait for disk/GPU completion or an interrupt. Host wait duration
         * never advances the instruction clock. Useful guest work still
         * overlaps the GPU between waits. */
        lr_wait_for_device();
    } else if (!lr_vcpu_runnable(cpu)) {
        /* A halted guest waits for its timer. A runnable guest parked on
         * device work must retry its poll: completion may have raced its
         * slice exit. Skipping here can skip useful post-fence work. */
        cpu_clock_skip_to(now + until);
    }
    retro_atomic_store_relaxed_int(&nv2a_libretro_waiter, 0);
}

static void lr_finish_frame(void)
{
    /* The FIFO owner composes scanout after pending work. Both renderers
     * publish owned images with GPU ordering; present the latest available
     * image without waiting for this request to be acknowledged. */
    if (runstate_is_running()) {
        nv2a_libretro_frame_end();
    }
}

/* Keep the existing deadline and fractional phase. The new interval begins
 * after that already scheduled vblank, never at an arbitrary host observation. */
static void lr_doa3_publish_cadence(unsigned fps)
{
    libretro_instruction_clock_set_fps(fps);
    if (fps != lr_guest_grid_fps) {
        LRLOG_INFO("[xemu] Xbox vblank %.6g Hz after timing adoption (frontend %.6g Hz)\n",
                   lr_cadence_fps(fps), lr_cadence_fps(libretro_doa3_accepted_fps()));
        lr_guest_grid_fps = fps;
    }
    retro_atomic_store_release_int(&lr_effective_fps, (int)fps);
}

static unsigned lr_doa3_choose_guest(void)
{
    unsigned fps = (unsigned)retro_atomic_load_acquire_int(&lr_guest_candidate_fps);
    bool movie, native_scene, transition, timed_camera;
    unsigned ignored_delay;
    if (!fps || !retro_atomic_load_acquire_int(&doa3_supported)) return 0;
    if (!xemu_doa3_get_fmv_active(&movie) || movie ||
        !xemu_doa3_get_native_scene(&native_scene) || native_scene ||
        !xemu_doa3_get_round_transition(&transition) ||
        (transition && !xemu_doa3_plan_round_wait(fps, &ignored_delay))) return 0;
    if (fps == 90 && (!xemu_doa3_get_timed_camera(&timed_camera) || timed_camera)) return 0;
    return fps;
}

static void lr_doa3_prepare_checkpoint(CPUState *cpu)
{
    if (!retro_atomic_load_acquire_int(&doa3_supported)) {
        unsigned fps = 0;

        libretro_doa3_cancel_checkpoint();
        if (retro_atomic_load_acquire_int(&ngb_supported)) {
            /* The rate the frontend runs at, once it has taken it: the
             * game is brought to it here, between two slices, and the
             * console's vertical blank follows what the game is at. */
            fps = xemu_ngb_fps_adopt(
                (unsigned)retro_atomic_load_acquire_int(&lr_guest_candidate_fps));
        }
        lr_doa3_publish_cadence(fps);
        return;
    }
    if (doa3_clock_recover) {
        unsigned domain;
        if (xemu_doa3_classify_domain(&domain)) {
            /* Legacy saves lack a high-rate cadence phase. Reconstruct it at
             * load time before resuming the saved old-domain instruction. */
            unsigned old = domain > 60 ? domain : 0;
            if (old != lr_guest_grid_fps) {
                lr_guest_grid_fps = old;
                lr_vblank_rem = 0;
                lr_vblank_next_vt = qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL) +
                    lr_cadence_step_ns(old, &lr_vblank_rem) - LR_VBLANK_LEAD_NS;
            }
            doa3_clock_recover = false;
            lr_doa3_publish_cadence(old);
        }
    }
    unsigned desired = lr_doa3_choose_guest(), effective;
    XemuDoa3AdoptionStatus status = xemu_doa3_probe_adoption(desired, &effective);
    if (status == XEMU_DOA3_ADOPTION_REFUSED && desired)
        status = xemu_doa3_probe_adoption(0, &effective);
    if (status == XEMU_DOA3_ADOPTION_CLEAN) {
        libretro_doa3_cancel_checkpoint();
        lr_doa3_publish_cadence(effective);
    } else if (status == XEMU_DOA3_ADOPTION_DIRTY) {
        if (!doa3_checkpoint.flags) {
            doa3_checkpoint_cpu = cpu;
            cpu_breakpoint_insert_host(cpu, XEMU_DOA3_CHECKPOINT_PC, &doa3_checkpoint);
        }
    } else {
        /* No stores were made. Preserve the old coherent guest image/grid. */
        libretro_doa3_cancel_checkpoint();
    }
}

static void lr_doa3_consume_checkpoint(CPUState *cpu, int result)
{
    if (!doa3_checkpoint.flags || result != EXCP_INTERRUPT ||
        cpu->cc->get_pc(cpu) != doa3_checkpoint.pc) return;
    libretro_doa3_cancel_checkpoint();
    if (!xemu_doa3_checkpoint_valid()) return;
    unsigned desired = lr_doa3_choose_guest(), effective;
    bool adopted = xemu_doa3_adopt_transaction(desired, &effective);
    if (!adopted && desired) adopted = xemu_doa3_adopt_transaction(0, &effective);
    if (adopted) lr_doa3_publish_cadence(effective);
}

/* One frame of guest time, from the end of the last one on a grid of
 * exactly 1001/60 ms. Under the BQL. */
static void lr_run_frame(void)
{
    CPUState *cpu = first_cpu;
    QemuConsole *con = nv2a_get_vga_console();
    int64_t now, target;

    if (retro_atomic_load_acquire_int(&doa3_reset_pending)) {
        retro_atomic_store_relaxed_int(&doa3_reset_pending, 0);
        invalidate_doa3_patch();
        lr_frame_rebase = true;
        lr_vblank_next_vt = 0;
        lr_vblank_rem = 0;
    }
    if (!runstate_is_running()) {
        qemu_libretro_handle_requests();
        main_loop_wait(true);
        return;
    }

    /* The core initializes a fixed instruction clock: 1.977 ns per guest
     * instruction (accel/tcg/icount-common.c). Devices and bottom halves
     * do not consume instruction time. This frame owner advances proven
     * idle intervals to the next guest deadline. Host device wait duration
     * does not advance guest time. */
    qemu_libretro_handle_requests();
    xemu_xbe_runtime_frame(cpu);
    lr_doa3_prepare_checkpoint(cpu);
    unsigned guest_fps = libretro_doa3_effective_fps();
    unsigned run_fps = libretro_doa3_accepted_fps();
    now = qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL);
    if (lr_frame_rebase || lr_frame_grid_fps != run_fps) {
        lr_frame_end_vt = now;
        lr_frame_grid_fps = run_fps;
        lr_frame_rebase = false;
    }
    /* A first frame, or a clock that jumped (a state was loaded): the grid
     * starts here */
    if (!lr_frame_end_vt || now < lr_frame_end_vt - LR_FRAME_NS_NUM ||
        now > lr_frame_end_vt + 2 * LR_FRAME_NS_NUM) {
        lr_frame_end_vt = now;
        lr_frame_rem = 0;
    }
    lr_frame_end_vt += lr_cadence_step_ns(run_fps, &lr_frame_rem);
    target = lr_frame_end_vt;
    timer_mod_ns(lr_frame_timer, target);

    /* The vblank comes a little before the frame's end, LR_VBLANK_LEAD_NS
     * of the guest's time: the guest's vblank interrupt flips the frame it
     * drew in this run, and retro_run hands that frame over when the run is
     * done - the frame the game drew between two vblanks, shown at the
     * next one, as on the Xbox. (With the vblank at the start of the run,
     * retro_run showed the frame drawn in the run before: a frame of lag.)
     * The game's next frame starts at the vblank either way. */
    if (!lr_vblank_next_vt) {
        if (run_fps == guest_fps) {
            lr_vblank_next_vt = target - LR_VBLANK_LEAD_NS;
            lr_vblank_rem = lr_frame_rem;
        } else
            lr_vblank_next_vt =
                now + lr_cadence_step_ns(guest_fps, &lr_vblank_rem) - LR_VBLANK_LEAD_NS;
    }
    if (++lr_title_poll >= (run_fps ? (int)run_fps : 60)) {
        lr_title_poll = 0;
        poll_guest_title();
    }

    for (;;) {
        int64_t until, deadline;

        /* cleared before anything that may want the guest to leave the
         * translated code: what follows sets it again */
        retro_atomic_store_release_int(&cpu->exit_request, 0);
        retro_atomic_thread_fence_seq_cst();
        main_loop_wait(true);
        /* the guest's timers that are due: with icount the main loop
         * leaves them to the vCPU's loop, which this is */
        qemu_clock_run_timers(QEMU_CLOCK_VIRTUAL);
        qemu_libretro_handle_requests();
        if (!runstate_is_running()) {
            break;
        }
        now = qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL);
        if (now >= lr_vblank_next_vt) {
            lr_vblank_next_vt += lr_cadence_step_ns(guest_fps, &lr_vblank_rem);
            if (con) {
                graphic_hw_update(con);
            }
        }
        if (now >= target) {
            break;
        }
        /* the guest runs to the vblank, then to the frame's end */
        until = MIN(target, lr_vblank_next_vt) - now;
        deadline = qemu_clock_deadline_ns_all(QEMU_CLOCK_VIRTUAL,
                                              QEMU_TIMER_ATTR_ALL);
        if (deadline >= 0 && deadline < until) {
            until = deadline;
        }

        if ((lr_vcpu_runnable(cpu) && !lr_quiet) || cpu->stop ||
            !cpu_work_list_empty(cpu)) {
            /* the guest runs until its next timer is due: the slice stops
             * itself after the instructions that take it there */
            lr_next_stop_vt = now + until;
            lr_gpu_completed_at_slice = nv2a_libretro_guest_completed();
            int result = lr_vcpu_run_slice(cpu, until);
            lr_doa3_consume_checkpoint(cpu, result);
            guest_fps = libretro_doa3_effective_fps();
            continue;
        }

        lr_idle_wait(cpu, now, until);
    }

    lr_finish_frame();
}


/* Latched at content load: reset must not apply a menu change to a live
 * kernel allocation. All provider lends end before releasing its RAM owner. */
static bool doa3_expansion_latched;
static bool doa3_fast_io_latched;
static bool ngb_fast_io_latched;
static bool ngb_expansion_latched;
static bool doa3_expansion_lifecycle_ok = true;
bool lr_doa3_cache_requested(void)
{
    return doa3_fast_io_latched && doa3_expansion_latched &&
           lr_doa3_cache_backend_eligible();
}
static void lr_doa3_expansion_reset(void *opaque)
{
    if (lr_state_restoring()) return;
    /* Reset abandoned the continuation; release its RAW lease before media
     * draining and native upper-owner retirement. */
    xemu_doa3_file_cancel();
    xemu_doa3_ready_motion_cancel();
    DriveInfo *dvd = drive_get(IF_IDE, 0, 1);
    uint64_t ram = MACHINE(qdev_get_machine())->ram_size;
    bool requested = doa3_expansion_latched &&
                     ram == UINT64_C(0x08000000);
    bool enabled;
    uint32_t old_base = 0, old_bytes = 0;
    xemu_doa3_expansion_reservation(&old_base, &old_bytes);

    bdrv_drain_all_begin();
    doa3_expansion_lifecycle_ok = lr_doa3_cache_disable();
    if (!doa3_expansion_lifecycle_ok) {
        /* Never release a reservation beneath a provider which still lends it.
         * A failed retirement is an internal error, not permission to reuse RAM. */
        error_report("DOA3 expansion reset still has an outstanding I/O owner");
        vm_stop(RUN_STATE_INTERNAL_ERROR);
        bdrv_drain_all_end();
        return;
    }
    if(!xemu_ngb_ram_retire(false)) {
        error_report("NGB reset ownership could not be retired");
        doa3_expansion_lifecycle_ok=false;
        vm_stop(RUN_STATE_INTERNAL_ERROR);bdrv_drain_all_end();return;
    }
    if (!xemu_doa3_motion_begin_reset(old_base, old_bytes)) {
        error_report("DOA3 upper RAM reset ownership could not be retired");
        doa3_expansion_lifecycle_ok = false;
        vm_stop(RUN_STATE_INTERNAL_ERROR);
        bdrv_drain_all_end();
        return;
    }
    xemu_doa3_retain_reset();
    enabled = lr_doa3_cache_configure(requested) && requested;
    xemu_doa3_expansion_reset();
    xemu_doa3_fast_io_configure(doa3_fast_io_latched);
    xemu_ngb_fast_io_configure(ngb_fast_io_latched);
    xemu_doa3_motion_configure(enabled, ram,
        enabled && xemu_doa3_motion_disc_eligible(dvd ? blk_by_legacy_dinfo(dvd) : NULL));
    xemu_doa3_expansion_configure(enabled, ram);
    xemu_doa3_mm_watch(enabled && ram == UINT64_C(0x08000000) &&
                       (lr_doa3_cache_requested() || xemu_doa3_motion_requested()));
    xemu_doa3_expansion_set_publisher(lr_doa3_cache_register);
    xemu_doa3_expansion_set_reservation_required(
        enabled && lr_doa3_cache_requested());
    if(!xemu_ngb_ram_configure(ngb_expansion_latched,ram)) {
        error_report("NGB previous layout remains owned during configuration");
        doa3_expansion_lifecycle_ok=false;
        vm_stop(RUN_STATE_INTERNAL_ERROR);bdrv_drain_all_end();return;
    }
    xemu_xbe_runtime_disc(dvd ? blk_by_legacy_dinfo(dvd) : NULL);
    bdrv_drain_all_end();
}

static bool lr_start_machine(void)
{
    /* QEMU's machine is built once in a process and never taken down (see
     * retro_init). The first content builds it; each one after that gets
     * the machine the last one left stopped: its disc is put in the drive
     * and the console is reset and started again, as a power cycle with
     * another disc. */
    static bool machine_built = false;
    static char machine_image[4096]; /* the content the machine holds */
    doa3_expansion_latched = opt_doa3_expansion_auto && opt_memory_mb == 128;
    doa3_fast_io_latched = opt_doa3_fast_io;
    ngb_fast_io_latched = opt_ngb_fast_io;
    ngb_expansion_latched=opt_ngb_expansion_auto&&opt_memory_mb==128;
    if (!machine_built) {
        qemu_init();
        retro_atomic_store_release_int(&active_memory_mb,
                                       MACHINE(qdev_get_machine())->ram_size >> 20);
        /* no JSON description of every field at the end of each state:
         * nothing reads it, and Run-Ahead saves a state every frame */
        MACHINE(qdev_get_machine())->suppress_vmdesc = true;
        vmstate_register(NULL, 0, &vmstate_lr_frame, &lr_frame_state);

        /* Create XID USB gamepad devices for all 4 ports (BQL is held) */
        libretro_input_create_xid_devices();
        apply_video_aspect();
        lr_frame_timer = timer_new_ns(QEMU_CLOCK_VIRTUAL, lr_frame_timer_cb,
                                      NULL);
        aio_main_notify_hook = lr_main_notify;
        machine_built = true;
        qemu_register_reset(lr_doa3_expansion_reset, NULL);
        lr_doa3_expansion_reset(NULL);
        if (!doa3_expansion_lifecycle_ok) {
            bql_unlock();
            return false;
        }
        /* before the guest's first instruction (lr_run_frame runs it) */
        hdd_session_begin();
    } else {
        Error *err = NULL;

        bql_lock();
        /* A Chihiro has no disc drive: its game is in its media board's
         * memory, where another one is put (the same one stays as it is).
         * Asked before anything touches the DVD path, which the machine
         * type and the image are worked out from: the drive's disc change
         * clears it first, and failed on the Chihiro's missing drive, so
         * the switch took the machine for an Xbox and never ran (NNshi). */
        if (xemu_chihiro_mode()) {
            if (strcmp(opt_dvd_path, machine_image)) {
                chihiro_change_game();
                LRLOG_INFO("[xemu] Chihiro: the media board holds %s now\n", opt_dvd_path);
            }
        } else {
            xemu_libretro_change_disc(opt_dvd_path, &err);
            if (err) {
                LRLOG_ERROR("[xemu] Disc not loaded: %s\n", error_get_pretty(err));
                error_free(err);
            }
        }
        qemu_libretro_clear_shutdown_request();
        apply_video_aspect();
        qemu_system_reset(SHUTDOWN_CAUSE_HOST_QMP_SYSTEM_RESET);
        if (!doa3_expansion_lifecycle_ok) {
            bql_unlock();
            return false;
        }
        if (!runstate_check(RUN_STATE_PRELAUNCH)) {
            runstate_set(RUN_STATE_PRELAUNCH);
        }
        hdd_session_begin();
        vm_start();
        LRLOG_INFO("[xemu] The machine is reset and started with the new disc\n");
    }
    snprintf(machine_image, sizeof(machine_image), "%s", opt_dvd_path);

    doa3_clock_recover = false;
    lr_frame_end_vt = 0;
    lr_vblank_next_vt = 0;
    lr_vblank_rem = 0;
    lr_guest_grid_fps = 0;
    libretro_instruction_clock_set_fps(0);
    retro_atomic_store_release_int(&lr_effective_fps, 0);
    libretro_doa3_invalidate_cadence();
    lr_title_poll = 0;
    libretro_audio_discard();
    bql_unlock();
    return true;
}

static bool lr_state(bool save)
{
    Error *err = NULL;
    bool ok;

    if (save) {
        ok = lr_state_save(lr_state_buf, lr_state_len, &err);
    } else {
        ok = lr_state_load(lr_state_buf, lr_state_len, &lr_state_disk_newer,
                           &err);
        /* a state puts the samples it had queued back (the APU's
         * "mcpx-apu/output"); on a failed load the machine was reset, and
         * what was queued is another session's */
        if (!ok) {
            libretro_audio_discard();
            lr_frame_rebase = true;
            lr_vblank_next_vt = 0;
            lr_vblank_rem = 0;
            libretro_doa3_invalidate_cadence();
        }
    }
    if (!ok) {
        LRLOG_ERROR("[xemu] %s: %s\n", save ? "Saving the state" :
                    "Loading the state", err ? error_get_pretty(err) : "?");
        error_free(err);
    }
    return ok;
}

/* The content closes: the first step of upstream's qemu_cleanup(), the vCPU
 * stopped and every block device drained and flushed. Without it the guest
 * ran on after its content was closed and was cut off mid-write when
 * RetroArch exited, which left the HDD image's cache partitions broken
 * (NNshi: Panzer Dragoon Orta stuck loading, in standalone too with that
 * image). The machine stays built for the next content. */
static void lr_stop_machine(void)
{
    vm_shutdown();
    xemu_doa3_file_cancel();
    xemu_doa3_ready_motion_cancel();
    lr_disk_close_async_media();
    lr_dma_iov_cache_clear();
    lr_aiocb_cache_clear();
    ide_buffered_read_cache_clear();
    /* Async-media closure above retires every borrowed source view. */
    uint32_t old_base = 0, old_bytes = 0;
    xemu_doa3_expansion_reservation(&old_base, &old_bytes);
    if(!xemu_ngb_ram_retire(true))
        error_report("NGB unload retained an unresolved upper-memory owner");
    if (xemu_doa3_motion_unload(old_base, old_bytes) && lr_doa3_cache_configure(false)) {
        xemu_doa3_retain_reset();
        xemu_doa3_expansion_reset();
    } else {
        error_report("DOA3 expansion unload retained an outstanding I/O owner");
    }
    doa3_expansion_latched = false;
    doa3_fast_io_latched = false;
    ngb_fast_io_latched = false;
    ngb_expansion_latched=false;
    xemu_ngb_fast_io_configure(false);
    xemu_doa3_mm_watch(false);
    xemu_doa3_fast_io_configure(false);
    if (opt_hdd_trim && !xemu_chihiro_mode()) {
        hdd_trim();
    }
    hdd_session_end();
}

/* A command, on the frontend's thread. Building the machine and switching
 * the renderer make GL contexts of the renderer's current on it
 * (early_context_init): the frontend's goes back after. */
static bool lr_command(int cmd)
{
    GloCurrent gl;
    bool ok = true;

    /* QEMU's main loop and the vCPU read under RCU (the translation
     * blocks' hash table, the memory map): registered, as upstream's main
     * thread and vCPU threads (rr_cpu_thread_fn) are, so a grace
     * period waits for this thread and the vCPU is kicked out of the
     * translated code for it (lr_start_vcpu's force-RCU notifier). The
     * loader thread is not registered: a host may load the core on a
     * short-lived thread that never runs the emulator. */
    if (cmd == LR_CMD_START && !rcu_thread_registered()) {
        rcu_register_thread();
    }

    if (cmd == LR_CMD_FRAME) {
        bql_lock();
        lr_run_frame();
        bql_unlock();
        return true;
    }

    glo_current_save(&gl);
    switch (cmd) {
    case LR_CMD_START:
        ok = lr_start_machine();
        break;
    case LR_CMD_SAVE:
    case LR_CMD_LOAD:
        bql_lock();
        /* Refuse before LOAD invalidates patches or changes audio/title state. */
        if (xemu_doa3_fast_io_pending()) {
            ok = false;
            bql_unlock();
            break;
        }
        if (cmd == LR_CMD_LOAD) {
            xemu_doa3_file_cancel();
            invalidate_doa3_patch();
        }
        ok = lr_state(cmd == LR_CMD_SAVE);
        if (cmd == LR_CMD_LOAD) {
            invalidate_doa3_patch();
            poll_guest_title();
        }
        bql_unlock();
        break;
    case LR_CMD_STOP:
        bql_lock();
        invalidate_doa3_patch();
        lr_stop_machine();
        bql_unlock();
        break;
    case LR_CMD_RENDERER:
        bql_lock();
        ok = nv2a_libretro_switch_renderer(lr_cmd_arg);
        bql_unlock();
        break;
    }
    glo_current_restore(&gl);
    return ok;
}

/* The hard disk image, in either format (block/libretro-disk.c tells them
 * apart): an xbox_hdd.qcow2 (standalone xemu's, an earlier build's) is used
 * as it is, read and written in place, so the two keep sharing it; an
 * xbox_hdd.img is a raw image. With neither, the core makes one from the
 * pre-formatted HDD it carries (xemu-dashboard's, data/xbox_hdd.qcow2,
 * MIT), so only the boot ROM and the BIOS have to come from the user
 * (NNshi): raw (xbox_hdd.img) where the file system has holes, so the
 * image takes only what holds data; the qcow2 as it is where there are
 * none (FAT32, which cannot hold an 8 GB file; exFAT, where a raw image
 * would take all 8 GB). */

#define HDD_CACHE_START 0x00080000LL           /* X, then Y and Z */
#define HDD_CACHE_LEN   (3 * 0x2EE00000LL)     /* 750 MB each */

static int64_t hdd_read_bundled(void *opaque, uint64_t off, void *buf,
                                size_t len)
{
    if (off >= xbox_hdd_size) {
        return 0;
    }
    len = MIN(len, (size_t)(xbox_hdd_size - off));
    memcpy(buf, (const uint8_t *)xbox_hdd_data + off, len);
    return (int64_t)len;
}

/* whether files in dir take no space for what they hold no data in */
static bool hdd_dir_has_holes(const char *dir)
{
    g_autofree char *probe = g_build_filename(dir, ".xemu_holes", NULL);
    LRFile *f = lr_file_open(probe, true, true);
    int64_t used = -1;

    if (f) {
        if (lr_file_set_size(f, 64 << 20) == 0) {
            used = lr_file_allocated(f);
        }
        lr_file_close(f);
    }
    g_remove(probe);
    return used >= 0 && used < (1 << 20);
}

/* The bundled HDD, written to path (raw, or the qcow2 for a path ending
 * in .qcow2), by way of path.part: a write cut short leaves no image
 * behind that looks whole */
static bool hdd_write_bundled(const char *path)
{
    g_autofree char *part = g_strdup_printf("%s.part", path);
    const bool raw = !g_str_has_suffix(path, ".qcow2");
    char err[256] = "";
    int ret;

    g_remove(part);
    LRFile *f = lr_file_open(part, true, true);
    if (!f) {
        LRLOG_ERROR("[xemu] Cannot write %s: %s\n", part, g_strerror(errno));
        return false;
    }
    if (raw) {
        ret = lr_qcow2_to_raw(hdd_read_bundled, NULL, f, err, sizeof(err));
    } else {
        ret = lr_file_pwrite(f, 0, xbox_hdd_data, xbox_hdd_size);
        snprintf(err, sizeof(err), "%s", ret < 0 ? g_strerror(-ret) : "");
    }
    if (ret == 0) {
        ret = lr_file_sync(f);
        if (ret < 0) {
            snprintf(err, sizeof(err), "%s", g_strerror(-ret));
        }
    }
    lr_file_close(f);
    if (ret == 0 && g_rename(part, path) != 0) {
        ret = -errno;
        snprintf(err, sizeof(err), "cannot rename it: %s", g_strerror(errno));
    }
    if (ret < 0) {
        LRLOG_ERROR("[xemu] Cannot write the bundled HDD to %s: %s\n", path,
                    err);
        g_remove(part);
        return false;
    }
    LRLOG_INFO("[xemu] No HDD: wrote the bundled one (xemu-dashboard) to %s "
               "(%s)\n", path, raw ? "raw" : "qcow2");
    return true;
}

/* The HDD setting's path (size bytes) names an image, made when there is
 * none; whether it does */
static bool hdd_prepare(char *path, size_t size)
{
    g_autofree char *dir = g_path_get_dirname(path);

    if (g_file_test(path, G_FILE_TEST_EXISTS)) {
        return true;
    }
    if (g_mkdir_with_parents(dir, 0755) != 0) {
        LRLOG_ERROR("[xemu] Cannot make %s: %s\n", dir, g_strerror(errno));
        return false;
    }
    /* a raw image where it costs only its data, the format the setting's
     * name asks for otherwise */
    if (g_str_has_suffix(path, ".img") && !hdd_dir_has_holes(dir)) {
        g_autofree char *qcow2 = g_strdup_printf("%.*s.qcow2",
                                                 (int)(strlen(path) - 4), path);
        LRLOG_INFO("[xemu] HDD: no sparse files in %s, the HDD is made as a "
                   "qcow2 image\n", dir);
        snprintf(path, size, "%s", qcow2);
        if (g_file_test(path, G_FILE_TEST_EXISTS)) {
            return true;
        }
    }
    return hdd_write_bundled(path);
}

static BlockBackend *hdd_drive(void)
{
    DriveInfo *dinfo = drive_get(IF_IDE, 0, 0);
    return dinfo && !xemu_chihiro_mode() ? blk_by_legacy_dinfo(dinfo) : NULL;
}

/* X, Y and Z emptied: freed from the image where its file system has holes,
 * zeroes elsewhere. The games format them again when they need them (the
 * dashboard empties them too). */
static bool hdd_empty_cache(BlockBackend *blk)
{
    return blk_getlength(blk) >= HDD_CACHE_START + HDD_CACHE_LEN &&
           lr_disk_zero(blk, HDD_CACHE_START, HDD_CACHE_LEN) == 0;
}

/*
 * X, Y and Z are never emptied for a session that did not close (RetroArch
 * died or was killed with a game running). They were, at the next load:
 * with the qcow2 images of earlier builds, whose tables of where the data
 * lay were written only at the close, a game cut off writing its cache
 * read it back broken at every boot after. Nothing the guest wrote is
 * lost that way now, on either kind of image (a write is in the host's
 * cache of the file when it returns, a qcow2's tables with it), so the
 * disk is as an Xbox's whose plug was pulled, which the games are made
 * for. And a savestate goes on reading the cache its game had built:
 * Ninja Gaiden Black copies a level's data into it as it plays, through a
 * movie too, and with the caches emptied every state made before showed a
 * black screen at the game's next read of them - which is when the
 * frontend was killed, and they were emptied again.
 *
 * An earlier build marked the session with a file beside the image
 * (<image>.open): one left there is taken away.
 */
static void hdd_session_begin(void)
{
    const char *path = g_config.sys.files.hdd_path;
    char *mark = hdd_drive() && path && path[0] ?
                 g_strdup_printf("%s.open", path) : NULL;

    if (mark) {
        g_remove(mark);
        g_free(mark);
    }
}

/* The content closed (vm_shutdown): what the guest wrote goes to the disk
 * (its flushes did not wait for that) */
static void hdd_session_end(void)
{
    lr_disk_sync_all();
}

/* Trim HDD on Close (experimental, NNshi, Akrido): when the content closes,
 * X, Y and Z are emptied, and the space they took on the disk is freed
 * (on file systems with holes: not FAT or exFAT). Runs on the emulator
 * thread with the VM shut down. */
static void hdd_trim(void)
{
    BlockBackend *blk = hdd_drive();
    int64_t before, after;

    if (!blk) {
        return;
    }
    before = lr_disk_allocated(blk);
    if (!hdd_empty_cache(blk)) {
        LRLOG_ERROR("[xemu] Trim HDD: emptying X, Y and Z failed\n");
        return;
    }
    after = lr_disk_allocated(blk);
    if (before >= 0 && after >= 0) {
        LRLOG_INFO("[xemu] Trim HDD: X, Y and Z emptied, the image went from "
                   "%lld to %lld MB on the disk\n", (long long)(before >> 20),
                   (long long)(after >> 20));
    }
}

/* ========================================================================= */
/* Libretro API implementation                                               */
/* ========================================================================= */

/* QEMU's error_report(), warn_report() and info_report(), in the
 * frontend's log (they were lines of stderr, which a frontend's log file
 * does not have). */
static void lr_report(int type, const char *text)
{
    if (log_cb) {
        log_cb(type == 0 ? RETRO_LOG_ERROR :
               type == 1 ? RETRO_LOG_WARN : RETRO_LOG_INFO,
               "[xemu] %s\n", text);
    }
}

RETRO_API void retro_set_environment(retro_environment_t cb)
{
    environ_cb = cb;

    /* Set core options v2 */
    bool categories_supported = false;
    libretro_set_core_options(environ_cb, &categories_supported);
    doa3_patch_visible = -1;
    doa3_expansion_visible = -1;
    doa3_fast_io_visible = -1;
    ngb_patch_visible = -1;
    ngb_fast_io_visible = -1;
    ngb_expansion_visible=-1;
    update_doa3_patch_visibility();

    /* Get log interface */
    struct retro_log_callback log;
    if (environ_cb(RETRO_ENVIRONMENT_GET_LOG_INTERFACE, &log)) {
        log_cb = log.log;
        xemu_report_sink = lr_report;
    }
    LRLOG_INFO("[xemu] retro_set_environment called\n");

    /* Get system directory for BIOS files */
    const char *sys_dir = NULL;
    if (environ_cb(RETRO_ENVIRONMENT_GET_SYSTEM_DIRECTORY, &sys_dir) && sys_dir) {
        snprintf(system_dir, sizeof(system_dir), "%s", sys_dir);
        LRLOG_INFO("[xemu] System directory: %s\n", system_dir);
    } else {
        LRLOG_WARN("[xemu] Could not get system directory\n");
    }

    /* Started without content ("Start Core"), the Xbox boots with an empty
     * tray into its dashboard - the BIOS settings, the HDD's contents - as
     * standalone does with no disc (NNshi) */
    bool no_game = true;
    environ_cb(RETRO_ENVIRONMENT_SET_SUPPORT_NO_GAME, &no_game);

    /* Get VFS interface */
    struct retro_vfs_interface_info vfs_info;
    xemu_libretro_vfs = NULL;
    xemu_libretro_vfs_read_at = NULL;
    if (lr_vfs_negotiate(environ_cb, &vfs_info)) {
        xemu_libretro_vfs = vfs_info.iface;
        xemu_libretro_vfs_read_at = lr_vfs_positional_read(&vfs_info);
        LRLOG_INFO("[xemu] VFS interface obtained (version %u)\n", vfs_info.required_interface_version);
    }

    input_bitmasks = environ_cb(RETRO_ENVIRONMENT_GET_INPUT_BITMASKS, NULL);

    /* Set pixel format */
    enum retro_pixel_format fmt = RETRO_PIXEL_FORMAT_XRGB8888;
    environ_cb(RETRO_ENVIRONMENT_SET_PIXEL_FORMAT, &fmt);

    /* Set input descriptors â€” Xbox controller button labels */
    {
        struct retro_input_descriptor desc[] = {
#define PORT_DESCS(p) \
            { p, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_B,      "A" }, \
            { p, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_A,      "B" }, \
            { p, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_Y,      "X" }, \
            { p, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_X,      "Y" }, \
            { p, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_L,      "White" }, \
            { p, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_R,      "Black" }, \
            { p, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_L2,     "Left Trigger" }, \
            { p, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_R2,     "Right Trigger" }, \
            { p, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_L3,     "Left Stick" }, \
            { p, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_R3,     "Right Stick" }, \
            { p, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_SELECT, "Back" }, \
            { p, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_START,  "Start" }, \
            { p, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_UP,     "D-Pad Up" }, \
            { p, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_DOWN,   "D-Pad Down" }, \
            { p, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_LEFT,   "D-Pad Left" }, \
            { p, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_RIGHT,  "D-Pad Right" }, \
            { p, RETRO_DEVICE_ANALOG, RETRO_DEVICE_INDEX_ANALOG_LEFT,  RETRO_DEVICE_ID_ANALOG_X, "Left Stick X" }, \
            { p, RETRO_DEVICE_ANALOG, RETRO_DEVICE_INDEX_ANALOG_LEFT,  RETRO_DEVICE_ID_ANALOG_Y, "Left Stick Y" }, \
            { p, RETRO_DEVICE_ANALOG, RETRO_DEVICE_INDEX_ANALOG_RIGHT, RETRO_DEVICE_ID_ANALOG_X, "Right Stick X" }, \
            { p, RETRO_DEVICE_ANALOG, RETRO_DEVICE_INDEX_ANALOG_RIGHT, RETRO_DEVICE_ID_ANALOG_Y, "Right Stick Y" },
            PORT_DESCS(0)
            PORT_DESCS(1)
            PORT_DESCS(2)
            PORT_DESCS(3)
#undef PORT_DESCS
            { 0 },
        };
        environ_cb(RETRO_ENVIRONMENT_SET_INPUT_DESCRIPTORS, desc);
    }

    /* The ports' device: an analog RetroPad, on all four. Without this
     * RetroArch takes the ports for plain RetroPads (RETRO_DEVICE_JOYPAD)
     * and answers the core's RETRO_DEVICE_ANALOG reads with zero: the
     * sticks and the analog triggers never reached the Xbox pad. The
     * Chihiro's light gun reads go through the same port as a RetroPad
     * (libretro-chihiro.c), so no second device type is offered. */
    {
        static const struct retro_controller_description pads[] = {
            { "Xbox Controller", RETRO_DEVICE_ANALOG },
            { NULL, 0 },
        };
        static const struct retro_controller_info ports[] = {
            { pads, 1 }, { pads, 1 }, { pads, 1 }, { pads, 1 }, { NULL, 0 },
        };
        environ_cb(RETRO_ENVIRONMENT_SET_CONTROLLER_INFO, (void *)ports);
    }
}

RETRO_API void retro_set_video_refresh(retro_video_refresh_t cb)   { video_cb = cb; }
RETRO_API void retro_set_audio_sample(retro_audio_sample_t cb)     { audio_cb = cb; }
RETRO_API void retro_set_audio_sample_batch(retro_audio_sample_batch_t cb) { audio_batch_cb = cb; }
RETRO_API void retro_set_input_poll(retro_input_poll_t cb)         { input_poll_cb = cb; }
RETRO_API void retro_set_input_state(retro_input_state_t cb)       { input_state_cb = cb; }

RETRO_API unsigned retro_api_version(void)
{
    return RETRO_API_VERSION;
}

RETRO_API void retro_get_system_info(struct retro_system_info *info)
{
    memset(info, 0, sizeof(*info));
    info->library_name     = "ParaLLEl Xbox";
    info->library_version  = xemu_libretro_version;
    info->valid_extensions = "iso|xiso|bin|chd";
    info->need_fullpath    = true;
    info->block_extract    = true;
}

/* 1920x1080 times the scale, within what a GPU takes for an image */
static void xemu_max_geometry(int scale, unsigned *width, unsigned *height)
{
    *width = MIN(1920u * (unsigned)MAX(scale, 1), 8192u);
    *height = MIN(1080u * (unsigned)MAX(scale, 1), 8192u);
}

RETRO_API void retro_get_system_av_info(struct retro_system_av_info *info)
{
    memset(info, 0, sizeof(*info));
    info->geometry.base_width   = 640;
    info->geometry.base_height  = 480;
    xemu_max_geometry(opt_surface_scale, &declared_max_width, &declared_max_height);
    info->geometry.max_width    = declared_max_width;
    info->geometry.max_height   = declared_max_height;
    info->geometry.aspect_ratio = wants_widescreen() ? 16.0f / 9.0f : 4.0f / 3.0f;
    /* NTSC: 60000/1001, the rate the emulator thread runs frames at */
    info->timing.fps = lr_cadence_fps(libretro_doa3_accepted_fps());
    info->timing.sample_rate    = 48000.0;
}

/* Frontend calls only, outside the BQL and before this run's budget/audio. */
static void lr_update_cadence(void)
{
    static bool attempted;
    static unsigned last_request, last_title;
    static int last_epoch;
    unsigned requested = libretro_doa3_requested_fps();
    if (!lr_cadence_valid(requested))
        requested = 0;
    unsigned accepted = libretro_doa3_accepted_fps();
    unsigned title = (unsigned)retro_atomic_load_relaxed_int(&guest_title_id);
    int epoch = retro_atomic_load_acquire_int(&lr_cadence_epoch);
    if (requested == accepted) {
        attempted = false;
    }
    if (requested != accepted && (!attempted || last_request != requested ||
                                  last_title != title || last_epoch != epoch)) {
        struct retro_system_av_info av;
        retro_get_system_av_info(&av);
        av.timing.fps = lr_cadence_fps(requested);
        attempted = true;
        last_request = requested;
        last_title = title;
        last_epoch = epoch;
        if (environ_cb(RETRO_ENVIRONMENT_SET_SYSTEM_AV_INFO, &av)) {
            retro_atomic_store_release_int(&lr_accepted_fps, (int)requested);
            accepted = requested;
            lr_frame_rebase = true;
            LRLOG_INFO("[xemu] Frontend cadence %.9g Hz\n", av.timing.fps);
        } else
            LRLOG_WARN("[xemu] Frontend refused %.9g Hz; keeping %.9g Hz callbacks with "
                       "native guest vblank\n",
                       av.timing.fps, lr_cadence_fps(accepted));
    }
    retro_atomic_store_release_int(&lr_guest_candidate_fps,
                                   (int)(requested == accepted ? requested : 0));
}

RETRO_API void retro_init(void)
{
    LRLOG_INFO("[xemu] retro_init\n");
    /* Which commit of this repository the core was built from, so a
     * tester's log says which build it came from (xemu_commit, from
     * scripts/xemu-version.py at configure time) */
    LRLOG_INFO("[xemu] xemu libretro core %s, built from commit %.9s\n",
               xemu_version, xemu_commit[0] ? xemu_commit : "unknown");

    /* The core stays in memory once loaded. retro_unload_game joins only the
     * emulation thread; QEMU's other threads (RCU, vCPU, nv2a) keep running
     * - upstream never joins them either, its exit() ends them - and its
     * atexit handlers stay registered, so when the frontend unloaded the
     * core they ran on unmapped code and RetroArch crashed on close (and
     * hung while the crash was dumped). Pinned, they end with the process,
     * as in standalone. */
    {
#ifdef _WIN32
        HMODULE self;
        if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                                GET_MODULE_HANDLE_EX_FLAG_PIN,
                                (LPCWSTR)(void *)retro_init, &self)) {
            LRLOG_WARN("[xemu] could not keep the core loaded: error %lu\n",
                       GetLastError());
        }
#else
        Dl_info info;
        /* A reference that is never dropped; RTLD_NODELETE keeps the
         * object even past it */
        if (!dladdr((void *)retro_init, &info) || !info.dli_fname ||
            !dlopen(info.dli_fname, RTLD_NOW | RTLD_NOLOAD | RTLD_NODELETE)) {
            LRLOG_WARN("[xemu] could not keep the core loaded\n");
        }
#endif
    }

    /* Initialize Windows TLS keys for __thread replacements */
#if defined(_WIN32)
    {
        if (tls_key_tcg_ctx == 0xFFFFFFFF)
            tls_key_tcg_ctx = TlsAlloc();
        if (tls_key_current_cpu == 0xFFFFFFFF)
            tls_key_current_cpu = TlsAlloc();
        LRLOG_INFO("[xemu] TLS keys initialized: tcg_ctx=%lu current_cpu=%lu\n",
                   tls_key_tcg_ctx, tls_key_current_cpu);
    }
#endif



}

RETRO_API void retro_deinit(void)
{
    LRLOG_INFO("[xemu] retro_deinit\n");
    lr_disk_discard_chd_probe();
    /* The frontend owns this thread. Drain TLS-backed cleanup while its
     * storage is live, rather than retaining pointers until DLL detach. */
    qemu_thread_run_atexit();
    game_loaded = false;
    emu_initialized = false;
    context_ready = false;
    use_vulkan = false;
    use_d3d11 = false;
    use_d3d12 = false;
    use_d3d9 = false;
    use_metal = false;
}

/* A content refused at load: the reason as a notification and in the log */
static void load_refused(const char *text)
{
    lr_disk_discard_chd_probe();
    struct retro_message_ext msg = {
        .msg = text,
        .duration = 6000,
        .priority = 3,
        .level = RETRO_LOG_ERROR,
        .target = RETRO_MESSAGE_TARGET_ALL,
        .type = RETRO_MESSAGE_TYPE_NOTIFICATION,
        .progress = -1,
    };
    unsigned msg_version = 0;
    if (environ_cb(RETRO_ENVIRONMENT_GET_MESSAGE_INTERFACE_VERSION, &msg_version) &&
        msg_version >= 1) {
        environ_cb(RETRO_ENVIRONMENT_SET_MESSAGE_EXT, &msg);
    } else {
        struct retro_message old = { text, 360 };
        environ_cb(RETRO_ENVIRONMENT_SET_MESSAGE, &old);
    }
    LRLOG_ERROR("[xemu] %s\n", text);
}

/* The renderers of one front: Direct3D by its number, and Metal */
#define D3D_METAL 1

static const char *d3d_name(int d3d)
{
    return d3d == D3D_METAL ? "Metal"
         : d3d == 9 ? "Direct3D 9"
         : d3d == 12 ? "Direct3D 12" : "Direct3D 11";
}

/* Asks the frontend for a Direct3D 9, 11 or 12 context, or Metal's. */
static bool request_d3d(int d3d)
{
    LRLOG_INFO("[xemu] Requesting %s HW context\n", d3d_name(d3d));
    hw_render.context_type = d3d == D3D_METAL ? RETRO_HW_CONTEXT_METAL
                           : d3d == 9 ? RETRO_HW_CONTEXT_D3D9
                           : d3d == 12 ? RETRO_HW_CONTEXT_D3D12
                                       : RETRO_HW_CONTEXT_D3D11;
    hw_render.version_major = d3d;
    hw_render.version_minor = 0;
    if (!environ_cb(RETRO_ENVIRONMENT_SET_HW_RENDER, &hw_render)) {
        return false;
    }
    use_d3d11 = true;
    use_d3d12 = d3d == 12;
    use_d3d9 = d3d == 9;
    use_metal = d3d == D3D_METAL;
#ifdef _WIN32
    if (use_d3d12) {
        /* asked here so that the frontend makes the context for its
         * upscaler; answered in context_reset */
        const struct retro_hw_render_upscaler_interface *u = NULL;
        struct retro_hw_render_context_negotiation_interface probe = {
            .interface_type =
                RETRO_HW_RENDER_CONTEXT_NEGOTIATION_INTERFACE_D3D12,
            .interface_version = 0,
        };

        environ_cb(RETRO_ENVIRONMENT_GET_HW_RENDER_UPSCALER_INTERFACE, &u);
        if (environ_cb(
                RETRO_ENVIRONMENT_GET_HW_RENDER_CONTEXT_NEGOTIATION_INTERFACE_SUPPORT,
                &probe) &&
            probe.interface_version >= 1) {
            environ_cb(
                RETRO_ENVIRONMENT_SET_HW_RENDER_CONTEXT_NEGOTIATION_INTERFACE,
                (void *)&d3d12_negotiation);
        }
    }
#endif
    use_vulkan = false;
    LRLOG_INFO("[xemu] Using %s HW rendering\n", d3d_name(d3d));
    return true;
}

RETRO_API bool retro_load_game(const struct retro_game_info *game)
{
    /* The pads' motors (retro_run); without one, no rumble */
    memset(&rumble, 0, sizeof(rumble));
    if (!environ_cb(RETRO_ENVIRONMENT_GET_RUMBLE_INTERFACE, &rumble)) {
        memset(&rumble, 0, sizeof(rumble));
    }
    /* The machine starts on the first retro_run (after context_reset):
     * there is no state before it */
    {
        uint64_t quirks = RETRO_SERIALIZATION_QUIRK_MUST_INITIALIZE;
        environ_cb(RETRO_ENVIRONMENT_SET_SERIALIZATION_QUIRKS, &quirks);
    }

    LRLOG_INFO("[xemu] retro_load_game called\n");

    /* QEMU starts once in a process: its machine, devices and threads are
     * not taken down when content is closed (the core stays loaded, see
     * retro_init), and starting them again crashed RetroArch (NNshi). The
     * next content runs on the machine that is there (emu_thread_func). On
     * Vulkan that is: the renderer was taken off RetroArch's device when the
     * content was closed (vk_park_renderer) and is put on the new one in
     * context_reset, as after any loss of the context. On OpenGL the
     * renderer's contexts share with RetroArch's context of the first
     * content, which is gone by the second, so there another content is
     * still refused, with a message, rather than loaded into a black
     * screen. */
    if (emu_started_once && !emu_started_vulkan && !emu_started_d3d11) {
        load_refused("xemu: on OpenGL, restart RetroArch to load another game");
        return false;
    }

    const char *content = (game && game->path) ? game->path : "";

    /* The machine that is there is an Xbox or a Chihiro, and the next
     * content only gets its disc swapped: a Chihiro game after an Xbox one
     * booted the Xbox dashboard with the netboot image in the drive (NNshi).
     * The other machine needs RetroArch started again. An Xbox disc image
     * boots an Xbox, any other image a Chihiro, no content an Xbox. */
    Error *chd_error = NULL;
    int chd = lr_disk_probe_chd(content, &chd_error);
    if (chd < 0) {
        load_refused(chd_error ? error_get_pretty(chd_error) : "Invalid CHD image");
        error_free(chd_error);
        return false;
    }
    const bool chihiro = content[0] && !chd && !xemu_media_is_xbox_disc(content);
    if (emu_started_once && chihiro != emu_started_chihiro) {
        load_refused(chihiro
            ? "xemu: restart RetroArch to load a Chihiro game after an Xbox one"
            : "xemu: restart RetroArch to load an Xbox game after a Chihiro one");
        return false;
    }
    /* A Chihiro's game is in its media board's memory, which another game
     * fills again (chihiro_change_game, when the machine is started); one
     * larger than the memory the machine was built with needs RetroArch
     * started again (NNshi) */
    if (emu_started_once && chihiro && strcmp(content, emu_started_image) &&
        !chihiro_netboot_image_fits(content)) {
        load_refused("xemu: restart RetroArch to load this Chihiro game, larger than the last one's media board memory");
        return false;
    }
    if (content[0]) {
        LRLOG_INFO("[xemu] Loading game: %s\n", content);
    } else {
        LRLOG_INFO("[xemu] No content: booting the dashboard, tray empty\n");
    }

    /* Read core options */
    update_variables();
    /* The loaded game commits to one callback family and one queue stride. */
    audio_multi_cb = NULL;
    if (opt_gp_surround) {
        struct retro_audio_sample_multi_callback multi = {0};
        if (environ_cb(RETRO_ENVIRONMENT_GET_AUDIO_SAMPLE_BATCH_MULTI, &multi)) {
            audio_multi_cb = multi.batch_int16;
        }
    }
    if (!libretro_audio_configure_gp51(opt_gp_surround, audio_multi_cb != NULL)) {
        load_refused("xemu: unable to prepare GP surround audio queue");
        return false;
    }


    /* Store the DVD path (empty: no disc) */
    snprintf(opt_dvd_path, sizeof(opt_dvd_path), "%s", content);

    /* Set shader cache base path */
    if (system_dir[0]) {
        char base_path[sizeof(system_dir) + 32];
        snprintf(base_path, sizeof(base_path), "%s/parallel-xbox/", system_dir);
        libretro_settings_set_base_path(base_path);
        /* made here, before anything is looked for in it: where the BIOS
         * is missing the load ends below, and the folder to put it in is
         * then there */
        if (g_mkdir_with_parents(base_path, 0755) != 0) {
            LRLOG_WARN("[xemu] Cannot make %s: %s\n", base_path,
                       g_strerror(errno));
        }
        LRLOG_INFO("[xemu] Shader cache base path: %s\n", base_path);
        {
            /* the folder's name before: nothing is read from it any more */
            char old_path[sizeof(system_dir) + 32];
            FILE *probe;

            snprintf(old_path, sizeof(old_path), "%s/xemu/xbox_hdd.qcow2",
                     system_dir);
            probe = fopen(old_path, "rb");
            if (probe) {
                fclose(probe);
                LRLOG_WARN("[xemu] %s/xemu/ is no longer read: move its files (the hard disk with its saves too) to %s/parallel-xbox/\n",
                           system_dir, system_dir);
            }
        }
    }

    /* Auto-populate BIOS paths from system directory if not set by options.
     * Each file is looked for in system/parallel-xbox/ and then in system/ itself,
     * where an older core info file had them (boardsofcanada), and the BIOS
     * under both of the names it goes by. The first one there is used; when
     * none is, the path stays the first place, for the message below. */
    if (system_dir[0]) {
        static const char *const dirs[] = { "parallel-xbox/", "" };
        static const char *const bootrom_names[] = { "mcpx_1.0.bin", NULL };
        static const char *const bios_names[] = { "Complex_4627v1.03.bin", "Complex_4627.bin", NULL };
        static const char *const hdd_names[] = { "xbox_hdd.img", "xbox_hdd.qcow2", NULL };
        static const char *const eeprom_names[] = { "xbox_eeprom.bin", NULL };
        const struct {
            char *path;
            size_t size;
            const char *const *names;
            const char *what;
        } files[] = {
            { opt_bootrom_path, sizeof(opt_bootrom_path), bootrom_names, "bootrom" },
            { opt_bios_path, sizeof(opt_bios_path), bios_names, "bios" },
            { opt_hdd_path, sizeof(opt_hdd_path), hdd_names, "hdd" },
            { opt_eeprom_path, sizeof(opt_eeprom_path), eeprom_names, "eeprom" },
        };
        for (size_t i = 0; i < sizeof(files) / sizeof(files[0]); i++) {
            bool found = false;
            if (files[i].path[0]) {
                continue;
            }
            for (size_t d = 0; d < sizeof(dirs) / sizeof(dirs[0]) && !found; d++) {
                for (size_t n = 0; files[i].names[n] && !found; n++) {
                    FILE *probe;
                    snprintf(files[i].path, files[i].size, "%s/%s%s",
                             system_dir, dirs[d], files[i].names[n]);
                    probe = fopen(files[i].path, "rb");
                    if (probe) {
                        fclose(probe);
                        found = true;
                    }
                }
            }
            if (!found) {
                snprintf(files[i].path, files[i].size, "%s/parallel-xbox/%s",
                         system_dir, files[i].names[0]);
            }
            LRLOG_INFO("[xemu] Auto-set %s: %s\n", files[i].what, files[i].path);
        }
    }

    /* Validate required files exist */
    {
        FILE *f;
        f = fopen(opt_bootrom_path, "rb");
        if (!f) {
            if (opt_bootrom_path[0] && errno != ENOENT) {
                LRLOG_ERROR("[xemu] Cannot read MCPX Boot ROM: %s\n", opt_bootrom_path);
                return false;
            }
            LRLOG_INFO("[xemu] No MCPX Boot ROM; using experimental MCPX 1.0 HLE\n");
            opt_bootrom_path[0] = '\0';
        } else {
            if (fseek(f, 0, SEEK_END) || ftell(f) != 512) {
                fclose(f);
                LRLOG_ERROR("[xemu] MCPX Boot ROM must be 512 bytes: %s\n", opt_bootrom_path);
                return false;
            }
            fclose(f);
            LRLOG_INFO("[xemu] Found bootrom: %s\n", opt_bootrom_path);
        }

        f = fopen(opt_bios_path, "rb");
        if (!f) {
            LRLOG_ERROR("[xemu] Xbox BIOS not found: %s\n", opt_bios_path);
            LRLOG_ERROR("[xemu] Place Complex_4627v1.03.bin in RetroArch system/parallel-xbox/ directory\n");
            return false;
        }
        fclose(f);
        LRLOG_INFO("[xemu] Found bios: %s\n", opt_bios_path);

        if (!hdd_prepare(opt_hdd_path, sizeof(opt_hdd_path))) {
            LRLOG_ERROR("[xemu] No Xbox HDD image at %s, and none could be "
                        "made there\n", opt_hdd_path);
            return false;
        }
        LRLOG_INFO("[xemu] Found hdd: %s\n", opt_hdd_path);
    }

    /* Query the frontend's preferred HW render context */
    /* RetroArch with driver switching disabled writes the context of its
     * video driver and returns false ("will be ignored"): that driver is
     * then the only one there is, and its context the one to ask for. The
     * answer is known whenever one was written. */
    unsigned preferred_hw = RETRO_HW_CONTEXT_NONE;
    bool preferred_known;
    if (environ_cb) {
        environ_cb(RETRO_ENVIRONMENT_GET_PREFERRED_HW_RENDER, &preferred_hw);
    }
    preferred_known = preferred_hw != RETRO_HW_CONTEXT_NONE;
    if (!preferred_known) {
        preferred_hw = RETRO_HW_CONTEXT_OPENGL_CORE;
    }
    LRLOG_INFO("[xemu] Frontend preferred HW render: %u\n", preferred_hw);

    /* The Graphics API option decides. Auto takes the renderer of the
     * frontend's video driver, so that driver is not switched under the
     * user: Direct3D 11 or OpenGL where that is what it draws with, and
     * Vulkan for Vulkan, for a driver the core has no renderer for and
     * for a frontend that does not say. */
    bool want_vulkan = opt_renderer_vulkan;
    bool auto_d3d11 = false, auto_d3d12 = false, auto_d3d9 = false;
    if (opt_renderer_auto) {
        auto_d3d12 = preferred_known &&
                     preferred_hw == RETRO_HW_CONTEXT_D3D12;
        auto_d3d9 = preferred_known && preferred_hw == RETRO_HW_CONTEXT_D3D9;
        auto_d3d11 = auto_d3d12 || auto_d3d9 ||
                     (preferred_known &&
                      preferred_hw == RETRO_HW_CONTEXT_D3D11);
        want_vulkan = !(preferred_known &&
                        (preferred_hw == RETRO_HW_CONTEXT_OPENGL ||
                         preferred_hw == RETRO_HW_CONTEXT_OPENGL_CORE));
    }
#ifdef __ANDROID__
    /* No GL renderer in the Android build: Vulkan, whatever is preferred */
    want_vulkan = true;
#endif
#ifdef __APPLE__
    /* MoltenVK has no geometry shaders, which the Vulkan renderer needs: GL,
     * whatever is preferred */
    want_vulkan = false;
#endif
    bool want_d3d11 = false, want_d3d12 = false, want_d3d9 = false;
#ifdef _WIN32
    want_d3d11 = opt_renderer_auto ? auto_d3d11 : opt_renderer_d3d11;
    want_d3d12 = opt_renderer_auto ? auto_d3d12 : opt_renderer_d3d12;
    want_d3d9 = opt_renderer_auto ? auto_d3d9 : opt_renderer_d3d9;
#else
    (void)auto_d3d11;
    (void)auto_d3d12;
    (void)auto_d3d9;
#endif
    bool want_metal = false;
#ifdef HAVE_METAL
    /* Metal where that is what the video driver draws with, OpenGL with
     * any other on macOS */
    want_metal = opt_renderer_auto
                     ? preferred_known && preferred_hw == RETRO_HW_CONTEXT_METAL
                     : opt_renderer_metal;
#endif
    if (emu_started_once) {
        /* the machine was started on Vulkan or Direct3D 11 (checked above)
         * and stays on it, whatever the option says now */
        want_d3d11 = emu_started_d3d11;
        want_d3d12 = emu_started_d3d12;
        want_d3d9 = emu_started_d3d9;
        want_metal = emu_started_metal;
        want_vulkan = !emu_started_d3d11;
    }

    /* Setup hardware rendering based on frontend preference */
    memset(&hw_render, 0, sizeof(hw_render));
    hw_render.context_reset      = context_reset;
    hw_render.context_destroy    = context_destroy;
    hw_render.depth              = true;
    hw_render.stencil            = true;
    hw_render.bottom_left_origin = true;
    hw_render.cache_context      = true;

    use_d3d11 = false;
    use_d3d12 = false;
    use_d3d9 = false;
    use_metal = false;
    /* The Direct3D the option names; where the video driver draws with
     * another and does not switch, that one: content is not refused over
     * the option. */
    int d3d_want = want_metal ? D3D_METAL : want_d3d9 ? 9 : want_d3d12 ? 12 : want_d3d11 ? 11 : 0;
    int d3d_driver = 0;
#ifdef _WIN32
    if (preferred_known && !emu_started_once) {
        d3d_driver = preferred_hw == RETRO_HW_CONTEXT_D3D9 ? 9
                   : preferred_hw == RETRO_HW_CONTEXT_D3D12 ? 12
                   : preferred_hw == RETRO_HW_CONTEXT_D3D11 ? 11 : 0;
    }
#endif
#ifdef HAVE_METAL
    if (preferred_known && !emu_started_once &&
        preferred_hw == RETRO_HW_CONTEXT_METAL) {
        d3d_driver = D3D_METAL;
    }
#endif
    if (d3d_want && !request_d3d(d3d_want)) {
        if (emu_started_once) {
            LRLOG_ERROR("[xemu] No %s context for the next content; the machine was started on it\n",
                        d3d_name(d3d_want));
            return false;
        }
        LRLOG_INFO("[xemu] No %s context from this video driver\n",
                   d3d_name(d3d_want));
        if (d3d_driver && d3d_driver != d3d_want) {
            request_d3d(d3d_driver);
        }
    }
    if (!use_d3d11) {
        if (want_vulkan) {
            LRLOG_INFO("[xemu] Requesting Vulkan HW context\n");
            hw_render.context_type = RETRO_HW_CONTEXT_VULKAN;
            hw_render.version_major = 1;
            hw_render.version_minor = 3;
        } else {
            LRLOG_INFO("[xemu] Requesting OpenGL Core 4.0 HW context\n");
            hw_render.context_type = RETRO_HW_CONTEXT_OPENGL_CORE;
            hw_render.version_major = 4;
            hw_render.version_minor = 0;
        }

        if (!environ_cb(RETRO_ENVIRONMENT_SET_HW_RENDER, &hw_render)) {
            /* Preferred context failed - try the other one */
            LRLOG_INFO("[xemu] Preferred context failed, trying fallback\n");
            memset(&hw_render, 0, sizeof(hw_render));
            hw_render.context_reset      = context_reset;
            hw_render.context_destroy    = context_destroy;
            hw_render.depth              = true;
            hw_render.stencil            = true;
            hw_render.bottom_left_origin = true;
            hw_render.cache_context      = true;

            if (want_vulkan) {
                hw_render.context_type = RETRO_HW_CONTEXT_OPENGL_CORE;
                hw_render.version_major = 4;
                hw_render.version_minor = 0;
                want_vulkan = false;
            } else {
                hw_render.context_type = RETRO_HW_CONTEXT_VULKAN;
                hw_render.version_major = 1;
                hw_render.version_minor = 3;
                want_vulkan = true;
            }

            if (!environ_cb(RETRO_ENVIRONMENT_SET_HW_RENDER, &hw_render) &&
                !(d3d_driver && d3d_driver != d3d_want &&
                  request_d3d(d3d_driver))) {
                LRLOG_ERROR("[xemu] Failed to set HW render (no context of the video driver's is one the core draws with)\n");
                return false;
            }
        }
    }
    if (!use_d3d11) {
        if (emu_started_once && !want_vulkan) {
            /* the machine's renderer is Vulkan and cannot be changed under it */
            LRLOG_ERROR("[xemu] No Vulkan context for the next content; the machine was started on Vulkan\n");
            return false;
        }

        use_vulkan = want_vulkan;
        if (use_vulkan) {
            /* asked here so that the frontend makes the context for its
             * upscaler; answered in context_reset */
            const struct retro_hw_render_upscaler_interface *u = NULL;

            environ_cb(RETRO_ENVIRONMENT_GET_HW_RENDER_UPSCALER_INTERFACE, &u);
            latch_vk_prepared_vertex_option();
            /* The negotiation interface's version the frontend knows: one that
             * cannot say (older than the query) knows v1 alone, and some of
             * those refused an interface of a version other than theirs */
            struct retro_hw_render_context_negotiation_interface support = {
                .interface_type = RETRO_HW_RENDER_CONTEXT_NEGOTIATION_INTERFACE_VULKAN,
            };
            unsigned version = 1;
            if (environ_cb(RETRO_ENVIRONMENT_GET_HW_RENDER_CONTEXT_NEGOTIATION_INTERFACE_SUPPORT,
                           &support) && support.interface_version >= 1) {
                version = MIN(support.interface_version,
                              RETRO_HW_RENDER_CONTEXT_NEGOTIATION_INTERFACE_VULKAN_VERSION);
            }
            xemu_vk_negotiation.interface_version = version;
            LRLOG_INFO("[xemu] Using Vulkan HW rendering, context negotiation v%u\n",
                       version);
            if (!environ_cb(RETRO_ENVIRONMENT_SET_HW_RENDER_CONTEXT_NEGOTIATION_INTERFACE,
                            (void *)&xemu_vk_negotiation)) {
                LRLOG_ERROR("[xemu] Vulkan device negotiation was refused; use the glcore video driver\n");
                return false;
            }
        } else {
            LRLOG_INFO("[xemu] Using OpenGL HW rendering\n");
            environ_cb(RETRO_ENVIRONMENT_SET_HW_SHARED_CONTEXT, NULL);
        }
    }

    /* Populate xemu config from core options */
    populate_config(opt_dvd_path);

    /* The machine starts at the first retro_run, once the frontend's
     * context is there (context_reset): the renderer shares it */
    emu_started_once = true;
    emu_started_vulkan = use_vulkan;
    emu_started_d3d11 = use_d3d11;
    emu_started_d3d12 = use_d3d12;
    emu_started_d3d9 = use_d3d9;
    emu_started_metal = use_metal;
    emu_started_chihiro = chihiro;
    snprintf(emu_started_image, sizeof(emu_started_image), "%s", content);
    game_loaded = true;

    LRLOG_INFO("[xemu] retro_load_game completed successfully\n");
    return true;
}

RETRO_API bool retro_load_game_special(unsigned type,
                                        const struct retro_game_info *info,
                                        size_t num_info)
{
    (void)type; (void)info; (void)num_info;
    return false;
}

RETRO_API void retro_unload_game(void)
{
    LRLOG_INFO("[xemu] retro_unload_game\n");
    lr_disk_discard_chd_probe();

    if (emu_initialized) {
        /* before the machine stops: the frontend destroys the device after
         * this */
        if (use_vulkan) {
            vk_park_renderer();
        }
        lr_command(LR_CMD_STOP);
        LRLOG_INFO("[xemu] The machine is stopped\n");
        xd_stats_report();
    }

    retro_atomic_store_relaxed_int(&guest_title_id, 0);
    nv2a_set_title_id(0);
    update_doa3_patch_visibility();
    game_loaded = false;
    emu_initialized = false;
    audio_multi_cb = NULL;
}

/* One frame's worth of audio: 48000 * 1001 / 60000 = 800.8 samples, so 800
 * or 801 by an exact count (4004 every 5 frames) */
static int lr_audio_frames_this_run(void)
{
    int n;

    n = lr_cadence_step_audio(libretro_doa3_accepted_fps(), &lr_audio_rem);
    return n;
}

static void lr_present_audio(bool have_frame)
{
    const int want = lr_audio_frames_this_run();
    const int16_t *samples = NULL;
    size_t got = 0;

    if (!audio_batch_cb && !audio_multi_cb) {
        return;
    }
    const unsigned channels = libretro_audio_channels();
    if (have_frame) {
        got = libretro_audio_read_begin(&samples);
    }
    if (got >= (size_t)want) {
        /* the frame's samples, handed over where they are */
        size_t consumed = audio_multi_cb ?
            audio_multi_cb(samples, want, channels, RETRO_AUDIO_LAYOUT_5_1) :
            audio_batch_cb(samples, want);
        libretro_audio_read_end(MIN(consumed, (size_t)want));
        return;
    }
    /* only with no machine running: a frame of guest time has made at
     * least its samples. What there is, then silence. */
    {
        int16_t buf[802 * 6];
        if (got) {
            memcpy(buf, samples, got * channels * sizeof(int16_t));
        }
        memset(&buf[got * channels], 0, (size_t)(want - got) * channels * sizeof(int16_t));
        size_t consumed = audio_multi_cb ?
            audio_multi_cb(buf, want, channels, RETRO_AUDIO_LAYOUT_5_1) :
            audio_batch_cb(buf, want);
        /* Padding is not queued. Keep any unaccepted real frames in place. */
        libretro_audio_read_end(MIN(got, MIN(consumed, (size_t)want)));
    }
}

/* The latest safely available picture, once per run, to the frontend */
static void lr_present_video(void)
{
#ifdef HAVE_METAL
    if (use_metal) {
        metal_present_video();
        return;
    }
#endif
#ifdef _WIN32
    if (use_d3d9) {
        d3d9_present_video();
        return;
    }
    if (use_d3d12) {
        d3d12_present_video();
        return;
    }
    if (use_d3d11) {
        d3d11_present_video();
        return;
    }
#endif
    /* ---- OpenGL path ---- */
    if (!use_vulkan) {
        /* Get NV2A framebuffer texture */
        unsigned tex_w = 0, tex_h = 0;
        GLuint tex = nv2a_get_framebuffer_surface(&tex_w, &tex_h);
        uintptr_t fbo = hw_render.get_current_framebuffer();

        unsigned width = 640;
        unsigned height = 480;

        if (tex) {
            /* The frame at the size it was rendered at - Internal
             * Resolution Scale times the guest's output - not squeezed back
             * into 640x480, which undid the scaling on GL (NNshi) */
            if (tex_w > 0 && tex_h > 0 &&
                tex_w <= declared_max_width && tex_h <= declared_max_height) {
                width = tex_w;
                height = tex_h;
            }
            blit_nv2a_texture(tex, width, height, fbo);
            draw_gl_crosshairs(width, height, fbo);
        } else {
            /* No framebuffer yet */
            glBindFramebuffer(GL_FRAMEBUFFER, (GLuint)fbo);
            glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
            glClear(GL_COLOR_BUFFER_BIT);
            glBindFramebuffer(GL_FRAMEBUFFER, 0);
        }

        nv2a_release_framebuffer_surface();
        video_cb(RETRO_HW_FRAME_BUFFER_VALID, width, height, 0);
        return;
    }

    /* ---- Vulkan path ---- */
    unsigned width = 640;
    unsigned height = 480;

    if (!vulkan_if) {
        video_cb(NULL, width, height, 0);
        return;
    }

    if (xemu_libretro_vk.active) {
        /* The frame the renderer's thread drew when the guest flipped,
         * into one of its own images on the device shared with the
         * frontend, taken here without waiting for it or for the GPU -
         * the frontend's submission that samples it is ordered after the
         * draw (pgraph/vk/display.c). Nothing new since the last run: the
         * frontend repeats its last frame. */
        static uint64_t last_count;
        static unsigned last_w = 640, last_h = 480;
        VkImage image;
        VkImageView view;
        VkFormat format;
        int frame_w, frame_h;
        uint64_t count = last_count;
        static struct retro_hw_upscaler_inputs inputs;
        XemuLibretroVkInputs in;

        if (!vk_renderer_parked && vk_upscaler_poll() && emu_initialized) {
            /* the renderer over again, for the upscaler or without: off
             * the device and back onto it, as around a context change */
            vk_park_renderer();
            if (vk_renderer_parked) {
                lr_cmd_arg = CONFIG_DISPLAY_RENDERER_VULKAN;
                if (!lr_command(LR_CMD_RENDERER)) {
                    LRLOG_ERROR("[xemu] Vulkan: the renderer did not start over for the upscaler\n");
                }
                vk_renderer_parked = false;
            }
        }
        if (!vk_renderer_parked &&
            nv2a_vk_libretro_get_frame(&image, &view, &format, &frame_w,
                                       &frame_h, &count) &&
            count != last_count) {
            last_count = count;
            last_w = (unsigned)frame_w;
            last_h = (unsigned)frame_h;

            retro_vk_image.image_view = view;
            retro_vk_image.image_layout =
                VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
            retro_vk_image.create_info = (VkImageViewCreateInfo){
                .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
                .image = image,
                .viewType = VK_IMAGE_VIEW_TYPE_2D,
                .format = format,
                .subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
                .subresourceRange.levelCount = 1,
                .subresourceRange.layerCount = 1,
            };
            if (vk_upscaler && nv2a_vk_libretro_frame_inputs(&in)) {
                memset(&inputs, 0, sizeof(inputs));
                inputs.flags = in.reset ? RETRO_HW_UPSCALER_RESET : 0;
                inputs.motion_vectors.image = (uint64_t)in.motion;
                inputs.motion_vectors.view = (uint64_t)in.motion_view;
                inputs.motion_vectors.format = VK_FORMAT_R16G16_SFLOAT;
                inputs.motion_vectors.state =
                    VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
                inputs.motion_vectors.width = (unsigned)in.width;
                inputs.motion_vectors.height = (unsigned)in.height;
                inputs.depth.image = (uint64_t)in.depth;
                inputs.depth.view = (uint64_t)in.depth_view;
                inputs.depth.format = in.depth_format;
                inputs.depth.state = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
                inputs.depth.width = (unsigned)in.width;
                inputs.depth.height = (unsigned)in.height;
                inputs.jitter_x = in.jitter_x;
                inputs.jitter_y = in.jitter_y;
                inputs.mv_scale_x = inputs.mv_scale_y = 1.0f;
                vk_upscaler->set_inputs(vk_upscaler->handle, &inputs);
            }
            vulkan_if->set_image(vulkan_if->handle, &retro_vk_image, 0,
                                 NULL, VK_QUEUE_FAMILY_IGNORED);
            video_cb(RETRO_HW_FRAME_BUFFER_VALID, last_w, last_h, 0);
            nv2a_vk_libretro_frame_presented();
        } else {
            /* nothing new drawn: the frontend repeats its last frame */
            video_cb(NULL, last_w, last_h, 0);
        }
        return;
    }

    /* No active negotiated device (for example during context teardown).
     * Keep the video/audio cadence without touching a private device. */
    video_cb(NULL, width, height, 0);
}

/* A frame with no machine to show: black, and a frame's worth of silence */
static void lr_present_idle(void)
{
    if (use_gl && hw_render.get_current_framebuffer) {
        uintptr_t fbo = hw_render.get_current_framebuffer();
        glBindFramebuffer(GL_FRAMEBUFFER, (GLuint)fbo);
        glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT);
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        video_cb(RETRO_HW_FRAME_BUFFER_VALID, 640, 480, 0);
    } else {
        video_cb(NULL, 640, 480, 0);
    }
    lr_present_audio(false);
}

/* Runtime-only housekeeping time: monotonic frontend progress, independent
 * of guest-clock rewinds. Carry the NTSC fraction without host timestamps. */
static void lr_advance_service_clock(void)
{
    static int32_t remainder;
    g_libretro_advance_time_ns(lr_cadence_step_ns(libretro_doa3_accepted_fps(), &remainder));
}

/*
 * One retro_run, one frame: the input polled now goes into a frame of guest
 * time run here, on this thread, and when it is done its picture and its
 * 800 or 801 samples go to the frontend.
 */
RETRO_API void retro_run(void)
{
    bool updated = false;

    if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE_UPDATE, &updated) && updated) {
        update_variables();
    }

    if (input_poll_cb) {
        input_poll_cb();
    }

    /* A Chihiro's cabinet controls (libretro-chihiro.c) */
    libretro_chihiro_update_input();

    /* The motors the guest set since the last run (libretro-stubs.c) */
    libretro_input_apply_rumble(rumble.set_rumble_state);

    if (!context_ready || !game_loaded) {
        lr_update_cadence();
        lr_present_idle();
        return;
    }
    if (!emu_initialized) {
        if (!lr_command(LR_CMD_START)) {
            LRLOG_ERROR("[xemu] The machine did not start\n");
            game_loaded = false;
            lr_present_idle();
            return;
        }
        emu_initialized = true;
    }

    lr_update_cadence();
    lr_advance_service_clock();
    update_aspect();
    update_doa3_patch_visibility();

    libretro_input_latch(input_bitmasks);
    lr_command(LR_CMD_FRAME);

    lr_present_video();
    lr_present_audio(true);
}

RETRO_API void retro_reset(void)
{
    LRLOG_INFO("[xemu] retro_reset\n");
    libretro_doa3_invalidate_cadence();
    if (emu_initialized) {
        retro_atomic_store_release_int(&doa3_supported, 0);
        retro_atomic_store_release_int(&doa3_reset_pending, 1);
        qemu_system_reset_request(SHUTDOWN_CAUSE_GUEST_RESET);
    }
}

/* ========================================================================= */
/* Savestates (libretro-state.c)                                             */
/* ========================================================================= */

/* As big as the state can get for the machine as built: RetroArch sizes its
 * buffers, rewind's too, once by it */
RETRO_API size_t retro_serialize_size(void)
{
    if (!emu_initialized) return 0;
    return lr_state_size();
}

RETRO_API bool retro_serialize(void *data, size_t size)
{
    if (!emu_initialized || !data)
        return false;
    lr_state_buf = data;
    lr_state_len = size;
    return lr_command(LR_CMD_SAVE);
}

/* A state cannot replace the machine in the middle of what Fast I/O or the
 * expansion memory have the game do: in Dead or Alive 3 for its first
 * seconds, when a frontend loads a state by itself, and here and there
 * later. What runs is given up for the state anyway. So it runs on, unseen
 * and unheard, until it gets there: 80 to 400 frames. Each waits for the
 * GPU's thread, and that for a flip held by the driver or until its shaders
 * are made: a game that polls for a fence spun through all of these in 2 s
 * while a slow driver was at its first frames, and the load was refused. */
#define LR_LOAD_RUNS 10000
static void lr_run_to_load(void)
{
    int n;

    retro_atomic_store_relaxed_int(&nv2a_libretro_waits_for_flips, 1);
    for (n = 0; n < LR_LOAD_RUNS && lr_state_load_pending(); n++) {
        lr_advance_service_clock();
        lr_command(LR_CMD_FRAME);
        lr_wait_between_runs();
        libretro_audio_discard();
    }
    retro_atomic_store_relaxed_int(&nv2a_libretro_waits_for_flips, 0);
    if (n) {
        LRLOG_INFO("[xemu] The game ran %d frames on for the state to be "
                   "loaded\n", n);
    }
}

RETRO_API bool retro_unserialize(const void *data, size_t size)
{
    if (!data)
        return false;
    if (!emu_initialized) {
        /* before the first retro_run, which would build the machine. (Not
         * with OpenGL: that takes the frontend's context, which is only
         * sure to be current there.) */
        if (use_gl || !context_ready || !game_loaded ||
            !lr_command(LR_CMD_START))
            return false;
        emu_initialized = true;
    }
    lr_run_to_load();
    lr_state_buf = (void *)data;
    lr_state_len = size;
    if (!lr_command(LR_CMD_LOAD))
        return false;
    if (lr_state_disk_newer) {
        struct retro_message_ext msg = {
            .msg = "The game has written to the hard disk since this state "
                   "was saved: if it misbehaves, load a newer state or "
                   "restart the content",
            .duration = 5000,
            .priority = 2,
            .level = RETRO_LOG_WARN,
            .target = RETRO_MESSAGE_TARGET_ALL,
            .type = RETRO_MESSAGE_TYPE_NOTIFICATION,
            .progress = -1,
        };
        unsigned msg_version = 0;
        if (environ_cb(RETRO_ENVIRONMENT_GET_MESSAGE_INTERFACE_VERSION,
                       &msg_version) && msg_version >= 1) {
            environ_cb(RETRO_ENVIRONMENT_SET_MESSAGE_EXT, &msg);
        }
    }
    return true;
}

/* ========================================================================= */
/* Memory stubs                                                              */
/* ========================================================================= */

/* The guest's RAM, for RetroArch's cheats and RetroAchievements */
extern MemoryRegion *xbox_ram_memory;

RETRO_API void *retro_get_memory_data(unsigned id)
{
    if (id == RETRO_MEMORY_SYSTEM_RAM && emu_initialized && xbox_ram_memory) {
        return memory_region_get_ram_ptr(xbox_ram_memory);
    }
    return NULL;
}

RETRO_API size_t retro_get_memory_size(unsigned id)
{
    if (id == RETRO_MEMORY_SYSTEM_RAM && emu_initialized && xbox_ram_memory) {
        return memory_region_size(xbox_ram_memory);
    }
    return 0;
}

/* ========================================================================= */
/* Misc                                                                      */
/* ========================================================================= */

RETRO_API unsigned retro_get_region(void) { return RETRO_REGION_NTSC; }
RETRO_API void retro_cheat_reset(void) {}
RETRO_API void retro_cheat_set(unsigned index, bool enabled, const char *code)
{
    (void)index; (void)enabled; (void)code;
}

RETRO_API void retro_set_controller_port_device(unsigned port, unsigned device)
{
    LRLOG_INFO("[xemu] Port %u device %u\n", port, device);
}
