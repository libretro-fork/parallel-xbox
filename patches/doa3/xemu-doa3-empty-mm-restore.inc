/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Included after all DOA native/retained/file runtimes, before NGB runtime.
 * These helpers never treat quiescent host fields as guest ownership proof. */
static bool doa3_empty_restore_idle(void)
{
    LRDoa3CacheState cache;
    bool reservation_idle=(reservation.state==RESTORED)||
        ((reservation.state==UNTRIED||reservation.state==FAILED)&&!reservation.physical);
    return reservation_idle&&!doa3_mm_pending_state&&!xemu_doa3_retire_pending()&&
        !motion_runtime.inflight&&!motion_runtime.constructor&&!motion_runtime.resetting&&
        (!motion_runtime.session||motion_runtime.settled)&&
        !xemu_doa3_file_pending()&&!xemu_doa3_ready_motion_pending()&&
        !xemu_doa3_retain_pending()&&lr_doa3_cache_state(&cache)&&
        !cache.physical_base&&!cache.allocation_size&&!(cache.flags&LR_DOA3_CACHE_RESERVED);
}
static bool doa3_empty_restore_native_recipe(Doa3UpperRead read,void *opaque)
{return doa3_empty_restore_idle()&&doa3_motion_recipe(read,opaque,0,false);}
static bool doa3_empty_restore_commit(void)
{
    /* This call enters the real UI migration transaction and performs every
     * loaded-RAM/media/source/native-recipe proof before arming COMMITTING. */
    bool requested=motion_runtime.requested,eligible=motion_runtime.eligible;
    bool enabled=reservation.enabled;uint32_t ram=motion_runtime.ram;
    if(!xemu_ngb_empty_mm_loaded_proof())return false;
    /* No reads, callbacks, allocations, fallible helpers or TB work below.
     * Raw option preference survives; actual asset/MM ownership is suspended. */
    memset(&motion_runtime,0,sizeof(motion_runtime));
    motion_runtime.requested=requested;motion_runtime.eligible=eligible;
    motion_runtime.ram=ram;motion_runtime.settled=true;motion_runtime.asset_suspended=true;
    memset(&reservation,0,sizeof(reservation));
    reservation.enabled=enabled;reservation.actual_ram_bytes=UINT32_C(0x08000000);
    memset(&protected,0,sizeof(protected));memset(&retain_runtime,0,sizeof(retain_runtime));
    xemu_doa3_retain_hooks=false;
    doa3_mm_requested=doa3_mm_ready_state=doa3_mm_pending_state=false;
    xemu_doa3_mm_init_entry=0;
    ngb_handoff_cancel(&doa3_retire_clock);
    return true;
}
