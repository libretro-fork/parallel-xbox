/*
 * QEMU Geforce NV2A implementation
 *
 * Copyright (c) 2012 espes
 * Copyright (c) 2020-2021 Matt Borgerson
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

#ifndef HW_NV2A_H
#define HW_NV2A_H

#include <retro_atomic.h>

void nv2a_init(PCIBus *bus, int devfn, MemoryRegion *ram);
void nv2a_context_init(void);
/* Acquire the display image and its resolved dimensions. Either output may
 * be NULL; missing images report zero dimensions. Release after use. */
int nv2a_get_framebuffer_surface(unsigned *width, unsigned *height);
void nv2a_release_framebuffer_surface(void);
/* VK display info for libretro VK HW render interface.
 * Only valid while framebuffer is in use (between get/release calls). */
void nv2a_get_vk_display_info(void **out_handle, int *out_width, int *out_height);
#ifndef _WIN32
int nv2a_take_vk_display_fd(void);
#endif
/* Non-blocking: trigger PFIFO to render display image, returns immediately.
 * The display image will be updated asynchronously by the PFIFO thread. */
void nv2a_trigger_display_render(void);
bool nv2a_libretro_switch_renderer(int type);
/* 1 while the emulator thread waits: the GPU's thread wakes it when it
 * parks (pfifo.c) */
extern retro_atomic_int_t nv2a_libretro_waiter;
/* 1 while a held flip is work the emulator thread waits for (pfifo.c) */
extern retro_atomic_int_t nv2a_libretro_waits_for_flips;
/* Whether the GPU has work of the guest's, and how much it has finished */
bool nv2a_libretro_guest_busy(void);
unsigned nv2a_libretro_guest_completed(void);
int nv2a_libretro_frame_end(void);
void nv2a_set_surface_scale_factor(unsigned int scale);
/* Set before starting the emulation/render threads. */
void nv2a_set_force_texture_lod0(bool enabled);
void nv2a_set_high_resolution_depth_textures(bool enabled);
bool nv2a_get_high_resolution_depth_textures(void);
bool nv2a_get_force_texture_lod0(void);
void nv2a_set_force_quality_filtering(bool enabled);
unsigned int nv2a_get_surface_scale_factor(void);
const uint8_t *nv2a_get_dac_palette(void);
/* Owner-renderer snapshot; unchanged palettes need only an atomic flag read. */
bool nv2a_get_dac_palette_snapshot(uint32_t ramp[256], bool force);
int nv2a_get_screen_off(void);
struct QemuConsole *nv2a_get_vga_console(void);

/* The tuned GPU's own, of no use to the stock one. */
/* Driver self-test for the GL optimization pack; why = short reason. */
/* GL 4.1 and a passing self-test, set at GL context creation (ui/xemu.c). */
extern int xemu_gl_opt_capable;
void nv2a_fifo_kick_safety(void);
void nv2a_set_game_name(const char *name, const char *before);
void nv2a_set_title_id(uint32_t title);
/* Whether the GPU's thread may draw ahead of a flip (pfifo.c) */
void nv2a_set_draw_ahead(bool on);

#endif
