/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include "../../patches/doa3/xemu-doa3-motion-disc.h"
static uint8_t dvd[0x800000];
static unsigned reads,fail_read,largest;
static uint64_t bytes_read;
static bool read_disc(void *opaque,uint64_t at,void *out,unsigned n)
{
 (void)opaque;reads++;bytes_read+=n;if(n>largest)largest=n;
 if(reads==fail_read||at>sizeof(dvd)||n>sizeof(dvd)-at)return false;
 memcpy(out,dvd+at,n);return true;
}
static void put32(uint8_t *p,uint32_t v){doa3_motion_bank_put32(p,v);}
static void reset_counts(void){reads=largest=0;bytes_read=0;fail_read=0;}
static void init(const char *path)
{
 FILE *f=fopen(path,"rb");assert(f);fseek(f,0,SEEK_END);long n=ftell(f);rewind(f);assert(n==0x3bf000);
 assert(fread(dvd+80*2048,1,(size_t)n,f)==(size_t)n);fclose(f);
 uint8_t *v=dvd+65536;memcpy(v,"MICROSOFT*XBOX*MEDIA",20);memcpy(v+2028,v,20);put32(v+20,40);put32(v+24,128);
 /* Two-node search exercises the right-child route and ASCII case folding. */
 uint8_t *node=dvd+40*2048;node[2]=16;node[13]=7;memcpy(node+14,"abc.bin",7);
 node+=64;put32(node+4,80);put32(node+8,(uint32_t)n);node[13]=11;memcpy(node+14,"DeFaUlT.XbE",11);
}
static void expect_bad(unsigned *refusals)
{assert(!doa3_motion_disc_eligible(read_disc,NULL,sizeof(dvd)));(*refusals)++;}
static uint32_t file_offset(uint32_t va)
{
 const uint8_t *x=dvd+80*2048;
 for(unsigned i=0;i<14;i++){
  const uint8_t *s=x+0x348+i*56;uint32_t v=doa3_motion_disc_u32(s+4),raw=doa3_motion_disc_u32(s+12),n=doa3_motion_disc_u32(s+16);
  if(va>=v&&va-v<n)return raw+va-v;
 }
 abort();
}
int main(int argc,char **argv)
{
 assert(argc==2);init(argv[1]);assert(doa3_motion_disc_eligible(read_disc,NULL,sizeof(dvd)));
 unsigned total=reads,refusals=0;uint64_t total_bytes=bytes_read;
 assert(total<100&&total_bytes<12000&&largest==2048);
 for(unsigned i=1;i<=total;i++){reset_counts();fail_read=i;expect_bad(&refusals);}reset_counts();
 assert(!doa3_motion_disc_eligible(NULL,NULL,sizeof(dvd)));refusals++;
 assert(!doa3_motion_disc_eligible(read_disc,NULL,65536));refusals++;
 assert(!doa3_motion_disc_eligible(read_disc,NULL,80*2048+0x3bf000-1));refusals++;
 uint8_t *v=dvd+65536,*first=dvd+40*2048,*node=first+64,*x=dvd+80*2048;
 for(unsigned at=0;at<2048;at++)if(at<20||at>=2028){v[at]^=1;expect_bad(&refusals);v[at]^=1;}
 const uint32_t bad_sizes[]={0,13,8*1024*1024+1,0xffffffff};
 for(unsigned i=0;i<sizeof(bad_sizes)/sizeof(*bad_sizes);i++){put32(v+24,bad_sizes[i]);expect_bad(&refusals);}put32(v+24,128);
 put32(v+20,0xffffffff);expect_bad(&refusals);put32(v+20,40);
 node[2]=16;node[13]=3;memcpy(node+14,"abc",3);expect_bad(&refusals); /* cycle */
 node[2]=0;node[13]=11;memcpy(node+14,"DeFaUlT.XbE",11);
 node[13]=0;expect_bad(&refusals);node[13]=255;expect_bad(&refusals);node[13]=11;
 first[2]=255;first[3]=255;expect_bad(&refusals);first[2]=16;first[3]=0;
 uint8_t original_directory[128];memcpy(original_directory,first,128);
 put32(v+24,8192);
 for(unsigned i=0;i<65;i++){
  uint8_t *q=first+i*64;memset(q,0,64);unsigned child=(i+1)*16;
  q[2]=(uint8_t)child;q[3]=(uint8_t)(child>>8);q[13]=7;memcpy(q+14,"abc.bin",7);
 }
 reset_counts();expect_bad(&refusals);assert(reads==129); /* 64 nodes, not 65. */
 memcpy(first,original_directory,128);put32(v+24,128);reset_counts();
 node[12]=0x10;expect_bad(&refusals);node[12]=0;
 put32(node+4,0xffffffff);expect_bad(&refusals);put32(node+4,80);
 put32(node+8,0x3be800);expect_bad(&refusals);put32(node+8,0x3bf000);
 for(unsigned i=0;i<0x658;i++){x[i]^=1;expect_bad(&refusals);x[i]^=1;}
 for(unsigned i=0;i<sizeof(doa3_motion_bank_sources)/sizeof(*doa3_motion_bank_sources);i++){
  for(unsigned j=0;j<doa3_motion_bank_sources[i].size;j++){
   uint32_t at=file_offset(doa3_motion_bank_sources[i].address+j);x[at]^=1;expect_bad(&refusals);x[at]^=1;
  }
 }
 /* A source file containing the complete owned recipe must not arm a fresh
  * boot, even though its unchanged metadata still describes the same title. */
 Doa3MotionDiscImage image={.read=read_disc,.disc_bytes=sizeof(dvd),.file_offset=80*2048,.file_bytes=0x3bf000,.count=14};
 for(unsigned i=0;i<14;i++){
  const uint8_t *s=x+0x348+i*56;image.sections[i]=(Doa3MotionDiscSection){doa3_motion_disc_u32(s+4),doa3_motion_disc_u32(s+8),doa3_motion_disc_u32(s+12),doa3_motion_disc_u32(s+16)};
 }
 uint8_t check[4];
 assert(!doa3_motion_disc_va_read(&image,0,check,4));
 assert(!doa3_motion_disc_va_read(&image,0x81c00,check,0));
 assert(!doa3_motion_disc_va_read(&image,0xffffffff,check,4));
 assert(!doa3_motion_disc_va_read(&image,0xc00000,check,4)); /* .data BSS tail. */
 assert(!doa3_motion_disc_file_read(&image,0x3bf000,check,4));
 refusals+=5;
 Doa3MotionBankPlan plan;assert(doa3_motion_bank_plan(doa3_motion_disc_va_read,&image,0x87800000,&plan)&&plan.count==3);
 for(unsigned i=0;i<plan.count;i++)memcpy(x+file_offset(plan.writes[i].address),plan.writes[i].bytes,plan.writes[i].size);
 assert(doa3_motion_bank_plan(doa3_motion_disc_va_read,&image,0x87800000,&plan)&&!plan.count);
 expect_bad(&refusals);
 printf("PASS motion-disc eligibility: %u refusals, bounded original check %u reads/%llu bytes/max%u, pristine-only\n",refusals,total,(unsigned long long)total_bytes,2048u);return 0;
}
