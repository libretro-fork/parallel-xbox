/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#ifndef READY_MOTION_HEADER
#define READY_MOTION_HEADER "../../patches/doa3/xemu-doa3-ready-motion.h"
#endif
#include READY_MOTION_HEADER
static uint8_t *ram;
static uint32_t fail_at=UINT32_MAX;
static unsigned checks;
static void put(uint32_t a,uint32_t v,unsigned n)
{assert((uint64_t)a+n<=0x4000000);for(unsigned i=0;i<n;i++)ram[a+i]=v>>(i*8);}
static bool rd(void*o,uint32_t a,void*out,unsigned n)
{(void)o;if((uint64_t)a+n>0x4000000||(a<=fail_at&&(uint64_t)a+n>fail_at))return false;memcpy(out,ram+a,n);return true;}
static void source_init(void)
{
 for(unsigned i=0;i<sizeof(doa3_retain_source_spans)/sizeof(*doa3_retain_source_spans);i++)
  for(unsigned j=0;j<doa3_retain_source_spans[i].bytes;j++){uint32_t a=doa3_retain_source_spans[i].address+j;ram[a]=(uint8_t)(a*17+29);}
 for(unsigned i=0;i<sizeof(doa3_ready_flow_spans)/sizeof(*doa3_ready_flow_spans);i++)
  for(unsigned j=0;j<doa3_ready_flow_spans[i].bytes;j++){uint32_t a=doa3_ready_flow_spans[i].address+j;ram[a]=(uint8_t)(a*17+29);}
 for(unsigned i=0;i<sizeof(doa3_ready_motion_call_sources)/sizeof(*doa3_ready_motion_call_sources);i++)
  for(unsigned j=0;j<doa3_ready_motion_call_sources[i].bytes;j++){uint32_t a=doa3_ready_motion_call_sources[i].address+j;ram[a]=(uint8_t)(a*17+29);}
 static const uint32_t tables[]={0x30856a,0x3085d2,0x3086a2,0x30870a,0x30863a};
 for(unsigned cat=0;cat<5;cat++)for(unsigned c=0;c<26;c++)put(tables[cat]+c*4,doa3_retain_ids[cat][c],2);
}
static Doa3ReadyMotionContext setup(unsigned bank,unsigned cat,unsigned character)
{
 uint32_t id=doa3_retain_ids[cat][character],dest=0x86000000+bank*0x200000;
 memset(ram+0x1000000,0,96);memset(ram+0x4a1062,0,32);
 Doa3ReadyMotionContext c={0x7e720,0x1000000,0xf000,0x4a1062+bank*8,0x6000000,0x9b3000,11};
 put(c.sp,0x8007f,4);put(c.sp+4,id,4);put(c.sp+8,dest,4);put(c.sp+12,0x800b9,4);
 put(c.sp+16,id,4);put(c.sp+20,dest,4);put(c.sp+28,0x80783,4);
 put(c.sp+36,0xabcd0000|character,4);put(c.sp+40,0xdeadff00|bank,4);put(c.sp+44,0xef120000|cat,4);
 put(c.worker_item,2,1);put(c.worker_item+1,character,1);put(c.worker_item+3,cat,1);
 for(unsigned j=0;j<4;j++)put(0x488a28+j*4,0x86000000+j*0x200000,4);
 put(0x4a10c8,0x80070,4);put(0x48a528,3,1);put(0x480b70,1,1);put(0x4a0474,5,4);put(0x4a1048,1,1);
 put(0x5e5c4c,17,4);put(0x5e5a08+17*32,1,4);put(0x5e5a08+17*32+12,0x80200,4);
 put(0x5e5a28,1,4);put(0x5e5a34,0x79ce0,4);put(0x5e5a30,0x1100000,4);put(0x110000c,0x1101000,4);
 unsigned off[]={20,32,40,48,52,76},val[]={0x9e560,0x9e595,0x5e5a28,0x74cee,1,0x77c30};
 for(unsigned i=0;i<6;i++)put(0x1101000+off[i],val[i],4);
 for(unsigned task=5;task<=14;task++)put(0x5e5a08+task*32,0x31,4);
 /* Early-loading profile intentionally precedes actor-hide/UI stores. */
 put(0x484c9a,1,1);put(0x484d02,1,1);put(0x484c24,1,1);put(0x4705c2,0,1);
 return c;
}
static void refused(Doa3ReadyMotionContext*c)
{Doa3ReadyMotionProof p,old;memset(&p,0xa5,sizeof(p));old=p;assert(!doa3_ready_motion_caller(rd,NULL,c,&p));assert(!memcmp(&p,&old,sizeof(p)));checks++;}
static void source_faults(Doa3ReadyMotionContext*c,uint32_t a,unsigned n)
{
 for(unsigned j=0;j<n;j++){
  ram[a+j]^=1;refused(c);ram[a+j]^=1;fail_at=a+j;refused(c);fail_at=UINT32_MAX;
 }
}
int main(void)
{
 ram=calloc(1,0x4000000);assert(ram);source_init();unsigned positives=0;
 for(unsigned bank=0;bank<4;bank++)for(unsigned cat=0;cat<4;cat++)for(unsigned ch=0;ch<26;ch++){
  const Doa3RetainProfile*f=doa3_retain_profile(doa3_retain_ids[cat][ch]);if(!f)continue;
  Doa3ReadyMotionContext c=setup(bank,cat,ch);Doa3ReadyMotionProof p;
  assert(doa3_ready_motion_caller(rd,NULL,&c,&p));
  assert(p.asset==f->id&&p.bank==bank&&p.character==ch&&p.category==cat&&p.bank_word==(0xdeadff00|bank));
  assert(p.file_bytes==f->bytes&&p.rounded_bytes==((f->bytes+2047u)&~2047u)&&p.index_bytes==f->index_bytes);
  assert(p.loading_profile==DOA3_READY_LOADING_EARLY);positives++;
  c.worker_item++;refused(&c);c.worker_item--;
 }
 Doa3ReadyMotionContext c=setup(0,0,5);Doa3ReadyMotionProof p;
 for(unsigned i=0;i<sizeof(doa3_retain_source_spans)/sizeof(*doa3_retain_source_spans);i++)source_faults(&c,doa3_retain_source_spans[i].address,doa3_retain_source_spans[i].bytes);
 for(unsigned i=0;i<sizeof(doa3_ready_flow_spans)/sizeof(*doa3_ready_flow_spans);i++)source_faults(&c,doa3_ready_flow_spans[i].address,doa3_ready_flow_spans[i].bytes);
 for(unsigned i=0;i<sizeof(doa3_ready_motion_call_sources)/sizeof(*doa3_ready_motion_call_sources);i++)source_faults(&c,doa3_ready_motion_call_sources[i].address,doa3_ready_motion_call_sources[i].bytes);
 uint32_t values[]={c.sp,c.sp+4,c.sp+8,c.sp+12,c.sp+16,c.sp+20,c.sp+28,c.sp+36,c.sp+40,c.sp+44,
   c.worker_item,c.worker_item+1,c.worker_item+3,0x488a28,0x4a10c8,0x4a1048,0x4a0474,0x110104c};
 for(unsigned i=0;i<sizeof(values)/sizeof(*values);i++){ram[values[i]]^=1;refused(&c);ram[values[i]]^=1;fail_at=values[i];refused(&c);fail_at=UINT32_MAX;}
 for(unsigned task=5;task<=14;task++){put(0x5e5a08+task*32,0x11,4);refused(&c);put(0x5e5a08+task*32,0x21,4);assert(doa3_ready_motion_caller(rd,NULL,&c,&p));}
 put(0x1101030,0x74cef,4);refused(&c);put(0x1101030,0x74cee,4);
 put(c.sp,0x80030,4);refused(&c);put(c.sp,0x8007f,4);
 c.motion_bytes=0x9b2000;refused(&c);c.motion_bytes=0x800000;assert(doa3_ready_motion_caller(rd,NULL,&c,&p));
 c=setup(0,0,5);put(0x1101030,0x7e532,4);put(0x1101038,0x77ee9,4);refused(&c);
 put(0x484c9a,0,1);put(0x484d02,0,1);put(0x484c24,0,1);put(0x4705c2,255,1);
 assert(doa3_ready_motion_caller(rd,NULL,&c,&p)&&p.loading_profile==DOA3_READY_LOADING_LATE);
 free(ram);printf("MOT caller: %u exact profile/bank/category positives; %u source/frame/context refusals PASS\n",positives,checks);
}
