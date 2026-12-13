/* Actual production pool vs frozen original reference; read-only stable metadata transport seam.
 * Does not execute whole kernel/source attestation or establish BQL stability. */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "xemu-doa3-kernel-owners.h"
#include "doa3-pfn-pool-reference.inc"
static uint8_t pfns[DOA3_MM_BOOT_CAPACITY*4],meta[4096],code[4096],ptes[72];
static uint32_t lists[32][DOA3_MM_BOOT_CAPACITY/32+1],lengths[32];
static uint64_t checks,reads,fail_call,refills,readbytes;static uint32_t fail_addr=UINT32_MAX,cache_base;static unsigned cache_bytes;
static void put(uint8_t*p,uint32_t v){for(unsigned i=0;i<4;i++)p[i]=(uint8_t)(v>>(i*8));}
static uint32_t word(const uint8_t*p){return doa3_boot_u32(p);}
static uint32_t first(void){return 0x83ff0000u+DOA3_UPPER_FIRST_PFN*4u;}
static uint32_t end(void){return 0x83ff0000u+DOA3_UPPER_END_PFN*4u;}
static bool read_fixture(void*o,uint32_t a,void*out,size_t n){(void)o;reads++;
 if(reads==fail_call||((uint64_t)fail_addr>=a&&(uint64_t)fail_addr<a+n))return false;
 const uint8_t*src=NULL;
 if(a>=first()&&(uint64_t)a+n<=end()){
  src=pfns+(a-first());
  if(n==4&&(!(cache_bytes)||a<cache_base||a>cache_base+cache_bytes-4)){
   cache_base=a&~4095u;uint32_t limit=cache_base+4096;if(cache_base<first())cache_base=first();if(limit>end())limit=end();cache_bytes=limit-cache_base;refills++;readbytes+=cache_bytes;
  }
 }else if(a>=DOA3_UPPER_META&&(uint64_t)a+n<=DOA3_UPPER_META+4096)src=meta+(a-DOA3_UPPER_META);
 else if(a>=DOA3_UPPER_CODE&&(uint64_t)a+n<=DOA3_UPPER_CODE+4096)src=code+(a-DOA3_UPPER_CODE);
 else if(a>=0x84000000u&&(uint64_t)a+n<=0x84000000u+72)src=ptes+(a-0x84000000u);
 if(!src)return false;
 memcpy(out,src,n);return true;
}
static void reset_counter(void){reads=refills=readbytes=cache_bytes=cache_base=0;}
static uint32_t rng=1;static uint32_t random32(void){rng^=rng<<13;rng^=rng>>17;rng^=rng<<5;return rng;}
static void setup(unsigned order,bool fragmented,Doa3UpperLayout*o){memset(pfns,0,sizeof(pfns));memset(meta,0,sizeof(meta));memset(code,0,sizeof(code));memset(lengths,0,sizeof(lengths));
 *o=(Doa3UpperLayout){fragmented?0x4100000u:0,0x6000000u,0x9b3000};
 unsigned busy=0;
 for(uint32_t pfn=DOA3_UPPER_FIRST_PFN;pfn<DOA3_UPPER_END_PFN;pfn++){
  uint32_t pa=pfn*4096;bool b=(pa>=o->motion_physical&&pa<o->motion_physical+o->motion_bytes)||(o->cache_physical&&pa>=o->cache_physical&&pa<o->cache_physical+0x1010000);
  if(b){bool last=pa+4096==o->motion_physical+o->motion_bytes||(o->cache_physical&&pa+4096==o->cache_physical+0x1010000);put(pfns+(pfn-DOA3_UPPER_FIRST_PFN)*4,pa+3+(last?0x200:0));busy++;}
  else{unsigned color=pfn&31u;lists[color][lengths[color]++]=pfn;}
 }
 for(unsigned color=0;color<32;color++){
  unsigned n=lengths[color];
  if(order==1)for(unsigned i=0;i<n/2;i++){uint32_t v=lists[color][i];lists[color][i]=lists[color][n-1-i];lists[color][n-1-i]=v;}
  if(order==2)for(unsigned i=n;i>1;i--){unsigned k=random32()%i;uint32_t v=lists[color][i-1];lists[color][i-1]=lists[color][k];lists[color][k]=v;}
  uint32_t head=n?(lists[color][0]-color)>>4:0xfffe,tail=n?(lists[color][n-1]-color)>>4:0xfffe;put(meta+color*4,head|(tail<<16));
  for(unsigned i=0;i<n;i++){uint32_t prev=i?(lists[color][i-1]-color)>>4:0xfffe,next=i+1<n?(lists[color][i+1]-color)>>4:0xfffe;put(pfns+(lists[color][i]-DOA3_UPPER_FIRST_PFN)*4,next|(prev<<16));}
 }
 put(meta+0x80,DOA3_MM_BOOT_CAPACITY-busy);put(meta+0x84,DOA3_MM_BOOT_CAPACITY-busy);put(meta+0x88,busy);put(meta+0x8c,DOA3_UPPER_MAGIC);
 for(unsigned i=0;i<18;i++)put(ptes+i*4,0x04000000+i*4096+(i==17?0x401:0x403));
 fail_call=0;fail_addr=UINT32_MAX;
}
static uint64_t compare(const Doa3UpperLayout*o,bool expected,bool print){reset_counter();bool old=reference_pool(read_fixture,NULL,code,o);uint64_t oldreads=reads,oldrefills=refills,oldbytes=readbytes;reset_counter();bool new_=doa3_kernel_layout_pool(read_fixture,NULL,code,o);assert(old==new_&&old==expected);checks++;
 if(print)printf("static_metadata old_refills=%llu new_refills=%llu old_bytes=%llu new_bytes=%llu logical_reads=%llu/%llu\n",(unsigned long long)oldrefills,(unsigned long long)refills,(unsigned long long)oldbytes,(unsigned long long)readbytes,(unsigned long long)oldreads,(unsigned long long)reads);
 return oldreads;
}
int main(void){Doa3UpperLayout o;uint64_t positive_reads=0;
 for(unsigned fragmented=0;fragmented<2;fragmented++)for(unsigned order=0;order<3;order++){setup(order,fragmented,&o);positive_reads=compare(&o,true,true);
  /* Same graph, foreign declared owner: native run must still match owner. */
  uint32_t saved_motion=o.motion_physical;o.motion_physical=0x7000000;compare(&o,false,false);o.motion_physical=saved_motion;
  /* Canonical byte faults, not presumed identical failed prefixes. */
  for(uint32_t a=first();a<end();a+=4096){fail_addr=a;compare(&o,false,false);}fail_addr=UINT32_MAX;
  uint32_t head=word(meta),node=lists[0][0],at=(node-DOA3_UPPER_FIRST_PFN)*4,v=word(pfns+at);
  put(meta,head^1);compare(&o,false,false);put(meta,head);
  put(meta,(head&0xffff0000u)|0x8000u);compare(&o,false,false);put(meta,head);
  put(meta,(head&0xffff0000u)|0xfffeu);compare(&o,false,false);put(meta,head);
  put(meta,head^(1u<<16));compare(&o,false,false);put(meta,head);
  const uint32_t bad[]={0x8000u,1u,head&65535u};for(unsigned k=0;k<3;k++){put(pfns+at,(v&0xffff0000u)|bad[k]);compare(&o,false,false);put(pfns+at,v);}
  put(pfns+at,v^(1u<<16));compare(&o,false,false);put(pfns+at,v);
  uint32_t count=word(meta+0x80);put(meta+0x80,count-1);put(meta+0x84,count-1);compare(&o,false,false);put(meta+0x80,count);put(meta+0x84,count);
  put(pfns+at,v|1);compare(&o,false,false);put(pfns+at,v);
 }
 /* Every read ordinal faults on one positive ascending graph. Both bodies
  * consume the same number of required logical reads on success. */
 setup(0,false,&o);positive_reads=compare(&o,true,false);
 for(uint64_t f=1;f<=positive_reads;f++){fail_call=f;compare(&o,false,false);}fail_call=0;
 printf("PASS actual old/new graph controls=%llu (not runtimecoherence or walltime proof)\n",(unsigned long long)checks);return 0;}
