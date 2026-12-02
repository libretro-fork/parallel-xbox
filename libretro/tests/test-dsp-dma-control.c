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
static unsigned checks, walks, resets, payload_maps, memory_writes;
#define CHECK(x) do { if (!(x)) { fprintf(stderr,"DMA control line %u: %s\n",__LINE__,#x); exit(1); } checks++; } while(0)
#undef assert
#define assert(x) CHECK(x)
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
{ CHECK(opaque==&dsp && space==0 && addr<128);memory_writes++;memory[addr]=v; }
static uint32_t *borrow(void *opaque,int space,uint32_t addr,uint32_t n,bool write)
{ (void)write;CHECK(opaque==&dsp && space==0 && addr<128 && n<=128-addr);payload_maps++;return memory+addr; }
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
 memset(&dsp,0,sizeof(dsp));memset(memory,0,sizeof(memory));memset(host,0,sizeof(host));walks=payload_maps=memory_writes=0;
 dsp.ops=&ops;dsp.interrupts=5;
 dsp.dma=(DSPDMAState){.mem_opaque=&dsp,.mem_read=read_word,.mem_write=write_word,
  .mem_ptr=borrow,.rw_opaque=&dsp,.scratch_walk=walk};
 memory[16]=NODE_POINTER_EOL;memory[17]=(6<<10)|(15<<5)|(output?NODE_CONTROL_DIRECTION:0)|(1<<14);
 memory[18]=2;memory[19]=64;memory[64]=0x123456;memory[65]=0xabcdef;
 write_peripheral(&dsp,0xffffd4,16);
}
static void start(void) { write_peripheral(&dsp,0xffffd6,1); }
static uint32_t control(void) { return read_peripheral(&dsp,0xffffd6); }
static void fields_equal(const DSPDMAState *saved)
{ CHECK(!memcmp(saved,&dsp.dma,sizeof(*saved))); }
static unsigned descriptor_visits, finish_after;
static void progressing_descriptor(void *opaque,int space,uint32_t addr,DSPDMADescriptor *out)
{
 CHECK(opaque==&dsp && space==0 && addr==16);
 for(unsigned i=0;i<7;i++)out->words[i]=memory[16+i];
 out->words[0]=++descriptor_visits==finish_after?NODE_POINTER_EOL:16;
}
static void bounded_progress(void)
{
 for(unsigned valid=0;valid<2;valid++) {
  init(true);dsp.dma.mem_descriptor=progressing_descriptor;
  descriptor_visits=0;finish_after=4097;
  if(!valid)memory[17]=(4<<10)|(15<<5);
  start();CHECK(descriptor_visits==4096 && dsp.dma.next_block==16);
  CHECK(dsp.dma.control==16 && !dsp.dma.eol && dsp.dma.dma_read_count==0);
  CHECK(walks==(valid?4096:0));
  /* Resume from the existing migration fields, not an unsaved queue cursor. */
  DSPDMAState saved=dsp.dma;dsp.dma=(DSPDMAState){0};dsp.dma=saved;
  CHECK(control()==16 && descriptor_visits==4097 && dsp.dma.eol);
  CHECK(walks==(valid?4097:0));CHECK(control()==16);CHECK(control()==0);
  CHECK(dsp.dma.error==!valid);
 }
 init(true);dsp.dma.mem_descriptor=progressing_descriptor;
 descriptor_visits=finish_after=0;memory[17]=(4<<10)|(15<<5);
 start();CHECK(descriptor_visits==4096 && dsp.dma.error && !walks);
 CHECK(control()==16 && descriptor_visits==8192 && !dsp.dma.dma_read_count);
 /* An old EOL latch cannot finish the current incomplete chain. */
 dsp.dma.eol=true;
 CHECK(read_peripheral(&dsp,0xffffc5)==0x485 && dsp.dma.control==16);
 write_peripheral(&dsp,0xffffd6,2);
 CHECK(control()==0 && descriptor_visits==12288 && !walks);
 init(true);dsp.dma.mem_descriptor=progressing_descriptor;
 descriptor_visits=0;finish_after=4097;
 start();CHECK(descriptor_visits==4096);
 CHECK(read_peripheral(&dsp,0xffffc5)==0x85 && descriptor_visits==4097);
 CHECK(control()==0 && walks==4097);
}
static void rejected_nodes(void)
{
 /* Each row is an independent hardware rejection class. Poison the payload
  * offset so validation must precede DSP mapping and optional writeback. */
 static const struct { unsigned format,buffer,count,interleave; } bad[]={
  {4,15,2,0},{5,15,2,0},{7,15,2,0},
  {6,4,2,0},{6,5,2,0},{6,6,2,0},{6,7,2,0},{6,12,2,0},{6,13,2,0},
  {1,15,1,0},{1,15,3,0},{1,15,5,0},
  {1,14,1,0},{1,0,1,0},{1,1,1,0},{1,2,1,0},{1,3,1,0},
  {1,15,16,1},{1,14,18,1},{1,0,18,1},
  {0,15,1,0},{0,15,2,0},{0,15,3,0},{0,15,5,0},{0,15,6,0},
  {0,14,18,1},{0,0,18,1},
 };
 for(unsigned row=0;row<sizeof(bad)/sizeof(*bad);row++)
 for(unsigned dir=0;dir<2;dir++)for(unsigned chained=0;chained<2;chained++) {
  init(dir);
  memory[16]=chained?24:NODE_POINTER_EOL;
  memory[17]=(bad[row].format<<10)|(bad[row].buffer<<5)|(dir?2:0)|16|bad[row].interleave;
  memory[18]=bad[row].count;memory[19]=0xffffff;memory[20]=5;
  memory[21]=0x1234;memory[22]=0;
  /* Unknown control flags must not turn a rejected encoding into an assert. */
  if(row<9)memory[17]|=(3<<2)|(1<<13);
  uint32_t expected[128];memcpy(expected,memory,sizeof(memory));
  if(chained) {
   uint32_t valid[]={NODE_POINTER_EOL,(6<<10)|(15<<5)|(dir?2:0)|16|(1<<14),2,64,8,0,31};
   memcpy(memory+24,valid,sizeof(valid));memcpy(expected+24,valid,sizeof(valid));
   expected[28]=16;
   if(!dir)expected[64]=expected[65]=0;
  }
  start();
  CHECK(dsp.dma.error && dsp.dma.eol && dsp.dma.next_block==NODE_POINTER_EOL);
  CHECK(walks==chained && payload_maps==chained && memory_writes==chained);
  CHECK(!memcmp(memory,expected,sizeof(memory)));
  if(!chained)for(unsigned b=0;b<sizeof(host);b++)CHECK(host[b]==0);
  CHECK(read_peripheral(&dsp,0xffffc5)==0x485);
  CHECK(control()==0 && dsp.dma.error && dsp.dma.eol);
  write_peripheral(&dsp,0xffffc5,0x80);CHECK(read_peripheral(&dsp,0xffffc5)==0x405);
  write_peripheral(&dsp,0xffffc5,1);CHECK(read_peripheral(&dsp,0xffffc5)==0x404);
  write_peripheral(&dsp,0xffffc5,0x400);CHECK(read_peripheral(&dsp,0xffffc5)==4);
  CHECK(!dsp.dma.error && !dsp.dma.eol);
 }
 /* A later successful transfer cannot erase an unacknowledged fault. */
 init(true);dsp.dma.error=true;start();
 CHECK(walks==1 && read_peripheral(&dsp,0xffffc5)==0x485);
 write_peripheral(&dsp,0xffffc5,0x400);
 CHECK(read_peripheral(&dsp,0xffffc5)==0x85 && dsp.dma.eol);
}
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
  dsp.dma.next_block=NODE_POINTER_EOL;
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
  for(unsigned i=0;i<3;i++)CHECK(control()==24);
  fields_equal(&frozen);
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
 rejected_nodes();bounded_progress();
 printf("DSP DMA control: %u rejection/poll/ack/stop/no-op/reset/restore checks passed\n",checks);
 return 0;
}
