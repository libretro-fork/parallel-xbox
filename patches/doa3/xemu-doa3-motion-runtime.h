/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef XEMU_DOA3_MOTION_RUNTIME_H
#define XEMU_DOA3_MOTION_RUNTIME_H
#include "xemu-doa3-retain-state.h"
typedef struct CPUState CPUState;
void xemu_doa3_motion_configure(bool requested,uint32_t actual_ram,bool source_eligible);
bool xemu_doa3_motion_requested(void);
/* Effective asset suspension does not change the requested restore policy. */
bool xemu_doa3_motion_asset_suspended(void);
bool xemu_doa3_motion_restore_requested(void);
bool xemu_doa3_motion_restore_transaction(const LRDoa3CacheState *,const Doa3MotionState *);
bool xemu_doa3_motion_pending(void);
/* Entry-time exclusion covers only the synthetic native allocation call.
 * Constructor completion remains a separate savestate gate. */
bool xemu_doa3_motion_native_pending(void);
bool xemu_doa3_motion_begin_reset(uint32_t old_cache_physical,uint32_t old_cache_bytes);
bool xemu_doa3_motion_unload(uint32_t old_cache_physical,uint32_t old_cache_bytes);
uint32_t xemu_doa3_motion_watch(void);
void xemu_doa3_motion_entry(CPUState *,uint64_t pc);
bool xemu_doa3_motion_state(Doa3MotionState *out);
bool xemu_doa3_motion_restore(const Doa3MotionState *saved);
bool xemu_doa3_motion_restore_retained(const Doa3MotionState *saved);
/* Completed allocation identity only; retention I/O performs its own epoch proof. */
bool xemu_doa3_motion_owner(uint32_t *physical,uint32_t *bytes);
bool xemu_doa3_motion_restore_legacy(void);
#endif
