/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Read-only necessary memory proof. Caller supplies CPU/lifecycle authority. */
#ifndef NONMOTION_TERMINAL_MEMORY_H
#define NONMOTION_TERMINAL_MEMORY_H
#include "xemu-doa3-file-conditions.h"
#include "xemu-doa3-ready-memory.h"
#define NMM_MAX 128u
typedef struct {uint32_t pa,bytes,owner,va;bool write,source;} NonmotionMemorySegment;
typedef struct {NonmotionCandidate candidate;uint32_t thread,limit,base,count;uint64_t epoch;NonmotionMemorySegment segments[NMM_MAX];} NonmotionMemoryProof;
static const struct {uint32_t address,bytes;uint64_t hash;} nmm_kernel[]={
 {0x16c510,61,UINT64_C(0x931ff51338d678bb)},
 {0x8001a120,6,UINT64_C(0x1b015a7a44bc6cec)},
 {0x80018bdc,25,UINT64_C(0x5cf2058f7a843686)},
 {0x80018e4b,177,UINT64_C(0x2baba8f9871c7835)},
 {0x80023394,101,UINT64_C(0x3acfcdc747816d3a)},
 {0x8001e840,42,UINT64_C(0x1b43b1b992610019)},
};
static inline bool nmm_range(Doa3ReadyMapTracker*t,NonmotionMemoryProof*p,uint32_t va,unsigned n,unsigned owner,bool write,bool source)
{
 if(!n||va>UINT32_MAX-(n-1))return false;
 while(n){uint32_t pa;uintptr_t h;unsigned k=4096-(va&4095);if(k>n)k=n;
  if(p->count==NMM_MAX||!doa3_ready_map_translate(t,va,write,&pa)||!doa3_ready_map_resolve(t,pa,k,write,&h))return false;
  p->segments[p->count++]=(NonmotionMemorySegment){pa,k,owner,va,write,source};va+=k;n-=k;
 }return true;
}
static inline bool nmm_word(Doa3ReadyMapTracker*t,uint32_t a,uint32_t*out)
{uint8_t b[4];if(!doa3_ready_map_virtual(t,a,b,4))return false;*out=doa3_ready_u32(b);return true;}
static inline bool nonmotion_terminal_memory(Doa3ReadyMapTracker*t,uint32_t U,const NonmotionCandidateExpected*e,const NonmotionFmvState*f,uint32_t S,NonmotionMemoryProof*out)
{
 NonmotionMemoryProof p={0};uint32_t thread2,limit2,base2,x;
 if(!t||!out||t->failed||S<88||S>UINT32_MAX-24)return false;
 p.epoch=t->cpu.epoch;
 if(!nonmotion_candidate_conditions(doa3_ready_map_virtual,t,U,e,f,&p.candidate)||!p.candidate.candidate_conditions)return false;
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
 if(!nmm_word(t,0x80035c04,&p.thread)||!p.thread||p.thread>UINT32_MAX-0x24||
    !nmm_word(t,p.thread+0x1c,&p.base)||!nmm_word(t,p.thread+0x20,&p.limit)||
    p.limit>=p.base||S-88<p.limit||(uint64_t)S+24>p.base)return false;
 uint32_t a[]={U,p.candidate.chain.M,p.candidate.chain.O,p.candidate.chain.F,p.candidate.B,0xb2562c,S-88,0x80035c04,p.thread+0x1c};
 unsigned n[]={0x34,0x40,8,0x14c,0x30,4,112,4,8};
 for(unsigned i=0;i<9;i++)if(!nmm_range(t,&p,a[i],n[i],i+2,false,false))return false;
 /* Map-only payload evidence: never read payload contents. */
 if(!nmm_range(t,&p,e->dest,e->bytes,11,false,false))return false;
 /* Exact mutable subranges; do not call all proof-read metadata immutable. */
 if(!nmm_range(t,&p,p.candidate.chain.M+1,3,3,true,false)||!nmm_range(t,&p,p.candidate.chain.M+0x34,4,3,true,false)||
    !nmm_range(t,&p,p.candidate.B+0xc,4,6,true,false)||!nmm_range(t,&p,0xb2562c,4,7,true,false)||
    !nmm_range(t,&p,S-88,88,8,true,false))return false;
 for(unsigned i=0;i<p.count;i++){
  NonmotionMemorySegment*b=&p.segments[i];
  for(unsigned j=0;j<i;j++){NonmotionMemorySegment*c=&p.segments[j];
   if(b->owner!=c->owner&&doa3_ready_map_overlap(b->pa,b->bytes,c->pa,c->bytes))return false;
  }
  if(b->write)for(unsigned j=0;j<t->count;j++)if(t->protected_pages[j].role==1&&doa3_ready_map_overlap(b->pa,b->bytes,t->protected_pages[j].physical,4096))return false;
 }
 /* Static pool VA pages are separate identities even when inactive. A
  * different pool VA page aliasing a mutable physical page is refused. */
 const uint32_t pool_lo[]={0xc07a40,0xc05ac0,0xb24ff0,0xbfa920,0xc09500};
 const uint32_t pool_hi[]={0xc08dc0,0xc064c0,0xb25130,0xbfdd00,0xc0c500};
 for(unsigned k=0;k<5;k++)for(uint32_t va=pool_lo[k]&~4095u;va<pool_hi[k];va+=4096){
  uint32_t pa;uintptr_t host;
  if(!doa3_ready_map_translate(t,va,false,&pa)||!doa3_ready_map_resolve(t,pa,4096,false,&host))return false;
  for(unsigned j=0;j<p.count;j++)if(p.segments[j].write&&
    (p.segments[j].pa&~4095u)==(pa&~4095u)&&(p.segments[j].va&~4095u)!=va)return false;
 }
 if(!nmm_word(t,0x80035c04,&thread2)||thread2!=p.thread||!nmm_word(t,p.thread+0x1c,&base2)||base2!=p.base||
    !nmm_word(t,p.thread+0x20,&limit2)||limit2!=p.limit||t->failed||t->cpu.epoch!=p.epoch)return false;
 *out=p;return true;
}
#endif
