/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef XEMU_DOA3_SECTOR_CACHE_H
#define XEMU_DOA3_SECTOR_CACHE_H
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#define LR_DOA3_CACHE_VERSION 2u
#define LR_DOA3_CACHE_CONFIGURED 1u
#define LR_DOA3_CACHE_RESERVED 2u
#define LR_DOA3_CACHE_RAW_NATIVE 4u
#define LR_DOA3_CACHE_CHD 8u
/* Outer state ownership: actual completed private kernel MM layout, not merely
 * the configured option. Cache/disc identity excludes this independently
 * attested bit; state restore validates it before reusing a reservation. */
#define LR_DOA3_CACHE_KERNEL_MM 16u
#define LR_DOA3_CACHE_ALLOCATION UINT32_C(0x01010000)
/* Serialize fields explicitly: host padding is not a state format. */
typedef struct LRDoa3CacheState {
    uint32_t version, flags, physical_base, allocation_size, profile_id;
    uint64_t partition_base, disc_bytes;
    uint8_t raw_sha1[20], sha1[20];
} LRDoa3CacheState;
/* BQL/CPU-stopped owner only. Configuration does not allocate guest RAM. */
bool lr_doa3_cache_configure(bool enabled);
bool lr_doa3_cache_backend_eligible(void);
bool lr_doa3_cache_register(uint32_t physical_base, uint32_t length);
/* Query refuses outstanding borrowed cache views/provider wrappers. */
bool lr_doa3_cache_state(LRDoa3CacheState *state);
/* Before live state mutation: current option/disc/layout compatibility only. */
bool lr_doa3_cache_compatible(const LRDoa3CacheState *state);
/* After RAM restore: rebind and validate; malformed cache metadata disables
 * hits while retaining ownership of the restored kernel allocation. */
bool lr_doa3_cache_restore(const LRDoa3CacheState *state);
/* Drop RAM binding after drain, retaining configured mode/disc identity.
 * configure(false) additionally ends the mode. Guest allocation is not freed. */
bool lr_doa3_cache_disable(void);
/* Shared DMA adapter: no destination mapping is held across provider waits. */
struct BlockBackend; struct BlockAIOCB; struct QEMUSGList;
struct BlockAIOCB *lr_disk_aio_read_view_dma(struct BlockBackend *,int64_t,size_t,
    const void **,void **,void (*)(void *,int),void *,struct QEMUSGList *);
bool lr_doa3_cache_mapped_destination_safe(void *host,size_t bytes);
/* DMA-only cache composites keep one provider/owner. Clamp each final copy to
 * a pinned span; ordinary owners retain their existing contiguous source. */
bool lr_doa3_cache_is_composite(void *owner);
const void *lr_doa3_cache_read_slice(void *owner,const void *data,
                                    size_t position,size_t *bytes);
#endif
