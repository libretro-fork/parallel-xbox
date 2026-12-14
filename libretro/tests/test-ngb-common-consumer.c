/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Actual consumer body; CPU, kernel, reads and graph-proof adapters are synthetic.
 * Real 6613-word normalization and live hit coverage are qualified separately. */
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define CHECK(x) do { if(!(x)) exit(100); } while(0)
typedef uint32_t target_ulong;
enum { R_EAX,R_ECX,R_EDX,R_EBX,R_ESP,R_EBP,R_ESI,R_EDI,CPU_NB_REGS };
typedef struct SegmentCache {uint32_t selector,base,limit,flags;} SegmentCache;
typedef struct CPUX86State {
 target_ulong regs[8],eip,eflags,cc_dst,cc_src,cc_src2,cr[5];
 uint32_t cc_op,hflags,hflags2;int32_t df;SegmentCache segs[6];
} CPUX86State;
typedef struct CPUState {CPUX86State env;} CPUState;
typedef struct BlockBackend {int id;} BlockBackend;
#define X86_CPU(c) (c)
#define NGB_COMMON_ROLE_BYTES UINT32_C(0xb0000)
#define NGB_COMMON_FILE_BYTES UINT32_C(681152)
typedef bool (*NgbPointerWordRead)(void *,uint32_t,uint32_t *);
static bool ngb_common_source_pointers(NgbPointerWordRead read,void *opaque);
static CPUState cpu,*first_cpu=&cpu,*current_cpu=&cpu;
static BlockBackend backend,*ngb_ram_disc=&backend;
static bool ngb_ram_reduced,ngb_ram_move_seen,ngb_ram_media,locked,owner,reserved;
static uint64_t generation,foreign_generation;
static uint32_t physical,role_bytes,native_root,bank,upper,end;
static uint32_t payload[NGB_COMMON_FILE_BYTES/4],original_payload[NGB_COMMON_FILE_BYTES/4];
static uint8_t records[255][32];
static unsigned reads,graph_reads,stops,mutation;
static const uint8_t opcode[]={0x66,0x81,0xfe,0x40,0x1f,0x7d,0x13,0xa1,0x74,0x99,0xdb,0x00,0x81,0xee,0xa0,0x0f,0x00,0x00,0x0f,0xbf,0xd6,0x8b,0x04,0x90,0x5e,0xc3};
static uint8_t source[sizeof(opcode)];
static uint32_t ldl_le_p(const void *p){const uint8_t*b=p;return (uint32_t)b[0]|(uint32_t)b[1]<<8|(uint32_t)b[2]<<16|(uint32_t)b[3]<<24;}
static uint16_t lduw_le_p(const void *p){return (uint16_t)ldl_le_p(p);}
static void put32(void *p,uint32_t v){memcpy(p,&v,4);}
static bool bql_locked(void){return locked;}
static bool ngb_mm_context(CPUX86State *e){return owner&&e->cr[3]==0xf000;}
static uint64_t xemu_ngb_retire_generation(void){return generation;}
static uint64_t xemu_doa3_retire_generation(void){return foreign_generation;}
static bool xemu_ngb_expansion_reservation(uint32_t*p,uint32_t*n){*p=physical;*n=role_bytes;return reserved;}
static bool ngb_ram_move_bounds(CPUState*c,uint32_t*lo,uint32_t*hi,uint32_t*b,uint32_t*last)
{(void)c;*lo=upper;*hi=upper+0xaf000;*b=bank;*last=end;return owner;}
static void ngb_ram_bank_stop(CPUState*c,const char*reason){(void)c;(void)reason;stops++;}
static bool guest_ram(CPUState*c,uint32_t a,void*out,unsigned n,bool write)
{
 CHECK(c==&cpu&&!write);reads++;
 if(a==0x18ea04&&n==sizeof(source)){memcpy(out,source,n);return true;}
 if(a==0xdb9974&&n==4){put32(out,native_root);return true;}
 if(a>=0xdb33e0&&a<0xdb33e0+sizeof(records)&&n==32&&(a-0xdb33e0)%32==0){memcpy(out,records[(a-0xdb33e0)/32],n);return true;}
 if(a>=0x87f51000&&a<=0x87f51000+NGB_COMMON_FILE_BYTES-4&&n==4&&(a&3)==0){
  graph_reads++;
  if(graph_reads==500){
   if(mutation==1)generation++;
   if(mutation==2)foreign_generation++;
   if(mutation==3)cpu.env.cr[3]^=0x1000;
   if(mutation==4)cpu.env.segs[4].base++;
   if(mutation==5)cpu.env.cc_src++;
   if(mutation==6)cpu.env.hflags2++;
   if(mutation==7)bank+=4096;
   if(mutation==8)owner=false;
   if(mutation==9)memcpy(records[110],records[108],32);
   if(mutation==10)records[108][28]=1;
   if(mutation==11)source[0]^=1;
   if(mutation==12)native_root+=4096;
   if(mutation==13)cpu.env.regs[R_ECX]++;
   if(mutation==14)physical-=4096;
   if(mutation==15)ngb_ram_disc=NULL;
   if(mutation==16)return false;
   if(mutation==17)cpu.env.eip++;
   if(mutation==18)cpu.env.eflags^=0x400;
   if(mutation==19)cpu.env.df=-cpu.env.df;
   if(mutation==20)end-=4096;
  }
  memcpy(out,(uint8_t*)payload+a-0x87f51000,4);return true;
 }
 return false;
}
/* Exercise the real offset reader and notifying-read seam without assets.
 * This adapter models a successful/failed graph proof, not its hash algorithm. */
static bool ngb_common_source_pointers(NgbPointerWordRead read,void *opaque)
{
 for(unsigned i=0;i<600;i++){uint32_t v;if(!read(opaque,0,&v)||v!=0x1020)return false;}
 return true;
}
/* Diagnostic printing is not part of the consumer behavior under test. */
#define fprintf(...) ((void)0)
#include "patches/ngb/xemu-ngb-common-consumer.inc"
#undef fprintf
static void reset(void)
{
 memset(&cpu,0,sizeof(cpu));memset(records,0,sizeof(records));memcpy(source,opcode,sizeof(source));
 first_cpu=current_cpu=&cpu;ngb_ram_disc=&backend;
 ngb_ram_reduced=ngb_ram_move_seen=ngb_ram_media=locked=owner=reserved=true;
 generation=17;foreign_generation=29;physical=0x7f50000;role_bytes=0xb0000;
 bank=0x81c1d000;native_root=bank+0x36b000;upper=0x87f51000;end=bank+0x23b2000;
 for(unsigned i=0;i<8;i++)cpu.env.regs[i]=0x12340000+i;
 cpu.env.regs[R_EAX]=native_root;cpu.env.regs[R_ESI]=4720;
 cpu.env.eip=0x18ea10;cpu.env.cr[3]=0xf000;cpu.env.eflags=0x202;cpu.env.cc_src=0x245;cpu.env.cc_dst=12;cpu.env.cc_src2=7;cpu.env.cc_op=3;cpu.env.df=1;
 cpu.env.segs[4].base=0xdead0000;
 put32(records[108],upper);put32(records[108]+4,upper+0xa6800);put32(records[108]+16,0xffffffff);records[108][20]=77;records[108][26]=1;
 reads=graph_reads=stops=mutation=0;memcpy(payload,original_payload,sizeof(payload));
}
static void refuse(void)
{
 static uint32_t payload_before[NGB_COMMON_FILE_BYTES/4];memcpy(payload_before,payload,sizeof(payload));
 uint32_t original_eax=cpu.env.regs[R_EAX];
 CHECK(ngb_ram_common_consumer(&cpu,0x18ea10));CHECK(stops==1);CHECK(cpu.env.regs[R_EAX]==original_eax);
 CHECK(!memcmp(payload,payload_before,sizeof(payload)));
}
int main(void)
{
 original_payload[0]=0x87f52020;
 unsigned cases=0;
 const uint32_t ids[]={4000,4720,7999,0x12341270};
 for(unsigned i=0;i<4;i++){reset();cpu.env.regs[R_ESI]=ids[i];NgbConsumerCpu before=ngb_consumer_cpu(&cpu.env);CHECK(ngb_ram_common_consumer(&cpu,0x18ea10));CHECK(!stops&&cpu.env.regs[R_EAX]==upper&&graph_reads==600);before.regs[R_EAX]=upper;NgbConsumerCpu after=ngb_consumer_cpu(&cpu.env);CHECK(!memcmp(&before,&after,sizeof(before)));CHECK(!memcmp(payload,original_payload,sizeof(payload)));cases++;}
 reset();ngb_ram_reduced=false;CHECK(!ngb_ram_common_consumer(&cpu,0x18ea10)&&!reads&&!stops);cases++;
 reset();CHECK(!ngb_ram_common_consumer(&cpu,0x18ea0b)&&!reads&&!stops);cases++;
 for(unsigned i=1;i<=20;i++){reset();mutation=i;refuse();cases++;}
 for(unsigned i=0;i<18;i++){
  reset();switch(i){case 0:reserved=false;break;case 1:owner=false;break;case 2:ngb_ram_move_seen=false;break;case 3:locked=false;break;case 4:current_cpu=NULL;break;case 5:cpu.env.eip++;break;case 6:cpu.env.regs[R_ESI]=3999;break;case 7:cpu.env.regs[R_ESI]=8000;break;case 8:cpu.env.regs[R_EAX]++;break;case 9:role_bytes-=4096;break;case 10:source[7]^=1;break;case 11:memcpy(records[110],records[108],32);break;case 12:records[108][20]=78;break;case 13:records[108][26]=0;break;case 14:records[108][28]=1;break;case 15:records[108][4]^=1;break;case 16:records[108][16]=0;break;case 17:payload[0]^=4;break;}
  refuse();cases++;
 }
 reset();NgbConsumerGraph graph={&cpu,upper};uint32_t output=0x12345678;
 CHECK(!ngb_consumer_offset(NULL,0,&output)&&output==0x12345678);cases++;
 CHECK(!ngb_consumer_offset(&graph,1,&output)&&output==0x12345678);cases++;
 CHECK(!ngb_consumer_offset(&graph,NGB_COMMON_FILE_BYTES,&output)&&output==0x12345678);cases++;
 graph.base=UINT32_MAX-1;CHECK(!ngb_consumer_offset(&graph,0,&output)&&output==0x12345678);cases++;
 printf("PASS actual consumer body %u controls\n",cases);return 0;
}
