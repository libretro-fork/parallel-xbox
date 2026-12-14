/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Included in the same TU after the ordinary DOA3 motion runtime. */
#include "patches/ngb/xemu-ngb-handoff-api.h"
#include "patches/doa3/xemu-doa3-sector-cache.h"
#include "patches/doa3/xemu-doa3-ready-lifecycle.h"
static NgbHandoffClock doa3_retire_clock={.generation=1};
void xemu_doa3_retire_cancel(void){ngb_handoff_cancel(&doa3_retire_clock);}
bool xemu_doa3_retire_pending(void)
{return doa3_retire_clock.armed||motion_runtime.retiring_valid;}
bool xemu_doa3_retire_boot_quiet(bool finishing)
{
    /* motion_pending intentionally includes the new target's reset/session.
     * Admit that exact empty pre-bootstrap state only, never pending work. */
    return doa3_handoff_cpu_context(finishing)&&
        xemu_doa3_motion_requested()&&motion_runtime.session&&motion_runtime.resetting&&
        !motion_runtime.settled&&!motion_runtime.inflight&&!motion_runtime.constructor&&
        !motion_runtime.physical&&!motion_runtime.motion_bytes&&!motion_runtime.cache_physical&&
        !motion_runtime.patched&&!motion_runtime.booted&&motion_runtime.retiring_valid&&
        !motion_runtime.retiring.cache_physical&&!motion_runtime.retiring.motion_physical&&
        !motion_runtime.retiring.motion_bytes&&doa3_mm_requested&&!doa3_mm_ready_state&&
        doa3_mm_pending_state==finishing&&!xemu_doa3_file_pending()&&
        !xemu_doa3_ready_motion_pending()&&!xemu_doa3_retain_pending()&&
        /* expansion_pending also includes this exact MM bootstrap itself.
         * Its phase is bound above; the native reservation must be idle. */
        !xemu_doa3_motion_native_pending()&&reservation.state==UNTRIED&&!reservation.physical&&
        !xemu_doa3_expansion_active();
}
static bool doa3_retire_quiet(void)
{
    LRDoa3CacheState cache;
    return !motion_runtime.session&&!motion_runtime.inflight&&!motion_runtime.constructor&&
        !motion_runtime.physical&&!motion_runtime.motion_bytes&&!motion_runtime.cache_physical&&
        !motion_runtime.patched&&!motion_runtime.booted&&!motion_runtime.resetting&&
        motion_runtime.settled&&!xemu_doa3_motion_requested()&&
        !xemu_doa3_expansion_active()&&!xemu_doa3_expansion_pending()&&
        !xemu_doa3_fast_io_pending()&&!xemu_doa3_retain_pending()&&
        lr_doa3_cache_state(&cache)&&!cache.physical_base&&!cache.allocation_size&&
        !(cache.flags&LR_DOA3_CACHE_RESERVED);
}
bool xemu_doa3_empty_mm_quiet(void)
{
    return !xemu_doa3_mm_claimed()&&!xemu_doa3_retire_pending()&&doa3_retire_quiet();
}
uint64_t xemu_doa3_retire_generation(void)
{return doa3_retire_clock.generation;}
bool xemu_doa3_empty_mm_native_recipe(Doa3UpperRead read,void *opaque)
{return xemu_doa3_empty_mm_quiet()&&doa3_motion_recipe(read,opaque,0,false);}
static bool doa3_retire_present(void)
{
    return motion_runtime.retiring_valid||motion_runtime.session||motion_runtime.inflight||
        motion_runtime.constructor||motion_runtime.physical||motion_runtime.motion_bytes||
        motion_runtime.cache_physical||motion_runtime.patched||motion_runtime.booted||
        xemu_doa3_kernel_ready()||xemu_doa3_expansion_pending()||xemu_doa3_expansion_active();
}
enum NgbHandoffResult xemu_doa3_retire_prepare(Doa3UpperRead read,void *opaque,
    uint64_t ram,uint32_t pc,bool enabled,Doa3KernelBootPlan *out,NgbHandoffTicket *ticket)
{
    if(!out||!ticket)return NGB_HANDOFF_REFUSED;
    uint32_t owner[3]={motion_runtime.retiring.cache_physical,
        motion_runtime.retiring.motion_physical,motion_runtime.retiring.motion_bytes};
    bool present=doa3_retire_present();
    bool quiet=motion_runtime.retiring_valid&&doa3_retire_quiet();
    Doa3KernelBootPlan plan;
    bool proof=present&&quiet&&!doa3_retire_clock.armed&&
        doa3_kernel_layout_prepare(read,opaque,ram,pc,enabled,&motion_runtime.retiring,&plan);
    enum NgbHandoffResult result=ngb_handoff_prepare(&doa3_retire_clock,present,
        UINT32_C(0x54430001),owner,quiet,proof,ticket);
    if(result==NGB_HANDOFF_PREPARED)*out=plan;
    return result;
}
bool xemu_doa3_retire_finish(const NgbHandoffTicket *ticket,Doa3UpperRead read,void *opaque)
{
    if(!ngb_handoff_equal(ticket,&doa3_retire_clock.prepared))return false;
    uint32_t owner[3]={motion_runtime.retiring.cache_physical,
        motion_runtime.retiring.motion_physical,motion_runtime.retiring.motion_bytes};
    bool quiet=doa3_retire_quiet();
    if(!ngb_handoff_finish(&doa3_retire_clock,ticket,motion_runtime.retiring_valid,
        UINT32_C(0x54430001),owner,quiet,quiet&&ngb_handoff_canonical(read,opaque)))return false;
    motion_runtime.retiring=(Doa3UpperLayout){0};motion_runtime.retiring_valid=false;
    return true;
}
