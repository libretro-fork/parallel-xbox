/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <stdbool.h>
#include <stdint.h>
#include <assert.h>
#include <stdio.h>
#include <stddef.h>
enum {HF_PE_MASK=1,HF_CS32_MASK=2,HF_SS32_MASK=4,
 HF_ADDSEG_MASK=8,HF_CPL_MASK=16,HF_INHIBIT_IRQ_MASK=32,
 HF_SMM_MASK=64,HF_LMA_MASK=128,HF_CS64_MASK=256,
 HF_IOBPT_MASK=512,TF_MASK=1024,RF_MASK=2048,VM_MASK=4096,AC_MASK=8192};
enum {CF_XD_OFF=1,CF_NO_GOTO_TB=2,CF_NO_GOTO_PTR=4,CF_SINGLE_STEP=8,
 CF_MEMI_ONLY=16,CF_NOIRQ=32,CF_BP_PAGE=64};
typedef uint64_t vaddr;
typedef int64_t tb_page_addr_t;
typedef struct {uint32_t tcg_cflags,cflags_next_tb;bool breakpoints;} CPUState;
typedef struct {int unused;} TranslationBlock;
typedef struct {int unused;} XDBlock;
#define QTAILQ_EMPTY(p) (!*(p))
static bool xd_active=true,xemu_doa3_retain_hooks;
/* Actual predicates consume explicit host-owner adapters in this fixture. */
static bool ngb_fixture_live,ngb_mm_empty_installed;
static uint32_t xemu_ngb_mm_init_entry;
static bool ngb_ram_live_layout(void){return ngb_fixture_live;}
static uint32_t xemu_doa3_mm_init_entry,xemu_xbe_runtime_entry,xemu_xbe_runtime_entry2;
static int xd_mmu_idx=3,live_mmu=3;
static int cpu_mmu_index(CPUState*c,bool data){(void)c;(void)data;return live_mmu;}
#define XD_SITES 65536
#define XD_SITE_TCG 255
enum {XD_SITE_LEFT=1,XD_SITE_PAGE=16};
static struct {uint32_t pc;unsigned char n,reasons;}xd_sites[XD_SITES];
static bool xd_stopped_page;
static bool tb_io_insn_known(uint32_t pc){(void)pc;return false;}
enum {DISAS_NEXT=0,DISAS_TOO_MANY=1};
static unsigned helper_count;
/* Translation fixture models EIP publication ordering, not generated CPU code. */
typedef struct {uint64_t pc_first;} TestDisasBase;
typedef struct {TestDisasBase base;} DisasContext;
#define container_of(p,t,m) ((t *)((char *)(p)-offsetof(t,m)))
static unsigned eip_update_count;
static void gen_update_eip_cur(DisasContext *s)
{assert(s->base.pc_first==0x18ea10);assert(eip_update_count==0);eip_update_count++;}
static void gen_helper_xemu_xbe_runtime(void*env,uint64_t pc)
{(void)env;if(pc==0x18ea10)assert(eip_update_count==1);helper_count++;}
#define tcg_env NULL
#define tcg_constant_tl(pc) (pc)
#include "retained-hook-policies.inc"
static unsigned checks;
static void check(CPUState*c,uint64_t pc,bool want)
{
 XDBlock b;
 assert(xd_site_context(c,pc,7,0,0)==want);
 assert(xd_block_prepare_admission(c,NULL,pc,7,0,0,1,(void*)1,1,&b)==want);
 assert(!!xd_site_stop(NULL,(unsigned)pc)==xemu_doa3_file_pc(pc));
 checks+=3;
}
int main(void)
{
 CPUState c={.cflags_next_tb=UINT32_MAX};
 static const uint32_t hooks[]={0x7e720,0x7e7aa,0x7e030};
 for(unsigned pass=0;pass<4;pass++){
  xemu_doa3_retain_hooks=pass&1;
  for(unsigned i=0;i<3;i++){
   check(&c,hooks[i],!xemu_doa3_retain_hooks&&!xemu_doa3_file_pc(hooks[i]));
   check(&c,hooks[i]-1,true);check(&c,hooks[i]+1,true);
  }
  check(&c,0x123456,true);check(&c,0x7e860,true);
 }
 static const uint32_t file_hooks[]={0x7e720,0x7e7c7,0x7e88f,0x7e8b5,0x169bd4,0x16bb00};
 for(unsigned enabled=0;enabled<2;enabled++){
  xemu_doa3_retain_hooks=enabled;
  for(unsigned i=0;i<6;i++){
   check(&c,file_hooks[i],false);check(&c,file_hooks[i]-1,true);check(&c,file_hooks[i]+1,true);
   helper_count=0;actual_tb_start(file_hooks[i]);assert(helper_count==1);
   assert(actual_split(file_hooks[i],DISAS_NEXT)==DISAS_TOO_MANY);
   helper_count=0;actual_tb_start(file_hooks[i]+1);assert(!helper_count);
   assert(actual_split(file_hooks[i]+1,DISAS_NEXT)==DISAS_NEXT);
  }
  for(unsigned i=1;i<3;i++){helper_count=0;actual_tb_start(hooks[i]);assert(helper_count==enabled);}
 }

 static const uint32_t ngb_hooks[]={0x32b385,0x32a14c,0x32a152,0x16c4f0,0x16c60e,0x16f9b4,0x18ea10};
 for(unsigned live=0;live<2;live++)for(unsigned empty=0;empty<2;empty++) {
  ngb_fixture_live=live;ngb_mm_empty_installed=empty;
  static const uint32_t range_pcs[]={0x32a122,0x32a123,0x32a165,0x32a166,0x16c5ef,0x16c5f0,0x16c61f,0x16c620,0x16efff,0x16f000,0x16ffff,0x170000};
  for(unsigned i=0;i<sizeof(range_pcs)/sizeof(range_pcs[0]);i++) {
   uint32_t pc=range_pcs[i];bool covered=(pc>=0x32a123&&pc<0x32a166)||(pc>=0x16c5f0&&pc<0x16c620)||(pc>=0x16f000&&pc<0x170000);
   check(&c,pc,!(live&&!empty&&covered));
   helper_count=0;actual_tb_start(pc);assert(!helper_count);
   assert(actual_split(pc,DISAS_NEXT)==DISAS_NEXT);
  }
  static const uint32_t common_range[]={0x18ea0a,0x18ea0b,0x18ea0f,0x18ea11,0x18ea1d,0x18ea1e};
  for(unsigned i=0;i<sizeof(common_range)/sizeof(common_range[0]);i++) {
   uint32_t pc=common_range[i];
   check(&c,pc,!(live&&!empty&&pc>=0x18ea0b&&pc<0x18ea1e));
   actual_tb_start(pc);assert(eip_update_count==0);
  }
  for(unsigned i=0;i<sizeof(ngb_hooks)/sizeof(ngb_hooks[0]);i++) {
   check(&c,ngb_hooks[i],!(live&&!empty));helper_count=0;actual_tb_start(ngb_hooks[i]);assert(helper_count==(live&&!empty));
   assert(actual_split(ngb_hooks[i],DISAS_NEXT)==(live&&!empty?DISAS_TOO_MANY:DISAS_NEXT));
   assert(actual_split(ngb_hooks[i],7)==7);
   assert(eip_update_count==(live&&!empty&&ngb_hooks[i]==0x18ea10));
  }
 }
 ngb_fixture_live=false;ngb_mm_empty_installed=true;xemu_ngb_mm_init_entry=0x123800;
 check(&c,0x123800,false);helper_count=0;actual_tb_start(0x123800);assert(helper_count==1);
 assert(actual_split(0x123800,DISAS_NEXT)==DISAS_TOO_MANY);
 xemu_ngb_mm_init_entry=0;ngb_mm_empty_installed=false;
 xemu_doa3_retain_hooks=true;
 for(unsigned i=0;i<3;i++){
  xemu_doa3_mm_init_entry=i==0?0x123400:0;
  xemu_xbe_runtime_entry=i==1?0x123400:0;
  xemu_xbe_runtime_entry2=i==2?0x123400:0;
  check(&c,0x123400,false);
 }
 xemu_doa3_mm_init_entry=xemu_xbe_runtime_entry=xemu_xbe_runtime_entry2=0;
 XDBlock b;
 for(unsigned bit=3;bit<14;bit++){
  assert(!xd_site_context(&c,0x123400,7|(1u<<bit),0,0));
  assert(!xd_block_prepare_admission(&c,NULL,0x123400,7|(1u<<bit),0,0,1,(void*)1,1,&b));
 }
 for(unsigned bit=0;bit<7;bit++)assert(!xd_block_prepare_admission(&c,NULL,0x123400,7,0,1u<<bit,1,(void*)1,1,&b));
 for(unsigned bit=0;bit<3;bit++)assert(!xd_block_prepare_admission(&c,NULL,0x123400,7&~(1u<<bit),0,0,1,(void*)1,1,&b));
 assert(!xd_block_prepare_admission(&c,NULL,0x123400,7,1,0,1,(void*)1,1,&b));
 assert(!xd_block_prepare_admission(&c,NULL,0x123400,7,0,0,-1,(void*)1,1,&b));
 assert(!xd_block_prepare_admission(&c,NULL,0x123400,7,0,0,1,NULL,1,&b));
 xd_active=false;assert(!xd_site_context(&c,0x123400,7,0,0));xd_active=true;
 c.breakpoints=true;assert(!xd_site_context(&c,0x123400,7,0,0));c.breakpoints=false;
 live_mmu++;assert(!xd_site_context(&c,0x123400,7,0,0));live_mmu--;
 c.cflags_next_tb=0;assert(!xd_site_context(&c,0x123400,7,0,0));
 printf("Actual Direct admission/recovery retained-hook gates: %u exact/on/off/neighbor checks plus existing controls PASS\n",checks);
}
