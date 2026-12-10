/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef BLOCK_LIBRETRO_DISK_VIEW_H
#define BLOCK_LIBRETRO_DISK_VIEW_H
#include "block/libretro-disk.h"
/* Pure capability/range query, no I/O or allocation. Zero selects ordinary
 * preadv; otherwise this bounds each retained source request. The complete
 * logical range is checked before any destination can be written. */
size_t lr_disk_read_view_max(BlockBackend *blk, uint64_t offset, uint64_t size);
uint64_t lr_disk_read_identity(BlockBackend *blk);
/* Retain an already-mapped readonly RAW optical span. No new I/O, allocation,
 * wait or fallback. BQL/current media + exact IDE0:1 identity are required.
 * Refusal clears both outputs. Release owner after the last source consumer. */
bool lr_disk_retain_ready_raw_view(BlockBackend *blk, uint64_t media_id,
                                   uint64_t offset, size_t size,
                                   const uint8_t **data, void **owner);
/* Optional direct CHD source batch; no LRDiskReq, device callback or AIO
 * owner is consumed. A live bundle is never overwritten. All calls use the
 * serialized block owner/BQL; poll/release survive underlying source close. */
#include "block/libretro-chd.h"
typedef struct LRDiskCHDBatch {
    LRCHDBatch decoded;
    uintptr_t backend_identity,decoder_identity;
    uint64_t media_id,image_base,disc_bytes,offset;
    size_t length;
    uint8_t raw_sha1[20],sha1[20];
} LRDiskCHDBatch;
int lr_disk_submit_chd_batch(BlockBackend *blk,uint64_t media_id,
    uint64_t offset,size_t length,LRDiskCHDBatch *out);
/* This current-source proof is mandatory before any consumer accepts bytes.
 * Poll alone proves only retained immutable decoded-data readiness. */
bool lr_disk_chd_batch_matches(BlockBackend *blk,const LRDiskCHDBatch *batch);
int lr_disk_poll_chd_batch(const LRDiskCHDBatch *batch,LRCHDSpan spans[2]);
void lr_disk_release_chd_batch(LRDiskCHDBatch *batch);
#endif
