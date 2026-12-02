/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "hw/xbox/mcpx/apu/dsp/dsp.h"
#include "hw/xbox/mcpx/apu/dsp/dsp_dma_regs.h"
#define MIN(a,b) ((a)<(b)?(a):(b))
#define INTERRUPT_DMA_EOL (1 << 7)
static unsigned checks, walks, resets;
#define CHECK(x) do { if (!(x)) { fprintf(stderr,"DMA control line %u: %s\n",__LINE__,#x); exit(1); } checks++; } while(0)
/* PRODUCTION DMA */
void dsp_set_halt_requested(DSPState *dsp, bool idle)
{ (void)dsp; (void)idle; }
/* PRODUCTION PERIPHERALS */
/* PRODUCTION RESET */
static DSPState dsp;
static uint32_t memory[128];
static uint8_t host[32];
static uint32_t read_word(void *opaque,int space,uint32_t addr)
{ CHECK(opaque==&dsp && space==0 && addr<128);return memory[addr]; }
static void write_word(void *opaque,int space,uint32_t addr,uint32_t v)
{ CHECK(opaque==&dsp && space==0 && addr<128);memory[addr]=v; }
static uint32_t *borrow(void *opaque,int space,uint32_t addr,uint32_t n,bool write)
{ (void)write;CHECK(opaque==&dsp && space==0 && addr<128 && n<=128-addr);return memory+addr; }
static void walk(void *opaque,uint32_t addr,size_t len,bool dir,dsp_dma_run_func fn,void *user)
{
 (void)dir;CHECK(opaque==&dsp && addr<=sizeof(host) && len<=sizeof(host)-addr);
 walks++;
 while(len) { size_t n=MIN(len,4);fn(user,host+addr,n);addr+=n;len-=n; }
}
static void backend_reset(DSPState *s)
{ CHECK(s==&dsp && s->dma.control==0 && s->dma.dma_read_count==0);resets++; }
static const DSPOps ops={.reset=backend_reset};
static void init(bool output)
{
 memset(&dsp,0,sizeof(dsp));memset(memory,0,sizeof(memory));memset(host,0,sizeof(host));walks=0;
 dsp.ops=&ops;dsp.interrupts=5;
 dsp.dma=(DSPDMAState){.mem_opaque=&dsp,.mem_read=read_word,.mem_write=write_word,
  .mem_ptr=borrow,.rw_opaque=&dsp,.scratch_walk=walk};
 memory[16]=NODE_POINTER_EOL;memory[17]=(6<<10)|(15<<5)|(output?NODE_CONTROL_DIRECTION:0);
 memory[18]=2;memory[19]=64;memory[64]=0x123456;memory[65]=0xabcdef;
 write_peripheral(&dsp,0xffffd4,16);
}
static void start(void) { write_peripheral(&dsp,0xffffd6,1); }
static uint32_t control(void) { return read_peripheral(&dsp,0xffffd6); }
static void fields_equal(const DSPDMAState *saved)
{ CHECK(!memcmp(saved,&dsp.dma,sizeof(*saved))); }
int main(void)
{
 for(unsigned dir=0;dir<2;dir++) {
  init(dir);start();CHECK(walks==1 && dsp.dma.eol);
  CHECK(control()==16);CHECK(control()==16);CHECK(control()==0);
  CHECK(control()==0 && dsp.dma.eol && dsp.dma.dma_read_count==0);
  for(unsigned polls=0;polls<3;polls++) {
   init(dir);start();for(unsigned i=0;i<polls;i++)CHECK(control()==16);
   CHECK(read_peripheral(&dsp,0xffffc5)==0x85);
   CHECK(control()==0 && dsp.dma.eol && dsp.dma.dma_read_count==0);
   CHECK(read_peripheral(&dsp,0xffffc5)==0x85);
   write_peripheral(&dsp,0xffffc5,0x80);
   CHECK(read_peripheral(&dsp,0xffffc5)==5 && !dsp.dma.eol);
  }
  init(dir);dsp.dma.control=16;dsp.dma.dma_read_count=1;
  CHECK(read_peripheral(&dsp,0xffffc5)==5);
  CHECK(dsp.dma.control==16 && dsp.dma.dma_read_count==1);
  init(dir);write_peripheral(&dsp,0xffffd6,3);start();
  CHECK(!walks && !dsp.dma.eol);
  DSPDMAState frozen=dsp.dma;
  for(unsigned i=0;i<1000;i++)CHECK(control()==24);
  fields_equal(&frozen);
  write_peripheral(&dsp,0xffffd6,4);CHECK(walks==1 && dsp.dma.eol);
  CHECK(control()==16);CHECK(control()==16);CHECK(control()==0);
  init(dir);start();CHECK(control()==16);write_peripheral(&dsp,0xffffd6,3);
  frozen=dsp.dma;CHECK(read_peripheral(&dsp,0xffffc5)==0x85);fields_equal(&frozen);
  write_peripheral(&dsp,0xffffd6,4);CHECK(walks==1);
  CHECK(read_peripheral(&dsp,0xffffc5)==0x85 && control()==0);
  /* No action, including ABORT/reserved encodings, may replay NEXT_BLOCK. */
  static const unsigned actions[]={0,5,6,7};
  for(unsigned mode=0;mode<3;mode++)for(unsigned a=0;a<4;a++) {
   init(dir);dsp.dma.control=mode==0?0:mode==1?16:24;
   dsp.dma.dma_read_count=mode;DSPDMAState saved=dsp.dma;
   write_peripheral(&dsp,0xffffd6,actions[a]);fields_equal(&saved);CHECK(!walks);
  }
  for(unsigned state=0;state<4;state++) {
   init(dir);dsp.dma.control=state*8|16|32;dsp.dma.dma_read_count=2;
   write_peripheral(&dsp,0xffffd6,2);
   CHECK(dsp.dma.control==(state&1?8:0));CHECK(!walks && !dsp.dma.dma_read_count);
   write_peripheral(&dsp,0xffffd6,4);CHECK(!walks);
  }
  /* The existing save fields preserve the remaining two-read window. */
  for(unsigned phase=0;phase<3;phase++) {
   init(dir);start();for(unsigned i=0;i<phase;i++)CHECK(control()==16);
   uint32_t saved_control=dsp.dma.control,saved_reads=dsp.dma.dma_read_count;
   bool saved_eol=dsp.dma.eol;
   dsp.dma.control=0;dsp.dma.dma_read_count=0;dsp.dma.eol=false;
   dsp.dma.control=saved_control;dsp.dma.dma_read_count=saved_reads;dsp.dma.eol=saved_eol;
   for(unsigned i=phase;i<2;i++)CHECK(control()==16);
   CHECK(control()==0 && dsp.dma.eol);
  }
  init(dir);dsp.dma.control=56;dsp.dma.dma_read_count=2;dsp.dma.configuration=9;
  dsp.dma.start_block=8;dsp.dma.error=true;dsp.dma.eol=true;
  DSPDMAState expected=dsp.dma;expected.control=expected.dma_read_count=0;
  unsigned prior=resets;dsp_reset(&dsp);CHECK(resets==prior+1);fields_equal(&expected);
 }
 printf("DSP DMA control: %u poll/ack/stop/no-op/reset/restore checks passed\n",checks);
 return 0;
}
