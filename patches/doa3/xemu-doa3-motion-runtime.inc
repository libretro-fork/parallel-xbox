/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Included after kernel-runtime.inc. Native allocation, never host PFN edits. */
#include "xemu-doa3-motion-runtime.h"
#include "xemu-doa3-motion-bank.h"
static struct {
    bool requested,eligible,session,settled,inflight,constructor,patched,booted,resetting,asset_suspended;
    bool retiring_valid;
    uint32_t ram,physical,motion_bytes,state_version,cache_physical,stack,cr3,flags,fp_hflags;
    Doa3UpperLayout retiring;
    target_ulong regs[CPU_NB_REGS];uint8_t stack_bytes[24];uint32_t stack_phys[2];
    uint8_t fp[offsetof(CPUX86State,opmask_regs)-offsetof(CPUX86State,fpstt)];
} motion_runtime;
static void motion_current_cache(Doa3UpperLayout *o)
{
    uint32_t n=0,p=0;
    if(xemu_doa3_expansion_reservation(&p,&n) && n==DOA3_EXPANSION_BYTES)o->cache_physical=p;
    else o->cache_physical=motion_runtime.cache_physical;
}
typedef struct {Doa3UpperRead read;void *opaque;} MotionBankReader;
static bool motion_bank_read(void *p,uint32_t a,void *b,unsigned n)
{MotionBankReader *r=p;return r->read(r->opaque,a,b,n);}
static bool doa3_motion_recipe(Doa3UpperRead read,void *p,uint32_t physical,bool patched)
{
    Doa3MotionBankPlan plan;MotionBankReader reader={read,p};
    return read && doa3_motion_bank_plan(motion_bank_read,&reader,(physical?physical:0x04012000)+0x80000000,&plan) &&
        plan.count==(patched?0u:3u);
}
static bool doa3_motion_bindings(Doa3UpperRead read,void *p,uint32_t physical)
{
    if(!doa3_motion_recipe(read,p,physical,true))return false;
    uint32_t low[4];
    for(unsigned i=0;i<4;i++) {
        uint32_t v,aux,model;
        if(!doa3_boot_word(read,p,0x488a28+i*4,&v)||v!=0x80000000+physical+i*0x200000 ||
           !doa3_boot_word(read,p,0x4889b8+i*28,&low[i]) || (low[i]&4095) ||
           low[i]<0x80001000 || low[i]>0x84000000-0x298000 ||
           !doa3_boot_word(read,p,0x4889bc+i*28,&aux)||aux!=low[i]+0x200000 ||
           !doa3_boot_word(read,p,0x4889c0+i*28,&model)||model!=low[i]+0x218000)return false;
        for(unsigned j=0;j<i;j++)if((uint64_t)low[i]< (uint64_t)low[j]+0x298000 &&
            (uint64_t)low[j]<(uint64_t)low[i]+0x298000)return false;
        uint32_t first=(low[i]-0x80000000)>>12;
        for(unsigned k=0;k<0x298;k++) {
            if(!doa3_boot_word(read,p,0x83ff0000+(first+k)*4,&v) ||
               (v&0xfffff000)!=(first+k)*4096 || (v&~UINT32_C(0xfffff260))!=3 ||
               !!(v&0x200)!=(k==0x297))return false;
        }
    }
    return true;
}
void xemu_doa3_motion_configure(bool requested,uint32_t actual_ram,bool source_eligible)
{
    xemu_doa3_retire_cancel();
    motion_runtime.asset_suspended=false;
    motion_runtime.requested=requested;motion_runtime.ram=actual_ram;motion_runtime.eligible=source_eligible;
    if(!motion_runtime.inflight && !motion_runtime.physical && !motion_runtime.patched) {
        motion_runtime.session=xemu_doa3_motion_requested();motion_runtime.settled=false;
        if(motion_runtime.session)motion_runtime.state_version=DOA3_RETAIN_STATE_VERSION;
        if(motion_runtime.session) {
            motion_runtime.retiring_valid=true;motion_runtime.resetting=true;
        } else {motion_runtime.resetting=false;motion_runtime.settled=true;}
    }
}
bool xemu_doa3_motion_restore_requested(void)
{return motion_runtime.requested && motion_runtime.eligible && motion_runtime.ram==0x08000000;}
bool xemu_doa3_motion_requested(void)
{return xemu_doa3_motion_restore_requested()&&!motion_runtime.asset_suspended;}
bool xemu_doa3_motion_asset_suspended(void){return motion_runtime.asset_suspended;}
bool xemu_doa3_motion_pending(void)
{return motion_runtime.resetting || motion_runtime.inflight || motion_runtime.constructor ||
    (motion_runtime.session&&!motion_runtime.settled);}
bool xemu_doa3_motion_native_pending(void)
{return motion_runtime.inflight;}
uint32_t xemu_doa3_motion_watch(void)
{return motion_runtime.constructor?0x81d31:0;}
bool xemu_doa3_motion_retiring_layout(Doa3UpperLayout *owners)
{if(!owners||!motion_runtime.retiring_valid)return false;*owners=motion_runtime.retiring;return true;}
bool xemu_doa3_motion_retiring(Doa3UpperOwners *owners)
{
    if(!owners||!motion_runtime.retiring_valid||
       (motion_runtime.retiring.motion_physical&&motion_runtime.retiring.motion_bytes!=DOA3_MOTION_BYTES))return false;
    *owners=(Doa3UpperOwners){motion_runtime.retiring.cache_physical,motion_runtime.retiring.motion_physical};return true;
}
void xemu_doa3_motion_boot_finished(bool success)
{
    if(!success) {
        motion_runtime.session=false;motion_runtime.settled=true;motion_runtime.resetting=false;
        motion_runtime.booted=false;return;
    }
    xemu_doa3_retire_cancel();
    bool active=motion_runtime.session||motion_runtime.retiring_valid;
    motion_runtime.retiring=(Doa3UpperLayout){0};motion_runtime.retiring_valid=false;
    motion_runtime.resetting=false;motion_runtime.booted=active;
}
/* QEMU resets CPU registers before some reset callbacks. Attest retiring
 * ownership from its source-bound physical aliases, not reset CR3. These are
 * NOT a general translator: complete previous PDE/self-PD and code/PFN proofs
 * below certify the same fixed alias layout before any role is retained. */
static bool motion_retired_read(void *opaque,uint32_t va,void *out,size_t n)
{
    (void)opaque;uint32_t pa;
    if(va>=0x80010000 && (uint64_t)va+n<=0x80060000)pa=va-0x80000000;
    else if(va>=0x83ff0000 && (uint64_t)va+n<=0x84012000)pa=va-0x80000000;
    else if(va>=0xc0300000 && (uint64_t)va+n<=UINT64_C(0xc0301000))pa=0xf000+(va-0xc0300000);
    else return false;
    return physical_read(pa,out,n);
}
bool xemu_doa3_motion_begin_reset(uint32_t old_cache_physical,uint32_t old_cache_bytes)
{
    /* The guest graph is already reset/unloaded. A completed upper owner can
     * retire even if the lower-bank constructor had not reached81D31. Saving
     * that interval remains forbidden; an in-flight native allocation does not
     * yet have a complete owner and must never be abandoned by this API. */
    if(motion_runtime.inflight || (motion_runtime.constructor&&!motion_runtime.physical) ||
       (old_cache_physical && old_cache_bytes!=DOA3_EXPANSION_BYTES) ||
       (!old_cache_physical && old_cache_bytes))return false;
    Doa3UpperLayout old={old_cache_physical?old_cache_physical:motion_runtime.cache_physical,
                        motion_runtime.physical,motion_runtime.motion_bytes};
    if(!old.cache_physical&&!old.motion_physical&&motion_runtime.retiring_valid)
        old=motion_runtime.retiring;
    bool extended=xemu_doa3_motion_requested() || old.motion_physical;
    if(old.cache_physical||old.motion_physical) {
        if(!first_cpu)return false;
        if(!doa3_kernel_layout_attest(motion_retired_read,NULL,&old))return false;
    }
    xemu_doa3_retire_cancel();
    motion_runtime.retiring=old;motion_runtime.retiring_valid=extended;
    motion_runtime.physical=0;motion_runtime.motion_bytes=0;motion_runtime.cache_physical=0;motion_runtime.patched=false;motion_runtime.booted=false;
    motion_runtime.constructor=false;
    motion_runtime.session=xemu_doa3_motion_requested();motion_runtime.settled=false;
    motion_runtime.resetting=extended;return true;
}
bool xemu_doa3_motion_unload(uint32_t old_cache_physical,uint32_t old_cache_bytes)
{
    if(!xemu_doa3_motion_begin_reset(old_cache_physical,old_cache_bytes))return false;
    motion_runtime.requested=false;motion_runtime.eligible=false;
    motion_runtime.session=false;motion_runtime.settled=true;
    motion_runtime.resetting=false;motion_runtime.booted=false;return true;
}
bool xemu_doa3_motion_state(Doa3MotionState *out)
{
    if(!out)return false;
    *out=(Doa3MotionState){0};
    if(xemu_doa3_motion_pending())return false;
    if(!motion_runtime.booted)return true; /* native/cache-only uses legacy codec */
    if(!first_cpu||!xemu_doa3_kernel_ready())return false;
    Doa3UpperLayout owners={.motion_physical=motion_runtime.physical,.motion_bytes=motion_runtime.motion_bytes};motion_current_cache(&owners);
    Doa3StartupMemory m={.cpu=first_cpu};
    if(!doa3_kernel_layout_attest(doa3_mm_read,&m,&owners) ||
       !doa3_motion_recipe(doa3_mm_read,&m,motion_runtime.physical,motion_runtime.patched) ||
       (motion_runtime.patched && !doa3_motion_bindings(doa3_mm_read,&m,motion_runtime.physical)))return false;
    motion_runtime.cache_physical=owners.cache_physical;
    *out=(Doa3MotionState){.version=motion_runtime.state_version,.flags=DOA3_MOTION_MM_READY,
        .profile_id=DOA3_MOTION_PROFILE};
    if(owners.motion_physical){out->flags|=DOA3_MOTION_ALLOCATED;out->motion_physical=owners.motion_physical;out->motion_bytes=owners.motion_bytes;}
    if(motion_runtime.patched)out->flags|=DOA3_MOTION_PATCHED;
    if(owners.cache_physical){out->flags|=DOA3_MOTION_CACHE_ALLOCATED;out->cache_physical=owners.cache_physical;out->cache_bytes=DOA3_EXPANSION_BYTES;}
    return true;
}
static bool motion_restore_record(const Doa3MotionState *saved,unsigned version,uint32_t expected_bytes)
{
    if(!saved||!first_cpu||motion_runtime.inflight||!xemu_doa3_motion_requested()||
       saved->version!=version || saved->profile_id!=DOA3_MOTION_PROFILE || saved->reserved ||
       !(saved->flags&DOA3_MOTION_MM_READY) || (saved->flags&~15u) ||
       (!!(saved->flags&DOA3_MOTION_ALLOCATED)!=!!saved->motion_physical) ||
       (!!(saved->flags&DOA3_MOTION_CACHE_ALLOCATED)!=!!saved->cache_physical) ||
       (saved->motion_physical?saved->motion_bytes!=expected_bytes:saved->motion_bytes!=0) ||
       (saved->cache_physical?saved->cache_bytes!=DOA3_EXPANSION_BYTES:saved->cache_bytes!=0) ||
       ((saved->flags&DOA3_MOTION_PATCHED)&&!saved->motion_physical))return false;
    Doa3UpperLayout owners={saved->cache_physical,saved->motion_physical,saved->motion_bytes};
    Doa3StartupMemory m={.cpu=first_cpu};
    bool patched=saved->flags&DOA3_MOTION_PATCHED;
    if(!doa3_mm_context(&X86_CPU(first_cpu)->env) ||
       !doa3_kernel_layout_attest(doa3_mm_read,&m,&owners) ||
       !doa3_motion_recipe(doa3_mm_read,&m,owners.motion_physical,patched) ||
       (patched&&!doa3_motion_bindings(doa3_mm_read,&m,owners.motion_physical)))return false;
    motion_runtime.physical=owners.motion_physical;motion_runtime.motion_bytes=owners.motion_bytes;
    motion_runtime.state_version=version;motion_runtime.cache_physical=owners.cache_physical;
    motion_runtime.patched=patched;
    motion_runtime.session=false;motion_runtime.settled=true;motion_runtime.booted=true;
    motion_runtime.constructor=false;motion_runtime.resetting=false;motion_runtime.retiring_valid=false;
    doa3_mm_ready_state=true;doa3_mm_set_entry(0);return true;
}
bool xemu_doa3_motion_restore(const Doa3MotionState *saved)
{return motion_restore_record(saved,DOA3_MOTION_STATE_VERSION,DOA3_MOTION_BYTES);}
bool xemu_doa3_motion_restore_retained(const Doa3MotionState *saved)
{return motion_restore_record(saved,DOA3_RETAIN_STATE_VERSION,DOA3_RETAIN_BYTES);}
bool xemu_doa3_motion_owner(uint32_t *physical,uint32_t *bytes)
{
    if(!motion_runtime.physical||motion_runtime.inflight||motion_runtime.constructor)return false;
    if(physical)*physical=motion_runtime.physical;
    if(bytes)*bytes=motion_runtime.motion_bytes;
    return true;
}
bool xemu_doa3_motion_restore_legacy(void)
{
    if(motion_runtime.inflight)return false;
    motion_runtime.physical=0;motion_runtime.motion_bytes=0;motion_runtime.cache_physical=0;motion_runtime.patched=false;motion_runtime.booted=false;
    motion_runtime.session=false;motion_runtime.settled=true;motion_runtime.constructor=false;
    motion_runtime.resetting=false;motion_runtime.retiring_valid=false;return true;
}
static void motion_runtime_stop(CPUState *cpu,const char *reason)
{
    error_report("DOA3 motion RAM stopped: %s",reason);
    vm_stop(RUN_STATE_INTERNAL_ERROR);cpu_loop_exit_noexc(cpu);
}
static void motion_runtime_restore(CPUX86State *e)
{
    memcpy(e->regs,motion_runtime.regs,sizeof(motion_runtime.regs));
    memcpy((uint8_t*)e+offsetof(CPUX86State,fpstt),motion_runtime.fp,sizeof(motion_runtime.fp));
    e->hflags=(e->hflags&~HF_FPU_PC_MASK)|motion_runtime.fp_hflags;
    e->xemu_host_mxcsr=0;cpu_load_eflags(e,motion_runtime.flags,~0u);
    e->eip=DOA3_EXPANSION_ENTRY;
}
void xemu_doa3_motion_entry(CPUState *cpu,uint64_t pc)
{
    if(pc==0x81d31 && motion_runtime.constructor) {
        Doa3StartupMemory m={.cpu=cpu};
        if(!doa3_motion_bindings(doa3_mm_read,&m,motion_runtime.physical))
            motion_runtime_stop(cpu,"completed bank binding refused");
        motion_runtime.constructor=false;doa3_mm_set_entry(0);return;
    }
    if(pc!=DOA3_EXPANSION_ENTRY || !motion_runtime.session)return;
    CPUX86State *e=&X86_CPU(cpu)->env;
    if(motion_runtime.inflight) {
        if(e->regs[R_ESP]!=motion_runtime.stack || e->cr[3]!=motion_runtime.cr3 ||
           !doa3_mm_context(e))motion_runtime_stop(cpu,"wrong native return context");
        uint32_t result=e->regs[R_EAX],physical=0;
        Doa3StartupMemory m={.cpu=cpu};
        bool valid=result>=0x84012000 && result<=UINT32_C(0x88000000)-DOA3_RETAIN_BYTES && !(result&4095);
        if(valid)physical=result-0x80000000;
        Doa3UpperLayout owners={.motion_physical=physical,.motion_bytes=DOA3_RETAIN_BYTES};
        motion_current_cache(&owners);
        valid=valid && doa3_kernel_layout_attest(doa3_mm_read,&m,&owners);
        for(uint32_t off=0;valid && off<DOA3_RETAIN_BYTES;off+=4096) {
            uint32_t pa;
            valid=translate(e,result+off,true,&pa) && pa==physical+off && physical_ram(pa,4096);
        }
        /* Validate the whole synthetic span before writing a single byte. */
        for(unsigned k=0;k<24;k++) {
            uint32_t va=motion_runtime.stack-24+k,pa;
            unsigned page=(va>>12)!=((motion_runtime.stack-24)>>12);
            if(!translate(e,va,true,&pa) ||
               pa!=motion_runtime.stack_phys[page]+(va&4095))
                motion_runtime_stop(cpu,"stack mapping changed");
        }
        for(unsigned k=0;k<24;k++) {
            uint32_t va=motion_runtime.stack-24+k;
            unsigned page=(va>>12)!=((motion_runtime.stack-24)>>12);
            uint32_t pa=motion_runtime.stack_phys[page]+(va&4095);
            if(address_space_write(&address_space_memory,pa,MEMTXATTRS_UNSPECIFIED,
                                   motion_runtime.stack_bytes+k,1)!=MEMTX_OK)
                motion_runtime_stop(cpu,"stack restore failed");
        }
        motion_runtime_restore(e);motion_runtime.inflight=false;
        if(!result) {
            Doa3StartupMemory empty={.cpu=cpu};
            Doa3UpperLayout unchanged={0};motion_current_cache(&unchanged);
            if(!doa3_kernel_layout_attest(doa3_mm_read,&empty,&unchanged))
                motion_runtime_stop(cpu,"NULL allocation changed pool");
            info_report("DOA3 motion allocation unavailable: stock banks retained");
        } else {
            if(!valid)motion_runtime_stop(cpu,"allocation owner proof failed");
            motion_runtime.physical=physical;motion_runtime.motion_bytes=DOA3_RETAIN_BYTES;
            if(!doa3_retain_owner_ready(cpu,physical,DOA3_RETAIN_BYTES))
                motion_runtime_stop(cpu,"retained metadata initialization refused");
            motion_runtime.patched=doa3_motion_entry_publish(cpu,result);
            Doa3StartupMemory verify={.cpu=cpu};
            if(!doa3_motion_recipe(doa3_mm_read,&verify,physical,motion_runtime.patched))
                motion_runtime_stop(cpu,"bank recipe publication incoherent");
            motion_runtime.constructor=motion_runtime.patched;
            doa3_mm_set_entry(xemu_doa3_motion_watch());
            info_report("DOA3 motion RAM owned %08x bytes %08x",physical,DOA3_RETAIN_BYTES);
        }
        cpu_loop_exit_noexc(cpu);return;
    }
    if(motion_runtime.settled)return;
    motion_runtime.settled=true;
    if(motion_runtime.ram!=0x08000000 ||
       MACHINE(qdev_get_machine())->ram_size!=0x08000000 || !doa3_mm_context(e) ||
       !xemu_doa3_kernel_ready() || e->regs[R_ESP]<24)
        motion_runtime_stop(cpu,"startup context unsupported");
    memset(&protected,0,sizeof(protected));protected.collect=true;
    uint32_t imported;
    bool identified=identity(e,&imported);
    protected.collect=false;
    if(!identified)motion_runtime_stop(cpu,"USA/kernel identity refused");
    Doa3StartupMemory m={.cpu=cpu};Doa3UpperLayout owners={0};
    motion_current_cache(&owners);
    if(!doa3_kernel_layout_attest(doa3_mm_read,&m,&owners))
        motion_runtime_stop(cpu,"initial typed MM ownership refused");
    for(unsigned i=0;i<m.count;i++)protect_page(m.map[i].pa);
    for(unsigned i=0;i<m.tables;i++)protect_page(m.table[i]);
    uint32_t sp=e->regs[R_ESP];
    for(unsigned k=0;k<24;k++) {
        uint32_t va=sp-24+k,pa;
        protected.collect=true;bool mapped=translate(e,va,true,&pa);protected.collect=false;
        if(!mapped || pa>=0x04000000 || protected_page(pa) ||
           !physical_read(pa,motion_runtime.stack_bytes+k,1))
            motion_runtime_stop(cpu,"synthetic stack refused");
        motion_runtime.stack_phys[(va>>12)!=((sp-24)>>12)]=pa&~4095u;
    }
    if((sp-24)/4096!=(sp-1)/4096 && motion_runtime.stack_phys[0]==motion_runtime.stack_phys[1])
        motion_runtime_stop(cpu,"stack page alias");
    memcpy(motion_runtime.regs,e->regs,sizeof(motion_runtime.regs));
    memcpy(motion_runtime.fp,(uint8_t*)e+offsetof(CPUX86State,fpstt),sizeof(motion_runtime.fp));
    motion_runtime.flags=cpu_compute_eflags(e);motion_runtime.fp_hflags=e->hflags&HF_FPU_PC_MASK;
    motion_runtime.stack=sp;motion_runtime.cr3=e->cr[3];
    uint8_t args[24];stl_le_p(args,DOA3_EXPANSION_ENTRY);
    const uint32_t values[]={DOA3_RETAIN_BYTES,0x04012000,0x07ffffff,4096,4};
    for(unsigned i=0;i<5;i++)stl_le_p(args+4+i*4,values[i]);
    for(unsigned k=0;k<24;k++) {
        uint32_t va=sp-24+k;
        unsigned page=(va>>12)!=((sp-24)>>12);
        uint32_t pa=motion_runtime.stack_phys[page]+(va&4095);
        if(address_space_write(&address_space_memory,pa,MEMTXATTRS_UNSPECIFIED,args+k,1)!=MEMTX_OK)
            motion_runtime_stop(cpu,"synthetic stack write failed");
    }
    motion_runtime.inflight=true;e->regs[R_ESP]=sp-24;e->eip=DOA3_UPPER_CODE+0x100;
    cpu_loop_exit_noexc(cpu);
}
