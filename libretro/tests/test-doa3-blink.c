/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../../patches/doa3/xemu-doa3-fps.h"
#include "../../patches/doa3/xemu-doa3-blink.h"
static uint8_t ram[0x1000000];
static unsigned failures,reads;
static bool read_ram(void*o,uint32_t a,void*b,unsigned n){(void)o;reads++;if(failures&&reads==failures)return false;if(n>sizeof(ram)||a>sizeof(ram)-n||n>4096-(a&4095))return false;memcpy(b,ram+a,n);return true;}
static void put(uint32_t a,uint32_t v){memcpy(ram+a,&v,4);}
static void apply(const Doa3BlinkPlan*p){for(unsigned i=0;i<p->count;i++)memcpy(ram+p->writes[i].address,p->writes[i].bytes,p->writes[i].size);}
int main(int argc,char**argv){(void)doa3_round_wait;(void)doa3_round_transition_verified;(void)doa3_fmv_active_verified;(void)doa3_fish_apply;(void)doa3_wave_apply_controls;(void)doa3_wave_velocity;(void)doa3_wave_values;if(argc==1){bool installed;for(unsigned i=0;i<sizeof(doa3_blink_helpers)/sizeof(doa3_blink_helpers[0]);i++){uint32_t a=doa3_blink_helpers[i].address;unsigned n=doa3_blink_helpers[i].size;memcpy(ram+a-16,doa3_blink_prefixes[i],16);memset(ram+a,0x90,n);}for(unsigned i=0;i<4;i++)memcpy(ram+doa3_blink_sites[i].address,doa3_blink_sites[i].native,5);assert(doa3_blink_profile(read_ram,0,&installed)&&!installed);for(unsigned i=0;i<sizeof(doa3_blink_helpers)/sizeof(doa3_blink_helpers[0]);i++)memcpy(ram+doa3_blink_helpers[i].address,doa3_blink_helpers[i].bytes,doa3_blink_helpers[i].size);assert(!doa3_blink_profile(read_ram,0,&installed));for(unsigned i=0;i<4;i++)memcpy(ram+doa3_blink_sites[i].address,doa3_blink_sites[i].owned,5);assert(doa3_blink_profile(read_ram,0,&installed)&&installed);puts("PASS whole native/owned blink profiles; original source controls require --xbe");return 0;}assert(argc==2);FILE*f=fopen(argv[1],"rb");assert(f);uint8_t h[0x400];assert(fread(h,1,sizeof(h),f)==sizeof(h));assert(doa3_fps_u32(h)==0x48454258);uint32_t count=doa3_fps_u32(h+0x11c),table=doa3_fps_u32(h+0x120)-doa3_fps_u32(h+0x104);
 for(unsigned i=0;i<count;i++){uint8_t s[56];assert(!fseek(f,table+56*i,SEEK_SET));assert(fread(s,1,56,f)==56);uint32_t a=doa3_fps_u32(s+4),raw=doa3_fps_u32(s+12),n=doa3_fps_u32(s+16);if(a>=sizeof(ram)||n>sizeof(ram)-a)continue;assert(!fseek(f,raw,SEEK_SET));assert(fread(ram+a,1,n,f)==n);}fclose(f);
 ram[0x48e611]=0;ram[0x484d74]=0x3b;put(0x8ec220,0x868860);ram[0x8688f4]=0;ram[0x36aff8]=0x3b;ram[0x36aff9]=0;
 for(unsigned i=0;i<8;i++){put(0x39cc98+24*i,80);put(0x39cc9c+24*i,i&1);}
 Doa3BlinkPlan p;bool installed,preparing;assert(doa3_blink_supported(read_ram,0));assert(doa3_blink_profile(read_ram,0,&installed)&&!installed);assert(doa3_blink_preparing(read_ram,0,120,&preparing)&&preparing);
 assert(doa3_blink_plan(read_ram,0,0,&p)&&!p.count);assert(doa3_blink_plan(read_ram,0,120,&p)&&p.count==DOA3_BLINK_WRITES);unsigned bytes=0;for(unsigned i=0;i<p.count;i++){bytes+=p.writes[i].size;assert(p.writes[i].code&&p.writes[i].size<=15);}assert(bytes==DOA3_BLINK_BYTES);
 apply(&p);assert(doa3_blink_profile(read_ram,0,&installed)&&installed);assert(doa3_blink_supported(read_ram,0));assert(doa3_blink_plan(read_ram,0,0,&p)&&!p.count);assert(doa3_blink_plan(read_ram,0,90,&p)&&!p.count);
 for(unsigned i=0;i<8;i++)put(0x39cc98+24*i,0x80050050);
 assert(doa3_blink_supported(read_ram,0));put(0x39cc98,0x80060050);assert(!doa3_blink_supported(read_ram,0));put(0x39cc98,0x80050079);assert(!doa3_blink_supported(read_ram,0));put(0x39cc98,0x80050050);
 ram[0x8688f4]=1;assert(!doa3_blink_supported(read_ram,0));ram[0x8688f4]=0;put(0x8ec220,0x868861);assert(!doa3_blink_supported(read_ram,0));put(0x8ec220,0x868860);ram[0x36aff8]=0x35;assert(!doa3_blink_supported(read_ram,0));ram[0x36aff8]=0x3b;
 for(unsigned i=0;i<sizeof(doa3_blink_helpers)/sizeof(doa3_blink_helpers[0]);i++)for(unsigned k=0;k<16;k++){uint32_t a=doa3_blink_helpers[i].address-16+k;ram[a]^=1;assert(!doa3_blink_supported(read_ram,0));ram[a]^=1;}
 for(unsigned i=0;i<sizeof(doa3_blink_helpers)/sizeof(doa3_blink_helpers[0]);i++)for(unsigned k=0;k<doa3_blink_helpers[i].size;k++){uint32_t a=doa3_blink_helpers[i].address+k;ram[a]^=1;assert(!doa3_blink_supported(read_ram,0));ram[a]^=1;}
 for(unsigned i=0;i<sizeof(doa3_blink_source)/sizeof(doa3_blink_source[0]);i++)for(unsigned k=0;k<doa3_blink_source[i].size;k++){uint32_t a=doa3_blink_source[i].address+k;ram[a]^=1;assert(!doa3_blink_supported(read_ram,0));ram[a]^=1;}
 /* Released post-RET padding may belong to another validated owner. */
 memset(ram+0xde6a8,0xcc,8);assert(doa3_blink_supported(read_ram,0));memset(ram+0xde6a8,0x90,8);
 for(unsigned i=0;i<4;i++){uint32_t a=doa3_blink_sites[i].address;memcpy(ram+a,doa3_blink_sites[i].native,5);assert(!doa3_blink_supported(read_ram,0));memcpy(ram+a,doa3_blink_sites[i].owned,5);}
 reads=0;assert(doa3_blink_supported(read_ram,0));unsigned total=reads;for(unsigned i=1;i<=total;i++){failures=i;reads=0;assert(!doa3_blink_supported(read_ram,0));}failures=0;
 puts("PASS blink exact budget, whole profile, every source/payload byte, mapping faults, bank binding, typed epochs and retained OFF");return 0;}
