/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Actual save/attestor bodies, synthetic record bytes and explicit native
 * source/PFN/pointer adapters. No guest owner or live migration claim. */
#include <assert.h>
#include <stdio.h>
#include "patches/ngb/xemu-ngb-expansion-state.h"
typedef struct CPUX86State {unsigned dummy;} CPUX86State;
typedef struct CPUState {CPUX86State env;bool stopped;} CPUState;
typedef struct BlockBackend {unsigned dummy;} BlockBackend;
typedef struct Doa3StartupMemory {CPUState *cpu;} Doa3StartupMemory;
typedef struct NgbUpperRole {uint32_t physical;} NgbUpperRole;
typedef struct NgbPointerRuntime {CPUState *cpu;} NgbPointerRuntime;
typedef bool (*WordRead)(void *,uint32_t,uint32_t *);
#define X86_CPU(c) (c)
static CPUState cpu,other_cpu,*first_cpu=&cpu,*current_cpu;
static BlockBackend disc,other_disc,*ngb_ram_disc=&disc;
static bool locked,ngb_mm_empty_installed,ngb_ram_requested,ngb_ram_media,idle;
static uint64_t generation,foreign_generation,media_id;
static unsigned refs,mutation;
static uint32_t reservation_physical,reservation_bytes;
static bool bql_locked(void){return locked;}
static uint64_t xemu_ngb_retire_generation(void){return generation;}
static uint64_t xemu_doa3_retire_generation(void){return foreign_generation;}
static bool enabled,running,pending,ready,owned,ngb_ram_reduced,ngb_ram_bank_attempted;
static bool ngb_ram_move_seen,ngb_retiring_valid;
static unsigned ngb_ram_bank_stage,guard_fail,read_fail,reads,record_reads,pointer_calls,controls;
static uint32_t bank,bank_bytes;
static uint8_t records[255*32];
static const uint32_t physical=0x07f50000,lo=0x87f51000;
static uint32_t ldl_le_p(const uint8_t*p){return (uint32_t)ngb_xram_get(p,4);}
static uint16_t lduw_le_p(const uint8_t*p){return (uint16_t)ngb_xram_get(p,2);}
static void put(uint8_t*p,uint32_t v,unsigned n){ngb_xram_put(p,v,n);}
static bool ngb_ram_state_enabled(void){return enabled&&ngb_ram_requested&&ngb_ram_media;}
static bool runstate_is_running(void){return running;}
static uint64_t ngb_ram_state_disc_bytes(void){return 7825162240ULL;}
static bool xemu_ngb_expansion_pending(void){return pending;}
static bool xemu_ngb_kernel_ready(void){return ready;}
static bool xemu_ngb_expansion_reservation(uint32_t*p,uint32_t*n)
{if(!owned)return false;*p=reservation_physical;*n=reservation_bytes;return true;}
static int64_t blk_getlength(BlockBackend*d){assert(d==&disc&&refs==2);return 7825162240LL;}
static bool lr_disk_retain_metadata_owner(BlockBackend*d,uint64_t*out)
{assert(d==&disc&&refs==1);if(guard_fail==10)return false;refs++;*out=media_id;return true;}
static bool lr_disk_metadata_owner_current(BlockBackend*d,uint64_t media)
{assert(d==&disc&&refs==2);return guard_fail!=11&&media==media_id;}
static void blk_unref(BlockBackend*d){assert(d==&disc&&refs==2);refs--;}
static bool ngb_mm_context(CPUX86State*e){assert(e==&cpu.env);return guard_fail!=1&&!e->dummy;}
static bool ngb_reservation_identity(CPUX86State*e,uint32_t*out)
{assert(e==&cpu.env);*out=0x80011000;return guard_fail!=2;}
static bool ngb_ram_motion_source(CPUState*c){assert(c==&cpu);return guard_fail!=3;}
static bool ngb_ram_state_bank_source(CPUState*c,bool reduced)
{assert(c==&cpu&&reduced==ngb_ram_reduced);return guard_fail!=4;}
static bool ngb_ram_native_jobs_idle(CPUState*c){assert(c==&cpu);return guard_fail!=5&&idle;}
static bool ngb_mm_read(void*p,uint32_t va,void*out,size_t n)
{(void)p;(void)va;(void)out;(void)n;return false;}
static bool ngb_kernel_role_attest(bool(*read)(void*,uint32_t,void*,size_t),void*p,const NgbUpperRole*role)
{assert(read==ngb_mm_read&&((Doa3StartupMemory*)p)->cpu==&cpu&&role->physical==(owned?physical:0));return guard_fail!=6;}
static bool ngb_ram_state_lower(CPUState*c,const NgbExpansionState*s)
{assert(c==&cpu&&s->bank==bank&&s->bank_bytes==bank_bytes);return guard_fail!=7;}
static bool guest_ram(CPUState*c,uint32_t va,void*out,unsigned n,bool write)
{
 assert(c==&cpu&&!write);reads++;
 if(va==0xdb33e0){assert(n==sizeof(records));record_reads++;}
 if(reads==read_fail)return false;
 if(va==0xd21754){assert(n==8);put(out,bank,4);put((uint8_t*)out+4,bank_bytes,4);return true;}
 if(va==0xdb33e0){memcpy(out,records,n);return true;}
 assert(n==4);
 if(va==0xdb9974)put(out,bank+0x36b000,4);
 else if(va==0xdb9984)put(out,bank+(ngb_ram_reduced?0x36b000:0x41a000),4);
 else {assert(va==0xdb9ab4);put(out,bank+(ngb_ram_reduced?0x23b2000:0x2461000),4);}
 return true;
}
static bool ngb_ram_pointer_context_for(CPUState*c,BlockBackend*d,NgbPointerRuntime*out)
{assert(c==&cpu&&d==&disc&&refs==2);out->cpu=c;return guard_fail!=8;}
static bool ngb_ram_pointer_source(void*p,uint32_t a,uint32_t*out)
{(void)p;(void)a;(void)out;assert(false);return false;}
static bool ngb_ram_pointer_guest(void*p,uint32_t a,uint32_t*out)
{(void)p;(void)a;(void)out;assert(false);return false;}
static void mutate(void)
{
 if(mutation==1)generation++;
 if(mutation==2)foreign_generation++;
 if(mutation==3)media_id++;
 if(mutation==4)running=true;
 if(mutation==5)ngb_ram_bank_attempted=false;
 if(mutation==6)reservation_physical+=4096;
 if(mutation==7)first_cpu=&other_cpu;
 if(mutation==8)ngb_ram_disc=&other_disc;
 if(mutation==9)current_cpu=&cpu;
 if(mutation==10)idle=false;
 if(mutation==11)cpu.stopped=false;
 if(mutation==12)ngb_mm_empty_installed=true;
 if(mutation==13)cpu.env.dummy=1;
 if(mutation==14)ngb_ram_requested=false;
 if(mutation==15)ngb_ram_media=false;
}
static bool ngb_common_restored_pointers(WordRead source,WordRead guest,void*p,uint32_t base)
{assert(source==ngb_ram_pointer_source&&guest==ngb_ram_pointer_guest&&((NgbPointerRuntime*)p)->cpu==&cpu&&base==lo);pointer_calls++;mutate();return guard_fail!=9;}
static bool ngb_common_source_pointers(WordRead source,void*p)
{assert(source==ngb_ram_pointer_source&&((NgbPointerRuntime*)p)->cpu==&cpu);pointer_calls++;mutate();return guard_fail!=9;}
#include "ngb-state-records-actual.inc"
/* The fixture caller owns the same retained lend used by the real restore
 * caller. It releases only after the actual proof's last metadata consumer. */
static bool attest_claim(const NgbExpansionState*s,uint32_t*out)
{
 uint64_t media;assert(lr_disk_retain_metadata_owner(&disc,&media));
 bool valid=ngb_ram_state_memory(s,out,&disc);
 blk_unref(&disc);return valid;
}

static void common(unsigned slot)
{
 uint8_t*r=records+slot*32;put(r,lo,4);put(r+4,lo+0xa6800,4);
 put(r+16,65535,2);put(r+18,65535,2);put(r+20,77,2);r[26]=1;
}
static void reset(unsigned flags,unsigned slot)
{
 enabled=ready=locked=idle=ngb_ram_requested=ngb_ram_media=true;
 running=pending=ngb_retiring_valid=ngb_mm_empty_installed=false;first_cpu=&cpu;current_cpu=NULL;
 cpu.env.dummy=other_cpu.env.dummy=0;cpu.stopped=other_cpu.stopped=true;ngb_ram_disc=&disc;refs=1;mutation=0;
 generation=3;foreign_generation=5;media_id=7;reservation_physical=physical;reservation_bytes=0xb0000;
 owned=flags&2;ngb_ram_reduced=flags&4;ngb_ram_move_seen=ngb_ram_reduced;
 ngb_ram_bank_attempted=true;ngb_ram_bank_stage=3;
 bank=ngb_ram_reduced?0x81c1d000:0x81b6e000;bank_bytes=ngb_ram_reduced?0x23c3000:0x2472000;
 guard_fail=read_fail=reads=record_reads=pointer_calls=0;memset(records,0,sizeof(records));
 if(flags&8)common(slot);
}
static void refuses(void)
{
 NgbExpansionState out,before;memset(&out,0x5a,sizeof(out));memcpy(&before,&out,sizeof(out));
 assert(!ngb_ram_state_save(&out)&&!memcmp(&out,&before,sizeof(out))&&refs==1);controls++;
}
int main(void)
{
 const unsigned flags[]={1,3,7,15};NgbExpansionState state;
 for(unsigned f=0;f<4;f++)for(unsigned slot=0;slot<255;slot+=17){
  reset(flags[f],slot);assert(ngb_ram_state_save(&state));controls++;
  assert(state.flags==flags[f]&&state.common_slot==((flags[f]&8)?slot+1:0)&&
         record_reads==1&&pointer_calls==1&&reads==6&&refs==1);controls++;
  reads=record_reads=pointer_calls=0;
  assert(attest_claim(&state,NULL)&&record_reads==1&&pointer_calls==1);controls++;
 }
 reset(15,254);assert(ngb_ram_state_save(&state)&&state.common_slot==255);controls++;
 for(unsigned fail=1;fail<=6;fail++){reset(15,17);read_fail=fail;refuses();}
 for(unsigned fail=1;fail<=11;fail++){reset(15,17);guard_fail=fail;refuses();}
 for(unsigned fault=0;fault<8;fault++){
  reset(15,17);uint8_t*r=records+17*32;
  if(fault==0)put(r,lo+4,4);
  if(fault==1)put(r+4,lo+0xa6804,4);
  if(fault==2)put(r+20,78,2);
  if(fault==3)r[28]=1;
  if(fault==4)put(r+16,0,2);
  if(fault==5)put(r+18,0,2);
  if(fault==6)common(18);
  if(fault==7){common(18);put(records+18*32+20,90,2);}
  refuses();
 }
 reset(15,17);assert(ngb_ram_state_save(&state));state.common_slot++;
 pointer_calls=0;assert(!attest_claim(&state,NULL)&&!pointer_calls);controls++;
 state.common_slot=0;state.flags&=~NGB_XRAM_COMMON_ACTIVE;
 assert(!attest_claim(&state,NULL)&&!pointer_calls);controls++;
 uint32_t observed=0xdeadbeef;guard_fail=9;
 assert(!attest_claim(&state,&observed)&&observed==0xdeadbeef);controls++;
 guard_fail=0;state.flags|=NGB_XRAM_COMMON_ACTIVE;state.common_slot=18;
 assert(!attest_claim(&state,&observed)&&observed==0xdeadbeef);controls++;
 for(unsigned change=1;change<=15;change++) {reset(15,17);mutation=change;refuses();}
 reset(15,17);locked=false;refuses();assert(!reads);
 reset(15,17);current_cpu=&cpu;refuses();assert(!reads);
 reset(15,17);cpu.stopped=false;refuses();assert(!reads);
 reset(15,17);assert(!ngb_ram_state_save(NULL)&&!reads);controls++;
 printf("PASS %u actual save/attestor controls; one8160-byte record acquisition per save, exact restore claims\n",controls);
 return 0;
}
