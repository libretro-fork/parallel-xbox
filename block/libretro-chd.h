/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef BLOCK_LIBRETRO_CHD_H
#define BLOCK_LIBRETRO_CHD_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct LRCHD LRCHD;
typedef struct LRCHDRequest LRCHDRequest;
#define LR_CHD_SLOTS 8
#define LR_CHD_MAX_READ (1024 * 1024)

/* Source ownership transfers only on successful open. read is a whole,
 * positional read returning 0 or -errno. A view, if offered, stays stable
 * through source close. After open, only the decoder worker accesses it.
 * close runs after that worker joins; decoded views do not borrow the file. */
typedef struct LRCHDSource {
    void *opaque;
    uint64_t size;
    int (*read)(void *, uint64_t, void *, size_t);
    const uint8_t *(*view)(void *, uint64_t, size_t);
    void (*close)(void *);
    /* Optional thread-safe wake signal only; never a guest callback. */
    void (*notify)(void *);
    void *notify_opaque;
} LRCHDSource;

/* Lifecycle only: open parses metadata synchronously, then starts one owner.
 * Initially accepts self-contained cooked DVD images (unit 2048, trackless or
 * one synthesised full-image DVD run, no CD/GD tracks or external parent). No partially decoded/unsupported layout is mounted. */
LRCHD *lr_chd_open(const LRCHDSource *source, int *error);
/* Lifecycle metadata only. Waits on a lock-free eventcount; never call from
 * guest I/O, retro_run, frame polling, cancellation or savestate callbacks. */
int lr_chd_read_metadata(LRCHD *chd, uint64_t offset, void *data, size_t len);
uint64_t lr_chd_size(const LRCHD *chd);
/* Immutable parsed header identity; false if either checksum is absent. */
bool lr_chd_identity(const LRCHD *chd, uint8_t raw_sha1[20], uint8_t sha1[20]);
/* Lifecycle only: stops/joins the worker. Accepted requests remain pollable
 * and releasable after close, including decoded spans already handed out. */
void lr_chd_close(LRCHD *chd);

/* One serialized producer/consumer owner, plus the private worker. Submit,
 * poll and release never wait or decode, allocate payloads, copy payloads,
 * call file/VFS functions or invoke completion callbacks. Exhaustion returns
 * -EAGAIN immediately. Queue capacity and payload storage are fixed at open.
 * Request lengths must be 1..LR_CHD_MAX_READ; larger I/O must be chunked. */
int lr_chd_submit(LRCHD *chd, uint64_t offset, size_t len, LRCHDRequest **out);
/* Fixed caller-owned batch, using the existing request slots and decoder.
 * Submit accepts1..2MiB, split at LR_CHD_MAX_READ. All slots and queue space
 * are admitted before one atomic pointer-array publication. A dedicated
 * zero-initialized out remains empty on refusal; nonempty out returns-EBUSY
 * untouched. No slot/queue/notification changes on refusal, and no payload
 * allocation/copy or decode on the submitting owner. */
#define LR_CHD_BATCH_MAX 2u
typedef struct LRCHDBatch {
    LRCHDRequest *request[LR_CHD_BATCH_MAX];
    uint64_t offset;
    size_t length;
    unsigned count;
} LRCHDBatch;
typedef struct LRCHDSpan {
    const void *data;
    size_t length;
    uint64_t offset;
} LRCHDSpan;
int lr_chd_submit_batch(LRCHD *chd,uint64_t offset,size_t length,LRCHDBatch *out);
/* Nonblocking all-or-zero publication:0 pending,1 all-ready,-errno on error.
 * Both span outputs stay zero unless the entire exact batch succeeded.
 * Poll/release need no live LRCHD handle and remain valid after source close. */
int lr_chd_poll_batch(const LRCHDBatch *batch,LRCHDSpan spans[LR_CHD_BATCH_MAX]);
/* Exactly once per request; empty release is harmless. Pending requests are
 * abandoned/cancelled through the existing worker path, never reused early. */
void lr_chd_release_batch(LRCHDBatch *batch);
/* 0 pending; 1 ready success; negative errno on completed error. Successful
 * bytes are 64-byte-aligned and immutable until release. The caller dispatches guest completion. */
int lr_chd_poll(LRCHDRequest *request, const void **data, size_t *len);
/* Exactly once. Pending release abandons its result without waiting; its
 * slot is reusable only after the worker has finished touching the payload.
 * No request pointer may be used again after release. */
void lr_chd_release(LRCHDRequest *request);
#endif
