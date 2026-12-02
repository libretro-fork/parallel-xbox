/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "hw/xbox/mcpx/apu/dsp/dsp_dma.h"
#include "hw/xbox/mcpx/apu/dsp/dsp_dma_regs.h"
#include "hw/xbox/mcpx/apu/dsp/interp/dsp_cpu_regs.h"
#define MIN(a,b) ((a)<(b)?(a):(b))
static unsigned checks,cases;
#define CHECK(x) do { if(!(x)) { fprintf(stderr,"DMA stride line %u: %s\n",__LINE__,#x);exit(1); }checks++; } while(0)
#define assert(x) CHECK(x)
/* PRODUCTION */
typedef struct { int space;unsigned address;uint32_t value; } Event;
static struct {
 DSPDMAState dma;
 uint32_t memory[3][6144],expected[3][6144];
 uint8_t host[256],gold[256];
 Event trace[32],oracle[32];unsigned events,expected_events,width,maps,writebacks;
 bool direct,output,borrowed,in_run;
} m;
static bool oracle_address(uint32_t a,int *space,unsigned *address)
{
 if(a<6144) {*space=0;*address=a;return true;}
 if(a<8192) {*space=1;*address=a-6144;return true;}
 if(a>=10240 && a<14336) {*space=2;*address=a-10240;return true;}
 return false;
}
static unsigned limit(int space) { return space==0?6144:space==1?2048:4096; }
static uint8_t reference_byte(uint32_t word)
{
 int32_t sample=(int32_t)(word&0x7fffff)-(word&0x800000?0x800000:0);
 for(int byte=0;byte<255;byte++)if(sample<=(byte-128)*65536+32767)return byte;
 return 255;
}
static void byte_quantizer(void)
{
 unsigned byte=0;int32_t ceiling=-128*65536+32767;
 for(int32_t sample=-8388608;sample<=8388607;sample++) {
  if(sample>ceiling && byte<255) {byte++;ceiling+=65536;}
  uint32_t word=(uint32_t)sample&0xffffff;
  CHECK(dma_pack_u8(word)==byte);
  CHECK(dma_pack_u8(word|0xff000000)==byte);
 }
 uint32_t words[256];uint8_t host[256];
 for(unsigned i=0;i<256;i++)host[i]=i;
 DmaTransfer t={.mem=words,.borrow_base=0x100,.borrow_words=256,
  .flat_addr=0x100,.step=1,.item_size=1};
 dma_strided_run(&t,host,1);dma_strided_run(&t,host+1,7);dma_strided_run(&t,host+8,248);
 for(unsigned i=0;i<256;i++)CHECK(words[i]==((i^128)<<16));
 t.n=0;t.to_host=true;memset(host,0xa5,sizeof(host));dma_strided_run(&t,host,256);
 for(unsigned i=0;i<256;i++)CHECK(host[i]==i);
}
static uint32_t read_word(void *opaque,int space,uint32_t address)
{
 CHECK(opaque==&m && space>=0 && space<3 && address<limit(space));
 uint32_t v=m.memory[space][address];
 if(m.in_run) {CHECK(m.events<32);m.trace[m.events++]=(Event){space,address,v};}
 return v;
}
static void write_word(void *opaque,int space,uint32_t address,uint32_t value)
{
 CHECK(opaque==&m && space>=0 && space<3 && address<limit(space));
 if(m.in_run) {CHECK(m.events<32);m.trace[m.events++]=(Event){space,address,value};}
 else {CHECK(space==0 && address==20);m.writebacks++;}
 m.memory[space][address]=value;
}
static uint32_t *borrow(void *opaque,int space,uint32_t address,uint32_t count,bool write)
{
 CHECK(opaque==&m && space>=0 && space<3 && address<=limit(space) && count<=limit(space)-address);
 CHECK(write==!m.output);m.maps++;
 if(!m.direct || (space==2 && write))return NULL;
 m.borrowed=true;return m.memory[space]+address;
}
static void walk(void *opaque,uint32_t address,size_t len,bool output,dsp_dma_run_func fn,void *user)
{
 CHECK(opaque==&m && output==m.output && address<=sizeof(m.host) && len<=sizeof(m.host)-address);
 unsigned chunk=0;
 while(len) {
  size_t bound=(1+chunk%3)*m.width;chunk++;
  size_t n=MIN(len,bound);
  m.in_run=true;fn(user,m.host+address,n);m.in_run=false;
  address+=n;len-=n;
 }
}
static void sample(unsigned n,uint32_t a,unsigned host_address)
{
 int space=0;unsigned address=0;
 bool mapped=oracle_address(a,&space,&address);
 uint32_t v=0;
 if(m.output) {
  if(mapped)v=m.expected[space][address];
  if(mapped)m.oracle[m.expected_events++]=(Event){space,address,v};
  if(m.width==1)v=reference_byte(v);
  unsigned shift=m.width==2?8:0;
  for(unsigned b=0;b<m.width;b++)m.gold[host_address+b]=(v>>(shift+8*b))&255;
 } else {
  for(unsigned b=0;b<m.width;b++)v|=(uint32_t)m.host[host_address+b]<<(8*b);
  v=m.width==1?(v^128)*65536:m.width==2?v*256:v&0xffffff;
  if(mapped) {
   m.expected[space][address]=v;
   m.oracle[m.expected_events++]=(Event){space,address,v};
  }
 }
 CHECK(n<32 && m.expected_events<=32);
}
static void run_case(unsigned encoded,int step,uint32_t base,bool interleaved,
                     bool direct,bool output,unsigned width,bool ring,unsigned linear_count)
{
 memset(&m,0,sizeof(m));m.direct=direct;m.output=output;m.width=width;
 m.dma=(DSPDMAState){.mem_opaque=&m,.mem_read=read_word,.mem_write=write_word,.mem_ptr=borrow,
  .rw_opaque=&m,.scratch_walk=walk};
 for(unsigned s=0;s<3;s++)for(unsigned i=0;i<6144;i++)m.memory[s][i]=(i*0x10307u+s*0x72531u)&0xffffff;
 for(unsigned i=0;i<sizeof(m.host);i++)m.host[i]=(i*29+7)&255;
 unsigned count=interleaved?12:linear_count;
 uint32_t header[]={NODE_POINTER_EOL,((width==1?0:width==2?1:6)<<10)|((ring?14:15)<<5)|(output?2:0)|16|interleaved|(encoded<<14),
  interleaved?66:count,base,ring?4:5,64,7};
 memcpy(m.memory[0]+16,header,sizeof(header));memcpy(m.expected,m.memory,sizeof(m.memory));memcpy(m.gold,m.host,sizeof(m.host));
 /* Independent cursor oracle: advance one item, or one channel at a time.
  * Full signed-10-bit enumeration is supplemented by boundary vectors below. */
 unsigned n=0;
 uint32_t block_base=base;
 for(unsigned block=0;block<(interleaved?4:1);block++,block_base++) {
  uint32_t cursor=block_base;
  for(unsigned ch=0;ch<(interleaved?3:count);ch++,n++) {
   unsigned host_address=ring?64+(4+n*width)%8:5+n*width;
   sample(n,cursor,host_address);cursor+=(uint32_t)step;
  }
 }
 m.expected[0][20]=ring?(4+count*width)%8:5+count*width;
 dsp_dma_write(&m.dma,DMA_NEXT_BLOCK,16);dsp_dma_write(&m.dma,DMA_CONTROL,1);
 CHECK(m.dma.eol && !m.dma.error && m.dma.next_block==NODE_POINTER_EOL && m.writebacks==1);
 CHECK(!memcmp(m.memory,m.expected,sizeof(m.memory)) && !memcmp(m.host,m.gold,sizeof(m.host)));
 CHECK(m.events==(m.borrowed?0:m.expected_events));
 /* This sparse P envelope must validate visited words, without scanning
  * untouched instructions through the bulk-borrow callback. */
 if(base==0x2808)CHECK(m.maps==0);
 if(!m.borrowed)for(unsigned i=0;i<m.events;i++) {
  CHECK(m.trace[i].space==m.oracle[i].space && m.trace[i].address==m.oracle[i].address && m.trace[i].value==m.oracle[i].value);
 }
 cases++;
}
static void overlapping_lends(void)
{
 static const int steps[]={-1,0,2};
 for(unsigned step=0;step<3;step++)for(unsigned direct=0;direct<2;direct++)
 for(unsigned output=0;output<2;output++)for(unsigned width=1;width<=4;width*=2)for(unsigned offset=0;offset<2;offset++) {
  memset(&m,0,sizeof(m));
  for(unsigned i=0;i<6144;i++)m.memory[0][i]=(i*0x10307u+7)&0xffffff;
  memcpy(m.expected,m.memory,sizeof(m.memory));
  m.dma=(DSPDMAState){.mem_opaque=&m,.mem_read=read_word,.mem_write=write_word};
  int stride=steps[step];uint32_t low=stride<0?0x1fd:0x200,span=stride<0?4:stride==0?1:7;
  DmaTransfer t={.s=&m.dma,.item_size=width,.item_mask=0xffffff,.to_host=output,
   .step=stride,.flat_addr=0x200,.borrow_base=low,.borrow_words=span,
   .mem=direct?m.memory[0]+low:NULL};
  uint8_t *host=(uint8_t *)(m.memory[0]+0x1ff)+offset;
  uint8_t *gold=(uint8_t *)(m.expected[0]+0x1ff)+offset;
  uint32_t cursor=0x200;
  for(unsigned n=0;n<4;n++,cursor+=(uint32_t)stride) {
   uint32_t v=0;
   if(output) {
    v=m.expected[0][cursor];
    if(width==1)gold[n]=reference_byte(v);
    else if(width==2) {uint16_t half=v>>8;memcpy(gold+n*2,&half,2);}
    else memcpy(gold+n*4,&v,4);
   } else {
    if(width==1)v=(uint32_t)(gold[n]^128)<<16;
    else if(width==2) {uint16_t half;memcpy(&half,gold+n*2,2);v=(uint32_t)half<<8;}
    else {memcpy(&v,gold+n*4,4);v&=0xffffff;}
    m.expected[0][cursor]=v;
   }
  }
  m.in_run=true;
  dma_strided_run(&t,host,width);dma_strided_run(&t,host+width,3*width);
  m.in_run=false;
  CHECK(t.n==4 && !memcmp(m.memory,m.expected,sizeof(m.memory)));
  cases++;
 }
}
int main(void)
{
 byte_quantizer();
 for(unsigned encoded=0;encoded<1024;encoded++)for(unsigned direct=0;direct<2;direct++)
 for(unsigned output=0;output<2;output++)for(unsigned width=1;width<=4;width*=2)for(unsigned interleave=0;interleave<2;interleave++)
  run_case(encoded,encoded>=512?(int)encoded-1024:(int)encoded,3072,interleave,direct,output,width,false,4);
 static const struct { unsigned bits;int step;uint32_t base;unsigned count; } edges[]={
  {1,1,0x17fe,4},{1,1,0x1ffe,4},{1,1,0x27fe,4},{1,1,0x37fe,4},
  {1023,-1,0,4},{0,0,16,4},{512,-512,0x4000,8},{511,511,0x1700,4},
  {1,1,0x4000,4},{0,0,0x5000,4},
 };
 for(unsigned v=0;v<sizeof(edges)/sizeof(*edges);v++)for(unsigned direct=0;direct<2;direct++)
 for(unsigned output=0;output<2;output++)for(unsigned width=1;width<=4;width*=2)for(unsigned ring=0;ring<2;ring++)
  run_case(edges[v].bits,edges[v].step,edges[v].base,false,direct,output,width,ring,edges[v].count);
 for(unsigned direct=0;direct<2;direct++)for(unsigned output=0;output<2;output++)for(unsigned ring=0;ring<2;ring++) {
  run_case(1023,-1,0x2808,true,direct,output,4,ring,4);
  run_case(4,4,0x200,true,direct,output,2,ring,4);
 }
 overlapping_lends();
 printf("DSP DMA strides: %u descriptor/overlap cases, %u memory/trace/bounds checks passed\n",cases,checks);
 return 0;
}
