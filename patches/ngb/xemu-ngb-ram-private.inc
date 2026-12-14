/* SPDX-License-Identifier: GPL-2.0-or-later */
static BlockBackend *ngb_ram_disc;
static bool ngb_ram_requested,ngb_ram_media,ngb_ram_reduced,ngb_ram_move_seen,ngb_ram_bank_attempted;
static unsigned ngb_ram_bank_stage;
static uint32_t ngb_ram_bank_frame,ngb_ram_bank_sp,ngb_ram_bank_cr3,ngb_ram_bank_pa,ngb_ram_bank_flags,ngb_ram_rollback_pointer;
static uint8_t ngb_ram_bank_surviving[28];
typedef struct NgbPointerRuntime {CPUState*cpu;BlockBackend*disc;uint64_t file;} NgbPointerRuntime;
