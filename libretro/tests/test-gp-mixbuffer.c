/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "hw/xbox/mcpx/apu/apu_regs.h"
typedef uint64_t hwaddr;
static unsigned checks,quiesces,dispatches,reads,writes,resets;
#define CHECK(x) do { if(!(x)) {fprintf(stderr,"GP mixbuffer line %u: %s\n",__LINE__,#x);exit(1);}checks++; }while(0)
#define assert(x) CHECK(x)
#define DPRINTF(...) ((void)0)
typedef struct { uint32_t x[0x1800],y[0x800],p[0x1000],mix[0x400];bool halted; } DSPState;
typedef struct { struct {DSPState *dsp;uint32_t regs[0x10000];} gp;
 struct {uint32_t gp_rst;} dsp_state; } MCPXAPUState;
static MCPXAPUState d;
static DSPState dsp;
static uint32_t saved_regs[0x10000],saved_mix[0x400];
enum { MCPX_APU_DSP_WRITE_GP };
static void lr_dsp_ownership_quiesce(void) {quiesces++;}
static uint32_t *word(DSPState *s,char space,uint32_t addr)
{
 CHECK(s==&dsp);
 if(space=='X') {
  if(addr>=0x1400 && addr<0x1800)return s->mix+addr-0x1400;
  if(addr>=0xc00 && addr<0x1000)return s->mix+addr-0xc00;
  CHECK(addr<0x1800);return s->x+addr;
 }
 if(space=='Y') {CHECK(addr<0x800);return s->y+addr;}
 CHECK(space=='P' && addr<0x1000);return s->p+addr;
}
static uint32_t dsp_read_memory(DSPState *s,char space,uint32_t addr)
{reads++;return *word(s,space,addr);}
static void dsp_write_memory(DSPState *s,char space,uint32_t addr,uint32_t value)
{writes++;*word(s,space,addr)=value;}
static void proc_rst_write(DSPState *s,uint32_t oldval,uint32_t value)
{CHECK(s==&dsp && oldval==d.dsp_state.gp_rst);(void)value;resets++;}
static void mcpx_apu_dsp_write(MCPXAPUState *s,uint32_t kind,hwaddr addr,uint32_t value);
/* PRODUCTION */
static void mcpx_apu_dsp_write(MCPXAPUState *s,uint32_t kind,hwaddr addr,uint32_t value)
{CHECK(s==&d && kind==MCPX_APU_DSP_WRITE_GP);dispatches++;gp_apply(s,addr,value);}
static void clear_counts(void) {quiesces=dispatches=reads=writes=resets=0;}
int main(void)
{
 for(unsigned reset=0;reset<16;reset++)for(unsigned halted=0;halted<2;halted++) {
  memset(&d,0,sizeof(d));memset(&dsp,0,sizeof(dsp));d.gp.dsp=&dsp;
  d.dsp_state.gp_rst=reset;dsp.halted=halted;
  for(unsigned i=0;i<0x10000;i++)d.gp.regs[i]=i^0x123456;
  for(unsigned i=0;i<0x400;i++)dsp.mix[i]=saved_mix[i]=(i*0x10307+7)&0xffffff;
  memcpy(saved_regs,d.gp.regs,sizeof(saved_regs));clear_counts();
  for(unsigned i=0;i<0x400;i++) {
   uint32_t address=0x5000+i*4;
   gp_write(&d,address,0xdeadbeef,4);
   CHECK(!quiesces && !dispatches && !reads && !writes && !resets);
   CHECK(d.dsp_state.gp_rst==reset && dsp.halted==!!halted);
   /* Simulate an already-admitted write, without trusting the front door. */
   gp_apply(&d,address,0xabcdef);
   CHECK(!writes && !dispatches);
   CHECK(dsp.mix[i]==saved_mix[i] && d.gp.regs[address]==saved_regs[address]);
   CHECK(gp_read(&d,address,4)==saved_mix[i]);
   CHECK(quiesces==1 && reads==1 && !writes && !dispatches);
   clear_counts();
  }
  CHECK(!memcmp(dsp.mix,saved_mix,sizeof(saved_mix)));
  CHECK(!memcmp(d.gp.regs,saved_regs,sizeof(saved_regs)));
  /* The internal owner and lower X alias stay writable and visible. */
  for(unsigned i=0;i<0x400;i++) {
   dsp_write_memory(&dsp,'X',0x1400+i,0x654321);
   CHECK(gp_read(&d,0x5000+i*4,4)==0x654321);
   clear_counts();gp_write(&d,(0xc00+i)*4,0x123456,4);
   CHECK(quiesces==1 && dispatches==1 && writes==1);
   CHECK(dsp.mix[i]==0x123456);clear_counts();
  }
  static const struct {uint32_t address,offset;char space;} neighbors[]={
   {0,0,'X'},{0x2ffc,0xbff,'X'}, {0x6000,0,'Y'}, {0x7ffc,0x7ff,'Y'},
   {0xa000,0,'P'},{0xdffc,0xfff,'P'}
  };
  for(unsigned i=0;i<sizeof(neighbors)/sizeof(*neighbors);i++) {
   clear_counts();gp_write(&d,neighbors[i].address,0x314159,4);
   CHECK(quiesces==1 && dispatches==1 && writes==1);
   CHECK(*word(&dsp,neighbors[i].space,neighbors[i].offset)==0x314159);
  }
  const uint32_t regs[]={0x4ffc,0x8000,0x9ffc,0xe000,0xfff8};
  for(unsigned i=0;i<sizeof(regs)/sizeof(*regs);i++) {
   clear_counts();gp_write(&d,regs[i],0x246810,4);
   CHECK(quiesces==1 && !dispatches && !writes);
   CHECK(gp_read(&d,regs[i],4)==0x246810);
  }
  clear_counts();gp_write(&d,0xfffc,3,4);
  CHECK(quiesces==1 && dispatches==1 && resets==1 && !writes);
  CHECK(d.dsp_state.gp_rst==3 && d.gp.regs[0xfffc]==3);
 }
 printf("GP mixbuffer: all 1024 aperture words, 16 reset controls, halted/running, admitted writes, aliases and neighbors; %u checks PASS\n",checks);
 return 0;
}
