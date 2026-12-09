/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include "patches/doa3/xemu-doa3-kernel-boot.h"
static struct {
    uint8_t extent[0x12000],image[4096],pdes[4096];
    unsigned reads;
} f;
static bool read_fixture(void *p,uint32_t a,void *out,size_t n)
{
    (void)p;f.reads++;
    if(a>=0x84000000 && (uint64_t)a+n<=0x84012000) {
        memcpy(out,f.extent+a-0x84000000,n);return true;
    }
    if(a>=0xc0300000 && (uint64_t)a+n<=UINT64_C(0xc0301000)) {
        memcpy(out,f.pdes+a-0xc0300000,n);return true;
    }
    return false;
}
static void put(uint32_t a,uint32_t v)
{assert(a>=0x84000000 && a<=0x84012000-4);doa3_upper_u32(f.extent+a-0x84000000,v);}
static uint32_t packed(uint32_t pfn){return (pfn>>4)&0xfffe;}
static void init(unsigned allocated,bool early_pdes)
{
    memset(&f,0,sizeof(f));memset(f.image,0xcc,sizeof(f.image));
    memcpy(f.image+0x800,doa3_kernel_boot_guest,sizeof(doa3_kernel_boot_guest));
    memcpy(f.extent+0x11000,f.image,4096);
    for(unsigned i=0;i<18;i++)put(0x84000000+i*4,0x04000000+i*4096+(i==17?0x461:0x463));
    unsigned end=DOA3_UPPER_END_PFN-allocated;
    /* Independent typed fixture: each color is an ascending chain, encoded
     * from PFN numbers. It does not execute or reimplement the boot stub. */
    for(unsigned color=0;color<32;color++) {
        uint32_t first=DOA3_UPPER_FIRST_PFN;
        while((first&31)!=color)first++;
        if(first>=end) {put(DOA3_UPPER_META+color*4,0xfffefffe);continue;}
        uint32_t last=first;
        while(last+32<end)last+=32;
        put(DOA3_UPPER_META+color*4,packed(first)|(packed(last)<<16));
        for(uint32_t pfn=first;pfn<=last;pfn+=32)
            put(0x83ff0000+pfn*4,(pfn==last?0xfffe:packed(pfn+32))|
                ((pfn==first?0xfffe:packed(pfn-32))<<16));
    }
    for(uint32_t pfn=end;pfn<DOA3_UPPER_END_PFN;pfn++)
        put(0x83ff0000+pfn*4,pfn*4096+0x63+(pfn==DOA3_UPPER_END_PFN-1?0x200:0));
    put(DOA3_UPPER_META+0x80,DOA3_MM_BOOT_CAPACITY-allocated);
    put(DOA3_UPPER_META+0x84,DOA3_MM_BOOT_CAPACITY-allocated);
    put(DOA3_UPPER_META+0x88,allocated);
    put(DOA3_UPPER_META+0x8c,DOA3_UPPER_MAGIC);
    doa3_upper_u32(f.pdes+0xc00,0xf063);
    for(unsigned i=0;i<32;i++)doa3_upper_u32(f.pdes+0x800+i*4,
        early_pdes?i*0x400000+0xe3:0x03ff0000+i*4096+0x67);
}
int main(void)
{
    init(0,false);assert(doa3_boot_pool(read_fixture,NULL,f.image));
    assert(doa3_boot_pdes(read_fixture,NULL,false));
    assert(!doa3_boot_pdes(read_fixture,NULL,true));
    init(0x1010,false);assert(doa3_boot_pool(read_fixture,NULL,f.image));
    unsigned failures=0;
    for(unsigned i=0;i<4096;i++) {
        f.extent[0x11000+i]^=1;
        assert(!doa3_boot_pool(read_fixture,NULL,f.image));failures++;
        f.extent[0x11000+i]^=1;
    }
    for(unsigned i=0;i<18;i++) {
        unsigned off=i*4;f.extent[off+1]^=0x10;
        assert(!doa3_boot_pool(read_fixture,NULL,f.image));failures++;
        f.extent[off+1]^=0x10;
        uint32_t old=doa3_boot_u32(f.extent+off);
        put(0x84000000+off,old&~0x60u);
        assert(doa3_boot_pool(read_fixture,NULL,f.image));
        put(0x84000000+off,old);
    }
    for(unsigned fault=0;fault<17;fault++) {
        init(0x1010,false);
        if(fault==0)put(DOA3_UPPER_META+0x80,0);
        if(fault==1)put(DOA3_UPPER_META+0x84,0);
        if(fault==2)put(DOA3_UPPER_META+0x88,0xffffffff);
        if(fault==3)put(DOA3_UPPER_META+0x8c,DOA3_UPPER_MAGIC^1);
        if(fault==4)f.extent[0x10090]=1;
        if(fault==5)put(DOA3_UPPER_META,0xfffefffe);
        if(fault==6)put(DOA3_UPPER_META,0x00000000);
        if(fault==7)put(DOA3_UPPER_META,0xfffe0800);
        if(fault==8)put(0x84000000+0x4012*4-0x10000,0xfffe0001);
        if(fault==9)put(0x83ff0000+0x4012*4,0x00000402);
        if(fault==10)put(0x83ff0000+0x7fff*4,0x07fff063); /* no terminal */
        if(fault==11)put(0x83ff0000+0x7ffe*4,0x07ffe263); /* early terminal */
        if(fault==12)put(0x83ff0000+0x6ff0*4,0x06ff0463); /* extra persistent flag */
        if(fault==13)put(0x83ff0000+0x6ff0*4,0x06ff0061); /* readonly payload */
        if(fault==14)put(0x83ff0000+0x6ff0*4,0x06ff1063); /* physical alias */
        if(fault==15)put(0x84000044,0x04011463); /* mutable code */
        if(fault==16)put(DOA3_UPPER_META+0x88,0x100f);
        assert(!doa3_boot_pool(read_fixture,NULL,f.image));failures++;
    }
    init(0,true);assert(doa3_boot_pdes(read_fixture,NULL,true));
    for(unsigned i=0;i<32;i++) {
        f.pdes[0x800+i*4]^=2;
        assert(!doa3_boot_pdes(read_fixture,NULL,true));failures++;
        f.pdes[0x800+i*4]^=2;
    }
    f.pdes[0xc01]^=1;assert(!doa3_boot_pdes(read_fixture,NULL,true));failures++;
    Doa3KernelBootPlan plan;
    assert(!doa3_kernel_boot_prepare(read_fixture,NULL,0x04000000,DOA3_MM_BOOT_ENTRY,true,&plan));
    assert(!doa3_kernel_boot_prepare(read_fixture,NULL,0x08000000,DOA3_MM_BOOT_ENTRY+1,true,&plan));
    assert(!doa3_kernel_boot_prepare(read_fixture,NULL,0x08000000,DOA3_MM_BOOT_ENTRY,false,&plan));
    assert(!doa3_kernel_boot_prepare(read_fixture,NULL,0x08000000,DOA3_MM_BOOT_ENTRY,true,&plan));
    printf("PASS kernel bootstrap:empty/allocated private ownership,4096 immutable bytes,18 fixedPFNs,32PDEs,%u refusals\n",failures);
    return 0;
}
