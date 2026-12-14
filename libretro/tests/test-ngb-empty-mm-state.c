/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <assert.h>
#include <stdio.h>
#include "xemu-ngb-empty-mm-state.h"
static unsigned controls;
static void refuses(const uint8_t *bytes,size_t size,unsigned version,unsigned prefix,
                    uint64_t stream,bool ram128,const NgbEmptyMmState *media)
{
    NgbEmptyMmState out,before;memset(&out,0x5a,sizeof(out));before=out;size_t at=999;
    assert(!ngb_empty_mm_layout(version,prefix,stream,bytes,size,ram128,media,&at,&out));
    assert(at==999&&!memcmp(&out,&before,sizeof(out)));controls++;
}
int main(void)
{
    const NgbEmptyMmState states[]={
        {.version=1},
        {.version=1,.media_kind=1,.title_id=0x5443000d,.certificate_bytes=0x1dc,
         .disc_bytes=7825162240ULL,.xbe_bytes=4571136,.media_tag=0x123456789abcdef0ULL},
        {.version=1,.media_kind=1,.title_id=0x54430001,.certificate_bytes=0x1d0,
         .disc_bytes=7000000000ULL,.partition_base=0x18300000,.xbe_bytes=4000000,.media_tag=0x987654321abcdef0ULL}};
    uint8_t bytes[137],saved[137],before[137];
    for(unsigned s=0;s<3;s++) {
        memset(bytes,0x55,sizeof(bytes));assert(ngb_empty_mm_encode(bytes+40,97,&states[s]));
        memcpy(saved,bytes,sizeof(saved));size_t at=0;NgbEmptyMmState decoded;
        assert(ngb_empty_mm_layout(6,80,17,bytes,sizeof(bytes),true,&states[s],&at,&decoded));
        assert(at==120&&ngb_empty_mm_same_media(&decoded,&states[s]));controls++;
        for(unsigned offset=0;offset<80;offset++)for(unsigned bit=0;bit<8;bit++) {
            memcpy(bytes,saved,sizeof(bytes));bytes[40+offset]^=(uint8_t)(1u<<bit);
            refuses(bytes,sizeof(bytes),6,80,17,true,&states[s]);
        }
        memcpy(bytes,saved,sizeof(bytes));
        for(unsigned other=0;other<3;other++)if(s!=other)refuses(bytes,sizeof(bytes),6,80,17,true,&states[other]);
        for(unsigned version=0;version<8;version++)if(version!=6)refuses(bytes,sizeof(bytes),version,80,17,true,&states[s]);
        for(unsigned size=0;size<137;size++)refuses(bytes,size,6,80,17,true,&states[s]);
        for(unsigned prefix=0;prefix<128;prefix++)if(prefix!=80)refuses(bytes,sizeof(bytes),6,prefix,17,true,&states[s]);
        refuses(bytes,sizeof(bytes),6,80,0,true,&states[s]);
        refuses(bytes,sizeof(bytes),6,80,18,true,&states[s]);
        refuses(bytes,sizeof(bytes),6,80,UINT64_MAX,true,&states[s]);
        refuses(bytes,sizeof(bytes),6,80,17,false,&states[s]);
        refuses(bytes,sizeof(bytes),6,80,17,true,NULL);
        refuses(NULL,sizeof(bytes),6,80,17,true,&states[s]);
    }
    for(unsigned bad=0;bad<10;bad++) {
        NgbEmptyMmState s=states[1];
        switch(bad){case 0:s.version=2;break;case 1:s.media_kind=2;break;
        case 2:s.disc_bytes=0;break;case 3:s.disc_bytes=UINT64_MAX;break;
        case 4:s.partition_base=UINT64_MAX;break;case 5:s.xbe_bytes=0;break;
        case 6:s.xbe_bytes=UINT64_MAX;break;case 7:s.certificate_bytes=15;break;
        case 8:s.certificate_bytes=4097;break;case 9:s.media_tag=0;break;}
        memset(bytes,0x55,sizeof(bytes));memcpy(before,bytes,sizeof(bytes));
        assert(!ngb_empty_mm_encode(bytes,sizeof(bytes),&s));assert(!memcmp(bytes,before,sizeof(bytes)));controls++;
    }
    puts("Kernel/pool/media-source/lifecycle proof is not supplied by this pure codec fixture.");
    printf("PASS %u empty-MM codec and no-mutation controls\n",controls);
}
