/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
typedef bool (*Doa3Read)(void *,uint32_t,void *,unsigned);
static uint64_t doa3_fps_fingerprint(const uint8_t*b,unsigned n){uint64_t h=UINT64_C(14695981039346656037);for(unsigned i=0;i<n;i++){h^=b[i];h*=UINT64_C(1099511628211);}return h;}
#include "xemu-doa3-hair.h"
static uint8_t ram[0x800000];
static uint32_t unavailable;
static bool read_bytes(void*opaque,uint32_t a,void*out,unsigned n){(void)opaque;if(a==unavailable||a>sizeof(ram)||n>sizeof(ram)-a)return false;memcpy(out,ram+a,n);return true;}
static void image(unsigned mask,unsigned high){memset(ram,0,sizeof(ram));unavailable=UINT32_MAX;for(unsigned i=0;i<7;i++){const Doa3HairSite*s=&doa3_hair_helpers[i];if(mask&(1u<<i))memcpy(ram+s->address,s->bytes,s->size);else memset(ram+s->address,0x90,s->size);}memcpy(ram+0x42595,doa3_hair_caller[high],6);}
int main(void){unsigned cases=0;assert(sizeof(doa3_hair_helpers)/sizeof(doa3_hair_helpers[0])==7);
for(unsigned m=0;m<128;m++)for(unsigned high=0;high<2;high++){image(m,high);uint64_t before=doa3_fps_fingerprint(ram,sizeof(ram));bool expected=m==127||(!m&&!high);assert(doa3_hair_profile(read_bytes,NULL)==expected);assert(before==doa3_fps_fingerprint(ram,sizeof(ram)));cases++;}
for(unsigned pristine=0;pristine<2;pristine++)for(unsigned i=0;i<7;i++)for(unsigned j=0;j<doa3_hair_helpers[i].size;j++){image(pristine?0:127,0);ram[doa3_hair_helpers[i].address+j]^=1;assert(!doa3_hair_profile(read_bytes,NULL));cases++;}
for(unsigned high=0;high<2;high++)for(unsigned i=0;i<6;i++){image(127,high);ram[0x42595+i]^=1;assert(!doa3_hair_profile(read_bytes,NULL));cases++;}
for(unsigned i=0;i<8;i++){image(127,1);unavailable=i==7?0x42595:doa3_hair_helpers[i].address;assert(!doa3_hair_profile(read_bytes,NULL));cases++;}
printf("PASS %u whole strand-owner profiles, corruption/read refusals and read-only checks\n",cases);return 0;}
