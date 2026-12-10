/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Deferred motion transport. A host lease may survive the mandatory
 * native yield; guest mappings, RAM pins and preflight plans never do. This
 * ownership layer performs no guest writes or CPU edits. */
enum { READY_MOTION_IDLE, READY_MOTION_ARMED, READY_MOTION_RETRY };
enum { READY_MOTION_RAW, READY_MOTION_CHD };
typedef struct {
    unsigned state, source_kind;
    Doa3ReadyMotionProof request;
    Doa3UpperLayout owners;
    Doa3ReadyMotionSource source;
    uint32_t fix_sp, paired_word, saved_ebx;
    uint64_t media;
    uint64_t hdd_media, hdd_write;
    const uint8_t *data;
    void *owner;
    LRDiskCHDBatch batch;
} Doa3ReadyMotionPending;
static Doa3ReadyMotionPending ready_motion_pending;

static bool ready_motion_pending_source(const Doa3ReadyMotionPending *p)
{
    uint8_t zero[20] = {0};
    if (p->source_kind == READY_MOTION_RAW)
        return p->owner && p->data && !p->batch.decoded.count &&
            !p->batch.decoded.request[0] && !p->batch.decoded.request[1] &&
            !p->batch.decoded.offset && !p->batch.decoded.length &&
            !p->batch.backend_identity && !p->batch.decoder_identity &&
            !p->batch.media_id && !p->batch.image_base && !p->batch.disc_bytes &&
            !p->batch.offset && !p->batch.length &&
            !memcmp(p->batch.raw_sha1, zero, sizeof(zero)) &&
            !memcmp(p->batch.sha1, zero, sizeof(zero));
    return p->source_kind == READY_MOTION_CHD && !p->owner && !p->data &&
        p->batch.decoded.count >= 1 && p->batch.decoded.count <= 2 &&
        p->batch.decoded.request[0] &&
        (p->batch.decoded.count == 1 ? !p->batch.decoded.request[1] :
            p->batch.decoded.request[1] &&
            p->batch.decoded.request[1] != p->batch.decoded.request[0]) &&
        p->batch.media_id == p->media &&
        p->batch.offset == p->source.source_offset &&
        p->batch.length == p->source.rounded_bytes &&
        p->batch.decoded.length == p->batch.length &&
        p->batch.image_base <= UINT64_MAX - p->batch.offset &&
        p->batch.decoded.offset == p->batch.image_base + p->batch.offset;
}

static void ready_motion_pending_source_release(Doa3ReadyMotionPending *p)
{
    if (p->source_kind == READY_MOTION_CHD) {
        lr_disk_release_chd_batch(&p->batch);
    } else if (p->source_kind == READY_MOTION_RAW && p->owner) {
        lr_disk_release_read_view(p->owner);
    }
    p->owner = NULL;
    p->data = NULL;
}

bool xemu_doa3_ready_motion_pending(void)
{
    return ready_motion_pending.state != READY_MOTION_IDLE;
}

static void ready_motion_pending_release(void)
{
    /* Normal publication releases the source lease after payload and size writes.
     * Reset/stop releases it only after abandoning the old CPU continuation.
     * There is no host work left during ordinary native fixup: its complete
     * progress is guest CPU/RAM state and may be serialized normally. */
    Doa3ReadyMotionPending old = ready_motion_pending;
    memset(&ready_motion_pending, 0, sizeof(ready_motion_pending));
    ready_motion_pending_source_release(&old);
}

void xemu_doa3_ready_motion_cancel(void)
{
    ready_motion_pending_release();
}

static bool ready_motion_pending_arm(const Doa3ReadyMotionPending *p)
{
    if (!p || ready_motion_pending.state != READY_MOTION_IDLE ||
        p->state != READY_MOTION_ARMED || !ready_motion_pending_source(p) ||
        !p->media || p->request.context.sp > UINT32_MAX - 8 ||
        p->fix_sp != p->request.context.sp + 8 ||
        p->request.asset != p->source.asset_id ||
        p->request.file_bytes != p->source.file_bytes ||
        p->request.rounded_bytes != p->source.rounded_bytes ||
        p->request.source_fnv64 != p->source.source_fnv64) {
        return false;
    }
    ready_motion_pending = *p;
    return true; /* Ownership transfers only on success. */
}

static bool ready_motion_pending_retry(void)
{
    if (ready_motion_pending.state != READY_MOTION_ARMED) {
        return false;
    }
    Doa3ReadyMotionPending old = ready_motion_pending;
    ready_motion_pending.owner = NULL;
    ready_motion_pending.data = NULL;
    memset(&ready_motion_pending.batch, 0, sizeof(ready_motion_pending.batch));
    ready_motion_pending.state = READY_MOTION_RETRY;
    ready_motion_pending_source_release(&old);
    return true;
}

static bool ready_motion_pending_detach(Doa3ReadyMotionPending *local)
{
    /* Global pending still blocks state I/O; local owns the source across
     * notified writes even if a callback cancels the global token. */
    if (!local || ready_motion_pending.state != READY_MOTION_ARMED ||
        local->state != READY_MOTION_ARMED ||
        ready_motion_pending.request.context.epoch != local->request.context.epoch ||
        ready_motion_pending.source_kind != local->source_kind ||
        ready_motion_pending.owner != local->owner ||
        ready_motion_pending.data != local->data ||
        ready_motion_pending.batch.decoded.request[0] != local->batch.decoded.request[0] ||
        ready_motion_pending.batch.decoded.request[1] != local->batch.decoded.request[1] ||
        !ready_motion_pending_source(local)) return false;
    ready_motion_pending.owner = NULL;
    ready_motion_pending.data = NULL;
    memset(&ready_motion_pending.batch, 0, sizeof(ready_motion_pending.batch));
    return true;
}

/* Invoke only AFTER proving the exact surviving retry frame. Clear before
 * retain_entry can longjmp on an existing retained hit. The local caller
 * must remember true and suppress this read's own post-retain arming. */
static bool ready_motion_pending_consume_retry(void)
{
    if (ready_motion_pending.state != READY_MOTION_RETRY) {
        return false;
    }
    memset(&ready_motion_pending, 0, sizeof(ready_motion_pending));
    return true;
}
