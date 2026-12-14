/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef XEMU_NGB_HANDOFF_API_H
#define XEMU_NGB_HANDOFF_API_H
#include "xemu-ngb-handoff.h"
#include "xemu-ngb-common-role.h"
#include "patches/doa3/xemu-doa3-kernel-owners.h"
/* All calls are under BQL after old graph retirement and source drain.
 * REFUSED is not ABSENT: a typed invalid/pending owner cannot fall through. */
enum NgbHandoffResult xemu_doa3_retire_prepare(Doa3UpperRead,void *,uint64_t,
    uint32_t,bool,Doa3KernelBootPlan *,NgbHandoffTicket *);
bool xemu_doa3_retire_finish(const NgbHandoffTicket *,Doa3UpperRead,void *);
void xemu_doa3_retire_cancel(void);
bool xemu_doa3_retire_pending(void);
bool xemu_doa3_mm_claimed(void);
bool xemu_doa3_empty_mm_quiet(void);
uint64_t xemu_doa3_retire_generation(void);
uint64_t xemu_ngb_retire_generation(void);
bool xemu_doa3_empty_mm_native_recipe(Doa3UpperRead,void *);
/* Only the new DOA3 target's expected pre-MM/reset state, with no native
 * continuation or I/O owner. Not a general replacement for fast_io_pending. */
bool xemu_doa3_retire_boot_quiet(bool finishing);
enum NgbHandoffResult xemu_ngb_retire_prepare(Doa3UpperRead,void *,uint64_t,
    uint32_t,bool,bool,Doa3KernelBootPlan *,NgbHandoffTicket *);
bool xemu_ngb_retire_finish(const NgbHandoffTicket *,bool,Doa3UpperRead,void *);
void xemu_ngb_retire_cancel(void);
bool xemu_ngb_retire_pending(void);
/* Canonical new pool AND restored original hook, never the old allocation
 * geometry after the native initializer has already reclaimed that pool. */
static inline bool ngb_handoff_canonical(Doa3UpperRead read,void *opaque)
{
    static const uint8_t native[5]={0xb8,0x67,0,0xff,3};uint8_t actual[5];
    return read&&doa3_kernel_boot_attest(read,opaque)&&
           read(opaque,DOA3_MM_BOOT_CALL,actual,sizeof(actual))&&
           !memcmp(actual,native,sizeof(actual));
}
#endif
