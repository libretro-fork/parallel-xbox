/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../../patches/doa3/xemu-doa3-fps.h"
#include "../../patches/doa3/xemu-doa3-oscillator.h"
static uint8_t ram[0x1000000];static unsigned reads,fail;
static bool read_ram(void*o,uint32_t a,void*b,unsigned n){(void)o;reads++;if(reads==fail||n>sizeof(ram)||a>sizeof(ram)-n||n>4096-(a&4095))return false;memcpy(b,ram+a,n);return true;}
static void apply(const Doa3OscillatorPlan*p){for(unsigned i=0;i<p->count;i++)memcpy(ram+p->writes[i].address,p->writes[i].bytes,p->writes[i].size);}
int main(int argc,char**argv){
 bool installed,preparing;Doa3OscillatorPlan p;
 for(unsigned i=0;i<sizeof(doa3_oscillator_helpers)/sizeof(doa3_oscillator_helpers[0]);i++){uint32_t a=doa3_oscillator_helpers[i].address;memcpy(ram+a-16,doa3_oscillator_prefixes[i],16);memset(ram+a,0x90,doa3_oscillator_helpers[i].size);}
 memcpy(ram+0xebae7,doa3_oscillator_sites[0].native,6);assert(doa3_oscillator_profile(read_ram,0,&installed)&&!installed);
 unsigned sum=6;for(unsigned i=0;i<sizeof(doa3_oscillator_helpers)/sizeof(doa3_oscillator_helpers[0]);i++)sum+=doa3_oscillator_helpers[i].size;assert(sum==DOA3_OSCILLATOR_BYTES);
 if(argc==1){puts("PASS oscillator whole native profile/exact budget; original source requires --xbe");return 0;}
 assert(argc==2);FILE*f=fopen(argv[1],"rb");assert(f);uint8_t h[0x400];assert(fread(h,1,sizeof(h),f)==sizeof(h));uint32_t table=doa3_fps_u32(h+0x120)-doa3_fps_u32(h+0x104),count=doa3_fps_u32(h+0x11c);
 for(unsigned i=0;i<count;i++){uint8_t s[56];assert(!fseek(f,table+56*i,SEEK_SET));assert(fread(s,1,56,f)==56);uint32_t a=doa3_fps_u32(s+4),raw=doa3_fps_u32(s+12),n=doa3_fps_u32(s+16);if(a>=sizeof(ram)||n>sizeof(ram)-a)continue;assert(!fseek(f,raw,SEEK_SET));assert(fread(ram+a,1,n,f)==n);}fclose(f);
 ram[0x480b70]=1;ram[0x4a0474]=2;ram[0x48e611]=0;ram[0x484d74]=0x49;
 assert(doa3_oscillator_supported(read_ram,0));assert(doa3_oscillator_preparing(read_ram,0,120,&preparing)&&!preparing);
 Doa3GenraPlan g;assert(doa3_genra_plan(read_ram,0,true,&g));for(unsigned i=0;i<g.count;i++)memcpy(ram+g.writes[i].address,g.writes[i].bytes,g.writes[i].size);
 for(unsigned phase=0;phase<=4;phase++){ram[0x4a0474]=(uint8_t)phase;assert(doa3_oscillator_preparing(read_ram,0,120,&preparing)&&preparing);assert(doa3_oscillator_plan(read_ram,0,120,&p)&&p.count==DOA3_OSCILLATOR_WRITES);assert(doa3_oscillator_plan(read_ram,0,0,&p)&&!p.count);}
 ram[0x4a0474]=2;assert(doa3_oscillator_plan(read_ram,0,120,&p)&&p.count==DOA3_OSCILLATOR_WRITES);apply(&p);assert(doa3_oscillator_supported(read_ram,0));assert(doa3_oscillator_plan(read_ram,0,0,&p)&&!p.count);assert(doa3_oscillator_plan(read_ram,0,90,&p)&&!p.count);
 for(unsigned i=0;i<sizeof(doa3_oscillator_helpers)/sizeof(doa3_oscillator_helpers[0]);i++)for(unsigned k=0;k<doa3_oscillator_helpers[i].size+16;k++){uint32_t a=doa3_oscillator_helpers[i].address-16+k;ram[a]^=1;assert(!doa3_oscillator_supported(read_ram,0));ram[a]^=1;}
 for(unsigned i=0;i<sizeof(doa3_oscillator_source)/sizeof(doa3_oscillator_source[0]);i++)for(unsigned k=0;k<doa3_oscillator_source[i].size;k++){uint32_t a=doa3_oscillator_source[i].address+k;ram[a]^=1;assert(!doa3_oscillator_supported(read_ram,0));ram[a]^=1;}
 ram[doa3_genra_helpers[0].address]^=1;assert(!doa3_oscillator_supported(read_ram,0));ram[doa3_genra_helpers[0].address]^=1;
 memcpy(ram+0xebae7,doa3_oscillator_sites[0].native,6);assert(!doa3_oscillator_supported(read_ram,0));memcpy(ram+0xebae7,doa3_oscillator_sites[0].owned,6);
 reads=0;assert(doa3_oscillator_supported(read_ram,0));unsigned n=reads;for(unsigned i=1;i<=n;i++){fail=i;reads=0;assert(!doa3_oscillator_supported(read_ram,0));}fail=0;
 puts("PASS oscillator source/prefix/payload/dependency corruption, failed reads, native preparation and retained OFF");return 0;
}
