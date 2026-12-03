/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Synthetic source metadata only; production guard/control logic is unchanged.
 * This is not a replacement for the optional original-USA/RAM proof. */
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>
#include <stdio.h>
typedef bool(*Doa3Read)(void*,uint32_t,void*,unsigned);
static uint32_t doa3_fps_u32(const uint8_t*b){return(uint32_t)b[0]|(uint32_t)b[1]<<8|(uint32_t)b[2]<<16|(uint32_t)b[3]<<24;}
static uint64_t doa3_fps_fingerprint(const uint8_t*b,unsigned n){uint64_t h=UINT64_C(14695981039346656037);for(unsigned i=0;i<n;i++)h=(h^b[i])*UINT64_C(1099511628211);return h;}
#include "xemu-doa3-camera-period.h"
static uint8_t ram[0xa00000];static uint32_t fail_address=UINT32_MAX;
static bool read_ram(void*o,uint32_t a,void*b,unsigned n){(void)o;if(n>sizeof(ram)||a>sizeof(ram)-n||(a<=fail_address&&(uint64_t)a+n>fail_address))return false;memcpy(b,ram+a,n);return true;}
static void put(uint32_t a,uint32_t v){memcpy(ram+a,&v,4);}
int main(void){
 memset(ram,0x90,sizeof(ram));
 for(unsigned i=0;i<5;i++)put(doa3_particle_callers[i].address,doa3_particle_callers[i].original);
 const uint8_t period[]={0x8b,0x8b,0x84,0,0,0},dispatch[]={0xff,0x14,0x8d,0xb0,0x8c,0x2e,0};memcpy(ram+0x34a90,period,6);memcpy(ram+0x34a9e,dispatch,7);put(0x32815,0x4a0d94);
 assert(doa3_particle_supported(read_ram,0));assert(doa3_camera_period_supported(read_ram,0));
 unsigned overlaps=0;
 for(unsigned i=0;i<sizeof(doa3_particle_helpers)/sizeof(doa3_particle_helpers[0]);i++){
  uint32_t a=doa3_particle_helpers[i].address;unsigned n=doa3_particle_helpers[i].size;memcpy(ram+a,doa3_particle_helpers[i].bytes,n);
  for(unsigned j=0;j<sizeof(doa3_camera_period_source)/sizeof(doa3_camera_period_source[0]);j++){uint32_t b=doa3_camera_period_source[j].address;unsigned m=doa3_camera_period_source[j].size;if((uint64_t)a+n>b&&(uint64_t)b+m>a)overlaps++;}
 }
 assert(overlaps>=2);for(unsigned i=0;i<5;i++)put(doa3_particle_callers[i].address,doa3_particle_callers[i].patched);
 assert(doa3_particle_supported(read_ram,0));assert(doa3_camera_period_supported(read_ram,0));
 ram[0x154700]^=1;assert(!doa3_camera_period_supported(read_ram,0));ram[0x154700]^=1;
 for(unsigned i=0;i<sizeof(doa3_particle_helpers)/sizeof(doa3_particle_helpers[0]);i++){
  uint32_t a=doa3_particle_helpers[i].address;ram[a]^=1;assert(!doa3_camera_period_supported(read_ram,0));ram[a]^=1;
  ram[a-1]^=1;assert(!doa3_camera_period_supported(read_ram,0));ram[a-1]^=1;
 }
 for(unsigned i=0;i<5;i++){uint32_t a=doa3_particle_callers[i].address;ram[a]^=1;assert(!doa3_camera_period_supported(read_ram,0));ram[a]^=1;}
 /* Native callers with the complete retained helper epoch remain valid. */
 for(unsigned i=0;i<5;i++)put(doa3_particle_callers[i].address,doa3_particle_callers[i].original);
 assert(doa3_camera_period_supported(read_ram,0));
 fail_address=doa3_particle_helpers[0].address;assert(!doa3_camera_period_supported(read_ram,0));fail_address=UINT32_MAX;
 assert(doa3_camera_period_supported(read_ram,0));puts("PASS synthetic camera/particle full-owner overlap, arbitrary source/remote corruption, mapping refusal and retained OFF");return 0;
}
