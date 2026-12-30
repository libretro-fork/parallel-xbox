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
static bool byte_fragments;
#define CHECK(x) do { if(!(x)) { fprintf(stderr,"DMA stride line %u: %s\n",__LINE__,#x);exit(1); }checks++; } while(0)
#define assert(x) CHECK(x)
/* PRODUCTION */
typedef struct { int space;unsigned address;uint32_t value; } Event;
static struct {
 DSPDMAState dma;
 uint32_t memory[3][6144],expected[3][6144];
 uint8_t host[256],gold[256];
 Event trace[32],oracle[32];unsigned events,expected_events,width,maps,writebacks;
 bool direct,output,borrowed,in_run,msb;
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
  size_t bound=(1+chunk%4)*(byte_fragments?1:m.width);chunk++;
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
  if(m.msb)v=(v&0xffffff)<<8;
  unsigned shift=m.width==2?8:0;
  for(unsigned b=0;b<m.width;b++)m.gold[host_address+b]=(v>>(shift+8*b))&255;
 } else {
  for(unsigned b=0;b<m.width;b++)v|=(uint32_t)m.host[host_address+b]<<(8*b);
  if(m.msb)v>>=8;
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
 bool msb=width==8;if(msb)width=4;
 memset(&m,0,sizeof(m));m.direct=direct;m.output=output;m.width=width;m.msb=msb;
 m.dma=(DSPDMAState){.mem_opaque=&m,.mem_read=read_word,.mem_write=write_word,.mem_ptr=borrow,
  .rw_opaque=&m,.scratch_walk=walk};
 for(unsigned s=0;s<3;s++)for(unsigned i=0;i<6144;i++)m.memory[s][i]=(i*0x10307u+s*0x72531u)&0xffffff;
 for(unsigned i=0;i<sizeof(m.host);i++)m.host[i]=(i*29+7)&255;
 unsigned count=interleaved?12:linear_count;
 uint32_t header[]={NODE_POINTER_EOL,((msb?2:width==1?0:width==2?1:6)<<10)|((ring?14:15)<<5)|(output?2:0)|16|interleaved|(encoded<<14),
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
static void pair_sample(uint32_t first,unsigned host_address)
{
 uint32_t values[2]={0,0};
 /* Each item's source is captured before publishing either destination. */
 if(!m.output) {
  values[0]=(uint32_t)m.gold[host_address]*65536;
  values[1]=(uint32_t)m.gold[host_address+1]+(uint32_t)m.gold[host_address+2]*256+
             (uint32_t)m.gold[host_address+3]*65536;
 }
 for(unsigned w=0;w<2;w++) {
  int space;unsigned address;
  if(oracle_address(first+w,&space,&address)) {
   if(m.output)values[w]=m.expected[space][address];
   else m.expected[space][address]=values[w];
   CHECK(m.expected_events<32);
   m.oracle[m.expected_events++]=(Event){space,address,values[w]};
  }
 }
 if(m.output) {
  m.gold[host_address]=(values[0]/65536)%256;
  for(unsigned b=0;b<3;b++)m.gold[host_address+1+b]=(values[1]>>(8*b))%256;
 }
}
static void pair_case(unsigned encoded,uint32_t base,bool interleave,bool direct,bool output,bool ring)
{
 memset(&m,0,sizeof(m));m.direct=direct;m.output=output;m.width=4;
 m.dma=(DSPDMAState){.mem_opaque=&m,.mem_read=read_word,.mem_write=write_word,.mem_ptr=borrow,
  .rw_opaque=&m,.scratch_walk=walk};
 for(unsigned s=0;s<3;s++)for(unsigned i=0;i<6144;i++)m.memory[s][i]=0xa5000000u|(i*0x10307u+s*0x72531u);
 for(unsigned i=0;i<sizeof(m.host);i++)m.host[i]=(i*29+7)&255;
 uint32_t header[]={NODE_POINTER_EOL,(3<<10)|((ring?14:15)<<5)|(output?2:0)|16|interleave|(encoded<<14),
  interleave?66:4,base,ring?4:5,64,7};
 memcpy(m.memory[0]+16,header,sizeof(header));memcpy(m.expected,m.memory,sizeof(m.memory));memcpy(m.gold,m.host,sizeof(m.host));
 int step=encoded>=512?(int)encoded-1024:(int)encoded;
 uint32_t block_base=base;unsigned n=0;
 for(unsigned block=0;block<(interleave?4:1);block++,block_base+=2) {
  uint32_t cursor=block_base;
  for(unsigned channel=0;channel<(interleave?3:4);channel++,n++,cursor+=(uint32_t)step*2)
   pair_sample(cursor,ring?64+(4+n*4)%8:5+n*4);
 }
 m.expected[0][20]=ring?(4+n*4)%8:5+n*4;
 dsp_dma_write(&m.dma,DMA_NEXT_BLOCK,16);dsp_dma_write(&m.dma,DMA_CONTROL,1);
 CHECK(m.dma.eol && !m.dma.error && m.writebacks==1);
 CHECK(!memcmp(m.memory,m.expected,sizeof(m.memory)) && !memcmp(m.host,m.gold,sizeof(m.host)));
 CHECK(m.events==(m.borrowed?0:m.expected_events));
 if(!m.borrowed)for(unsigned i=0;i<m.events;i++)CHECK(!memcmp(m.trace+i,m.oracle+i,sizeof(Event)));
 cases++;
}
static void pair_overlaps(void)
{
 for(unsigned direct=0;direct<2;direct++)for(unsigned output=0;output<2;output++)
 for(int step=-1;step<=2;step++)for(unsigned offset=0;offset<8;offset++) {
  memset(&m,0,sizeof(m));
  for(unsigned i=0;i<6144;i++)m.memory[0][i]=0xab000000|(i*0x10307u+7);
  memcpy(m.expected,m.memory,sizeof(m.memory));
  m.dma=(DSPDMAState){.mem_opaque=&m,.mem_read=read_word,.mem_write=write_word};
  DmaTransfer t={.s=&m.dma,.item_size=4,.to_host=output,.step=step,
   .flat_addr=0x200,.borrow_base=0x1fa,.borrow_words=20,.mem=direct?m.memory[0]+0x1fa:NULL};
  uint8_t *host=(uint8_t *)(m.memory[0]+0x1ff)+offset;
  uint8_t *gold=(uint8_t *)(m.expected[0]+0x1ff)+offset;
  uint32_t cursor=0x200;
  for(unsigned n=0;n<4;n++,cursor+=(uint32_t)step*2) {
   uint32_t a,b;
   if(output) {
    a=m.expected[0][cursor];b=m.expected[0][cursor+1];
    gold[n*4]=(a/65536)%256;
    for(unsigned byte=0;byte<3;byte++)gold[n*4+1+byte]=(b>>(byte*8))%256;
   } else {
    a=(uint32_t)gold[n*4]*65536;
    b=(uint32_t)gold[n*4+1]+(uint32_t)gold[n*4+2]*256+(uint32_t)gold[n*4+3]*65536;
    m.expected[0][cursor]=a;m.expected[0][cursor+1]=b;
   }
  }
  m.in_run=true;dma_pair_run(&t,host,4);dma_pair_run(&t,host+4,12);m.in_run=false;
  CHECK(t.n==4 && !memcmp(m.memory,m.expected,sizeof(m.memory)));cases++;
 }
}
static void msb_lanes(void)
{
 uint32_t word;uint8_t host[6];
 DmaTransfer t={.mem=&word,.borrow_base=0x100,.borrow_words=1,.flat_addr=0x100,
  .step=1,.item_size=4,.to_host=true};
 for(unsigned lane=0;lane<3;lane++)for(unsigned value=0;value<256;value++) {
  word=0xa5000000u|(value<<(lane*8));memset(host,0x5a,sizeof(host));t.n=0;
  dma_msb_run(&t,host+1,4);
  CHECK(host[0]==0x5a && host[5]==0x5a && host[1]==0);
  for(unsigned b=0;b<3;b++)CHECK(host[2+b]==(b==lane?value:0));
 }
 t.to_host=false;
 for(unsigned padding=0;padding<256;padding++) {
  host[1]=padding;host[2]=0xef;host[3]=0xcd;host[4]=0xab;t.n=0;
  dma_msb_run(&t,host+1,4);CHECK(word==0xabcdef);
 }
}
static void overlapping_lends(void)
{
 static const int steps[]={-1,0,1,2};
 for(unsigned step=0;step<4;step++)for(unsigned direct=0;direct<2;direct++)
 for(unsigned output=0;output<2;output++)for(unsigned requested=1;requested<=8;requested*=2)for(unsigned offset=0;offset<12;offset++) {
  bool msb=requested==8;unsigned width=msb?4:requested;
  memset(&m,0,sizeof(m));
  for(unsigned i=0;i<6144;i++)m.memory[0][i]=((i*0x10307u+7)&0xffffff)|(msb?0xa5000000:0);
  memcpy(m.expected,m.memory,sizeof(m.memory));
  m.dma=(DSPDMAState){.mem_opaque=&m,.mem_read=read_word,.mem_write=write_word};
  int stride=steps[step];uint32_t low=stride<0?0x1fd:0x200,span=stride<0?4:stride==0?1:stride*3+1;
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
    if(msb)v<<=8;
    if(width==1)gold[n]=reference_byte(v);
    else if(width==2) {uint16_t half=v>>8;memcpy(gold+n*2,&half,2);}
    else memcpy(gold+n*4,&v,4);
   } else {
    if(width==1)v=(uint32_t)(gold[n]^128)<<16;
    else if(width==2) {uint16_t half;memcpy(&half,gold+n*2,2);v=(uint32_t)half<<8;}
    else {memcpy(&v,gold+n*4,4);v=msb?v>>8:v&0xffffff;}
    m.expected[0][cursor]=v;
   }
  }
  m.in_run=true;
  dsp_dma_run_func run=msb?dma_msb_run:dma_strided_run;
  run(&t,host,width);run(&t,host+width,3*width);
  m.in_run=false;
  CHECK(t.n==4 && !memcmp(m.memory,m.expected,sizeof(m.memory)));
  cases++;
 }
}
int main(void)
{
 byte_quantizer();
 msb_lanes();
 for(unsigned step=0;step<1024;step++)for(unsigned direct=0;direct<2;direct++)
 for(unsigned output=0;output<2;output++)for(unsigned interleave=0;interleave<2;interleave++)
  pair_case(step,0xc00,interleave,direct,output,false);
 static const uint32_t pair_edges[]={0x17ff,0x1fff,0x27ff,0x37ff,0,0x4000};
 static const unsigned pair_steps[]={0,1,2,511,512,1023};
 for(unsigned e=0;e<6;e++)for(unsigned s=0;s<6;s++)for(unsigned direct=0;direct<2;direct++)
 for(unsigned output=0;output<2;output++)for(unsigned interleave=0;interleave<2;interleave++)
 for(unsigned ring=0;ring<2;ring++)pair_case(pair_steps[s],pair_edges[e],interleave,direct,output,ring);
 pair_overlaps();
 for(unsigned encoded=0;encoded<1024;encoded++)for(unsigned direct=0;direct<2;direct++)
 for(unsigned output=0;output<2;output++)for(unsigned width=1;width<=8;width*=2)for(unsigned interleave=0;interleave<2;interleave++)
  run_case(encoded,encoded>=512?(int)encoded-1024:(int)encoded,3072,interleave,direct,output,width,false,4);
 static const struct { unsigned bits;int step;uint32_t base;unsigned count; } edges[]={
  {1,1,0x17fe,4},{1,1,0x1ffe,4},{1,1,0x27fe,4},{1,1,0x37fe,4},
  {1023,-1,0,4},{0,0,16,4},{512,-512,0x4000,8},{511,511,0x1700,4},
  {1,1,0x4000,4},{0,0,0x5000,4},
 };
 for(unsigned v=0;v<sizeof(edges)/sizeof(*edges);v++)for(unsigned direct=0;direct<2;direct++)
 for(unsigned output=0;output<2;output++)for(unsigned width=1;width<=8;width*=2)for(unsigned ring=0;ring<2;ring++)
  run_case(edges[v].bits,edges[v].step,edges[v].base,false,direct,output,width,ring,edges[v].count);
 for(unsigned direct=0;direct<2;direct++)for(unsigned output=0;output<2;output++)for(unsigned ring=0;ring<2;ring++) {
  run_case(1023,-1,0x2808,true,direct,output,4,ring,4);
  run_case(4,4,0x200,true,direct,output,2,ring,4);
 }
 overlapping_lends();
 byte_fragments=true;
 for(unsigned encoded=0;encoded<1024;encoded++)for(unsigned direct=0;direct<2;direct++)
 for(unsigned output=0;output<2;output++)for(unsigned interleave=0;interleave<2;interleave++) {
  for(unsigned width=2;width<=8;width*=2)
   run_case(encoded,encoded>=512?(int)encoded-1024:(int)encoded,3072,interleave,direct,output,width,encoded&1,4);
  pair_case(encoded,0xc00,interleave,direct,output,encoded&1);
 }
 printf("DSP DMA strides: %u descriptor/overlap cases, %u memory/trace/bounds checks passed\n",cases,checks);
 return 0;
}
