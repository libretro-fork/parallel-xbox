/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "doa3-ready-chd-batch-types.h"
/* Only transport identities are modeled here. The included ownership state
 * machine is the actual runtime source; caller/source/map proofs have their
 * independent actual-header fixtures. */
typedef struct { uint32_t sp; uint64_t epoch; } Context;
typedef struct { Context context; uint32_t asset,file_bytes,rounded_bytes;
    uint64_t source_fnv64; } Doa3ReadyMotionProof;
typedef struct { uint32_t cache_physical,motion_physical,motion_bytes; } Doa3UpperLayout;
typedef struct { uint32_t asset_id,file_bytes,rounded_bytes;uint64_t source_fnv64,source_offset; } Doa3ReadyMotionSource;
static unsigned releases;
static int token;
static unsigned batch_releases;
static void lr_disk_release_chd_batch(LRDiskCHDBatch *b)
{ if(b->decoded.count){assert(b->decoded.count<=2);batch_releases++;}memset(b,0,sizeof(*b)); }
static void lr_disk_release_read_view(void *owner)
{ assert(owner==&token);releases++; }
#include "pending.inc"
static Doa3ReadyMotionPending valid(void)
{
    return (Doa3ReadyMotionPending){.state=READY_MOTION_ARMED,
        .request={.context={.sp=0x1000},.asset=574,.file_bytes=100,
            .rounded_bytes=2048,.source_fnv64=123},
        .source={.asset_id=574,.file_bytes=100,.rounded_bytes=2048,.source_fnv64=123},
        .fix_sp=0x1008,.media=7,.data=(const uint8_t*)&token,.owner=&token};
}
int main(void)
{
    Doa3ReadyMotionPending p=valid(),zero={0};
    assert(!xemu_doa3_ready_motion_pending());
    assert(!ready_motion_pending_retry());
    assert(!ready_motion_pending_consume_retry());
    assert(!ready_motion_pending_arm(NULL));
    for(unsigned n=0;n<10;n++) {
        Doa3ReadyMotionPending b=p;
        switch(n){case 0:b.state=READY_MOTION_IDLE;break;
        case 1:b.owner=NULL;break;case 2:b.data=NULL;break;
        case 3:b.media=0;break;case 4:b.fix_sp++;break;
        case 5:b.request.context.sp=UINT32_MAX-3;break;
        case 6:b.source.asset_id++;break;case 7:b.source.file_bytes++;break;
        case 8:b.source.rounded_bytes++;break;case 9:b.source.source_fnv64++;break;}
        assert(!ready_motion_pending_arm(&b));
        assert(!memcmp(&ready_motion_pending,&zero,sizeof(zero)));
        assert(!releases);
    }
    assert(ready_motion_pending_arm(&p));
    assert(xemu_doa3_ready_motion_pending());
    assert(!ready_motion_pending_arm(&p)); /* Does not steal caller's lease. */
    assert(!releases);
    assert(ready_motion_pending_retry());
    assert(releases==1&&xemu_doa3_ready_motion_pending());
    assert(!ready_motion_pending.owner&&!ready_motion_pending.data);
    assert(!ready_motion_pending_retry());assert(releases==1);
    assert(ready_motion_pending_consume_retry());
    assert(!xemu_doa3_ready_motion_pending());
    assert(!memcmp(&ready_motion_pending,&zero,sizeof(zero)));
    assert(!ready_motion_pending_consume_retry());
    /* A retained hit may longjmp here: the token and owner are already gone. */
    xemu_doa3_ready_motion_cancel();assert(releases==1);
    assert(ready_motion_pending_arm(&p));
    xemu_doa3_ready_motion_cancel();assert(releases==2);
    xemu_doa3_ready_motion_cancel();assert(releases==2);
    assert(ready_motion_pending_arm(&p));assert(ready_motion_pending_retry());
    xemu_doa3_ready_motion_cancel();assert(releases==3);
    assert(!memcmp(&ready_motion_pending,&zero,sizeof(zero)));
    p=valid();p.source_kind=READY_MOTION_CHD;p.owner=NULL;p.data=NULL;
    p.batch=(LRDiskCHDBatch){.decoded={.request={&token,&releases},.count=2,.length=2048},
        .media_id=7,.length=2048};
    for(unsigned n=0;n<8;n++){
        Doa3ReadyMotionPending b=p;
        switch(n){case 0:b.source_kind=88;break;case 1:b.owner=&token;break;
        case 2:b.data=(const uint8_t*)&token;break;case 3:b.batch.decoded.count=3;break;
        case 4:b.batch.decoded.request[0]=NULL;break;
        case 5:b.batch.decoded.request[1]=b.batch.decoded.request[0];break;
        case 6:b.batch.offset++;break;case 7:b.batch.decoded.length--;break;}
        assert(!ready_motion_pending_arm(&b)&&!xemu_doa3_ready_motion_pending()&&!batch_releases);
    }
    Doa3ReadyMotionPending mixed=valid();mixed.batch=p.batch;
    assert(!ready_motion_pending_arm(&mixed));
    mixed=valid();mixed.batch.decoded.count=1;
    assert(!ready_motion_pending_arm(&mixed));
    assert(ready_motion_pending_arm(&p));assert(ready_motion_pending_retry());
    assert(batch_releases==1&&releases==3&&xemu_doa3_ready_motion_pending());
    assert(ready_motion_pending_consume_retry());
    assert(ready_motion_pending_arm(&p));xemu_doa3_ready_motion_cancel();
    assert(batch_releases==2&&releases==3&&!xemu_doa3_ready_motion_pending());
    assert(ready_motion_pending_arm(&p));Doa3ReadyMotionPending local=ready_motion_pending;
    assert(ready_motion_pending_detach(&local)&&xemu_doa3_ready_motion_pending());
    xemu_doa3_ready_motion_cancel();assert(batch_releases==2);
    ready_motion_pending_source_release(&local);assert(batch_releases==3);
    puts("RAW/CHD pending transfer/refusal/retry/cancel/longjmp-boundary PASS");
}
