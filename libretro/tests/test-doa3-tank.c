/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../../patches/doa3/xemu-doa3-fps.h"
#include "../../patches/doa3/xemu-doa3-tank.h"
static uint8_t ram[0xa00000];
static bool read_ram(void*o,uint32_t a,void*b,unsigned n){(void)o;if(a>sizeof(ram)-n||n>4096-(a&4095))return false;memcpy(b,ram+a,n);return true;}
static void apply(const Doa3TankPlan*p){for(unsigned i=0;i<p->count;i++)memcpy(ram+p->writes[i].address,p->writes[i].bytes,p->writes[i].size);}
int main(int argc,char**argv){bool installed,preparing;Doa3TankPlan p;
 for(unsigned i=0;i<25;i++){memcpy(ram+doa3_tank_helpers[i].address-16,doa3_tank_prefixes[i],16);memset(ram+doa3_tank_helpers[i].address,0x90,doa3_tank_helpers[i].size);}
 for(unsigned i=0;i<2;i++)memcpy(ram+doa3_tank_sites[i].address,doa3_tank_sites[i].native,doa3_tank_sites[i].size);
 assert(doa3_tank_profile(read_ram,0,&installed)&&!installed);
 ram[0x484d74]=0x35;assert(doa3_tank_preparing(read_ram,0,120,&preparing)&&preparing);
 ram[0x484d74]=0x34;assert(doa3_tank_preparing(read_ram,0,120,&preparing)&&!preparing);
 unsigned sum=13;for(unsigned i=0;i<25;i++)sum+=doa3_tank_helpers[i].size;assert(sum==DOA3_TANK_BYTES);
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

 ram[0x484d74]=0x35;assert(doa3_tank_supported(read_ram,0));assert(doa3_tank_plan(read_ram,0,true,&p));assert(p.count==DOA3_TANK_WRITES);apply(&p);
 assert(doa3_tank_supported(read_ram,0)&&doa3_tank_profile(read_ram,0,&installed)&&installed);
 assert(doa3_tank_plan(read_ram,0,false,&p)&&!p.count);assert(doa3_tank_plan(read_ram,0,true,&p)&&!p.count);
 ram[0x890bc4]=0xff;ram[0x890bc5]=0xff;assert(!doa3_tank_plan(read_ram,0,false,&p));
 ram[0x484d74]=0x34;assert(doa3_tank_plan(read_ram,0,false,&p)&&!p.count);assert(doa3_tank_supported(read_ram,0));
 ram[0x484d74]=0x35;assert(!doa3_tank_plan(read_ram,0,false,&p));ram[0x890bc4]=ram[0x890bc5]=0;assert(doa3_tank_plan(read_ram,0,false,&p)&&!p.count);
 for(unsigned i=0;i<25;i++)for(unsigned k=0;k<doa3_tank_helpers[i].size;k++){uint32_t a=doa3_tank_helpers[i].address+k;ram[a]^=1;assert(!doa3_tank_supported(read_ram,0));ram[a]^=1;}
 for(unsigned i=0;i<sizeof(doa3_tank_source)/sizeof(doa3_tank_source[0]);i++)for(unsigned k=0;k<doa3_tank_source[i].size;k++){uint32_t a=doa3_tank_source[i].address+k;ram[a]^=1;assert(!doa3_tank_supported(read_ram,0));ram[a]^=1;}
 memcpy(ram+doa3_tank_sites[0].address,doa3_tank_sites[0].native,doa3_tank_sites[0].size);assert(!doa3_tank_supported(read_ram,0));
 }
 puts("PASS tank profile, exact budget, source corruption and retained OFF lifecycle");return 0;}
