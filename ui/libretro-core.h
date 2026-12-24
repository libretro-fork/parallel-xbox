/*
 * What the libretro front (ui/libretro*.c) and the machine call of each
 * other
 *
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation; either
 * version 2 of the License, or (at your option) any later version.
 */
#ifndef UI_LIBRETRO_CORE_H
#define UI_LIBRETRO_CORE_H

#include <stdbool.h>
#include <stdint.h>

struct CPUState;
struct Error;

/* ui/libretro.c: the guest waits for a device, its slice ends */
void lr_quiet_exit(struct CPUState *cpu);

/* ui/libretro-settings-stub.c */
void libretro_settings_set_base_path(const char *path);
void libretro_chihiro_mode_reset(void);

/* ui/libretro-chihiro.c */
void libretro_chihiro_update_input(void);
void libretro_chihiro_apply_pending(void);

/* ui/libretro-stubs.c: controls, by port */
extern int libretro_deadzone_percent[4];
extern bool libretro_rumble_enabled[4];
void libretro_input_latch(bool use_bitmask);
void libretro_input_stick(unsigned port, unsigned index, int16_t *x,
                          int16_t *y);
void libretro_input_set_rumble(unsigned port, uint16_t strong, uint16_t weak);
void libretro_input_create_xid_devices(void);

/* gloffscreen_libretro.c, or ui/libretro-gl-stubs.c without OpenGL */
void libretro_gl_prepare(void);
void libretro_gl_set_standalone_mode(void);

/* system/vl.c, system/runstate.c */
void xemu_libretro_change_disc(const char *path, struct Error **errp);
void qemu_libretro_clear_shutdown_request(void);
bool qemu_libretro_handle_requests(void);

#endif
