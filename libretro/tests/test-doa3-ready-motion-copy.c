/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Actual pure mapper/copy planner; old RAW fixture supplies the independent
 * native-owner transport seam. No decoder or runtime copy is modeled here. */
#define main raw_mapper_fixture_main
#include "test-doa3-ready-motion-map.c"
#undef main
#ifndef READY_MOTION_COPY_HEADER
#define READY_MOTION_COPY_HEADER "../../patches/doa3/xemu-doa3-ready-motion-copy.h"
#endif
#include READY_MOTION_COPY_HEADER
static uint8_t *buffers[3];static unsigned tokens[3],vector_checks,writes,dirty;
static Doa3ReadyDecodedSpan source[3];
static void sources(unsigned asset,unsigned count)
{
    uint32_t total=(doa3_retain_profile(asset)->bytes+2047u)&~2047u,covered=0;
    for(unsigned i=0;i<count;i++){
        uint32_t bytes=count==1?total:i+1==count?total-covered:count==3?0x80000:0x100000;
        source[i]=(Doa3ReadyDecodedSpan){.host=(uintptr_t)(buffers[i]+17+i*8),
            .owner_host=(uintptr_t)buffers[i],.owner=&tokens[i],.owner_bytes=0x10003f,
            .media_id=22,.snapshot=11,.offset=0x200000+covered,
            .owner_source_offset=0x200000+covered-(17+i*8),.bytes=bytes};
        covered+=bytes;
    }
}
static void notified_write(uint32_t pa,const void*data,unsigned bytes)
{
    assert((uint64_t)pa+bytes<=0x8000000);memcpy(ram+pa,data,bytes);writes++;dirty+=bytes;
}
static void check_vector(unsigned bank,unsigned asset,unsigned count,bool expected,bool prefix_refusal)
{
    Doa3ReadyMapTracker t;Doa3ReadyMotionCopyPlan p,old;
    memset(&p,0xa5,sizeof(p));memcpy(&old,&p,sizeof(p));assert(track(&t));uint64_t reads=transcript;
    bool ok=doa3_ready_motion_copy_plan(&t,&layout,bank,asset,22,0x200000,source,count,&p);
    assert(ok==expected);if(!ok){assert(!memcmp(&p,&old,sizeof(p)));if(prefix_refusal)assert(reads==transcript);}
    else {
        Doa3ReadyMapLoan zero;memset(&zero,0,sizeof(zero));assert(p.count==count&&p.asset==asset&&
            !memcmp(&p.destination.loan,&zero,sizeof(zero))&&p.logical_bytes==doa3_retain_profile(asset)->bytes&&
            p.source_fnv64==doa3_retain_profile(asset)->source_fnv64);
        uint32_t covered=0;writes=dirty=0;
        for(unsigned i=0;i<count;i++){
            assert(p.sources[i].owner==source[i].owner&&p.sources[i].host==source[i].host&&
                p.writes[i].physical==layout.motion_physical+bank*0x200000+covered&&
                p.writes[i].destination_host==p.destination.segments[0].host+covered&&
                p.writes[i].source_host==source[i].host&&
                p.writes[i].bytes==source[i].bytes&&p.writes[i].logical_offset==covered);
            notified_write(p.writes[i].physical,(void*)p.writes[i].source_host,p.writes[i].bytes);
            assert(!memcmp(ram+p.writes[i].physical,(void*)source[i].host,source[i].bytes));covered+=source[i].bytes;
        }
        notified_write(p.destination.size_store.physical,&p.destination.size_value,4);
        assert(writes==count+1&&dirty==covered+4&&covered==p.destination.size_value);
    }
    vector_checks++;
}
int main(void)
{
    ram=calloc(1,0x8000000);assert(ram);setup();
    for(unsigned i=0;i<3;i++){buffers[i]=malloc(0x10003f);assert(buffers[i]);for(unsigned k=0;k<0x10003f;k++)buffers[i][k]=(uint8_t)(k*(7+i*6)+3+i*53);}
    for(unsigned i=0;i<sizeof(doa3_retain_profiles)/sizeof(*doa3_retain_profiles);i++){
        const Doa3RetainProfile*f=&doa3_retain_profiles[i];unsigned count=f->bytes>0x100000?2:1;sources(f->id,count);
        for(unsigned bank=0;bank<4;bank++){
            Doa3ReadyMapTracker t;Doa3ReadyMapPlan p;assert(track(&t)&&doa3_ready_motion_destination_plan(&t,&layout,bank,f->id,&p));
            assert(!p.loan.owner&&!p.loan.host&&p.size_value==((f->bytes+2047u)&~2047u));
            check_vector(bank,f->id,count,true,false);
        }
    }
    sources(262,2);check_vector(0,262,0,false,true);sources(262,3);check_vector(0,262,3,false,true);sources(262,2);
    for(unsigned bad=0;bad<16;bad++){
        Doa3ReadyDecodedSpan old[2];memcpy(old,source,sizeof(old));
        switch(bad){
        case 0:source[1].owner=source[0].owner;break;
        case 1:source[1].offset++;source[1].owner_source_offset++;break;case 2:source[1].bytes--;break;
        case 3:source[0].owner_bytes=1;break;case 4:source[0].snapshot++;break;
        case 5:source[1].media_id++;break;case 6:source[0].owner=NULL;break;
        case 7:source[0].host=0;break;case 8:source[0].bytes=0;break;
        case 9:source[0].owner_host=UINTPTR_MAX-1;break;
        case 10:source[0].host=UINTPTR_MAX-1;break;
        case 11:source[0].owner_host=source[0].host=0x16000000;source[0].owner_source_offset=source[0].offset;break;
        case 12:source[1].owner_host=source[0].owner_host;source[1].host=source[0].host+64;
            source[1].owner_source_offset=source[1].offset-(source[1].host-source[1].owner_host);break;
        case 13:source[0].bytes=0x100001;source[1].offset++;source[1].owner_source_offset++;source[1].bytes--;break;
        case 14:source[0].host++;break; /* In bounds, but wrong logical position. */
        case 15:source[0].owner_source_offset=UINT64_MAX;break;
        }
        check_vector(0,262,2,false,true);memcpy(source,old,sizeof(old));
    }
    kernel_ok=false;check_vector(0,262,2,false,false);kernel_ok=true;
    put(0x488a28,0x86001000);check_vector(0,262,2,false,false);put(0x488a28,0x86000000);
    Doa3ReadyMapTracker t;Doa3ReadyMotionCopyPlan p,old;assert(track(&t));memset(&p,0xa5,sizeof(p));memcpy(&old,&p,sizeof(p));
    assert(!doa3_ready_motion_copy_plan(&t,&layout,0,262,22,UINT64_MAX-8,source,2,&p)&&!memcmp(&p,&old,sizeof(p)));
    printf("destination-only plus noncontiguous decoded vectors PASS checks=%u\n",vector_checks);
    for(unsigned i=0;i<3;i++)free(buffers[i]);
    free(ram);return 0;
}
