/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "hw/xbox/mcpx/apu/dsp/dsp_dma.h"
#include "hw/xbox/mcpx/apu/dsp/dsp_dma_regs.h"
#include "hw/xbox/mcpx/apu/dsp/interp/dsp_cpu_regs.h"
#define MIN(a,b) ((a)<(b)?(a):(b))
static unsigned checks, snapshots, reads, writes, walks;
#define CHECK(x) do { if (!(x)) { fprintf(stderr,"DMA descriptor line %u: %s\n",__LINE__,#x); exit(1); } checks++; } while(0)
#undef assert
#define assert(x) CHECK(x)
/* PRODUCTION */
static DSPDMAState dma;
static uint32_t mem[3][0x1800], before[3][0x1800];
static uint8_t host[64];
static uint32_t trace[7];
static bool trace_reads;
/* Independent interval table, also used to build the expected snapshot. */
static const struct { uint32_t first,last; unsigned space; } windows[]={
 {0,0x17ff,DSP_SPACE_X},{0x1800,0x1fff,DSP_SPACE_Y},{0x2800,0x37ff,DSP_SPACE_P}
};
static bool locate(uint32_t flat,unsigned *space,uint32_t *offset)
{
 for(unsigned i=0;i<3;i++)if(flat>=windows[i].first && flat<=windows[i].last) {
  *space=windows[i].space;*offset=flat-windows[i].first;return true;
 }
 return false;
}
static uint32_t flat_read(uint32_t flat)
{ unsigned s;uint32_t a;return locate(flat,&s,&a)?mem[s][a]:0; }
static void flat_seed(uint32_t flat,uint32_t value)
{ unsigned s;uint32_t a;if(locate(flat,&s,&a))mem[s][a]=value; }
static void valid(unsigned s,uint32_t a)
{ CHECK(s<3);CHECK(a<=windows[s].last-windows[s].first); }
static uint32_t read_word(void *opaque,int space,uint32_t addr)
{
 CHECK(opaque==&dma);valid(space,addr);
 if(trace_reads) { CHECK(reads<7);trace[reads]=windows[space].first+addr; }
 reads++;return mem[space][addr];
}
static void write_word(void *opaque,int space,uint32_t addr,uint32_t value)
{ CHECK(opaque==&dma);valid(space,addr);writes++;mem[space][addr]=value; }
static void snapshot(void *opaque,int space,uint32_t addr,DSPDMADescriptor *out)
{
 CHECK(opaque==&dma);valid(space,addr);valid(space,addr+6);snapshots++;
 for(unsigned i=0;i<7;i++)out->words[i]=mem[space][addr+i];
}
static void walk(void *opaque,uint32_t addr,size_t len,bool dir,dsp_dma_run_func fn,void *user)
{
 CHECK(opaque==&dma && addr<=sizeof(host) && len<=sizeof(host)-addr);(void)dir;
 walks++;
 while(len) { size_t n=len<4?len:4;fn(user,host+addr,n);addr+=n;len-=n; }
}
static void init(bool fast)
{
 memset(&dma,0,sizeof(dma));memset(mem,0,sizeof(mem));memset(host,0,sizeof(host));
 snapshots=reads=writes=walks=0;trace_reads=false;
 dma.mem_opaque=dma.rw_opaque=&dma;dma.mem_read=read_word;dma.mem_write=write_word;
 dma.mem_descriptor=fast?snapshot:NULL;dma.scratch_walk=walk;
}
static void snapshot_corpus(void)
{
 init(false);
 for(unsigned s=0;s<3;s++)for(unsigned a=0;a<=windows[s].last-windows[s].first;a++)
  mem[s][a]=0x100000*(s+1)+a;
 for(unsigned fast=0;fast<2;fast++)for(uint32_t start=0;start<=0x3fff;start++) {
  dma.mem_descriptor=fast?snapshot:NULL;snapshots=reads=0;trace_reads=true;
  DSPDMADescriptor got;memset(&got,0xa5,sizeof(got));
  dma_read_descriptor(&dma,start,&got);
  unsigned s;uint32_t a;bool whole=locate(start,&s,&a) && start+6<=windows[s].last;
  CHECK(snapshots==(fast&&whole));unsigned expected_reads=0;
  for(unsigned i=0;i<7;i++) {
   CHECK(got.words[i]==flat_read(start+i));
   if(!(fast&&whole) && locate(start+i,&s,&a))CHECK(trace[expected_reads++]==start+i);
  }
  CHECK(reads==expected_reads);
 }
 trace_reads=false;
}
static void writeback_corpus(void)
{
 init(false);
 for(uint32_t a=0;a<0x4006;a++) {
  unsigned s;uint32_t offset;bool mapped=locate(a,&s,&offset);
  unsigned old=writes;dma_flat_write(&dma,a,0x654321);
  CHECK(writes==old+mapped);
  if(mapped) { CHECK(mem[s][offset]==0x654321);mem[s][offset]=0; }
 }
}
static void boundary_chains(void)
{
 for(unsigned fast=0;fast<2;fast++)for(unsigned dir=0;dir<2;dir++)
 for(unsigned overlap=0;overlap<2;overlap++)for(uint32_t start=0x17f9;start<0x1800;start++) {
  init(fast);
  uint32_t payload=overlap?start:0x100;
  const uint32_t node[]={NODE_POINTER_EOL,(6<<10)|(15<<5)|(1<<14)|16|(dir?2:0),8,payload,0,0,63};
  for(unsigned i=0;i<8;i++) { uint32_t v=0xabc000+i;memcpy(host+4*i,&v,4); }
  for(unsigned i=0;i<7;i++)flat_seed(start+i,node[i]);
  memcpy(before,mem,sizeof(mem));uint8_t expected_host[64];memcpy(expected_host,host,sizeof(host));
  for(unsigned i=0;i<8;i++) {
   unsigned s;uint32_t a;CHECK(locate(payload+i,&s,&a));
   if(dir)memcpy(expected_host+4*i,&before[s][a],4);
   else { uint32_t v;memcpy(&v,host+4*i,4);before[s][a]=v&0xffffff; }
  }
  unsigned s;uint32_t a;CHECK(locate(start+4,&s,&a));before[s][a]=32;
  dma.next_block=start;dsp_dma_write(&dma,DMA_CONTROL,1);
  CHECK(walks==1 && writes==(dir?1:9));
  CHECK(dma.eol && !dma.error && dma.next_block==NODE_POINTER_EOL);
  CHECK(!memcmp(mem,before,sizeof(mem)));CHECK(!memcmp(host,expected_host,sizeof(host)));
  CHECK(snapshots==(fast&&start==0x17f9));
 }
 /* The tail of Y/P reads zero for missing fields and discards a missing
  * writeback word. Zero-sized nodes still follow their saved next pointer. */
 for(unsigned fast=0;fast<2;fast++)for(unsigned w=1;w<3;w++)
 for(unsigned tail=0;tail<6;tail++) {
  init(fast);uint32_t start=windows[w].last-tail;
  flat_seed(start,NODE_POINTER_EOL);flat_seed(start+1,(6<<10)|(15<<5)|16);
  dma.next_block=start;dsp_dma_write(&dma,DMA_CONTROL,1);
  CHECK(dma.eol && !dma.error && !walks);CHECK(writes==(tail>=4));
 }
 for(unsigned fast=0;fast<2;fast++)for(unsigned hole=0;hole<3;hole++) {
  init(fast);uint32_t start=(uint32_t[]){0x2000,0x3800,0x3fff}[hole];
  /* The zero descriptor leads to X:0, whose empty format-0 node terminates. */
  mem[0][0]=NODE_POINTER_EOL;dma.next_block=start;
  dsp_dma_write(&dma,DMA_CONTROL,1);
  CHECK(dma.eol && !dma.error && dma.next_block==NODE_POINTER_EOL && !walks && !writes);
 }
 /* An all-zero chain yields rather than abandoning NEXT or hanging. */
 init(true);dma.next_block=0x2000;dsp_dma_write(&dma,DMA_CONTROL,1);
 CHECK(!dma.eol && !dma.error && dma.next_block==0 && dma.control==DMA_CONTROL_RUNNING);
 CHECK(snapshots==4095 && !walks);dsp_dma_poll(&dma);CHECK(snapshots==8191);
 dsp_dma_write(&dma,DMA_CONTROL,2);CHECK(!dma.control);
}
int main(void)
{
 snapshot_corpus();writeback_corpus();boundary_chains();
 printf("DSP DMA descriptors: 32768 snapshots, mapped writebacks and boundary/overlap/zero-chain cases; %u checks passed\n",checks);
 return 0;
}
