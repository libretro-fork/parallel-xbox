/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "ui/libretro-state.h"
typedef struct NgbEmptyRestoreHostSnapshot {uint32_t words[32];} NgbEmptyRestoreHostSnapshot;
static NgbEmptyRestoreHostSnapshot ngb_empty_restore_host_snapshot(void)
{
    return (NgbEmptyRestoreHostSnapshot){.words={motion_runtime.physical,motion_runtime.motion_bytes,
        motion_runtime.cache_physical,motion_runtime.requested,motion_runtime.eligible,
        motion_runtime.ram,motion_runtime.asset_suspended,reservation.enabled,reservation.required,
        reservation.actual_ram_bytes,reservation.state,reservation.physical,doa3_mm_requested,
        doa3_mm_ready_state,xemu_doa3_mm_init_entry,ngb_reservation.enabled,ngb_reservation.required,
        ngb_reservation.actual_ram_bytes,ngb_reservation.state,ngb_reservation.physical,
        ngb_ram_bank_stage,ngb_ram_bank_attempted,ngb_ram_reduced,ngb_ram_move_seen,
        ngb_mm_requested,ngb_mm_ready_state,ngb_mm_empty_installed,ngb_mm_cleanup_state,
        xemu_ngb_mm_init_entry,ngb_ram_requested,ngb_ram_media,ngb_ram_rollback_pointer}};
}
static bool ngb_empty_restore_idle(void)
{
    bool reservation_idle=ngb_reservation.state==NGB_RESTORED||
        ((ngb_reservation.state==NGB_UNTRIED||ngb_reservation.state==NGB_FAILED)&&
         !ngb_reservation.physical);
    bool bank_idle=ngb_ram_bank_stage==3||(!ngb_ram_bank_stage&&!ngb_ram_bank_attempted&&
        !ngb_ram_reduced&&!ngb_ram_move_seen);
    return bql_locked()&&!current_cpu&&first_cpu&&first_cpu->stopped&&
        !runstate_is_running()&&MACHINE(qdev_get_machine())->ram_size==UINT64_C(0x08000000)&&
        !ngb_mm_pending_state&&!xemu_ngb_retire_pending()&&reservation_idle&&bank_idle&&
        !ngb_ram_rollback_pointer&&doa3_empty_restore_idle()&&
        !(ngb_mm_ready_state&&xemu_doa3_mm_claimed());
}
bool xemu_ngb_empty_mm_restore_idle(void){return ngb_empty_restore_idle();}
bool xemu_ngb_empty_mm_loaded_proof(void)
{
    NgbEmptyRestoreTicket ticket;
    if(!ngb_empty_restore_idle()||!lr_state_empty_restore_proof_begin(&ticket))return false;
    CPUState *cpu=first_cpu;BlockBackend *disc=ngb_ram_disc;
    if(!disc)return false;
    bool qualified=ngb_ram_media,requested=ngb_ram_requested,mm_requested=ngb_mm_requested;
    NgbEmptyRestoreHostSnapshot before=ngb_empty_restore_host_snapshot();
    uint64_t media;
    if(!lr_disk_retain_metadata_owner(disc,&media))return false;
    /* Discard translations before proof/host publication, never in the tail. */
    tb_flush__exclusive_or_serial();
    Doa3StartupMemory memory={.cpu=cpu};NgbEmptyMmState actual;
    bool valid=cpu==first_cpu&&ngb_empty_restore_idle()&&
        ngb_mm_context(&X86_CPU(cpu)->env)&&
        ngb_handoff_canonical(ngb_mm_read,&memory)&&
        ngb_empty_mm_media(disc,qualified,&actual)&&
        ngb_empty_mm_same_media(&actual,&ticket.claim);
    if(valid) {
        if(actual.title_id==UINT32_C(0x5443000d))
            valid=qualified&&ngb_empty_mm_native_ngb(cpu,disc);
        else if(actual.title_id==UINT32_C(0x54430001))
            valid=doa3_empty_restore_native_recipe(ngb_mm_read,&memory)&&
                  ngb_empty_mm_native_doa(&memory);
        else valid=false;
    }
    int64_t after_bytes=valid?blk_getlength(disc):-1;
    valid=valid&&after_bytes>0&&(uint64_t)after_bytes==actual.disc_bytes&&
        lr_disk_metadata_owner_current(disc,media)&&disc==ngb_ram_disc&&cpu==first_cpu&&
        qualified==ngb_ram_media&&requested==ngb_ram_requested&&mm_requested==ngb_mm_requested&&
        ngb_empty_restore_idle()&&ngb_mm_context(&X86_CPU(cpu)->env);
    blk_unref(disc);
    NgbEmptyRestoreHostSnapshot after=ngb_empty_restore_host_snapshot();
    return valid&&!memcmp(&before,&after,sizeof(before))&&
           lr_state_empty_restore_commit_enter(&ticket);
}
bool xemu_ngb_empty_mm_restore(void)
{
    bool requested=ngb_ram_requested;
    if(!doa3_empty_restore_commit())return false;
    /* The DOA commit above already performed real proof and armed COMMITTING.
     * The remainder is a no-fail/no-read publication of the one empty owner. */
    memset(&ngb_reservation,0,sizeof(ngb_reservation));
    ngb_reservation.enabled=requested;ngb_reservation.actual_ram_bytes=UINT32_C(0x08000000);
    ngb_reservation.state=NGB_RESTORED;memset(&ngb_protected,0,sizeof(ngb_protected));
    ngb_ram_bank_stage=0;ngb_ram_bank_attempted=ngb_ram_reduced=ngb_ram_move_seen=false;
    ngb_ram_bank_frame=ngb_ram_bank_sp=ngb_ram_bank_cr3=ngb_ram_bank_pa=ngb_ram_bank_flags=0;
    ngb_ram_rollback_pointer=0;memset(ngb_ram_bank_surviving,0,sizeof(ngb_ram_bank_surviving));
    ngb_retiring=(NgbUpperRole){0};ngb_retiring_valid=false;
    ngb_handoff_cancel(&ngb_retire_clock);ngb_handoff_provider=0;
    ngb_handoff_ticket=(NgbHandoffTicket){0};
    ngb_mm_requested=ngb_mm_ready_state=ngb_mm_empty_installed=true;
    ngb_mm_pending_state=ngb_mm_cleanup_state=false;xemu_ngb_mm_init_entry=0;
    return true;
}
static bool ngb_empty_mm_v5_maps(const NgbExpansionState *saved,uint64_t ngb_generation,
                                 uint64_t doa_generation)
{
    if(!saved||!ngb_empty_mm_quiet()||!ngb_reservation.enabled||
       ngb_reservation.actual_ram_bytes!=UINT32_C(0x08000000)||
       ngb_generation!=ngb_retire_clock.generation||
       doa_generation!=xemu_doa3_retire_generation()||ngb_generation>=UINT64_MAX-1)return false;
    CPUState *cpu=first_cpu;NgbEmptyRestoreHostSnapshot before=ngb_empty_restore_host_snapshot();
    if(!ngb_mm_context(&X86_CPU(cpu)->env))return false;
    if(saved->physical) {
        if(!xemu_ngb_kernel_allocation(saved->physical,saved->bytes))return false;
        for(uint32_t offset=0;offset<saved->bytes;offset+=4096) {
            uint32_t physical;
            if(!ngb_translate(&X86_CPU(cpu)->env,UINT32_C(0x80000000)+saved->physical+offset,
                   true,&physical)||physical!=saved->physical+offset||
               !ngb_physical_ram(physical,4096))return false;
        }
    } else if(saved->bytes)return false;
    NgbEmptyRestoreHostSnapshot after=ngb_empty_restore_host_snapshot();
    if(cpu!=first_cpu||!ngb_empty_mm_quiet()||!ngb_mm_context(&X86_CPU(cpu)->env)||
       memcmp(&before,&after,sizeof(before))||
       ngb_generation!=ngb_retire_clock.generation||
       doa_generation!=xemu_doa3_retire_generation())return false;
    /* All original native restore checks precede this first publication. */
    ngb_reservation.physical=saved->physical;ngb_reservation.state=NGB_RESTORED;
    return true;
}
