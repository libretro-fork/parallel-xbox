/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <assert.h>
#include <stdio.h>
#include "patches/doa3/xemu-doa3-expansion-state.h"

static LRDoa3CacheState source(unsigned kind,bool reserved)
{
    LRDoa3CacheState s={0};
    s.version=LR_DOA3_CACHE_VERSION;s.flags=LR_DOA3_CACHE_CONFIGURED|kind;
    s.profile_id=0x54430001;s.partition_base=0x10000;s.disc_bytes=UINT64_C(0x123456789);
    if(kind==LR_DOA3_CACHE_CHD) {
        memset(s.raw_sha1,0x71,sizeof(s.raw_sha1));memset(s.sha1,0x92,sizeof(s.sha1));
    }
    if(reserved) {
        s.flags|=LR_DOA3_CACHE_RESERVED|LR_DOA3_CACHE_KERNEL_MM;s.physical_base=0x04000000;
        s.allocation_size=LR_DOA3_CACHE_ALLOCATION;
    }
    return s;
}
static void same(const LRDoa3CacheState *a,const LRDoa3CacheState *b)
{
    assert(a->version==b->version && a->flags==b->flags &&
        a->physical_base==b->physical_base && a->allocation_size==b->allocation_size &&
        a->profile_id==b->profile_id && a->partition_base==b->partition_base &&
        a->disc_bytes==b->disc_bytes && !memcmp(a->raw_sha1,b->raw_sha1,20) &&
        !memcmp(a->sha1,b->sha1,20));
}
static void layout_failure(unsigned v,unsigned r,uint64_t stream,const uint8_t *b,
                           size_t n,bool configured,bool ram128)
{
    LRDoa3CacheState out,old;memset(&out,0x96,sizeof(out));old=out;
    size_t at=0x9876;
    assert(!doa3_xram_state_layout(v,r,stream,b,n,configured,ram128,&at,&out));
    assert(at==0x9876 && !memcmp(&out,&old,sizeof(out)));
}
static void backend_failure(unsigned version,const uint8_t *data,size_t size,
                            uint32_t live_flags,bool ram128)
{
    LRDoa3CacheState out,old;memset(&out,0x68,sizeof(out));old=out;
    size_t at=0x4567;
    assert(!doa3_xram_state_backend_layout(version,version==2?88:0,64,data,size,
                                          live_flags,ram128,&at,&out));
    assert(at==0x4567&&!memcmp(&out,&old,sizeof(out)));
}
static void native_raw_compatibility(void)
{
    uint8_t data[40+88+64]={0};size_t at;
    const uint32_t raw=LR_DOA3_CACHE_CONFIGURED|LR_DOA3_CACHE_RAW_NATIVE;
    const uint32_t chd=LR_DOA3_CACHE_CONFIGURED|LR_DOA3_CACHE_CHD;
    LRDoa3CacheState out,s=source(LR_DOA3_CACHE_RAW_NATIVE,false);
    assert(!doa3_xram_uses_layout(0)&&!doa3_xram_uses_layout(raw));
    assert(doa3_xram_uses_layout(chd));
    assert(doa3_xram_state_backend_layout(1,0,64,data,104,raw,true,&at,&out));
    assert(at==40&&!out.flags);
    assert(doa3_xram_state_backend_layout(1,0,64,data,104,0,true,&at,&out));
    backend_failure(1,data,104,chd,true);
    /* Public f18983a RAW wrappers remain readable in their original mode. */
    assert(doa3_xram_state_encode(data+40,88,&s));
    assert(doa3_xram_state_backend_layout(2,88,64,data,sizeof(data),raw,true,&at,&out));
    assert(at==128);same(&out,&s);
    backend_failure(2,data,sizeof(data),raw,false);
    backend_failure(2,data,sizeof(data),0,true);
    for(size_t n=0;n<sizeof(data);n++)backend_failure(2,data,n,raw,true);
    /* CHD/native layout boundaries remain strict, even before MM allocation. */
    s=source(LR_DOA3_CACHE_CHD,false);
    assert(doa3_xram_state_encode(data+40,88,&s));
    backend_failure(2,data,sizeof(data),raw,true);
    assert(doa3_xram_state_backend_layout(2,88,64,data,sizeof(data),chd,true,&at,&out));
    s=source(LR_DOA3_CACHE_CHD,true);
    assert(doa3_xram_state_encode(data+40,88,&s));
    backend_failure(2,data,sizeof(data),raw,true);
    assert(doa3_xram_state_backend_layout(2,88,64,data,sizeof(data),chd,true,&at,&out));
    assert(!doa3_xram_state_backend_layout(1,0,64,data,104,raw,true,NULL,&out));
    assert(!doa3_xram_state_backend_layout(1,0,64,data,104,raw,true,&at,NULL));
}
int main(void)
{
    native_raw_compatibility();
    uint8_t data[40+88+64],before[sizeof(data)];
    LRDoa3CacheState out;
    for(unsigned mode=0;mode<3;mode++) {
        LRDoa3CacheState s=source(mode?LR_DOA3_CACHE_CHD:LR_DOA3_CACHE_RAW_NATIVE,mode==2);
        memset(data,0xa7,sizeof(data));
        assert(doa3_xram_state_encode(data+40,88,&s));
        assert(!memcmp(data+40,"DOA3XRAM",8));
        assert(doa3_xram_get(data+40+28,4)==128);
        assert(doa3_xram_state_decode(data+40,88,&out));same(&s,&out);
        size_t at=0;
        assert(doa3_xram_state_layout(2,88,64,data,sizeof(data),true,true,&at,&out));
        assert(at==128);same(&s,&out);
        memcpy(before,data,sizeof(data));
        for(size_t n=0;n<128+64;n++)layout_failure(2,88,64,data,n,true,true);
        layout_failure(2,88,64,data,sizeof(data),false,true);
        layout_failure(2,88,64,data,sizeof(data),true,false);
        layout_failure(2,87,64,data,sizeof(data),true,true);
        layout_failure(2,89,64,data,sizeof(data),true,true);
        layout_failure(3,88,64,data,sizeof(data),true,true);
        layout_failure(2,88,65,data,sizeof(data),true,true);
        layout_failure(2,88,UINT64_MAX,data,sizeof(data),true,true);
        layout_failure(2,88,0,data,sizeof(data),true,true);
        assert(!memcmp(before,data,sizeof(data)));
        for(size_t n=0;n<88;n++) {
            LRDoa3CacheState old;memset(&out,0x52,sizeof(out));old=out;
            assert(!doa3_xram_state_decode(data+40,n,&out));
            assert(!memcmp(&out,&old,sizeof(out)));
        }
    }
    /* Configured intent and completed MM are distinct: a pre-MM state can
     * restore while the option remains armed; completed MM without allocation
     * is also representable and must survive the outer state. */
    for(unsigned kind=1;kind<2;kind++) {
        LRDoa3CacheState s=source(kind?LR_DOA3_CACHE_CHD:LR_DOA3_CACHE_RAW_NATIVE,false);
        assert(doa3_xram_state_encode(data+40,88,&s));
        assert(!(s.flags&LR_DOA3_CACHE_KERNEL_MM));
        s.flags|=LR_DOA3_CACHE_KERNEL_MM;
        assert(doa3_xram_state_encode(data+40,88,&s));
        assert(doa3_xram_state_decode(data+40,88,&out));same(&s,&out);
        assert(!out.physical_base && !out.allocation_size);
    }
    /* Native version1 keeps exactly the historical40-byte migration offset. */
    size_t at=0;memset(&out,0xff,sizeof(out));
    assert(doa3_xram_state_layout(1,0,64,data,104,false,false,&at,&out));
    assert(at==40 && !out.flags && !out.physical_base);
    layout_failure(1,0,64,data,104,true,true);
    layout_failure(1,88,64,data,sizeof(data),false,true);
    layout_failure(1,0,65,data,104,false,true);

    for(unsigned fault=0;fault<20;fault++) {
        LRDoa3CacheState s=source(LR_DOA3_CACHE_CHD,true);
        if(fault==0)s.version++;
        if(fault==1)s.flags|=32;
        if(fault==2)s.flags&=~LR_DOA3_CACHE_CONFIGURED;
        if(fault==3)s.flags|=LR_DOA3_CACHE_RAW_NATIVE;
        if(fault==4)s.flags&=~LR_DOA3_CACHE_CHD;
        if(fault==5)s.profile_id++;
        if(fault==6)s.physical_base++;
        if(fault==7)s.physical_base=0x03fff000;
        if(fault==8)s.physical_base=0x07000000;
        if(fault==9)s.allocation_size-=4096;
        if(fault==10)s.flags&=~LR_DOA3_CACHE_RESERVED;
        if(fault==11)memset(s.raw_sha1,0,20);
        if(fault==12)memset(s.sha1,0,20);
        if(fault==13)s.disc_bytes=0;
        if(fault==14)s.partition_base=UINT64_MAX;
        if(fault==15)s.disc_bytes=INT64_MAX;
        if(fault==16)s.flags=(s.flags&~LR_DOA3_CACHE_CHD)|LR_DOA3_CACHE_RAW_NATIVE;
        if(fault==17)s.flags&=~LR_DOA3_CACHE_KERNEL_MM;
        if(fault==18)s.version=1;
        if(fault==19){s=source(LR_DOA3_CACHE_RAW_NATIVE,false);s.flags|=LR_DOA3_CACHE_KERNEL_MM;}
        memset(data,0x85,sizeof(data));memcpy(before,data,sizeof(data));
        assert(!doa3_xram_state_valid(&s));
        assert(!doa3_xram_state_encode(data+40,88,&s));
        assert(!memcmp(before,data,sizeof(data)));
    }
    LRDoa3CacheState s=source(LR_DOA3_CACHE_CHD,true);
    assert(doa3_xram_state_encode(data+40,88,&s));
    data[40]^=1;layout_failure(2,88,64,data,sizeof(data),true,true);data[40]^=1;
    data[40+28]=64;layout_failure(2,88,64,data,sizeof(data),true,true);
    assert(!doa3_xram_state_encode(NULL,88,&s));
    assert(!doa3_xram_state_encode(data,88,NULL));
    assert(!doa3_xram_state_decode(NULL,88,&out));
    assert(!doa3_xram_state_decode(data,88,NULL));
    puts("PASS expansion state: native RAW backend compatibility,3 modes, nativev1, exactv2/88B, truncated/envelope/mode/128MiB refusals,20 typed faults, pre-MM and completed-MM without allocation, unchanged outputs");
    return 0;
}
