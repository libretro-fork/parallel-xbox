/* Headless libretro frontend for measuring the core: GL core context on a
 * surfaceless EGL display (Mesa) - on Windows a WGL context on a hidden
 * window, which Wine runs on the host's GL - one FBO, unthrottled
 * retro_run. Or, with --vulkan, a Vulkan context as RetroArch gives one: the
 * device made by the core's negotiation interface, the frame an image the
 * core hands over with set_image, read back through a command buffer per
 * sync index (three of them, as a swapchain's) on the shared queue, under
 * the queue lock.
 *
 * Per run it records the audio frames handed over and whether a new video
 * frame came; at the end it prints the cadence, the speed and hashes of the
 * audio and of the frames (with --hash-video), and can write the audio to a
 * WAV file.
 *
 *   harness <core.so> <system dir> [content] [options]
 *     --frames N        runs to do (default 600)
 *     --die-after N     the process ends on the spot after run N, nothing
 *                       closed (a frontend killed or crashed in the game)
 *     --vulkan          a Vulkan context instead of GL (libvulkan loaded at
 *                       run time; exit 3 when there is no Vulkan device)
 *     --vulkan-v1       the same, as a frontend that knows only version 1
 *                       of the context negotiation interface
 *     --metal           (Linux) Metal, by the stand-in the core was built
 *                       with (HAVE_METAL=1; HARNESS_METAL names it)
 *     --metal-one-index the same, without threaded video
 *     --metal-new-queue N
 *                       before run N the context goes and comes back with
 *                       another command queue
 *     --wav FILE        write the audio
 *     --hash-video      read back every frame and hash it
 *     --opt key=value   a core option
 *     --realtime        pace runs at 59.94 Hz instead of running flat out
 *     --hz <n>          ...at this many instead
 *     --bench           (Direct3D 12) take the frames and read none back, as
 *                       --vulkan does without --hash-video or --shot
 *     --profile <file> <from> <until>
 *                       (Windows) the stack of every thread, some 1000
 *                       times a second between these runs: what
 *                       profile.py makes a table of
 *     --rt-runs N       pace only the first N runs, then flat out
 *     --key F:ID[:LEN]  hold RETROK id for LEN runs from run F
 *     --pad F:ID[:LEN]  hold joypad id on port 0 for LEN runs from run F
 *     --pad-port N      the port --pad holds on (0)
 *     --stick F:X:Y[:LEN]  hold the left stick at X,Y (the right at -X,-Y)
 *                       for LEN runs from run F, on --pad-port's port
 *     --lstick F:X:Y[:LEN]  as --stick, the right stick left centred
 *     --shots-shown     a shot is what is shown at its run's end, a frame
 *                       shown again too
 *     --shot N FILE     write run N's frame to FILE as a PPM (the next
 *                       new frame, when run N repeats one)
 *     --pixel F[:X:Y]   sample the shown picture at X,Y (default centre)
 *     --csv FILE        per-run log: run, audio frames, video flag, us,
 *                       and with --stutter the GPU time of the frame
 *     --stutter         frame-time statistics at the end: of retro_run on
 *                       the CPU, and of each frame on the GPU (a timestamp
 *                       the GPU writes after the frame's work: a Vulkan
 *                       query, a GL timer query) - mean, median, 99th
 *                       percentile, max, the spikes over twice the median
 *                       and the worst runs. Stutter is what the max and
 *                       the 99th show; the mean hides it.
 *     --save N          retro_serialize before run N
 *     --load N          retro_unserialize (the state saved) before run N
 *     --load-again N    the same state loaded again before run N
 *     --load-every K    and again every K runs after --load's
 *     --state-out FILE  also write the state saved (--save) to FILE, and
 *                       the system RAM at that point to FILE.ram
 *     --state-in FILE   the state --load loads is FILE's (and with
 *                       --verify-load, the RAM to compare is FILE.ram)
 *     --verify-load     exit 1 unless the system RAM right after the load
 *                       is the RAM as it was when the state was saved
 *     --runahead N      as RetroArch's Run-Ahead: after each run,
 *                       retro_serialize, N more runs whose audio and video
 *                       are not taken (not counted, hashed or written),
 *                       and retro_unserialize
 *     --reset N         retro_reset before run N
 *     --reload N        close the content and load it again before run N
 *     --vulkan-refuse-negotiation
 *                       refuse device negotiation (expect load failure)
 *     --vulkan-mismatch-device
 *                       return a different device (expect idle callbacks)
 *     --guest-frames A  the frames of --frames, --pixel, --shot and --mv are
 *                       the guest's own: the 32-bit count it keeps at
 *                       address A of its RAM (the display test ROM counts
 *                       its vertical blanks). A guest that a slow host
 *                       GPU made miss some is then looked at where its
 *                       work is, not where it would have been. Runs go on
 *                       until the count reaches --frames, 1800 more at most.
 *                       --save and --load go by it too; a load takes the
 *                       guest back, the count goes on from where it was
 *     --strict          exit 1 unless every run gave one frame's worth of
 *                       audio in one batch and a video call, none of them
 *                       ending in silence after sound (samples run short)
 *     --min-speed X     exit 1 if the unpaced runs ran slower than X times
 *                       real time
 *     --peek ADDR       print the dword of system RAM at ADDR at the end
 *     --pixel N         print the colour (0xRRGGBB) at the centre of the
 *                       picture shown after run N - the last frame handed
 *                       over by then, a repeated one included - or "none"
 *                       before any; implies --hash-video
 *
 * At the end it prints a hash of the system RAM, and the busy test ROM's
 * counter at 0x300000.
 *
 * Plain C99. SPDX-License-Identifier: GPL-2.0-or-later
 */
#define _GNU_SOURCE
#include <stdarg.h>
#include <stdint.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <windows.h>
#include <fcntl.h>
#include <io.h>
#else
#include <dlfcn.h>
#include <time.h>
#include <unistd.h>
#ifndef __APPLE__
#include <EGL/egl.h>
#include <EGL/eglext.h>
#endif
#endif
#ifdef __APPLE__
/* Metal alone is tested there: GL's types and entry points are libepoxy's */
#include <epoxy/gl.h>
#else
#include <GL/gl.h>
#include <GL/glext.h>
#endif
#ifdef _WIN32
#define VK_USE_PLATFORM_WIN32_KHR
#endif
#define VK_NO_PROTOTYPES
#include <vulkan/vulkan.h>
#ifndef _WIN32
#include <pthread.h>
#endif

#include "../../libretro-common/include/libretro.h"
#include "../../libretro-common/include/libretro_vulkan.h"

#define MAX_OPTS 64
#define MAX_EVENTS 64
#define MAX_PEEK 256 /* Bump probe: completion count and 192 recorded pixels. */

static struct { char key[128]; char val[128]; } opts[MAX_OPTS];
static int nopts;
static int opts_dirty;

typedef struct { int first, id, len, is_key; } ev_t;
static ev_t evs[MAX_EVENTS];
static int nevs;

static const char *sysdir;
#ifdef _WIN32
static HWND hwnd;
static HDC hdc;
static HGLRC hglrc;
#else
#ifndef __APPLE__
static EGLDisplay dpy;
static EGLContext ctx;
#endif
#endif
static GLuint fbo, fbo_color, fbo_depth;
static struct retro_hw_render_callback hw;
static int have_hw;
static int use_vulkan;
/* --d3d11 (Windows): a Direct3D 11 device and the version 1 render
 * interface, as a frontend that draws on the core's thread hands them */
static int use_d3d11;
static int run_no_cb;
/* --upscaler: the frontend's temporal upscaler interface, taking every
 * frame; --mv N:X:Y prints the motion vector a frame handed over there */
static int use_upscaler;
#define MAX_MV 8
static int mv_at[MAX_MV], mv_x[MAX_MV], mv_y[MAX_MV], mv_done[MAX_MV], nmv;
static float mv_val[MAX_MV][2];
static int mv_depth[MAX_MV]; /* Vulkan: 1 the depth cleared to, 2 nearer */
static struct retro_hw_upscaler_inputs up_inputs;
static int up_have;
static unsigned up_w = 640, up_h = 480;
static unsigned up_rw, up_rh; /* --upscaler-size: the render size asked */
/* --upscaler-from N, --upscaler-until N: the runs it takes frames in, as a
 * user turning it on and off while the content runs */
static int up_from, up_until;
static int up_resets; /* frames handed over as the first of a history */

static bool up_get_request(void *handle, struct retro_hw_upscaler_request *rq)
{
   (void)handle;
   if (run_no_cb < up_from || (up_until && run_no_cb >= up_until))
      return false;
   memset(rq, 0, sizeof(*rq));
   rq->output_width = rq->render_width = rq->max_render_width = up_w;
   rq->output_height = rq->render_height = rq->max_render_height = up_h;
   if (up_rw && up_rh)
   {
      rq->render_width = up_rw;
      rq->render_height = up_rh;
      rq->output_width = rq->max_render_width = up_rw * 2;
      rq->output_height = rq->max_render_height = up_rh * 2;
      rq->mip_bias = -2.0f;
   }
   rq->min_render_width = rq->min_render_height = 1;
   return true;
}

static void up_set_inputs(void *handle,
      const struct retro_hw_upscaler_inputs *inputs)
{
   (void)handle;
   up_have = inputs != NULL;
   if (inputs)
   {
      up_inputs = *inputs;
      if (inputs->flags & RETRO_HW_UPSCALER_RESET)
         up_resets++;
   }
}

static struct retro_hw_render_upscaler_interface up_iface = {
   RETRO_HW_RENDER_UPSCALER_INTERFACE_VERSION, NULL, up_get_request,
   up_set_inputs
};

static float half_to_float(unsigned h)
{
   int e = (h >> 10) & 31, m = h & 1023;
   float v = e ? (float)(1024 + m) / 1024.0f : (float)m / 1024.0f;
   int n = e ? e - 15 : -14;
   while (n > 0) { v *= 2.0f; n--; }
   while (n < 0) { v *= 0.5f; n++; }
   return (h & 0x8000) ? -v : v;
}

#ifdef _WIN32
#define COBJMACROS
#include <d3d11.h>
#include <libretro_d3d11.h>
static ID3D11Device *d11_dev;
static ID3D11DeviceContext *d11_ctx;
static struct retro_hw_render_interface_d3d11 d11_iface;

static int d11_setup(void)
{
   static const D3D_FEATURE_LEVEL level = D3D_FEATURE_LEVEL_11_0;
   D3D_FEATURE_LEVEL got;
   if (FAILED(D3D11CreateDevice(NULL, D3D_DRIVER_TYPE_HARDWARE, NULL, 0,
               &level, 1, D3D11_SDK_VERSION, &d11_dev, &got, &d11_ctx)))
      return 0;
   d11_iface.interface_type = RETRO_HW_RENDER_INTERFACE_D3D11;
   d11_iface.interface_version = RETRO_HW_RENDER_INTERFACE_D3D11_VERSION;
   d11_iface.device = d11_dev;
   d11_iface.context = d11_ctx;
   d11_iface.featureLevel = got;
   return 1;
}

/* The frame as RGBA rows, top first: the view the core left at pixel
 * shader slot 0, or the memory it handed over (XRGB8888). */
static void d11_frame(const void *data, unsigned w, unsigned h, size_t pitch,
      unsigned char **out)
{
   static unsigned char *px;
   static size_t cap;
   size_t need = (size_t)w * h * 4;
   unsigned x, y;
   *out = NULL;
   if (need > cap)
   {
      px = (unsigned char *)realloc(px, need);
      cap = need;
   }
   if (data != RETRO_HW_FRAME_BUFFER_VALID)
   {
      for (y = 0; y < h; y++)
      {
         const unsigned char *s = (const unsigned char *)data + y * pitch;
         for (x = 0; x < w; x++)
         {
            px[(y * w + x) * 4 + 0] = s[x * 4 + 2];
            px[(y * w + x) * 4 + 1] = s[x * 4 + 1];
            px[(y * w + x) * 4 + 2] = s[x * 4 + 0];
            px[(y * w + x) * 4 + 3] = 255;
         }
      }
      *out = px;
      return;
   }
   {
      ID3D11ShaderResourceView *srv = NULL;
      ID3D11Resource *res = NULL;
      ID3D11Texture2D *st = NULL;
      D3D11_TEXTURE2D_DESC desc;
      D3D11_MAPPED_SUBRESOURCE m;
      ID3D11DeviceContext_PSGetShaderResources(d11_ctx, 0, 1, &srv);
      if (!srv)
         return;
      ID3D11ShaderResourceView_GetResource(srv, &res);
      ID3D11Texture2D_GetDesc((ID3D11Texture2D *)res, &desc);
      desc.BindFlags = 0;
      desc.MiscFlags = 0;
      desc.Usage = D3D11_USAGE_STAGING;
      desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
      if (SUCCEEDED(ID3D11Device_CreateTexture2D(d11_dev, &desc, NULL, &st)))
      {
         ID3D11DeviceContext_CopyResource(d11_ctx, (ID3D11Resource *)st, res);
         if (SUCCEEDED(ID3D11DeviceContext_Map(d11_ctx, (ID3D11Resource *)st,
                     0, D3D11_MAP_READ, 0, &m)))
         {
            for (y = 0; y < h && y < desc.Height; y++)
            {
               const unsigned char *s = (const unsigned char *)m.pData +
                  y * m.RowPitch;
               for (x = 0; x < w && x < desc.Width; x++)
               {
                  px[(y * w + x) * 4 + 0] = s[x * 4 + 2];
                  px[(y * w + x) * 4 + 1] = s[x * 4 + 1];
                  px[(y * w + x) * 4 + 2] = s[x * 4 + 0];
                  px[(y * w + x) * 4 + 3] = 255;
               }
            }
            ID3D11DeviceContext_Unmap(d11_ctx, (ID3D11Resource *)st, 0);
            *out = px;
         }
         ID3D11Texture2D_Release(st);
      }
      ID3D11Resource_Release(res);
      ID3D11ShaderResourceView_Release(srv);
   }
}

/* --d3d9 (Windows): a Direct3D 9 device (Ex where there is one) and the
 * version 1 render interface. The harness draws nothing, so the device is
 * never in use when the core asks for it. */
#include <d3d9.h>
#include <libretro_d3d9.h>
static IDirect3DDevice9 *d9_dev;
static IDirect3DTexture9 *d9_tex;
static struct retro_hw_render_interface_d3d9 d9_iface;
static int d9_locks, d9_frames_tex;

static bool d9_lock(void *handle)
{
   (void)handle;
   d9_locks++;
   return false;
}

static void d9_unlock(void *handle)
{
   (void)handle;
   d9_locks--;
}

static void d9_set_texture(void *handle, LPDIRECT3DTEXTURE9 texture)
{
   (void)handle;
   if (d9_locks != 1)
      fprintf(stderr, "d3d9: set_texture without the device held\n");
   if (texture)
      IDirect3DTexture9_AddRef(texture);
   if (d9_tex)
      IDirect3DTexture9_Release(d9_tex);
   d9_tex = texture;
}

static unsigned d9_sync_index(void *handle) { (void)handle; return 0; }
static unsigned d9_sync_mask(void *handle) { (void)handle; return 1; }
static void d9_wait_sync(void *handle) { (void)handle; }

static int d9_setup(void)
{
   typedef HRESULT (WINAPI *create_ex_t)(UINT, IDirect3D9Ex **);
   HMODULE lib = LoadLibraryA("d3d9.dll");
   create_ex_t create_ex = lib
      ? (create_ex_t)(void *)GetProcAddress(lib, "Direct3DCreate9Ex") : NULL;
   IDirect3D9Ex *ex = NULL;
   IDirect3D9 *d3d = NULL;
   D3DPRESENT_PARAMETERS pp;
   HWND win = CreateWindowExA(0, "STATIC", "harness", WS_POPUP, 0, 0, 16, 16,
         NULL, NULL, NULL, NULL);
   memset(&pp, 0, sizeof(pp));
   pp.Windowed = TRUE;
   pp.SwapEffect = D3DSWAPEFFECT_DISCARD;
   pp.BackBufferWidth = pp.BackBufferHeight = 16;
   pp.BackBufferFormat = D3DFMT_X8R8G8B8;
   pp.hDeviceWindow = win;
   if (create_ex && SUCCEEDED(create_ex(D3D_SDK_VERSION, &ex)) && ex
         && FAILED(IDirect3D9Ex_CreateDeviceEx(ex, 0, D3DDEVTYPE_HAL, win,
               D3DCREATE_HARDWARE_VERTEXPROCESSING | D3DCREATE_FPU_PRESERVE
               | D3DCREATE_MULTITHREADED, &pp, NULL,
               (IDirect3DDevice9Ex **)&d9_dev)))
      d9_dev = NULL;
   if (!d9_dev)
   {
      d3d = Direct3DCreate9(D3D_SDK_VERSION);
      if (!d3d || FAILED(IDirect3D9_CreateDevice(d3d, 0, D3DDEVTYPE_HAL,
                  win, D3DCREATE_HARDWARE_VERTEXPROCESSING
                  | D3DCREATE_FPU_PRESERVE | D3DCREATE_MULTITHREADED, &pp,
                  &d9_dev)))
         return 0;
   }
   d9_iface.interface_type = RETRO_HW_RENDER_INTERFACE_D3D9;
   d9_iface.interface_version = RETRO_HW_RENDER_INTERFACE_D3D9_VERSION;
   d9_iface.device = d9_dev;
   d9_iface.lock_context = d9_lock;
   d9_iface.unlock_context = d9_unlock;
   d9_iface.set_texture = d9_set_texture;
   d9_iface.get_sync_index = d9_sync_index;
   d9_iface.get_sync_index_mask = d9_sync_mask;
   d9_iface.wait_sync_index = d9_wait_sync;
   return 1;
}

/* as d11_frame: the texture the core handed over, or its memory */
static void d9_frame(const void *data, unsigned w, unsigned h, size_t pitch,
      unsigned char **out)
{
   static unsigned char *px;
   static size_t cap;
   size_t need = (size_t)w * h * 4;
   IDirect3DSurface9 *rt = NULL, *mem = NULL;
   D3DSURFACE_DESC desc;
   D3DLOCKED_RECT lr;
   unsigned x, y;
   if (data != RETRO_HW_FRAME_BUFFER_VALID)
   {
      d11_frame(data, w, h, pitch, out);
      return;
   }
   *out = NULL;
   if (need > cap)
   {
      px = (unsigned char *)realloc(px, need);
      cap = need;
   }
   if (!d9_tex || FAILED(IDirect3DTexture9_GetSurfaceLevel(d9_tex, 0, &rt)))
      return;
   d9_frames_tex++;
   IDirect3DSurface9_GetDesc(rt, &desc);
   if (SUCCEEDED(IDirect3DDevice9_CreateOffscreenPlainSurface(d9_dev,
               desc.Width, desc.Height, desc.Format, D3DPOOL_SYSTEMMEM, &mem,
               NULL))
         && SUCCEEDED(IDirect3DDevice9_GetRenderTargetData(d9_dev, rt, mem))
         && SUCCEEDED(IDirect3DSurface9_LockRect(mem, &lr, NULL,
               D3DLOCK_READONLY)))
   {
      for (y = 0; y < h && y < desc.Height; y++)
      {
         const unsigned char *s = (const unsigned char *)lr.pBits +
            y * lr.Pitch;
         for (x = 0; x < w && x < desc.Width; x++)
         {
            px[(y * w + x) * 4 + 0] = s[x * 4 + 2];
            px[(y * w + x) * 4 + 1] = s[x * 4 + 1];
            px[(y * w + x) * 4 + 2] = s[x * 4 + 0];
            px[(y * w + x) * 4 + 3] = 255;
         }
      }
      IDirect3DSurface9_UnlockRect(mem);
      *out = px;
   }
   if (mem)
      IDirect3DSurface9_Release(mem);
   IDirect3DSurface9_Release(rt);
}

/* --d3d12 (Windows): a Direct3D 12 device and the render interface as
 * RetroArch has it with threaded video, version 2 with three sync indices;
 * --d3d12-one-index: without threaded video; --d3d12-v1: an older one. HARNESS_D3D12 names the DLL D3D12CreateDevice comes from
 * (vkd3d's, where Wine has no Direct3D 12 of its own). */
#include <d3d12.h>
#include <libretro_d3d12.h>
static const GUID d12_IID_Device = { 0x189819f1, 0x1db6, 0x4b57,
   { 0xbe, 0x54, 0x18, 0x21, 0x33, 0x9b, 0x85, 0xf7 } };
static const GUID d12_IID_Queue = { 0x0ec870a6, 0x5d7e, 0x4c22,
   { 0x8c, 0xfc, 0x5b, 0xaa, 0xe0, 0x76, 0x16, 0xed } };
static const GUID d12_IID_Allocator = { 0x6102dee4, 0xaf59, 0x4b09,
   { 0xb9, 0x99, 0xb4, 0x4d, 0x73, 0xf0, 0x9b, 0x24 } };
static const GUID d12_IID_List = { 0x5b160d0f, 0xac1b, 0x4185,
   { 0x8b, 0xa8, 0xb3, 0xae, 0x42, 0xa5, 0xa4, 0x55 } };
static const GUID d12_IID_Fence = { 0x0a753dcf, 0xc4d8, 0x4b91,
   { 0xad, 0xf6, 0xbe, 0x5a, 0x60, 0xd9, 0x5a, 0x76 } };
static const GUID d12_IID_Resource = { 0x696442be, 0xa72e, 0x4059,
   { 0xbc, 0x79, 0x5b, 0x5c, 0x98, 0x04, 0x0f, 0xad } };
static ID3D12Device *d12_dev;
static ID3D12CommandQueue *d12_queue;
static ID3D12CommandAllocator *d12_alloc;
static ID3D12GraphicsCommandList *d12_list;
static ID3D12Fence *d12_fence;
static UINT64 d12_fence_value;
static ID3D12Resource *d12_texture;
static struct retro_hw_render_interface_d3d12 d12_iface;
static int d12_v1, d12_indices = 3, d12_wants_v2;
static unsigned d12_index;
/* The frames the frontend still has, by sync index: the core may not draw
 * into one until it is told the index is done with, or, where there is one
 * index or none, until the next frame has been taken. Each is read again
 * then and compared. */
static struct
{
   ID3D12Resource *tex;
   unsigned w, h;
   uint64_t hash;
} d12_kept[3];
static unsigned d12_kept_checked, d12_kept_changed;
/* --bench: frames are taken as RetroArch takes them and not looked at: the
 * wait is for what was submitted when the index was last used */
static int bench;
static UINT64 d12_index_value[3];
static ID3D12Fence *d12_nudge;
static unsigned d12_nudges, d12_longest, d12_stuck;

/* Until the harness's queue is through with what was signalled as value.
 *
 * vkd3d can leave a queue asleep that waits for another's fence: it sees that
 * the fence is not there yet, and if it is signalled right then, before the
 * queue is noted down as waiting, nobody wakes it. It is looked at again when
 * any fence is signalled, so one is, where this takes long; to Direct3D that
 * is nothing. What takes ten seconds all the same is the core's doing.
 * Returns 0 then: the GPU may still be at it. */
static int d12_wait(UINT64 value)
{
   static HANDLE ev;
   static UINT64 n;
   unsigned tries;
   if (!ev)
      ev = CreateEventA(NULL, FALSE, FALSE, NULL);
   for (tries = 0; tries < 100; tries++)
   {
      if (ID3D12Fence_GetCompletedValue(d12_fence) >= value)
         return 1;
      ID3D12Fence_SetEventOnCompletion(d12_fence, value, ev);
      if (WaitForSingleObject(ev, 100) == WAIT_TIMEOUT)
      {
         d12_nudges++;
         if (tries >= d12_longest)
            d12_longest = tries + 1;
         ID3D12Fence_Signal(d12_nudge, ++n);
      }
   }
   if (!d12_stuck++)
      printf("FAIL: a frame handed over was not drawn in ten seconds\n");
   return 0;
}

static void d12_index_wait(unsigned i)
{
   d12_wait(d12_index_value[i]);
}

static uint64_t fnv(uint64_t h, const void *p, size_t n);
static void d12_read(ID3D12Resource *tex, unsigned w, unsigned h,
      unsigned bytes, unsigned char *px);

static void d12_kept_check(unsigned i)
{
   static unsigned char *px;
   static size_t cap;
   size_t need = (size_t)d12_kept[i].w * d12_kept[i].h * 4;
   if (bench)
      d12_index_wait(i);
   if (!d12_kept[i].tex)
      return;
   if (need > cap)
   {
      px = (unsigned char *)realloc(px, need);
      cap = need;
   }
   d12_read(d12_kept[i].tex, d12_kept[i].w, d12_kept[i].h, 4, px);
   d12_kept_checked++;
   if (fnv(0, px, need) != d12_kept[i].hash)
      d12_kept_changed++;
   d12_kept[i].tex = NULL;
}

static void d12_set_texture(void *handle, ID3D12Resource *texture,
      DXGI_FORMAT format)
{
   (void)handle;
   (void)format;
   d12_kept_check(0);
   d12_texture = texture;
}

static unsigned d12_get_sync_index(void *handle)
{
   (void)handle;
   return d12_index;
}

static unsigned d12_get_sync_index_mask(void *handle)
{
   (void)handle;
   return (1u << d12_indices) - 1;
}

static void d12_wait_sync_index(void *handle)
{
   (void)handle;
   d12_kept_check(d12_index);
}

static void d12_set_texture_fenced(void *handle, ID3D12Resource *texture,
      DXGI_FORMAT format, ID3D12Fence *fence, UINT64 value)
{
   (void)handle;
   (void)format;
   d12_kept_check(d12_index);
   if (texture && fence)
      ID3D12CommandQueue_Wait(d12_queue, fence, value);
   d12_texture = texture;
}

static int d12_setup(void)
{
   typedef HRESULT (WINAPI *create_t)(IUnknown *, D3D_FEATURE_LEVEL,
         REFIID, void **);
   const char *name = getenv("HARNESS_D3D12");
   HMODULE lib = LoadLibraryA(name ? name : "d3d12.dll");
   create_t create = lib ? (create_t)(void *)GetProcAddress(lib,
         "D3D12CreateDevice") : NULL;
   D3D12_COMMAND_QUEUE_DESC qd;
   memset(&qd, 0, sizeof(qd));
   if (!create || FAILED(create(NULL, D3D_FEATURE_LEVEL_11_0,
               &d12_IID_Device, (void **)&d12_dev)))
      return 0;
   if (   FAILED(ID3D12Device_CreateCommandQueue(d12_dev, &qd,
               &d12_IID_Queue, (void **)&d12_queue))
       || FAILED(ID3D12Device_CreateCommandAllocator(d12_dev,
               D3D12_COMMAND_LIST_TYPE_DIRECT, &d12_IID_Allocator,
               (void **)&d12_alloc))
       || FAILED(ID3D12Device_CreateCommandList(d12_dev, 0,
               D3D12_COMMAND_LIST_TYPE_DIRECT, d12_alloc, NULL,
               &d12_IID_List, (void **)&d12_list))
       || FAILED(ID3D12Device_CreateFence(d12_dev, 0, D3D12_FENCE_FLAG_NONE,
               &d12_IID_Fence, (void **)&d12_fence))
       || FAILED(ID3D12Device_CreateFence(d12_dev, 0, D3D12_FENCE_FLAG_NONE,
               &d12_IID_Fence, (void **)&d12_nudge)))
      return 0;
   ID3D12GraphicsCommandList_Close(d12_list);
   d12_iface.interface_type = RETRO_HW_RENDER_INTERFACE_D3D12;
   d12_iface.interface_version = RETRO_HW_RENDER_INTERFACE_D3D12_VERSION;
   d12_iface.device = d12_dev;
   d12_iface.queue = d12_queue;
   d12_iface.required_state = D3D12_RESOURCE_STATE_COPY_SOURCE;
   d12_iface.set_texture = d12_set_texture;
   return 1;
}

/* The texture the core handed over, copied out on the harness's queue as
 * a frontend copies it, as RGBA rows */
static void d12_frame(unsigned w, unsigned h, unsigned char **out)
{
   static unsigned char *px;
   static size_t cap;
   size_t need = (size_t)w * h * 4;
   unsigned x, y;
   *out = NULL;
   if (!d12_texture)
      return;
   if (bench)
   {
      ID3D12CommandQueue_Signal(d12_queue, d12_fence, ++d12_fence_value);
      d12_index_value[d12_index] = d12_fence_value;
      if (d12_iface.interface_version > 1)
         d12_index = (d12_index + 1) % d12_indices;
      return;
   }
   if (need > cap)
   {
      px = (unsigned char *)realloc(px, need);
      cap = need;
   }
   d12_read(d12_texture, w, h, 4, px);
   d12_kept[d12_index].tex  = d12_texture;
   d12_kept[d12_index].w    = w;
   d12_kept[d12_index].h    = h;
   d12_kept[d12_index].hash = fnv(0, px, need);
   if (d12_iface.interface_version > 1)
      d12_index = (d12_index + 1) % d12_indices;
   for (y = 0; y < h; y++)
      for (x = 0; x < w; x++)
      {
         unsigned char *p = px + ((size_t)y * w + x) * 4, t = p[0];
         p[0] = p[2];
         p[2] = t;
         p[3] = 255;
      }
   *out = px;
}

/* w x h texels of @bytes each from a texture's first subresource */
static void d12_read(ID3D12Resource *d12_texture, unsigned w, unsigned h,
      unsigned bytes, unsigned char *px)
{
   size_t need = (size_t)w * h * bytes;
   D3D12_RESOURCE_DESC desc, bd;
   D3D12_PLACED_SUBRESOURCE_FOOTPRINT fp;
   D3D12_HEAP_PROPERTIES hp;
   D3D12_TEXTURE_COPY_LOCATION src, dst;
   ID3D12Resource *buf = NULL;
   ID3D12CommandList *lists[1];
   UINT64 total = 0;
   unsigned char *p = NULL;
   unsigned y;
   memset(px, 0, need);
   if (d12_stuck)
      return;
   /* the method returns its structure through a pointer */
   ((void (STDMETHODCALLTYPE *)(ID3D12Resource *, D3D12_RESOURCE_DESC *))
      (void *)d12_texture->lpVtbl->GetDesc)(d12_texture, &desc);
   ID3D12Device_GetCopyableFootprints(d12_dev, &desc, 0, 1, 0, &fp, NULL,
         NULL, &total);
   memset(&hp, 0, sizeof(hp));
   hp.Type = D3D12_HEAP_TYPE_READBACK;
   memset(&bd, 0, sizeof(bd));
   bd.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
   bd.Width = total;
   bd.Height = 1;
   bd.DepthOrArraySize = 1;
   bd.MipLevels = 1;
   bd.SampleDesc.Count = 1;
   bd.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
   if (FAILED(ID3D12Device_CreateCommittedResource(d12_dev, &hp,
               D3D12_HEAP_FLAG_NONE, &bd, D3D12_RESOURCE_STATE_COPY_DEST,
               NULL, &d12_IID_Resource, (void **)&buf)))
      return;
   memset(&src, 0, sizeof(src));
   src.pResource = d12_texture;
   src.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
   memset(&dst, 0, sizeof(dst));
   dst.pResource = buf;
   dst.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
   dst.PlacedFootprint = fp;
   ID3D12CommandAllocator_Reset(d12_alloc);
   ID3D12GraphicsCommandList_Reset(d12_list, d12_alloc, NULL);
   ID3D12GraphicsCommandList_CopyTextureRegion(d12_list, &dst, 0, 0, 0, &src,
         NULL);
   ID3D12GraphicsCommandList_Close(d12_list);
   lists[0] = (ID3D12CommandList *)d12_list;
   ID3D12CommandQueue_ExecuteCommandLists(d12_queue, 1, lists);
   ID3D12CommandQueue_Signal(d12_queue, d12_fence, ++d12_fence_value);
   if (!d12_wait(d12_fence_value))
      return; /* the buffer stays: the GPU may write to it yet */
   if (SUCCEEDED(ID3D12Resource_Map(buf, 0, NULL, (void **)&p)))
   {
      for (y = 0; y < h && y < desc.Height; y++)
         memcpy(px + (size_t)y * w * bytes,
               p + fp.Offset + (size_t)y * fp.Footprint.RowPitch,
               (size_t)(w < desc.Width ? w : (unsigned)desc.Width) * bytes);
      ID3D12Resource_Unmap(buf, 0, NULL);
   }
   ID3D12Resource_Release(buf);
}
#endif
static int use_d3d12; /* with use_d3d11: the frame paths are shared */
static int use_metal; /* likewise */
#ifndef _WIN32
/* --metal: the stand-in for Metal (metal/mtlsim.c), which the core has to be
 * built with (HAVE_METAL=1), or on a Mac Metal itself (metal/mtlhost.c), and
 * the render interface as RetroArch has it with threaded video, with three
 * sync indices; --metal-one-index: without.
 * A frame's texture stays the frontend's until the core has waited for its
 * index: each is read again then and compared. */
#include "../../libretro-common/include/libretro_metal.h"
#include "metal/mtlsim_host.h"
static struct retro_hw_render_interface_metal mt_iface;
static unsigned mt_index, mt_indices = 3;
static void *mt_texture;
static struct
{
   void *tex;
   unsigned w, h;
   uint64_t hash;
} mt_kept[3];
static unsigned mt_kept_checked, mt_kept_changed;
static id (*mt_new_device)(void);
static int (*mt_size)(id, unsigned *, unsigned *);
static void (*mt_read)(id, id, unsigned, unsigned, unsigned char *);
static void (*mt_counts)(MtlsimCounts *);
static id (*mt_send)(id, SEL);
static SEL (*mt_sel)(const char *);
static uint64_t fnv(uint64_t h, const void *p, size_t n);
static int mt_queue_at = -1; /* --metal-new-queue */

static void mt_kept_check(unsigned i)
{
   unsigned char *px;
   size_t need = (size_t)mt_kept[i].w * mt_kept[i].h * 4;
   if (!mt_kept[i].tex)
      return;
   px = (unsigned char *)malloc(need);
   mt_read((id)mt_iface.command_queue, (id)mt_kept[i].tex, mt_kept[i].w,
         mt_kept[i].h, px);
   mt_kept_checked++;
   if (fnv(0, px, need) != mt_kept[i].hash)
      mt_kept_changed++;
   free(px);
   mt_send((id)mt_kept[i].tex, mt_sel("release"));
   mt_kept[i].tex = NULL;
}

static void mt_set_texture(void *handle, void *texture)
{
   (void)handle;
   mt_texture = texture;
}

static unsigned mt_get_sync_index(void *handle)
{
   (void)handle;
   return mt_index;
}

static unsigned mt_get_sync_index_mask(void *handle)
{
   (void)handle;
   return (1u << mt_indices) - 1;
}

static void mt_wait_sync_index(void *handle)
{
   (void)handle;
   mt_kept_check(mt_index);
}

static void mt_new_queue(void)
{
   mt_iface.command_queue = mt_send((id)mt_iface.device,
         mt_sel("newCommandQueue"));
}

static int mt_setup(void)
{
   const char *name = getenv("HARNESS_METAL");
   void *lib = dlopen(name ? name : "libmtlsim.so", RTLD_NOW | RTLD_GLOBAL);
   if (!lib)
   {
      fprintf(stderr, "harness: %s\n", dlerror());
      return 0;
   }
   mt_new_device = (id (*)(void))dlsym(lib, "mtlsim_device");
   mt_size = (int (*)(id, unsigned *, unsigned *))dlsym(lib,
         "mtlsim_texture_size");
   mt_read = (void (*)(id, id, unsigned, unsigned, unsigned char *))dlsym(
         lib, "mtlsim_texture_read");
   mt_counts = (void (*)(MtlsimCounts *))dlsym(lib, "mtlsim_counts");
   mt_send = (id (*)(id, SEL))dlsym(lib, "objc_msgSend");
   mt_sel = (SEL (*)(const char *))dlsym(lib, "sel_registerName");
   mt_iface.interface_type = RETRO_HW_RENDER_INTERFACE_METAL;
   mt_iface.interface_version = RETRO_HW_RENDER_INTERFACE_METAL_VERSION;
   mt_iface.device = mt_new_device();
   if (!mt_iface.device)
      return 0;
   mt_iface.set_texture = mt_set_texture;
   mt_iface.get_sync_index = mt_get_sync_index;
   mt_iface.get_sync_index_mask = mt_get_sync_index_mask;
   mt_iface.wait_sync_index = mt_wait_sync_index;
   mt_new_queue();
   return 1;
}

static void mt_frame(unsigned w, unsigned h, unsigned char **out)
{
   static unsigned char *px;
   static size_t cap;
   size_t need = (size_t)w * h * 4;
   unsigned x, tw, th;
   *out = NULL;
   if (!mt_texture || !mt_size((id)mt_texture, &tw, &th) || tw < w || th < h)
   {
      fprintf(stderr, "harness: no Metal texture of %ux%u\n", w, h);
      return;
   }
   if (need > cap)
   {
      px = (unsigned char *)realloc(px, need);
      cap = need;
   }
   mt_read((id)mt_iface.command_queue, (id)mt_texture, w, h, px);
   mt_kept_check(mt_index); /* a core that waited has none here */
   mt_kept[mt_index].tex  = mt_send((id)mt_texture, mt_sel("retain"));
   mt_kept[mt_index].w    = w;
   mt_kept[mt_index].h    = h;
   mt_kept[mt_index].hash = fnv(0, px, need);
   mt_index = (mt_index + 1) % mt_indices;
   for (x = 0; x < w * h; x++)
   {
      unsigned char *p = px + (size_t)x * 4, t = p[0];
      p[0] = p[2];
      p[2] = t;
      p[3] = 255;
   }
   *out = px;
}
#endif
static int use_d3d9;  /* likewise */
static int vulkan_v1; /* --vulkan-v1: negotiation interface version 1 */
static int vulkan_refuse_negotiation;
static int vulkan_mismatch_device;
static retro_keyboard_event_t kb_cb;

static int run_no;
static long run_audio;
static int run_video, run_video_dupe;
static FILE *wav;
static long wav_frames;
static uint64_t audio_hash = 1469598103934665603ull;
static uint64_t video_hash = 1469598103934665603ull;
static int hash_video;
/* --guest-frames: where the guest counts its frames, and the count to end at */
static long guest_clock_addr = -1;
static int guest_target;
static int guest_skip; /* what loads took the guest's count back by */
static unsigned char pixel_done[64];
#define MAX_SHOTS 1024
static int shot_at[MAX_SHOTS], nshots;
static char shot_done[MAX_SHOTS];
static const char *shot_path[MAX_SHOTS];
/* --shots-shown: a shot is of what is shown at the end of its run, were the
 * frame a new one or not */
static int shots_shown;
static unsigned char *shown_pic;
static unsigned shown_w, shown_h;

static int guest_clock(const unsigned char *ram, size_t size)
{
   if (!ram || (size_t)guest_clock_addr + 4 > size)
      return -1;
   ram += guest_clock_addr;
   return (int)(ram[0] | (ram[1] << 8) | (ram[2] << 16)
         | ((unsigned)ram[3] << 24)) + guest_skip;
}

static void shown_keep(const unsigned char *px, unsigned w, unsigned h,
      int bottom_up)
{
   unsigned x, y;
   if (!shots_shown)
      return;
   shown_pic = (unsigned char *)realloc(shown_pic, (size_t)w * h * 3);
   shown_w = w;
   shown_h = h;
   for (y = 0; y < h; y++)
      for (x = 0; x < w; x++)
         memcpy(shown_pic + ((size_t)y * w + x) * 3,
               px + ((size_t)(bottom_up ? h - 1 - y : y) * w + x) * 4, 3);
}

static void shown_write(int run)
{
   int k;
   for (k = 0; shots_shown && shown_pic && k < nshots; k++)
   {
      FILE *f;
      if (shot_done[k] || run < shot_at[k])
         continue;
      shot_done[k] = 1;
      f = fopen(shot_path[k], "wb");
      if (f)
      {
         fprintf(f, "P6\n%u %u\n255\n", shown_w, shown_h);
         fwrite(shown_pic, 3, (size_t)shown_w * shown_h, f);
         fclose(f);
      }
   }
}
/* --pixel: the centre of the picture shown, and its value after given runs */
#define MAX_PIXELS 64
static int pixel_at[MAX_PIXELS], npixels;
static int pixel_x[MAX_PIXELS], pixel_y[MAX_PIXELS];
static long pixel_val[MAX_PIXELS];
static long pixel_shown[MAX_PIXELS];
static long shown_px = -1;
static unsigned pad_port; /* --pad-port: the RetroPad's port, 0 by default */
static int stick_first, stick_len, stick_on, stick_left_only;
static int port_analog[4]; /* the core declared the port's device analog */
static int16_t stick_x, stick_y;
static unsigned last_w, last_h;
static int batches_this_run;

static PFNGLGENFRAMEBUFFERSPROC p_glGenFramebuffers;
static PFNGLBINDFRAMEBUFFERPROC p_glBindFramebuffer;
static PFNGLFRAMEBUFFERTEXTURE2DPROC p_glFramebufferTexture2D;
static PFNGLGENRENDERBUFFERSPROC p_glGenRenderbuffers;
static PFNGLBINDRENDERBUFFERPROC p_glBindRenderbuffer;
static PFNGLRENDERBUFFERSTORAGEPROC p_glRenderbufferStorage;
static PFNGLFRAMEBUFFERRENDERBUFFERPROC p_glFramebufferRenderbuffer;
/* --stutter on GL: a timer query after each frame, read when its slot
 * comes round again (eight frames later: never a wait on the GPU) */
#define GL_TS_SLOTS 8
static PFNGLGENQUERIESPROC p_glGenQueries;
static PFNGLQUERYCOUNTERPROC p_glQueryCounter;
static PFNGLGETQUERYOBJECTUI64VPROC p_glGetQueryObjectui64v;
static GLuint gl_ts[GL_TS_SLOTS];
static int gl_ts_run[GL_TS_SLOTS];
static int gl_ts_pending[GL_TS_SLOTS];
static unsigned gl_ts_slot;

static uint64_t fnv(uint64_t h, const void *p, size_t n)
{
   const unsigned char *b = (const unsigned char *)p;
   size_t i;
   for (i = 0; i < n; i++)
   {
      h ^= b[i];
      h *= 1099511628211ull;
   }
   return h;
}

static int64_t now_us(void)
{
#ifdef _WIN32
   static LARGE_INTEGER freq;
   LARGE_INTEGER t;
   if (!freq.QuadPart)
      QueryPerformanceFrequency(&freq);
   QueryPerformanceCounter(&t);
   return (int64_t)(t.QuadPart / freq.QuadPart) * 1000000 +
      (int64_t)(t.QuadPart % freq.QuadPart) * 1000000 / freq.QuadPart;
#else
   struct timespec ts;
   clock_gettime(CLOCK_MONOTONIC, &ts);
   return (int64_t)ts.tv_sec * 1000000 + ts.tv_nsec / 1000;
#endif
}

static void log_cb(enum retro_log_level level, const char *fmt, ...)
{
   va_list ap;
   static const char *names[] = { "DEBUG", "INFO", "WARN", "ERROR" };
   if (level == RETRO_LOG_DEBUG && !getenv("HARNESS_DEBUG"))
      return;
   fprintf(stderr, "[core %s] ", names[level & 3]);
   va_start(ap, fmt);
   vfprintf(stderr, fmt, ap);
   va_end(ap);
}

static uintptr_t get_fb(void) { return fbo; }

static retro_proc_address_t get_proc(const char *sym)
{
#ifdef _WIN32
   /* wglGetProcAddress has only what is past GL 1.1; opengl32 exports the
    * rest, and some drivers answer 1, 2, 3 or -1 for those */
   PROC p = wglGetProcAddress(sym);
   if (!p || p == (PROC)1 || p == (PROC)2 || p == (PROC)3 || p == (PROC)-1)
      p = GetProcAddress(GetModuleHandleA("opengl32.dll"), sym);
   return (retro_proc_address_t)p;
#else
#ifdef __APPLE__
   (void)sym;
   return NULL;
#else
   return (retro_proc_address_t)eglGetProcAddress(sym);
#endif
#endif
}

/* the core's rumble, as it last set it: printed at the end */
static uint16_t rumble_strong, rumble_weak;
static int rumble_calls;

static bool set_rumble(unsigned port, enum retro_rumble_effect e, uint16_t s)
{
   if (port == pad_port)
   {
      if (e == RETRO_RUMBLE_STRONG)
         rumble_strong = s;
      else
         rumble_weak = s;
      rumble_calls++;
   }
   return 1;
}


/* ---- Vulkan, as RetroArch's vulkan driver gives it to a core ---- */

#define VK_SYNC_INDICES 3

static void *vk_lib;
static PFN_vkGetInstanceProcAddr p_vkGetInstanceProcAddr;
static VkInstance vk_instance;
static VkPhysicalDevice vk_gpu;
static VkDevice vk_device;
static VkQueue vk_queue;
static uint32_t vk_queue_family;
static const struct retro_hw_render_context_negotiation_interface_vulkan *vk_nego;
static struct retro_hw_render_interface_vulkan vk_iface;
static VkCommandPool vk_pool;
static VkCommandBuffer vk_cmd[VK_SYNC_INDICES];
static VkFence vk_fence[VK_SYNC_INDICES];
static int vk_fence_pending[VK_SYNC_INDICES];
static VkBuffer vk_readback[VK_SYNC_INDICES];
static VkDeviceMemory vk_readback_mem[VK_SYNC_INDICES];
static unsigned char *vk_readback_ptr[VK_SYNC_INDICES];
static VkDeviceSize vk_readback_size[VK_SYNC_INDICES];
static unsigned vk_readback_allocations;
static VkDeviceSize vk_readback_max;
static unsigned vk_sync_index;
static const struct retro_vulkan_image *vk_image;
static VkSemaphore vk_wait_sems[8];
static unsigned vk_num_wait_sems;
static VkSemaphore vk_signal_sem;
static VkQueryPool vk_ts_pool;        /* --stutter: one timestamp per index */
static int vk_ts_pending[VK_SYNC_INDICES];
static int vk_ts_run[VK_SYNC_INDICES]; /* the run the pending one is of */
static double vk_ts_period_ns;         /* 0: the queue has no timestamps */
#ifdef _WIN32
static CRITICAL_SECTION vk_queue_lock;
#else
static pthread_mutex_t vk_queue_lock = PTHREAD_MUTEX_INITIALIZER;
#endif

#define VKFN(n) static PFN_##n p_##n
VKFN(vkCreateInstance);
VKFN(vkEnumeratePhysicalDevices);
VKFN(vkGetDeviceProcAddr);
VKFN(vkGetPhysicalDeviceMemoryProperties);
VKFN(vkGetPhysicalDeviceQueueFamilyProperties);
VKFN(vkDestroyInstance);
VKFN(vkCreateDevice);
VKFN(vkDestroyDevice);
VKFN(vkGetDeviceQueue);
VKFN(vkCreateCommandPool);
VKFN(vkDestroyCommandPool);
VKFN(vkAllocateCommandBuffers);
VKFN(vkBeginCommandBuffer);
VKFN(vkEndCommandBuffer);
VKFN(vkCmdPipelineBarrier);
VKFN(vkCmdCopyImageToBuffer);
VKFN(vkQueueSubmit);
VKFN(vkCreateFence);
VKFN(vkDestroyFence);
VKFN(vkWaitForFences);
VKFN(vkResetFences);
VKFN(vkCreateBuffer);
VKFN(vkDestroyBuffer);
VKFN(vkGetBufferMemoryRequirements);
VKFN(vkAllocateMemory);
VKFN(vkFreeMemory);
VKFN(vkBindBufferMemory);
VKFN(vkMapMemory);
VKFN(vkUnmapMemory);
VKFN(vkDeviceWaitIdle);
VKFN(vkGetPhysicalDeviceProperties);
VKFN(vkCreateQueryPool);
VKFN(vkDestroyQueryPool);
VKFN(vkCmdResetQueryPool);
VKFN(vkCmdWriteTimestamp);
VKFN(vkGetQueryPoolResults);

/* --stutter: per run, retro_run's time on the CPU and the time the GPU
 * finished the run's frame (its timestamp, in us of the GPU's clock; -1
 * for a run with no frame or no timestamp) */
static int stutter;
static int64_t *st_cpu_us;
static int64_t *st_gpu_us;
static long *st_audio;  /* the --csv columns, written at the end */
static int *st_vflag;
static int st_runs;

static void st_gpu_done(int run, int64_t gpu_us)
{
   if (st_gpu_us && run >= 0 && run < st_runs)
      st_gpu_us[run] = gpu_us;
}

static void gl_ts_collect(unsigned i)
{
   GLuint64 ns = 0;
   if (!gl_ts_pending[i])
      return;
   gl_ts_pending[i] = 0;
   p_glGetQueryObjectui64v(gl_ts[i], GL_QUERY_RESULT, &ns);
   st_gpu_done(gl_ts_run[i], (int64_t)(ns / 1000));
}

/* After a GL frame: the timestamp the GPU writes once it is through */
static void gl_ts_mark(int run)
{
   unsigned i = gl_ts_slot;
   if (!p_glQueryCounter)
      return;
   gl_ts_collect(i);
   p_glQueryCounter(gl_ts[i], GL_TIMESTAMP);
   gl_ts_pending[i] = 1;
   gl_ts_run[i] = run;
   gl_ts_slot = (i + 1) % GL_TS_SLOTS;
}

static void gl_ts_finish(void)
{
   unsigned i;
   if (!p_glQueryCounter)
      return;
   for (i = 0; i < GL_TS_SLOTS; i++)
      gl_ts_collect(i);
}
#undef VKFN

static void vk_lock(void *handle)
{
   (void)handle;
#ifdef _WIN32
   EnterCriticalSection(&vk_queue_lock);
#else
   pthread_mutex_lock(&vk_queue_lock);
#endif
}

static void vk_unlock(void *handle)
{
   (void)handle;
#ifdef _WIN32
   LeaveCriticalSection(&vk_queue_lock);
#else
   pthread_mutex_unlock(&vk_queue_lock);
#endif
}

static void vk_set_image(void *handle, const struct retro_vulkan_image *image,
      uint32_t num_semaphores, const VkSemaphore *semaphores,
      uint32_t src_queue_family)
{
   unsigned i;
   (void)handle;
   (void)src_queue_family;
   vk_image = image;
   vk_num_wait_sems = num_semaphores > 8 ? 8 : num_semaphores;
   for (i = 0; i < vk_num_wait_sems; i++)
      vk_wait_sems[i] = semaphores[i];
}

static uint32_t vk_get_sync_index(void *handle)
{
   (void)handle;
   return vk_sync_index;
}

static uint32_t vk_get_sync_index_mask(void *handle)
{
   (void)handle;
   return (1u << VK_SYNC_INDICES) - 1;
}

static void vk_set_command_buffers(void *handle, uint32_t num_cmd,
      const VkCommandBuffer *cmd)
{
   (void)handle;
   (void)cmd;
   if (num_cmd)
      fprintf(stderr, "harness: set_command_buffers is not supported\n");
}

static void vk_wait_fence(unsigned i)
{
   if (vk_fence_pending[i])
   {
      p_vkWaitForFences(vk_device, 1, &vk_fence[i], VK_TRUE, UINT64_MAX);
      p_vkResetFences(vk_device, 1, &vk_fence[i]);
      vk_fence_pending[i] = 0;
   }
}

/* The timestamp of index i's last frame, once its fence has signalled */
static void vk_ts_collect(unsigned i)
{
   uint64_t ts;
   if (!vk_ts_pending[i])
      return;
   vk_ts_pending[i] = 0;
   if (p_vkGetQueryPoolResults(vk_device, vk_ts_pool, i, 1, sizeof(ts), &ts,
            sizeof(ts), VK_QUERY_RESULT_64_BIT) == VK_SUCCESS)
      st_gpu_done(vk_ts_run[i], (int64_t)(ts * vk_ts_period_ns / 1000.0));
}

static void vk_wait_sync_index(void *handle)
{
   (void)handle;
   vk_wait_fence(vk_sync_index);
}

static void vk_set_signal_semaphore(void *handle, VkSemaphore semaphore)
{
   (void)handle;
   vk_signal_sem = semaphore;
}

static uint32_t vk_memory_type(uint32_t bits, VkMemoryPropertyFlags want)
{
   VkPhysicalDeviceMemoryProperties mp;
   uint32_t i;
   p_vkGetPhysicalDeviceMemoryProperties(vk_gpu, &mp);
   /* Readback is consumed directly by the CPU. Prefer cached coherent
    * memory over an uncached BAR mapping; no intermediate CPU image copy. */
   for (unsigned pass = 0; pass < 2; pass++)
   {
      VkMemoryPropertyFlags preferred = want;
      if (!pass && (want & VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT))
         preferred |= VK_MEMORY_PROPERTY_HOST_CACHED_BIT;
      for (i = 0; i < mp.memoryTypeCount; i++)
         if ((bits & (1u << i)) &&
             (mp.memoryTypes[i].propertyFlags & preferred) == preferred)
            return i;
   }
   fprintf(stderr, "harness: no Vulkan memory type for flags 0x%x\n", want);
   exit(1);
}

/* v2 of the negotiation interface: the core makes the instance and the
 * device through these, where the frontend adds its own needs (this one
 * has none) */
static VkInstance vk_instance_wrapper(void *opaque,
      const VkInstanceCreateInfo *create_info)
{
   VkInstance instance = VK_NULL_HANDLE;
   (void)opaque;
   if (p_vkCreateInstance(create_info, NULL, &instance) != VK_SUCCESS)
      return VK_NULL_HANDLE;
   return instance;
}

static VkDevice vk_device_wrapper(VkPhysicalDevice gpu, void *opaque,
      const VkDeviceCreateInfo *create_info)
{
   VkDevice device = VK_NULL_HANDLE;
   (void)opaque;
   if (p_vkCreateDevice(gpu, create_info, NULL, &device) != VK_SUCCESS)
      return VK_NULL_HANDLE;
   return device;
}

/* The instance, the GPU and - through the core's negotiation interface, as
 * RetroArch does it, version 2 where the core offers it - the device. 0
 * when there is no Vulkan at all. */
static int vk_setup(void)
{
   int v2 = vk_nego && !vulkan_v1 && vk_nego->interface_version >= 2;
   VkApplicationInfo app_default;
   const VkApplicationInfo *app;
   VkInstanceCreateInfo ici;
   uint32_t ngpu = 1;
   struct retro_vulkan_context context;
   unsigned i;

#ifdef _WIN32
   vk_lib = (void *)LoadLibraryA("vulkan-1.dll");
   if (vk_lib)
      p_vkGetInstanceProcAddr = (PFN_vkGetInstanceProcAddr)
         GetProcAddress((HMODULE)vk_lib, "vkGetInstanceProcAddr");
   InitializeCriticalSection(&vk_queue_lock);
#else
   vk_lib = dlopen("libvulkan.so.1", RTLD_NOW | RTLD_LOCAL);
   if (vk_lib)
      p_vkGetInstanceProcAddr = (PFN_vkGetInstanceProcAddr)
         dlsym(vk_lib, "vkGetInstanceProcAddr");
#endif
   if (!p_vkGetInstanceProcAddr)
      return 0;
#define IFN(n) p_##n = (PFN_##n)p_vkGetInstanceProcAddr(vk_instance, #n)
   IFN(vkCreateInstance);
   memset(&app_default, 0, sizeof(app_default));
   app_default.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
   app_default.pApplicationName = "harness";
   app_default.apiVersion = VK_API_VERSION_1_1;
   app = vk_nego && vk_nego->get_application_info ?
         vk_nego->get_application_info() : NULL;
   if (!app)
      app = &app_default;
   memset(&ici, 0, sizeof(ici));
   ici.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
   ici.pApplicationInfo = app;
   if (v2 && vk_nego->create_instance)
      vk_instance = vk_nego->create_instance(p_vkGetInstanceProcAddr,
            &app_default, vk_instance_wrapper, NULL);
   else if (p_vkCreateInstance(&ici, NULL, &vk_instance) != VK_SUCCESS)
      vk_instance = VK_NULL_HANDLE;
   if (vk_instance == VK_NULL_HANDLE)
      return 0;
   IFN(vkEnumeratePhysicalDevices);
   IFN(vkGetDeviceProcAddr);
   IFN(vkGetPhysicalDeviceMemoryProperties);
   IFN(vkGetPhysicalDeviceQueueFamilyProperties);
   IFN(vkDestroyInstance);
   IFN(vkCreateDevice);
#undef IFN
   if (p_vkEnumeratePhysicalDevices(vk_instance, &ngpu, &vk_gpu) < 0 || !ngpu)
      return 0;

   memset(&context, 0, sizeof(context));
   if (v2 && vk_nego->create_device2)
   {
      if (!vk_nego->create_device2(&context, vk_instance, vk_gpu,
               VK_NULL_HANDLE, p_vkGetInstanceProcAddr, vk_device_wrapper,
               NULL))
      {
         fprintf(stderr, "harness: the core's create_device2 failed\n");
         return 0;
      }
   }
   else if (vk_nego && vk_nego->create_device)
   {
      if (!vk_nego->create_device(&context, vk_instance, vk_gpu,
               VK_NULL_HANDLE, p_vkGetInstanceProcAddr, NULL, 0, NULL, 0,
               NULL))
      {
         fprintf(stderr, "harness: the core's create_device failed\n");
         return 0;
      }
   }
   else
   {
      /* a device of the harness's own: the first graphics family */
      VkDeviceQueueCreateInfo qci;
      VkDeviceCreateInfo dci;
      VkQueueFamilyProperties qf[16];
      uint32_t nqf = 16, f;
      static const float prio = 1.0f;
      p_vkGetPhysicalDeviceQueueFamilyProperties(vk_gpu, &nqf, qf);
      for (f = 0; f < nqf && !(qf[f].queueFlags & VK_QUEUE_GRAPHICS_BIT); f++)
         ;
      memset(&qci, 0, sizeof(qci));
      qci.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
      qci.queueFamilyIndex = f;
      qci.queueCount = 1;
      qci.pQueuePriorities = &prio;
      memset(&dci, 0, sizeof(dci));
      dci.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO;
      dci.queueCreateInfoCount = 1;
      dci.pQueueCreateInfos = &qci;
      if (p_vkCreateDevice(vk_gpu, &dci, NULL, &context.device) != VK_SUCCESS)
         return 0;
      context.gpu = vk_gpu;
      context.queue_family_index = f;
      p_vkGetDeviceQueue = (PFN_vkGetDeviceQueue)
         p_vkGetDeviceProcAddr(context.device, "vkGetDeviceQueue");
      p_vkGetDeviceQueue(context.device, f, 0, &context.queue);
   }
   vk_device = context.device;
   vk_queue = context.queue;
   vk_queue_family = context.queue_family_index;
#define DFN(n) p_##n = (PFN_##n)p_vkGetDeviceProcAddr(vk_device, #n)
   DFN(vkDestroyDevice);
   DFN(vkCreateCommandPool);
   DFN(vkDestroyCommandPool);
   DFN(vkAllocateCommandBuffers);
   DFN(vkBeginCommandBuffer);
   DFN(vkEndCommandBuffer);
   DFN(vkCmdPipelineBarrier);
   DFN(vkCmdCopyImageToBuffer);
   DFN(vkQueueSubmit);
   DFN(vkCreateFence);
   DFN(vkDestroyFence);
   DFN(vkWaitForFences);
   DFN(vkResetFences);
   DFN(vkCreateBuffer);
   DFN(vkDestroyBuffer);
   DFN(vkGetBufferMemoryRequirements);
   DFN(vkAllocateMemory);
   DFN(vkFreeMemory);
   DFN(vkBindBufferMemory);
   DFN(vkMapMemory);
   DFN(vkUnmapMemory);
   DFN(vkDeviceWaitIdle);
   DFN(vkCreateQueryPool);
   DFN(vkDestroyQueryPool);
   DFN(vkCmdResetQueryPool);
   DFN(vkCmdWriteTimestamp);
   DFN(vkGetQueryPoolResults);
#undef DFN
   if (stutter)
   {
      VkPhysicalDeviceProperties props;
      VkQueueFamilyProperties qf[16];
      uint32_t nqf = 16;
      p_vkGetPhysicalDeviceProperties = (PFN_vkGetPhysicalDeviceProperties)
         p_vkGetInstanceProcAddr(vk_instance, "vkGetPhysicalDeviceProperties");
      p_vkGetPhysicalDeviceProperties(vk_gpu, &props);
      p_vkGetPhysicalDeviceQueueFamilyProperties(vk_gpu, &nqf, qf);
      if (vk_queue_family < nqf && qf[vk_queue_family].timestampValidBits)
      {
         VkQueryPoolCreateInfo qci;
         memset(&qci, 0, sizeof(qci));
         qci.sType = VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO;
         qci.queryType = VK_QUERY_TYPE_TIMESTAMP;
         qci.queryCount = VK_SYNC_INDICES;
         if (p_vkCreateQueryPool(vk_device, &qci, NULL, &vk_ts_pool) ==
               VK_SUCCESS)
            vk_ts_period_ns = props.limits.timestampPeriod;
      }
      if (!vk_ts_period_ns)
         fprintf(stderr, "harness: the queue has no timestamps: no GPU "
               "frame times\n");
   }

   {
      VkCommandPoolCreateInfo pci;
      VkCommandBufferAllocateInfo cai;
      VkFenceCreateInfo fci;
      memset(&pci, 0, sizeof(pci));
      pci.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
      pci.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
      pci.queueFamilyIndex = vk_queue_family;
      p_vkCreateCommandPool(vk_device, &pci, NULL, &vk_pool);
      memset(&cai, 0, sizeof(cai));
      cai.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
      cai.commandPool = vk_pool;
      cai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
      cai.commandBufferCount = VK_SYNC_INDICES;
      p_vkAllocateCommandBuffers(vk_device, &cai, vk_cmd);
      memset(&fci, 0, sizeof(fci));
      fci.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
      for (i = 0; i < VK_SYNC_INDICES; i++)
      {
         p_vkCreateFence(vk_device, &fci, NULL, &vk_fence[i]);
      }
   }

   memset(&vk_iface, 0, sizeof(vk_iface));
   vk_iface.interface_type = RETRO_HW_RENDER_INTERFACE_VULKAN;
   vk_iface.interface_version = RETRO_HW_RENDER_INTERFACE_VULKAN_VERSION;
   vk_iface.handle = &vk_iface;
   vk_iface.instance = vk_instance;
   vk_iface.gpu = vk_gpu;
   vk_iface.device = vk_device;
   vk_iface.get_device_proc_addr = p_vkGetDeviceProcAddr;
   vk_iface.get_instance_proc_addr = p_vkGetInstanceProcAddr;
   vk_iface.queue = vk_queue;
   vk_iface.queue_index = vk_queue_family;
   vk_iface.set_image = vk_set_image;
   vk_iface.get_sync_index = vk_get_sync_index;
   vk_iface.get_sync_index_mask = vk_get_sync_index_mask;
   vk_iface.set_command_buffers = vk_set_command_buffers;
   vk_iface.wait_sync_index = vk_wait_sync_index;
   vk_iface.lock_queue = vk_lock;
   vk_iface.unlock_queue = vk_unlock;
   vk_iface.set_signal_semaphore = vk_set_signal_semaphore;
   return 1;
}

/* A frame handed over: as RetroArch's vulkan driver, a command buffer of
 * this sync index that reads the core's image, submitted after the
 * semaphores set_image gave, then on to the next index, whose last frame
 * is waited for (the swapchain's fence). The pixels, when wanted, are read
 * once this frame's fence has signalled. */
/* Called only after this slot's fence completes. Timing-only runs need no
 * mapped buffers; captures grow each slot to the actual output dimensions. */
static void vk_ensure_readback(unsigned i, VkDeviceSize bytes)
{
   VkBufferCreateInfo bci;
   VkMemoryRequirements req;
   VkMemoryAllocateInfo mai;
   if (vk_readback_size[i] >= bytes)
      return;
   if (vk_readback_ptr[i])
      p_vkUnmapMemory(vk_device, vk_readback_mem[i]);
   p_vkDestroyBuffer(vk_device, vk_readback[i], NULL);
   p_vkFreeMemory(vk_device, vk_readback_mem[i], NULL);
   vk_readback[i] = VK_NULL_HANDLE;
   vk_readback_mem[i] = VK_NULL_HANDLE;
   vk_readback_ptr[i] = NULL;
   memset(&bci, 0, sizeof(bci));
   bci.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
   bci.size = bytes;
   bci.usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT;
   if (p_vkCreateBuffer(vk_device, &bci, NULL, &vk_readback[i]) != VK_SUCCESS)
      goto fail;
   p_vkGetBufferMemoryRequirements(vk_device, vk_readback[i], &req);
   memset(&mai, 0, sizeof(mai));
   mai.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
   mai.allocationSize = req.size;
   mai.memoryTypeIndex = vk_memory_type(req.memoryTypeBits,
         VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
   if (p_vkAllocateMemory(vk_device, &mai, NULL, &vk_readback_mem[i]) != VK_SUCCESS ||
       p_vkBindBufferMemory(vk_device, vk_readback[i], vk_readback_mem[i], 0) != VK_SUCCESS ||
       p_vkMapMemory(vk_device, vk_readback_mem[i], 0, VK_WHOLE_SIZE, 0,
          (void **)&vk_readback_ptr[i]) != VK_SUCCESS)
      goto fail;
   vk_readback_size[i] = bytes;
   vk_readback_allocations++;
   if (bytes > vk_readback_max) vk_readback_max = bytes;
   return;
fail:
   fprintf(stderr, "harness: Vulkan readback allocation failed (%" PRIu64 " bytes)\n",
         (uint64_t)bytes);
   exit(1);
}

static void vk_frame(unsigned w, unsigned h, unsigned char **px_out)
{
   unsigned i = vk_sync_index;
   VkCommandBufferBeginInfo bi;
   VkImageMemoryBarrier b;
   VkBufferImageCopy region;
   VkSubmitInfo si;
   VkPipelineStageFlags stages[8];
   unsigned k;

   if (px_out)
      *px_out = NULL;
   if (!vk_image)
   {
      if (px_out)
      {
         fprintf(stderr, "harness: requested Vulkan capture has no image\n");
         exit(1);
      }
      return;
   }
   if (px_out && (!w || !h || (size_t)w > SIZE_MAX / 4 / h))
   {
      fprintf(stderr, "harness: invalid Vulkan capture size %ux%u\n", w, h);
      exit(1);
   }
   vk_wait_fence(i);
   if (px_out)
      vk_ensure_readback(i, (VkDeviceSize)w * h * 4);
   if (vk_ts_period_ns)
      vk_ts_collect(i);
   memset(&bi, 0, sizeof(bi));
   bi.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
   bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
   p_vkBeginCommandBuffer(vk_cmd[i], &bi);
   if (vk_ts_period_ns)
      p_vkCmdResetQueryPool(vk_cmd[i], vk_ts_pool, i, 1);
   if (px_out)
   {
      memset(&b, 0, sizeof(b));
      b.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
      b.srcAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT |
         VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
      b.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
      b.oldLayout = vk_image->image_layout;
      b.newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
      b.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
      b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
      b.image = vk_image->create_info.image;
      b.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
      b.subresourceRange.levelCount = 1;
      b.subresourceRange.layerCount = 1;
      p_vkCmdPipelineBarrier(vk_cmd[i], VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,
            VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, NULL, 0, NULL, 1, &b);
      memset(&region, 0, sizeof(region));
      region.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
      region.imageSubresource.layerCount = 1;
      region.imageExtent.width = w;
      region.imageExtent.height = h;
      region.imageExtent.depth = 1;
      p_vkCmdCopyImageToBuffer(vk_cmd[i], b.image,
            VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, vk_readback[i], 1, &region);
      b.srcAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
      b.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
      b.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
      b.newLayout = vk_image->image_layout;
      p_vkCmdPipelineBarrier(vk_cmd[i], VK_PIPELINE_STAGE_TRANSFER_BIT,
            VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, 0, 0, NULL, 0, NULL, 1, &b);
   }
   if (vk_ts_period_ns)
   {
      /* Completion marker after the core's frame, and the optional
       * explicit readback. Timing-only runs never transfer image pixels. */
      p_vkCmdWriteTimestamp(vk_cmd[i], VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT,
            vk_ts_pool, i);
      vk_ts_pending[i] = 1;
      vk_ts_run[i] = run_no_cb;
   }
   p_vkEndCommandBuffer(vk_cmd[i]);

   memset(&si, 0, sizeof(si));
   si.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
   si.commandBufferCount = 1;
   si.pCommandBuffers = &vk_cmd[i];
   for (k = 0; k < vk_num_wait_sems; k++)
      stages[k] = VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;
   si.waitSemaphoreCount = vk_num_wait_sems;
   si.pWaitSemaphores = vk_wait_sems;
   si.pWaitDstStageMask = stages;
   vk_num_wait_sems = 0; /* consumed, as RetroArch consumes them */
   if (vk_signal_sem != VK_NULL_HANDLE)
   {
      si.signalSemaphoreCount = 1;
      si.pSignalSemaphores = &vk_signal_sem;
   }
   vk_lock(NULL);
   p_vkQueueSubmit(vk_queue, 1, &si, vk_fence[i]);
   vk_unlock(NULL);
   vk_signal_sem = VK_NULL_HANDLE;
   vk_fence_pending[i] = 1;

   if (px_out)
   {
      vk_wait_fence(i);
      *px_out = vk_readback_ptr[i];
   }
   vk_sync_index = (i + 1) % VK_SYNC_INDICES;
   vk_wait_fence(vk_sync_index);
}

/* what vk_read_input reads with, until vk_teardown */
static VkCommandBuffer vk_in_cmd;
static VkFence vk_in_fence;
static VkBuffer vk_in_buf;
static VkDeviceMemory vk_in_mem;
static unsigned char *vk_in_ptr;
static VkDeviceSize vk_in_size;

/* One of the images the core handed the upscaler (set_inputs), copied out
 * on the frontend's queue behind the frame's own commands, as a frontend's
 * upscaler reads it: bytes a pixel of the aspect. */
static const unsigned char *vk_read_input(
      const struct retro_hw_upscaler_image *img, VkImageAspectFlags aspect,
      VkImageAspectFlags all, unsigned bytes)
{
   VkCommandBuffer cmd = vk_in_cmd;
   VkFence fence = vk_in_fence;
   VkBuffer buf = vk_in_buf;
   VkDeviceMemory mem = vk_in_mem;
   unsigned char *ptr = vk_in_ptr;
   VkDeviceSize size = vk_in_size;
   VkDeviceSize need = (VkDeviceSize)img->width * img->height * bytes;
   VkCommandBufferBeginInfo bi;
   VkImageMemoryBarrier b;
   VkBufferImageCopy region;
   VkSubmitInfo si;

   if (!cmd)
   {
      VkCommandBufferAllocateInfo cai;
      VkFenceCreateInfo fci;
      memset(&cai, 0, sizeof(cai));
      cai.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
      cai.commandPool = vk_pool;
      cai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
      cai.commandBufferCount = 1;
      p_vkAllocateCommandBuffers(vk_device, &cai, &cmd);
      memset(&fci, 0, sizeof(fci));
      fci.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
      p_vkCreateFence(vk_device, &fci, NULL, &fence);
      vk_in_cmd = cmd;
      vk_in_fence = fence;
   }
   if (size < need)
   {
      VkBufferCreateInfo bci;
      VkMemoryRequirements req;
      VkMemoryAllocateInfo mai;
      if (ptr)
         p_vkUnmapMemory(vk_device, mem);
      p_vkDestroyBuffer(vk_device, buf, NULL);
      p_vkFreeMemory(vk_device, mem, NULL);
      memset(&bci, 0, sizeof(bci));
      bci.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
      bci.size = need;
      bci.usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT;
      p_vkCreateBuffer(vk_device, &bci, NULL, &buf);
      p_vkGetBufferMemoryRequirements(vk_device, buf, &req);
      memset(&mai, 0, sizeof(mai));
      mai.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
      mai.allocationSize = req.size;
      mai.memoryTypeIndex = vk_memory_type(req.memoryTypeBits,
            VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT
            | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
      if (p_vkAllocateMemory(vk_device, &mai, NULL, &mem) != VK_SUCCESS
            || p_vkBindBufferMemory(vk_device, buf, mem, 0) != VK_SUCCESS
            || p_vkMapMemory(vk_device, mem, 0, VK_WHOLE_SIZE, 0,
               (void **)&ptr) != VK_SUCCESS)
      {
         fprintf(stderr, "harness: no memory to read an upscaler input\n");
         exit(1);
      }
      vk_in_buf = buf;
      vk_in_mem = mem;
      vk_in_ptr = ptr;
      vk_in_size = need;
   }
   memset(&bi, 0, sizeof(bi));
   bi.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
   bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
   p_vkBeginCommandBuffer(cmd, &bi);
   memset(&b, 0, sizeof(b));
   b.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
   b.srcAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT;
   b.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
   b.oldLayout = (VkImageLayout)img->state;
   b.newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
   b.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
   b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
   b.image = (VkImage)img->image;
   b.subresourceRange.aspectMask = all;
   b.subresourceRange.levelCount = 1;
   b.subresourceRange.layerCount = 1;
   p_vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,
         VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, NULL, 0, NULL, 1, &b);
   memset(&region, 0, sizeof(region));
   region.imageSubresource.aspectMask = aspect;
   region.imageSubresource.layerCount = 1;
   region.imageExtent.width = img->width;
   region.imageExtent.height = img->height;
   region.imageExtent.depth = 1;
   p_vkCmdCopyImageToBuffer(cmd, b.image,
         VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, buf, 1, &region);
   b.srcAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
   b.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
   b.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
   b.newLayout = (VkImageLayout)img->state;
   p_vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT,
         VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, NULL, 0, NULL, 1, &b);
   p_vkEndCommandBuffer(cmd);
   memset(&si, 0, sizeof(si));
   si.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
   si.commandBufferCount = 1;
   si.pCommandBuffers = &cmd;
   vk_lock(NULL);
   p_vkQueueSubmit(vk_queue, 1, &si, fence);
   vk_unlock(NULL);
   p_vkWaitForFences(vk_device, 1, &fence, VK_TRUE, UINT64_MAX);
   p_vkResetFences(vk_device, 1, &fence);
   return ptr;
}

/* The motion vectors a frame handed the upscaler, where one was asked
 * for, and whether its depth there is the far plane's or nearer */
static void vk_frame_inputs(unsigned w, unsigned h)
{
   int k;
   for (k = 0; k < nmv; k++)
   {
      const unsigned char *t;
      VkFormat zf = (VkFormat)up_inputs.depth.format;
      VkImageAspectFlags za = VK_IMAGE_ASPECT_DEPTH_BIT;
      unsigned zb = zf == VK_FORMAT_D16_UNORM ? 2 : 4;
      uint32_t z = 0, zmax;
      if (run_no_cb < mv_at[k] || mv_done[k] || !up_have
            || !up_inputs.motion_vectors.image || !up_inputs.depth.image
            || up_inputs.motion_vectors.width != w
            || up_inputs.motion_vectors.height != h
            || up_inputs.depth.width != w || up_inputs.depth.height != h
            || up_inputs.motion_vectors.format != VK_FORMAT_R16G16_SFLOAT
            || !up_inputs.motion_vectors.view || !up_inputs.depth.view)
         continue;
      t = vk_read_input(&up_inputs.motion_vectors, VK_IMAGE_ASPECT_COLOR_BIT,
            VK_IMAGE_ASPECT_COLOR_BIT, 4)
         + ((size_t)mv_y[k] * w + mv_x[k]) * 4;
      mv_val[k][0] = half_to_float(t[0] | (t[1] << 8));
      mv_val[k][1] = half_to_float(t[2] | (t[3] << 8));
      if (zf == VK_FORMAT_D24_UNORM_S8_UINT
            || zf == VK_FORMAT_D32_SFLOAT_S8_UINT
            || zf == VK_FORMAT_D16_UNORM_S8_UINT)
         za |= VK_IMAGE_ASPECT_STENCIL_BIT;
      t = vk_read_input(&up_inputs.depth, VK_IMAGE_ASPECT_DEPTH_BIT, za, zb)
         + ((size_t)mv_y[k] * w + mv_x[k]) * zb;
      memcpy(&z, t, zb);
      if (zf == VK_FORMAT_D32_SFLOAT_S8_UINT || zf == VK_FORMAT_D32_SFLOAT)
      {
         float f;
         memcpy(&f, &z, 4);
         mv_depth[k] = f >= 1.0f ? 1 : 2;
      }
      else
      {
         zmax = zb == 2 ? 0xffffu : 0xffffffu;
         mv_depth[k] = (z & zmax) == zmax ? 1 : 2;
      }
      mv_done[k] = 1;
   }
   up_have = 0;
}

/* --stutter: the statistics of a series of times (us), run-indexed, with
 * -1 for runs without one */
static int cmp_i64(const void *a, const void *b)
{
   int64_t x = *(const int64_t *)a, y = *(const int64_t *)b;
   return x < y ? -1 : x > y;
}

static void st_report(const char *what, const int64_t *t, int n)
{
   int64_t *sorted = (int64_t *)malloc((size_t)n * sizeof(*sorted));
   int m = 0, i, k, spikes = 0;
   double mean = 0.0;
   int64_t p50, p99, mx;
   int worst[5];
   if (!sorted)
      return;
   for (i = 0; i < n; i++)
      if (t[i] >= 0)
      {
         sorted[m++] = t[i];
         mean += (double)t[i];
      }
   if (m == 0)
   {
      printf("stutter %s: no samples\n", what);
      free(sorted);
      return;
   }
   qsort(sorted, (size_t)m, sizeof(*sorted), cmp_i64);
   mean /= m;
   p50 = sorted[m / 2];
   p99 = sorted[(m * 99 + 99) / 100 - 1];
   mx = sorted[m - 1];
   for (i = 0; i < n; i++)
      if (t[i] > 2 * p50)
         spikes++;
   /* the five worst runs, by run number of their time */
   for (k = 0; k < 5; k++)
   {
      int w = -1;
      for (i = 0; i < n; i++)
      {
         int j, seen = 0;
         if (t[i] < 0)
            continue;
         for (j = 0; j < k; j++)
            if (worst[j] == i)
               seen = 1;
         if (!seen && (w < 0 || t[i] > t[w]))
            w = i;
      }
      worst[k] = w;
   }
   printf("stutter %s: n=%d mean=%.2f p50=%.2f p99=%.2f max=%.2f "
         "spikes(>2xp50)=%d worst=[", what, m, mean / 1000.0, p50 / 1000.0,
         p99 / 1000.0, mx / 1000.0, spikes);
   for (k = 0; k < 5 && worst[k] >= 0; k++)
      printf("%s%d:%.2f", k ? " " : "", worst[k], t[worst[k]] / 1000.0);
   printf("]\n");
   free(sorted);
}

static void vk_teardown(void)
{
   unsigned i;
   if (!vk_device)
      return;
   p_vkDeviceWaitIdle(vk_device);
   for (i = 0; i < VK_SYNC_INDICES; i++)
   {
      if (vk_ts_period_ns)
         vk_ts_collect(i);
      p_vkDestroyFence(vk_device, vk_fence[i], NULL);
      if (vk_readback_ptr[i])
         p_vkUnmapMemory(vk_device, vk_readback_mem[i]);
      p_vkDestroyBuffer(vk_device, vk_readback[i], NULL);
      p_vkFreeMemory(vk_device, vk_readback_mem[i], NULL);
   }
   if (vk_in_fence)
      p_vkDestroyFence(vk_device, vk_in_fence, NULL);
   if (vk_in_ptr)
      p_vkUnmapMemory(vk_device, vk_in_mem);
   p_vkDestroyBuffer(vk_device, vk_in_buf, NULL);
   p_vkFreeMemory(vk_device, vk_in_mem, NULL);
   p_vkDestroyCommandPool(vk_device, vk_pool, NULL);
   if (vk_ts_pool)
      p_vkDestroyQueryPool(vk_device, vk_ts_pool, NULL);
   if (vk_nego && vk_nego->destroy_device)
      vk_nego->destroy_device();
   p_vkDestroyDevice(vk_device, NULL);
   p_vkDestroyInstance(vk_instance, NULL);
   printf("vulkan_readback_allocations=%u max_bytes=%" PRIu64 "\n",
         vk_readback_allocations, (uint64_t)vk_readback_max);
   vk_device = VK_NULL_HANDLE;
   vk_instance = VK_NULL_HANDLE;
   vk_gpu = VK_NULL_HANDLE;
   vk_queue = VK_NULL_HANDLE;
   vk_pool = VK_NULL_HANDLE;
   vk_ts_pool = VK_NULL_HANDLE;
   vk_ts_period_ns = 0;
   vk_image = NULL;
   vk_sync_index = vk_num_wait_sems = 0;
   vk_signal_sem = VK_NULL_HANDLE;
   memset(vk_cmd, 0, sizeof(vk_cmd));
   memset(vk_fence, 0, sizeof(vk_fence));
   memset(vk_fence_pending, 0, sizeof(vk_fence_pending));
   memset(vk_readback, 0, sizeof(vk_readback));
   memset(vk_readback_mem, 0, sizeof(vk_readback_mem));
   memset(vk_readback_ptr, 0, sizeof(vk_readback_ptr));
   memset(vk_readback_size, 0, sizeof(vk_readback_size));
   memset(vk_ts_pending, 0, sizeof(vk_ts_pending));
#ifdef _WIN32
   DeleteCriticalSection(&vk_queue_lock);
   FreeLibrary((HMODULE)vk_lib);
#else
   dlclose(vk_lib);
#endif
   vk_lib = NULL;
}

/* Read-only URI provider for exercising the core's frontend-VFS path with
 * the same files as native I/O. Seek follows the VFS status-code contract. */
struct retro_vfs_file_handle { FILE *fp; int64_t size; };
static uint64_t vfs_read_limit;

static int vfs_seek_file(FILE *fp, int64_t offset, int whence)
{
#ifdef _WIN32
   return _fseeki64(fp, offset, whence);
#else
   return fseeko(fp, (off_t)offset, whence);
#endif
}

static struct retro_vfs_file_handle *RETRO_CALLCONV vfs_open_file(
      const char *path, unsigned mode, unsigned hints)
{
   struct retro_vfs_file_handle *h;
   FILE *fp;
   int64_t size;
   (void)hints;
   if (mode != RETRO_VFS_FILE_ACCESS_READ)
      return NULL;
   if (!strncmp(path, "content://", 10))
      path += 10;
   else if (!strncmp(path, "saf://", 6))
      path += 6;
   else
      return NULL;
   fp = fopen(path, "rb");
   if (!fp)
      return NULL;
   if (vfs_seek_file(fp, 0, SEEK_END))
      goto fail;
#ifdef _WIN32
   size = _ftelli64(fp);
#else
   size = ftello(fp);
#endif
   if (size < 0 || vfs_seek_file(fp, 0, SEEK_SET))
      goto fail;
   h = malloc(sizeof(*h));
   if (!h)
      goto fail;
   h->fp = fp;
   h->size = size;
   return h;
fail:
   fclose(fp);
   return NULL;
}

static int RETRO_CALLCONV vfs_close_file(struct retro_vfs_file_handle *h)
{
   int ret = fclose(h->fp);
   free(h);
   return ret;
}

static int64_t RETRO_CALLCONV vfs_size_file(struct retro_vfs_file_handle *h)
{
   return h->size;
}

static int64_t RETRO_CALLCONV vfs_seek(
      struct retro_vfs_file_handle *h, int64_t offset, int where)
{
   int whence = where == RETRO_VFS_SEEK_POSITION_START ? SEEK_SET :
      where == RETRO_VFS_SEEK_POSITION_CURRENT ? SEEK_CUR : SEEK_END;
   return vfs_seek_file(h->fp, offset, whence);
}

static int64_t RETRO_CALLCONV vfs_read_file(
      struct retro_vfs_file_handle *h, void *data, uint64_t len)
{
   size_t got;
   if (len > SIZE_MAX)
      return -1;
   if (vfs_read_limit && len > vfs_read_limit)
      len = vfs_read_limit;
   got = fread(data, 1, (size_t)len, h->fp);
   return ferror(h->fp) ? -1 : (int64_t)got;
}

static struct retro_vfs_interface test_vfs = {
   .open = vfs_open_file, .close = vfs_close_file, .size = vfs_size_file,
   .seek = vfs_seek, .read = vfs_read_file
};

static bool env_cb(unsigned cmd, void *data)
{
   switch (cmd & ~RETRO_ENVIRONMENT_EXPERIMENTAL)
   {
      case RETRO_ENVIRONMENT_GET_LOG_INTERFACE:
         ((struct retro_log_callback *)data)->log = log_cb;
         return true;
      case RETRO_ENVIRONMENT_GET_VFS_INTERFACE & ~RETRO_ENVIRONMENT_EXPERIMENTAL:
      {
         struct retro_vfs_interface_info *info = data;
         if (info->required_interface_version > 3)
            return false;
         info->iface = &test_vfs;
         return true;
      }
      case RETRO_ENVIRONMENT_GET_SYSTEM_DIRECTORY:
      case RETRO_ENVIRONMENT_GET_SAVE_DIRECTORY:
         *(const char **)data = sysdir;
         return true;
      case RETRO_ENVIRONMENT_SET_PIXEL_FORMAT:
      case RETRO_ENVIRONMENT_GET_INPUT_BITMASKS:
         /* as RetroArch: the core reads the pad's buttons as one mask */
         return true;
      case RETRO_ENVIRONMENT_SET_CONTROLLER_INFO:
      {
         /* as RetroArch: a port's device is the first the core offers,
          * and only an analog one gets analog reads answered */
         const struct retro_controller_info *ci = data;
         unsigned p;
         for (p = 0; p < 4 && ci[p].types; p++)
            port_analog[p] = ci[p].num_types &&
               (ci[p].types[0].id & 0xff) == RETRO_DEVICE_ANALOG;
         return true;
      }
      case RETRO_ENVIRONMENT_SET_INPUT_DESCRIPTORS:
      case RETRO_ENVIRONMENT_SET_SUPPORT_NO_GAME:
      case RETRO_ENVIRONMENT_SET_CORE_OPTIONS_V2:
      case RETRO_ENVIRONMENT_SET_CORE_OPTIONS_V2_INTL:
      case RETRO_ENVIRONMENT_SET_GEOMETRY:
      case RETRO_ENVIRONMENT_SET_SYSTEM_AV_INFO:
      case RETRO_ENVIRONMENT_SET_CORE_OPTIONS_DISPLAY:
      case RETRO_ENVIRONMENT_SET_HW_SHARED_CONTEXT:
         return true;
      case RETRO_ENVIRONMENT_GET_CORE_OPTIONS_VERSION:
         *(unsigned *)data = 2;
         return true;
      case RETRO_ENVIRONMENT_GET_PREFERRED_HW_RENDER:
         *(unsigned *)data = use_metal ? RETRO_HW_CONTEXT_METAL
                           : use_d3d9 ? RETRO_HW_CONTEXT_D3D9
                           : use_d3d12 ? RETRO_HW_CONTEXT_D3D12
                           : use_d3d11 ? RETRO_HW_CONTEXT_D3D11
                           : use_vulkan ? RETRO_HW_CONTEXT_VULKAN
                                        : RETRO_HW_CONTEXT_OPENGL_CORE;
         /* as RetroArch with driver switching disabled, which this is
          * (SET_HW_RENDER takes one context type): the driver's context
          * written, and false */
         return false;
      case RETRO_ENVIRONMENT_SET_HW_RENDER:
      {
         struct retro_hw_render_callback *cb =
            (struct retro_hw_render_callback *)data;
         if (cb->context_type != (use_metal ? RETRO_HW_CONTEXT_METAL
                                : use_d3d9 ? RETRO_HW_CONTEXT_D3D9
                                : use_d3d12 ? RETRO_HW_CONTEXT_D3D12
                                : use_d3d11 ? RETRO_HW_CONTEXT_D3D11
                                : use_vulkan ? RETRO_HW_CONTEXT_VULKAN
                                             : RETRO_HW_CONTEXT_OPENGL_CORE))
            return false;
         hw = *cb;
         if (!use_vulkan && !use_d3d11)
         {
            cb->get_current_framebuffer = get_fb;
            cb->get_proc_address = get_proc;
            hw.get_current_framebuffer = get_fb;
            hw.get_proc_address = get_proc;
         }
         have_hw = 1;
         return true;
      }
      case RETRO_ENVIRONMENT_SET_HW_RENDER_CONTEXT_NEGOTIATION_INTERFACE &
           ~RETRO_ENVIRONMENT_EXPERIMENTAL:
      {
         const struct retro_hw_render_context_negotiation_interface *n = data;
#ifdef _WIN32
         if (use_d3d12 && !d12_v1 && n->interface_type ==
               RETRO_HW_RENDER_CONTEXT_NEGOTIATION_INTERFACE_D3D12)
         {
            d12_wants_v2 = ((const struct
                     retro_hw_render_context_negotiation_interface_d3d12 *)n)
               ->max_render_interface_version >= 2;
            return true;
         }
#endif
         if (!use_vulkan || vulkan_refuse_negotiation || n->interface_type !=
               RETRO_HW_RENDER_CONTEXT_NEGOTIATION_INTERFACE_VULKAN)
            return false;
         vk_nego = data;
         return true;
      }
      case RETRO_ENVIRONMENT_GET_HW_RENDER_CONTEXT_NEGOTIATION_INTERFACE_SUPPORT &
           ~RETRO_ENVIRONMENT_EXPERIMENTAL:
      {
         /* as RetroArch: the version it knows; a v1 frontend did not have
          * this call at all */
         struct retro_hw_render_context_negotiation_interface *n = data;
#ifdef _WIN32
         if (use_d3d12 && !d12_v1 && n->interface_type ==
               RETRO_HW_RENDER_CONTEXT_NEGOTIATION_INTERFACE_D3D12)
         {
            n->interface_version =
               RETRO_HW_RENDER_CONTEXT_NEGOTIATION_INTERFACE_D3D12_VERSION;
            return true;
         }
#endif
         if (!use_vulkan || vulkan_v1 || n->interface_type !=
               RETRO_HW_RENDER_CONTEXT_NEGOTIATION_INTERFACE_VULKAN)
            return false;
         n->interface_version =
            RETRO_HW_RENDER_CONTEXT_NEGOTIATION_INTERFACE_VULKAN_VERSION;
         return true;
      }
      case RETRO_ENVIRONMENT_GET_HW_RENDER_UPSCALER_INTERFACE &
           ~RETRO_ENVIRONMENT_EXPERIMENTAL:
         if (!use_upscaler || !(use_d3d12 || use_vulkan))
            return false;
         *(const struct retro_hw_render_upscaler_interface **)data =
            &up_iface;
         return true;
      case RETRO_ENVIRONMENT_GET_HW_RENDER_INTERFACE &
           ~RETRO_ENVIRONMENT_EXPERIMENTAL:
#ifdef _WIN32
         if (use_d3d9 && d9_dev)
         {
            *(const struct retro_hw_render_interface **)data =
               (const struct retro_hw_render_interface *)&d9_iface;
            return true;
         }
         if (use_d3d9)
            return false;
         if (use_d3d12 && d12_dev)
         {
            if (d12_wants_v2)
            {
               d12_iface.interface_version =
                  RETRO_HW_RENDER_INTERFACE_D3D12_VERSION_2;
               d12_iface.get_sync_index = d12_get_sync_index;
               d12_iface.get_sync_index_mask = d12_get_sync_index_mask;
               d12_iface.wait_sync_index = d12_wait_sync_index;
               d12_iface.set_texture_fenced = d12_set_texture_fenced;
            }
            *(const struct retro_hw_render_interface **)data =
               (const struct retro_hw_render_interface *)&d12_iface;
            return true;
         }
         if (use_d3d11 && d11_dev)
         {
            *(const struct retro_hw_render_interface **)data =
               (const struct retro_hw_render_interface *)&d11_iface;
            return true;
         }
#endif
#ifndef _WIN32
         if (use_metal)
         {
            *(const struct retro_hw_render_interface **)data =
               (const struct retro_hw_render_interface *)&mt_iface;
            return true;
         }
#endif
         if (!use_vulkan || !vk_device)
            return false;
         *(const struct retro_hw_render_interface **)data =
            (const struct retro_hw_render_interface *)&vk_iface;
         return true;
      case RETRO_ENVIRONMENT_GET_VARIABLE:
      {
         struct retro_variable *v = (struct retro_variable *)data;
         int i;
         for (i = 0; i < nopts; i++)
            if (!strcmp(opts[i].key, v->key))
            {
               v->value = opts[i].val;
               return true;
            }
         v->value = NULL;
         return false;
      }
      case RETRO_ENVIRONMENT_GET_VARIABLE_UPDATE:
         *(bool *)data = opts_dirty;
         opts_dirty = 0;
         return true;
      case RETRO_ENVIRONMENT_GET_RUMBLE_INTERFACE:
         ((struct retro_rumble_interface *)data)->set_rumble_state = set_rumble;
         return true;
      case RETRO_ENVIRONMENT_SET_KEYBOARD_CALLBACK:
         kb_cb = ((struct retro_keyboard_callback *)data)->callback;
         return true;
      case RETRO_ENVIRONMENT_GET_MESSAGE_INTERFACE_VERSION:
         *(unsigned *)data = 1;
         return true;
      case RETRO_ENVIRONMENT_SET_MESSAGE_EXT:
         fprintf(stderr, "[msg] %s\n",
               ((const struct retro_message_ext *)data)->msg);
         return true;
      case RETRO_ENVIRONMENT_SET_MESSAGE:
         fprintf(stderr, "[msg] %s\n",
               ((const struct retro_message *)data)->msg);
         return true;
      case RETRO_ENVIRONMENT_GET_FASTFORWARDING:
         *(bool *)data = false;
         return true;
      default:
         return false;
   }
}

static void sample_pixels(const unsigned char *px, unsigned w, unsigned h,
                          int flipped)
{
   for (int k = 0; k < npixels; k++)
   {
      if (pixel_x[k] < 0)
         continue;
      if ((unsigned)pixel_x[k] >= w || (unsigned)pixel_y[k] >= h)
      {
         pixel_shown[k] = -1;
         continue;
      }
      unsigned y = flipped ? h - 1 - pixel_y[k] : pixel_y[k];
      const unsigned char *c = px + ((size_t)y * w + pixel_x[k]) * 4;
      pixel_shown[k] = ((long)c[0] << 16) | (c[1] << 8) | c[2];
   }
}

/* Run-Ahead's hidden runs: their audio and video go nowhere */
static int hidden_run;

static void video_cb(const void *data, unsigned w, unsigned h, size_t pitch)
{
   (void)pitch;
   if (hidden_run)
      return;
   if (!data)
   {
      run_video_dupe++;
      return;
   }
   run_video++;
   last_w = w;
   last_h = h;
   if (use_d3d11 || (use_vulkan && data == RETRO_HW_FRAME_BUFFER_VALID))
   {
      unsigned char *vpx = NULL;
#ifdef _WIN32
      if (use_d3d12 && data == RETRO_HW_FRAME_BUFFER_VALID)
      {
         int k;
         d12_frame(w, h, &vpx);
         up_w = w;
         up_h = h;
         /* the frame's motion vectors, where one was asked for */
         for (k = 0; k < nmv; k++)
         {
            static unsigned char *mv;
            static size_t mv_cap;
            size_t need = (size_t)w * h * 4;
            const unsigned char *t;
            if (run_no_cb < mv_at[k] || mv_done[k] || !up_have
                  || !up_inputs.motion_vectors.image
                  || !up_inputs.depth.image)
               continue;
            if (need > mv_cap)
            {
               mv = (unsigned char *)realloc(mv, need);
               mv_cap = need;
            }
            d12_read((ID3D12Resource *)(uintptr_t)
                  up_inputs.motion_vectors.image, w, h, 4, mv);
            t = mv + ((size_t)mv_y[k] * w + mv_x[k]) * 4;
            mv_val[k][0] = half_to_float(t[0] | (t[1] << 8));
            mv_val[k][1] = half_to_float(t[2] | (t[3] << 8));
            mv_done[k] = 1;
         }
         up_have = 0;
      }
      else if (use_d3d9)
         d9_frame(data, w, h, pitch, &vpx);
      else if (use_d3d11)
         d11_frame(data, w, h, pitch, &vpx);
      else
#else
      if (use_metal)
         mt_frame(w, h, &vpx);
      else
#endif
      {
         vk_frame(w, h, hash_video ? &vpx : NULL);
         if (use_upscaler && data == RETRO_HW_FRAME_BUFFER_VALID)
         {
            up_w = w;
            up_h = h;
            vk_frame_inputs(w, h);
         }
      }
      if (!hash_video || !vpx)
         return;
      video_hash = fnv(video_hash, vpx, (size_t)w * h * 4);
      sample_pixels(vpx, w, h, 0);
      shown_keep(vpx, w, h, 0);
      {
         const unsigned char *c = vpx + ((size_t)(h / 2) * w + w / 2) * 4;
         shown_px = ((long)c[0] << 16) | (c[1] << 8) | c[2];
      }
      for (int k = 0; k < nshots; k++)
      {
         /* the frame is top row first already */
         FILE *f;
         /* a run that shows the frame before again has none to write:
          * the next new one is taken */
         if (run_no_cb < shot_at[k] || shot_done[k] || shots_shown)
            continue;
         shot_done[k] = 1;
         f = fopen(shot_path[k], "wb");
         if (f)
         {
            unsigned y, x;
            fprintf(f, "P6\n%u %u\n255\n", w, h);
            for (y = 0; y < h; y++)
               for (x = 0; x < w; x++)
                  fwrite(vpx + ((size_t)y * w + x) * 4, 1, 3, f);
            fclose(f);
         }
      }
      return;
   }
   if (data == RETRO_HW_FRAME_BUFFER_VALID)
      gl_ts_mark(run_no_cb);
   if (hash_video && data == RETRO_HW_FRAME_BUFFER_VALID)
   {
      static unsigned char *px;
      static size_t cap;
      size_t need = (size_t)w * h * 4;
      if (need > cap)
      {
         px = (unsigned char *)realloc(px, need);
         cap = need;
      }
      p_glBindFramebuffer(GL_FRAMEBUFFER, fbo);
      glReadPixels(0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, px);
      p_glBindFramebuffer(GL_FRAMEBUFFER, 0);
      video_hash = fnv(video_hash, px, need);
      sample_pixels(px, w, h, 1);
      shown_keep(px, w, h, 1);
      {
         const unsigned char *c = px + ((size_t)(h - 1 - h / 2) * w + w / 2) * 4;
         shown_px = ((long)c[0] << 16) | (c[1] << 8) | c[2];
      }
      for (int k = 0; k < nshots; k++)
      {
         /* --shot N FILE: the frame of run N as a PPM, top row first */
         FILE *f;
         /* a run that shows the frame before again has none to write:
          * the next new one is taken */
         if (run_no_cb < shot_at[k] || shot_done[k] || shots_shown)
            continue;
         shot_done[k] = 1;
         f = fopen(shot_path[k], "wb");
         if (f)
         {
            unsigned y, x;
            fprintf(f, "P6\n%u %u\n255\n", w, h);
            for (y = 0; y < h; y++)
               for (x = 0; x < w; x++)
                  fwrite(px + ((size_t)(h - 1 - y) * w + x) * 4, 1, 3, f);
            fclose(f);
         }
      }
   }
}

static void audio_cb(int16_t l, int16_t r)
{
   int16_t s[2];
   s[0] = l;
   s[1] = r;
   run_audio++;
   audio_hash = fnv(audio_hash, s, sizeof(s));
   if (wav)
   {
      fwrite(s, sizeof(s), 1, wav);
      wav_frames++;
   }
}

/* A run's audio that goes quiet for its last engine frame (32 samples)
 * after sound earlier in it and in the run before (the engine starting
 * mid-run at boot is not it): the core ran out of samples and padded, the
 * stutter a listener hears */
static int padded_runs;
static int last_run_sound;

static size_t audio_batch_cb(const int16_t *d, size_t frames)
{
   if (hidden_run)
      return frames;
   run_audio += (long)frames;
   batches_this_run++;
   if (frames > 64)
   {
      size_t i;
      int tail_silent = 1, head_sound = 0;
      for (i = frames - 32; i < frames; i++)
         if (d[2 * i] || d[2 * i + 1])
            tail_silent = 0;
      for (i = 0; i < frames - 32 && !head_sound; i++)
         if (d[2 * i] || d[2 * i + 1])
            head_sound = 1;
      if (tail_silent && head_sound && last_run_sound)
         padded_runs++;
      last_run_sound = head_sound;
   }
   audio_hash = fnv(audio_hash, d, frames * 4);
   if (wav)
   {
      fwrite(d, 4, frames, wav);
      wav_frames += (long)frames;
   }
   return frames;
}

static int held(int is_key, unsigned id)
{
   int i;
   for (i = 0; i < nevs; i++)
      if (evs[i].is_key == is_key && (unsigned)evs[i].id == id &&
          run_no >= evs[i].first && run_no < evs[i].first + evs[i].len)
         return 1;
   return 0;
}

static void input_poll_cb(void)
{
   int i;
   if (!kb_cb)
      return;
   for (i = 0; i < nevs; i++)
   {
      if (!evs[i].is_key)
         continue;
      if (run_no == evs[i].first)
         kb_cb(true, (unsigned)evs[i].id, 0, 0);
      else if (run_no == evs[i].first + evs[i].len)
         kb_cb(false, (unsigned)evs[i].id, 0, 0);
   }
}

static int16_t input_state_cb(unsigned port, unsigned dev, unsigned idx,
      unsigned id)
{
   (void)idx;
   if (dev == RETRO_DEVICE_KEYBOARD)
      return (int16_t)held(1, id);
   if (port == pad_port && dev == RETRO_DEVICE_ANALOG)
   {
      if (port >= 4 || !port_analog[port])
         return 0; /* a plain RetroPad, as RetroArch answers */
      /* --stick: the left stick held at X,Y (the right at -X,-Y) */
      int16_t v = 0;
      if (id == RETRO_DEVICE_ID_ANALOG_X)
         v = stick_x;
      else if (id == RETRO_DEVICE_ID_ANALOG_Y)
         v = stick_y;
      if (idx == RETRO_DEVICE_INDEX_ANALOG_RIGHT)
         v = stick_left_only ? 0 : (int16_t)-v;
      if (idx == RETRO_DEVICE_INDEX_ANALOG_BUTTON)
         return 0;
      return stick_on ? v : 0;
   }
   if (port == pad_port && dev == RETRO_DEVICE_JOYPAD)
   {
      if (id == RETRO_DEVICE_ID_JOYPAD_MASK)
      {
         int16_t m = 0;
         unsigned b;
         for (b = 0; b < 16; b++)
            if (held(0, b))
               m |= (int16_t)(1 << b);
         return m;
      }
      return (int16_t)held(0, id);
   }
   return 0;
}

/* The frame buffer the core draws into, on the context gl_setup made */
static void fbo_setup(void)
{
   p_glGenFramebuffers = (PFNGLGENFRAMEBUFFERSPROC)get_proc("glGenFramebuffers");
   p_glBindFramebuffer = (PFNGLBINDFRAMEBUFFERPROC)get_proc("glBindFramebuffer");
   p_glFramebufferTexture2D = (PFNGLFRAMEBUFFERTEXTURE2DPROC)get_proc("glFramebufferTexture2D");
   p_glGenRenderbuffers = (PFNGLGENRENDERBUFFERSPROC)get_proc("glGenRenderbuffers");
   p_glBindRenderbuffer = (PFNGLBINDRENDERBUFFERPROC)get_proc("glBindRenderbuffer");
   p_glRenderbufferStorage = (PFNGLRENDERBUFFERSTORAGEPROC)get_proc("glRenderbufferStorage");
   p_glFramebufferRenderbuffer = (PFNGLFRAMEBUFFERRENDERBUFFERPROC)get_proc("glFramebufferRenderbuffer");
   if (stutter)
   {
      p_glGenQueries = (PFNGLGENQUERIESPROC)get_proc("glGenQueries");
      p_glQueryCounter = (PFNGLQUERYCOUNTERPROC)get_proc("glQueryCounter");
      p_glGetQueryObjectui64v = (PFNGLGETQUERYOBJECTUI64VPROC)get_proc("glGetQueryObjectui64v");
      if (p_glGenQueries && p_glQueryCounter && p_glGetQueryObjectui64v)
         p_glGenQueries(GL_TS_SLOTS, gl_ts);
      else
      {
         p_glQueryCounter = NULL;
         fprintf(stderr, "harness: no GL timer queries: no GPU frame times\n");
      }
   }

   glGenTextures(1, &fbo_color);
   glBindTexture(GL_TEXTURE_2D, fbo_color);
   glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 1920, 1080, 0, GL_RGBA,
         GL_UNSIGNED_BYTE, NULL);
   p_glGenRenderbuffers(1, &fbo_depth);
   p_glBindRenderbuffer(GL_RENDERBUFFER, fbo_depth);
   p_glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH24_STENCIL8, 1920, 1080);
   p_glGenFramebuffers(1, &fbo);
   p_glBindFramebuffer(GL_FRAMEBUFFER, fbo);
   p_glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0,
         GL_TEXTURE_2D, fbo_color, 0);
   p_glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT,
         GL_RENDERBUFFER, fbo_depth);
   p_glBindFramebuffer(GL_FRAMEBUFFER, 0);
}

#ifdef _WIN32
#define WGL_CONTEXT_MAJOR_VERSION_ARB    0x2091
#define WGL_CONTEXT_MINOR_VERSION_ARB    0x2092
#define WGL_CONTEXT_PROFILE_MASK_ARB     0x9126
#define WGL_CONTEXT_CORE_PROFILE_BIT_ARB 0x00000001
typedef HGLRC (WINAPI *create_attribs_t)(HDC, HGLRC, const int *);

static int gl_setup(void)
{
   static const int attr[] = {
      WGL_CONTEXT_MAJOR_VERSION_ARB, 4,
      WGL_CONTEXT_MINOR_VERSION_ARB, 5,
      WGL_CONTEXT_PROFILE_MASK_ARB, WGL_CONTEXT_CORE_PROFILE_BIT_ARB,
      0
   };
   PIXELFORMATDESCRIPTOR pfd;
   WNDCLASSA wc;
   HGLRC tmp;
   create_attribs_t create;

   memset(&wc, 0, sizeof(wc));
   wc.lpfnWndProc = DefWindowProcA;
   wc.hInstance = GetModuleHandleA(NULL);
   wc.lpszClassName = "harness";
   RegisterClassA(&wc);
   hwnd = CreateWindowA("harness", "harness", WS_OVERLAPPEDWINDOW, 0, 0, 64,
         64, NULL, NULL, wc.hInstance, NULL);
   if (!hwnd)
      return 0;
   hdc = GetDC(hwnd);
   memset(&pfd, 0, sizeof(pfd));
   pfd.nSize = sizeof(pfd);
   pfd.nVersion = 1;
   pfd.dwFlags = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER;
   pfd.iPixelType = PFD_TYPE_RGBA;
   pfd.cColorBits = 32;
   pfd.cDepthBits = 24;
   pfd.cStencilBits = 8;
   if (!SetPixelFormat(hdc, ChoosePixelFormat(hdc, &pfd), &pfd))
      return 0;
   tmp = wglCreateContext(hdc);
   if (!tmp || !wglMakeCurrent(hdc, tmp))
      return 0;
   create = (create_attribs_t)(void *)wglGetProcAddress(
         "wglCreateContextAttribsARB");
   hglrc = create ? create(hdc, NULL, attr) : NULL;
   wglMakeCurrent(NULL, NULL);
   wglDeleteContext(tmp);
   return hglrc && wglMakeCurrent(hdc, hglrc);
}
#elif defined(__APPLE__)
static int gl_setup(void)
{
   return 0;
}
#else
static int gl_setup(void)
{
   static const EGLint cfg_attr[] = {
      EGL_SURFACE_TYPE, EGL_PBUFFER_BIT,
      EGL_RENDERABLE_TYPE, EGL_OPENGL_BIT,
      EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8,
      EGL_NONE
   };
   static const EGLint ctx_attr[] = {
      EGL_CONTEXT_MAJOR_VERSION, 4,
      EGL_CONTEXT_MINOR_VERSION, 5,
      EGL_CONTEXT_OPENGL_PROFILE_MASK, EGL_CONTEXT_OPENGL_CORE_PROFILE_BIT,
      EGL_NONE
   };
   PFNEGLGETPLATFORMDISPLAYEXTPROC gpd = (PFNEGLGETPLATFORMDISPLAYEXTPROC)
      eglGetProcAddress("eglGetPlatformDisplayEXT");
   EGLConfig cfg;
   EGLint n = 0;

   dpy = gpd ? gpd(EGL_PLATFORM_SURFACELESS_MESA, EGL_DEFAULT_DISPLAY, NULL)
             : eglGetDisplay(EGL_DEFAULT_DISPLAY);
   if (!eglInitialize(dpy, NULL, NULL))
      return 0;
   eglBindAPI(EGL_OPENGL_API);
   if (!eglChooseConfig(dpy, cfg_attr, &cfg, 1, &n) || !n)
   {
      /* surfaceless displays may expose configs without pbuffer support */
      static const EGLint cfg2[] = { EGL_RENDERABLE_TYPE, EGL_OPENGL_BIT,
         EGL_NONE };
      if (!eglChooseConfig(dpy, cfg2, &cfg, 1, &n) || !n)
         return 0;
   }
   ctx = eglCreateContext(dpy, cfg, EGL_NO_CONTEXT, ctx_attr);
   if (!ctx || !eglMakeCurrent(dpy, EGL_NO_SURFACE, EGL_NO_SURFACE, ctx))
      return 0;

   return 1;
}
#endif

static void wav_header(FILE *f, long frames)
{
   uint32_t u;
   uint16_t s;
   fseek(f, 0, SEEK_SET);
   fwrite("RIFF", 1, 4, f);
   u = (uint32_t)(36 + frames * 4); fwrite(&u, 4, 1, f);
   fwrite("WAVEfmt ", 1, 8, f);
   u = 16; fwrite(&u, 4, 1, f);
   s = 1; fwrite(&s, 2, 1, f);
   s = 2; fwrite(&s, 2, 1, f);
   u = 48000; fwrite(&u, 4, 1, f);
   u = 48000 * 4; fwrite(&u, 4, 1, f);
   s = 4; fwrite(&s, 2, 1, f);
   s = 16; fwrite(&s, 2, 1, f);
   fwrite("data", 1, 4, f);
   u = (uint32_t)(frames * 4); fwrite(&u, 4, 1, f);
}

static int write_file(const char *path, const void *data, size_t size)
{
   FILE *f = fopen(path, "wb");
   int ok = f && fwrite(data, 1, size, f) == size;
   if (f && fclose(f))
      ok = 0;
   if (!ok)
      fprintf(stderr, "harness: cannot write %s\n", path);
   return ok;
}

static void *read_file(const char *path, size_t *size)
{
   FILE *f = fopen(path, "rb");
   void *data = NULL;
   long n;
   if (!f)
   {
      fprintf(stderr, "harness: cannot read %s\n", path);
      return NULL;
   }
   if (fseek(f, 0, SEEK_END) == 0 && (n = ftell(f)) > 0 &&
       fseek(f, 0, SEEK_SET) == 0 && (data = malloc((size_t)n)) &&
       fread(data, 1, (size_t)n, f) == (size_t)n)
      *size = (size_t)n;
   else
   {
      free(data);
      data = NULL;
   }
   fclose(f);
   return data;
}

#ifdef _WIN32
/* --profile: each thread is stopped, its stack walked by the unwind tables
 * of the modules it is in, and let go. The modules are listed before: a
 * lookup that takes the loader's lock could wait for the stopped thread. */
#include <tlhelp32.h>
#define PROF_MODULES 128
#define PROF_THREADS 128
#define PROF_DEPTH 40
static struct prof_module
{
   ULONG64 base, size;
   RUNTIME_FUNCTION *fn;
   unsigned n;
   char name[64];
} prof_module[PROF_MODULES];
static unsigned prof_modules;
static volatile LONG prof_on;
static HANDLE prof_thread;
static FILE *prof_file;

static struct prof_module *prof_find(ULONG64 pc)
{
   unsigned i;
   for (i = 0; i < prof_modules; i++)
      if (pc - prof_module[i].base < prof_module[i].size)
         return &prof_module[i];
   return NULL;
}

static unsigned prof_walk(HANDLE thread, ULONG64 *pcs)
{
   CONTEXT c;
   unsigned n = 0;
   memset(&c, 0, sizeof(c));
   c.ContextFlags = CONTEXT_FULL;
   if (SuspendThread(thread) == (DWORD)-1)
      return 0;
   if (GetThreadContext(thread, &c))
   {
      while (c.Rip && n < PROF_DEPTH)
      {
         struct prof_module *m = prof_find(c.Rip);
         RUNTIME_FUNCTION *f = NULL;
         pcs[n++] = c.Rip;
         if (!m)
            break;
         if (m->n)
         {
            DWORD rva = (DWORD)(c.Rip - m->base);
            unsigned lo = 0, hi = m->n;
            while (lo < hi)
            {
               unsigned mid = (lo + hi) / 2;
               if (rva < m->fn[mid].BeginAddress)
                  hi = mid;
               else if (rva >= m->fn[mid].EndAddress)
                  lo = mid + 1;
               else
               {
                  f = &m->fn[mid];
                  break;
               }
            }
         }
         if (f)
         {
            void *data = NULL;
            ULONG64 frame = 0;
            RtlVirtualUnwind(0, m->base, c.Rip, f, &c, &data, &frame, NULL);
         }
         else
         {
            c.Rip = *(ULONG64 *)c.Rsp;
            c.Rsp += 8;
         }
      }
   }
   ResumeThread(thread);
   return n;
}

static DWORD WINAPI prof_main(void *arg)
{
   static ULONG64 pcs[PROF_DEPTH];
   HANDLE thread[PROF_THREADS];
   DWORD id[PROF_THREADS];
   unsigned n = 0, i, k;
   HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE, 0);
   MODULEENTRY32 me;
   THREADENTRY32 te;
   LARGE_INTEGER t;
   (void)arg;
   me.dwSize = sizeof(me);
   if (Module32First(snap, &me))
      do
      {
         struct prof_module *m = &prof_module[prof_modules];
         IMAGE_NT_HEADERS64 *nt = (IMAGE_NT_HEADERS64 *)(me.modBaseAddr
               + ((IMAGE_DOS_HEADER *)me.modBaseAddr)->e_lfanew);
         IMAGE_DATA_DIRECTORY *d = &nt->OptionalHeader.DataDirectory[
               IMAGE_DIRECTORY_ENTRY_EXCEPTION];
         m->base = (ULONG64)me.modBaseAddr;
         m->size = me.modBaseSize;
         m->fn = (RUNTIME_FUNCTION *)(me.modBaseAddr + d->VirtualAddress);
         m->n = d->Size / sizeof(RUNTIME_FUNCTION);
         snprintf(m->name, sizeof(m->name), "%s", me.szModule);
         fprintf(prof_file, "M %llx %llx %s\n", m->base, m->size, m->name);
      } while (++prof_modules < PROF_MODULES && Module32Next(snap, &me));
   CloseHandle(snap);
   snap = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
   te.dwSize = sizeof(te);
   if (Thread32First(snap, &te))
      do
      {
         if (te.th32OwnerProcessID == GetCurrentProcessId()
               && te.th32ThreadID != GetCurrentThreadId()
               && (thread[n] = OpenThread(THREAD_ALL_ACCESS, FALSE,
                     te.th32ThreadID)))
            id[n++] = te.th32ThreadID;
      } while (n < PROF_THREADS && Thread32Next(snap, &te));
   CloseHandle(snap);
   while (prof_on)
   {
      FILETIME born, died, k_all, u_all;
      ULARGE_INTEGER ku, uu;
      QueryPerformanceCounter(&t);
      GetProcessTimes(GetCurrentProcess(), &born, &died, &k_all, &u_all);
      ku.LowPart = k_all.dwLowDateTime;
      ku.HighPart = k_all.dwHighDateTime;
      uu.LowPart = u_all.dwLowDateTime;
      uu.HighPart = u_all.dwHighDateTime;
      fprintf(prof_file, "T %lld %llu\n", (long long)t.QuadPart,
            (unsigned long long)(ku.QuadPart + uu.QuadPart));
      for (i = 0; i < n; i++)
      {
         FILETIME made, gone, kernel, user;
         unsigned depth = prof_walk(thread[i], pcs);
         if (!depth || !GetThreadTimes(thread[i], &made, &gone, &kernel,
                  &user))
            continue;
         fprintf(prof_file, "S %lx %lu", id[i],
               kernel.dwLowDateTime + user.dwLowDateTime);
         for (k = 0; k < depth; k++)
            fprintf(prof_file, " %llx", pcs[k]);
         fputc('\n', prof_file);
      }
      Sleep(1);
   }
   QueryPerformanceFrequency(&t);
   fprintf(prof_file, "F %lld\n", (long long)t.QuadPart);
   fclose(prof_file);
   return 0;
}

static void prof_start(const char *path)
{
   prof_file = fopen(path, "w");
   if (!prof_file)
      return;
   prof_on = 1;
   prof_thread = CreateThread(NULL, 0, prof_main, NULL, 0, NULL);
}

static void prof_stop(void)
{
   if (!prof_thread)
      return;
   prof_on = 0;
   WaitForSingleObject(prof_thread, INFINITE);
   CloseHandle(prof_thread);
   prof_thread = NULL;
}
#endif

int main(int argc, char **argv)
{
   void *core;
   double hz = 60000.0 / 1001;
#ifdef _WIN32
   const char *prof_path = NULL;
   int prof_from = 0, prof_until = 0;
#endif
   int frames = 600, realtime = 0, rt_runs = -1, die_after = -1, i;
   int save_guest = -1, load_guest = -1;
   int save_at = -1, load_at = -1, load2_at = -1, load_every = 0, reset_at = -1, reload_at = -1;
   int runahead = 0;
   void *ra_state = NULL;
   size_t ra_size = 0;
   int strict = 0, fail = 0;
   double min_speed = 0.0;
   unsigned long peek[MAX_PEEK];
   int npeek = 0, k;
   void *state = NULL;
   size_t state_size = 0;
   const char *state_out = NULL, *state_in = NULL;
   int verify_load = 0;
   unsigned char *saved_ram = NULL;
   size_t saved_ram_size = 0;
   size_t (*p_ser_size)(void);
   bool (*p_ser)(void *, size_t);
   bool (*p_unser)(const void *, size_t);
   void (*p_reset)(void);
   const char *content = NULL, *wavpath = NULL, *csvpath = NULL;
   FILE *csv = NULL;
   struct retro_game_info gi;
   struct retro_system_av_info av;
   long audio_total = 0, audio_min = 1L << 30, audio_max = 0;
   int video_new = 0, video_dupe = 0, runs_without_video = 0;
   int multi_batch_runs = 0;
   int64_t t0, t_load, run_max = 0, t_free = 0;
   long expected_total = 0;
   uint64_t audio_frac = 0;
   /* the 800/801 cadence goes with a state (the core's "libretro-frame"):
    * where it was at --save, put back at its loads */
   uint64_t saved_audio_frac = 0;
   long cadence_errors = 0;

   void (*p_set_env)(retro_environment_t);
   void (*p_set_video)(retro_video_refresh_t);
   void (*p_set_audio)(retro_audio_sample_t);
   void (*p_set_batch)(retro_audio_sample_batch_t);
   void (*p_set_poll)(retro_input_poll_t);
   void (*p_set_state)(retro_input_state_t);
   void (*p_init)(void);
   bool (*p_load)(const struct retro_game_info *);
   void (*p_av)(struct retro_system_av_info *);
   void (*p_run)(void);
   void (*p_unload)(void);
   void (*p_deinit)(void);
   void *(*p_mem_data)(unsigned);
   size_t (*p_mem_size)(unsigned);

#ifdef _WIN32
   /* run.sh matches the lines printed: no CR before each LF */
   _setmode(_fileno(stdout), _O_BINARY);
#endif
   if (argc < 3)
   {
      fprintf(stderr, "usage: %s core system [content] [options]\n", argv[0]);
      return 2;
   }
   sysdir = argv[2];
   if (getenv("HARNESS_VFS_READ_LIMIT"))
      vfs_read_limit = strtoull(getenv("HARNESS_VFS_READ_LIMIT"), NULL, 10);
   for (i = 3; i < argc; i++)
   {
      if (!strcmp(argv[i], "--frames") && i + 1 < argc)
         frames = atoi(argv[++i]);
      else if (!strcmp(argv[i], "--wav") && i + 1 < argc)
         wavpath = argv[++i];
      else if (!strcmp(argv[i], "--csv") && i + 1 < argc)
         csvpath = argv[++i];
      else if (!strcmp(argv[i], "--hash-video"))
         hash_video = 1;
      else if (!strcmp(argv[i], "--stutter"))
         stutter = 1;
      else if (!strcmp(argv[i], "--vulkan"))
         use_vulkan = 1;
      else if (!strcmp(argv[i], "--d3d11"))
         use_d3d11 = 1;
      else if (!strcmp(argv[i], "--d3d12"))
         use_d3d11 = use_d3d12 = 1;
#ifdef _WIN32
      else if (!strcmp(argv[i], "--d3d12-v1"))
         use_d3d11 = use_d3d12 = d12_v1 = 1;
      else if (!strcmp(argv[i], "--d3d12-one-index"))
         use_d3d11 = use_d3d12 = d12_indices = 1;
#endif
      else if (!strcmp(argv[i], "--d3d9"))
         use_d3d11 = use_d3d9 = 1;
      else if (!strcmp(argv[i], "--metal"))
         use_d3d11 = use_metal = 1;
#ifndef _WIN32
      else if (!strcmp(argv[i], "--metal-one-index"))
         use_d3d11 = use_metal = mt_indices = 1;
      else if (!strcmp(argv[i], "--metal-new-queue") && i + 1 < argc)
         mt_queue_at = atoi(argv[++i]);
#endif
      else if (!strcmp(argv[i], "--upscaler"))
         use_upscaler = 1;
      else if (!strcmp(argv[i], "--upscaler-from") && i + 1 < argc)
      {
         use_upscaler = 1;
         up_from = atoi(argv[++i]);
      }
      else if (!strcmp(argv[i], "--upscaler-until") && i + 1 < argc)
      {
         use_upscaler = 1;
         up_until = atoi(argv[++i]);
      }
      else if (!strcmp(argv[i], "--upscaler-size") && i + 1 < argc)
      {
         use_upscaler = 1;
         sscanf(argv[++i], "%ux%u", &up_rw, &up_rh);
      }
      else if (!strcmp(argv[i], "--mv") && i + 1 < argc && nmv < MAX_MV)
      {
         if (sscanf(argv[++i], "%d:%d:%d", &mv_at[nmv], &mv_x[nmv],
                  &mv_y[nmv]) == 3)
            nmv++;
      }
      else if (!strcmp(argv[i], "--vulkan-v1"))
         use_vulkan = vulkan_v1 = 1;
      else if (!strcmp(argv[i], "--vulkan-refuse-negotiation"))
         use_vulkan = vulkan_refuse_negotiation = 1;
      else if (!strcmp(argv[i], "--vulkan-mismatch-device"))
         use_vulkan = vulkan_mismatch_device = 1;
      else if (!strcmp(argv[i], "--realtime"))
         realtime = 1;
#ifdef _WIN32
      else if (!strcmp(argv[i], "--bench"))
         bench = 1;
#endif
      else if (!strcmp(argv[i], "--hz") && i + 1 < argc)
      {
         realtime = 1;
         hz = atof(argv[++i]);
      }
#ifdef _WIN32
      else if (!strcmp(argv[i], "--profile") && i + 3 < argc)
      {
         prof_path = argv[i + 1];
         prof_from = atoi(argv[i + 2]);
         prof_until = atoi(argv[i + 3]);
         i += 3;
      }
#endif
      else if (!strcmp(argv[i], "--die-after") && i + 1 < argc)
         die_after = atoi(argv[++i]);
      else if (!strcmp(argv[i], "--save") && i + 1 < argc)
         save_at = atoi(argv[++i]);
      else if (!strcmp(argv[i], "--load") && i + 1 < argc)
         load_at = atoi(argv[++i]);
      else if (!strcmp(argv[i], "--load-again") && i + 1 < argc)
         load2_at = atoi(argv[++i]);
      else if (!strcmp(argv[i], "--load-every") && i + 1 < argc)
         load_every = atoi(argv[++i]);
      else if (!strcmp(argv[i], "--runahead") && i + 1 < argc)
         runahead = atoi(argv[++i]);
      else if (!strcmp(argv[i], "--strict"))
         strict = 1;
      else if (!strcmp(argv[i], "--guest-frames") && i + 1 < argc)
         guest_clock_addr = strtol(argv[++i], NULL, 0);
      else if (!strcmp(argv[i], "--state-out") && i + 1 < argc)
         state_out = argv[++i];
      else if (!strcmp(argv[i], "--state-in") && i + 1 < argc)
         state_in = argv[++i];
      else if (!strcmp(argv[i], "--verify-load"))
         verify_load = 1;
      else if (!strcmp(argv[i], "--min-speed") && i + 1 < argc)
         min_speed = atof(argv[++i]);
      else if (!strcmp(argv[i], "--shots-shown"))
         shots_shown = 1;
      else if (!strcmp(argv[i], "--shot") && i + 2 < argc && nshots < MAX_SHOTS)
      {
         shot_at[nshots] = atoi(argv[++i]);
         shot_path[nshots++] = argv[++i];
         hash_video = 1;
      }
      else if (!strcmp(argv[i], "--pad-port") && i + 1 < argc)
         pad_port = atoi(argv[++i]);
      else if ((!strcmp(argv[i], "--stick") || !strcmp(argv[i], "--lstick"))
               && i + 1 < argc)
      {
         stick_left_only = !strcmp(argv[i], "--lstick");
         int x = 0, y = 0;
         stick_len = 1;
         sscanf(argv[++i], "%d:%d:%d:%d", &stick_first, &x, &y, &stick_len);
         stick_x = (int16_t)x;
         stick_y = (int16_t)y;
      }
      else if (!strcmp(argv[i], "--pixel") && i + 1 < argc &&
               npixels < MAX_PIXELS)
      {
         pixel_val[npixels] = -1;
         pixel_shown[npixels] = -1;
         pixel_x[npixels] = pixel_y[npixels] = -1;
         int count = sscanf(argv[++i], "%d:%d:%d", &pixel_at[npixels],
                            &pixel_x[npixels], &pixel_y[npixels]);
         if ((count != 1 && count != 3) ||
             (count == 3 && (pixel_x[npixels] < 0 || pixel_y[npixels] < 0)))
         {
            fprintf(stderr, "harness: --pixel expects FRAME or FRAME:X:Y\n");
            return 1;
         }
         npixels++;
         hash_video = 1;
      }
      else if (!strcmp(argv[i], "--peek") && i + 1 < argc && npeek < MAX_PEEK)
         peek[npeek++] = strtoul(argv[++i], NULL, 0);
      else if (!strcmp(argv[i], "--reload") && i + 1 < argc)
         reload_at = atoi(argv[++i]);
      else if (!strcmp(argv[i], "--reset") && i + 1 < argc)
         reset_at = atoi(argv[++i]);
      else if (!strcmp(argv[i], "--rt-runs") && i + 1 < argc)
         rt_runs = atoi(argv[++i]);
      else if (!strcmp(argv[i], "--opt") && i + 1 < argc && nopts < MAX_OPTS)
      {
         const char *kv = argv[++i];
         const char *eq = strchr(kv, '=');
         if (eq)
         {
            snprintf(opts[nopts].key, sizeof(opts[nopts].key), "%.*s",
                  (int)(eq - kv), kv);
            snprintf(opts[nopts].val, sizeof(opts[nopts].val), "%s", eq + 1);
            nopts++;
         }
      }
      else if ((!strcmp(argv[i], "--key") || !strcmp(argv[i], "--pad")) &&
            i + 1 < argc && nevs < MAX_EVENTS)
      {
         ev_t *e = &evs[nevs++];
         e->is_key = argv[i][2] == 'k';
         e->len = 1;
         sscanf(argv[++i], "%d:%d:%d", &e->first, &e->id, &e->len);
      }
      else if (argv[i][0] != '-')
         content = argv[i];
   }

   if (stutter)
   {
      st_runs = frames;
      st_cpu_us = (int64_t *)malloc((size_t)frames * sizeof(*st_cpu_us));
      st_gpu_us = (int64_t *)malloc((size_t)frames * sizeof(*st_gpu_us));
      st_audio = (long *)calloc((size_t)frames, sizeof(*st_audio));
      st_vflag = (int *)calloc((size_t)frames, sizeof(*st_vflag));
      for (i = 0; i < frames; i++)
         st_cpu_us[i] = st_gpu_us[i] = -1;
   }

   if (!use_vulkan && !use_d3d11)
   {
      if (!gl_setup())
      {
         fprintf(stderr, "harness: no GL 4.5 core context\n");
         return 1;
      }
      fbo_setup();
   }

#ifndef _WIN32
   if (use_metal && !mt_setup())
      return 3;
#endif
#ifdef _WIN32
   /* before the core is there: a software Vulkan under vkd3d wants the
    * address space as a fresh process has it */
   if (use_d3d12 && !d12_setup())
   {
      fprintf(stderr, "harness: no Direct3D 12 device\n");
      return 3;
   }
#endif
#ifdef _WIN32
   core = (void *)LoadLibraryA(argv[1]);
#else
   core = dlopen(argv[1], RTLD_NOW | RTLD_LOCAL);
#endif
   if (!core)
   {
#ifdef _WIN32
      fprintf(stderr, "harness: cannot load %s (error %lu)\n", argv[1],
            (unsigned long)GetLastError());
#else
      fprintf(stderr, "harness: %s\n", dlerror());
#endif
      return 1;
   }
#ifdef _WIN32
#define SYM(v, n) *(void **)&v = (void *)GetProcAddress((HMODULE)core, n)
#else
#define SYM(v, n) *(void **)&v = dlsym(core, n)
#endif
   SYM(p_set_env, "retro_set_environment");
   SYM(p_set_video, "retro_set_video_refresh");
   SYM(p_set_audio, "retro_set_audio_sample");
   SYM(p_set_batch, "retro_set_audio_sample_batch");
   SYM(p_set_poll, "retro_set_input_poll");
   SYM(p_set_state, "retro_set_input_state");
   SYM(p_init, "retro_init");
   SYM(p_load, "retro_load_game");
   SYM(p_av, "retro_get_system_av_info");
   SYM(p_run, "retro_run");
   SYM(p_unload, "retro_unload_game");
   SYM(p_deinit, "retro_deinit");
   SYM(p_mem_data, "retro_get_memory_data");
   SYM(p_mem_size, "retro_get_memory_size");
   SYM(p_ser_size, "retro_serialize_size");
   SYM(p_ser, "retro_serialize");
   SYM(p_unser, "retro_unserialize");
   SYM(p_reset, "retro_reset");

   p_set_env(env_cb);
   p_set_video(video_cb);
   p_set_audio(audio_cb);
   p_set_batch(audio_batch_cb);
   p_set_poll(input_poll_cb);
   p_set_state(input_state_cb);
   p_init();

   memset(&gi, 0, sizeof(gi));
   gi.path = content;
   t0 = now_us();
   if (!p_load(content ? &gi : NULL))
   {
      fprintf(stderr, "harness: retro_load_game failed\n");
      return 1;
   }
   p_av(&av);
   /* This core declares 48 kHz at 60000/1001 Hz. Keep the cadence oracle
    * in integer units: hard-FPU guests can leave host rounding changed. */
   if (av.timing.sample_rate != 48000.0 ||
         av.timing.fps < 59.94005993 || av.timing.fps > 59.94005995)
   {
      fprintf(stderr, "FAIL: unexpected sample rate or refresh rate\n");
      return 1;
   }
   if (use_vulkan && !vk_setup())
   {
      fprintf(stderr, "harness: no Vulkan device\n");
      return 3;
   }
#ifdef _WIN32
   if (use_d3d9 && !d9_setup())
   {
      fprintf(stderr, "harness: no Direct3D 9 device\n");
      return 3;
   }
   if (!use_d3d12 && !use_d3d9 && use_d3d11 && !d11_setup())
   {
      fprintf(stderr, "harness: no Direct3D 11 device\n");
      return 3;
   }
#endif
   /* Deliberately violate negotiation without changing the real device used
    * for harness cleanup. The core must not start its machine on this handle. */
   if (vulkan_mismatch_device)
      vk_iface.device = VK_NULL_HANDLE;
   if (have_hw && hw.context_reset)
      hw.context_reset();
   t_load = now_us() - t0;

   if (wavpath)
   {
      wav = fopen(wavpath, "wb");
      if (wav)
         wav_header(wav, 0);
   }
   if (csvpath)
      csv = fopen(csvpath, "w");

   t0 = now_us();
   if (guest_clock_addr >= 0)
   {
      guest_target = frames;
      frames += 1800;
      save_guest = save_at;
      load_guest = load_at;
      save_at = load_at = -1;
   }
   for (run_no = 0; run_no < frames; run_no++)
   {
#ifndef _WIN32
      if (use_metal && run_no == mt_queue_at)
      {
         unsigned k;
         for (k = 0; k < 3; k++)
            mt_kept_check(k);
         hw.context_destroy();
         mt_texture = NULL;
         mt_new_queue();
         hw.context_reset();
      }
#endif
      int64_t a, d;
      /* the frame the oracles count in: the run, or the guest's own */
      int clock = run_no;
      if (guest_clock_addr >= 0)
      {
         int count = guest_clock((const unsigned char *)
               p_mem_data(RETRO_MEMORY_SYSTEM_RAM),
               p_mem_size(RETRO_MEMORY_SYSTEM_RAM));
         if (count >= 0)
            clock = count;
         if (clock >= guest_target)
            break;
         if (save_guest >= 0 && clock >= save_guest)
         {
            save_guest = -1;
            save_at = run_no;
         }
         if (load_guest >= 0 && clock >= load_guest)
         {
            load_guest = -1;
            load_at = run_no;
         }
      }
      run_no_cb = clock;
      stick_on = stick_len && run_no >= stick_first &&
                 run_no < stick_first + stick_len;
      if (run_no == rt_runs)
      {
         t_free = now_us();
         run_max = 0;
      }
      if (run_no == save_at)
      {
         int64_t t = now_us();
         int ok;
         state_size = p_ser_size();
         state = malloc(state_size ? state_size : 1);
         ok = state && p_ser(state, state_size);
         saved_audio_frac = audio_frac;
         printf("save at %d: size=%zu ok=%d ms=%.1f\n", run_no, state_size,
               ok, (now_us() - t) / 1000.0);
         if (!ok)
            fail = 1;
         saved_ram_size = p_mem_size(RETRO_MEMORY_SYSTEM_RAM);
         if (saved_ram_size && (saved_ram = malloc(saved_ram_size)))
            memcpy(saved_ram, p_mem_data(RETRO_MEMORY_SYSTEM_RAM),
                  saved_ram_size);
         if (ok && state_out)
         {
            char path[4096];
            snprintf(path, sizeof(path), "%s.ram", state_out);
            if (!write_file(state_out, state, state_size) ||
                (saved_ram && !write_file(path, saved_ram, saved_ram_size)))
               fail = 1;
         }
      }
      if (run_no == load_at && state_in)
      {
         char path[4096];
         free(state);
         free(saved_ram);
         state = read_file(state_in, &state_size);
         snprintf(path, sizeof(path), "%s.ram", state_in);
         saved_ram = read_file(path, &saved_ram_size);
      }
      if ((run_no == load_at || run_no == load2_at ||
           (load_every > 0 && load_at >= 0 && run_no > load_at &&
            (run_no - load_at) % load_every == 0)) && state)
      {
         int64_t t = now_us();
         int ok = p_unser(state, state_size);
         if (!state_in)
            audio_frac = saved_audio_frac;
         printf("load at %d: ok=%d ms=%.1f\n", run_no, ok,
               (now_us() - t) / 1000.0);
         if (!ok)
            fail = 1;
         if (guest_clock_addr >= 0)
            guest_skip += clock - guest_clock((const unsigned char *)
                  p_mem_data(RETRO_MEMORY_SYSTEM_RAM),
                  p_mem_size(RETRO_MEMORY_SYSTEM_RAM));
         if (verify_load)
         {
            size_t n = p_mem_size(RETRO_MEMORY_SYSTEM_RAM);
            const unsigned char *ram = (const unsigned char *)
               p_mem_data(RETRO_MEMORY_SYSTEM_RAM);
            size_t diff = 0, k;
            if (!saved_ram || !ram || n != saved_ram_size)
               diff = (size_t)-1;
            else
               for (k = 0; k < n; k++)
                  diff += ram[k] != saved_ram[k];
            printf("load at %d: ram_bytes_differing=%zu\n", run_no, diff);
            if (diff)
            {
               printf("FAIL: the RAM after the load is not the RAM the "
                     "state was saved with\n");
               fail = 1;
            }
         }
      }
      if (run_no == reload_at)
      {
         int64_t t = now_us();
         if (hw.context_destroy)
            hw.context_destroy();
         p_unload();
         p_deinit();
         if (use_vulkan)
            vk_teardown();
         have_hw = 0;
         p_set_env(env_cb);
         p_init();
         if (!p_load(content ? &gi : NULL))
         {
            fprintf(stderr, "harness: reload failed\n");
            return 1;
         }
         if (use_vulkan && !vk_setup()) {
            fprintf(stderr, "harness: no Vulkan device after reload\n");
            return 3;
         }
         if (have_hw && hw.context_reset)
            hw.context_reset();
         printf("reload at %d: ms=%.1f\n", run_no, (now_us() - t) / 1000.0);
      }
      if (run_no == reset_at)
      {
         p_reset();
         printf("reset at %d\n", run_no);
      }
      a = now_us();
      run_audio = 0;
      run_video = 0;
      run_video_dupe = 0;
      batches_this_run = 0;
      p_run();
      shown_write(clock);
      if (run_no == die_after)
         _exit(9);
      d = now_us() - a;
      for (k = 0; k < npixels; k++)
         if (guest_clock_addr >= 0 ? (!pixel_done[k % 64]
                  && clock >= pixel_at[k]) : pixel_at[k] == run_no)
         {
            pixel_val[k] = pixel_x[k] < 0 ? shown_px : pixel_shown[k];
            pixel_done[k % 64] = 1;
         }
      if (st_cpu_us)
         st_cpu_us[run_no] = d;
      if (d > run_max)
         run_max = d;
      audio_total += run_audio;
      if (run_audio < audio_min)
         audio_min = run_audio;
      if (run_audio > audio_max)
         audio_max = run_audio;
      if (batches_this_run > 1)
         multi_batch_runs++;
      audio_frac += UINT64_C(48000) * 1001;
      {
         long want = (long)(audio_frac / 60000);
         audio_frac %= 60000;
         expected_total += want;
         if (run_audio != want)
            cadence_errors++;
      }
      if (runahead > 0)
      {
         int r;
         if (!ra_state)
         {
            ra_size = p_ser_size();
            ra_state = malloc(ra_size ? ra_size : 1);
         }
         if (!ra_state || !p_ser(ra_state, ra_size))
         {
            printf("FAIL: Run-Ahead's save after run %d\n", run_no);
            fail = 1;
         }
         hidden_run = 1;
         for (r = 0; r < runahead; r++)
            p_run();
         hidden_run = 0;
         if (ra_state && !p_unser(ra_state, ra_size))
         {
            printf("FAIL: Run-Ahead's load after run %d\n", run_no);
            fail = 1;
         }
      }
#ifdef _WIN32
      if (prof_path && run_no == prof_from)
         prof_start(prof_path);
      if (prof_path && run_no == prof_until)
         prof_stop();
#endif
      video_new += run_video;
      video_dupe += run_video_dupe;
      if (!run_video && !run_video_dupe)
         runs_without_video++;
      if (csv && !stutter)
         fprintf(csv, "%d,%ld,%d,%lld\n", run_no, run_audio,
               run_video ? 1 : (run_video_dupe ? 2 : 0), (long long)d);
      else if (csv)
      {
         /* written after the loop, once the GPU times are in */
         st_audio[run_no] = run_audio;
         st_vflag[run_no] = run_video ? 1 : (run_video_dupe ? 2 : 0);
      }
      if (realtime || run_no < rt_runs)
      {
         int64_t target = t0 + (int64_t)((run_no + 1) * 1e6 / hz);
         int64_t left = target - now_us();
         if (left > 0)
         {
#ifdef _WIN32
            Sleep((DWORD)(left / 1000));
#else
            struct timespec ts;
            ts.tv_sec = left / 1000000;
            ts.tv_nsec = (left % 1000000) * 1000;
            nanosleep(&ts, NULL);
#endif
         }
      }
   }
   if (guest_clock_addr >= 0)
      frames = run_no; /* the runs it took */
   if (stutter)
   {
      /* the last frames' GPU timestamps, then the per-frame GPU times:
       * from one frame's timestamp to the next's */
      int64_t *gpu_dt = (int64_t *)malloc((size_t)frames * sizeof(*gpu_dt));
      int64_t prev = -1;
      if (use_vulkan)
      {
         for (i = 0; i < VK_SYNC_INDICES; i++)
         {
            vk_wait_fence((unsigned)i);
            if (vk_ts_period_ns)
               vk_ts_collect((unsigned)i);
         }
      }
      else
         gl_ts_finish();
      for (i = 0; i < frames; i++)
      {
         gpu_dt[i] = -1;
         if (st_gpu_us[i] < 0)
            continue;
         if (prev >= 0)
            gpu_dt[i] = st_gpu_us[i] - prev;
         prev = st_gpu_us[i];
      }
      st_report("cpu_run_ms", st_cpu_us, frames);
      st_report("gpu_frame_ms", gpu_dt, frames);
      if (csv)
         for (i = 0; i < frames; i++)
            fprintf(csv, "%d,%ld,%d,%lld,%lld\n", i, st_audio[i], st_vflag[i],
                  (long long)st_cpu_us[i], (long long)gpu_dt[i]);
      free(gpu_dt);
   }
   {
      int64_t el = now_us() - t0;
      int fl = frames;
      if (rt_runs > 0 && rt_runs < frames)
      {
         el = now_us() - t_free;
         fl = frames - rt_runs;
      }
      const double speed = (fl * 1001.0 / 60000.0) / (el / 1e6);
      printf("load_ms=%lld runs=%d wall_ms=%lld speed=%.2fx run_max_ms=%.2f\n",
            (long long)(t_load / 1000), fl, (long long)(el / 1000),
            speed, run_max / 1000.0);
      if (min_speed > 0.0 && speed < min_speed)
      {
         printf("FAIL: speed %.2fx, at least %.2fx expected\n", speed,
               min_speed);
         fail = 1;
      }
      printf("audio_total=%ld expected=%ld per_run_min=%ld per_run_max=%ld "
            "cadence_errors=%ld multi_batch_runs=%d padded_runs=%d\n",
            audio_total, expected_total, audio_min, audio_max,
            cadence_errors, multi_batch_runs, padded_runs);
      printf("video_new=%d video_dupe=%d runs_without_video=%d last=%ux%u\n",
            video_new, video_dupe, runs_without_video, last_w, last_h);
      if (strict && (cadence_errors || multi_batch_runs ||
               runs_without_video || audio_total != expected_total))
      {
         printf("FAIL: not one frame's worth of audio and a video call "
               "every run\n");
         fail = 1;
      }
      if (strict && padded_runs)
      {
         printf("FAIL: %d runs ended in silence after sound: the core ran "
               "short of samples\n", padded_runs);
         fail = 1;
      }
      printf("audio_hash=%016llx video_hash=%016llx\n",
            (unsigned long long)audio_hash, (unsigned long long)video_hash);
   }
   if (p_mem_data && p_mem_size && p_mem_size(RETRO_MEMORY_SYSTEM_RAM) > 0x300004)
   {
      const unsigned char *ram =
         (const unsigned char *)p_mem_data(RETRO_MEMORY_SYSTEM_RAM);
      uint32_t ctr;
      memcpy(&ctr, ram + 0x300000, 4);
      printf("ram_size=%zu counter_0x300000=%u ram_hash=%016llx\n",
            p_mem_size(RETRO_MEMORY_SYSTEM_RAM), ctr,
            (unsigned long long)fnv(0xcbf29ce484222325ULL, ram,
               p_mem_size(RETRO_MEMORY_SYSTEM_RAM)));
      printf("rumble_strong=%u rumble_weak=%u rumble_calls=%d\n",
            rumble_strong, rumble_weak, rumble_calls);
      for (k = 0; k < npeek; k++)
      {
         uint32_t v = 0;
         if (peek[k] + 4 <= p_mem_size(RETRO_MEMORY_SYSTEM_RAM))
            memcpy(&v, ram + peek[k], 4);
         printf("peek_0x%lx=0x%08x\n", peek[k], v);
      }
      for (k = 0; k < nmv; k++)
      {
         if (mv_done[k])
            printf("mv_%d_%d_%d=%.1f,%.1f\n", mv_at[k], mv_x[k], mv_y[k],
                  mv_val[k][0], mv_val[k][1]);
         else
            printf("mv_%d_%d_%d=none\n", mv_at[k], mv_x[k], mv_y[k]);
         if (mv_done[k] && use_vulkan)
            printf("depth_%d_%d_%d=%s\n", mv_at[k], mv_x[k], mv_y[k],
                  mv_depth[k] == 1 ? "far" : mv_depth[k] == 2 ? "nearer"
                  : "none");
      }
      if (use_upscaler)
         printf("upscaler_resets=%d\n", up_resets);
      for (k = 0; k < npixels; k++)
      {
         if (pixel_x[k] >= 0)
         {
            if (pixel_val[k] < 0)
               printf("pixel_%d_%d_%d=none\n", pixel_at[k], pixel_x[k], pixel_y[k]);
            else
               printf("pixel_%d_%d_%d=0x%06lx\n", pixel_at[k], pixel_x[k], pixel_y[k], pixel_val[k]);
            continue;
         }
         if (pixel_val[k] < 0)
            printf("pixel_%d=none\n", pixel_at[k]);
         else
            printf("pixel_%d=0x%06lx\n", pixel_at[k], pixel_val[k]);
      }
   }
#ifdef _WIN32
   if (use_d3d12)
   {
      printf("d3d12_interface=%u frames_kept=%u changed=%u\n",
            d12_iface.interface_version, d12_kept_checked, d12_kept_changed);
      if (d12_nudges)
         printf("d3d12_nudges=%u longest=%u\n", d12_nudges, d12_longest);
      if (d12_kept_changed || d12_stuck)
         fail = 1;
   }
#endif
#ifndef _WIN32
   if (use_metal)
   {
      MtlsimCounts c;
      mt_counts(&c);
      printf("metal: frames_kept=%u changed=%u errors=%u passes=%u draws=%u "
            "pipelines=%u at_draw=%u waits=%u\n", mt_kept_checked,
            mt_kept_changed, c.errors, c.passes, c.draws, c.pipelines,
            c.at_draw, c.waits);
      if (mt_kept_changed || c.errors)
         fail = 1;
   }
   if (getenv("HARNESS_THREADS"))
   {
      char cmd[64];
      snprintf(cmd, sizeof(cmd), "cat /proc/%d/task/*/comm | sort | uniq -c",
            (int)getpid());
      fflush(stdout);
      if (system(cmd) < 0)
         perror("system");
   }
#endif
   if (wav)
   {
      wav_header(wav, wav_frames);
      fclose(wav);
   }
   if (csv)
      fclose(csv);
   fflush(stdout);
   if (!getenv("HARNESS_NO_UNLOAD"))
   {
      if (hw.context_destroy)
         hw.context_destroy();
      p_unload();
      p_deinit();
      if (use_vulkan)
         vk_teardown();
   }
   /* what the unload printed (vk_teardown's readback count): _exit does
    * not flush stdout */
   fflush(stdout);
   _exit(fail);
}
