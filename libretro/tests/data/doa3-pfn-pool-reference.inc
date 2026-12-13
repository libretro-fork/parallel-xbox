/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Frozen original pool proof from public b6b0831; intentionally independent
 * traversal reference. No proprietary guest code or payload data. */
static inline bool reference_pool(Doa3UpperRead read,void *p,const uint8_t image[4096],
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
            bool cache=owners->cache_physical && run_first==(owners->cache_physical>>12) && run==0x1010;
            bool motion=owners->motion_physical && run_first==(owners->motion_physical>>12) && run==owners->motion_bytes/4096;
            if(!cache && !motion)return false;
            terminal++;run=0;
        }
    }
    return busy==allocated&&!run&&terminal==(unsigned)!!owners->cache_physical+(unsigned)!!owners->motion_physical;
}
