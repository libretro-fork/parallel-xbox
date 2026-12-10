/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Deferred motion transport. A host lease may survive the mandatory
 * native yield; guest mappings, RAM pins and preflight plans never do. This
 * ownership layer performs no guest writes or CPU edits. */
enum { READY_MOTION_IDLE, READY_MOTION_ARMED, READY_MOTION_RETRY };
typedef struct {
    unsigned state;
    Doa3ReadyMotionProof request;
    Doa3UpperLayout owners;
    Doa3ReadyMotionSource source;
    uint32_t fix_sp, paired_word, saved_ebx;
    uint64_t media;
    uint64_t hdd_media, hdd_write;
    const uint8_t *data;
    void *owner;
} Doa3ReadyMotionPending;
static Doa3ReadyMotionPending ready_motion_pending;

bool xemu_doa3_ready_motion_pending(void)
{
    return ready_motion_pending.state != READY_MOTION_IDLE;
}

static void ready_motion_pending_release(void)
{
    /* Normal publication releases the source lease after both RAM writes.
     * Reset/stop releases it only after abandoning the old CPU continuation.
     * There is no host work left during ordinary native fixup: its complete
     * progress is guest CPU/RAM state and may be serialized normally. */
    void *owner = ready_motion_pending.owner;
    memset(&ready_motion_pending, 0, sizeof(ready_motion_pending));
    if (owner) {
        lr_disk_release_read_view(owner);
    }
}

void xemu_doa3_ready_motion_cancel(void)
{
    ready_motion_pending_release();
}

static bool ready_motion_pending_arm(const Doa3ReadyMotionPending *p)
{
    if (!p || ready_motion_pending.state != READY_MOTION_IDLE ||
        p->state != READY_MOTION_ARMED || !p->owner || !p->data ||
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
    void *owner = ready_motion_pending.owner;
    ready_motion_pending.owner = NULL;
    ready_motion_pending.data = NULL;
    ready_motion_pending.state = READY_MOTION_RETRY;
    if (owner) {
        lr_disk_release_read_view(owner);
    }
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
