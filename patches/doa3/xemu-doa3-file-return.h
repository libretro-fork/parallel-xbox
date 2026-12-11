/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Fresh return-stack proof; caller supplies current CPU/lifecycle authority. */
#ifndef NONMOTION_TERMINAL_RETURN_MEMORY_H
#define NONMOTION_TERMINAL_RETURN_MEMORY_H
#include "xemu-doa3-file-memory.h"
typedef struct {uint32_t thread,limit,base,S,count;uint64_t epoch;NonmotionMemorySegment segments[2];} NonmotionReturnStack;
static inline bool nonmotion_return_stack(Doa3ReadyMapTracker*t,const NonmotionMemoryProof*saved,uint32_t S,NonmotionReturnStack*out)
{
 NonmotionMemoryProof p={0};NonmotionReturnStack v={0};uint32_t thread2,base2,limit2,x;
 if(!t||!saved||!out||t->failed||!saved->epoch||saved->count>NMM_MAX||S<88||S>UINT32_MAX-24)return false;
 uint32_t saved_lo=UINT32_MAX;uint64_t saved_hi=0;
 for(unsigned i=0;i<saved->count;i++)if(saved->segments[i].owner==8&&!saved->segments[i].write&&!saved->segments[i].source){
  if(saved->segments[i].va<saved_lo)saved_lo=saved->segments[i].va;
  uint64_t end=(uint64_t)saved->segments[i].va+saved->segments[i].bytes;if(end>saved_hi)saved_hi=end;
 }
 if(saved_lo!=S-88||saved_hi!=(uint64_t)S+24)return false;
 p.epoch=t->cpu.epoch;
 /* Supported loaded4627 export104, not a guessed FS offset. */
 if(!nmm_word(t,0x80010000,&x)||(x&65535)!=0x5a4d||!nmm_word(t,0x8001003c,&x)||x!=0x100||
    !nmm_word(t,0x80010100,&x)||x!=0x4550||!nmm_word(t,0x80010134,&x)||x!=0x80010000||
    !nmm_word(t,0x80010178,&x)||x!=0x2c0||!nmm_word(t,0x800102d0,&x)||x!=1||
    !nmm_word(t,0x800102d4,&x)||x!=366||!nmm_word(t,0x800102dc,&x)||x!=0x2e8||
    !nmm_word(t,0x80010484,&x)||x!=0xa120)return false;
 const uint32_t pe_at[]={0x80010000,0x8001003c,0x80010100,0x80010134,0x80010178,0x800102d0,0x80010484};
 const unsigned pe_n[]={4,4,4,4,4,16,4};
 for(unsigned i=0;i<7;i++)if(!nmm_range(t,&p,pe_at[i],pe_n[i],1,false,true))return false;
 if(!doa3_file_asset_sources(doa3_ready_map_virtual,t))return false;
 for(unsigned i=0;i<sizeof(doa3_file_asset_guards)/sizeof(*doa3_file_asset_guards);i++)
  if(!nmm_range(t,&p,doa3_file_asset_guards[i].address,doa3_file_asset_guards[i].bytes,1,false,true))return false;
 for(unsigned i=0;i<sizeof(nmm_kernel)/sizeof(*nmm_kernel);i++){
  uint64_t h=UINT64_C(14695981039346656037);unsigned done=0;
  while(done<nmm_kernel[i].bytes){uint8_t b[128];unsigned k=nmm_kernel[i].bytes-done;if(k>128)k=128;
   if(!doa3_ready_map_virtual(t,nmm_kernel[i].address+done,b,k))return false;
   for(unsigned j=0;j<k;j++)h=(h^b[j])*UINT64_C(1099511628211);
   done+=k;
  }if(h!=nmm_kernel[i].hash)return false;
  if(!nmm_range(t,&p,nmm_kernel[i].address,nmm_kernel[i].bytes,1,false,true))return false;
 }
 for(unsigned i=0;i<sizeof(nmc_sources)/sizeof(*nmc_sources);i++)if(!nmm_range(t,&p,nmc_sources[i].address,nmc_sources[i].bytes,1,false,true))return false;
 for(unsigned i=0;i<sizeof(nmt_sources)/sizeof(*nmt_sources);i++)if(!nmm_range(t,&p,nmt_sources[i].address,nmt_sources[i].bytes,1,false,true))return false;

 if(!nmm_word(t,0x80035c04,&p.thread)||p.thread!=saved->thread||!p.thread||p.thread>UINT32_MAX-0x24||
    !nmm_word(t,p.thread+0x1c,&p.base)||p.base!=saved->base||!nmm_word(t,p.thread+0x20,&p.limit)||p.limit!=saved->limit||
    p.limit>=p.base||S-88<p.limit||(uint64_t)S+24>p.base)return false;
 unsigned before=p.count;
 if(!nmm_range(t,&p,S-88,112,8,true,false)||p.count-before>2)return false;
 v.count=p.count-before;
 for(unsigned i=0;i<v.count;i++)v.segments[i]=p.segments[before+i];
 /* Saved maps are numeric receipts only. Rewalk every restored byte now. */
 for(unsigned i=0;i<8;i++){
  uint32_t va=S-8+i,pa;bool found=false;
  if(!doa3_ready_map_translate(t,va,true,&pa))return false;
  for(unsigned j=0;j<saved->count;j++){
   const NonmotionMemorySegment*b=&saved->segments[j];
   if(b->owner==8&&!b->source&&va>=b->va&&(uint64_t)va<(uint64_t)b->va+b->bytes){
    if(pa!=b->pa+(va-b->va))return false;
    found=true;
   }
  }if(!found)return false;
 }
 for(unsigned i=before;i<p.count;i++){
  const NonmotionMemorySegment*b=&p.segments[i];
  for(unsigned j=0;j<before;j++)if(p.segments[j].source&&doa3_ready_map_overlap(b->pa,b->bytes,p.segments[j].pa,p.segments[j].bytes))return false;
  for(unsigned j=0;j<t->count;j++)if(t->protected_pages[j].role==1&&doa3_ready_map_overlap(b->pa,b->bytes,t->protected_pages[j].physical,4096))return false;
 }
 if(!nmm_word(t,0x80035c04,&thread2)||thread2!=p.thread||!nmm_word(t,p.thread+0x1c,&base2)||base2!=p.base||
    !nmm_word(t,p.thread+0x20,&limit2)||limit2!=p.limit||t->failed||t->cpu.epoch!=p.epoch)return false;
 v.thread=p.thread;v.base=p.base;v.limit=p.limit;v.S=S;v.epoch=p.epoch;*out=v;return true;
}
#endif
