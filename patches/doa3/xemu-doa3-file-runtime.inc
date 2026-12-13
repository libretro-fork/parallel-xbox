/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Source-guarded terminal file service. The original guest middle function
 * executes once earlier in its existing worker; upper publication and close
 * remain native. No decoder/cache, payload snapshot, signal or extra poll. */
#include "xemu-doa3-file-memory.h"
#include "xemu-doa3-file-return.h"
#include "xemu-doa3-file-post.h"
#include "xemu-doa3-file-source.h"
#include "xemu-doa3-file-assets.h"
#include "xemu-doa3-file-bin-owner.h"
#include "xemu-doa3-fps.h"
typedef struct {
 bool used,submitted,closed;uint64_t id;uint32_t cr3,sp,asset,asset_word,dest,caller,slot,U,worker_item;
 uint64_t expected_offset;uint32_t expected_bytes;
} Doa3FileFlight;
static Doa3FileFlight file_flights[2];
static uint64_t file_epoch=1,file_next_flight;
static bool file_read(CPUState*c,uint32_t a,void*out,unsigned n)
{return n&&a<=UINT32_MAX-(n-1)&&read_guest(&X86_CPU(c)->env,a,out,n);}
static bool file_word(CPUState*c,uint32_t a,uint32_t*out)
{uint8_t b[4];if(!file_read(c,a,b,4))return false;*out=doa3_ready_u32(b);return true;}
enum Doa3FileContextMode {FILE_CONTEXT_STRICT,FILE_CONTEXT_RF_DECLINE,FILE_CONTEXT_POST_RETURN};
enum Doa3FilePhase {DOA3_FILE_IDLE,DOA3_FILE_ENTRY,DOA3_FILE_RUNNING,DOA3_FILE_CONSUMED,DOA3_FILE_BAD};
typedef struct {
 CPUState *cpu;uint64_t epoch,flight,serial;uint32_t U,M,S,thread,limit,base,read_sp,raw_id,worker_item;
 target_ulong regs[CPU_NB_REGS];uint32_t flags,hflags,hflags2;
 target_ulong cr[5];uint64_t efer;SegmentCache segs[6],ldt,tr,gdt,idt;
 uint8_t stack_old[8];uint32_t stack_pa[8];
 NonmotionMemoryProof memory;NmTerminalMetadata before;NonmotionCandidateExpected expected;NonmotionObjectChain chain;
} Doa3FileSaved;
static struct {enum Doa3FilePhase phase;uint64_t serial,completed_flight;Doa3FileSaved saved;}file_call;

/* Separate domains: do not include our own transaction in entry admission. */
static bool file_other_pending(void)
{return xemu_doa3_ready_motion_pending()||xemu_doa3_retain_pending()||xemu_doa3_motion_pending()||xemu_doa3_motion_native_pending()||xemu_doa3_expansion_pending();}
static bool file_admission_scope(CPUState*c)
{
 CPUX86State*e=&X86_CPU(c)->env;uint32_t f=cpu_compute_eflags(e);
 return doa3_fast_io&&MACHINE(qdev_get_machine())->ram_size==0x08000000&&xemu_doa3_kernel_ready()&&
 doa3_mm_context(e)&&!protected.collect&&!file_other_pending()&&
 e->segs[R_DS].base==0&&e->segs[R_ES].base==0&&e->segs[R_DS].limit==UINT32_MAX&&e->segs[R_ES].limit==UINT32_MAX&&
 !(f&(DF_MASK|TF_MASK|RF_MASK|VM_MASK|NT_MASK))&&!c->singlestep_enabled&&!(e->dr[7]&0x20ff);
}

/* Each provider reestablishes canonical RAM and source/owner evidence.
 * Only numeric receipts survive native guest execution. */
static bool file_initial(CPUState*,Doa3FileSaved*);
static bool file_alive(const Doa3FileSaved*);
static bool file_entry(CPUState*,const Doa3FileSaved*);
static bool file_return(CPUState*,const Doa3FileSaved*);
static int file_stack_install(CPUState*,const Doa3FileSaved*,const uint8_t[8]);
static int file_stack_write_mode(CPUState*,const Doa3FileSaved*,const uint8_t[8],enum Doa3FileContextMode);

static bool file_cpu_owner(CPUState*c)
{return c&&bql_locked()&&current_cpu==c&&qemu_cpu_is_self(c);}
static bool file_segment_equal(const SegmentCache*a,const SegmentCache*b)
{return a->selector==b->selector&&a->base==b->base&&a->limit==b->limit&&a->flags==b->flags;}
static bool file_context_mode(CPUState*c,const Doa3FileSaved*s,enum Doa3FileContextMode mode)
{
 if(!file_cpu_owner(c)||c!=s->cpu||file_epoch!=s->epoch)return false;
 CPUX86State*e=&X86_CPU(c)->env;
 uint32_t flags=cpu_compute_eflags(e),allowed_rf=mode==FILE_CONTEXT_STRICT?0:RF_MASK;
 if(mode==FILE_CONTEXT_RF_DECLINE&&((s->flags&RF_MASK)||(flags^s->flags)!=RF_MASK||(e->dr[7]&0x20ff)))return false;
 /* Native lazy-FPU scheduler changes are retained, never copied backwards.
  * Integer-only admitted path cannot alter FP values. TS/FPU_PC may differ.
  * All other control/segment changes fail closed. Pending IRQ is NOT erased. */
 if((e->hflags&~(HF_TS_MASK|HF_EM_MASK|HF_MP_MASK|HF_FPU_PC_MASK))!=(s->hflags&~(HF_TS_MASK|HF_EM_MASK|HF_MP_MASK|HF_FPU_PC_MASK))||e->hflags2!=s->hflags2||e->efer!=s->efer)return false;
 for(unsigned i=0;i<5;i++)if((e->cr[i]^(s->cr[i]))&~(i==0?(CR0_TS_MASK|CR0_EM_MASK|CR0_MP_MASK):0u))return false;
 for(unsigned i=0;i<6;i++)if(!file_segment_equal(&e->segs[i],&s->segs[i]))return false;
 if(!file_segment_equal(&e->ldt,&s->ldt)||!file_segment_equal(&e->tr,&s->tr)||!file_segment_equal(&e->gdt,&s->gdt)||!file_segment_equal(&e->idt,&s->idt))return false;
 if((flags^s->flags)&~(CC_O|CC_S|CC_Z|CC_A|CC_P|CC_C|allowed_rf))return false;
 return !(e->dr[7]&0x20ff)&&!(c->singlestep_enabled||(flags&(DF_MASK|TF_MASK|VM_MASK|NT_MASK|(RF_MASK&~allowed_rf))))&&e->segs[R_DS].base==0&&e->segs[R_ES].base==0;
}
static bool file_context(CPUState*c,const Doa3FileSaved*s)
{return file_context_mode(c,s,FILE_CONTEXT_STRICT);}
/* Only a pre-first-instruction decline may preserve newly introduced RF.
 * It does not authorize callee entry or relax ordinary return validation. */
static bool file_rf_decline_context(CPUState*c,const Doa3FileSaved*s)
{return file_context_mode(c,s,FILE_CONTEXT_RF_DECLINE);}
/* A copied numeric receipt is safe to inspect even if a callback clears global
 * pending state. Never retain &file_call.saved through a notified operation. */
static bool file_alive(const Doa3FileSaved*s)
{return file_call.serial==s->serial&&file_call.saved.serial==s->serial&&file_call.saved.cpu==s->cpu&&file_epoch==s->epoch&&(file_call.phase==DOA3_FILE_ENTRY||file_call.phase==DOA3_FILE_RUNNING);}
static G_NORETURN void file_abandoned_exit(CPUState*c)
{cpu_loop_exit_noexc(c);} /* replacement VM must not be stopped/restored */
static G_NORETURN void file_bad(CPUState*c)
{
 file_call.phase=DOA3_FILE_BAD;vm_stop(RUN_STATE_INTERNAL_ERROR);cpu_loop_exit_noexc(c);
}
static G_NORETURN void file_restore(CPUState*c,const Doa3FileSaved*local)
{
 Doa3FileSaved s=*local;CPUX86State*e=&X86_CPU(c)->env;
 if(!file_alive(&s))file_abandoned_exit(c);
 enum Doa3FileContextMode mode=file_call.phase==DOA3_FILE_RUNNING?FILE_CONTEXT_POST_RETURN:FILE_CONTEXT_STRICT;
 if(!file_context_mode(c,&s,mode))file_bad(c);
 int result=file_stack_write_mode(c,&s,s.stack_old,mode);
 if(!file_alive(&s)||result<0)file_abandoned_exit(c);
 if(!result||!file_context_mode(c,&s,mode))file_bad(c);
 uint32_t flags=(s.flags&~RF_MASK)|(cpu_compute_eflags(e)&RF_MASK);
 memcpy(e->regs,s.regs,sizeof(s.regs));
 /* Keep CURRENT FP/MMX/SSE/MXCSR/CR0/FPOwner/hflags, including lazy ownership. */
 cpu_load_eflags(e,flags,~0u);e->eip=0x169bd4-e->segs[R_CS].base;
 file_call.completed_flight=s.flight;file_call.phase=DOA3_FILE_CONSUMED;cpu_loop_exit_noexc(c);
}
bool xemu_doa3_file_pending(void)
{return file_call.phase==DOA3_FILE_ENTRY||file_call.phase==DOA3_FILE_RUNNING||file_call.phase==DOA3_FILE_BAD;}
/* Only existing lifecycle paths that abandoned guest continuation call this:
 * reset after abandonment / stop after vm_shutdown / restore before delegate.
 * No configure toggle/media observation may use cancellation mid-execution. */
void xemu_doa3_file_cancel(void)
{
 file_epoch++;memset(file_flights,0,sizeof(file_flights));file_call.serial++;memset(&file_call.saved,0,sizeof(file_call.saved));file_call.phase=DOA3_FILE_IDLE;file_call.completed_flight=0;
}
/* Canonical transport is shared with the guarded motion path. */
static bool file_hash(Doa3ReadyMapTracker*t,uint32_t a,unsigned n,uint64_t expected)
{
 uint64_t h=UINT64_C(14695981039346656037);uint8_t b[128];
 while(n){unsigned k=n>sizeof(b)?sizeof(b):n;if(!doa3_ready_map_virtual(t,a,b,k))return false;
  for(unsigned i=0;i<k;i++) { h=(h^b[i])*UINT64_C(1099511628211); }
  a+=k;n-=k;}
 return h==expected;
}
static bool file_sources_hash(Doa3ReadyMapTracker*t)
{
 for(unsigned i=0;i<sizeof(file_sources)/sizeof(*file_sources);i++)if(!file_hash(t,file_sources[i].address,file_sources[i].bytes,file_sources[i].hash))return false;
 for(unsigned i=0;i<sizeof(nmc_sources)/sizeof(*nmc_sources);i++)if(!file_hash(t,nmc_sources[i].address,nmc_sources[i].bytes,nmc_sources[i].hash))return false;
 for(unsigned i=0;i<sizeof(nmt_sources)/sizeof(*nmt_sources);i++)if(!file_hash(t,nmt_sources[i].address,nmt_sources[i].bytes,nmt_sources[i].hash))return false;
 return !t->failed&&doa3_file_asset_sources(doa3_ready_map_virtual,t);
}
static bool file_frame(Doa3ReadyMapTracker*t,uint32_t S)
{
 uint32_t w[6],callback,opaque;uint8_t b[24];
 if(!doa3_ready_map_virtual(t,S,b,24))return false;
 for(unsigned i=0;i<6;i++)w[i]=doa3_ready_u32(b+i*4);
 return w[2]==0x170728&&w[3]==0x170654&&w[5]==0x16a595&&
 nmm_word(t,0xb254f0,&callback)&&callback==0x170710&&nmm_word(t,0xb254f4,&opaque)&&w[4]==opaque;
}
/* Extend the frozen entry proof with adapter-consumed worker source and full
 * metadata oracle U footprint. These additions participate in byte aliases. */
static bool file_memory_aliases(Doa3ReadyMapTracker*t,NonmotionMemoryProof*p)
{
 for(unsigned i=0;i<p->count;i++)if(p->segments[i].write){
  NonmotionMemorySegment*a=&p->segments[i];
  for(unsigned j=0;j<p->count;j++)if(p->segments[j].owner!=a->owner&&doa3_ready_map_overlap(a->pa,a->bytes,p->segments[j].pa,p->segments[j].bytes))return false;
  for(unsigned j=0;j<t->count;j++)if(t->protected_pages[j].role==1&&doa3_ready_map_overlap(a->pa,a->bytes,t->protected_pages[j].physical,4096))return false;
 }
 uint32_t thread,base,limit;
 return nmm_word(t,0x80035c04,&thread)&&thread==p->thread&&nmm_word(t,thread+0x1c,&base)&&base==p->base&&nmm_word(t,thread+0x20,&limit)&&limit==p->limit&&!t->failed;
}
static bool file_extra_memory(Doa3ReadyMapTracker*t,NonmotionMemoryProof*p,uint32_t U)
{
 for(unsigned i=0;i<sizeof(file_sources)/sizeof(*file_sources);i++)if(!nmm_range(t,p,file_sources[i].address,file_sources[i].bytes,1,false,true))return false;
 return nmm_range(t,p,U,0x138,2,false,false)&&nmm_range(t,p,0xb254f0,8,12,false,false)&&file_memory_aliases(t,p);
}
/* BIN receipts bind the original suspended loading worker, independently of
 * the file-service worker whose registers the native transaction preserves. */
static bool file_bin_memory(Doa3ReadyMapTracker*t,const Doa3FileSaved*s,NonmotionMemoryProof*p,bool append)
{
 const Doa3FileAsset*profile=doa3_file_asset_id(s->expected.asset);
 if(!profile)return false;
 if(profile->kind!=2)return true;
 const Doa3FileAsset*bound=NULL;Doa3UpperLayout owners;uint32_t bank_word;
 Doa3FileBinContext context={s->read_sp,s->raw_id,s->expected.dest,profile->caller,s->worker_item};
 if(!doa3_file_bin_asset_continue(doa3_ready_map_virtual,t,&context,&bound)||bound!=profile||
    !nmm_word(t,s->read_sp+44,&bank_word)||!ready_motion_commit_owners(&owners))return false;
 unsigned bank=bank_word&255u;
 if(append){
  for(unsigned i=0;i<sizeof(doa3_file_bin_asset_guards)/sizeof(*doa3_file_bin_asset_guards);i++)
   if(!nmm_range(t,p,doa3_file_bin_asset_guards[i].address,doa3_file_bin_asset_guards[i].bytes,1,false,true))return false;
  if(!nmm_range(t,p,s->read_sp,48,13,false,false)||!nmm_range(t,p,s->worker_item,3,14,false,false)||
     !nmm_range(t,p,0x4889bc+bank*28,4,14,false,false))return false;
 }
 return doa3_file_bin_owner(t,&owners,bank,profile->asset,s->expected.dest,p,append)&&file_memory_aliases(t,p);
}
static void file_snapshot(CPUState*c,Doa3FileSaved*s)
{
 CPUX86State*e=&X86_CPU(c)->env;s->cpu=c;s->epoch=file_epoch;s->S=e->regs[R_ESP];
 memcpy(s->regs,e->regs,sizeof(s->regs));s->flags=cpu_compute_eflags(e);s->hflags=e->hflags;s->hflags2=e->hflags2;
 memcpy(s->cr,e->cr,sizeof(s->cr));s->efer=e->efer;memcpy(s->segs,e->segs,sizeof(s->segs));
 s->ldt=e->ldt;s->tr=e->tr;s->gdt=e->gdt;s->idt=e->idt;
}
static bool file_initial(CPUState*c,Doa3FileSaved*out)
{
 bool active=false;for(unsigned i=0;i<2;i++)active|=file_flights[i].used&&file_flights[i].submitted&&!file_flights[i].closed&&file_flights[i].id>file_call.completed_flight;
 if(!active||!file_admission_scope(c))return false;
 Doa3FileSaved s={0};file_snapshot(c,&s);if(s.S<88||s.S>UINT32_MAX-24)return false;
 for(unsigned i=0;i<2;i++){
  Doa3FileFlight f=file_flights[i]; /* numeric copy, never pointer across callbacks */
  if(!f.used||!f.submitted||f.closed||f.id<=file_call.completed_flight||f.cr3!=s.cr[3])continue;
  Doa3ReadyMemory m={0};bool ok=false;uint32_t handle;NonmotionFmvState fmv={0};
  if(ready_memory_init(&m,c,s.epoch)){
   fmv.verified=doa3_fmv_active_verified(doa3_ready_map_virtual,&m.tracker,&fmv.active);
   s.expected=(NonmotionCandidateExpected){f.asset,f.dest,f.expected_bytes,f.expected_offset};
   s.read_sp=f.sp;s.raw_id=f.asset_word;s.worker_item=f.worker_item;
   ok=fmv.verified&&!fmv.active&&file_frame(&m.tracker,s.S)&&file_sources_hash(&m.tracker)&&
    nmm_word(&m.tracker,0x4a10a8+f.slot*4,&handle)&&handle==f.U&&
    nonmotion_terminal_memory(&m.tracker,f.U,&s.expected,&fmv,s.S,&s.memory);
   if(ok){s.U=f.U;s.M=s.memory.candidate.chain.M;s.chain=s.memory.candidate.chain;s.flight=f.id;
    s.thread=s.memory.thread;s.limit=s.memory.limit;s.base=s.memory.base;
    ok=file_extra_memory(&m.tracker,&s.memory,s.U)&&file_bin_memory(&m.tracker,&s,&s.memory,true)&&nm_terminal_capture(doa3_ready_map_virtual,&m.tracker,&s.chain,&s.before)&&
       doa3_ready_map_virtual(&m.tracker,s.S-8,s.stack_old,8);
    for(unsigned j=0;ok&&j<8;j++)ok=doa3_ready_map_translate(&m.tracker,s.S-8+j,true,&s.stack_pa[j]);
   }
   ok=ok&&!m.tracker.failed;
  }
  ready_memory_close(&m);
  if(file_epoch!=s.epoch)return false;
  if(ok&&file_context(c,&s)&&!memcmp(X86_CPU(c)->env.regs,s.regs,sizeof(s.regs))&&
     file_flights[i].used&&!file_flights[i].closed&&file_flights[i].id==f.id&&file_flights[i].U==f.U){*out=s;return true;}
 }
 return false;
}
static bool file_entry_proof(CPUState*c,const Doa3FileSaved*local,enum Doa3FileContextMode mode)
{
 Doa3FileSaved s=*local;Doa3ReadyMemory m={0};NonmotionMemoryProof p;NmTerminalMetadata now;NonmotionFmvState fmv={0};bool ok=false;
 if(ready_memory_init(&m,c,s.epoch)){
  fmv.verified=doa3_fmv_active_verified(doa3_ready_map_virtual,&m.tracker,&fmv.active);
  ok=file_frame(&m.tracker,s.S)&&file_sources_hash(&m.tracker)&&
    nonmotion_terminal_memory(&m.tracker,s.U,&s.expected,&fmv,s.S,&p)&&file_extra_memory(&m.tracker,&p,s.U)&&file_bin_memory(&m.tracker,&s,&p,true)&&
    p.thread==s.thread&&p.base==s.base&&p.limit==s.limit&&p.count==s.memory.count&&
    nm_terminal_capture(doa3_ready_map_virtual,&m.tracker,&s.chain,&now)&&!memcmp(&now,&s.before,sizeof(now));
  for(unsigned i=0;ok&&i<p.count;i++){
   NonmotionMemorySegment*a=&p.segments[i],*b=&s.memory.segments[i];
   ok=a->pa==b->pa&&a->va==b->va&&a->bytes==b->bytes&&a->owner==b->owner&&a->write==b->write&&a->source==b->source;
  }
  ok=ok&&!m.tracker.failed;
 }
 ready_memory_close(&m);
 return ok&&file_alive(&s)&&file_context_mode(c,&s,mode);
}
static bool file_entry(CPUState*c,const Doa3FileSaved*s)
{return file_entry_proof(c,s,FILE_CONTEXT_STRICT);}
/* Return never trusts saved physical mappings as current. Require every
 * numeric segment identity again, and exclude all newly observed PT pages. */
static bool file_maps_match(Doa3ReadyMapTracker*t,const NonmotionMemoryProof*p)
{
 for(unsigned i=0;i<p->count;i++){
  const NonmotionMemorySegment*b=&p->segments[i];uint32_t pa;uintptr_t host;
  if(!doa3_ready_map_translate(t,b->va,b->write,&pa)||pa!=b->pa||!doa3_ready_map_resolve(t,pa,b->bytes,b->write,&host))return false;
 }
 for(unsigned i=0;i<p->count;i++)if(p->segments[i].write)for(unsigned j=0;j<t->count;j++)if(t->protected_pages[j].role==1&&doa3_ready_map_overlap(p->segments[i].pa,p->segments[i].bytes,t->protected_pages[j].physical,4096))return false;
 return !t->failed;
}
static bool file_return(CPUState*c,const Doa3FileSaved*local)
{
 Doa3FileSaved s=*local;Doa3ReadyMemory m={0};NonmotionReturnStack stack;NmTerminalMetadata now;NonmotionMemoryProof p=s.memory;bool ok=false;
 if(ready_memory_init(&m,c,s.epoch))ok=file_sources_hash(&m.tracker)&&file_frame(&m.tracker,s.S)&&
   nonmotion_return_stack(&m.tracker,&s.memory,s.S,&stack)&&file_maps_match(&m.tracker,&s.memory)&&
   nm_terminal_capture(doa3_ready_map_virtual,&m.tracker,&s.chain,&now)&&
   nm_terminal_post_matches(&s.before,&now,s.expected.bytes)&&file_bin_memory(&m.tracker,&s,&p,false)&&!m.tracker.failed;
 ready_memory_close(&m);return ok&&file_alive(&s)&&file_context_mode(c,&s,FILE_CONTEXT_POST_RETURN);
}
/* Result -1 abandoned: caller exits current TB, NEVER stops replacement VM.
 * Result0 live proof/transport failure: caller enters terminal stop.
 * Result1 all8 writes completed under same valid numeric receipt. */
static int file_stack_write_mode(CPUState*c,const Doa3FileSaved*local,const uint8_t bytes[8],enum Doa3FileContextMode mode)
{
 Doa3FileSaved s=*local;Doa3ReadyMemory m={0};NonmotionReturnStack stack;bool ok=false;uint32_t pa[8];
 if(ready_memory_init(&m,c,s.epoch)){
  ok=nonmotion_return_stack(&m.tracker,&s.memory,s.S,&stack)&&file_maps_match(&m.tracker,&s.memory);
  for(unsigned i=0;ok&&i<8;i++)ok=doa3_ready_map_translate(&m.tracker,s.S-8+i,true,&pa[i])&&pa[i]==s.stack_pa[i];
  ok=ok&&!m.tracker.failed&&file_context_mode(c,&s,mode);
 }
 /* Keep canonical MR ref for THIS synchronous write boundary only. Not stored. */
 if(!file_alive(&s)){ready_memory_close(&m);return -1;}
 if(!ok){ready_memory_close(&m);return 0;}
 for(unsigned i=0;i<8;i++){
  MemTxResult r=address_space_write(&address_space_memory,pa[i],MEMTXATTRS_UNSPECIFIED,bytes+i,1);
  /* A notified store may abandon/reset the token. Check BEFORE another byte
   * or a STOP/restoration path. Only local s is read after the callback. */
  if(!file_alive(&s)){ready_memory_close(&m);return -1;}
  if(r!=MEMTX_OK||!file_context_mode(c,&s,mode)){ready_memory_close(&m);return 0;}
 }
 ready_memory_close(&m);return file_alive(&s)?1:-1;
}
static int file_stack_write(CPUState*c,const Doa3FileSaved*s,const uint8_t bytes[8])
{return file_stack_write_mode(c,s,bytes,FILE_CONTEXT_STRICT);}
static int file_stack_install(CPUState*c,const Doa3FileSaved*s,const uint8_t bytes[8])
{return file_stack_write(c,s,bytes);}

static G_NORETURN void file_rf_preentry_decline(CPUState*c,const Doa3FileSaved*local)
{
 Doa3FileSaved s=*local;CPUX86State*e=&X86_CPU(c)->env;
 bool proof=file_entry_proof(c,&s,FILE_CONTEXT_RF_DECLINE);
 if(!file_alive(&s))file_abandoned_exit(c);
 if(!proof||!file_rf_decline_context(c,&s))file_bad(c);
 int result=file_stack_write_mode(c,&s,s.stack_old,FILE_CONTEXT_RF_DECLINE);
 if(!file_alive(&s)||result<0)file_abandoned_exit(c);
 if(!result||!file_rf_decline_context(c,&s))file_bad(c);
 uint32_t flags=(s.flags&~RF_MASK)|(cpu_compute_eflags(e)&RF_MASK);
 memcpy(e->regs,s.regs,sizeof(s.regs));cpu_load_eflags(e,flags,~0u);
 e->eip=0x169bd4-e->segs[R_CS].base;
 file_call.completed_flight=s.flight;file_call.phase=DOA3_FILE_CONSUMED;
 cpu_loop_exit_noexc(c);
}
static void file_hook(CPUState*c,uint64_t pc)
{
 if(pc!=0x169bd4&&pc!=0x16bb00)return;
 if(!file_cpu_owner(c))return;
 CPUX86State*e=&X86_CPU(c)->env;
 if(file_call.phase==DOA3_FILE_ENTRY||file_call.phase==DOA3_FILE_RUNNING){
  Doa3FileSaved s=file_call.saved; /* LOCAL copy before first potentially notified read */
  if(c!=s.cpu)return;
  Doa3ReadyMemory m={0};uint32_t thread=0;bool got=ready_memory_init(&m,c,file_epoch)&&nmm_word(&m.tracker,0x80035c04,&thread);
  ready_memory_close(&m);
  if(!file_alive(&s))file_abandoned_exit(c);
  if(!got||thread!=s.thread)return; /* unrelated guest thread: native flow */
  uint32_t wanted=file_call.phase==DOA3_FILE_ENTRY?s.S-8:s.S-4;
  if(e->regs[R_ESP]!=wanted)return; /* unrelated invocation, token retained */
  if((file_call.phase==DOA3_FILE_ENTRY&&pc!=0x16bb00)||(file_call.phase==DOA3_FILE_RUNNING&&pc!=0x169bd4))return;
  /* This exact CPU/thread/SP/marker is owned. Any bad token/proof is terminal. */
  uint8_t token_bytes[8]={0};unsigned count=file_call.phase==DOA3_FILE_ENTRY?8:4;
  bool read=file_read(c,wanted,token_bytes,count);
  uint32_t token[2]={doa3_ready_u32(token_bytes),doa3_ready_u32(token_bytes+4)};
  if(!file_alive(&s))file_abandoned_exit(c);
  if(!read||e->eip+e->segs[R_CS].base!=pc||(file_call.phase==DOA3_FILE_ENTRY?(token[0]!=0x169bd4||token[1]!=s.M):token[0]!=s.M))file_bad(c);
  if(file_call.phase==DOA3_FILE_ENTRY&&file_rf_decline_context(c,&s))file_rf_preentry_decline(c,&s);
  if(!file_context_mode(c,&s,file_call.phase==DOA3_FILE_RUNNING?FILE_CONTEXT_POST_RETURN:FILE_CONTEXT_STRICT))file_bad(c);
  if(file_call.phase==DOA3_FILE_ENTRY){
   if(cpu_compute_eflags(e)!=s.flags)file_bad(c);
   bool entry=file_entry(c,&s);
   if(!file_alive(&s))file_abandoned_exit(c);
   if(!entry){file_restore(c,&s);} /* no first callee instruction ran */
   file_call.phase=DOA3_FILE_RUNNING;return;
  }
  bool returned=file_return(c,&s);
  if(!file_alive(&s))file_abandoned_exit(c);
  if(!returned)file_bad(c);
  file_restore(c,&s);
 }
 if(file_call.phase==DOA3_FILE_BAD)file_bad(c); /* terminal until VM abandonment */
 if(pc!=0x169bd4)return;
 Doa3FileSaved s={0};if(!file_initial(c,&s)||s.flight<=file_call.completed_flight)return;
 if(!file_admission_scope(c)||e->eip+e->segs[R_CS].base!=pc||s.cpu!=c||s.epoch!=file_epoch||!s.flight||e->regs[R_ESP]!=s.S||s.regs[R_ESP]!=s.S||s.regs[R_EDI]||!file_context(c,&s))return;
 if(c->cflags_next_tb!=(uint32_t)-1||retro_atomic_load_acquire_int(&c->interrupt_request)||c->singlestep_enabled||(e->hflags&HF_INHIBIT_IRQ_MASK)||c->exception_index>=0)return;
 uint8_t a[8];stl_le_p(a,0x169bd4);stl_le_p(a+4,s.M);
 s.serial=++file_call.serial;file_call.saved=s;file_call.phase=DOA3_FILE_ENTRY;
 int result=file_stack_install(c,&s,a);
 if(!file_alive(&s)||result<0)file_abandoned_exit(c);
 if(!result||!file_context(c,&s))file_bad(c);
 e->regs[R_ESP]=s.S-8;e->eip=0x16bb00-e->segs[R_CS].base;cpu_loop_exit_noexc(c);
}

/* Receipts observe only the original read/close lifecycle. They own no guest
 * object, mapping or file handle and never dereference U after native close. */
static bool file_receipt_boundary(CPUState*c,uint64_t epoch,uint32_t pc,uint32_t sp,uint32_t cr3)
{return file_cpu_owner(c)&&file_epoch==epoch&&doa3_mm_context(&X86_CPU(c)->env)&&!protected.collect&&
 X86_CPU(c)->env.eip==pc&&X86_CPU(c)->env.regs[R_ESP]==sp&&X86_CPU(c)->env.cr[3]==cr3;}
static bool file_receipt_sources(CPUState*c,uint64_t epoch)
{
 Doa3ReadyMemory m={0};bool ok=ready_memory_init(&m,c,epoch)&&file_sources_hash(&m.tracker);
 ready_memory_close(&m);return ok&&file_epoch==epoch;
}
static bool file_receipt_tuple(CPUState*c,const Doa3FileFlight*f)
{uint32_t ret;return f->sp<=UINT32_MAX-16&&file_word(c,f->sp+12,&ret)&&ret==f->caller&&X86_CPU(c)->env.cr[3]==f->cr3;}
static bool file_receipt_asset(CPUState*c,uint64_t epoch,uint32_t S,uint32_t raw_id,uint32_t dest,uint32_t caller,uint32_t worker_item,const Doa3FileAsset**out)
{
 Doa3ReadyMemory m={0};const Doa3FileAsset*p=NULL;
 bool ok=ready_memory_init(&m,c,epoch);
 if(ok){
  const Doa3FileAsset*profile=doa3_file_asset(raw_id&65535u,caller);
  if(profile&&profile->kind==2){Doa3FileBinContext context={S,raw_id,dest,caller,worker_item};ok=doa3_file_bin_asset_bind(doa3_ready_map_virtual,&m.tracker,&context,&p);}
  else ok=doa3_file_asset_bind(doa3_ready_map_virtual,&m.tracker,S,raw_id,dest,caller,&p);
 }
 ready_memory_close(&m);if(!ok||file_epoch!=epoch)return false;*out=p;return true;
}
static void file_receipts(CPUState*c,uint32_t pc)
{
 if(pc!=0x7e720&&pc!=0x7e7c7&&pc!=0x7e88f&&pc!=0x7e8b5)return;
 if(!file_cpu_owner(c)||!doa3_fast_io||!doa3_mm_context(&X86_CPU(c)->env)||protected.collect)return;
 CPUX86State*e=&X86_CPU(c)->env;uint64_t epoch=file_epoch;uint32_t sp=e->regs[R_ESP],cr3=e->cr[3];
 if(pc==0x7e720){
  uint32_t w[4];uint8_t frame[16],mode,state;uint32_t phase,task;
  if(sp>UINT32_MAX-96||!file_read(c,sp,frame,sizeof(frame)))return;
  for(unsigned i=0;i<4;i++)w[i]=doa3_ready_u32(frame+i*4);
  if(w[0]!=0x8007f)return;
  uint32_t asset=w[1]&65535u;const Doa3FileAsset*profile=doa3_file_asset(asset,w[3]);if(!profile)return;
  uint32_t worker_item=e->regs[R_ESI];
  if(!file_receipt_asset(c,epoch,sp,w[1],w[2],w[3],worker_item,&profile)||!file_read(c,0x48a528,&mode,1)||mode!=3||
    !file_read(c,0x480b70,&state,1)||state!=1||!file_word(c,0x4a0474,&phase)||phase!=5||
    !file_word(c,0x5e5c4c,&task)||task!=17||!file_receipt_sources(c,epoch)||!DOA3_RETAIN_RUNTIME_SOURCES(c)||
    !file_receipt_boundary(c,epoch,pc,sp,cr3))return;
  unsigned slot=2;for(unsigned i=0;i<2;i++){
   if(file_flights[i].used&&file_flights[i].cr3==cr3&&file_flights[i].sp==sp)return;
   if(!file_flights[i].used)slot=i;
  }if(slot==2)return;
  file_flights[slot]=(Doa3FileFlight){.used=true,.id=++file_next_flight,.cr3=cr3,.sp=sp,.asset=asset,.asset_word=w[1],.dest=w[2],.caller=w[3],.slot=UINT32_MAX,
   .expected_offset=profile->offset,.expected_bytes=profile->bytes,.worker_item=worker_item};return;
 }
 unsigned found=2;
 for(unsigned i=0;i<2;i++){
  Doa3FileFlight f=file_flights[i];if(!f.used||f.cr3!=cr3)continue;
  if(pc==0x7e7c7){
   if(f.submitted||sp>UINT32_MAX-68||f.sp!=sp+68)continue;
  }else if(!f.submitted||sp!=f.sp+4||e->regs[R_ESI]!=0x4a10a8+f.slot*4)continue;
  if(found!=2)return;
  found=i;
 }if(found==2)return;
 Doa3FileFlight f=file_flights[found];uint32_t handle,ret;
 if(pc==0x7e7c7){
  uint32_t slot=e->regs[R_EBX];
  if(slot>=5||!file_receipt_tuple(c,&f)||!file_receipt_sources(c,epoch)||!file_word(c,0x4a10a8+slot*4,&handle)||
    !nmc_pool(handle,0xc07a40,0xc08dc0,0x138))return;
  for(unsigned i=0;i<2;i++)if(i!=found&&file_flights[i].used&&file_flights[i].submitted&&file_flights[i].U==handle)return;
  f.slot=slot;f.U=handle;f.submitted=true;
 }else if(pc==0x7e88f){
  if(f.closed||e->regs[R_EAX]!=3||!file_receipt_tuple(c,&f)||!file_word(c,e->regs[R_ESI],&handle)||handle!=f.U||!file_receipt_sources(c,epoch))return;
  f.closed=true;
 }else{
  if(!f.closed||(e->regs[R_EBX]&255)||!file_word(c,sp+8,&ret)||ret!=f.caller||!file_word(c,e->regs[R_ESI],&handle)||handle||!file_receipt_sources(c,epoch))return;
  f.used=false; /* U is already freed: no chain/object reads here. */
 }
 if(file_receipt_boundary(c,epoch,pc,sp,cr3)&&file_flights[found].id==f.id&&file_flights[found].used)file_flights[found]=f;
}
static void doa3_file_entry(CPUState*c,uint64_t pc)
{
 file_hook(c,pc);
 file_receipts(c,(uint32_t)pc);
}
bool xemu_doa3_fast_io_pending(void)
{return xemu_doa3_file_pending()||xemu_doa3_ready_motion_pending()||xemu_doa3_retain_pending()||xemu_doa3_motion_pending()||xemu_doa3_expansion_pending();}
