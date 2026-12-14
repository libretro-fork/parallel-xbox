/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Reuse the independent typed PFN/color fixture, NOT a mock attestor. */
/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include "patches/ngb/xemu-ngb-common-role.h"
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
static void init(NgbUpperRole owners,bool early_pdes)
{
    memset(&f,0,sizeof(f));memset(f.image,0xcc,sizeof(f.image));
    memcpy(f.image+0x800,doa3_kernel_boot_guest,sizeof(doa3_kernel_boot_guest));
    memcpy(f.extent+0x11000,f.image,4096);
    for(unsigned i=0;i<18;i++)put(0x84000000+i*4,0x04000000+i*4096+(i==17?0x461:0x463));
    unsigned allocated=(owners.physical?0xb0:0);
    bool occupied[0x8000]={0};
    const uint32_t bases[]={owners.physical};
    const unsigned counts[]={0xb0};
    for(unsigned i=0;i<1;i++)if(bases[i])for(unsigned k=0;k<counts[i];k++)occupied[(bases[i]>>12)+k]=true;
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
    for(unsigned i=0;i<1;i++)if(bases[i])for(unsigned k=0;k<counts[i];k++) {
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
#include "patches/ngb/xemu-ngb-common-role.h"

static unsigned fail_at,calls;
static bool fault_read(void *p,uint32_t a,void*out,size_t n)
{if(++calls==fail_at)return false;return read_fixture(p,a,out,n);}

int main(void)
{
    unsigned controls=0;
    NgbUpperRole empty={0};
    assert(!ngb_kernel_role_valid(NULL));
    init(empty,false);
    assert(ngb_kernel_role_pool(read_fixture,NULL,f.image,&empty));controls++;
    const uint32_t bases[]={0x04012000,0x06000000,0x07f50000};
    for(unsigned b=0;b<3;b++) {
        NgbUpperRole owner={bases[b]},other={bases[b]+4096};
        init(owner,false);
        assert(ngb_kernel_role_pool(read_fixture,NULL,f.image,&owner));controls++;
        assert(!ngb_kernel_role_pool(read_fixture,NULL,f.image,&other));controls++;
        assert(!ngb_kernel_role_pool(read_fixture,NULL,f.image,&empty));controls++;
        for(unsigned k=0;k<176;k++) {
            uint32_t a=0x83ff0000+((owner.physical>>12)+k)*4;
            uint32_t old=doa3_boot_u32(f.extent+(a-0x84000000));
            const uint32_t masks[]={0x200,0x1000,2};
            for(unsigned m=0;m<3;m++) {
                put(a,old^masks[m]);
                assert(!ngb_kernel_role_pool(read_fixture,NULL,f.image,&owner));controls++;
            }
            put(a,old);
        }
        calls=fail_at=0;
        assert(ngb_kernel_role_pool(fault_read,NULL,f.image,&owner));
        unsigned total=calls;
        for(unsigned i=1;i<=total;i+=total/32) {
            calls=0;fail_at=i;
            assert(!ngb_kernel_role_pool(fault_read,NULL,f.image,&owner));controls++;
        }
        calls=0;fail_at=total;
        assert(!ngb_kernel_role_pool(fault_read,NULL,f.image,&owner));controls++;
        fail_at=0;
        for(unsigned i=0;i<4096;i+=127) {
            f.extent[0x11000+i]^=1;
            assert(!ngb_kernel_role_pool(read_fixture,NULL,f.image,&owner));controls++;
            f.extent[0x11000+i]^=1;
        }
    }
    const uint32_t bad[]={1,0x04011000,0x04012001,0x07f51000,0xfffff000};
    for(unsigned i=0;i<sizeof(bad)/sizeof(*bad);i++) {
        NgbUpperRole o={bad[i]};assert(!ngb_kernel_role_valid(&o));controls++;
    }
    printf("PASS %u NGB role controls; synthetic metadata only\n",controls);
    return 0;
}
