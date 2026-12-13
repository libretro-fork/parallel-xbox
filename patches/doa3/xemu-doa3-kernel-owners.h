/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef XEMU_DOA3_KERNEL_OWNERS_H
#define XEMU_DOA3_KERNEL_OWNERS_H
#include "xemu-doa3-kernel-boot.h"
typedef struct Doa3UpperOwners {uint32_t cache_physical,motion_physical;} Doa3UpperOwners;
/* Exact declared layout; no byte count is inferred from the PFN database. */
#define DOA3_UPPER_RETAIN_BYTES UINT32_C(0x009b3000)
typedef struct Doa3UpperLayout {uint32_t cache_physical,motion_physical,motion_bytes;} Doa3UpperLayout;
static inline bool doa3_kernel_owner_extent(uint32_t base,uint32_t bytes)
{return !base || (!(base&4095) && base>=0x04012000 && base<=0x08000000-bytes);}
static inline bool doa3_kernel_layout_valid(const Doa3UpperLayout *o)
{
    return o && (!o->motion_physical ? !o->motion_bytes :
        (o->motion_bytes==0x800000 || o->motion_bytes==DOA3_UPPER_RETAIN_BYTES)) &&
        doa3_kernel_owner_extent(o->cache_physical,0x1010000) &&
        doa3_kernel_owner_extent(o->motion_physical,o->motion_bytes) &&
        (!o->cache_physical || !o->motion_physical ||
         (uint64_t)o->cache_physical+0x1010000<=o->motion_physical ||
         (uint64_t)o->motion_physical+o->motion_bytes<=o->cache_physical);
}
static inline bool doa3_kernel_layout_pool(Doa3UpperRead read,void *p,const uint8_t image[4096],
                                          const Doa3UpperLayout *owners)
{
    if(!read || !doa3_kernel_layout_valid(owners))return false;
    const uint32_t expected=(owners->cache_physical?0x1010:0)+(owners->motion_bytes/4096);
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
    /* Interleave independent lists so the bounded PFN reader can reuse each
     * metadata page. Native list order need not be sorted: every link, tail,
     * duplicate and allocation predicate remains mandatory. Call-local only. */
    uint32_t next[32],prev[32],tail[32];
    for(unsigned color=0;color<32;color++) {
        uint32_t head=doa3_boot_u32(heads+color*4);
        next[color]=head&0xffff;prev[color]=0xfffe;tail[color]=head>>16;
        if(next[color]==0xfffe&&tail[color]!=0xfffe)return false;
    }
    bool active;
    do {
        active=false;
        for(unsigned color=0;color<32;color++) {
            uint32_t link=next[color];
            if(link==0xfffe)continue;
            active=true;
            if(link&1)return false;
            uint32_t pfn=(link<<4)+color;
            if(pfn<DOA3_UPPER_FIRST_PFN||pfn>=DOA3_UPPER_END_PFN)return false;
            unsigned index=pfn-DOA3_UPPER_FIRST_PFN;
            if(seen[index/8]&(1u<<(index%8)))return false;
            seen[index/8]|=(uint8_t)(1u<<(index%8));
            if(!doa3_boot_word(read,p,0x83ff0000+pfn*4,&v)||v&1||v>>16!=prev[color])return false;
            prev[color]=link;next[color]=v&0xffff;
            if(++linked>freecount)return false;
        }
    } while(active);
    for(unsigned color=0;color<32;color++)if(prev[color]!=tail[color])return false;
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
            bool cache=owners->cache_physical && run_first==(owners->cache_physical>>12) && run==0x1010;
            bool motion=owners->motion_physical && run_first==(owners->motion_physical>>12) && run==owners->motion_bytes/4096;
            if(!cache && !motion)return false;
            terminal++;run=0;
        }
    }
    return busy==allocated&&!run&&terminal==(unsigned)!!owners->cache_physical+(unsigned)!!owners->motion_physical;
}



static inline bool doa3_kernel_layout_attest(Doa3UpperRead read,void *p,const Doa3UpperLayout *owners)
{
    uint8_t image[4096];
    return read && doa3_boot_image(read,p,image) &&
        doa3_kernel_layout_pool(read,p,image,owners) &&
        doa3_boot_pdes(read,p,false) && doa3_boot_source(read,p,true);
}
/* Cold reset keeps retiring roles until the genuine guest bootstrap rebuilds
 * its private pool. Early PDEs/source are new; only old pool/code is retained. */
static inline bool doa3_kernel_layout_prepare(Doa3UpperRead read,void *p,
                   uint32_t ram,uint32_t pc,bool admitted,const Doa3UpperLayout *old,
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
    if(!pristine&&!doa3_kernel_layout_pool(read,p,plan->image,old))return false;
    plan->reusable=!pristine;plan->call[0]=0xe8;
    doa3_upper_u32(plan->call+1,DOA3_MM_BOOT_GUEST-(DOA3_MM_BOOT_CALL+5));
    doa3_upper_u32(plan->limit,0xc030087c);return true;
}
/* Legacy source/state APIs remain strict8MiB wrappers. In particular a
 * 9B3000 run cannot be concealed behind an old two-field owner declaration. */
static inline Doa3UpperLayout doa3_kernel_legacy_layout(const Doa3UpperOwners *o)
{return (Doa3UpperLayout){o->cache_physical,o->motion_physical,o->motion_physical?0x800000:0};}
static inline bool doa3_kernel_owners_valid(const Doa3UpperOwners *o)
{if(!o)return false;Doa3UpperLayout l=doa3_kernel_legacy_layout(o);return doa3_kernel_layout_valid(&l);}
static inline bool doa3_kernel_owners_pool(Doa3UpperRead r,void *p,const uint8_t image[4096],const Doa3UpperOwners *o)
{if(!o)return false;Doa3UpperLayout l=doa3_kernel_legacy_layout(o);return doa3_kernel_layout_pool(r,p,image,&l);}
static inline bool doa3_kernel_owners_attest(Doa3UpperRead r,void *p,const Doa3UpperOwners *o)
{if(!o)return false;Doa3UpperLayout l=doa3_kernel_legacy_layout(o);return doa3_kernel_layout_attest(r,p,&l);}
static inline bool doa3_kernel_owners_prepare(Doa3UpperRead r,void *p,uint32_t ram,uint32_t pc,
                                            bool admitted,const Doa3UpperOwners *o,Doa3KernelBootPlan *plan)
{if(!o)return false;Doa3UpperLayout l=doa3_kernel_legacy_layout(o);return doa3_kernel_layout_prepare(r,p,ram,pc,admitted,&l,plan);}
/* Runtime coordinator declarations; no retained guest pointers. */
bool xemu_doa3_motion_retiring(Doa3UpperOwners *owners);
bool xemu_doa3_motion_retiring_layout(Doa3UpperLayout *layout);
void xemu_doa3_motion_boot_finished(bool success);
#endif
