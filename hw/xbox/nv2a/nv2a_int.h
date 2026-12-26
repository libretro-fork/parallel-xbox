/*
 * QEMU Geforce NV2A internal definitions
 *
 * Copyright (c) 2012 espes
 * Copyright (c) 2015 Jannik Vogel
 * Copyright (c) 2018-2025 Matt Borgerson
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

#ifndef HW_NV2A_INT_H
#define HW_NV2A_INT_H

#include <assert.h>

#include "qemu/osdep.h"
#include "qemu/units.h"
#include "qemu/thread.h"
#include <retro_atomic.h>
#include <rthreads/retro_eventcount.h>
#include "qemu/queue.h"
#include "qemu/main-loop.h"
#include "qapi/error.h"
#include "qemu/error-report.h"
#include "migration/vmstate.h"
#include "system/runstate.h"
#include "system/cpus.h"
#include "qemu/timer.h"
#include "ui/console.h"
#include "hw/display/vga_int.h"
#include "hw/pci/pci_device.h"
#include "exec/target_page.h"

#include "hw/hw.h"
#include "hw/display/vga.h"
#include "hw/display/vga_int.h"
#include "hw/display/vga_regs.h"
#include "hw/pci/pci.h"
#include "cpu.h"


#include "nv2a.h"
#include "pgraph/pgraph.h"
#include "debug.h"
#include "nv2a_regs.h"

#define NV2A_DEVICE(obj) OBJECT_CHECK(NV2AState, (obj), "nv2a")

#define NV2A_VBLANK_INTERVAL_NS 16666666LL

enum FIFOEngine {
    ENGINE_SOFTWARE = 0,
    ENGINE_GRAPHICS = 1,
    ENGINE_DVD = 2,
};

typedef struct DMAObject {
    unsigned int dma_class;
    unsigned int dma_target;
    hwaddr address;
    hwaddr limit;
} DMAObject;

typedef struct NV2AState {
    /*< private >*/
    PCIDevice parent_obj;
    /*< public >*/

    qemu_irq irq;
    retro_atomic_int_t exiting;

    VGACommonState vga;
    GraphicHwOps hw_ops;
    QEMUTimer *vblank_timer;
    /* QEMU_CLOCK_VIRTUAL time of the last vblank (the core's raster) */
    int64_t vblank_vt;

    MemoryRegion *vram;
    MemoryRegion vram_pci;
    uint8_t *vram_ptr;
    MemoryRegion ramin;
    uint8_t *ramin_ptr;

    MemoryRegion mmio;
    MemoryRegion block_mmio[NV_NUM_BLOCKS];

    struct {
        uint32_t pending_interrupts;
        uint32_t enabled_interrupts;
    } pmc;

    struct {
        uint32_t pending_interrupts;
        uint32_t enabled_interrupts;
        /* the pusher's, and the guest's from the vCPU without the lock
         * (pfifo_read/write, user.c): word-atomic, pfifo_reg_r/w */
        retro_atomic_int_t regs[0x2000];
        QemuMutex lock;
        /* PFIFO-protected count of GPU-owner work with this lock released.
         * Never serialized or reset mid-life; lifecycle first parks owner. */
        unsigned unlocked_work;
        sthread_t *thread;
        /* The thread's sleep, with nothing to do: an eventcount, so a kick
         * from any thread (the guest's PUT write, the vblank, the display,
         * a surface sync) is a flag and a notify, no lock taken and no
         * wakeup lost; the thread rechecks the flag between preparing and
         * committing its wait (pfifo.c). */
        retro_eventcount_t fifo_ec;
        /* The emulator thread's hold on the GPU (nv2a_lock_fifo: a reset,
         * a savestate, a renderer switch): it counts a request, the
         * thread parks between two batches, says so (parked_for_guest,
         * parked_ec) and sleeps until the count is back to zero; no lock
         * and no condition variable. */
        retro_atomic_int_t park_requests;
        retro_atomic_int_t parked_for_guest;
        retro_eventcount_t parked_ec;
        retro_atomic_int_t fifo_kick;
        retro_atomic_int_t guest_waiting; /* threads about to take lock */
        retro_atomic_int_t halt;
        /* set after PFIFO thread enters main loop */
        retro_atomic_int_t thread_running;
        /* Kicks for work the guest gave the GPU (its pushbuffer and PFIFO
         * registers: pfifo_kick_guest), and the count the thread had taken
         * when it last parked with that work done: the guest can only be
         * waiting for these (nv2a_libretro_guest_busy), not for the core's
         * own kicks (a reset's, a frame's redraw). guest_seen is the
         * thread's own: the count its pass took. */
        retro_atomic_int_t guest_kicks;
        retro_atomic_int_t guest_done;
        int guest_seen;
        /* The frontend's requests for the display drawn at a frame's end
         * (nv2a_libretro_frame_end), and the last one the thread did */
        retro_atomic_int_t frame_end_req;
        retro_atomic_int_t frame_end_done;
        /* The GPU's thread past a flip the console's GPU would wait for
         * (pfifo.c pfifo_go_ahead): the thread's own */
        struct {
            bool on;
            bool telling;     /* the flip is done: the guest hears of it all */
            uint32_t get;     /* where the pusher is: DMA_GET stays the
                               * guest's, at the flip */
            uint32_t get_held;
            hwaddr shown;     /* the front buffer the frontend last got */
            hwaddr scanout;   /* the one drawn over meanwhile */
            bool scanout_held; /* asked for, not drawn */
            /* what the guest is told of the GPU's progress, in order: the
             * fence register's value, a semaphore's in RAM, or a method that
             * did nothing then and that the guest may have changed since */
            unsigned n, told;
            struct {
                enum { AHEAD_FENCE, AHEAD_SEMAPHORE, AHEAD_SPARE } what;
                uint8_t *at;
                uint32_t value;
                uint32_t get; /* after it */
            } events[256];
        } ahead;
    } pfifo;

    struct {
        uint32_t regs[0x1000];
    } pvideo;

    struct {
        uint32_t pending_interrupts;
        uint32_t enabled_interrupts;
        uint32_t numerator;
        uint32_t denominator;
        uint64_t alarm_time;
        uint64_t time_offset;
        QEMUTimer timer;
    } ptimer;

    struct {
        uint32_t regs[0x1000];
    } pfb;

    struct PGRAPHState pgraph;

    struct {
        uint32_t pending_interrupts;
        uint32_t enabled_interrupts;
        hwaddr start;
    } pcrtc;

    struct {
        uint32_t core_clock_coeff;
        uint64_t core_clock_freq;
        uint32_t memory_clock_coeff;
        uint32_t video_clock_coeff;
        uint32_t general_control;
        uint32_t fp_vdisplay_end;
        uint32_t fp_vcrtc;
        uint32_t fp_vsync_end;
        uint32_t fp_vvalid_end;
        uint32_t fp_hdisplay_end;
        uint32_t fp_hcrtc;
        uint32_t fp_hvalid_end;
    } pramdac;

    struct {
        uint16_t write_mode_address;
        uint8_t palette[256*3];
        retro_atomic_int_t packed[256]; /* host snapshot, not serialized */
        retro_atomic_int_t dirty;
    } puserdac;

    /* Cold PRAMIN aperture/compatibility state. Existing hot offsets stay put. */
    MemoryRegion pramin_io;
    uint8_t *pramin_top; /* NULL selects the legacy instance RAM block */
    bool pramin_unified;
    bool migration_parked; /* host-only save/load hold, including failed streams */
} NV2AState;

#include "hw/xbox/nv2a/ramin.h"

void nv2a_update_irq(NV2AState *d);

/* Before a renderer draws the display for the frontend. True: not now, the
 * GPU's thread draws ahead of a flip into the buffer it would be drawn from.
 * The picture shown stays, it is what that buffer had; the display is drawn
 * once the flip is done. */
static inline bool pfifo_scanout_held(NV2AState *d)
{
    hwaddr start = d->pcrtc.start;

    if (!d->pfifo.ahead.on || start != d->pfifo.ahead.scanout) {
        d->pfifo.ahead.shown = start;
        return false;
    }
    d->pfifo.ahead.scanout_held = true;
    return true;
}

/* The guest is told of the GPU's progress by value, at addr in RAM or, with
 * NULL, in the fence register: now, or once the flip is done */
void pfifo_tell_guest(NV2AState *d, uint8_t *at, uint32_t value);
bool pfifo_ahead_tell(NV2AState *d, bool all);
void pfifo_ahead_drop(NV2AState *d);

/* Caller holds PFIFO on entry to unlock and on return from lock. Publish
 * before releasing ownership and retire only after reacquiring it. All
 * accesses to unlocked_work (including READY refusal) use this mutex; no
 * atomics, fences, driver calls or new waits. Nesting remains conservative.
 * Do not reset this counter during reset/load: those operations first park
 * the owner. Zero construction plus thread_running protects initial init. */
static inline void pfifo_renderer_work_publish(NV2AState *d)
{
    assert(d->pfifo.unlocked_work != UINT_MAX);
    d->pfifo.unlocked_work++;
}
static inline void pfifo_renderer_work_retire(NV2AState *d)
{
    assert(d->pfifo.unlocked_work);
    d->pfifo.unlocked_work--;
}
/* Keep qemu_mutex_* at the original callsite: their debug/profiling macros
 * carry __FILE__/__LINE__. Arguments here are stable owner identifiers. */
#define pfifo_renderer_work_unlock(d) do { \
    pfifo_renderer_work_publish(d); \
    qemu_mutex_unlock(&(d)->pfifo.lock); \
} while (0)
#define pfifo_renderer_work_lock(d) do { \
    qemu_mutex_lock(&(d)->pfifo.lock); \
    pfifo_renderer_work_retire(d); \
} while (0)

/* A PFIFO register: relaxed, a plain load or store; the pusher's and the
 * guest's accesses are each one word */
static inline uint32_t pfifo_reg_r(NV2AState *d, unsigned int r)
{
    return (uint32_t)retro_atomic_load_relaxed_int(&d->pfifo.regs[r]);
}

static inline void pfifo_reg_w(NV2AState *d, unsigned int r, uint32_t v)
{
    retro_atomic_store_relaxed_int(&d->pfifo.regs[r], (int)v);
}

#define PFIFO_REG_SET_MASK(d, r, mask, v)  \
    do {                                    \
        uint32_t pfifo_v_ = pfifo_reg_r((d), (r)); \
        SET_MASK(pfifo_v_, (mask), (v));    \
        pfifo_reg_w((d), (r), pfifo_v_);    \
    } while (0)

#define DEFINE_PROTO(n) \
    uint64_t n##_read(void *opaque, hwaddr addr, unsigned int size); \
    void n##_write(void *opaque, hwaddr addr, uint64_t val, unsigned int size);

DEFINE_PROTO(pmc)
DEFINE_PROTO(pbus)
DEFINE_PROTO(pfifo)
DEFINE_PROTO(prma)
DEFINE_PROTO(pvideo)
DEFINE_PROTO(ptimer)
DEFINE_PROTO(pcounter)
DEFINE_PROTO(pvpe)
DEFINE_PROTO(ptv)
DEFINE_PROTO(prmfb)
DEFINE_PROTO(prmvio)
DEFINE_PROTO(pfb)
DEFINE_PROTO(pstraps)
DEFINE_PROTO(pgraph)
DEFINE_PROTO(pcrtc)
DEFINE_PROTO(prmcio)
DEFINE_PROTO(pramdac)
DEFINE_PROTO(prmdio)
// DEFINE_PROTO(pramin)
DEFINE_PROTO(user)
#undef DEFINE_PROTO

/* The cost model's compression flag, from the PFB region registers. */
void pfb_update_zcomp(NV2AState *d);

DMAObject nv_dma_load(NV2AState *d, hwaddr dma_obj_address);
void *nv_dma_map(NV2AState *d, hwaddr dma_obj_address, hwaddr *len);

/**
 * Clips an image blit to fit into a GPU tile it overlaps.
 * @param blit_base_address Address of the blit target
 * @param len Length of the blit in bytes
 * @return The adjusted length
 */
hwaddr nv_clip_gpu_tile_blit(NV2AState *d, hwaddr blit_base_address,
                             hwaddr len);

void ptimer_init(NV2AState *d);
void ptimer_reset(NV2AState *d);

#endif
