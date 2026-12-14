/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef XEMU_NGB_HANDOFF_H
#define XEMU_NGB_HANDOFF_H
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

enum NgbHandoffResult { NGB_HANDOFF_REFUSED=-1,NGB_HANDOFF_ABSENT=0,NGB_HANDOFF_PREPARED=1 };
typedef struct NgbHandoffTicket {
    uint64_t generation;
    uint32_t provider,owner[3];
} NgbHandoffTicket;
typedef struct NgbHandoffClock {
    uint64_t generation;
    bool armed;
    NgbHandoffTicket prepared;
} NgbHandoffClock;

/* Invalidation never releases a guest owner. Saturation permanently refuses
 * new transfers rather than wrapping and accepting an ABA-reused token. */
static inline void ngb_handoff_cancel(NgbHandoffClock *clock)
{
    if(!clock)return;
    if(clock->generation<UINT64_MAX)clock->generation++;
    clock->armed=false;
    memset(&clock->prepared,0,sizeof(clock->prepared));
}
static inline bool ngb_handoff_equal(const NgbHandoffTicket *a,const NgbHandoffTicket *b)
{
    return a&&b&&a->generation==b->generation&&a->provider==b->provider&&
           a->owner[0]==b->owner[0]&&a->owner[1]==b->owner[1]&&a->owner[2]==b->owner[2];
}
/* Presence is independent of the owner words: an installed empty pool is a
 * typed retirement, not permission to fall through to ordinary boot setup.
 * Caller supplies freshly proved title-specific ownership and quiescence. */
static inline enum NgbHandoffResult ngb_handoff_prepare(NgbHandoffClock *clock,
    bool present,uint32_t provider,const uint32_t owner[3],bool quiet,bool old_proof,
    NgbHandoffTicket *out)
{
    if(!clock||!out)return NGB_HANDOFF_REFUSED;
    if(!present)return clock->armed?NGB_HANDOFF_REFUSED:NGB_HANDOFF_ABSENT;
    if(!provider||!owner||!quiet||!old_proof||clock->armed||
       !clock->generation||clock->generation==UINT64_MAX)return NGB_HANDOFF_REFUSED;
    NgbHandoffTicket ticket={.generation=clock->generation,.provider=provider,
        .owner={owner[0],owner[1],owner[2]}};
    clock->prepared=ticket;clock->armed=true;*out=ticket;
    return NGB_HANDOFF_PREPARED;
}
/* This consumes a preparation only. The caller may then clear exactly its
 * retired descriptor, leaving requested/live/eligible/version state alone. */
static inline bool ngb_handoff_finish(NgbHandoffClock *clock,const NgbHandoffTicket *ticket,
    bool present,uint32_t provider,const uint32_t owner[3],bool quiet,bool new_proof)
{
    if(!clock||!ticket||!owner||!present||!quiet||!new_proof||!clock->armed||
       !clock->generation||clock->generation==UINT64_MAX)return false;
    NgbHandoffTicket current={.generation=clock->generation,.provider=provider,
        .owner={owner[0],owner[1],owner[2]}};
    if(!ngb_handoff_equal(ticket,&clock->prepared)||!ngb_handoff_equal(ticket,&current))return false;
    ngb_handoff_cancel(clock);return true;
}
#endif
