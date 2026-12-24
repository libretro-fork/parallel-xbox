/* SPDX-License-Identifier: LGPL-2.1-or-later */
#ifndef UI_LIBRETRO_RUMBLE_H
#define UI_LIBRETRO_RUMBLE_H

#include "libretro.h"

/* ui/libretro-stubs.c: the motors the guest set since the last call */
void libretro_input_apply_rumble(retro_set_rumble_state_t set_rumble_state);

#endif
