/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include "../../patches/doa3/xemu-doa3-motion-bank.h"
#include "../../patches/doa3/xemu-doa3-startup-dvd.h"
static uint8_t ram[0xd00000];
static unsigned reads,fail_read;
static uint32_t u32(const void *p){uint32_t x;memcpy(&x,p,4);return x;}
static bool readmem(void *o,uint32_t a,void *b,unsigned n)
{
 (void)o;if(++reads==fail_read||a>=sizeof(ram)||n>sizeof(ram)-a||n>4096-(a&4095))return false;
 memcpy(b,ram+a,n);return true;
}
static void apply(const Doa3MotionBankPlan *p)
{for(unsigned i=0;i<p->count;i++)memcpy(ram+p->writes[i].address,p->writes[i].bytes,p->writes[i].size);}
int main(int argc,char **argv)
{
 assert(argc==2||argc==3);FILE *f=fopen(argv[1],"rb");assert(f);fseek(f,0,SEEK_END);long n=ftell(f);rewind(f);
 uint8_t *xbe=malloc((size_t)n);assert(xbe&&fread(xbe,1,(size_t)n,f)==(size_t)n);fclose(f);
 uint32_t base=u32(xbe+0x104),count=u32(xbe+0x11c),table=u32(xbe+0x120)-base;
 for(unsigned i=0;i<count;i++){
  const uint8_t *s=xbe+table+i*56;uint32_t va=u32(s+4),raw=u32(s+12),bytes=u32(s+16);
  assert(va<sizeof(ram)&&bytes<=sizeof(ram)-va&&raw<=(size_t)n&&bytes<=(size_t)n-raw);memcpy(ram+va,xbe+raw,bytes);
 }
 free(xbe);Doa3MotionBankPlan p;const uint32_t upper=0x85000000;
 assert(doa3_motion_bank_plan(readmem,NULL,upper,&p)&&p.count==3);
 assert(p.writes[0].address==DOA3_MOTION_BANK_CAVE&&p.writes[0].size==15);
 assert(p.writes[1].address==0x81cba&&p.writes[1].size==4&&u32(p.writes[1].bytes)==0x298000);
 assert(p.writes[2].address==DOA3_MOTION_BANK_CALL&&p.writes[2].size==5);
 if(argc==3){f=fopen(argv[2],"wb");assert(f&&fwrite(p.writes[0].bytes,1,15,f)==15);fclose(f);}
 unsigned total_reads=reads,refusals=0;
 for(unsigned i=1;i<=total_reads;i++){
  reads=0;fail_read=i;p.count=99;assert(!doa3_motion_bank_plan(readmem,NULL,upper,&p)&&!p.count);refusals++;
 }
 fail_read=0;
 const uint32_t invalid[]={0,0x84000000,0x84011000,0x84012001,0x87801000,0xffffffff};
 for(unsigned i=0;i<sizeof(invalid)/sizeof(*invalid);i++){reads=0;assert(!doa3_motion_bank_plan(readmem,NULL,invalid[i],&p)&&!p.count&&!reads);refusals++;}
 for(unsigned i=0;i<sizeof(doa3_motion_bank_sources)/sizeof(*doa3_motion_bank_sources);i++){
  for(unsigned j=0;j<doa3_motion_bank_sources[i].size;j++){
   uint32_t a=doa3_motion_bank_sources[i].address+j;ram[a]^=1;
   assert(!doa3_motion_bank_plan(readmem,NULL,upper,&p)&&!p.count);ram[a]^=1;refusals++;
  }
 }
 assert(doa3_motion_bank_plan(readmem,NULL,upper,&p));Doa3MotionBankPlan fresh=p;
 for(unsigned mask=1;mask<7;mask++){
  for(unsigned i=0;i<3;i++)if(mask&(1u<<i))memcpy(ram+fresh.writes[i].address,fresh.writes[i].bytes,fresh.writes[i].size);
  assert(!doa3_motion_bank_plan(readmem,NULL,upper,&p)&&!p.count);refusals++;
  memset(ram+DOA3_MOTION_BANK_CAVE,0x90,15);doa3_motion_bank_put32(ram+0x81cba,0x498000);
  memcpy(ram+DOA3_MOTION_BANK_CALL,"\x05\x00\x00\x08\x00",5);
 }
 apply(&fresh);assert(doa3_motion_bank_plan(readmem,NULL,upper,&p)&&!p.count);
 assert(!doa3_motion_bank_plan(readmem,NULL,upper+4096,&p)&&!p.count);refusals++;
 for(unsigned i=0;i<15;i++){
  ram[DOA3_MOTION_BANK_CAVE+i]^=1;assert(!doa3_motion_bank_plan(readmem,NULL,upper,&p)&&!p.count);
  ram[DOA3_MOTION_BANK_CAVE+i]^=1;refusals++;
 }
 assert(doa3_motion_bank_plan(readmem,NULL,upper,&p)&&!p.count);
 /* Fast I/O is already published at game entry. Its exact five owned sites
  * neither intersect nor need normalization in this recipe's source guards. */
 for(unsigned i=0;i<sizeof(doa3_startup_sites)/sizeof(*doa3_startup_sites);i++)
  memcpy(ram+doa3_startup_sites[i].address,doa3_startup_sites[i].owned,doa3_startup_sites[i].size);
 assert(doa3_motion_bank_plan(readmem,NULL,upper,&p)&&!p.count);
 printf("PASS motion-bank plan: pristine/owned/page-reader, full-source and mixed/read/base refusals %u\n",refusals);return 0;
}
