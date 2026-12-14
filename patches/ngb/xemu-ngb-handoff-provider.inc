/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "xemu-ngb-handoff-api.h"
#include "patches/doa3/xemu-doa3-sector-cache.h"
static NgbHandoffClock ngb_retire_clock={.generation=1};
uint64_t xemu_ngb_retire_generation(void){return ngb_retire_clock.generation;}
void xemu_ngb_retire_cancel(void){ngb_handoff_cancel(&ngb_retire_clock);}
bool xemu_ngb_retire_pending(void)
{return ngb_retire_clock.armed||ngb_retiring_valid;}
static bool ngb_retire_quiet(bool same_title,bool finishing)
{
    LRDoa3CacheState cache;
    bool context=same_title ? ((ngb_ram_enable_bootstrap()||ngb_mm_cleanup_state)&&ngb_mm_pending_state==finishing&&!xemu_doa3_mm_claimed()) :
                             (!ngb_ram_media&&!ngb_mm_pending_state);
    return context&&!ngb_mm_ready_state&&ngb_reservation.state!=NGB_ALLOCATING&&
        !ngb_reservation.physical&&!ngb_ram_bank_attempted&&!ngb_ram_reduced&&
        !ngb_ram_move_seen&&!ngb_ram_bank_stage&&!ngb_ram_rollback_pointer&&
        (same_title ? !xemu_doa3_fast_io_pending() : xemu_doa3_retire_boot_quiet(finishing))&&
        !xemu_doa3_retain_pending()&&
        lr_doa3_cache_state(&cache)&&!cache.physical_base&&!cache.allocation_size&&
        !(cache.flags&LR_DOA3_CACHE_RESERVED);
}
static bool ngb_retire_present(void)
{return ngb_retiring_valid||ngb_ram_live_layout();}
enum NgbHandoffResult xemu_ngb_retire_prepare(Doa3UpperRead read,void *opaque,
    uint64_t ram,uint32_t pc,bool enabled,bool same_title,Doa3KernelBootPlan *out,NgbHandoffTicket *ticket)
{
    if(!out||!ticket)return NGB_HANDOFF_REFUSED;
    uint32_t owner[3]={ngb_retiring.physical,ngb_retiring.physical?NGB_COMMON_ROLE_BYTES:0,0};
    bool present=ngb_retire_present();
    bool quiet=ngb_retiring_valid&&ngb_retire_quiet(same_title,false);
    Doa3KernelBootPlan plan;
    bool proof=present&&quiet&&!ngb_retire_clock.armed&&
        ngb_kernel_role_prepare(read,opaque,ram,pc,enabled,&ngb_retiring,&plan);
    enum NgbHandoffResult result=ngb_handoff_prepare(&ngb_retire_clock,present,
        UINT32_C(0x5443000d),owner,quiet,proof,ticket);
    if(result==NGB_HANDOFF_PREPARED)*out=plan;
    return result;
}
bool xemu_ngb_retire_finish(const NgbHandoffTicket *ticket,bool same_title,Doa3UpperRead read,void *opaque)
{
    if(!ngb_handoff_equal(ticket,&ngb_retire_clock.prepared))return false;
    uint32_t owner[3]={ngb_retiring.physical,ngb_retiring.physical?NGB_COMMON_ROLE_BYTES:0,0};
    bool quiet=ngb_retire_quiet(same_title,true);
    if(!ngb_handoff_finish(&ngb_retire_clock,ticket,ngb_retiring_valid,
        UINT32_C(0x5443000d),owner,quiet,quiet&&ngb_handoff_canonical(read,opaque)))return false;
    ngb_retiring=(NgbUpperRole){0};ngb_retiring_valid=false;
    return true;
}
