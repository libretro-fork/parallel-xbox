/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Reuse the independent transport adapters and original cache controls. */
#define main cache_parent_tests
#include "test-xd-tcg-cache-invalidation.c"
#undef main
#define HF_PE_MASK 1u
#define HF_CS32_MASK 2u
#define HF_SS32_MASK 4u
#define HF_ADDSEG_MASK 8u
#define HF_CPL_MASK 0x30u
#define HF_INHIBIT_IRQ_MASK 0x40u
#define HF_SMM_MASK 0x80u
#define HF_LMA_MASK 0x100u
#define HF_CS64_MASK 0x200u
#define HF_IOBPT_MASK 0x400u
#define TF_MASK 0x800u
#define RF_MASK 0x1000u
#define VM_MASK 0x2000u
#define AC_MASK 0x4000u
#define CF_XD_OFF 0x100000u
#define CF_NO_GOTO_TB 0x200000u
#define CF_NO_GOTO_PTR 0x400000u
#define CF_SINGLE_STEP 0x800000u
#define CF_MEMI_ONLY 0x1000000u
#define CF_NOIRQ 0x2000000u
#define CF_BP_PAGE 0x4000000u
#define XD_LEAVE_EVERY 2000
#define QTAILQ_EMPTY(p) (!*(p))
#ifndef MIN
#define MIN(a,b) ((a)<(b)?(a):(b))
#endif
typedef struct CPUState {
 struct {unsigned xd_fp_left,xd_fp_live,can_do_io;} neg;
 uint32_t tcg_cflags,cflags_next_tb,breakpoints,mmu,eip;
 uint64_t budget;
} CPUState;
typedef CPUState CPUArchState;
typedef CPUState CPUX86State;
typedef struct TCGTBCPUState {vaddr pc;uint32_t flags,cflags;uint64_t cs_base;} TCGTBCPUState;
struct tb_desc {TCGTBCPUState s;CPUX86State *env;const void *host_pc;};
static TCGTBCPUState query;
static CPUState cpu;
static bool xemu_cpu_boost;
static bool xemu_doa3_retain_hooks;
/* Native owner state is adapted; the hook predicates below are actual source. */
static bool ngb_fixture_live,ngb_mm_empty_installed;
static uint32_t xemu_ngb_mm_init_entry;
static bool ngb_ram_live_layout(void){return ngb_fixture_live;}
static uint32_t forced_cflags;
static TranslationBlock *found;
static int xd_mmu_idx;
static vaddr xemu_doa3_mm_init_entry,xemu_xbe_runtime_entry,xemu_xbe_runtime_entry2;
static uint32_t io_pc;
static unsigned counted,hash_reads;
static uint64_t clock_now;
static const char epilogue_byte;
static const void *tcg_code_gen_epilogue=&epilogue_byte;
#define env_cpu(e) (e)
static int cpu_mmu_index(CPUState *c,bool f){(void)f;return c->mmu;}
static bool tb_io_insn_known(uint32_t pc){return io_pc && pc==io_pc;}
static uint64_t xd_clock(CPUState*c){(void)c;return clock_now;}
static uint32_t ldl_le_p(const void*p){uint32_t v;memcpy(&v,p,4);return v;}
static uint64_t ldq_le_p(const void*p){uint64_t v;memcpy(&v,p,8);return v;}
static void stl_le_p(void*p,uint32_t v){memcpy(p,&v,4);}
static void stq_le_p(void*p,uint64_t v){memcpy(p,&v,8);}
static TCGTBCPUState xemu_get_tb_cpu_state(CPUState*c){(void)c;return query;}
static TCGTBCPUState x86_tb_cpu_state(CPUState*c){(void)c;return query;}
static uint32_t curr_cflags(CPUState*c){return c->tcg_cflags|forced_cflags;}
static uint32_t xemu_lookup_cflags(CPUState*c){(void)c;return query.cflags;}
static bool check_for_breakpoints(CPUState*c,vaddr pc,uint32_t*cf){(void)c;(void)pc;(void)cf;return false;}
static bool breakpoint_near(CPUState*c,vaddr pc){(void)pc;return c->breakpoints;}
static void cpu_loop_exit(CPUState*c){(void)c;assert(0);}
static TranslationBlock *tb_lookup(CPUState*c,TCGTBCPUState s){(void)c;(void)s;return found;}
static void xd_lookup_count(int tcg,int cached){(void)tcg;(void)cached;counted++;}
static void xd_ret_cache_put(uint64_t gen,vaddr pc,uint32_t flags,const TranslationBlock*t){(void)gen;(void)pc;(void)flags;(void)t;assert(0);}
static bool tb_lookup_cmp(const void*p,const void*d){(void)p;(void)d;return true;}
static uint64_t tb_code_hash_func_host(CPUState*c,vaddr pc,unsigned size,const void*h){(void)c;(void)pc;(void)size;(void)h;hash_reads++;return 9;}
/* RECOVERY */
static TranslationBlock source,target;
static uint8_t source_code[64],target_code[64];
static void prepare(uint32_t pc) {
 reset();memset(xd_sites,0,sizeof(xd_sites));memset(&cpu,0,sizeof(cpu));
 cpu.tcg_cflags=0x100;cpu.cflags_next_tb=(uint32_t)-1;cpu.neg.xd_fp_left=1;cpu.budget=123456;
 query=(TCGTBCPUState){pc,7,cpu.tcg_cflags,0};
 source=(TranslationBlock){.xd_entry=1,.tc={source_code,64}};
 target=(TranslationBlock){.pc=pc,.page0=0x380000,.flags=xd_ret_flags[0],.tc={target_code,64},.ihash=9};
 memset(source_code,0,64);stl_le_p(source_code+60,0x76540);
 stl_le_p(source_code+40,64);found=&target;counted=hash_reads=clock_now=0;io_pc=0;
 xemu_doa3_mm_init_entry=xemu_xbe_runtime_entry=xemu_xbe_runtime_entry2=0;
 xd_mmu_idx=0;forced_cflags=0;xemu_cpu_boost=false;xemu_doa3_retain_hooks=false;
 ngb_fixture_live=ngb_mm_empty_installed=false;xemu_ngb_mm_init_entry=0;
 xd_site_hit(pc,XD_SITE_LEFT,clock_now);
}
/* A TCG block of 32 bytes whose instruction at +8 met a trapping page. */
static void page_site(uint32_t pc) {
 for(unsigned i=0;i<2;i++)assert(!xd_site_hit(pc,XD_SITE_PAGE,clock_now));
 assert(xd_site_hit(pc,XD_SITE_PAGE,clock_now));
}
static void page_prepare(uint32_t pc) {
 prepare(pc);xd_sites[xd_site_slot(pc)].n=0;xd_sites[xd_site_slot(pc)].reasons=0;
 memset(xd_site_pages,0,sizeof(xd_site_pages));xd_stopped_page=false;
 target.size=32;page_site(pc+8);
 assert(xd_site_stop(NULL,pc+8) && xd_stopped_page);
 assert(!xd_site_stop(NULL,pc) && !xd_stopped_page);
 target.xd_fp=1;
}
static bool recover(void){return xd_recover_fp_site(&cpu,&source,&target,query.pc,query.flags,query.cs_base,query.cflags);}
static bool reuse(TranslationBlock*t){return xd_reuse_allowed(&cpu,t,query.pc,query.flags,query.cs_base,query.cflags);}
int main(void) {
 cache_parent_tests();unsigned cases=0;
 const uint32_t ngb_pcs[]={0x32b385,0x32a14c,0x32a152,0x16c4f0,0x16c60e,0x16f9b4,
   0x32a122,0x32a123,0x32a165,0x32a166,0x16c5ef,0x16c5f0,0x16c61f,0x16c620,0x16efff,0x16f000,0x16ffff,0x170000,
   0x18ea0a,0x18ea0b,0x18ea0f,0x18ea10,0x18ea11,0x18ea1d,0x18ea1e};
 for(unsigned live=0;live<2;live++)for(unsigned empty=0;empty<2;empty++)for(unsigned i=0;i<sizeof(ngb_pcs)/sizeof(ngb_pcs[0]);i++) {
  uint32_t pc=ngb_pcs[i];prepare(pc);ngb_fixture_live=live;ngb_mm_empty_installed=empty;
  bool covered=i<6||(pc>=0x18ea0b&&pc<0x18ea1e)||(pc>=0x32a123&&pc<0x32a166)||(pc>=0x16c5f0&&pc<0x16c620)||(pc>=0x16f000&&pc<0x170000);
  assert(recover()==!(live&&!empty&&covered));cases++;
 }
 prepare(0x123800);xemu_ngb_mm_init_entry=query.pc;assert(!recover());cases++;

 const uint32_t retained_hooks[]={0x7e720,0x7e7aa,0x7e030};
 for(unsigned i=0;i<sizeof(retained_hooks)/sizeof(retained_hooks[0]);i++) {
  for(unsigned enabled=0;enabled<2;enabled++) {
   for(unsigned nearby=0;nearby<2;nearby++) {
    prepare(retained_hooks[i]+nearby);xemu_doa3_retain_hooks=enabled;
    unsigned before=removes;
    bool allowed=(!enabled||nearby)&&!xemu_doa3_file_pc(retained_hooks[i]+nearby);
    assert(recover()==allowed);
    assert(removes==before+allowed);cases++;
   }
  }
 }
 for(uint32_t pc=0x123400;pc<0x123420;pc++) {
  prepare(pc);xd_tcg_cache_put(XD_TCG_W(0),pc,xd_ret_flags[0],&target);
  uint64_t generation=XD_TCG_W(0),budget=cpu.budget;
  assert(second_hit(pc,0));
  assert(xd_lookup_tb_ptr(&cpu,&source)==tcg_code_gen_epilogue);
  assert(target.cflags&CF_INVALID);assert(!counted && inserts==0);
  assert(!second_hit(pc,0) && generation!=(uint64_t)XD_TCG_W(0));
  assert(cpu.budget==budget && cpu.cflags_next_tb==(uint32_t)-1);
  assert(!xd_site_stop(NULL,pc) && xd_site_fp_affinity(pc));
  target.cflags=CF_INVALID|CF_PCREL;target.pc=0;
  struct tb_desc d={.s=query,.env=&cpu};
  assert(!inv_tb_lookup_cmp(&target,&d) && !hash_reads);
  target.xd_entry=1;assert(inv_tb_lookup_cmp(&target,&d));target.xd_entry=0;
  /* Clearing advisory state prevents a retry loop, even if a different
   * live TCG variant remains. It may still execute; that is an efficacy
   * limitation, never a dangling-pointer return. */
  target.cflags=0;assert(!recover());assert(!xd_site_hit(pc,XD_SITE_FAULT,clock_now));
  assert(reuse(&target));assert(!recover());cases++;
  for(unsigned reason=XD_SITE_BAIL;reason<=XD_SITE_IO;reason<<=1) {
   prepare(pc);assert(xd_site_hit(pc,reason,clock_now));assert(!recover());
   assert(!(target.cflags&CF_INVALID));cases++;
   prepare(pc);xd_sites[xd_site_slot(pc)].n=0;xd_sites[xd_site_slot(pc)].reasons=0;
   xd_site_hit(pc,reason,clock_now);xd_site_hit(pc,XD_SITE_LEFT,clock_now);
   assert(!recover());assert((xd_sites[xd_site_slot(pc)].reasons&reason)!=0);cases++;
  }
  prepare(pc);assert(recover());source.xd_fp=0;cpu.neg.xd_fp_left=0;
  stl_le_p(source_code+60,pc);source.pc=pc;clock_now=10;
  for(unsigned j=0;j<4;j++)xd_left(&cpu,&source,XD_LEFT_COMPUTED);
  assert(source.xd_fp && !xd_site_stop(NULL,pc));
  /* Fault thresholds remain effective despite the recovered affinity. */
  assert(!xd_site_hit(pc,XD_SITE_BAIL,clock_now));assert(!xd_site_hit(pc,XD_SITE_BAIL,clock_now));
  assert(xd_site_hit(pc,XD_SITE_BAIL,clock_now));assert(xd_site_stop(NULL,pc));
  target.cflags=0;cpu.neg.xd_fp_left=1;assert(!recover());cases++;
  prepare(pc);assert(recover());uint32_t collision=pc^(1u<<16)^1u;
  assert(xd_site_slot(collision)==xd_site_slot(pc));
  xd_site_hit(pc,XD_SITE_BAIL,clock_now);
  xd_site_hit(collision,XD_SITE_FAULT,clock_now);assert(!xd_site_fp_affinity(pc));
  assert(!xd_sites[xd_site_slot(pc)].fp_affinity);cases++;
  assert(xd_sites[xd_site_slot(pc)].reasons==XD_SITE_FAULT && xd_sites[xd_site_slot(pc)].n==1);
 }
 prepare(0x56780);assert(!xd_recover_fp_site(&cpu,NULL,&target,query.pc,query.flags,0,query.cflags));
 assert(!xd_recover_fp_site(&cpu,&source,NULL,query.pc,query.flags,0,query.cflags));
 prepare(0x56780);xd_sites[xd_site_slot(query.pc)].reasons|=0x80;assert(!recover());
 /* The fixed callback borrows only its exact live link, after spill. Native
  * patch/unlink continuation execution is covered by fixed-callback.c. */
 for(unsigned slot=0;slot<2;slot++)for(unsigned relative=0;relative<2;relative++)
 for(unsigned any=0;any<2;any++) {
  prepare(0x56780);query.cflags=cpu.tcg_cflags=relative?CF_PCREL:0x100;
  target.cflags=query.cflags;target.pc=relative?0:query.pc;
  target.flags=query.flags|(any?XEMU_TB_CF_ANY:0);target.cs_base=0;xemu_cpu_boost=any;
  source.jmp_dest[slot]=(uintptr_t)&target;
  uint64_t before=cpu.budget;
  xd_left(&cpu,&source,slot);
  assert(target.cflags&CF_INVALID);assert(cpu.budget==before && cpu.neg.xd_fp_left==1);
  assert(xd_site_fp_affinity(query.pc) && !xd_site_stop(NULL,query.pc));cases++;
 }
 for(unsigned control=0;control<22;control++) {
  prepare(0x56780);target.cflags=query.cflags;target.flags=query.flags;
  source.jmp_dest[0]=(uintptr_t)&target;
  unsigned slot=0;
  switch(control) {
   case 0:source.jmp_dest[0]=0;break;case 1:source.jmp_dest[0]=1;break;
   case 2:source.jmp_dest[0]=(uintptr_t)&target|1;break;
   case 3:slot=XD_LEFT_COMPUTED;break;case 4:slot=99;break;
   case 5:source.cflags=CF_INVALID;break;case 6:source.xd_entry=0;break;
   case 7:target.cflags|=CF_INVALID;break;case 8:target.xd_entry=1;break;
   case 9:cpu.neg.xd_fp_left=0;break;case 10:cpu.neg.xd_fp_live=1;break;
   case 11:cpu.cflags_next_tb=CF_NOIRQ|1;break;
   case 12:cpu.breakpoints=1;break;case 13:forced_cflags=CF_NO_GOTO_TB;break;
   case 14:xd_site_hit(query.pc,XD_SITE_FAULT,clock_now);break;
   case 15:io_pc=query.pc;break;
   case 16:target.cflags^=1;break;case 17:target.cs_base=1;break;
   case 18:target.flags^=HF_LMA_MASK;break;
   case 19:target.pc++;break;
   case 20:target.flags|=XEMU_TB_CF_ANY;break;
   case 21:xd_site_hit(query.pc^(1u<<16)^1u,XD_SITE_FAULT,clock_now);break;
  }
  unsigned before=removes;uint64_t budget=cpu.budget;
  assert(!xd_recover_fp_link(&cpu,&source,slot));
  assert(removes==before && cpu.budget==budget);cases++;
 }
 for(unsigned control=0;control<31;control++) {
  prepare(0x56780);switch(control) {
   case 0:cpu.neg.xd_fp_left=0;break;case 1:cpu.neg.xd_fp_live=1;break;
   case 2:source.xd_entry=0;break;case 3:source.cflags=CF_INVALID;break;
   case 4:target.xd_entry=1;break;case 5:target.cflags=CF_INVALID;break;
   case 6:io_pc=query.pc;break;case 7:xd_sites[xd_site_slot(query.pc)].reasons=0;break;
   case 8:query.pc+=1;break;case 9:query.pc=UINT64_C(0x100000000);break;
   case 10:cpu.cflags_next_tb=CF_XD_OFF|1;break;case 11:cpu.breakpoints=1;break;
   case 12:query.cs_base=1;break;case 13:cpu.mmu=1;break;
   case 14:xd_active=0;break;case 15:query.flags=0;break;
   case 16:query.flags|=HF_INHIBIT_IRQ_MASK;break;
   case 17:query.flags|=TF_MASK;break;case 18:query.flags|=RF_MASK;break;
   case 19:query.flags|=HF_SMM_MASK;break;
   case 20:query.cflags|=CF_XD_OFF;cpu.tcg_cflags=query.cflags;break;
   case 21:query.cflags|=CF_NO_GOTO_TB;cpu.tcg_cflags=query.cflags;break;
   case 22:query.cflags|=CF_NO_GOTO_PTR;cpu.tcg_cflags=query.cflags;break;
   case 23:query.cflags|=CF_NOIRQ;cpu.tcg_cflags=query.cflags;break;
   case 24:query.cflags|=CF_MEMI_ONLY;cpu.tcg_cflags=query.cflags;break;
   case 25:query.cflags|=CF_SINGLE_STEP;cpu.tcg_cflags=query.cflags;break;
   case 26:query.cflags|=CF_BP_PAGE;cpu.tcg_cflags=query.cflags;break;
   case 27:xemu_doa3_mm_init_entry=query.pc;break;
   case 28:xemu_xbe_runtime_entry=query.pc;break;
   case 29:xemu_xbe_runtime_entry2=query.pc;break;
   case 30:query.cflags^=1;break;
  }
  unsigned slot=xd_site_slot(0x56780);uint8_t before[8];memcpy(before,&xd_sites[slot],8);
  assert(!recover());assert(!memcmp(before,&xd_sites[slot],8));assert(!removes);
  if(control>=10){xd_sites[slot].fp_affinity=1;xd_sites[slot].n=0;xd_sites[slot].reasons=0;assert(reuse(&target));}
  cases++;
 }
 /* A page that trapped: TCG's for a while, then tried again, the while
  * twice as long each time; with floating-point state or without. */
 const uint64_t wait=(uint64_t)XD_PAGE_WAIT<<XD_PAGE_SHIFT;
 for(unsigned fp=0;fp<2;fp++) {
  page_prepare(0x56780);cpu.neg.xd_fp_left=fp;
  uint64_t start=0;
  for(unsigned turn=0;turn<6;turn++) {
   clock_now=start+(wait<<turn)-1;assert(!recover() && !(target.cflags&CF_INVALID));
   assert(xd_site_stop(NULL,0x56788));
   clock_now++;assert(recover() && (target.cflags&CF_INVALID));
   assert(!xd_site_stop(NULL,0x56788) && !xd_stopped_page);
   target.cflags=0;start=clock_now;page_site(0x56788);cases++;
  }
  /* another instruction in the slot starts anew */
  uint32_t other=0x56788^(1u<<16)^1u;
  page_site(other);page_site(0x56788);
  clock_now+=wait;assert(recover());cases++;
 }
 /* every such instruction of the block, and none that is TCG's for more */
 page_prepare(0x56780);clock_now=wait/2;page_site(0x56790);
 clock_now=wait;assert(!recover());clock_now=wait+wait/2;assert(recover());
 assert(!xd_site_stop(NULL,0x56788) && !xd_site_stop(NULL,0x56790));cases++;
 page_prepare(0x56780);clock_now=wait;target.xd_fp=0;assert(!recover());cases++;
 page_prepare(0x56780);clock_now=wait;cpu.neg.xd_fp_live=1;assert(!recover());cases++;
 page_prepare(0x56780);clock_now=wait;io_pc=0x56788;
 assert(xd_site_stop(NULL,0x56788) && !xd_stopped_page);assert(!recover());cases++;
 for(unsigned reason=XD_SITE_BAIL;reason<=XD_SITE_IO;reason<<=1) {
  page_prepare(0x56780);xd_site_hit(0x56788,reason,clock_now);clock_now=wait;
  assert(xd_site_stop(NULL,0x56788) && !xd_stopped_page);
  assert(!recover() && xd_site_stop(NULL,0x56788));cases++;
 }
 page_prepare(0x56780);xd_site_hit(0x56788,XD_SITE_LEFT,clock_now);clock_now=wait;assert(recover());cases++;
 /* a fixed exit without floating-point state: the target goes, the source stays */
 page_prepare(0x56780);cpu.neg.xd_fp_left=0;target.cflags=query.cflags;target.flags=query.flags;
 source.jmp_dest[0]=(uintptr_t)&target;clock_now=wait;stq_le_p(source_code+44,wait);
 xd_left(&cpu,&source,0);
 assert((target.cflags&CF_INVALID) && !(source.cflags&CF_INVALID) && !source.xd_fp);
 assert(!xd_site_stop(NULL,0x76540));cases++;
 printf("Learner recovery: %u policy/owner/context sequences PASS\n",cases);
 return 0;
}
