/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Reuse the independent typed PFN/color fixture, NOT a mock attestor. */
/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include "patches/doa3/xemu-doa3-kernel-owners.h"
static struct {
    uint8_t extent[0x12000],image[4096],pdes[4096];
    unsigned reads;
} f;
static bool read_fixture(void *p,uint32_t a,void *out,size_t n)
{
    (void)p;f.reads++;
    if(a>=0x84000000 && (uint64_t)a+n<=0x84012000) {
        memcpy(out,f.extent+(a-0x84000000),n);return true;
    }
    if(a>=0xc0300000 && (uint64_t)a+n<=UINT64_C(0xc0301000)) {
        memcpy(out,f.pdes+(a-0xc0300000),n);return true;
    }
    return false;
}
static void put(uint32_t a,uint32_t v)
{assert(a>=0x84000000 && a<=0x84012000-4);doa3_upper_u32(f.extent+(a-0x84000000),v);}
static uint32_t packed(uint32_t pfn){return (pfn>>4)&0xfffe;}
static void init(Doa3UpperLayout owners,bool early_pdes)
{
    memset(&f,0,sizeof(f));memset(f.image,0xcc,sizeof(f.image));
    memcpy(f.image+0x800,doa3_kernel_boot_guest,sizeof(doa3_kernel_boot_guest));
    memcpy(f.extent+0x11000,f.image,4096);
    for(unsigned i=0;i<18;i++)put(0x84000000+i*4,0x04000000+i*4096+(i==17?0x461:0x463));
    unsigned allocated=(owners.cache_physical?0x1010:0)+owners.motion_bytes/4096;
    bool occupied[0x8000]={0};
    const uint32_t bases[]={owners.cache_physical,owners.motion_physical};
    const unsigned counts[]={0x1010,owners.motion_bytes/4096};
    for(unsigned i=0;i<2;i++)if(bases[i])for(unsigned k=0;k<counts[i];k++)occupied[(bases[i]>>12)+k]=true;
    unsigned end=DOA3_UPPER_END_PFN;
    /* Independent typed fixture: each color is an ascending chain, encoded
     * from PFN numbers. It does not execute or reimplement the boot stub. */
    for(unsigned color=0;color<32;color++) {
        uint32_t first=0,last=0,previous=0xfffe;
        for(uint32_t pfn=DOA3_UPPER_FIRST_PFN;pfn<end;pfn++) {
            if((pfn&31)!=color || occupied[pfn])continue;
            if(!first)first=pfn;
            if(last)put(0x83ff0000+last*4,(packed(pfn))|((uint32_t)previous<<16));
            previous=last?packed(last):0xfffe;last=pfn;
        }
        if(!first)put(DOA3_UPPER_META+color*4,0xfffefffe);
        else {put(0x83ff0000+last*4,0xfffe|((uint32_t)previous<<16));
            put(DOA3_UPPER_META+color*4,packed(first)|(packed(last)<<16));}
    }
    for(unsigned i=0;i<2;i++)if(bases[i])for(unsigned k=0;k<counts[i];k++) {
        uint32_t pfn=(bases[i]>>12)+k;
        put(0x83ff0000+pfn*4,pfn*4096+0x63+(k==counts[i]-1?0x200:0));
    }
    put(DOA3_UPPER_META+0x80,DOA3_MM_BOOT_CAPACITY-allocated);
    put(DOA3_UPPER_META+0x84,DOA3_MM_BOOT_CAPACITY-allocated);
    put(DOA3_UPPER_META+0x88,allocated);
    put(DOA3_UPPER_META+0x8c,DOA3_UPPER_MAGIC);
    doa3_upper_u32(f.pdes+0xc00,0xf063);
    for(unsigned i=0;i<32;i++)doa3_upper_u32(f.pdes+0x800+i*4,
        early_pdes?i*0x400000+0xe3:0x03ff0000+i*4096+0x67);
}
#include "patches/doa3/xemu-doa3-kernel-owners.h"


static unsigned fail_at,calls;
static bool fault_read(void *p,uint32_t a,void*out,size_t n)
{if(++calls==fail_at)return false;return read_fixture(p,a,out,n);}
int main(void)
{
    const Doa3UpperLayout cases[]={{0,0,0},{0x06000000,0,0},{0,0x07800000,0x800000},
        {0x06000000,0x07800000,0x800000},{0,0x07600000,DOA3_UPPER_RETAIN_BYTES},
        {0x06000000,0x07600000,DOA3_UPPER_RETAIN_BYTES}};
    for(unsigned c=0;c<6;c++) {
        init(cases[c],false);assert(doa3_kernel_layout_pool(read_fixture,NULL,f.image,&cases[c]));
        Doa3UpperOwners old={cases[c].cache_physical,cases[c].motion_physical};
        assert(doa3_kernel_owners_pool(read_fixture,NULL,f.image,&old)==(c<4));
    }
    Doa3UpperLayout both=cases[5],bad=both;
    init(both,false);
    const uint32_t wrong[]={0,0x800000,0x9b2000,0x9b4000,UINT32_MAX};
    for(unsigned i=0;i<5;i++){bad=both;bad.motion_bytes=wrong[i];assert(!doa3_kernel_layout_pool(read_fixture,NULL,f.image,&bad));}
    bad=both;bad.motion_physical=0;assert(!doa3_kernel_layout_valid(&bad));
    bad=both;bad.motion_physical+=4096;assert(!doa3_kernel_layout_pool(read_fixture,NULL,f.image,&bad));
    bad=both;bad.motion_physical=0x06001000;assert(!doa3_kernel_layout_valid(&bad));
    unsigned refused=8;
    for(unsigned i=0;i<4096;i++) {
        f.extent[0x11000+i]^=1;assert(!doa3_kernel_layout_pool(read_fixture,NULL,f.image,&both));
        f.extent[0x11000+i]^=1;refused++;
    }
    const unsigned bases[]={0x6000,0x7600},counts[]={0x1010,0x9b3};
    for(unsigned j=0;j<2;j++)for(unsigned i=0;i<counts[j];i++) {
        uint32_t address=0x83ff0000+(bases[j]+i)*4;
        uint32_t old=doa3_boot_u32(f.extent+(address-0x84000000));
        for(unsigned b=0;b<3;b++) {
            put(address,b==0?old^0x200:b==1?old^0x1000:old&~2u);
            assert(!doa3_kernel_layout_pool(read_fixture,NULL,f.image,&both));refused++;
        }
        put(address,old);
    }
    calls=fail_at=0;assert(doa3_kernel_layout_pool(fault_read,NULL,f.image,&both));unsigned total=calls;
    for(unsigned i=1;i<=total;i++){calls=0;fail_at=i;assert(!doa3_kernel_layout_pool(fault_read,NULL,f.image,&both));refused++;}
    Doa3UpperLayout end={0,0x08000000-DOA3_UPPER_RETAIN_BYTES,DOA3_UPPER_RETAIN_BYTES};
    init(end,false);assert(doa3_kernel_layout_pool(read_fixture,NULL,f.image,&end));
    end.motion_physical+=4096;assert(!doa3_kernel_layout_valid(&end));
    puts("PASS explicit upper layouts:empty/cache/old8M/new9B3/mixed, oldAPIsstrict, no PFNsize inference");
    printf("PASS %u code/PFN/read refusals; no guest writes\n",refused);return 0;
}
