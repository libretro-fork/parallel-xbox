/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef XEMU_DOA3_KERNEL_BOOT_H
#define XEMU_DOA3_KERNEL_BOOT_H
#include "xemu-doa3-kernel-upper.h"
#define DOA3_MM_BOOT_ENTRY UINT32_C(0x8001e88a)
#define DOA3_MM_BOOT_FINISH UINT32_C(0x8001e96f)
#define DOA3_MM_BOOT_CALL UINT32_C(0x8001e90e)
#define DOA3_MM_BOOT_PDE_LIMIT UINT32_C(0x8001e934)
#define DOA3_MM_BOOT_GUEST (DOA3_UPPER_CODE+0x800)
#define DOA3_MM_BOOT_CAPACITY (DOA3_UPPER_END_PFN-DOA3_UPPER_FIRST_PFN)

typedef struct Doa3KernelBootPlan {
    uint8_t image[4096],call[5],limit[4];
    bool reusable;
} Doa3KernelBootPlan;

/* Reproduced by GNU as --32 / objcopy from xemu-doa3-kernel-boot.asm.
 * This is immutable boot module text; host publication never writes PFNs,
 * page tables, private counters or the cache payload. */
static const uint8_t doa3_kernel_boot_guest[]={
 0x9c,0xfa,0x60,0xfc,0x31,0xc0,0xbf,0x00,0x00,0x00,0x84,0xb9,0x00,0x40,0x00,0x00,
 0xf3,0xab,0xbf,0x00,0x00,0x00,0x84,0xb8,0x63,0x04,0x00,0x04,0xb9,0x12,0x00,0x00,
 0x00,0xab,0x05,0x00,0x10,0x00,0x00,0xe2,0xf8,0x31,0xc0,0xbf,0x00,0x00,0x01,0x84,
 0xb9,0x00,0x04,0x00,0x00,0xf3,0xab,0xbf,0x40,0x08,0x30,0xc0,0xb8,0x67,0x00,0x00,
 0x04,0xba,0x00,0x00,0x00,0x84,0xb9,0x10,0x00,0x00,0x00,0xab,0x0f,0x01,0x3a,0x05,
 0x00,0x10,0x00,0x00,0x81,0xc2,0x00,0x00,0x40,0x00,0xe2,0xef,0xb8,0x00,0x16,0x01,
 0x84,0xff,0xd0,0x83,0x25,0x44,0x00,0x00,0x84,0xfd,0xb8,0x00,0x10,0x01,0x84,0x0f,
 0x01,0x38,0x61,0x9d,0xb8,0x67,0x00,0xff,0x03,0xc3
};
static inline uint32_t doa3_boot_u32(const uint8_t *b)
{return (uint32_t)b[0]|(uint32_t)b[1]<<8|(uint32_t)b[2]<<16|(uint32_t)b[3]<<24;}
static inline bool doa3_boot_word(Doa3UpperRead read,void *p,uint32_t a,uint32_t *v)
{uint8_t b[4];if(!read(p,a,b,4))return false;*v=doa3_boot_u32(b);return true;}
static inline bool doa3_boot_zero(Doa3UpperRead read,void *p,uint32_t a,size_t n)
{
    uint8_t b[256];
    while(n) {
        size_t k=n<sizeof(b)?n:sizeof(b);
        if(!read(p,a,b,k))return false;
        for(size_t i=0;i<k;i++)if(b[i])return false;
        a+=(uint32_t)k;n-=k;
    }
    return true;
}
static inline bool doa3_boot_image(Doa3UpperRead read,void *p,uint8_t image[4096])
{
    if(!doa3_kernel_upper_build(read,p,image))return false;
    for(size_t i=0;i<sizeof(doa3_kernel_boot_guest);i++)
        if(image[0x800+i]!=0xcc)return false;
    memcpy(image+0x800,doa3_kernel_boot_guest,sizeof(doa3_kernel_boot_guest));return true;
}
static inline bool doa3_boot_hash(Doa3UpperRead read,void *p,uint32_t a,size_t n,uint64_t hash)
{
    uint8_t b[512];
    return n<=sizeof(b)&&read(p,a,b,n)&&doa3_upper_hash(b,n)==hash;
}
static inline bool doa3_boot_source(Doa3UpperRead read,void *p,bool owned)
{
    uint8_t b[0xe8];
    if(!read(p,DOA3_MM_BOOT_ENTRY,b,sizeof(b)))return false;
    if(owned) {
        uint8_t call[5]={0xe8};
        doa3_upper_u32(call+1,DOA3_MM_BOOT_GUEST-(DOA3_MM_BOOT_CALL+5));
        static const uint8_t native[5]={0xb8,0x67,0x00,0xff,0x03};
        if(memcmp(b+0x84,call,5)&&memcmp(b+0x84,native,5))return false;
        if(doa3_boot_u32(b+0xaa)!=0xc030087c)return false;
        memcpy(b+0x84,native,5);doa3_upper_u32(b+0xaa,0xc030083c);
    }
    /* INIT is deliberately freed after startup. Only preparation depends on
     * its original bytes; retained-state ownership must not read reused INIT. */
    return doa3_upper_hash(b,sizeof(b))==UINT64_C(0x4aa7229ca159cd89)&&
        (owned||doa3_boot_hash(read,p,0x800557f4,0x13f,UINT64_C(0xb0cfb65b9fcd907e)))&&
        doa3_boot_hash(read,p,0x80014348,0x20,UINT64_C(0x35a363c0b104f37f))&&
        doa3_boot_hash(read,p,0x80014368,0x30,UINT64_C(0xd8c6be5f3c523ac4))&&
        doa3_boot_hash(read,p,0x8001e46a,0x44,UINT64_C(0x267517e8ef429572));
}
static inline bool doa3_boot_pdes(Doa3UpperRead read,void *p,bool early)
{
    uint32_t v;
    if(!doa3_boot_word(read,p,0xc0300c00,&v)||(v&~0x60u)!=0xf003)return false;
    for(unsigned i=0;i<32;i++) {
        uint32_t expected=early?(i*0x400000+0x83):(0x03ff0000+i*4096+7);
        if(!doa3_boot_word(read,p,0xc0300800+i*4,&v)||(v&~0x60u)!=expected)return false;
    }
    return true;
}

/* Complete private free-list/PFN ownership validation, bounded to16384PFNs.
 * No generic retail-list pointer/counter is modified or treated as upper data. */
static inline bool doa3_boot_pool(Doa3UpperRead read,void *p,const uint8_t image[4096])
{
    uint8_t b[256],heads[128],seen[(DOA3_MM_BOOT_CAPACITY+7)/8];
    uint32_t freecount,available,allocated,magic,v;
    for(unsigned i=0;i<4096;i+=sizeof(b)) {
        if(!read(p,DOA3_UPPER_CODE+i,b,sizeof(b))||memcmp(b,image+i,sizeof(b)))return false;
    }
    for(unsigned i=0;i<18;i++) {
        uint32_t expected=0x04000000+i*4096+(i==17?0x401:0x403);
        if(!doa3_boot_word(read,p,0x84000000+i*4,&v)||(v&~0x60u)!=expected)return false;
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
    if(allocated%0x1010)return false; /* private entry accepts only cache-sized calls */
    unsigned busy=0,terminal=0,run=0;
    for(uint32_t pfn=DOA3_UPPER_FIRST_PFN;pfn<DOA3_UPPER_END_PFN;pfn++) {
        unsigned index=pfn-DOA3_UPPER_FIRST_PFN;
        if(seen[index/8]&(1u<<(index%8))) {if(run)return false;continue;}
        if(!doa3_boot_word(read,p,0x83ff0000+pfn*4,&v)||
           (v&0xfffff000u)!=pfn*4096||(v&~UINT32_C(0xfffff260))!=3)return false;
        busy++;run++;
        if(v&0x200) {if(run!=0x1010)return false;terminal++;run=0;}
    }
    return busy==allocated&&!run&&terminal==allocated/0x1010;
}

/* Caller attests exact DOA3 disc, actual CPU PC/flat32/CPL0 and exclusive
 * reset/startup ownership. This pure builder performs NO guest stores. */
static inline bool doa3_kernel_boot_prepare(Doa3UpperRead read,void *p,
                                          uint32_t ram,uint32_t pc,bool admitted,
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
    if(!pristine&&!doa3_boot_pool(read,p,plan->image))return false;
    plan->reusable=!pristine;
    plan->call[0]=0xe8;
    doa3_upper_u32(plan->call+1,DOA3_MM_BOOT_GUEST-(DOA3_MM_BOOT_CALL+5));
    doa3_upper_u32(plan->limit,0xc030087c);return true;
}
/* Finish/restore proof. Complete code+private data is required BEFORE source
 * canonicalization. CALL may be live at finish or retired to native MOV. */
static inline bool doa3_kernel_boot_attest(Doa3UpperRead read,void *p)
{
    uint8_t image[4096];
    return read&&doa3_boot_image(read,p,image)&&doa3_boot_pool(read,p,image)&&
        doa3_boot_pdes(read,p,false)&&doa3_boot_source(read,p,true);
}
#endif
