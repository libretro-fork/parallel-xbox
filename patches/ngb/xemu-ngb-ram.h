/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef XEMU_NGB_RAM_H
#define XEMU_NGB_RAM_H
#include <stdbool.h>
#include <stdint.h>
#include "xemu-ngb-expansion-state.h"
#include "xemu-ngb-empty-mm-state.h"
#include "xemu-ngb-handoff-api.h"
typedef struct CPUState CPUState;
typedef struct BlockBackend BlockBackend;
bool xemu_ngb_ram_configure(bool requested,uint32_t actual_ram);
void xemu_ngb_ram_disc(BlockBackend *disc,bool qualified);
bool xemu_ngb_ram_retire(bool unloading);
bool xemu_ngb_empty_mm_active(void);
bool xemu_ngb_empty_mm_save(NgbEmptyMmState *);
bool xemu_ngb_empty_mm_media_state(NgbEmptyMmState *);
bool xemu_ngb_empty_mm_restore_idle(void);
bool xemu_ngb_empty_mm_loaded_proof(void);
bool xemu_ngb_empty_mm_restore(void);
bool xemu_ngb_ram_hook_pc(uint64_t pc);
bool xemu_ngb_ram_direct_block(uint64_t pc);
void xemu_ngb_ram_apply(CPUState *,uint64_t pc);
bool ngb_ram_state_enabled(void);
bool ngb_ram_state_typed(void);
bool ngb_ram_state_pending(void);
uint64_t ngb_ram_state_disc_bytes(void);
bool ngb_ram_state_save(NgbExpansionState *);
bool ngb_ram_state_restore(const NgbExpansionState *);
#endif
