/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <stdbool.h>
#include <stdint.h>
#include <assert.h>
#include <stdio.h>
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
static uint32_t xemu_doa3_mm_init_entry,xemu_xbe_runtime_entry,xemu_xbe_runtime_entry2;
static int xd_mmu_idx=3,live_mmu=3;
static int cpu_mmu_index(CPUState*c,bool data){(void)c;(void)data;return live_mmu;}
#include "retained-hook-policies.inc"
static unsigned checks;
static void check(CPUState*c,uint64_t pc,bool want)
{
 XDBlock b;
 assert(xd_site_context(c,pc,7,0,0)==want);
 assert(xd_block_prepare_admission(c,NULL,pc,7,0,0,1,(void*)1,1,&b)==want);
 checks+=2;
}
int main(void)
{
 CPUState c={.cflags_next_tb=UINT32_MAX};
 static const uint32_t hooks[]={0x7e720,0x7e7aa,0x7e030};
 for(unsigned pass=0;pass<4;pass++){
  xemu_doa3_retain_hooks=pass&1;
  for(unsigned i=0;i<3;i++){
   check(&c,hooks[i],!xemu_doa3_retain_hooks);
   check(&c,hooks[i]-1,true);check(&c,hooks[i]+1,true);
  }
  check(&c,0x123456,true);check(&c,0x7e860,true);
 }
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
