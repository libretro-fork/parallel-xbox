/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "hw/xbox/mcpx/apu/dsp/dsp_dma.h"
#include "hw/xbox/mcpx/apu/dsp/dsp_dma_regs.h"
#include "hw/xbox/mcpx/apu/dsp/interp/dsp_cpu_regs.h"
#define MIN(a,b) ((a)<(b)?(a):(b))
static unsigned cases, checks;
#define REQUIRE(x) do { if (!(x)) { fprintf(stderr,"DMA zero: line %u: %s\n",__LINE__,#x); exit(1); } checks++; } while(0)
static void dma_assert(bool valid,const char *expression)
{
 if(valid)return;
 fprintf(stderr,"DMA zero: production assertion: %s\n",expression);exit(1);
}
#undef assert
#define assert(x) dma_assert(!!(x),#x)
/* PRODUCTION */
typedef struct {
 DSPDMAState s;
 uint32_t memory[3][0x800], expected[3][0x800];
 uint8_t host[1024], gold[1024];
 unsigned reads,writes,maps,walks,bytes,descriptor_space,size,cursor;
 bool zero,direct,to_host;
} Machine;
static Machine m;
static uint32_t mem_read(void *opaque,int space,uint32_t address)
{
 REQUIRE(opaque==&m && space>=0 && space<3 && address<0x800);
 if(m.zero) REQUIRE(space==(int)m.descriptor_space && address>=0x100 && address<=0x106);
 m.reads++; return m.memory[space][address];
}
static void mem_write(void *opaque,int space,uint32_t address,uint32_t value)
{
 REQUIRE(opaque==&m && space>=0 && space<3 && address<0x800);
 if(m.zero) REQUIRE(space==(int)m.descriptor_space && address==0x104);
 m.writes++;m.memory[space][address]=value;
}
static uint32_t *mem_ptr(void *opaque,int space,uint32_t address,uint32_t count,bool write)
{
 REQUIRE(opaque==&m && !m.zero && space>=0 && space<3 && address+count<0x800);
 REQUIRE(write==!m.to_host);
 m.maps++; return m.direct && (space!=DSP_SPACE_P || !write) ? &m.memory[space][address] : NULL;
}
static void span(unsigned address,size_t len,bool dir,dsp_dma_run_func fn,void *user)
{
 REQUIRE(len && address+len<=sizeof(m.host) && dir==m.to_host);
 m.walks++;
 while(len) {
  size_t n=MIN(len,(m.walks%3+1)*m.size);
  fn(user,m.host+address,n);m.bytes+=n;address+=n;len-=n;
 }
}
static void scratch(void *opaque,uint32_t address,size_t len,bool dir,dsp_dma_run_func fn,void *user)
{ REQUIRE(opaque==&m);span(address,len,dir,fn,user); }
static void fifo(void *opaque,unsigned index,size_t len,bool dir,dsp_dma_run_func fn,void *user)
{
 REQUIRE(opaque==&m && index<4 && dir);
 unsigned ring=16*m.size,base=384+index*128;
 while(len) {
  unsigned n=MIN(len,ring-m.cursor);
  span(base+m.cursor,n,dir,fn,user);len-=n;m.cursor=(m.cursor+n)%ring;
 }
}
static void init(unsigned dsp_offset,unsigned descriptor_space,bool direct,bool direction,unsigned size)
{
 memset(&m,0,sizeof(m));m.zero=dsp_offset>=0x4000&&dsp_offset<0x8000;
 m.descriptor_space=descriptor_space;m.direct=direct;m.to_host=direction;m.size=size;m.cursor=3*size;
 m.s.mem_opaque=&m;m.s.mem_read=mem_read;m.s.mem_write=mem_write;m.s.mem_ptr=mem_ptr;
 m.s.rw_opaque=&m;m.s.scratch_walk=scratch;m.s.fifo_walk=fifo;
 for(unsigned s=0;s<3;s++)for(unsigned i=0;i<0x800;i++)m.memory[s][i]=((i*0x10307u)^(s*0x37A581u))&0xFFFFFF;
 for(unsigned i=0;i<sizeof(m.host);i++)m.host[i]=(i*29+7)&255;
}
static void completion(void)
{
 REQUIRE(m.s.eol && m.s.next_block==NODE_POINTER_EOL);
 REQUIRE(dsp_dma_read(&m.s,DMA_CONTROL)&DMA_CONTROL_RUNNING);
 REQUIRE(dsp_dma_read(&m.s,DMA_CONTROL)&DMA_CONTROL_RUNNING);
 REQUIRE(!(dsp_dma_read(&m.s,DMA_CONTROL)&DMA_CONTROL_RUNNING));
 REQUIRE(m.s.control==0);
}
static void transfer(unsigned dsp_offset,unsigned descriptor_space,bool direct,unsigned format,unsigned buf,bool direction,unsigned count,bool interleave)
{
 unsigned size=format==1?2:4,channels=3,blocks=5,words=interleave?channels*blocks:count;
 init(dsp_offset,descriptor_space,direct,direction,size);
 unsigned raw_descriptor=0x100+(descriptor_space==1?0x1800:descriptor_space==2?0x2800:0);
 unsigned space=dsp_offset<0x1800?0:dsp_offset<0x2000?1:2;
 unsigned address=0x200,scratch_size=5*size,offset=4*size,ring_size=(scratch_size+3)&~3u;
 uint32_t *d=m.memory[descriptor_space]+0x100;
 d[0]=NODE_POINTER_EOL;d[1]=(format<<10)|(buf<<5)|(direction?NODE_CONTROL_DIRECTION:0)|16|interleave|((interleave?blocks:1)<<14);
 d[2]=interleave?(blocks<<4)|(channels-1):count;d[3]=dsp_offset;d[4]=offset;d[5]=128;d[6]=scratch_size-1;
 memcpy(m.expected,m.memory,sizeof(m.expected));memcpy(m.gold,m.host,sizeof(m.gold));
 if ((words*size)&3) {
  dsp_dma_write(&m.s,DMA_NEXT_BLOCK,raw_descriptor);
  dsp_dma_write(&m.s,DMA_CONTROL,DMA_CONTROL_ACTION_START);
  REQUIRE(m.s.error && !m.maps && !m.walks && !m.bytes && !m.writes && m.reads==7);
  REQUIRE(!memcmp(m.memory,m.expected,sizeof(m.memory)));
  REQUIRE(!memcmp(m.host,m.gold,sizeof(m.host)));
  completion();cases++;return;
 }
 for(unsigned n=0;n<words;n++) {
  unsigned index=interleave?(n%channels)*blocks+n/channels:n;
  unsigned host_address=buf<4?384+buf*128+(3*size+n*size)%(16*size):(buf==14?128+(offset+n*size)%ring_size:offset+n*size);
  if(direction) {
   uint32_t value=m.zero?0:m.memory[space][address+index];
   if(size==2)value>>=8;
   if(format==2)value=(value&0xffffff)<<8;
   for(unsigned b=0;b<size;b++)m.gold[host_address+b]=(value>>(8*b))&255;
  } else if(!m.zero) {
   uint32_t value=0;
   for(unsigned b=0;b<size;b++)value|=(uint32_t)m.host[host_address+b]<<(8*b);
   if(format==2)value>>=8;
   m.expected[space][address+index]=size==2?value<<8:value&0xFFFFFF;
  }
 }
 m.expected[descriptor_space][0x104]=buf==14?(offset+words*size)%ring_size:buf<4?offset:offset+words*size;
 dsp_dma_write(&m.s,DMA_NEXT_BLOCK,raw_descriptor);
 dsp_dma_write(&m.s,DMA_CONTROL,DMA_CONTROL_ACTION_START);
 REQUIRE(m.bytes==words*size);
 if(buf<4)REQUIRE(m.cursor==(3*size+words*size)%(16*size));
 REQUIRE(!memcmp(m.host,m.gold,sizeof(m.host)));
 REQUIRE(!memcmp(m.memory,m.expected,sizeof(m.memory)));
 bool mapped=direct&&(space!=DSP_SPACE_P || direction);
 REQUIRE(m.maps==(m.zero||!words?0:1));
 if(!words)REQUIRE(!m.walks);
 REQUIRE(m.reads==7+(direction&&!m.zero&&!mapped?words:0));
 REQUIRE(m.writes==1+(!direction&&!m.zero&&!mapped?words:0));
 completion();cases++;
}
static void unmapped(unsigned address)
{
 for(unsigned dir=0;dir<2;dir++) {
  init(address,0,false,dir,4);
  uint32_t *d=m.memory[0]+0x100;
  d[0]=NODE_POINTER_EOL;d[1]=(6<<10)|(15<<5)|(dir?NODE_CONTROL_DIRECTION:0)|(1<<14);
  d[2]=1;d[3]=address;d[4]=0;d[5]=128;d[6]=63;
  memcpy(m.expected,m.memory,sizeof(m.expected));memcpy(m.gold,m.host,sizeof(m.gold));
  if(dir)memset(m.gold,0,4);
  dsp_dma_write(&m.s,DMA_NEXT_BLOCK,0x100);
  dsp_dma_write(&m.s,DMA_CONTROL,DMA_CONTROL_ACTION_START);
  REQUIRE(!m.maps && m.reads==7 && !m.writes && !m.s.error);
  REQUIRE(!memcmp(m.memory,m.expected,sizeof(m.memory)));
  REQUIRE(!memcmp(m.host,m.gold,sizeof(m.host)));
  completion();cases++;
 }
}
static void chain_and_freeze(void)
{
 init(0x4000,0,false,true,4);m.zero=false;
 uint32_t *a=m.memory[0]+0x100,*b=m.memory[0]+0x108;
 for(unsigned i=0;i<2;i++) {
  uint32_t *d=i?b:a;
  d[0]=i?NODE_POINTER_EOL:0x108;
  d[1]=(6<<10)|(15<<5)|NODE_CONTROL_DIRECTION|16|(1<<14);
  d[2]=4;d[3]=i?0x200:0x4000;d[4]=i?16:0;d[5]=128;d[6]=63;
 }
 memcpy(m.expected,m.memory,sizeof(m.expected));memcpy(m.gold,m.host,sizeof(m.gold));
 m.expected[0][0x104]=16;m.expected[0][0x10c]=32;
 memset(m.gold,0,16);
 for(unsigned i=0;i<4;i++)for(unsigned byte=0;byte<4;byte++)m.gold[16+i*4+byte]=m.memory[0][0x200+i]>>(byte*8);
 dsp_dma_write(&m.s,DMA_NEXT_BLOCK,0x100);
 dsp_dma_write(&m.s,DMA_CONTROL,DMA_CONTROL_ACTION_FREEZE);
 dsp_dma_write(&m.s,DMA_CONTROL,DMA_CONTROL_ACTION_START);
 REQUIRE(!m.reads&&!m.maps&&!m.walks&&!m.s.eol);
 REQUIRE((m.s.control&(DMA_CONTROL_RUNNING|DMA_CONTROL_FROZEN))==(DMA_CONTROL_RUNNING|DMA_CONTROL_FROZEN));
 dsp_dma_write(&m.s,DMA_CONTROL,DMA_CONTROL_ACTION_UNFREEZE);
 REQUIRE(m.bytes==32 && m.reads==18 && m.maps==1 && m.writes==2);
 REQUIRE(!memcmp(m.host,m.gold,sizeof(m.host)));
 REQUIRE(!memcmp(m.memory,m.expected,sizeof(m.memory)));
 completion();cases++;
}
/* Literal byte-address vectors transcribed from the documented MCPX ring
 * rules, not from scratch_circular_walk. Check all untouched bytes as well. */
static void scratch_vectors(void)
{
 static const struct { unsigned field,offset,count,after,address[4]; } vectors[]={
  {0,2,4,0,{128,128,128,128}},
  {7,4,3,0,{132,128,132}},
  {7,8,2,16,{136,140}},
  {7,0x108,2,0x110,{392,396}},
  {8,8,3,8,{136,128,132}},
  {15,2,0,0,{0}},
  {15,2,3,12,{128,132,136}},
  {15,14,2,4,{140,128}},
  {15,16,0,16,{0}},
 };
 for(unsigned v=0;v<sizeof(vectors)/sizeof(*vectors);v++)
 for(unsigned direct=0;direct<2;direct++)for(unsigned dir=0;dir<2;dir++)for(unsigned wb=0;wb<2;wb++) {
  init(0x200,0,direct,dir,4);
  uint32_t *d=m.memory[0]+0x100;
  d[0]=NODE_POINTER_EOL;d[1]=(6<<10)|(14<<5)|(dir?NODE_CONTROL_DIRECTION:0)|(wb?16:0)|(1<<14);
  d[2]=vectors[v].count;d[3]=0x200;d[4]=vectors[v].offset;d[5]=128;d[6]=vectors[v].field;
  memcpy(m.expected,m.memory,sizeof(m.expected));memcpy(m.gold,m.host,sizeof(m.gold));
  for(unsigned n=0;n<vectors[v].count;n++) {
   if(dir)memcpy(m.gold+vectors[v].address[n],&m.memory[0][0x200+n],4);
   else {uint32_t x;memcpy(&x,m.host+vectors[v].address[n],4);m.expected[0][0x200+n]=x&0xffffff;}
  }
  if(wb)m.expected[0][0x104]=vectors[v].after;
  dsp_dma_write(&m.s,DMA_NEXT_BLOCK,0x100);dsp_dma_write(&m.s,DMA_CONTROL,DMA_CONTROL_ACTION_START);
  REQUIRE(m.bytes==4*vectors[v].count);
  REQUIRE(!memcmp(m.host,m.gold,sizeof(m.host)));
  REQUIRE(!memcmp(m.memory,m.expected,sizeof(m.memory)));
  cases++;
 }
 /* Linear aliases ignore base and ring size; writeback can be disabled. */
 static const unsigned aliases[]={8,9,10,11,15};
 for(unsigned b=0;b<5;b++)for(unsigned dir=0;dir<2;dir++)for(unsigned wb=0;wb<2;wb++) {
  init(0x200,0,true,dir,4);
  uint32_t *d=m.memory[0]+0x100;
  d[0]=NODE_POINTER_EOL;d[1]=(6<<10)|(aliases[b]<<5)|(dir?NODE_CONTROL_DIRECTION:0)|(wb?16:0)|(1<<14);
  d[2]=3;d[3]=0x200;d[4]=5;d[5]=0x800000;d[6]=0;
  memcpy(m.expected,m.memory,sizeof(m.expected));memcpy(m.gold,m.host,sizeof(m.gold));
  for(unsigned n=0;n<3;n++) {
   if(dir)memcpy(m.gold+5+4*n,&m.memory[0][0x200+n],4);
   else {uint32_t x;memcpy(&x,m.host+5+4*n,4);m.expected[0][0x200+n]=x&0xffffff;}
  }
  if(wb)m.expected[0][0x104]=17;
  dsp_dma_write(&m.s,DMA_NEXT_BLOCK,0x100);dsp_dma_write(&m.s,DMA_CONTROL,DMA_CONTROL_ACTION_START);
  REQUIRE(m.bytes==12 && m.walks==1);
  REQUIRE(!memcmp(m.host,m.gold,sizeof(m.host)));
  REQUIRE(!memcmp(m.memory,m.expected,sizeof(m.memory)));
  cases++;
 }
}
/* A sparse host address oracle: no 16 MiB allocation or modulo backing store
 * can hide a wrong physical address. Each lent byte is checked independently. */
static struct {
    uint32_t address[256];
    unsigned used, total, format, width;
    bool fragmented;
} high;
static unsigned high_pattern(uint32_t address)
{
    return (address ^ (address >> 8) ^ (address >> 16) ^ 0x5d) & 255;
}
static void high_scratch(void *opaque, uint32_t address, size_t len, bool dir,
                         dsp_dma_run_func fn, void *user)
{
    REQUIRE(opaque == &m && dir == m.to_host && len && high.used + len <= high.total);
    REQUIRE(address < 0x1000000 && len <= 0x1000000 - address);
    for (size_t i = 0; i < len; i++)
        REQUIRE(address + i == high.address[high.used + i]);
    while (len) {
        unsigned n = high.fragmented ? 1 + high.used % 13 : 32;
        if (n > len)
            n = len;
        uint8_t bytes[34];
        memset(bytes, 0xa5, sizeof(bytes));
        if (!dir)
            for (unsigned b = 0; b < n; b++)
                bytes[b + 1] = high_pattern(address + b);
        fn(user, bytes + 1, n);
        REQUIRE(bytes[0] == 0xa5 && bytes[n + 1] == 0xa5);
        if (dir)
            for (unsigned b = 0; b < n; b++) {
                unsigned at = high.used + b, index = at / high.width,
                         lane = at % high.width;
                uint32_t value = m.expected[0][0x200 + index];
                unsigned wanted = high.format == 1 ? (value >> (8 + lane * 8)) & 255
                                  : high.format == 2
                                      ? (lane ? (value >> ((lane - 1) * 8)) & 255 : 0)
                                      : (value >> (lane * 8)) & 255;
                REQUIRE(bytes[b + 1] == wanted);
            }
        high.used += n;
        address += n;
        len -= n;
    }
}
static uint32_t high_transfer(uint32_t base, uint32_t offset, uint32_t field,
                              unsigned bytes, unsigned buffer, unsigned format,
                              bool direct, bool dir, bool fragmented)
{
    init(0x200, 0, direct, dir, format == 1 ? 2 : 4);
    uint32_t *node = m.memory[0] + 0x100;
    node[0] = NODE_POINTER_EOL;
    node[1] = (format << 10) | (buffer << 5) | (dir ? 2 : 0) | 16 | (1 << 14);
    node[2] = bytes / m.size;
    node[3] = 0x200;
    node[4] = offset;
    node[5] = base;
    node[6] = field;
    memcpy(m.expected, m.memory, sizeof(m.memory));
    high.used = 0;
    high.total = bytes;
    high.format = format;
    high.width = m.size;
    high.fragmented = fragmented;
    const uint64_t address_space = 16777216;
    bool circular = buffer == 14;
    uint32_t cursor = offset % address_space;
    uint64_t ring = (((uint64_t)field + 1 + 3) / 4) * 4;
    if (circular)
        cursor -= cursor % 4;
    for (unsigned i = 0; i < bytes; i++) {
        high.address[i] = ((circular ? base : 0) + (uint64_t)cursor) % address_space;
        cursor++;
        if (cursor == address_space)
            cursor = 0;
        if (circular && cursor == ring)
            cursor = 0;
    }
    if (!dir)
        for (unsigned i = 0; i < bytes / m.size; i++) {
            uint32_t value = 0;
            if (format == 1) {
                value = (high_pattern(high.address[2 * i]) +
                         high_pattern(high.address[2 * i + 1]) * 256) *
                        256;
            } else {
                unsigned skip = format == 2;
                for (unsigned b = 0; b < 3; b++)
                    value |= high_pattern(high.address[4 * i + b + skip]) << (8 * b);
            }
            m.expected[0][0x200 + i] = value;
        }
    m.expected[0][0x104] = cursor;
    m.s.scratch_walk = high_scratch;
    dsp_dma_write(&m.s, DMA_NEXT_BLOCK, 0x100);
    dsp_dma_write(&m.s, DMA_CONTROL, DMA_CONTROL_ACTION_START);
    REQUIRE(high.used == bytes && !m.s.error);
    REQUIRE(m.memory[0][0x104] < 0x1000000);
    REQUIRE(!memcmp(m.memory, m.expected, sizeof(m.memory)));
    completion();
    cases++;
    return m.memory[0][0x104];
}
static void high_scratch_vectors(void)
{
    static const struct {
        uint32_t base, offset, field;
        unsigned bytes;
    } vectors[] = {
        {0xffe000, 0x1ff0, 0x7fff, 128}, /* physical address carries before cursor */
        {0x40100, 0xfffff0, 15, 128}, /* cursor carries, then re-enters small ring */
        {0, 0xfffff0, 15, 128},       /* both carries coincide */
        {0xfffffc, 0, 3, 128}, /* repeated ring wraps at top of address space */
        {0xffffff, 0, 3, 128}, /* physical split inside every 32-bit sample */
        {0x1234, 0xfffff0, 0xffffff, 128}, /* maximum encoded ring */
        {0x100, 0x800000, 0x7f,
         128},                  /* distinguishes signed32 offset from bus wrap */
        {0x200, 0x100, 7, 128}, /* outside ring stays linear, never initial modulo */
    };
    static const unsigned formats[] = {1, 2, 6}, aliases[] = {8, 9, 10, 11, 15};
    for (unsigned direct = 0; direct < 2; direct++)
        for (unsigned dir = 0; dir < 2; dir++)
            for (unsigned fragmented = 0; fragmented < 2; fragmented++)
                for (unsigned f = 0; f < 3; f++) {
                    for (unsigned v = 0; v < sizeof(vectors) / sizeof(*vectors); v++)
                        high_transfer(vectors[v].base, vectors[v].offset,
                                      vectors[v].field, vectors[v].bytes, 14,
                                      formats[f], direct, dir, fragmented);
                    for (unsigned a = 0; a < 5; a++) {
                        REQUIRE(high_transfer(0xabcdef, 0xfffffd, 0, 128, aliases[a],
                                              formats[f], direct, dir,
                                              fragmented) == 125);
                        REQUIRE(high_transfer(0xabcdef, 0xfffff0, 0, 128, aliases[a],
                                              formats[f], direct, dir,
                                              fragmented) == 112);
                    }
                    /* The captured GP node's cursor is exactly -3 ring lengths in 24
                     * bits. Its 261st +128 writeback reaches zero; the next kick is
                     * inside the ring. */
                    uint32_t offset = 0xff7d80;
                    for (unsigned kick = 0; kick < 262; kick++) {
                        offset = high_transfer(0x40100, offset, 0x2b7f, 128, 14,
                                               formats[f], direct, dir, fragmented);
                        REQUIRE(high.address[0] ==
                                (kick < 261 ? 0x37e80 + kick * 128 : 0x40100));
                        if (kick == 260)
                            REQUIRE(offset == 0);
                        if (kick == 261)
                            REQUIRE(offset == 128);
                    }
                }
}
int main(void)
{
 static const unsigned offsets[]={0x4000,0x4001,0x7FFF,0x200,0x1A00,0x2A00};
 static const unsigned formats[]={1,2,6},counts[]={0,1,7,31},buffers[]={0,1,2,3,8,9,10,11,14,15};
 for(unsigned o=0;o<6;o++)for(unsigned f=0;f<3;f++)for(unsigned sp=0;sp<3;sp++)for(unsigned direct=0;direct<2;direct++) {
  for(unsigned b=0;b<10;b++)for(unsigned n=0;n<4;n++) {
   transfer(offsets[o],sp,direct,formats[f],buffers[b],true,counts[n],false);
   if(buffers[b]>=8)transfer(offsets[o],sp,direct,formats[f],buffers[b],false,counts[n],false);
  }
  for(unsigned b=0;b<10;b++)transfer(offsets[o],sp,direct,formats[f],buffers[b],true,0,true);
 }
 static const unsigned unmapped_offsets[]={0x2000,0x27FF,0x3800,0x3FFF,0x8000,0xBFFF,0xC000,0xFFFFFF};
 for(unsigned i=0;i<8;i++)unmapped(unmapped_offsets[i]);
 chain_and_freeze();scratch_vectors();high_scratch_vectors();
 printf("DMA zero: %u transfers/mapped-hole cases; %u checks passed\n",cases,checks);
 return 0;
}
