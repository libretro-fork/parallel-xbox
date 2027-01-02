/*
 * QEMU Geforce NV2A implementation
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

#include "nv2a_int.h"
#include <rthreads/rthreads.h>

typedef struct RAMHTEntry {
    uint32_t handle;
    hwaddr instance;
    enum FIFOEngine engine;
    unsigned int channel_id : 5;
    bool valid;
} RAMHTEntry;

static void pfifo_run_pusher(NV2AState *d);
static uint32_t ramht_hash(NV2AState *d, uint32_t handle);
static RAMHTEntry ramht_lookup(NV2AState *d, uint32_t handle);

/* PFIFO - MMIO and DMA FIFO submission to PGRAPH and VPE */
/* The guest's PFIFO registers, from the vCPU, with no lock: the interrupt
 * words are the vCPU's alone, the rest single words the pfifo thread
 * reads at its next method (after the kick a write gives) */
uint64_t pfifo_read(void *opaque, hwaddr addr, unsigned int size)
{
    (void)size;
    NV2AState *d = (NV2AState *)opaque;

    uint64_t r = 0;
    switch (addr) {
    case NV_PFIFO_INTR_0:
        r = d->pfifo.pending_interrupts;
        break;
    case NV_PFIFO_INTR_EN_0:
        r = d->pfifo.enabled_interrupts;
        break;
    case NV_PFIFO_RUNOUT_STATUS:
        r = NV_PFIFO_RUNOUT_STATUS_LOW_MARK; /* low mark empty */
        break;
    default:
        r = pfifo_reg_r(d, addr);
        break;
    }


    return r;
}

void pfifo_write(void *opaque, hwaddr addr, uint64_t val, unsigned int size)
{
    (void)size;
    NV2AState *d = (NV2AState *)opaque;



    switch (addr) {
    case NV_PFIFO_INTR_0:
        d->pfifo.pending_interrupts &= ~val;
        nv2a_update_irq(d);
        break;
    case NV_PFIFO_INTR_EN_0:
        d->pfifo.enabled_interrupts = val;
        nv2a_update_irq(d);
        break;
    default:
        pfifo_reg_w(d, addr, (uint32_t)val);
        break;
    }

    pfifo_kick_guest(d);
}

/* Work the guest gave the GPU: counted first, then the kick that has the
 * thread take the count (pfifo_thread) */
void pfifo_kick_guest(NV2AState *d)
{
    retro_atomic_fetch_add_seq_cst_int(&d->pfifo.guest_kicks, 1);
    pfifo_kick(d);
}

/* From any thread, no lock: the flag, then the thread's eventcount. */
void pfifo_kick(NV2AState *d)
{
    retro_atomic_store_release_int(&d->pfifo.fifo_kick, 1);
    retro_eventcount_notify(&d->pfifo.fifo_ec);
}

static bool can_fifo_access(NV2AState *d) {
    return pgraph_reg_r(&d->pgraph, NV_PGRAPH_FIFO) &
           NV_PGRAPH_FIFO_ACCESS;
}

/* If NV097_FLIP_STALL was executed, check if the flip has completed.
 * This will usually happen in the VSYNC interrupt handler.
 */
static bool is_flip_stall_complete(NV2AState *d)
{
    PGRAPHState *pg = &d->pgraph;

    uint32_t s = pgraph_reg_r(pg, NV_PGRAPH_SURFACE);

    NV2A_DPRINTF("flip stall read: %d, write: %d, modulo: %d\n",
        GET_MASK(s, NV_PGRAPH_SURFACE_READ_3D),
        GET_MASK(s, NV_PGRAPH_SURFACE_WRITE_3D),
        GET_MASK(s, NV_PGRAPH_SURFACE_MODULO_3D));

    if (GET_MASK(s, NV_PGRAPH_SURFACE_READ_3D)
        != GET_MASK(s, NV_PGRAPH_SURFACE_WRITE_3D)) {
        return true;
    }

    return false;
}

/* After a flip the console's GPU waits for the vblank that shows it, and the
 * game, which hands over its next frame meanwhile, then waits for the GPU to
 * draw that: here, with a frame of the GPU's taking its thread as long as one
 * of the game's takes the CPU, the two took turns. The thread goes on
 * instead, and the guest is told nothing of it: DMA_GET stays at the flip, and
 * what the GPU says of its progress is said once the flip is done, in order
 * (pfifo_ahead_tell). What the guest sees is a GPU that waited and was then
 * very quick.
 *
 * The buffer drawn into is the one on the screen until that vblank, so the
 * frontend has to have it first (shown), and is given no other picture of it
 * (pfifo_scanout_held). */
static retro_atomic_int_t draw_ahead;

void nv2a_set_draw_ahead(bool on)
{
    retro_atomic_store_relaxed_int(&draw_ahead, on);
}

static bool pfifo_ahead_may_start(NV2AState *d)
{
    return retro_atomic_load_relaxed_int(&draw_ahead) &&
           pgraph_renderer(&d->pgraph)->ops.ahead_latch &&
           d->pfifo.ahead.shown == d->pcrtc.start &&
           !retro_atomic_load_relaxed_int(&d->pgraph.scanout_changed) &&
           !retro_atomic_load_relaxed_int(&d->pgraph.sync_pending) &&
           /* the overlay is drawn over the front buffer anew each time */
           !(d->pvideo.regs[NV_PVIDEO_BUFFER] &
             (NV_PVIDEO_BUFFER_0_USE | NV_PVIDEO_BUFFER_1_USE));
}

static void ahead_event(NV2AState *d, int what, uint8_t *at, uint32_t value)
{
    unsigned n = d->pfifo.ahead.n++;

    assert(n < ARRAY_SIZE(d->pfifo.ahead.events)); /* pfifo_go_ahead */
    d->pfifo.ahead.events[n].what = what;
    d->pfifo.ahead.events[n].at = at;
    d->pfifo.ahead.events[n].value = value;
    /* (the pusher stores its place after the method) */
    d->pfifo.ahead.events[n].get = d->pfifo.ahead.get + 4;
}

#define METHOD_HEADER_ONE (1u << 18) /* a header's count: one parameter */

/* Whether D3D made the method whose parameter is at word one that interrupts,
 * since the thread read what it was: D3D writes the method, then the
 * parameter, which the caller saw. */
static bool pfifo_made_interrupt(unsigned method, const uint32_t *word,
                                 uint32_t get)
{
    return method == NV097_SET_COLOR_CLEAR_VALUE && get >= 4 &&
           ldl_le_p(word - 1) == (NV097_NO_OPERATION | METHOD_HEADER_ONE);
}

/* Whether a method can run ahead of the flip: not one with an effect the
 * guest sees and that cannot be held back. word: where its parameter is. */
static bool pfifo_go_ahead(NV2AState *d, unsigned subchannel,
                           unsigned method, uint32_t *word)
{
    uint32_t parameter = ldl_le_p(word);
    unsigned grclass = GET_MASK(pgraph_reg_r(&d->pgraph,
                                             NV_PGRAPH_CTX_CACHE1 +
                                                 subchannel * 4),
                                NV_PGRAPH_CTX_SWITCH1_GRCLASS);
    bool spare = false;

    if (method < 0x100 || (!d->pfifo.ahead.on && !pfifo_ahead_may_start(d)) ||
        d->pfifo.ahead.n == ARRAY_SIZE(d->pfifo.ahead.events)) {
        return false;
    }
    switch (grclass) {
    case NV_KELVIN_PRIMITIVE:
        /* D3D leaves a method of no effect after each fence. To wait for the
         * fence it looks at DMA_GET, and if the GPU is not there yet makes
         * it one that interrupts, in the pushbuffer. */
        spare = !parameter && (method == NV097_NO_OPERATION ||
                               method == NV097_SET_COLOR_CLEAR_VALUE);
        if ((method == NV097_NO_OPERATION && parameter) || /* interrupts */
            (method >= NV097_SET_FLIP_READ && method <= NV097_FLIP_STALL) ||
            method == NV097_SET_CONTEXT_DMA_REPORT ||
            method == NV097_GET_REPORT) {
            return false;
        }
        break;
    case NV_CONTEXT_PATTERN: /* D3D's fence */
    case NV_CONTEXT_SURFACES_2D:
    case NV_BETA:
        break;
    default: /* a blit's result is in RAM */
        return false;
    }
    if (!d->pfifo.ahead.on) {
        d->pfifo.ahead.on = true;
        d->pfifo.ahead.telling = false;
        d->pfifo.ahead.n = d->pfifo.ahead.told = 0;
        d->pfifo.ahead.get_held = d->pfifo.ahead.get =
            pfifo_reg_r(d, NV_PFIFO_CACHE1_DMA_GET);
        d->pfifo.ahead.scanout = d->pcrtc.start;
        d->pfifo.ahead.scanout_held = false;
    }
    /* (looked at again in pfifo_ahead_tell, whichever it is by now) */
    if ((spare && d->pfifo.ahead.get >= 4 &&
         ldl_le_p(word - 1) == (method | METHOD_HEADER_ONE)) ||
        (grclass == NV_KELVIN_PRIMITIVE &&
         pfifo_made_interrupt(method, word, d->pfifo.ahead.get))) {
        ahead_event(d, AHEAD_SPARE, (uint8_t *)word, 0);
    }
    return true;
}

static void tell_guest_now(NV2AState *d, uint8_t *at, uint32_t value)
{
    if (at) {
        stl_le_p((uint32_t *)at, value);
    } else {
        pgraph_fence_publish(&d->pgraph, value);
    }
}

void pfifo_tell_guest(NV2AState *d, uint8_t *at, uint32_t value)
{
    if (d->pfifo.ahead.on) {
        ahead_event(d, at ? AHEAD_SEMAPHORE : AHEAD_FENCE, at, value);
    } else {
        tell_guest_now(d, at, value);
    }
}

/* D3D changes a method into one that interrupts, then looks at DMA_GET, and
 * sleeps if the GPU is not there yet. Here DMA_GET says that it is, then the
 * method is looked at: with a full fence between the two on both sides
 * (user_read), D3D does not sleep or the thread sees the change. The other
 * way round the game slept for good, once in some minutes. */
static void ahead_show_get(NV2AState *d, uint32_t get)
{
    /* unless the guest moved it itself */
    if (pfifo_reg_r(d, NV_PFIFO_CACHE1_DMA_GET) == d->pfifo.ahead.get_held) {
        pfifo_reg_w(d, NV_PFIFO_CACHE1_DMA_GET, get);
        d->pfifo.ahead.get_held = get;
    }
    retro_atomic_thread_fence_seq_cst();
}

/* The guest hears of what ran since the flip, up to a method that interrupts
 * it: the GPU waits there until the guest is done with that, and the rest is
 * for after. all: a state is saved, which has the GPU where its thread is.
 * Returns whether the guest knows everything. */
bool pfifo_ahead_tell(NV2AState *d, bool all)
{
    /* the draws' effects before the word of them */
    retro_atomic_thread_fence_release();
    while (d->pfifo.ahead.told < d->pfifo.ahead.n) {
        unsigned i = d->pfifo.ahead.told++;
        uint8_t *at = d->pfifo.ahead.events[i].at;
        uint32_t value = d->pfifo.ahead.events[i].value;

        if (d->pfifo.ahead.events[i].what != AHEAD_SPARE) {
            tell_guest_now(d, at, value);
            continue;
        }
        ahead_show_get(d, d->pfifo.ahead.events[i].get);
        value = ldl_le_p((uint32_t *)at);
        if (value &&
            ldl_le_p((uint32_t *)at - 1) ==
                (NV097_NO_OPERATION | METHOD_HEADER_ONE) &&
            !pgraph_pending_bit(&d->pgraph, NV_PGRAPH_INTR_ERROR)) {
            pgraph_method(d, 0, NV097_NO_OPERATION, value, &value, 1, 1, true);
            if (!all) {
                return false;
            }
        }
    }
    d->pfifo.ahead.n = d->pfifo.ahead.told = 0;
    ahead_show_get(d, d->pfifo.ahead.get);
    return true;
}

/* A state or a reset takes the place of all this. The front buffer it has is
 * to be shown first. */
void pfifo_ahead_drop(NV2AState *d)
{
    d->pfifo.ahead.on = false;
    d->pfifo.ahead.n = d->pfifo.ahead.told = 0;
    d->pfifo.ahead.shown = ~(hwaddr)0;
}

/* in the pusher's batch */
static bool pfifo_stall_for_flip(NV2AState *d)
{
    bool should_stall = false;

    if (d->pfifo.ahead.on) {
        return true; /* until pfifo_ahead_done */
    }
    if (retro_atomic_load_relaxed_int(&d->pgraph.waiting_for_flip)) {
        if (!is_flip_stall_complete(d)) {
            should_stall = true;
        } else {
            retro_atomic_store_relaxed_int(&d->pgraph.waiting_for_flip, 0);
        }
    }

    return should_stall;
}

/* Between two methods, ahead of a flip. False: the flip is done, and the GPU
 * waits for the guest at something that came after it. */
static bool pfifo_ahead_done(NV2AState *d)
{
    if (!d->pfifo.ahead.telling) {
        if (!is_flip_stall_complete(d)) {
            return true;
        }
        /* before the guest is told, which writes over it then */
        if (pgraph_renderer(&d->pgraph)->ops.ahead_latch) {
            pgraph_renderer(&d->pgraph)->ops.ahead_latch(d);
        }
        d->pfifo.ahead.telling = true;
        retro_atomic_store_relaxed_int(&d->pgraph.waiting_for_flip, 0);
    }
    if (!pfifo_ahead_tell(d, false)) {
        return false;
    }
    d->pfifo.ahead.on = false;
    if (d->pfifo.ahead.scanout_held) {
        retro_atomic_store_relaxed_int(&d->pgraph.scanout_changed, 1);
    }
    return true;
}

static bool pfifo_puller_should_stall(NV2AState *d, unsigned subchannel,
                                      unsigned method, uint32_t *word)
{
    return d->pgraph.host_flip_pending ||
           (pfifo_stall_for_flip(d) &&
            !pfifo_go_ahead(d, subchannel, method, word)) ||
           pgraph_pending_bit(&d->pgraph, NV_PGRAPH_INTR_ERROR) ||
           pgraph_pending_bit(&d->pgraph, NV_PGRAPH_INTR_CONTEXT_SWITCH) ||
           !can_fifo_access(d);
}

/* The core's emulator thread waits with the guest's time stopped while the
 * GPU works (ui/libretro.c), and is woken when this thread parks */
retro_atomic_int_t nv2a_libretro_waiter;
/* While it is set a flip held for the host's GPU is work under way, looked
 * at until it is through (ui/libretro.c lr_run_to_load): the game's frames
 * do not go by meanwhile */
retro_atomic_int_t nv2a_libretro_waits_for_flips;

/* Idle report checks never wait inside the graphics driver. Submitted
 * reports are retried after yielding, without a host-time polling interval. */
static inline void pfifo_idle_wait(NV2AState *d)
{
    const PGRAPHRenderer *renderer = pgraph_renderer(&d->pgraph);
    bool retry = false;

    if (!d->pgraph.host_flip_pending &&
        d->pgraph.reports_pending && renderer &&
        renderer->ops.poll_pending_report) {
        int status;

        pfifo_renderer_work_unlock(d);
        status = renderer->ops.poll_pending_report(d);
        pfifo_renderer_work_lock(d);
        if (status > 0) {
            return;
        }
        retry = status == 0;
    }
    if (d->pgraph.host_flip_pending &&
        retro_atomic_load_relaxed_int(&nv2a_libretro_waits_for_flips)) {
        retry = true;
    }
    /* The wait is prepared under the lock and committed without it: a
     * kick between the two (the flag set after the prepare) cancels it,
     * one before was seen by the check. One wait, as upstream's:
     * nv2a_lock_fifo wakes the thread without a kick to have it park for
     * the guest (park_requests). */
    if (!retro_atomic_load_acquire_int(&d->pfifo.fifo_kick)) {
        int key = retro_eventcount_prepare_wait(&d->pfifo.fifo_ec);
        if (retro_atomic_load_acquire_int(&d->pfifo.fifo_kick) ||
            retro_atomic_load_acquire_int(&d->pfifo.park_requests) ||
            retro_atomic_load_acquire_int(&d->exiting)) {
            retro_eventcount_cancel_wait(&d->pfifo.fifo_ec);
            return;
        }
        /* The frame's work done, where the thread would park: the display
         * drawn from what it left, if the frontend asked at its frame's end
         * (nv2a_libretro_frame_end). No frontend waits for this acknowledgement;
         * round again and publish guest completion at the park below. */
        int end = retro_atomic_load_acquire_int(&d->pfifo.frame_end_req);
        if (end != retro_atomic_load_relaxed_int(&d->pfifo.frame_end_done)) {
            retro_eventcount_cancel_wait(&d->pfifo.fifo_ec);
            retro_atomic_store_relaxed_int(&d->pgraph.scanout_changed, 1);
            pgraph_process_pending(d);
            retro_atomic_store_relaxed_int(&d->pfifo.frame_end_done, end);
            return;
        }
        /* a Dekker handshake with the emulator thread's wait (ui/libretro.c
         * lr_run_frame, nv2a_libretro_switch_renderer): the guest's work
         * this pass took marked done, a full fence, then the look at the
         * waiter flag, which that thread stores and fences before it looks
         * (nv2a_libretro_guest_busy) */
        bool guest_waits = !retry && renderer &&
                           renderer->ops.guest_waits &&
                           renderer->ops.guest_waits(d);
        if (!retry && !guest_waits) {
            retro_atomic_store_release_int(&d->pfifo.guest_done,
                                           d->pfifo.guest_seen);
        }
        retro_atomic_thread_fence_seq_cst();
        if (!retry && !guest_waits &&
            retro_atomic_load_relaxed_int(&nv2a_libretro_waiter)) {
            qemu_notify_event();
        }
        qemu_mutex_unlock(&d->pfifo.lock);
        if (retry) {
            /* Fences and queries expose no completion callback. Yield and
             * retry the readiness check without a host-time interval. A kick
             * remains published for the next pass; guest_done stays
             * unchanged. */
            retro_eventcount_cancel_wait(&d->pfifo.fifo_ec);
            sthread_yield();
        } else {
            retro_eventcount_commit_wait(&d->pfifo.fifo_ec, key);
        }
        qemu_mutex_lock(&d->pfifo.lock);
    }
}

/* Both locks held, pfifo's then pgraph's: the pusher takes them for a
 * batch of methods (pfifo_run_pusher), where each method used to trade
 * one for the other and back. */
static ssize_t pfifo_run_puller(NV2AState *d, uint32_t method_entry,
                                uint32_t parameter, uint32_t *parameters,
                                size_t num_words_available,
                                size_t max_lookahead_words)
{
    uint32_t method = method_entry & 0x1FFC;
    uint32_t subchannel =
        GET_MASK(method_entry, NV_PFIFO_CACHE1_METHOD_SUBCHANNEL);
    ssize_t num_proc = -1;

    if (pfifo_puller_should_stall(d, subchannel, method, parameters)) {
        return -1;
    }

    // TODO think more about locking

    /* (the pusher has just taken the low mark away) */
    if (!GET_MASK(pfifo_reg_r(d, NV_PFIFO_CACHE1_PULL0), NV_PFIFO_CACHE1_PULL0_ACCESS)) {
        return -1;
    }

    bool inc = !GET_MASK(method_entry, NV_PFIFO_CACHE1_METHOD_TYPE);

    if (method == 0) {
        RAMHTEntry entry = ramht_lookup(d, parameter);
        assert(entry.valid);
        // assert(entry.channel_id == state->channel_id);
        assert(entry.engine == ENGINE_GRAPHICS);

        /* the engine is bound to the subchannel */
        assert(subchannel < 8);
        PFIFO_REG_SET_MASK(d, NV_PFIFO_CACHE1_ENGINE, 3 << (4*subchannel), entry.engine);
        PFIFO_REG_SET_MASK(d, NV_PFIFO_CACHE1_PULL1, NV_PFIFO_CACHE1_PULL1_ENGINE, entry.engine);

        // Switch contexts if necessary
        if (can_fifo_access(d)) {
            pgraph_context_switch(d, entry.channel_id);
            if (!pgraph_pending_bit(&d->pgraph,
                                    NV_PGRAPH_INTR_CONTEXT_SWITCH)) {
                num_proc =
                    pgraph_method(d, subchannel, 0, entry.instance, parameters,
                                  num_words_available, max_lookahead_words, inc);
            }
        }

    } else if (method >= 0x100) {
        // method passed to engine

        /* methods that take objects.
         * TODO: Check this range is correct for the nv2a */
        if (method >= 0x180 && method < 0x200) {
            //bql_lock();
            RAMHTEntry entry = ramht_lookup(d, parameter);
            assert(entry.valid);
            // assert(entry.channel_id == state->channel_id);
            parameter = entry.instance;
            //bql_unlock();
        }

        enum FIFOEngine engine =
            (pfifo_reg_r(d, NV_PFIFO_CACHE1_ENGINE) >> (4 * subchannel)) & 3;
        assert(engine == ENGINE_GRAPHICS);
        PFIFO_REG_SET_MASK(d, NV_PFIFO_CACHE1_PULL1, NV_PFIFO_CACHE1_PULL1_ENGINE, engine);

        if (can_fifo_access(d)) {
            num_proc =
                pgraph_method(d, subchannel, method, parameter, parameters,
                              num_words_available, max_lookahead_words, inc);
        }
    } else {
        assert(!"Unrecognized pfifo puller method");
    }

    if (num_proc > 0) {
        pfifo_reg_w(d, NV_PFIFO_CACHE1_STATUS, pfifo_reg_r(d, NV_PFIFO_CACHE1_STATUS) | NV_PFIFO_CACHE1_STATUS_LOW_MARK);
    }

    return num_proc;
}

#define PFIFO_METHOD_BATCH 64

/* A guest thread (the vCPU, the display) about to take the fifo lock says
 * so, and the pusher ends its batch at the next method. */
void pfifo_guest_lock(NV2AState *d)
{
    retro_atomic_fetch_add_int(&d->pfifo.guest_waiting, 1);
    qemu_mutex_lock(&d->pfifo.lock);
    retro_atomic_fetch_sub_int(&d->pfifo.guest_waiting, 1);
}

static bool pfifo_pusher_should_stall(NV2AState *d)
{
    return !can_fifo_access(d) ||
           pgraph_pending_bit(&d->pgraph, NV_PGRAPH_INTR_ERROR);
}

/* the next word to read: the guest's to see, which has no lock, unless the
 * thread is ahead of it */
static void pfifo_pusher_at(NV2AState *d, uint32_t get)
{
    if (d->pfifo.ahead.on) {
        d->pfifo.ahead.get = get;
    } else {
        pfifo_reg_w(d, NV_PFIFO_CACHE1_DMA_GET, get);
    }
}

static void pfifo_run_pusher(NV2AState *d)
{

    if (!GET_MASK(pfifo_reg_r(d, NV_PFIFO_CACHE1_PUSH0), NV_PFIFO_CACHE1_PUSH0_ACCESS) ||
        !GET_MASK(pfifo_reg_r(d, NV_PFIFO_CACHE1_DMA_PUSH), NV_PFIFO_CACHE1_DMA_PUSH_ACCESS) ||
        GET_MASK(pfifo_reg_r(d, NV_PFIFO_CACHE1_DMA_PUSH), NV_PFIFO_CACHE1_DMA_PUSH_STATUS)) {
        return;
    }

    unsigned int channel_id = GET_MASK(pfifo_reg_r(d, NV_PFIFO_CACHE1_PUSH1),
                                       NV_PFIFO_CACHE1_PUSH1_CHID);


    /* Channel running DMA mode */
    uint32_t channel_modes = pfifo_reg_r(d, NV_PFIFO_MODE);
    assert(channel_modes & (1 << channel_id));

    assert(GET_MASK(pfifo_reg_r(d, NV_PFIFO_CACHE1_PUSH1), NV_PFIFO_CACHE1_PUSH1_MODE)
            == NV_PFIFO_CACHE1_PUSH1_MODE_DMA);

    /* We're running so there should be no pending errors... */
    assert(GET_MASK(pfifo_reg_r(d, NV_PFIFO_CACHE1_DMA_STATE), NV_PFIFO_CACHE1_DMA_STATE_ERROR)
            == NV_PFIFO_CACHE1_DMA_STATE_ERROR_NONE);

    hwaddr dma_instance =
        GET_MASK(pfifo_reg_r(d, NV_PFIFO_CACHE1_DMA_INSTANCE),
                 NV_PFIFO_CACHE1_DMA_INSTANCE_ADDRESS) << 4;

    hwaddr dma_len;
    uint8_t *dma = nv_dma_map(d, dma_instance, &dma_len);
    /* The methods run in batches under the FIFO's lock, let go between
     * batches and at once when a guest thread wants it (pfifo_guest_lock).
     * PGRAPH has no lock: the CPU's accesses to the surfaces' memory come
     * through PGRAPHCpuAccess, served here before each method. */
    unsigned batch = 0;
    PGRAPHState *pg = &d->pgraph;
    while (!pfifo_pusher_should_stall(d)) {
        /* (first, for the guest may be waiting for no more than what has
         * run, with nothing after it) */
        if (d->pfifo.ahead.on && !pfifo_ahead_done(d)) {
            break;
        }
        if (++batch == PFIFO_METHOD_BATCH ||
            retro_atomic_load_acquire_int(&d->pfifo.guest_waiting)) {
            batch = 0;
            qemu_mutex_unlock(&d->pfifo.lock);
            qemu_mutex_lock(&d->pfifo.lock);
            /* nv_dma_map's mapping holds; the registers may have moved */
        }
        if ((retro_atomic_load_relaxed_int(&pg->cpu.touched) ||
             retro_atomic_load_relaxed_int(&pg->cpu.dl_pending)) &&
            pgraph_renderer(pg)->ops.cpu_access_service) {
            pgraph_renderer(pg)->ops.cpu_access_service(d);
        }
        uint32_t dma_get_v = d->pfifo.ahead.on ?
            d->pfifo.ahead.get : pfifo_reg_r(d, NV_PFIFO_CACHE1_DMA_GET);
        /* the guest's, written without the lock (user_write) */
        uint32_t dma_put_v = (uint32_t)retro_atomic_load_acquire_int(
            &d->pfifo.regs[NV_PFIFO_CACHE1_DMA_PUT]);

        if (dma_get_v == dma_put_v) break;
        if (dma_get_v >= dma_len) {
            assert(!"Dma value is out of range in PFIFO pusher");
            PFIFO_REG_SET_MASK(d, NV_PFIFO_CACHE1_DMA_STATE, NV_PFIFO_CACHE1_DMA_STATE_ERROR,
                     NV_PFIFO_CACHE1_DMA_STATE_ERROR_PROTECTION);
            break;
        }

        /* Words the pusher may read from GET: up to PUT, or, once PUT has
         * wrapped to the start of the ring, up to the end of the DMA
         * object, limit + 1 (the jump word there brings GET back). The unsigned
         * PUT - GET was a huge count on a wrapped ring, and the
         * DRAW_ARRAYS lookahead then took the previous lap's words past
         * the jump for more draws: GET left the object (Crazy Taxi at
         * 10x, the pusher a lap behind while the city loads). */
        uint32_t dma_end = (uint32_t)((dma_len + 1) & ~(hwaddr)3);
        size_t num_words_available =
            (dma_put_v >= dma_get_v ? dma_put_v : dma_end) - dma_get_v;
        assert(num_words_available % 4 == 0);
        num_words_available /= 4;

        uint32_t *word_ptr = (uint32_t*)(dma + dma_get_v);
        uint32_t word = ldl_le_p(word_ptr);
        dma_get_v += 4;

        /* read once and written once a command */
        uint32_t dma_state = pfifo_reg_r(d, NV_PFIFO_CACHE1_DMA_STATE);
        uint32_t method_type =
            GET_MASK(dma_state, NV_PFIFO_CACHE1_DMA_STATE_METHOD_TYPE);
        uint32_t method_subchannel =
            GET_MASK(dma_state, NV_PFIFO_CACHE1_DMA_STATE_SUBCHANNEL);
        uint32_t method =
            GET_MASK(dma_state, NV_PFIFO_CACHE1_DMA_STATE_METHOD) << 2;
        uint32_t method_count =
            GET_MASK(dma_state, NV_PFIFO_CACHE1_DMA_STATE_METHOD_COUNT);

        uint32_t subroutine_state =
            GET_MASK(pfifo_reg_r(d, NV_PFIFO_CACHE1_DMA_SUBROUTINE), NV_PFIFO_CACHE1_DMA_SUBROUTINE_STATE);

    parameter:
        if (method_count) {
            /* data word of methods command */
            pfifo_reg_w(d, NV_PFIFO_CACHE1_DMA_DATA_SHADOW, word);

            assert((method & 3) == 0);
            if (word && method_count == 1 &&
                pfifo_made_interrupt(method, word_ptr, dma_get_v - 4)) {
                method = NV097_NO_OPERATION;
            }
            uint32_t method_entry = 0;
            SET_MASK(method_entry, NV_PFIFO_CACHE1_METHOD_ADDRESS, method >> 2);
            SET_MASK(method_entry, NV_PFIFO_CACHE1_METHOD_TYPE, method_type);
            SET_MASK(method_entry, NV_PFIFO_CACHE1_METHOD_SUBCHANNEL,
                     method_subchannel);

            pfifo_reg_w(d, NV_PFIFO_CACHE1_STATUS, pfifo_reg_r(d, NV_PFIFO_CACHE1_STATUS) & ~NV_PFIFO_CACHE1_STATUS_LOW_MARK);

            ssize_t num_words_processed =
                pfifo_run_puller(d, method_entry, word, word_ptr,
                                 MIN(method_count, num_words_available),
                                 num_words_available);
            /* A deferred method may consume no words. Leave GET and the
             * method count untouched and yield to the owner loop; its
             * completion path must kick the FIFO before it can be retried. */
            if (num_words_processed <= 0) {
                break;
            }

            dma_get_v += (num_words_processed-1)*4;

            /* (the method may have let the lock go) */
            dma_state = pfifo_reg_r(d, NV_PFIFO_CACHE1_DMA_STATE);
            if (method_type == NV_PFIFO_CACHE1_DMA_STATE_METHOD_TYPE_INC) {
                SET_MASK(dma_state, NV_PFIFO_CACHE1_DMA_STATE_METHOD,
                         (method + 4*num_words_processed) >> 2);
            }
            SET_MASK(dma_state, NV_PFIFO_CACHE1_DMA_STATE_METHOD_COUNT,
                     method_count - MIN(method_count, num_words_processed));
            pfifo_reg_w(d, NV_PFIFO_CACHE1_DMA_STATE, dma_state);

            pfifo_reg_w(d, NV_PFIFO_CACHE1_DMA_DCOUNT, pfifo_reg_r(d, NV_PFIFO_CACHE1_DMA_DCOUNT) + num_words_processed);
        } else {
            /* no command active - this is the first word of a new one */
            pfifo_reg_w(d, NV_PFIFO_CACHE1_DMA_RSVD_SHADOW, word);

            /* match all forms */
            if ((word & 0xe0000003) == 0x20000000) {
                /* old jump */
                pfifo_reg_w(d, NV_PFIFO_CACHE1_DMA_GET_JMP_SHADOW, dma_get_v);
                dma_get_v = word & 0x1fffffff;
                NV2A_DPRINTF("pb OLD_JMP 0x%x\n", dma_get_v);
            } else if ((word & 3) == 1) {
                /* jump */
                pfifo_reg_w(d, NV_PFIFO_CACHE1_DMA_GET_JMP_SHADOW, dma_get_v);
                dma_get_v = word & 0xfffffffc;
                NV2A_DPRINTF("pb JMP 0x%x\n", dma_get_v);
            } else if ((word & 3) == 2) {
                /* call */
                if (subroutine_state) {
                    PFIFO_REG_SET_MASK(d, NV_PFIFO_CACHE1_DMA_STATE, NV_PFIFO_CACHE1_DMA_STATE_ERROR,
                             NV_PFIFO_CACHE1_DMA_STATE_ERROR_CALL);
                    break;
                } else {
                    pfifo_reg_w(d, NV_PFIFO_CACHE1_DMA_SUBROUTINE, dma_get_v);
                    PFIFO_REG_SET_MASK(d, NV_PFIFO_CACHE1_DMA_SUBROUTINE,
                             NV_PFIFO_CACHE1_DMA_SUBROUTINE_STATE, 1);
                    dma_get_v = word & 0xfffffffc;
                    NV2A_DPRINTF("pb CALL 0x%x\n", dma_get_v);
                }
            } else if (word == 0x00020000) {
                /* return */
                if (!subroutine_state) {
                    PFIFO_REG_SET_MASK(d, NV_PFIFO_CACHE1_DMA_STATE, NV_PFIFO_CACHE1_DMA_STATE_ERROR,
                             NV_PFIFO_CACHE1_DMA_STATE_ERROR_RETURN);
                    // break;
                } else {
                    dma_get_v = pfifo_reg_r(d, NV_PFIFO_CACHE1_DMA_SUBROUTINE) & 0xfffffffc;
                    PFIFO_REG_SET_MASK(d, NV_PFIFO_CACHE1_DMA_SUBROUTINE,
                             NV_PFIFO_CACHE1_DMA_SUBROUTINE_STATE, 0);
                    NV2A_DPRINTF("pb RET 0x%x\n", dma_get_v);
                }
            } else if ((word & 0xe0030003) == 0 ||
                       (word & 0xe0030003) == 0x40000000) {
                /* methods, increasing or not */
                SET_MASK(dma_state, NV_PFIFO_CACHE1_DMA_STATE_METHOD,
                         (word & 0x1fff) >> 2);
                SET_MASK(dma_state, NV_PFIFO_CACHE1_DMA_STATE_SUBCHANNEL,
                         (word >> 13) & 7);
                SET_MASK(dma_state, NV_PFIFO_CACHE1_DMA_STATE_METHOD_COUNT,
                         (word >> 18) & 0x7ff);
                SET_MASK(dma_state, NV_PFIFO_CACHE1_DMA_STATE_METHOD_TYPE,
                         word >> 30 ? NV_PFIFO_CACHE1_DMA_STATE_METHOD_TYPE_NON_INC
                                    : NV_PFIFO_CACHE1_DMA_STATE_METHOD_TYPE_INC);
                pfifo_reg_w(d, NV_PFIFO_CACHE1_DMA_STATE, dma_state);
                pfifo_reg_w(d, NV_PFIFO_CACHE1_DMA_DCOUNT, 0);
                method_count = (word >> 18) & 0x7ff;
                if (method_count && num_words_available > 1) {
                    /* Nearly all: its parameters are there too. What is
                     * looked at before a word was, for this one, and what
                     * stops a method is in the puller. */
                    pfifo_pusher_at(d, dma_get_v);
                    method_type = word >> 30
                        ? NV_PFIFO_CACHE1_DMA_STATE_METHOD_TYPE_NON_INC
                        : NV_PFIFO_CACHE1_DMA_STATE_METHOD_TYPE_INC;
                    method_subchannel = (word >> 13) & 7;
                    method = word & 0x1ffc;
                    num_words_available--;
                    word = ldl_le_p(++word_ptr);
                    dma_get_v += 4;
                    goto parameter;
                }
            } else {
                NV2A_DPRINTF("pb reserved cmd 0x%x - 0x%x\n",
                             dma_get_v, word);
                PFIFO_REG_SET_MASK(d, NV_PFIFO_CACHE1_DMA_STATE, NV_PFIFO_CACHE1_DMA_STATE_ERROR,
                         NV_PFIFO_CACHE1_DMA_STATE_ERROR_RESERVED_CMD);
                // break;
                assert(!"Reserved pb command - invalid GPU command. Check logs for more info");
            }
        }

        pfifo_pusher_at(d, dma_get_v);

        if (GET_MASK(pfifo_reg_r(d, NV_PFIFO_CACHE1_DMA_STATE), NV_PFIFO_CACHE1_DMA_STATE_ERROR)) {
            break;
        }
    }

    // NV2A_DPRINTF("DMA pusher done: max 0x%" HWADDR_PRIx ", 0x%" HWADDR_PRIx " - 0x%" HWADDR_PRIx "\n",
    //      dma_len, control->dma_get, control->dma_put);

    uint32_t error = GET_MASK(pfifo_reg_r(d, NV_PFIFO_CACHE1_DMA_STATE), NV_PFIFO_CACHE1_DMA_STATE_ERROR);
    if (error) {
        NV2A_DPRINTF("pb error: %d\n", error);
        assert(!"Error reported in PFIFO dma state - check logs for more info");

        PFIFO_REG_SET_MASK(d, NV_PFIFO_CACHE1_DMA_PUSH, NV_PFIFO_CACHE1_DMA_PUSH_STATUS, 1); /* suspended */

        // d->pfifo.pending_interrupts |= NV_PFIFO_INTR_0_DMA_PUSHER;
        // nv2a_update_irq(d);
    }
}

/* The emulator thread asked for the GPU (nv2a_lock_fifo): parked here,
 * between two batches, with nothing of the FIFO's or PGRAPH's under way,
 * until its requests are withdrawn; kicks meanwhile stay flagged for the
 * loop after. The lock is let go for the sleep, as for the idle wait. */
static void pfifo_park_for_guest(NV2AState *d)
{
    retro_atomic_store_release_int(&d->pfifo.parked_for_guest, 1);
    retro_eventcount_notify(&d->pfifo.parked_ec);
    qemu_mutex_unlock(&d->pfifo.lock);
    for (;;) {
        int key = retro_eventcount_prepare_wait(&d->pfifo.fifo_ec);
        if (!retro_atomic_load_acquire_int(&d->pfifo.park_requests) ||
            retro_atomic_load_acquire_int(&d->exiting)) {
            retro_eventcount_cancel_wait(&d->pfifo.fifo_ec);
            break;
        }
        retro_eventcount_commit_wait(&d->pfifo.fifo_ec, key);
    }
    qemu_mutex_lock(&d->pfifo.lock);
    retro_atomic_store_release_int(&d->pfifo.parked_for_guest, 0);
}

void pfifo_thread(void *arg)
{
    NV2AState *d = (NV2AState *)arg;

    pgraph_init_thread(d);

    rcu_register_thread();

    qemu_mutex_lock(&d->pfifo.lock);
    retro_atomic_store_release_int(&d->pfifo.thread_running, 1);
    while (true) {
        if (retro_atomic_load_acquire_int(&d->pfifo.park_requests)) {
            pfifo_park_for_guest(d);
            if (retro_atomic_load_acquire_int(&d->exiting)) {
                break;
            }
            continue;
        }
        /* the kick taken, and with it the guest's count: a kick that
         * read-modify-write reads carries the count its guest kick
         * stored first (pfifo_kick_guest); one it misses is seen before
         * the thread parks */
        retro_atomic_exchange_int(&d->pfifo.fifo_kick, 0);
        d->pfifo.guest_seen =
            retro_atomic_load_acquire_int(&d->pfifo.guest_kicks);

        pgraph_process_pending(d);

        if (!retro_atomic_load_acquire_int(&d->pfifo.halt)) {
            pfifo_run_pusher(d);
        }

        pgraph_process_pending_reports(d);

        if (!retro_atomic_load_acquire_int(&d->pfifo.fifo_kick)) {
            // Both the pusher and puller are waiting for some action
            pfifo_idle_wait(d);
        }

        if (retro_atomic_load_acquire_int(&d->exiting)) {
            break;
        }
    }
    qemu_mutex_unlock(&d->pfifo.lock);

    rcu_unregister_thread();

    qemu_thread_run_atexit();
    return;
}

static uint32_t ramht_hash(NV2AState *d, uint32_t handle)
{
    unsigned int ramht_size =
        1 << (GET_MASK(pfifo_reg_r(d, NV_PFIFO_RAMHT), NV_PFIFO_RAMHT_SIZE)+12);

    /* XXX: Think this is different to what nouveau calculates... */
    unsigned int bits = ctz32(ramht_size)-1;

    uint32_t hash = 0;
    while (handle) {
        hash ^= (handle & ((1 << bits) - 1));
        handle >>= bits;
    }

    unsigned int channel_id = GET_MASK(pfifo_reg_r(d, NV_PFIFO_CACHE1_PUSH1),
                                       NV_PFIFO_CACHE1_PUSH1_CHID);
    hash ^= channel_id << (bits - 4);

    return hash;
}


static RAMHTEntry ramht_lookup(NV2AState *d, uint32_t handle)
{
    hwaddr ramht_size =
        1 << (GET_MASK(pfifo_reg_r(d, NV_PFIFO_RAMHT), NV_PFIFO_RAMHT_SIZE)+12);

    uint32_t hash = ramht_hash(d, handle);
    assert(hash * 8 < ramht_size);

    hwaddr ramht_address =
        GET_MASK(pfifo_reg_r(d, NV_PFIFO_RAMHT),
                 NV_PFIFO_RAMHT_BASE_ADDRESS) << 12;

    hwaddr entry_address = ramht_address + hash * 8;
    uint8_t *entry_ptr = nv2a_ramin_span(d, entry_address, 8);

    uint32_t entry_handle = ldl_le_p((uint32_t*)entry_ptr);
    uint32_t entry_context = ldl_le_p((uint32_t*)(entry_ptr + 4));

    return (RAMHTEntry){
        .handle = entry_handle,
        .instance = (entry_context & NV_RAMHT_INSTANCE) << 4,
        .engine = (entry_context & NV_RAMHT_ENGINE) >> 16,
        .channel_id = (entry_context & NV_RAMHT_CHID) >> 24,
        .valid = entry_context & NV_RAMHT_STATUS,
    };
}
