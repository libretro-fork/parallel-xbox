/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../../patches/doa3/xemu-doa3-fps.h"
#include "../../patches/doa3/xemu-doa3-genra.h"
#include "../../patches/doa3/xemu-doa3-oscillator.h"
#include "../../patches/doa3/xemu-doa3-radial.h"
static uint8_t ram[0xa00000];
static bool read_ram(void*o,uint32_t a,void*b,unsigned n){(void)o;if(a>sizeof(ram)-n||n>4096-(a&4095))return false;memcpy(b,ram+a,n);return true;}
static void apply(const Doa3RadialPlan*p){for(unsigned i=0;i<p->count;i++)memcpy(ram+p->writes[i].address,p->writes[i].bytes,p->writes[i].size);}
static void put(uint32_t a,uint32_t v){memcpy(ram+a,&v,4);}
int main(int argc,char**argv){bool installed,preparing;Doa3RadialPlan p;
 for(unsigned i=0;i<DOA3_RADIAL_HELPERS;i++){memcpy(ram+doa3_radial_helpers[i].address-16,doa3_radial_prefixes[i],16);memset(ram+doa3_radial_helpers[i].address,0x90,doa3_radial_helpers[i].size);}
 for(unsigned i=0;i<4;i++)memcpy(ram+doa3_radial_sites[i].address,doa3_radial_sites[i].native,5);
 assert(doa3_radial_profile(read_ram,0,&installed)&&!installed);
 ram[0x484d74]=0x49;assert(doa3_radial_preparing(read_ram,0,120,&preparing)&&preparing);
 ram[0x484d74]=0x35;assert(doa3_radial_preparing(read_ram,0,120,&preparing)&&!preparing);
 unsigned sum=20;for(unsigned i=0;i<DOA3_RADIAL_HELPERS;i++)sum+=doa3_radial_helpers[i].size;assert(sum==DOA3_RADIAL_BYTES);
 if(argc==2){
    FILE *file = fopen(argv[1], "rb");
    assert(file);
    uint8_t header[0x400];
    assert(fread(header, 1, sizeof(header), file) == sizeof(header));
    assert(doa3_fps_u32(header) == 0x48454258);
    uint32_t base = doa3_fps_u32(header + 0x104);
    uint32_t count = doa3_fps_u32(header + 0x11c);
    uint32_t table = doa3_fps_u32(header + 0x120) - base;
    for (unsigned i = 0; i < count; i++) {
        uint8_t section[56];
        assert(!fseek(file, table + i * 56, SEEK_SET));
        assert(fread(section, 1, 56, file) == 56);
        uint32_t address = doa3_fps_u32(section + 4);
        uint32_t raw = doa3_fps_u32(section + 12);
        uint32_t size = doa3_fps_u32(section + 16);
        if (address >= sizeof(ram) || size > sizeof(ram) - address)
            continue;
        assert(!fseek(file, raw, SEEK_SET));
        assert(fread(ram + address, 1, size, file) == size);
    }
    fclose(file);


 ram[0x484d74]=0x49;assert(doa3_radial_supported(read_ram,0));
 put(0x480b70,1);put(0x4a0474,2);
 Doa3GenraPlan gp;assert(doa3_genra_plan(read_ram,0,true,&gp));
 for(unsigned i=0;i<gp.count;i++)memcpy(ram+gp.writes[i].address,gp.writes[i].bytes,gp.writes[i].size);
 Doa3OscillatorPlan op;assert(doa3_oscillator_plan(read_ram,0,120,&op));assert(op.count);
 for(unsigned i=0;i<op.count;i++)memcpy(ram+op.writes[i].address,op.writes[i].bytes,op.writes[i].size);
 assert(doa3_radial_supported(read_ram,0));
 assert(doa3_radial_plan(read_ram,0,true,&p));assert(p.count==DOA3_RADIAL_WRITES);apply(&p);
 assert(doa3_radial_supported(read_ram,0)&&doa3_radial_profile(read_ram,0,&installed)&&installed);
 assert(doa3_radial_plan(read_ram,0,false,&p)&&!p.count);assert(doa3_radial_plan(read_ram,0,true,&p)&&!p.count);
 put(0x492328,0);put(0x492334,0);put(0x49233c,3);put(0x492340,0);put(0x492344,0x3f800000);put(0x492388,0);
 put(0x492338,0x80000112);ram[0x49238c]=216;ram[0x49238d]=220;assert(doa3_radial_supported(read_ram,0));
  put(0x4937c8,16);put(0x4937d0,0x4923c8);assert(doa3_radial_supported(read_ram,0));
 put(0x4937d0,0x49230c);assert(!doa3_radial_supported(read_ram,0));
 put(0x4937c8,0);assert(doa3_radial_supported(read_ram,0));
 put(0x4937c8,17);assert(!doa3_radial_supported(read_ram,0));
 put(0x4937c8,16);put(0x4937d0,0x4923c8);
 /* Independent zoom setters do not change clock units, even if an axis is
  * unsupported by the positive-finite continuous transform. */
 put(0x49235c,0x7fc00000);put(0x492360,0);assert(doa3_radial_supported(read_ram,0));
 for(unsigned rate=60;rate<=120;rate+=30){ram[0x2fd55c]=rate;assert(doa3_radial_plan(read_ram,0,false,&p)&&!p.count);assert(doa3_radial_supported(read_ram,0));}
 const uint32_t bad[]={0x80000013,0x800000c0,0x80000100,0x80000200,0xffffffff};
 for(unsigned i=0;i<sizeof(bad)/sizeof(bad[0]);i++){put(0x492338,bad[i]);assert(!doa3_radial_supported(read_ram,0));}
 put(0x492338,0x80000112);ram[0x49238d]=221;assert(!doa3_radial_supported(read_ram,0));ram[0x49238d]=220;
  put(0x492388,1);assert(!doa3_radial_supported(read_ram,0));put(0x492388,0);
 put(0x492374,1);assert(!doa3_radial_supported(read_ram,0));put(0x492374,0);
 put(0x492370,1);assert(!doa3_radial_supported(read_ram,0));put(0x492370,UINT32_MAX);assert(doa3_radial_supported(read_ram,0));
 put(0x492370,0);put(0x492378,12345);assert(doa3_radial_supported(read_ram,0));
 put(0x492344,0x40000000);assert(!doa3_radial_supported(read_ram,0));put(0x492344,0x3f800000);
 put(0x492338,0);put(0x492334,5);put(0x49233c,1);assert(doa3_radial_supported(read_ram,0));
 for(unsigned i=0;i<DOA3_RADIAL_HELPERS;i++)for(unsigned k=0;k<doa3_radial_helpers[i].size;k++){uint32_t a=doa3_radial_helpers[i].address+k;ram[a]^=1;assert(!doa3_radial_supported(read_ram,0));ram[a]^=1;}
 for(unsigned i=0;i<sizeof(doa3_radial_source)/sizeof(doa3_radial_source[0]);i++)for(unsigned k=0;k<doa3_radial_source[i].size;k++){uint32_t a=doa3_radial_source[i].address+k;ram[a]^=1;assert(!doa3_radial_supported(read_ram,0));ram[a]^=1;}
 memcpy(ram+doa3_radial_sites[0].address,doa3_radial_sites[0].native,5);assert(!doa3_radial_supported(read_ram,0));
 }
 puts("PASS radial full epoch, exact immutable budget, source corruption and retained OFF");return 0;}
