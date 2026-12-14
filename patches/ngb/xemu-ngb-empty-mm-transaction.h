/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef XEMU_NGB_EMPTY_MM_TRANSACTION_H
#define XEMU_NGB_EMPTY_MM_TRANSACTION_H
#include "xemu-ngb-empty-mm-state.h"
/* Ordering/data binding only. The UI owns the sole live instance. Only the
 * actual migration success path may call loaded(); this pure type supplies
 * neither CPU ownership nor loaded-RAM proof. */
enum NgbEmptyRestorePhase {NGB_EMPTY_RESTORE_IDLE,NGB_EMPTY_RESTORE_PREPARED,
                          NGB_EMPTY_RESTORE_LOADED,NGB_EMPTY_RESTORE_PROVING,
                          NGB_EMPTY_RESTORE_COMMITTING};
typedef struct NgbEmptyRestoreTicket {
    uint64_t generation,ngb_generation,doa_generation;
    NgbEmptyMmState claim;
} NgbEmptyRestoreTicket;
typedef struct NgbEmptyRestoreFlow {
    uint64_t generation;
    enum NgbEmptyRestorePhase phase;
    NgbEmptyRestoreTicket ticket;
} NgbEmptyRestoreFlow;
static inline bool ngb_empty_restore_equal(const NgbEmptyRestoreTicket *a,
                                          const NgbEmptyRestoreTicket *b)
{
    return a&&b&&a->generation&&a->generation==b->generation&&
        a->ngb_generation==b->ngb_generation&&a->doa_generation==b->doa_generation&&
        ngb_empty_mm_same_media(&a->claim,&b->claim);
}
static inline void ngb_empty_restore_end(NgbEmptyRestoreFlow *f)
{
    if(!f)return;
    if(f->generation<UINT64_MAX)f->generation++;
    f->phase=NGB_EMPTY_RESTORE_IDLE;f->ticket=(NgbEmptyRestoreTicket){0};
}
static inline bool ngb_empty_restore_begin(NgbEmptyRestoreFlow *f,
    const NgbEmptyMmState *claim,uint64_t ngb,uint64_t doa,NgbEmptyRestoreTicket *out)
{
    if(!f||!out||!ngb_empty_mm_valid(claim)||f->phase!=NGB_EMPTY_RESTORE_IDLE||
       !f->generation||f->generation>=UINT64_MAX-1||!ngb||!doa||
       ngb>=UINT64_MAX-1||doa>=UINT64_MAX-1)return false;
    NgbEmptyRestoreTicket proposed={.generation=f->generation+1,
        .ngb_generation=ngb,.doa_generation=doa,.claim=*claim};
    f->generation=proposed.generation;f->ticket=proposed;
    f->phase=NGB_EMPTY_RESTORE_PREPARED;*out=proposed;return true;
}
static inline bool ngb_empty_restore_loaded(NgbEmptyRestoreFlow *f,
    const NgbEmptyRestoreTicket *ticket,uint64_t ngb,uint64_t doa)
{
    if(!f||f->phase!=NGB_EMPTY_RESTORE_PREPARED||
       !ngb_empty_restore_equal(&f->ticket,ticket)||f->generation!=ticket->generation||
       ngb!=ticket->ngb_generation||doa!=ticket->doa_generation)return false;
    f->phase=NGB_EMPTY_RESTORE_LOADED;return true;
}
static inline bool ngb_empty_restore_query(const NgbEmptyRestoreFlow *f,
                                          NgbEmptyRestoreTicket *out)
{
    if(!f||!out||f->phase!=NGB_EMPTY_RESTORE_LOADED||
       f->generation!=f->ticket.generation||!ngb_empty_mm_valid(&f->ticket.claim)||
       !f->ticket.ngb_generation||!f->ticket.doa_generation||
       f->ticket.ngb_generation==UINT64_MAX||f->ticket.doa_generation==UINT64_MAX)return false;
    *out=f->ticket;return true;
}
static inline bool ngb_empty_restore_proof_enter(NgbEmptyRestoreFlow *f,
    const NgbEmptyRestoreTicket *ticket,uint64_t ngb,uint64_t doa)
{
    if(!f||f->phase!=NGB_EMPTY_RESTORE_LOADED||
       !ngb_empty_restore_equal(&f->ticket,ticket)||f->generation!=ticket->generation||
       ngb!=ticket->ngb_generation||doa!=ticket->doa_generation||
       f->generation==UINT64_MAX)return false;
    f->phase=NGB_EMPTY_RESTORE_PROVING;return true;
}
static inline bool ngb_empty_restore_commit_enter(NgbEmptyRestoreFlow *f,
    const NgbEmptyRestoreTicket *ticket,uint64_t ngb,uint64_t doa)
{
    if(!f||f->phase!=NGB_EMPTY_RESTORE_PROVING||
       !ngb_empty_restore_equal(&f->ticket,ticket)||f->generation!=ticket->generation||
       ngb!=ticket->ngb_generation||doa!=ticket->doa_generation||
       f->generation==UINT64_MAX)return false;
    f->phase=NGB_EMPTY_RESTORE_COMMITTING;return true;
}
#endif
