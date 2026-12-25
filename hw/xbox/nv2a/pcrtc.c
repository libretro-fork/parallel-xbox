/*
 * QEMU Geforce NV2A implementation
 *
 * Copyright (c) 2012 espes
 * Copyright (c) 2015 Jannik Vogel
 * Copyright (c) 2018-2021 Matt Borgerson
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

#include "nv2a_int.h"
#include "ui/libretro-cadence.h"

/* The lines of a frame, blank ones and all. SoulCalibur II at 720p waits
 * for the beam to pass line 720, which a count of 525 never does. */
static uint32_t raster_lines(const NV2AState *d)
{
    uint32_t last = d->pramdac.fp_vdisplay_end & 0xFFF;

    return last >= 1079 ? 1125 : last >= 719 ? 750 : 525;
}

uint64_t pcrtc_read(void *opaque, hwaddr addr, unsigned int size)
{
    (void)size;
    NV2AState *d = (NV2AState *)opaque;

    uint64_t r = 0;
    switch (addr) {
        case NV_PCRTC_INTR_0:
            r = d->pcrtc.pending_interrupts;
            break;
        case NV_PCRTC_INTR_EN_0:
            r = d->pcrtc.enabled_interrupts;
            break;
        case NV_PCRTC_START:
            r = d->pcrtc.start;
            break;
        case NV_PCRTC_RASTER: {
            /* HEURISTIC: engines that poll the beam read a scanline derived
             * from the guest's time since its last vblank, the video
             * mode's lines counted from the vblank interrupt; where the
             * hardware starts its count, and its vblank bit, are not
             * modelled. */
            int64_t interval = libretro_guest_vblank_interval_ns();
            int64_t into_frame = qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL) -
                                 d->vblank_vt;
            if (into_frame < 0) {
                into_frame = 0;
            } else if (into_frame >= interval) {
                into_frame = interval - 1;
            }
            r = muldiv64(into_frame, raster_lines(d), interval);
            break;
        }
        default:
            break;
    }


    return r;
}

void pcrtc_write(void *opaque, hwaddr addr, uint64_t val, unsigned int size)
{
    (void)size;
    NV2AState *d = (NV2AState *)opaque;



    switch (addr) {
    case NV_PCRTC_INTR_0:
        d->pcrtc.pending_interrupts &= ~val;
        nv2a_update_irq(d);
        break;
    case NV_PCRTC_INTR_EN_0:
        d->pcrtc.enabled_interrupts = val;
        nv2a_update_irq(d);
        break;
    case NV_PCRTC_START:
        val &= 0x07FFFFFF;
        // assert(val < memory_region_size(d->vram));
        d->pcrtc.start = val;
        /* Guest work: resolve the new scanout before the idle CPU advances
         * time. Core-only redraw requests retain their uncounted kicks. */
        retro_atomic_store_relaxed_int(&d->pgraph.scanout_changed, 1);
        pfifo_kick_guest(d);

        NV2A_DPRINTF("PCRTC_START - %x %x %x %x\n",
                d->vram_ptr[val+64], d->vram_ptr[val+64+1],
                d->vram_ptr[val+64+2], d->vram_ptr[val+64+3]);
        break;
    default:
        break;
    }
}
