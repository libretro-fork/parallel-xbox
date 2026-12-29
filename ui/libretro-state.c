/*
 * The core's savestates: the machine's state as QEMU's migration stream
 * (the CPU, every device and all of the guest's RAM, the GPU's pending work
 * flushed into it first), written straight into the frontend's buffer and
 * read straight from it, so RetroArch's state files, slots and rewind hold
 * the whole state.
 *
 * The HDD's contents are not in it: a state would otherwise carry every
 * write the game made to the disk (its cache partitions alone are 2.25 GB).
 * A state loaded after the game has written to the disk since it was saved
 * meets a disk newer than the guest's view of it; the state's header keeps
 * the count of the HDD's writes so that case can be told (libretro.c warns).
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "qemu/osdep.h"
#include "patches/ngb/xemu-ngb-ram.h"
#include "qemu/cutils.h"
#include "qemu/error-report.h"
#include "qemu/timer.h"
#include "qapi/error.h"
#include "exec/cpu-common.h"
#include "exec/target_page.h"
#include "hw/boards.h"
#include "hw/xbox/xbe-runtime.h"
#include "migration/qemu-file.h"
#include "migration/savevm.h"
#include "migration/qemu-file.h"
#include "migration/global_state.h"
#include "system/runstate.h"
#include "system/block-backend.h"
#include "system/blockdev.h"
#include "block/block.h"
#include "libretro-state.h"
#include "patches/doa3/xemu-doa3-expansion-state.h"
#include "patches/doa3/xemu-doa3-expansion-reservation.h"
#include "patches/doa3/xemu-doa3-motion-runtime.h"
#include "patches/doa3/xemu-doa3-ready-lifecycle.h"

/*
 * The state: a header, then the migration stream. Little-endian.
 */
#define LR_STATE_MAGIC   "XBOXSTAT"
#define LR_STATE_VERSION 1
#define LR_STATE_EXPANSION_VERSION 2

typedef struct LRStateHeader {
    char magic[8];
    uint32_t version;
    uint32_t reserved;
    uint64_t stream_len;
    uint64_t session;    /* the process the state was saved in */
    uint64_t hdd_writes; /* the HDD's writes by then, in that process */
} LRStateHeader;
_Static_assert(sizeof(LRStateHeader)==DOA3_STATE_HEADER_BYTES,"state envelope ABI");
_Static_assert((unsigned)NGB_XRAM_PREFIX_BYTES<=(unsigned)DOA3_MOTION_PREFIX_BYTES,"NGB prefix capacity");
_Static_assert((unsigned)DOA3_RETAIN_PREFIX_BYTES==(unsigned)DOA3_MOTION_PREFIX_BYTES,"v3/v4 prefix capacity");

/* Room for everything but RAM: the devices' sections, 5.5 MB measured
 * (the GPU 4.3 MB, the APU 1.1 MB), nearly all of it arrays of fixed size */
#define LR_STATE_DEVICES_MAX (8 * 1024 * 1024)

static uint64_t lr_session;
static bool lr_restoring;
#include "qemu/main-loop.h"
#include "patches/ngb/xemu-ngb-empty-mm-ui-flow.inc"
bool lr_state_restoring(void) { return lr_restoring; }
static bool lr_state_expansion_128(void)
{
    return xemu_doa3_expansion_enabled() &&
           MACHINE(qdev_get_machine())->ram_size==0x08000000;
}

static int lr_state_ram_bound(RAMBlock *rb, void *opaque)
{
    size_t *sum = opaque;
    uint64_t pages = DIV_ROUND_UP(qemu_ram_get_used_length(rb),
                                  qemu_target_page_size());

    if (!qemu_ram_is_migratable(rb)) {
        return 0;
    }
    /* each page as its header and its data, at worst; and the block's id
     * where the stream turns to it */
    *sum += pages * (qemu_target_page_size() + 16) + 512;
    return 0;
}

size_t lr_state_size(void)
{
    size_t sum = sizeof(LRStateHeader) + DOA3_MOTION_PREFIX_BYTES + LR_STATE_DEVICES_MAX;

    qemu_ram_foreach_block(lr_state_ram_bound, &sum);
    return sum;
}

static BlockBackend *lr_state_hdd(void)
{
    DriveInfo *dinfo = drive_get(IF_IDE, 0, 0);
    return dinfo ? blk_by_legacy_dinfo(dinfo) : NULL;
}

static uint64_t lr_state_hdd_writes(void)
{
    BlockBackend *blk = lr_state_hdd();
    return blk ? blk_get_guest_write_generation(blk) : 0;
}

/* The frontend thread, under the BQL, the guest between frames */
bool lr_state_save(void *data, size_t size, Error **errp)
{
    if(lr_empty_restore.phase!=NGB_EMPTY_RESTORE_IDLE){error_setg(errp,"restore transaction active");return false;}

    if (ngb_ram_state_pending()) {
        error_setg(errp,"NGB native expansion work is pending; retry the state");
        return false;
    }
    if (xemu_doa3_fast_io_pending()) {
        error_setg(errp, "DOA3 Fast I/O completion is pending; retry the state");
        return false;
    }
    LRStateHeader hdr;
    QEMUFile file;
    QEMUFile *f = &file;
    size_t stream_len;
    size_t prefix=0;
    uint8_t extension[DOA3_MOTION_PREFIX_BYTES];
    LRDoa3CacheState cache;
    Doa3MotionState motion;
    unsigned version = LR_STATE_VERSION;
    RunState saved_state = runstate_get();
    int ret, ret2;

    if (size < sizeof(hdr)) {
        error_setg(errp, "no room for the state's header");
        return false;
    }
    if (xemu_ngb_retire_pending() || xemu_doa3_retire_pending() ||
        xemu_doa3_expansion_pending() || xemu_doa3_kernel_pending() ||
        xemu_doa3_motion_pending() || xemu_doa3_retain_pending()) {
        error_setg(errp,"DOA3 expansion allocation is still starting; retry the state");
        return false;
    }
    if (!lr_session) {
        lr_session = ((uint64_t)g_random_int() << 32) | g_random_int();
        if (!lr_session) {
            lr_session = 1;
        }
    }

    global_state_store();
    /* the GPU halts and puts what it drew back in the guest's RAM */
    vm_stop(RUN_STATE_SAVE_VM);
    bdrv_drain_all_begin();

    if(xemu_ngb_empty_mm_active()) {
        NgbEmptyMmState empty;
        if(!xemu_ngb_empty_mm_save(&empty)||size-sizeof(hdr)<NGB_EMPTY_MM_PREFIX_BYTES||
           !ngb_empty_mm_encode(extension,sizeof(extension),&empty)) {
            error_setg(errp,"empty expansion MM ownership/media/native recipe failed validation");
            bdrv_drain_all_end();vm_resume(saved_state);return false;
        }
        prefix=NGB_EMPTY_MM_PREFIX_BYTES;version=NGB_EMPTY_MM_OUTER_VERSION;
    } else if (ngb_ram_state_typed()) {
        NgbExpansionState ngb;
        if (!ngb_ram_state_save(&ngb) || size-sizeof(hdr)<NGB_XRAM_PREFIX_BYTES ||
            !ngb_xram_encode(extension,sizeof(extension),&ngb)) {
            error_setg(errp,"NGB expansion state ownership is pending or inconsistent");
            bdrv_drain_all_end();vm_resume(saved_state);return false;
        }
        prefix=NGB_XRAM_PREFIX_BYTES;version=NGB_XRAM_OUTER_VERSION;
    } else {
    if (!lr_doa3_cache_state(&cache) || !xemu_doa3_motion_state(&motion)) {
        error_setg(errp,"DOA3 expansion cache still has an outstanding owner");
        bdrv_drain_all_end();vm_resume(saved_state);return false;
    }
    if (!xemu_doa3_retain_save_validate()) {
        error_setg(errp,"DOA3 retained motion metadata or payload failed validation");
        bdrv_drain_all_end();vm_resume(saved_state);return false;
    }
    bool configured=lr_doa3_cache_requested() && doa3_xram_uses_layout(cache.flags);
    uint32_t base,bytes;
    bool allocated=xemu_doa3_expansion_reservation(&base,&bytes);
    bool kernel_ready=xemu_doa3_kernel_ready();
    cache.flags&=~LR_DOA3_CACHE_KERNEL_MM;
    if(kernel_ready && (cache.flags&LR_DOA3_CACHE_CHD))cache.flags|=LR_DOA3_CACHE_KERNEL_MM;
    bool motion_layout = motion.flags & DOA3_MOTION_MM_READY;
    bool retained_layout = motion_layout && motion.version==DOA3_RETAIN_STATE_VERSION;
    if ((!motion_layout && kernel_ready && !configured) || (allocated && !kernel_ready) ||
        (allocated && !configured) ||
        ((cache.flags&LR_DOA3_CACHE_RESERVED) &&
         (!allocated || cache.physical_base!=base || cache.allocation_size!=bytes))) {
        error_setg(errp,"DOA3 expansion reservation and cache ownership disagree");
        bdrv_drain_all_end();vm_resume(saved_state);return false;
    }
    if (motion_layout || configured) {
        /* An unused but genuinely allocated extent remains owned in the state,
         * even when a publisher rejected its cache header. */
        if (allocated) {
            cache.flags|=LR_DOA3_CACHE_RESERVED;
            cache.physical_base=base;cache.allocation_size=bytes;
        }
        prefix=motion_layout ? DOA3_MOTION_PREFIX_BYTES : DOA3_EXPANSION_STATE_BYTES;
        version=retained_layout ? DOA3_RETAIN_OUTER_VERSION :
            (motion_layout ? DOA3_MOTION_OUTER_VERSION : LR_STATE_EXPANSION_VERSION);
        bool encoded=retained_layout ? doa3_retain_prefix_encode(extension,sizeof(extension),&cache,&motion) :
            (motion_layout ? doa3_motion_prefix_encode(extension,sizeof(extension),&cache,&motion) :
             doa3_xram_state_encode(extension,sizeof(extension),&cache));
        if (!lr_state_expansion_128() || size-sizeof(hdr)<prefix || !encoded) {
            error_setg(errp,"DOA3 expansion state has an incompatible layout");
            bdrv_drain_all_end();vm_resume(saved_state);return false;
        }
    }

    }

    qemu_file_init_output(f, (uint8_t *)data + sizeof(hdr) + prefix,
                          size - sizeof(hdr) - prefix);
    ret = qemu_savevm_state_libretro(f, errp);
    stream_len = qemu_file_transferred(f);
    ret2 = qemu_fclose(f);
    if (ret == 0 && ret2 < 0) {
        error_setg_errno(errp, -ret2, "writing the state failed");
        ret = ret2;
    }

    bdrv_drain_all_end();
    vm_resume(saved_state);

    if (ret == 0) {
        memcpy(hdr.magic, LR_STATE_MAGIC, sizeof(hdr.magic));
        hdr.version = cpu_to_le32(version);
        hdr.reserved = cpu_to_le32(prefix);
        hdr.stream_len = cpu_to_le64(stream_len);
        hdr.session = cpu_to_le64(lr_session);
        hdr.hdd_writes = cpu_to_le64(lr_state_hdd_writes());
        memcpy(data, &hdr, sizeof(hdr));
        if(prefix)memcpy((uint8_t *)data+sizeof(hdr),extension,prefix);
        /* the frontend's buffer is as big as the state can get: the rest
         * is zero, not whatever was in it. Only where it is not already:
         * a buffer the frontend just allocated is fresh pages, and writing
         * zeroes over them had the kernel clear each one first (half of
         * the buffer and most of the save's time: a state of 66 MB in a
         * buffer of 146 MB). Reading them maps the shared zero page. */
        uint8_t *tail = (uint8_t *)data + sizeof(hdr) + prefix + stream_len;
        size_t left = size - sizeof(hdr) - prefix - stream_len;
        while (left) {
            size_t n = MIN(left, (size_t)64 * 1024);
            if (!buffer_is_zero(tail, n)) {
                memset(tail, 0, n);
            }
            tail += n;
            left -= n;
        }
    }
    return ret == 0;
}

bool lr_state_load_pending(void)
{
    return ngb_ram_state_pending() || xemu_doa3_fast_io_pending() ||
           xemu_ngb_retire_pending() || xemu_doa3_retire_pending() ||
           xemu_doa3_kernel_pending();
}

/* The frontend thread, under the BQL, the guest between frames. *disk_newer:
 * whether the game has written to the HDD since the state was saved, as far
 * as this process knows (states from an earlier one cannot tell). */
bool lr_state_load(const void *data, size_t size, bool *disk_newer,
                   Error **errp)
{
    if(lr_empty_restore.phase!=NGB_EMPTY_RESTORE_IDLE){error_setg(errp,"restore transaction active");return false;}

    if (ngb_ram_state_pending()) {
        error_setg(errp,"NGB native expansion work is pending; retry the state");
        return false;
    }
    if (xemu_doa3_fast_io_pending()) {
        error_setg(errp, "DOA3 Fast I/O completion is pending; retry the state");
        return false;
    }
    LRStateHeader hdr;
    QEMUFile file;
    QEMUFile *f = &file;
    bool was_running = runstate_is_running();
    uint64_t len;
    size_t stream_offset;
    LRDoa3CacheState live,cache;
    Doa3MotionState motion = {0};
    bool post_load_valid=true;
    int ret;

    *disk_newer = false;
    if (size < sizeof(hdr)) {
        error_setg(errp, "not a state of this core");
        return false;
    }
    memcpy(&hdr, data, sizeof(hdr));
    len = le64_to_cpu(hdr.stream_len);
    if (memcmp(hdr.magic, LR_STATE_MAGIC, sizeof(hdr.magic)) != 0) {
        error_setg(errp, "not a state of this core's (the states of earlier "
                   "versions were kept in the HDD image, and are gone)");
        return false;
    }
    if (xemu_ngb_retire_pending() || xemu_doa3_retire_pending() ||
        xemu_doa3_expansion_pending() || xemu_doa3_kernel_pending() ||
        xemu_doa3_motion_pending() || xemu_doa3_retain_pending() || !lr_doa3_cache_state(&live)) {
        error_setg(errp,"DOA3 expansion has an outstanding allocation or cache owner");
        return false;
    }
    bool configured=lr_doa3_cache_requested() && doa3_xram_uses_layout(live.flags);
    unsigned version=le32_to_cpu(hdr.version);
    NgbExpansionState ngb={0};
    NgbEmptyMmState empty={0},current_media={0};NgbEmptyRestoreTicket empty_ticket={0};
    bool empty_layout=version==NGB_EMPTY_MM_OUTER_VERSION;
    bool ngb_layout=version==NGB_XRAM_OUTER_VERSION;
    bool retained_layout=version==DOA3_RETAIN_OUTER_VERSION;
    bool motion_layout=retained_layout || version==DOA3_MOTION_OUTER_VERSION;
    uint32_t legacy_flags=live.flags;
    if (!configured && (legacy_flags&LR_DOA3_CACHE_CHD)) legacy_flags=0;
    if(xemu_ngb_empty_mm_active()&&!empty_layout&&!ngb_layout&&!motion_layout) {
        error_setg(errp,"legacy native/cache state cannot replace installed empty MM; an explicit MM state is required");
        return false;
    }
    bool layout_ok=empty_layout ?
        (xemu_ngb_empty_mm_media_state(&current_media)&&
         ngb_empty_mm_layout(version,le32_to_cpu(hdr.reserved),len,data,size,
          MACHINE(qdev_get_machine())->ram_size==0x08000000,&current_media,&stream_offset,&empty)) :
        ngb_layout ?
        ngb_xram_layout(version,le32_to_cpu(hdr.reserved),len,data,size,
          ngb_ram_state_enabled(),MACHINE(qdev_get_machine())->ram_size==0x08000000,
          ngb_ram_state_disc_bytes(),&stream_offset,&ngb) :
        ((!ngb_ram_state_typed()||(xemu_ngb_empty_mm_active()&&motion_layout)) && (retained_layout ?
        doa3_retain_state_layout(version,le32_to_cpu(hdr.reserved),len,data,size,
            xemu_doa3_motion_restore_requested(),lr_state_expansion_128(),&stream_offset,&cache,&motion) :
        (motion_layout ? doa3_motion_state_layout(version,le32_to_cpu(hdr.reserved),len,data,size,
            xemu_doa3_motion_restore_requested(),lr_state_expansion_128(),&stream_offset,&cache,&motion) :
         doa3_xram_state_backend_layout(version,le32_to_cpu(hdr.reserved),
            len,data,size,legacy_flags,lr_state_expansion_128(),&stream_offset,&cache))));
    if (!layout_ok || ((motion_layout || version==LR_STATE_EXPANSION_VERSION) &&
         !lr_doa3_cache_compatible(&cache)) ||
        (motion_layout && (motion.flags&DOA3_MOTION_CACHE_ALLOCATED) && !lr_doa3_cache_requested())) {
        error_setg(errp, "the state is cut short or uses another DOA3 expansion mode, disc or layout");
        return false;
    }
    *disk_newer = lr_session &&
                  le64_to_cpu(hdr.session) == lr_session &&
                  le64_to_cpu(hdr.hdd_writes) != lr_state_hdd_writes();

    vm_stop(RUN_STATE_RESTORE_VM);
    bdrv_drain_all_begin();
    if (!lr_doa3_cache_disable()) {
        error_setg(errp,"DOA3 cache still has an outstanding owner before restore");
        bdrv_drain_all_end();
        if (was_running) vm_start();
        return false;
    }
    /* Migration replaces RAM and validates its declared owners below. A cold
     * boot callback must not reinitialize or attest the retiring RAM halfway
     * through device reset. Outstanding I/O lends have already been drained. */
    xemu_ngb_retire_cancel();
    xemu_doa3_retire_cancel();
    if(empty_layout) {
        if(!xemu_ngb_empty_mm_restore_idle()||
           !ngb_empty_restore_begin(&lr_empty_restore,&empty,xemu_ngb_retire_generation(),
                xemu_doa3_retire_generation(),&empty_ticket)) {
            error_setg(errp,"empty-MM restore transaction could not start");
            bdrv_drain_all_end();if(was_running)vm_start();return false;
        }
        lr_empty_restore_drained=true;
    }
    lr_restoring=true;
    qemu_system_reset(SHUTDOWN_CAUSE_SNAPSHOT_LOAD);
    lr_restoring=false;

    /* read where it lies: the page copied into the guest's RAM is the one
     * copy of a page, and what the loaders take in place is not copied */
    qemu_file_init_input(f, (const uint8_t *)data + stream_offset, len);
    ret = qemu_loadvm_state(f, errp);
    if (ret != 0) post_load_valid=false;
    /* Finish f while the caller-owned cursor and memory remain live. */
    qemu_fclose(f);

    if(ret==0&&empty_layout) {
        if(!ngb_empty_restore_loaded(&lr_empty_restore,&empty_ticket,
                xemu_ngb_retire_generation(),xemu_doa3_retire_generation())||
           !xemu_ngb_empty_mm_restore()) {
            error_setg(errp,"restored empty MM/native recipe/media ownership failed validation");
            ret=-EINVAL;post_load_valid=false;
        }
    } else if (ret==0 && ngb_layout) {
        if(!ngb_ram_state_restore(&ngb)) {
            error_setg(errp,"restored NGB kernel/bank/motion ownership failed validation");
            ret=-EINVAL;post_load_valid=false;
        }
    } else if(ret==0&&motion_layout) {
        if(!xemu_doa3_motion_restore_transaction(&cache,&motion)) {
            error_setg(errp,"restored DOA3 motion/cache/payload transaction failed validation");
            ret=-EINVAL;post_load_valid=false;
        } else if(!lr_doa3_cache_restore(&cache)) {
            warn_report("DOA3 expansion cache metadata rejected; using ordinary DVD reads");
        }
    } else if (ret==0) {
        uint32_t base=motion_layout?motion.cache_physical:(configured?cache.physical_base:0);
        uint32_t bytes=motion_layout?motion.cache_bytes:(configured?cache.allocation_size:0);
        bool kernel_valid=retained_layout ? xemu_doa3_motion_restore_retained(&motion) :
            (motion_layout ? xemu_doa3_motion_restore(&motion) :
             (xemu_doa3_motion_restore_legacy() &&
              xemu_doa3_kernel_restore(configured && (cache.flags&LR_DOA3_CACHE_KERNEL_MM))));
        if (!kernel_valid) {
            error_setg(errp,"restored DOA3 kernel MM layout failed ownership attestation");
            ret=-EINVAL;post_load_valid=false;
        } else if (!xemu_doa3_expansion_restore(base,bytes)) {
            error_setg(errp,"restored DOA3 expansion reservation is not writable owned-layout RAM");
            ret=-EINVAL;post_load_valid=false;
        } else if (!xemu_doa3_retain_restore_validate()) {
            /* Existing controllers may borrow retained interior pointers. A
             * malformed claimed payload cannot merely become a cache miss. */
            error_setg(errp,"restored DOA3 retained motion payload failed validation");
            ret=-EINVAL;post_load_valid=false;
        } else if ((motion_layout || configured) && !lr_doa3_cache_restore(&cache)) {
            /* Payload tags are a recoverable cache miss, not a reason to run
             * with stale host pointers or to discard genuine kernel ownership. */
            warn_report("DOA3 expansion cache metadata rejected; using ordinary DVD reads");
        }
    }

    lr_empty_restore_drained=false;
    bdrv_drain_all_end();
    if(empty_layout)ngb_empty_restore_end(&lr_empty_restore);
    if(!post_load_valid)vm_stop(RUN_STATE_INTERNAL_ERROR);
    if (was_running && post_load_valid) {
        vm_start();
    }
    return ret == 0;
}
