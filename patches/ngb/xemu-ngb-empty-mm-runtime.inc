/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "xemu-ngb-empty-mm-media.h"
#include "xemu-ngb-doa-native-banks.h"
/* Read-only save attestation, under BQL after VM stop and block drain.
 * Installed-but-invalid state is never downgraded to ordinary v1 output. */
static bool ngb_empty_mm_quiet(void)
{
    return bql_locked()&&first_cpu&&!runstate_is_running()&&first_cpu->stopped&&
        MACHINE(qdev_get_machine())->ram_size==UINT64_C(0x08000000)&&
        xemu_ngb_empty_mm_active()&&!ngb_mm_cleanup_state&&!xemu_ngb_mm_init_entry&&
        !xemu_ngb_retire_pending()&&!xemu_doa3_retire_pending()&&
        !ngb_ram_bank_attempted&&!ngb_ram_bank_stage&&!ngb_ram_reduced&&
        !ngb_ram_move_seen&&!ngb_ram_rollback_pointer&&
        (ngb_reservation.state==NGB_UNTRIED||ngb_reservation.state==NGB_RESTORED)&&
        !ngb_reservation.physical&&
        !ngb_reservation.required&&xemu_doa3_empty_mm_quiet();
}
static bool ngb_empty_mm_media(BlockBackend *disc,bool qualified,NgbEmptyMmState *out)
{
    if(!out||!disc)return false;
    /* A metadata tag alone never establishes a supported game revision. */
    if(!qualified&&!xemu_doa3_motion_disc_eligible(disc))return false;
    int64_t bytes=blk_getlength(disc);
    return bytes>0&&ngb_empty_media_identity(doa3_motion_source_read,disc,
                                           (uint64_t)bytes,out);
}
static bool ngb_empty_mm_native_metadata_read(void *opaque,uint32_t va,void *out,size_t n)
{
 Doa3StartupMemory *memory=opaque;CPUState *cpu=memory?memory->cpu:NULL;
 if(!out||!ngb_doa_native_read_span(va,n)||!bql_locked()||current_cpu||!cpu||
    cpu!=first_cpu||!cpu->stopped||runstate_is_running()||
    !ngb_mm_context(&X86_CPU(cpu)->env))return false;
 uint32_t expected,actual;
 if(ngb_doa_native_pte_physical(va,n,&expected))
  return translate(&X86_CPU(cpu)->env,va,false,&actual)&&actual==expected&&
         physical_read(actual,out,(unsigned)n);
 /* Source/import/record reads retain the caller's full anti-alias evidence. */
 return startup_read(memory,va,out,(unsigned)n);
}
static bool ngb_empty_mm_native_doa(Doa3StartupMemory *memory)
{
 CPUState *cpu=memory?memory->cpu:NULL;
 return cpu&&cpu==first_cpu&&bql_locked()&&!current_cpu&&cpu->stopped&&
        !runstate_is_running()&&ngb_mm_context(&X86_CPU(cpu)->env)&&
        ngb_doa_native_banks(ngb_empty_mm_native_metadata_read,memory)&&
        cpu==first_cpu&&cpu->stopped&&!current_cpu&&!runstate_is_running()&&
        ngb_mm_context(&X86_CPU(cpu)->env);
}
static bool ngb_empty_mm_native_ngb(CPUState *cpu,BlockBackend *disc)
{
    uint8_t b[8],records[255*32];
    if(!ngb_ram_state_bank_source(cpu,false)||!ngb_ram_motion_source(cpu)||
       !ngb_ram_native_jobs_idle(cpu)||!guest_ram(cpu,0xd21754,b,8,false))return false;
    NgbExpansionState native={.bank=ldl_le_p(b),.bank_bytes=ldl_le_p(b+4)};
    if(native.bank_bytes!=UINT32_C(0x02472000)||(native.bank&4095)||
       native.bank<UINT32_C(0x80001000)||native.bank>UINT32_C(0x84000000)-native.bank_bytes||
       !ngb_ram_state_lower(cpu,&native)||
       !guest_ram(cpu,0xdb9974,b,4,false)||ldl_le_p(b)!=native.bank+0x36b000||
       !guest_ram(cpu,0xdb9984,b,4,false)||ldl_le_p(b)!=native.bank+0x41a000||
       !guest_ram(cpu,0xdb9ab4,b,4,false)||ldl_le_p(b)!=native.bank+0x2461000||
       !guest_ram(cpu,0xdb33e0,records,sizeof(records),false))return false;
    bool common=false;
    for(unsigned i=0;i<255;i++) {
        const uint8_t *record=records+i*32;
        if(!record[26])continue;
        if(ldl_le_p(record)>=0x84000000||ldl_le_p(record+4)>0x84000000)return false;
        if(lduw_le_p(record+20)!=77)continue;
        if(common||record[28]||lduw_le_p(record+16)!=65535||
           lduw_le_p(record+18)!=65535||ldl_le_p(record)!=native.bank+0x36b000||
           ldl_le_p(record+4)!=native.bank+0x36b000+0xa6800)return false;
        common=true;
    }
    NgbPointerRuntime context;
    if(!ngb_ram_pointer_context_for(cpu,disc,&context))return false;
    return common?ngb_common_native_pointers(ngb_ram_pointer_source,ngb_ram_pointer_guest,
                                            &context,native.bank+0x36b000):
                  ngb_common_source_pointers(ngb_ram_pointer_source,&context);
}
bool xemu_ngb_empty_mm_save(NgbEmptyMmState *out)
{
    if(!out||!ngb_empty_mm_quiet())return false;
    CPUState *cpu=first_cpu;BlockBackend *disc=ngb_ram_disc;
    if(!disc)return false;
    uint64_t generation=ngb_retire_clock.generation;
    uint64_t foreign_generation=xemu_doa3_retire_generation();
    bool qualified=ngb_ram_media,requested=ngb_ram_requested,mm_requested=ngb_mm_requested;
    CPUX86State *e=&X86_CPU(cpu)->env;
    Doa3StartupMemory memory={.cpu=cpu};NgbEmptyMmState proposed;
    uint64_t media;
    if(!lr_disk_retain_metadata_owner(disc,&media))return false;
    bool valid=ngb_mm_context(e)&&ngb_handoff_canonical(ngb_mm_read,&memory)&&
               ngb_empty_mm_media(disc,qualified,&proposed);
    if(valid) {
        if(proposed.title_id==UINT32_C(0x5443000d))
            valid=qualified&&ngb_empty_mm_native_ngb(cpu,disc);
        else if(proposed.title_id==UINT32_C(0x54430001))
            valid=xemu_doa3_empty_mm_native_recipe(ngb_mm_read,&memory)&&
                  ngb_empty_mm_native_doa(&memory);
        else valid=false;
    }
    int64_t after_bytes=valid?blk_getlength(disc):-1;
    valid=valid&&after_bytes>0&&(uint64_t)after_bytes==proposed.disc_bytes&&
        lr_disk_metadata_owner_current(disc,media)&&
        ngb_empty_mm_quiet()&&cpu==first_cpu&&disc==ngb_ram_disc&&
        generation==ngb_retire_clock.generation&&
        foreign_generation==xemu_doa3_retire_generation()&&qualified==ngb_ram_media&&
        requested==ngb_ram_requested&&mm_requested==ngb_mm_requested;
    blk_unref(disc);
    if(!valid)return false;
    *out=proposed;return true;
}
