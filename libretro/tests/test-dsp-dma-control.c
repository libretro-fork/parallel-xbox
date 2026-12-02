/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "hw/xbox/mcpx/apu/dsp/dsp.h"
#include "hw/xbox/mcpx/apu/dsp/dsp_dma_regs.h"
#define MIN(a,b) ((a)<(b)?(a):(b))
#define INTERRUPT_START_FRAME (1 << 1)
#define INTERRUPT_DMA_EOL (1 << 7)
static unsigned checks, walks, resets, payload_maps, memory_writes;
#define CHECK(x) do { if (!(x)) { fprintf(stderr,"DMA control line %u: %s\n",__LINE__,#x); exit(1); } checks++; } while(0)
#undef assert
#define assert(x) CHECK(x)
/* PRODUCTION DMA */
void dsp_set_halt_requested(DSPState *dsp, bool idle)
{ (void)dsp; (void)idle; }
uint32_t dsp_get_cycle_count(DSPState *dsp)
{ return dsp->core.cycle_count; }
/* PRODUCTION PERIPHERALS */
/* PRODUCTION RESET */
/* Minimal descriptor inspection, not a substitute for QEMU stream tests. */
typedef struct { size_t offset,size; } VMStateField;
typedef struct VMStateDescription {
 const char *name;int version_id,minimum_version_id;
 bool (*needed)(void *);int (*pre_load)(void *);
 const VMStateField *fields;
 const struct VMStateDescription * const *subsections;
} VMStateDescription;
#define VMSTATE_UINT32(f,t) {offsetof(t,f),sizeof(uint32_t)}
#define VMSTATE_BOOL(f,t) {offsetof(t,f),sizeof(bool)}
#define VMSTATE_END_OF_LIST() {0,0}
/* PRODUCTION MIGRATION */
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
{ CHECK(s==&dsp && s->dma.control==0 && s->dma.dma_read_count==0 && !s->dma.eol_held);resets++; }
static const DSPOps ops={.reset=backend_reset};
static void init(bool output)
{
 memset(&dsp,0,sizeof(dsp));memset(memory,0,sizeof(memory));memset(host,0,sizeof(host));walks=payload_maps=memory_writes=0;
 dsp.ops=&ops;dsp.interrupts=5;
 dsp.dma=(DSPDMAState){.mem_opaque=&dsp,.interrupt=dsp_dma_interrupt,.interrupt_opaque=&dsp,.mem_read=read_word,.mem_write=write_word,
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
static void held_completion(void)
{
 init(true);write_peripheral(&dsp,0xffffd6,3);write_peripheral(&dsp,0xffffd6,4);
 CHECK(!dsp.dma.eol && !dsp.dma.eol_held && !walks && read_peripheral(&dsp,0xffffc5)==5);
 init(true);start();write_peripheral(&dsp,0xffffc5,0x80);
 write_peripheral(&dsp,0xffffd6,3);write_peripheral(&dsp,0xffffd6,4);
 CHECK(!dsp.dma.eol && !dsp.dma.eol_held && walks==1 && read_peripheral(&dsp,0xffffc5)==5);
 for(unsigned dir=0;dir<2;dir++)for(unsigned phase=0;phase<3;phase++)
 for(unsigned stop=0;stop<2;stop++)for(unsigned acknowledge=0;acknowledge<2;acknowledge++) {
  init(dir);start();for(unsigned i=0;i<phase;i++)CHECK(control()==16);
  write_peripheral(&dsp,0xffffd6,3);
  CHECK(!dsp.dma.eol && dsp.dma.eol_held && walks==1);
  unsigned credit=dsp.dma.dma_read_count;
  for(unsigned i=0;i<4;i++) {
   write_peripheral(&dsp,0xffffd6,3);
   CHECK(read_peripheral(&dsp,0xffffc5)==5);
   CHECK(control()==24 && dsp.dma.dma_read_count==credit && walks==1);
  }
  /* Status W1C acknowledges published bits, not an unpublished completion. */
  if(acknowledge)write_peripheral(&dsp,0xffffc5,0x80);
  CHECK(!dsp.dma.eol && dsp.dma.eol_held);
  if(stop) { write_peripheral(&dsp,0xffffd6,2);CHECK(control()==8); }
  write_peripheral(&dsp,0xffffd6,4);
  CHECK(dsp.dma.eol && !dsp.dma.eol_held && walks==1);
  CHECK(read_peripheral(&dsp,0xffffc5)==0x85 && control()==0);
  write_peripheral(&dsp,0xffffc5,0x80);
  write_peripheral(&dsp,0xffffd6,4);
  CHECK(read_peripheral(&dsp,0xffffc5)==5 && !dsp.dma.eol && !dsp.dma.eol_held && walks==1);
 }
 /* Preserve the separate guard for legacy/inconsistent frozen states whose
  * visible latch is already set; direct completion observation cannot idle. */
 init(true);dsp.dma.eol=true;dsp.dma.control=24;dsp.dma.next_block=NODE_POINTER_EOL;
 dsp.dma.dma_read_count=1;DSPDMAState frozen=dsp.dma;
 dsp_dma_completion_seen(&dsp.dma);fields_equal(&frozen);
 /* Errors remain visible and independently acknowledged while EOL is held. */
 init(true);start();dsp.dma.error=true;write_peripheral(&dsp,0xffffd6,3);
 CHECK(read_peripheral(&dsp,0xffffc5)==0x405);
 write_peripheral(&dsp,0xffffc5,0x480);
 CHECK(read_peripheral(&dsp,0xffffc5)==5 && dsp.dma.eol_held);
 dsp_reset(&dsp);CHECK(!dsp.dma.eol_held && !dsp.dma.eol);
 write_peripheral(&dsp,0xffffd6,4);CHECK(read_peripheral(&dsp,0xffffc5)==5 && walks==1);
}
static size_t descriptor_copy(const VMStateDescription *v,DSPDMAState *dst,const DSPDMAState *src)
{
 size_t bytes=0;
 for(const VMStateField *f=v->fields;f->size;f++) {
  CHECK(f->offset<=sizeof(*src) && f->size<=sizeof(*src)-f->offset);
  memcpy((char *)dst+f->offset,(const char *)src+f->offset,f->size);bytes+=f->size;
 }
 return bytes;
}
static void held_state_descriptors(void)
{
 const VMStateDescription *v=&vmstate_vp_dsp_dma_state;
 CHECK(v->version_id==1 && v->minimum_version_id==1);
 CHECK(!strcmp(v->name,"mcpx-apu/dsp-state/dma"));
 const size_t offsets[]={offsetof(DSPDMAState,configuration),offsetof(DSPDMAState,control),
  offsetof(DSPDMAState,start_block),offsetof(DSPDMAState,next_block),offsetof(DSPDMAState,error),offsetof(DSPDMAState,eol)};
 for(unsigned i=0;i<6;i++) {
  CHECK(v->fields[i].offset==offsets[i]);CHECK(v->fields[i].size==(i<4?4:sizeof(bool)));
 }
 CHECK(!v->fields[6].size);
 CHECK(v->subsections[0]==&vmstate_vp_dsp_dma_read_count);
 CHECK(v->subsections[1]==&vmstate_vp_dsp_dma_eol_held && !v->subsections[2]);
 CHECK(!strcmp(v->subsections[1]->name,"mcpx-apu/dsp-state/dma/eol_held"));
 CHECK(v->subsections[1]->version_id==1 && v->subsections[1]->minimum_version_id==1);
 for(unsigned legacy=0;legacy<2;legacy++)for(unsigned phase=0;phase<3;phase++)for(unsigned dir=0;dir<2;dir++) {
  init(dir);start();for(unsigned i=0;i<phase;i++)CHECK(control()==16);
  write_peripheral(&dsp,0xffffd6,3);
  DSPDMAState saved=dsp.dma;
  /* Loading a stream without the subsection must clear stale live state.
   * Other owner callbacks and base fields are not touched by pre_load. */
  DSPDMAState expected=saved;expected.eol_held=false;
  CHECK(v->pre_load(&dsp.dma)==0);fields_equal(&expected);
  CHECK(descriptor_copy(v,&dsp.dma,&saved)==18);
  unsigned extensions=0;
  for(unsigned i=0;v->subsections[i];i++) {
   const VMStateDescription *sub=v->subsections[i];
   bool needed=sub->needed(&saved);
   CHECK(needed==(i==0?phase!=0:true));
   if(needed && !(legacy && i==1)) {
    CHECK(descriptor_copy(sub,&dsp.dma,&saved)==(i==0?4:sizeof(bool)));extensions++;
   }
  }
  CHECK(extensions==(phase?1u:0u)+(legacy?0u:1u));
  CHECK(dsp.dma.eol_held==!legacy);
  write_peripheral(&dsp,0xffffd6,4);CHECK(walks==1);
  CHECK(read_peripheral(&dsp,0xffffc5)==(legacy?5:0x85));
  if(legacy)for(unsigned i=phase;i<2;i++)CHECK(control()==16);
  CHECK(control()==0 && !dsp.dma.eol_held);
  write_peripheral(&dsp,0xffffc5,0x80);
  CHECK(!v->subsections[1]->needed(&dsp.dma));
 }
 /* Legacy base-only snapshots retain their published latch, including an
  * already-visible frozen completion; absence never invents held work. */
 for(unsigned visible=0;visible<2;visible++)for(unsigned frozen=0;frozen<2;frozen++) {
  init(true);dsp.dma.eol=visible;dsp.dma.control=frozen?24:16;
  dsp.dma.next_block=NODE_POINTER_EOL;DSPDMAState saved=dsp.dma;
  dsp.dma.eol_held=true;CHECK(v->pre_load(&dsp.dma)==0);
  CHECK(descriptor_copy(v,&dsp.dma,&saved)==18 && !dsp.dma.eol_held);
  CHECK(read_peripheral(&dsp,0xffffc5)==(visible?0x85:5));
  write_peripheral(&dsp,0xffffd6,4);
  CHECK(read_peripheral(&dsp,0xffffc5)==(visible?0x85:5));
  CHECK(!dsp.dma.eol_held && !walks);
 }
}
static uint32_t expected_cursor;
static void ordered_interrupt(void *opaque, uint32_t mask)
{
    CHECK(memory[20] == expected_cursor);
    dsp_dma_interrupt(opaque, mask);
}
static bool blocked_fifo(void *opaque, unsigned index, size_t len, bool dir)
{
    (void)opaque;
    (void)index;
    (void)len;
    (void)dir;
    return false;
}
static void node_interrupts(void)
{
    for (unsigned dir = 0; dir < 2; dir++)
        for (unsigned empty = 0; empty < 2; empty++)
            for (unsigned ignored = 0; ignored < 4; ignored++)
                for (unsigned sel = 0; sel < 4; sel++) {
                    init(dir);
                    dsp.interrupts = 0;
                    dsp.dma.interrupt = ordered_interrupt;
                    expected_cursor = empty ? 0 : 8;
                    memory[17] |= (sel << 2) | ((ignored & 1) << 9) |
                                  ((ignored >> 1) << 13) | 16;
                    if (empty)
                        memory[18] = 0;
                    start();
                    uint32_t bit = sel ? 1u << (3 + sel) : 0;
                    CHECK(dsp.interrupts == bit && dsp.dma.eol &&
                          !dsp.dma.error);
                    CHECK(walks == !empty && memory[20] == (empty ? 0 : 8));
                    CHECK(read_peripheral(&dsp, 0xffffc5) == (bit | 0x80));
                    write_peripheral(&dsp, 0xffffc5, 0x80);
                    CHECK(read_peripheral(&dsp, 0xffffc5) == bit);
                    write_peripheral(&dsp, 0xffffc5, bit);
                    CHECK(!read_peripheral(&dsp, 0xffffc5));
                }
    init(true);
    dsp.interrupts = 0;
    for (unsigned n = 0; n < 3; n++) {
        memcpy(memory + 16 + 8 * n, memory + 16, 7 * sizeof(*memory));
        memory[16 + 8 * n] = n == 2 ? NODE_POINTER_EOL : 24 + 8 * n;
        memory[17 + 8 * n] =
            (6 << 10) | (15 << 5) | 2 | (1 << 14) | ((n + 1) << 2);
    }
    start();
    CHECK(dsp.interrupts == 0x70 && walks == 3);
    write_peripheral(&dsp, 0xffffc5, 0x20);
    CHECK(dsp.interrupts == 0x50);
    init(true);
    dsp.interrupts = 0;
    dsp.dma.fifo_valid = blocked_fifo;
    memory[17] = (6 << 10) | (1 << 14) | 2 | (3 << 2);
    start();
    CHECK(!dsp.interrupts && !dsp.dma.eol && !walks &&
          dsp.dma.next_block == 16);
    init(true);
    dsp.interrupts = 0;
    memory[17] = (4 << 10) | (3 << 2) | (1 << 13);
    start();
    CHECK(dsp.dma.error && !dsp.interrupts && !walks);
}
int main(void)
{
 node_interrupts();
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
  frozen=dsp.dma;CHECK(read_peripheral(&dsp,0xffffc5)==5);fields_equal(&frozen);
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
  dsp.dma.start_block=8;dsp.dma.error=true;dsp.dma.eol=true;dsp.dma.eol_held=true;
  DSPDMAState expected=dsp.dma;expected.control=expected.dma_read_count=0;
  expected.eol_held=false;
  unsigned prior=resets;dsp_reset(&dsp);CHECK(resets==prior+1);fields_equal(&expected);
 }
 rejected_nodes();bounded_progress();held_completion();held_state_descriptors();
 printf("DSP DMA control: %u rejection/poll/ack/stop/no-op/reset/restore checks passed\n",checks);
 return 0;
}
