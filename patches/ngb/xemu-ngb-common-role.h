/* SPDX-License-Identifier: GPL-2.0-or-later */
/* NGB USA revision 5: one CPU motion role; no optical payload cache.
 * This verifies metadata, not asset bytes, and never modifies guest memory.
 * A zero physical base declares a genuinely empty private pool only.
 */
#ifndef XEMU_NGB_COMMON_ROLE_H
#define XEMU_NGB_COMMON_ROLE_H
#include "patches/doa3/xemu-doa3-kernel-boot.h"
#define NGB_COMMON_PAYLOAD_BYTES UINT32_C(0x000af000)
#define NGB_COMMON_ROLE_BYTES UINT32_C(0x000b0000)
typedef struct NgbUpperRole { uint32_t physical; } NgbUpperRole;
static inline bool ngb_kernel_role_valid(const NgbUpperRole *o)
{
    return o && (!o->physical || (!(o->physical&4095) &&
        o->physical>=UINT32_C(0x04012000) &&
        o->physical<=UINT32_C(0x08000000)-NGB_COMMON_ROLE_BYTES));
}
static inline bool ngb_kernel_role_pool(Doa3UpperRead read,void *p,const uint8_t image[4096],
                                          const NgbUpperRole *owners)
{
    if(!read || !ngb_kernel_role_valid(owners))return false;
    const uint32_t expected=(owners->physical ? NGB_COMMON_ROLE_BYTES/4096 : 0);
    uint8_t b[256],heads[128],seen[(DOA3_MM_BOOT_CAPACITY+7)/8];
    uint32_t freecount,available,allocated,magic,v;
    for(unsigned i=0;i<4096;i+=sizeof(b)) {
        if(!read(p,DOA3_UPPER_CODE+i,b,sizeof(b))||memcmp(b,image+i,sizeof(b)))return false;
    }
    for(unsigned i=0;i<18;i++) {
        uint32_t expected_pte=0x04000000+i*4096+(i==17?0x401:0x403);
        if(!doa3_boot_word(read,p,0x84000000+i*4,&v)||(v&~0x60u)!=expected_pte)return false;
    }
    if(!read(p,DOA3_UPPER_META,heads,sizeof(heads))||
       !doa3_boot_word(read,p,DOA3_UPPER_META+0x80,&freecount)||
       !doa3_boot_word(read,p,DOA3_UPPER_META+0x84,&available)||
       !doa3_boot_word(read,p,DOA3_UPPER_META+0x88,&allocated)||
       !doa3_boot_word(read,p,DOA3_UPPER_META+0x8c,&magic)||
       magic!=DOA3_UPPER_MAGIC||freecount!=available||freecount>DOA3_MM_BOOT_CAPACITY||
       allocated>DOA3_MM_BOOT_CAPACITY||freecount+allocated!=DOA3_MM_BOOT_CAPACITY||
       !doa3_boot_zero(read,p,DOA3_UPPER_META+0x90,4096-0x90))return false;
    memset(seen,0,sizeof(seen));unsigned linked=0;
    for(unsigned color=0;color<32;color++) {
        uint32_t head=doa3_boot_u32(heads+color*4),link=head&0xffff,prev=0xfffe;
        if(link==0xfffe) {if(head>>16!=0xfffe)return false;continue;}
        while(link!=0xfffe) {
            uint32_t pfn=(link<<4)+color;
            if((link&1)||pfn<DOA3_UPPER_FIRST_PFN||pfn>=DOA3_UPPER_END_PFN)return false;
            unsigned index=pfn-DOA3_UPPER_FIRST_PFN;
            if(seen[index/8]&(1u<<(index%8)))return false;
            seen[index/8]|=(uint8_t)(1u<<(index%8));
            if(!doa3_boot_word(read,p,0x83ff0000+pfn*4,&v)||v&1||v>>16!=prev)return false;
            prev=link;link=v&0xffff;
            if(++linked>freecount)return false;
        }
        if(prev!=head>>16)return false;
    }
    if(linked!=freecount)return false;
    if(allocated!=expected)return false;
    unsigned busy=0,terminal=0,run=0;uint32_t run_first=0;
    for(uint32_t pfn=DOA3_UPPER_FIRST_PFN;pfn<DOA3_UPPER_END_PFN;pfn++) {
        unsigned index=pfn-DOA3_UPPER_FIRST_PFN;
        if(seen[index/8]&(1u<<(index%8))) {if(run)return false;continue;}
        if(!doa3_boot_word(read,p,0x83ff0000+pfn*4,&v)||
           (v&0xfffff000u)!=pfn*4096||(v&~UINT32_C(0xfffff260))!=3)return false;
        if(!run)run_first=pfn;
        busy++;run++;
        if(v&0x200) {
            bool common=owners->physical &&
                run_first==(owners->physical>>12) &&
                run==NGB_COMMON_ROLE_BYTES/4096;
            if(!common)return false;
            terminal++;run=0;
        }
    }
    return busy==allocated&&!run&&terminal==(unsigned)!!owners->physical;
}



static inline bool ngb_kernel_role_attest(Doa3UpperRead read,void *p,const NgbUpperRole *owners)
{
    uint8_t image[4096];
    return read && doa3_boot_image(read,p,image) &&
        ngb_kernel_role_pool(read,p,image,owners) &&
        doa3_boot_pdes(read,p,false) && doa3_boot_source(read,p,true);
}
static inline bool ngb_kernel_role_prepare(Doa3UpperRead read,void *p,
                   uint32_t ram,uint32_t pc,bool admitted,const NgbUpperRole *old,
                   Doa3KernelBootPlan *plan)
{
    uint8_t flag;uint32_t v;
    if(!plan||!read||!admitted||ram!=0x08000000||pc!=DOA3_MM_BOOT_ENTRY)return false;
    if(!doa3_boot_source(read,p,false)||!doa3_boot_pdes(read,p,true)||
       !read(p,0x8003a87c,&flag,1)||flag)return false;
    static const uint32_t counter[]={0x80036188,0x8003ab6c,0x8003ab64,0x8003b2d4};
    for(unsigned i=0;i<4;i++)if(!doa3_boot_word(read,p,counter[i],&v)||v)return false;
    if(!doa3_boot_image(read,p,plan->image))return false;
    bool pristine=doa3_boot_zero(read,p,0x84000000,0x12000);
    if(!pristine&&!ngb_kernel_role_pool(read,p,plan->image,old))return false;
    plan->reusable=!pristine;plan->call[0]=0xe8;
    doa3_upper_u32(plan->call+1,DOA3_MM_BOOT_GUEST-(DOA3_MM_BOOT_CALL+5));
    doa3_upper_u32(plan->limit,0xc030087c);return true;
}
#endif
