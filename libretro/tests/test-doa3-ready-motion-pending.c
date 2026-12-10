/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
/* Only transport identities are modeled here. The included ownership state
 * machine is the actual runtime source; caller/source/map proofs have their
 * independent actual-header fixtures. */
typedef struct { uint32_t sp; } Context;
typedef struct { Context context; uint32_t asset,file_bytes,rounded_bytes;
    uint64_t source_fnv64; } Doa3ReadyMotionProof;
typedef struct { uint32_t cache_physical,motion_physical,motion_bytes; } Doa3UpperLayout;
typedef struct { uint32_t asset_id,file_bytes,rounded_bytes;uint64_t source_fnv64; } Doa3ReadyMotionSource;
static unsigned releases;
static int token;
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
    puts("pending lease transfer/refusal/retry/cancel/longjmp-boundary PASS");
}
