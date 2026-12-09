/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef XEMU_DOA3_EXPANSION_H
#define XEMU_DOA3_EXPANSION_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define DOA3_EXPANSION_BYTES UINT32_C(0x01010000)
#define DOA3_EXPANSION_ENTRY UINT32_C(0x001651a5)
typedef struct CPUState CPUState;
typedef bool (*Doa3ExpansionPublisher)(uint32_t physical, uint32_t bytes);
/* Independent title startup policy; does not require expansion RAM. */
void xemu_doa3_fast_io_configure(bool enabled);
uint32_t xemu_doa3_kernel_allocator(void);
bool xemu_doa3_kernel_pending(void);
/* Exact completed private contiguous PFN-run binding; read-only. */
bool xemu_doa3_kernel_allocation(uint32_t physical, uint32_t bytes);
bool xemu_doa3_kernel_ready(void);
/* After RAM/kernel load, before restoring any reservation or resuming CPU. */
bool xemu_doa3_kernel_restore(bool extended_layout);
/* Load-time policy. Changing this does not release a live guest allocation. */
void xemu_doa3_expansion_configure(bool enabled, uint32_t actual_ram_bytes);
/* Explicit backend opt-in: mapped raw ISO needs no additional payload cache.
 * Does not disarm the independently validated title startup bypass. */
void xemu_doa3_expansion_set_reservation_required(bool required);
/* Set before guest execution. False publication leaves the genuine kernel
 * reservation owned but unused until reset; it never becomes a borrowed hole. */
void xemu_doa3_expansion_set_publisher(Doa3ExpansionPublisher publisher);
/* Only after the old machine has stopped. No synthetic guest free is issued. */
void xemu_doa3_expansion_reset(void);
bool xemu_doa3_expansion_pending(void);
bool xemu_doa3_expansion_enabled(void);
bool xemu_doa3_expansion_active(void);
bool xemu_doa3_expansion_reservation(uint32_t *physical, uint32_t *bytes);
/* Root must validate the state schema/media/layout BEFORE loading RAM. Call
 * after RAM/kernel restore, with CPU stopped; this does not initialize tags or
 * call the publisher (the separately restored cache must validate its header). */
bool xemu_doa3_expansion_restore(uint32_t physical, uint32_t bytes);
uint32_t xemu_doa3_expansion_probe(const uint8_t *header, size_t hsize,
                                 const uint8_t *cert, size_t csize);
/* Execution-time entry helper; may leave the current TB without returning. */
void xemu_doa3_expansion_entry(CPUState *cpu, uint64_t pc);
#endif
