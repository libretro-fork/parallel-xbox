/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../../patches/doa3/xemu-doa3-fps.h"
#include "../../patches/doa3/xemu-doa3-genra.h"
static uint8_t ram[0xa00000];
static bool read_ram(void*o,uint32_t a,void*b,unsigned n){(void)o;if(a>sizeof(ram)-n||n>4096-(a&4095))return false;memcpy(b,ram+a,n);return true;}
static void apply(const Doa3GenraPlan*p){for(unsigned i=0;i<p->count;i++)memcpy(ram+p->writes[i].address,p->writes[i].bytes,p->writes[i].size);}
int main(int argc,char**argv){bool installed,preparing;Doa3GenraPlan p;
 for(unsigned i=0;i<29;i++){memcpy(ram+doa3_genra_helpers[i].address-16,doa3_genra_prefixes[i],16);memset(ram+doa3_genra_helpers[i].address,0x90,doa3_genra_helpers[i].size);}
 for(unsigned i=0;i<7;i++)memcpy(ram+doa3_genra_sites[i].address,doa3_genra_sites[i].native,doa3_genra_sites[i].size);
 assert(doa3_genra_profile(read_ram,0,&installed)&&!installed);
 ram[0x484d74]=0x49;assert(doa3_genra_preparing(read_ram,0,120,&preparing)&&preparing);
 ram[0x484d74]=0x34;assert(doa3_genra_preparing(read_ram,0,120,&preparing)&&!preparing);
 unsigned sum=36;for(unsigned i=0;i<29;i++)sum+=doa3_genra_helpers[i].size;assert(sum==DOA3_GENRA_BYTES);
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

 ram[0x484d74]=0x49;
 uint32_t legacy_negative=DOA3_GENRA_OWNED|1;memcpy(ram+DOA3_GENRA_COUNTER,&legacy_negative,4);assert(!doa3_genra_supported(read_ram,0));assert(!doa3_genra_plan(read_ram,0,true,&p));
 legacy_negative=0;memcpy(ram+DOA3_GENRA_COUNTER,&legacy_negative,4);
 assert(doa3_genra_supported(read_ram,0));assert(doa3_genra_plan(read_ram,0,true,&p));assert(p.count==DOA3_GENRA_WRITES);apply(&p);
 assert(doa3_genra_supported(read_ram,0)&&doa3_genra_profile(read_ram,0,&installed)&&installed);
 assert(doa3_genra_plan(read_ram,0,false,&p)&&!p.count);assert(doa3_genra_plan(read_ram,0,true,&p)&&!p.count);
 uint32_t bad=DOA3_GENRA_OWNED|DOA3_GENRA_LIMIT;memcpy(ram+DOA3_GENRA_COUNTER,&bad,4);assert(!doa3_genra_supported(read_ram,0));
 bad=DOA3_GENRA_OWNED|(DOA3_GENRA_LIMIT-1);memcpy(ram+DOA3_GENRA_COUNTER,&bad,4);assert(doa3_genra_supported(read_ram,0));
 bad=DOA3_GENRA_OWNED;memcpy(ram+DOA3_GENRA_COUNTER,&bad,4);assert(doa3_genra_supported(read_ram,0));
 ram[0x484d74]=0x34;bad=0xffffffff;memcpy(ram+DOA3_GENRA_COUNTER,&bad,4);assert(doa3_genra_supported(read_ram,0));ram[0x484d74]=0x49;assert(!doa3_genra_supported(read_ram,0));
 bad=0;memcpy(ram+DOA3_GENRA_COUNTER,&bad,4);assert(doa3_genra_plan(read_ram,0,false,&p)&&!p.count);
 for(unsigned i=0;i<29;i++)for(unsigned k=0;k<doa3_genra_helpers[i].size;k++){uint32_t a=doa3_genra_helpers[i].address+k;ram[a]^=1;assert(!doa3_genra_supported(read_ram,0));ram[a]^=1;}
 for(unsigned i=0;i<sizeof(doa3_genra_source)/sizeof(doa3_genra_source[0]);i++)for(unsigned k=0;k<doa3_genra_source[i].size;k++){uint32_t a=doa3_genra_source[i].address+k;ram[a]^=1;assert(!doa3_genra_supported(read_ram,0));ram[a]^=1;}
 memcpy(ram+doa3_genra_sites[0].address,doa3_genra_sites[0].native,doa3_genra_sites[0].size);assert(!doa3_genra_supported(read_ram,0));
 }
 puts("PASS RWcounter genra profile, exact budget, source corruption and retained OFF lifecycle");return 0;}
