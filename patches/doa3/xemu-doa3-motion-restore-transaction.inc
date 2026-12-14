/* SPDX-License-Identifier: GPL-2.0-or-later */
/* UI v3/v4 restore: all fatal proofs precede any host-owner publication. */
#include "xemu-doa3-retain-state.h"
static bool doa3_restore_cache_maps(CPUState *cpu,uint32_t physical,uint32_t bytes)
{
    if(!physical)return !bytes;
    Doa3StartupMemory memory={.cpu=cpu};
    if(!reservation.enabled||reservation.actual_ram_bytes!=UINT32_C(0x08000000)||
       !doa3_mm_allocation_valid(doa3_mm_read,&memory,physical,bytes))return false;
    for(uint32_t offset=0;offset<bytes;offset+=4096) {
        uint32_t mapped;
        if(!translate(&X86_CPU(cpu)->env,UINT32_C(0x80000000)+physical+offset,true,&mapped)||
           mapped!=physical+offset||!physical_ram(mapped,4096))return false;
    }
    return true;
}
static bool doa3_restore_retained_plan(CPUState *cpu,const Doa3MotionState *saved,
                                      Doa3RetainMeta *out)
{
    Doa3RetainMeta proposed={0};
    if(!saved->motion_physical||saved->motion_bytes==DOA3_MOTION_BYTES){*out=proposed;return true;}
    if(!doa3_retain_extent(saved->motion_physical,saved->motion_bytes,DOA3_RETAIN_BYTES)||
       !DOA3_RETAIN_RUNTIME_SOURCES(cpu)||
       !retain_owner_maps(cpu,saved->motion_physical,saved->motion_bytes))return false;
    uint8_t page[DOA3_RETAIN_META_PAGE_BYTES];uint64_t index,fixed;
    if(!retain_read(cpu,UINT32_C(0x80000000)+saved->motion_physical+RETAIN_META_OFFSET,
          page,sizeof(page))||!doa3_retain_meta_decode(page,sizeof(page),&proposed)||
       proposed.owner_physical!=saved->motion_physical||
       proposed.owner_bytes!=saved->motion_bytes)return false;
    if(proposed.state==DOA3_RETAIN_META_READY&&
       (!doa3_retain_payload_validate(retain_read,cpu,
            UINT32_C(0x80000000)+saved->motion_physical+RETAIN_BANKS_BYTES,
            doa3_retain_profile(proposed.asset_id),retain_payload_scratch,
            sizeof(retain_payload_scratch),&index,&fixed)||
        index!=proposed.index_fnv64||fixed!=proposed.fixed_fnv64))return false;
    *out=proposed;return true;
}
typedef struct Doa3RestoreHostSnapshot {uint32_t words[20];} Doa3RestoreHostSnapshot;
static Doa3RestoreHostSnapshot doa3_restore_host_snapshot(void)
{
    return (Doa3RestoreHostSnapshot){.words={motion_runtime.requested,motion_runtime.eligible,
        motion_runtime.ram,motion_runtime.asset_suspended,motion_runtime.physical,
        motion_runtime.motion_bytes,motion_runtime.cache_physical,motion_runtime.booted,
        reservation.enabled,reservation.required,reservation.actual_ram_bytes,reservation.state,
        reservation.physical,doa3_mm_requested,doa3_mm_ready_state,doa3_mm_pending_state,
        xemu_doa3_mm_init_entry,retain_runtime.physical,retain_runtime.claimed,xemu_doa3_retain_hooks}};
}
bool xemu_doa3_motion_restore_transaction(const LRDoa3CacheState *cache,const Doa3MotionState *saved)
{
    if(!cache||!saved)return false;
    const LRDoa3CacheState cache_claim=*cache;const Doa3MotionState motion_claim=*saved;
    cache=&cache_claim;saved=&motion_claim;
    if(!bql_locked()||current_cpu||!first_cpu||!first_cpu->stopped||
       runstate_is_running()||MACHINE(qdev_get_machine())->ram_size!=UINT64_C(0x08000000)||
       !xemu_doa3_motion_restore_requested()||!reservation.enabled||
       reservation.actual_ram_bytes!=UINT32_C(0x08000000)||
       doa3_retire_clock.generation>=UINT64_MAX-1)return false;
    bool claim=saved->version==DOA3_RETAIN_STATE_VERSION ?
        doa3_retain_state_valid(cache,saved) : doa3_motion_state_valid(cache,saved);
    if(!claim)return false;
    CPUState *cpu=first_cpu;uint64_t generation=doa3_retire_clock.generation;
    uint64_t initial_ngb=xemu_ngb_retire_generation(),ngb_generation=0;
    Doa3RestoreHostSnapshot before=doa3_restore_host_snapshot();
    DriveInfo *drive=drive_get(IF_IDE,0,1);
    BlockBackend *disc=drive?blk_by_legacy_dinfo(drive):NULL;uint64_t media;
    if(!lr_disk_retain_metadata_owner(disc,&media))return false;
    bool prepared=doa3_empty_restore_idle()&&lr_doa3_cache_compatible(cache)&&
        ngb_empty_mm_doa_prepare(&ngb_generation)&&initial_ngb==ngb_generation;
    if(prepared)tb_flush__exclusive_or_serial();
    Doa3StartupMemory memory={.cpu=cpu};
    Doa3UpperLayout owners={saved->cache_physical,saved->motion_physical,saved->motion_bytes};
    bool patched=saved->flags&DOA3_MOTION_PATCHED;
    Doa3RetainMeta retained={0};
    bool valid=prepared&&cpu==first_cpu&&bql_locked()&&!current_cpu&&cpu->stopped&&
        !runstate_is_running()&&MACHINE(qdev_get_machine())->ram_size==UINT64_C(0x08000000)&&
        xemu_doa3_motion_restore_requested()&&reservation.enabled&&
        reservation.actual_ram_bytes==UINT32_C(0x08000000)&&doa3_empty_restore_idle()&&
        doa3_mm_context(&X86_CPU(cpu)->env)&&
        doa3_kernel_layout_attest(doa3_mm_read,&memory,&owners)&&
        doa3_motion_recipe(doa3_mm_read,&memory,owners.motion_physical,patched)&&
        (!patched||doa3_motion_bindings(doa3_mm_read,&memory,owners.motion_physical))&&
        doa3_restore_cache_maps(cpu,saved->cache_physical,saved->cache_bytes)&&
        doa3_restore_retained_plan(cpu,saved,&retained)&&lr_doa3_cache_compatible(cache)&&
        lr_disk_metadata_owner_current(disc,media);
    blk_unref(disc);
    Doa3RestoreHostSnapshot after=doa3_restore_host_snapshot();
    if(!valid||cpu!=first_cpu||!bql_locked()||current_cpu||!cpu->stopped||
       runstate_is_running()||MACHINE(qdev_get_machine())->ram_size!=UINT64_C(0x08000000)||
       !xemu_doa3_motion_restore_requested()||!reservation.enabled||
       reservation.actual_ram_bytes!=UINT32_C(0x08000000)||!doa3_empty_restore_idle()||
       !doa3_mm_context(&X86_CPU(cpu)->env)||memcmp(&before,&after,sizeof(before))||
       generation!=doa3_retire_clock.generation||
       !ngb_empty_mm_doa_commit_ready(ngb_generation))return false;
    /* No reads/callbacks, mapping helpers, payload checks or failures below. */
    ngb_empty_mm_doa_commit();
    motion_runtime.asset_suspended=false;
    motion_runtime.physical=owners.motion_physical;motion_runtime.motion_bytes=owners.motion_bytes;
    motion_runtime.state_version=saved->version;motion_runtime.cache_physical=owners.cache_physical;
    motion_runtime.patched=patched;motion_runtime.session=false;motion_runtime.settled=true;
    motion_runtime.booted=true;motion_runtime.constructor=motion_runtime.resetting=false;
    motion_runtime.retiring=(Doa3UpperLayout){0};motion_runtime.retiring_valid=false;
    reservation.physical=saved->cache_physical;reservation.state=RESTORED;
    memset(&retain_runtime,0,sizeof(retain_runtime));
    bool has_retained=saved->motion_physical&&saved->motion_bytes==DOA3_RETAIN_BYTES;
    if(has_retained){retain_runtime.physical=saved->motion_physical;retain_runtime.meta=retained;
        retain_runtime.claimed=retained.state==DOA3_RETAIN_META_READY;}
    xemu_doa3_retain_hooks=has_retained;
    doa3_mm_requested=doa3_mm_ready_state=true;doa3_mm_pending_state=false;xemu_doa3_mm_init_entry=0;
    ngb_handoff_cancel(&doa3_retire_clock);
    return true;
}
