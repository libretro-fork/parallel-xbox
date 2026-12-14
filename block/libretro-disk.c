/*
 * The libretro core's disks, in place of QEMU's block layer.
 *
 * Three drives at most: the Xbox's hard disk, its DVD drive (a disc image,
 * read only, from a Redump image's game partition when that is what it
 * is), and the Chihiro media board's interface (an address space). The
 * hard disk is a qcow2 image (xbox_hdd.qcow2, as standalone xemu and
 * earlier builds have it, shared with them as it is: block/libretro-qcow2.c)
 * or a raw one (xbox_hdd.img, sparse where the host's file system allows:
 * what the core makes for a new HDD, ui/libretro.c), told apart by the
 * file's first bytes. What the devices ask of the drives (hw/ide,
 * hw/block, system/dma-helpers.c) is the part of QEMU's BlockBackend API
 * implemented here.
 *
 * An ordinary file request is done when made, on the emulator thread: a read or a
 * write is one positional system call into the guest's own memory (the
 * request's I/O vector), and its completion runs from its fixed slot at the
 * next pass of the frame loop, as QEMU's callers expect (never inside the
 * call that made the request). No coroutine, no thread pool, no thread
 * switch, no allocation. What a request takes on the guest's time is
 * therefore fixed for ordinary synchronous files: none. Compressed media
 * uses the separate deferred provider described below and may be pending
 * across frames or state snapshots. The frame loop
 * waits for a completion as for the GPU (lr_disk_pending,
 * ui/libretro.c), so a guest idling on its disk does not skip ahead to its
 * next timer first.
 *
 * A deferred provider reserves the same owner slot, but its private result
 * may be unfinished across frames. Poll checks readiness once per pass; its
 * work is not a device-busy wait reason. Only the serialized owner publishes
 * a completion. Cancellation abandons the provider without waiting or copying
 * into guest memory. Devices must snapshot/replay unfinished commands before
 * mounting asynchronous media; generic drain only makes ready progress.
 *
 * A guest's flush (ATA FLUSH CACHE) completes at once on a raw image: a
 * write is in the host's page cache when it returns, which a crash of the
 * frontend does not lose, so the flush would only buy safety against the
 * host itself going down, at a sync each time (each savestate and
 * run-ahead frame, through vm_stop, did one while the guest wrote). On a
 * qcow2 it syncs only when the image's tables changed since the last one.
 * The images are synced when they are closed, and when the content closes.
 * A write error is reported to the guest, as a disk's own would be,
 * and logged once: QEMU's default stops the machine on a full host disk,
 * which in a core is a game frozen for good.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "qemu/osdep.h"
#include <retro_atomic.h>
#include "libretro/dsp-ownership.h"
#include "qapi/error.h"
#include "qemu/error-report.h"
#include "qemu/iov.h"
#include "qemu/main-loop.h"
#include "qemu/memalign.h"
#include "qemu/queue.h"
#include "qemu/job.h"
#include "block/aio.h"
#include "block/block.h"
#include "block/block_int-io.h"
#include "block/snapshot.h"
#include "block/libretro-disk.h"
#include "block/libretro-disk-deferred.h"
#include "block/libretro-disk-view.h"
#include "block/libretro-file.h"
#include "block/libretro-read-view.h"
#include "block/libretro-vfs-read.h"
#include "block/libretro-qcow2.h"
#include "block/libretro-chd.h"
#include "system/block-backend.h"
#include "system/blockdev.h"
#include "hw/core/cpu.h"
#include "system/libretro-vcpu.h"
#include "system/memory.h"
#include "migration/misc.h"
#include "migration/migration.h"

#include <libretro.h>

/* ui/libretro.c: the frontend's VFS, if it has one */
extern struct retro_vfs_interface *xemu_libretro_vfs;
extern retro_vfs_read_at_t xemu_libretro_vfs_read_at;

/* requests whose completion has not run, per drive: the IDE has one in
 * flight at a time (a DMA's chunks follow one another) */
#define LR_DISK_REQS 8

typedef enum {
    LR_MEDIUM_NONE,
    LR_MEDIUM_FILE,     /* a raw image */
    LR_MEDIUM_QCOW2,    /* a qcow2 image, read and written in place */
    LR_MEDIUM_VFS,
    LR_MEDIUM_MEMORY,
    LR_MEDIUM_CHD,
} LRMediumKind;

typedef struct LRMedium {
    LRMediumKind kind;
    LRFile *file;
    LRQcow2 *qcow2;
    LRCHD *chd;
    struct retro_vfs_file_handle *vfs;
    AddressSpace *as;
    uint64_t base;      /* where the drive's data starts in the image */
    int64_t length;     /* from there */
    bool writable;
    bool xbox_disc; /* immutable classification of this mounted medium */
    int64_t vfs_position;
} LRMedium;

typedef struct LRCHDProvider {
    LRDiskProvider provider;
    LRCHD *chd;
    LRCHDRequest *request;
    const void **data;
    void **owner;
    uint64_t offset;
    size_t length;
} LRCHDProvider;

QEMU_BUILD_BUG_ON(sizeof(void *) == 8 && sizeof(LRCHDProvider) != 64);

typedef struct LRDiskReq {
    BlockAIOCB common;
    BlockBackend *blk;
    /* Keep the optional provider and flags packed inside the existing
     * Win64 slot footprint; ordinary hot metadata still fits in 64 bytes. */
    LRDiskProvider *provider;
    int ret;
    bool dispatch;      /* included in this owner dispatch snapshot */
    bool busy;          /* reserve the slot until its callback returns */
    bool completing;    /* no longer queued for cancellation/draining */
} LRDiskReq;

struct BlockBackend {
    char *name;
    DriveInfo *dinfo;
    DeviceState *dev;
    const BlockDevOps *dev_ops;
    void *dev_opaque;
    LRMedium m;
    bool wce;
    bool error_logged;
    BlockdevOnError on_read_error, on_write_error;
    retro_atomic_64_t guest_write_generation;
    int in_flight;
    int refcnt;
    LRDiskReq req[LR_DISK_REQS];
    LRCHDProvider chd_req[LR_DISK_REQS]; /* cold optional provider descriptors */
    uint64_t media_id;
    QTAILQ_ENTRY(BlockBackend) link;
};

static void doa3_cache_media_changed(BlockBackend *blk);

static const AIOCBInfo lr_disk_aiocb_info = {
    .aiocb_size = sizeof(LRDiskReq),
};

static QTAILQ_HEAD(, BlockBackend) lr_disks =
    QTAILQ_HEAD_INITIALIZER(lr_disks);

/* Private draft for block/libretro-disk.c; owner lifetime, no payload view. */
bool lr_disk_metadata_owner_current(BlockBackend *blk,uint64_t media)
{
    if(!bql_locked()||!blk||!media)return false;
    DriveInfo *disc=drive_get(IF_IDE,0,1);
    /* Compare numeric identity with the registry before dereferencing blk. */
    if(!disc||blk_by_legacy_dinfo(disc)!=blk)return false;
    return blk->dinfo==disc&&disc->type==IF_IDE&&!disc->bus&&disc->unit==1&&
        disc->media_cd&&blk->dev&&blk->media_id==media&&!blk->m.writable&&blk->m.xbox_disc&&
        blk->m.length>0&&blk->refcnt>0&&
        ((blk->m.kind==LR_MEDIUM_FILE&&blk->m.file)||
         (blk->m.kind==LR_MEDIUM_VFS&&blk->m.vfs)||
         (blk->m.kind==LR_MEDIUM_CHD&&blk->m.chd));
}
bool lr_disk_retain_metadata_owner(BlockBackend *blk,uint64_t *media)
{
    if(!media||!bql_locked()||!blk)return false;
    DriveInfo *disc=drive_get(IF_IDE,0,1);
    if(!disc||blk_by_legacy_dinfo(disc)!=blk)return false;
    uint64_t proposed=blk->media_id;
    if(!lr_disk_metadata_owner_current(blk,proposed)||blk->refcnt==INT_MAX)return false;
    blk->refcnt++;
    *media=proposed;return true;
}

int lr_disk_pending; /* ready callbacks only: may keep a guest device busy */
static int lr_disk_waiting; /* provider work: never a frame-loop wait reason */

/* Set by the media-open owner from its existing partition probe, before
 * guest commands resume. Closing/replacing LRMedium clears this with it. */
void lr_disk_set_xbox_disc(BlockBackend *blk, bool xbox_disc)
{
    if (blk) {
        if (blk->m.kind == LR_MEDIUM_CHD) return;
        blk->m.xbox_disc = xbox_disc && !blk->m.writable &&
            (blk->m.kind == LR_MEDIUM_FILE || blk->m.kind == LR_MEDIUM_VFS ||
             blk->m.kind == LR_MEDIUM_CHD);
    }
}

bool lr_disk_is_xbox_disc(BlockBackend *blk)
{
    return blk && blk->m.xbox_disc;
}

const uint8_t *lr_disk_view(BlockBackend *blk, int64_t offset, size_t size)
{
    if (!blk || blk->m.kind != LR_MEDIUM_FILE || blk->m.writable ||
        offset < 0 || offset > blk->m.length ||
        size > (uint64_t)(blk->m.length - offset) ||
        blk->m.base > INT64_MAX ||
        (uint64_t)offset > (uint64_t)INT64_MAX - blk->m.base) {
        return NULL;
    }
    return lr_file_view(blk->m.file, blk->m.base + offset, size);
}

bool lr_disk_retain_ready_raw_view(BlockBackend *blk, uint64_t media_id,
                                   uint64_t offset, size_t size,
                                   const uint8_t **data, void **owner)
{
    if (data) {
        *data = NULL;
    }
    if (owner) {
        *owner = NULL;
    }
    if (!data || !owner || (void *)data == (void *)owner ||
        !bql_locked() || !blk || !media_id ||
        blk->media_id != media_id || !blk->dinfo ||
        blk->dinfo->type != IF_IDE || blk->dinfo->bus != 0 ||
        blk->dinfo->unit != 1 || blk->m.kind != LR_MEDIUM_FILE ||
        !blk->m.file || blk->m.writable || !blk->m.xbox_disc ||
        blk->m.length < 0 || !size || offset > (uint64_t)blk->m.length ||
        size > (uint64_t)blk->m.length - offset ||
        blk->m.base > INT64_MAX || offset > INT64_MAX - blk->m.base) {
        return false;
    }
    *data = lr_file_retain_read_view(blk->m.file, blk->m.base + offset,
                                     size, owner);
    return *data != NULL;
}

static bool lr_disk_chd_batch_empty(const LRDiskCHDBatch *b)
{
    static const uint8_t zero[20];
    return b && !b->decoded.count && !b->decoded.length && !b->decoded.offset &&
        !b->decoded.request[0] && !b->decoded.request[1] &&
        !b->backend_identity && !b->decoder_identity && !b->media_id &&
        !b->image_base && !b->disc_bytes && !b->offset && !b->length &&
        !memcmp(b->raw_sha1,zero,20) && !memcmp(b->sha1,zero,20);
}
static bool lr_disk_chd_source_backend(BlockBackend *blk,uint64_t media)
{
    if (!bql_locked() || !blk || !media) return false;
    /* A caller may carry only a numeric identity across a notified read.
     * Compare with the live registry before dereferencing that old pointer. */
    DriveInfo *disc=drive_get(IF_IDE,0,1);
    if (!disc || blk_by_legacy_dinfo(disc)!=blk) return false;
    if (blk->media_id!=media || blk->dinfo!=disc ||
        blk->dinfo->type!=IF_IDE || blk->dinfo->bus ||
        blk->dinfo->unit!=1 || !blk->dinfo->media_cd ||
        blk->m.kind!=LR_MEDIUM_CHD || !blk->m.chd ||
        blk->m.writable || !blk->m.xbox_disc || blk->m.length<=0 ||
        blk->m.base>INT64_MAX) return false;
    uint64_t bytes=lr_chd_size(blk->m.chd);
    return blk->m.base<=bytes && (uint64_t)blk->m.length<=bytes-blk->m.base;
}
int lr_disk_submit_chd_batch(BlockBackend *blk,uint64_t media,
    uint64_t offset,size_t length,LRDiskCHDBatch *out)
{
    if (!out) return -EINVAL;
    if (!lr_disk_chd_batch_empty(out)) return -EBUSY;
    if (!lr_disk_chd_source_backend(blk,media) || !length ||
        length>(size_t)LR_CHD_MAX_READ*2 || offset>(uint64_t)blk->m.length ||
        length>(uint64_t)blk->m.length-offset ||
        offset>INT64_MAX-blk->m.base || length>INT64_MAX-blk->m.base-offset)
        return -EINVAL;
    LRDiskCHDBatch b={0};
    if (!lr_chd_identity(blk->m.chd,b.raw_sha1,b.sha1)) return -ENOTSUP;
    b.backend_identity=(uintptr_t)blk;b.decoder_identity=(uintptr_t)blk->m.chd;
    b.media_id=media;b.image_base=blk->m.base;b.disc_bytes=blk->m.length;
    b.offset=offset;b.length=length;
    int result=lr_chd_submit_batch(blk->m.chd,b.image_base+offset,length,&b.decoded);
    if (result) return result;
    *out=b;return 0;
}
static bool lr_disk_chd_batch_descriptor(const LRDiskCHDBatch *b)
{
    return b && b->backend_identity && b->decoder_identity && b->media_id &&
        b->length && b->length<=(size_t)LR_CHD_MAX_READ*2 &&
        b->offset<=b->disc_bytes && b->length<=b->disc_bytes-b->offset &&
        b->image_base<=INT64_MAX && b->offset<=INT64_MAX-b->image_base &&
        b->length<=INT64_MAX-b->image_base-b->offset &&
        b->decoded.offset==b->image_base+b->offset &&
        b->decoded.length==b->length &&
        b->decoded.count==(b->length>LR_CHD_MAX_READ?2u:1u);
}
bool lr_disk_chd_batch_matches(BlockBackend *blk,const LRDiskCHDBatch *b)
{
    uint8_t raw[20],sha[20];
    return lr_disk_chd_batch_descriptor(b) &&
        lr_disk_chd_source_backend(blk,b->media_id) &&
        (uintptr_t)blk==b->backend_identity &&
        (uintptr_t)blk->m.chd==b->decoder_identity &&
        blk->m.base==b->image_base && (uint64_t)blk->m.length==b->disc_bytes &&
        lr_chd_identity(blk->m.chd,raw,sha) &&
        !memcmp(raw,b->raw_sha1,20) && !memcmp(sha,b->sha1,20);
}
int lr_disk_poll_chd_batch(const LRDiskCHDBatch *b,LRCHDSpan spans[2])
{
    LRCHDSpan ready[2]={{0}};
    if (!spans) return -EINVAL;
    memset(spans,0,sizeof(ready));
    if (!bql_locked() || !lr_disk_chd_batch_descriptor(b)) return -EINVAL;
    int result=lr_chd_poll_batch(&b->decoded,ready);
    if (result!=1) return result;
    for (unsigned i=0;i<b->decoded.count;i++) {
        if (ready[i].offset<b->image_base) return -EIO;
        ready[i].offset-=b->image_base;
    }
    memcpy(spans,ready,sizeof(ready));return 1;
}
void lr_disk_release_chd_batch(LRDiskCHDBatch *b)
{
    if (!b) return;
    LRCHDBatch owned=b->decoded;
    memset(b,0,sizeof(*b));
    lr_chd_release_batch(&owned);
}

QEMU_BUILD_BUG_ON(sizeof(struct iovec) != sizeof(LRFileIOV));

/* ---- the media ---------------------------------------------------------- */

static bool lr_disk_is_uri(const char *path)
{
    return g_str_has_prefix(path, "saf://") ||
           g_str_has_prefix(path, "content://");
}

static void lr_medium_close(LRMedium *m)
{
    if (m->chd) lr_chd_close(m->chd);
    if (m->qcow2) {
        lr_qcow2_flush(m->qcow2);
        lr_qcow2_close(m->qcow2);
    }
    if (m->file) {
        lr_file_close(m->file);
    }
    if (m->vfs) {
        xemu_libretro_vfs->close(m->vfs);
    }
    memset(m, 0, sizeof(*m));
}

/* A compressed source has one owner after open: the decoder worker. */
typedef struct LRCHDInput {
    LRFile *file;
    struct retro_vfs_file_handle *vfs;
    struct retro_vfs_interface *interface;
    retro_vfs_read_at_t read_at;
    int64_t cursor;
} LRCHDInput;

static int lr_chd_source_read(void *opaque, uint64_t offset, void *data, size_t len)
{
    LRCHDInput *in = opaque;
    LRFileIOV iov = {data, len};
    if (offset > INT64_MAX) return -EIO;
    return in->file ? lr_file_pread(in->file, offset, data, len) :
        lr_vfs_readv_at(in->interface, in->vfs, in->read_at,
                       &in->cursor, offset, &iov, 1);
}
static const uint8_t *lr_chd_source_view(void *opaque, uint64_t offset, size_t len)
{
    LRCHDInput *in = opaque;
    return in->file && offset <= INT64_MAX ? lr_file_view(in->file, offset, len) : NULL;
}
static void lr_chd_source_close(void *opaque)
{
    LRCHDInput *in = opaque;
    if (in->file) lr_file_close(in->file);
    if (in->vfs) in->interface->close(in->vfs);
    g_free(in);
}
static void lr_chd_source_notify(void *opaque)
{
    (void)opaque;
    qemu_notify_event();
}

static int lr_medium_read_metadata(LRMedium *m, uint64_t offset, void *data, size_t len)
{
    LRFileIOV iov = {data, len};
    if (offset > (uint64_t)m->length || len > (uint64_t)m->length - offset ||
        offset > (uint64_t)INT64_MAX - m->base) return -EIO;
    offset += m->base;
    if (m->chd) return lr_chd_read_metadata(m->chd, offset, data, len);
    return m->file ? lr_file_pread(m->file, offset, data, len) :
        m->vfs ? lr_vfs_readv_at(xemu_libretro_vfs, m->vfs,
                            xemu_libretro_vfs_read_at, &m->vfs_position,
                            offset, &iov, 1) : -ENOTSUP;
}

/* Called only at content attachment/replacement, before guest execution. */
static bool lr_medium_open_chd(LRMedium *m, int64_t *size, Error **errp)
{
    static const uint64_t partitions[] = {0, 0x18300000, 0xfd90000, 0x2080000};
    LRCHDInput *input = g_new0(LRCHDInput, 1);
    LRCHDSource source = {0};
    int error;
    input->file = m->file; input->vfs = m->vfs;
    input->interface = xemu_libretro_vfs; input->cursor = -1;
    input->read_at = xemu_libretro_vfs_read_at;
    source.opaque = input; source.size = *size;
    source.read = lr_chd_source_read; source.view = lr_chd_source_view;
    source.close = lr_chd_source_close; source.notify = lr_chd_source_notify;
    m->chd = lr_chd_open(&source, &error);
    if (!m->chd) {
        g_free(input); /* source ownership did not transfer */
        error_setg(errp, "CHD requires a self-contained cooked DVD with "
                   "2048-byte units and no CD tracks or parent (decoder error %d)", error);
        return false;
    }
    m->file = NULL; m->vfs = NULL;
    m->kind = LR_MEDIUM_CHD;
    uint64_t length = lr_chd_size(m->chd);
    if (length > INT64_MAX) {
        error_setg(errp, "CHD logical length exceeds supported range");
        return false;
    }
    *size = length;
    m->length = length;
    for (unsigned i = 0; i < ARRAY_SIZE(partitions); i++) {
        char magic[20];
        if (partitions[i] + 65536 + sizeof(magic) > length) continue;
        if (lr_medium_read_metadata(m, partitions[i] + 65536, magic, sizeof(magic))) {
            error_setg(errp, "CHD logical partition probe failed");
            return false;
        }
        if (!memcmp(magic, "MICROSOFT*XBOX*MEDIA", sizeof(magic))) {
            m->base = partitions[i];
            m->xbox_disc = true;
            return true;
        }
    }
    error_setg(errp, "CHD contains no supported Xbox DVD game partition");
    return false;
}

static LRMedium lr_chd_prepared;
static char *lr_chd_prepared_path;

void lr_disk_discard_chd_probe(void)
{
    lr_medium_close(&lr_chd_prepared);
    g_clear_pointer(&lr_chd_prepared_path, g_free);
}

static bool lr_medium_open(LRMedium *m, const char *path, uint64_t offset,
                           bool writable, Error **errp)
{
    int64_t size;

    if (!writable && !offset && lr_chd_prepared_path &&
        !strcmp(path, lr_chd_prepared_path)) {
        *m = lr_chd_prepared;
        memset(&lr_chd_prepared, 0, sizeof(lr_chd_prepared));
        g_clear_pointer(&lr_chd_prepared_path, g_free);
        return true;
    }
    memset(m, 0, sizeof(*m));
    m->vfs_position = -1;
    if (lr_disk_is_uri(path)) {
        if (!xemu_libretro_vfs) {
            error_setg(errp, "%s can only be read through the frontend's "
                       "VFS, which it does not offer", path);
            return false;
        }
        if (writable) {
            error_setg(errp, "%s is read only here", path);
            return false;
        }
        m->vfs = xemu_libretro_vfs->open(path, RETRO_VFS_FILE_ACCESS_READ,
                                         RETRO_VFS_FILE_ACCESS_HINT_NONE);
        if (!m->vfs) {
            error_setg(errp, "the frontend cannot open %s", path);
            return false;
        }
        size = xemu_libretro_vfs->size(m->vfs);
        m->kind = LR_MEDIUM_VFS;
    } else {
        m->file = lr_file_open(path, writable, false);
        if (!m->file) {
            error_setg_errno(errp, errno, "cannot open %s", path);
            return false;
        }
        size = lr_file_size(m->file);
        m->kind = LR_MEDIUM_FILE;
        uint8_t head[4];
        if (size >= 4 && lr_file_pread(m->file, 0, head, 4) == 0 &&
            head[0] == 'Q' && head[1] == 'F' && head[2] == 'I' &&
            head[3] == 0xfb) {
            char why[256];
            m->qcow2 = lr_qcow2_open(m->file, writable, why, sizeof(why));
            if (!m->qcow2) {
                error_setg(errp, "%s: %s", path, why);
                lr_medium_close(m);
                return false;
            }
            if (offset) {
                error_setg(errp, "%s is a qcow2 image: no offset into it",
                           path);
                lr_medium_close(m);
                return false;
            }
            size = lr_qcow2_size(m->qcow2);
            m->kind = LR_MEDIUM_QCOW2;
        }
    }
    /* Detect the container by bytes, including frontend URIs and short reads. */
    if (size >= 8 && m->kind != LR_MEDIUM_QCOW2) {
        uint8_t magic[8];
        m->length = size;
        if (!lr_medium_read_metadata(m, 0, magic, sizeof(magic)) &&
            !memcmp(magic, "MComprHD", 8)) {
            if (writable) {
                error_setg(errp, "CHD media is read only");
                lr_medium_close(m);
                return false;
            }
            if (!lr_medium_open_chd(m, &size, errp)) {
                lr_medium_close(m);
                return false;
            }
            offset = m->base; /* decoded logical game partition, never file bytes */
        }
    }
    if (size < 0 || (uint64_t)size < offset) {
        error_setg(errp, "%s is shorter than its offset 0x%" PRIx64, path,
                   offset);
        lr_medium_close(m);
        return false;
    }
    m->base = offset;
    m->length = size - (int64_t)offset;
    m->writable = writable;
    return true;
}

/* The request whole, or -errno. The guest's own memory is the I/O vector
 * (dma-helpers maps it), so a DMA goes straight between it and the file. */
static int lr_disk_rw(BlockBackend *blk, int64_t offset, QEMUIOVector *qiov,
                      bool write)
{
    LRMedium *m = &blk->m;
    int64_t bytes = qiov->size;
    int ret = 0;

    if (m->kind == LR_MEDIUM_NONE) {
        return -ENOMEDIUM;
    }
    if (offset < 0 || offset > m->length || bytes > m->length - offset) {
        return -EIO;
    }
    if (write && !m->writable) {
        return -EPERM;
    }
    switch (m->kind) {
    case LR_MEDIUM_CHD:
        /* Guest reads must use owned asynchronous views. Metadata has an
         * explicit lifecycle API, never a hidden decoder wait in blk_pread. */
        return -ENOTSUP;
    case LR_MEDIUM_FILE:
        ret = write ? lr_file_pwritev(m->file, m->base + offset,
                                      (const LRFileIOV *)qiov->iov,
                                      qiov->niov)
                    : lr_file_preadv(m->file, m->base + offset,
                                     (const LRFileIOV *)qiov->iov,
                                     qiov->niov);
        break;
    case LR_MEDIUM_QCOW2:
        ret = write ? lr_qcow2_pwritev(m->qcow2, offset,
                                       (const LRFileIOV *)qiov->iov,
                                       qiov->niov)
                    : lr_qcow2_preadv(m->qcow2, offset,
                                      (const LRFileIOV *)qiov->iov,
                                      qiov->niov);
        break;
    case LR_MEDIUM_VFS:
        ret = lr_vfs_readv_at(xemu_libretro_vfs, m->vfs,
                           xemu_libretro_vfs_read_at, &m->vfs_position,
                           m->base + offset,
                           (const LRFileIOV *)qiov->iov, qiov->niov);
        break;
    case LR_MEDIUM_MEMORY:
        for (int i = 0; i < qiov->niov; i++) {
            if (!qiov->iov[i].iov_len) {
                continue;
            }
            MemTxResult result;
            if (write) {
                result = address_space_write(m->as, offset,
                                             MEMTXATTRS_UNSPECIFIED,
                                             qiov->iov[i].iov_base,
                                             qiov->iov[i].iov_len);
            } else {
                result = address_space_read(m->as, offset,
                                            MEMTXATTRS_UNSPECIFIED,
                                            qiov->iov[i].iov_base,
                                            qiov->iov[i].iov_len);
            }
            if (result != MEMTX_OK) {
                return -EIO;
            }
            offset += qiov->iov[i].iov_len;
        }
        break;
    default:
        abort();
    }
    return ret;
}

int lr_disk_read_metadata(BlockBackend *blk, uint64_t offset, void *data, size_t len)
{
    if (blk->m.chd) return lr_medium_read_metadata(&blk->m, offset, data, len);
    return blk_pread(blk, offset, len, data, 0);
}

/* 0 ordinary image, 1 valid Xbox CHD, negative invalid/unsupported CHD.
 * This lifecycle preflight prevents CHD from being mistaken for Chihiro. */
int lr_disk_probe_chd(const char *path, Error **errp)
{
    LRCHDInput input = {.interface = xemu_libretro_vfs, .cursor = -1};
    uint8_t magic[8];
    if (!path || !*path) return 0;
    if (lr_chd_prepared_path && !strcmp(path, lr_chd_prepared_path)) return 1;
    lr_disk_discard_chd_probe();
    if (lr_disk_is_uri(path)) {
        if (input.interface)
            input.vfs = input.interface->open(path, RETRO_VFS_FILE_ACCESS_READ,
                                             RETRO_VFS_FILE_ACCESS_HINT_NONE);
    } else input.file = lr_file_open(path, false, false);
    if (!input.file && !input.vfs) return 0; /* normal load handles raw errors */
    int ret = lr_chd_source_read(&input, 0, magic, sizeof(magic));
    if (input.file) lr_file_close(input.file);
    if (input.vfs) input.interface->close(input.vfs);
    if (ret || memcmp(magic, "MComprHD", 8)) {
        const char *extension = strrchr(path, '.');
        if (extension && !g_ascii_strcasecmp(extension, ".chd")) {
            error_setg(errp, "CHD header is truncated or has an invalid signature");
            return -EINVAL;
        }
        return 0;
    }
    /* Keep the validated medium through classification/configuration. The
     * mount consumes it once, avoiding repeated decoder/worker creation. */
    if (!lr_medium_open(&lr_chd_prepared, path, 0, false, errp)) return -EINVAL;
    lr_chd_prepared_path = g_strdup(path);
    return 1;
}

int lr_disk_zero(BlockBackend *blk, int64_t offset, int64_t bytes)
{
    LRMedium *m = &blk->m;

    if (m->kind == LR_MEDIUM_NONE) {
        return -ENOMEDIUM;
    }
    if (offset < 0 || bytes < 0 || offset > m->length ||
        bytes > m->length - offset) {
        return -EIO;
    }
    if (!m->writable) {
        return -EPERM;
    }
    if (m->kind == LR_MEDIUM_FILE) {
        return lr_file_zero(m->file, m->base + offset, bytes);
    }
    if (m->kind == LR_MEDIUM_QCOW2) {
        return lr_qcow2_zero(m->qcow2, offset, bytes);
    }
    while (bytes > 0) {
        static const uint8_t zero[4096];
        int64_t n = MIN(bytes, (int64_t)sizeof(zero));
        if (address_space_write(m->as, offset, MEMTXATTRS_UNSPECIFIED,
                                zero, n) != MEMTX_OK) {
            return -EIO;
        }
        offset += n;
        bytes -= n;
    }
    return 0;
}

int64_t lr_disk_allocated(BlockBackend *blk)
{
    return blk->m.file ? lr_file_allocated(blk->m.file) : -1;
}

/* ---- the drives --------------------------------------------------------- */

static void lr_disk_req_done(void *opaque);

static BlockBackend *lr_disk_alloc(void)
{
    BlockBackend *blk = g_new0(BlockBackend, 1);

    retro_atomic_store_relaxed_64(&blk->guest_write_generation, 0);
    blk->refcnt = 1;
    blk->wce = true;
    blk->on_read_error = BLOCKDEV_ON_ERROR_REPORT;
    blk->on_write_error = BLOCKDEV_ON_ERROR_ENOSPC;
    for (int i = 0; i < LR_DISK_REQS; i++) {
        blk->req[i].blk = blk;
        blk->req[i].common.aiocb_info = &lr_disk_aiocb_info;
    }
    QTAILQ_INSERT_TAIL(&lr_disks, blk, link);
    return blk;
}

BlockBackend *lr_disk_new(const char *name, BlockInterfaceType type,
                          int bus, int unit, bool cdrom, bool locked)
{
    BlockBackend *blk = lr_disk_alloc();
    DriveInfo *dinfo = g_new0(DriveInfo, 1);

    blk->name = g_strdup(name);
    dinfo->type = type;
    dinfo->bus = bus;
    dinfo->unit = unit;
    dinfo->media_cd = cdrom;
    dinfo->locked = locked;
    blk->dinfo = dinfo;
    return blk;
}

bool lr_disk_open(BlockBackend *blk, const char *path, uint64_t offset,
                  bool writable, Error **errp)
{
    LRMedium m;

    if (!lr_medium_open(&m, path, offset, writable, errp)) {
        return false;
    }
    lr_medium_close(&blk->m);
    blk->m = m;
    blk->media_id++;
    doa3_cache_media_changed(blk);
    blk->error_logged = false;
    return true;
}

void lr_disk_open_memory(BlockBackend *blk, AddressSpace *as, uint64_t size)
{
    lr_medium_close(&blk->m);
    blk->media_id++;
    doa3_cache_media_changed(blk);
    blk->m.kind = LR_MEDIUM_MEMORY;
    blk->m.as = as;
    blk->m.length = (int64_t)size;
    blk->m.writable = true;
}

static bool lr_disk_has_tray(BlockBackend *blk)
{
    return blk->dev_ops && blk->dev_ops->is_tray_open;
}

bool lr_disk_change(BlockBackend *blk, const char *path, uint64_t offset,
                    Error **errp)
{
    LRMedium m = { 0 };

    /* the new disc first: a path that does not open leaves the drive as
     * it was */
    if (path && path[0] && !lr_medium_open(&m, path, offset, false, errp)) {
        return false;
    }
    /* the tray opens, by force when the guest locked it (it is asked to
     * let go first) */
    if (lr_disk_has_tray(blk) && !blk_dev_is_tray_open(blk)) {
        if (blk->dev_ops->is_medium_locked &&
            blk->dev_ops->is_medium_locked(blk->dev_opaque) &&
            blk->dev_ops->eject_request_cb) {
            blk->dev_ops->eject_request_cb(blk->dev_opaque, true);
        }
        blk->dev_ops->change_media_cb(blk->dev_opaque, false, &error_abort);
    }
    lr_medium_close(&blk->m);
    blk->media_id++;
    doa3_cache_media_changed(blk);
    if (m.kind == LR_MEDIUM_NONE) {
        return true;
    }
    blk->m = m;
    blk->media_id++;
    doa3_cache_media_changed(blk);
    blk->error_logged = false;
    if (lr_disk_has_tray(blk) && blk_dev_is_tray_open(blk)) {
        Error *err = NULL;
        blk->dev_ops->change_media_cb(blk->dev_opaque, true, &err);
        if (err) {
            error_propagate(errp, err);
            return false;
        }
    }
    return true;
}

/* ---- requests ----------------------------------------------------------- */

/* Provider predicates only observe/publish owned results. They must not
 * perform I/O, wait, copy into guest memory or reenter dispatch. */
static bool lr_disk_try_ready(LRDiskReq *r)
{
    LRDiskProvider *provider = r->provider;
    if (!provider) return true;
    if (!provider->ready(provider, &r->ret)) return false;
    r->provider = NULL;
    lr_disk_waiting--;
    lr_disk_pending++;
    return true;
}

static void lr_disk_abandon_deferred(LRDiskReq *r)
{
    LRDiskProvider *provider = r->provider;
    if (provider) {
        r->provider = NULL;
        lr_disk_waiting--;
        lr_disk_pending++;
        r->ret = -ECANCELED;
        provider->abandon(provider);
    }
}

static void lr_disk_req_done(void *opaque)
{
    LRDiskReq *r = opaque;
    BlockBackend *blk = r->blk;

    assert(r->busy && !r->completing && !r->provider);
    r->dispatch = false;
    r->completing = true;
    lr_disk_pending--;
    r->common.cb(r->common.opaque, r->ret);
    r->completing = false;
    r->busy = false;
    blk->in_flight--;
}

static BlockAIOCB *lr_disk_submit(BlockBackend *blk, int ret,
                                  BlockCompletionFunc *cb, void *opaque)
{
    for (int i = 0; i < LR_DISK_REQS; i++) {
        LRDiskReq *r = &blk->req[i];
        if (!r->busy) {
            r->busy = true;
            r->dispatch = false;
            r->ret = ret;
            r->common.cb = cb;
            r->common.opaque = opaque;
            r->common.refcnt = 1;
            blk->in_flight++;
            lr_disk_pending++;
            if (first_cpu) {
                lr_vcpu_exit(first_cpu);
            }
            return &r->common;
        }
    }
    error_report("%s: more than %d requests in flight", blk_name(blk),
                 LR_DISK_REQS);
    abort();
}

BlockAIOCB *lr_disk_submit_deferred(BlockBackend *blk,
                                    LRDiskProvider *provider,
                                    BlockCompletionFunc *cb, void *opaque)
{
    assert(provider && provider->ready && provider->abandon);
    BlockAIOCB *acb = lr_disk_submit(blk, 0, cb, opaque);
    LRDiskReq *r = container_of(acb, LRDiskReq, common);
    /* The owner cannot dispatch between reserving and arming this slot. */
    r->provider = provider;
    lr_disk_pending--;
    lr_disk_waiting++;
    return acb;
}

/* The completions of every request done, now: what a cancel or a drain
 * waits for. Whether there were any. */
static bool lr_disk_run_pending(void)
{
    bool ran = false;
    BlockBackend *blk;

    /* Completing callbacks are not queued work. Leave generic BH progress
     * to the caller when no disk completion can run. */
    if (!lr_disk_pending && !lr_disk_waiting) {
        return false;
    }

    QTAILQ_FOREACH(blk, &lr_disks, link) {
        for (int i = 0; i < LR_DISK_REQS; i++) {
            if (blk->req[i].busy && !blk->req[i].completing &&
                lr_disk_try_ready(&blk->req[i])) {
                lr_disk_req_done(&blk->req[i]);
                ran = true;
            }
        }
    }
    return ran;
}

/* A normal owner pass visits only its entry-time request snapshot. New
 * submissions wait for another pass; an explicit nested drain may run them. */
bool lr_disk_poll(void)
{
    BlockBackend *blk;
    bool ran = false;

    if (!lr_disk_pending && !lr_disk_waiting) {
        return false;
    }
    QTAILQ_FOREACH(blk, &lr_disks, link) {
        for (int i = 0; i < LR_DISK_REQS; i++) {
            LRDiskReq *r = &blk->req[i];
            r->dispatch = r->busy && !r->completing && lr_disk_try_ready(r);
        }
    }
    QTAILQ_FOREACH(blk, &lr_disks, link) {
        for (int i = 0; i < LR_DISK_REQS; i++) {
            LRDiskReq *r = &blk->req[i];
            if (r->dispatch) {
                LR_DSP_EXTERNAL_GUARD;
                lr_dsp_ownership_fence(LR_DSP_FENCE_POLL);
                lr_disk_req_done(r);
                ran = true;
            }
        }
    }
    return ran;
}

/* what a drain or a cancel waits on that is not one of these requests (a
 * DMA's bounce buffer) is a bottom half of its own */
static bool lr_disk_progress(void)
{
    return lr_disk_run_pending() || aio_bh_poll(qemu_get_aio_context()) > 0;
}

void lr_disk_release_read_view(void *owner)
{
    if (owner) {
        ((LRReadViewOwner *)owner)->release(owner);
    }
}

size_t lr_disk_read_view_max(BlockBackend *blk, uint64_t offset, uint64_t size)
{
    if (blk && blk->m.chd && size && offset <= (uint64_t)blk->m.length &&
        size <= (uint64_t)blk->m.length - offset) return LR_CHD_MAX_READ;
    if (!blk || blk->m.kind != LR_MEDIUM_FILE || blk->m.writable || !size ||
        blk->m.length < 0 || offset > (uint64_t)blk->m.length ||
        size > (uint64_t)blk->m.length - offset || blk->m.base > INT64_MAX ||
        offset > (uint64_t)INT64_MAX - blk->m.base ||
        !lr_file_view(blk->m.file, blk->m.base + offset, 1)) return 0;
    /* One retained mapping pins the complete immutable source, even through
     * medium replacement. Worker-backed formats may later advertise chunks
     * once their medium identity and pending DMA state are replayable. */
    return SIZE_MAX;
}

uint64_t lr_disk_read_identity(BlockBackend *blk) { return blk->media_id; }

static bool lr_chd_provider_ready(LRDiskProvider *base, int *ret)
{
    LRCHDProvider *p = container_of(base, LRCHDProvider, provider);
    const void *bytes;
    size_t length;
    int result;
    if (!p->request) {
        result = lr_chd_submit(p->chd, p->offset, p->length, &p->request);
        if (result == -EAGAIN) return false;
        if (result) { *ret = result; p->chd = NULL; return true; }
    }
    result = lr_chd_poll(p->request, &bytes, &length);
    if (!result) return false;
    *ret = result < 0 ? result : length != p->length ? -EIO : 0;
    if (!*ret) { *p->data = bytes; *p->owner = p->request; }
    else lr_chd_release(p->request);
    p->request = NULL;
    p->chd = NULL;
    return true;
}
static void lr_chd_provider_abandon(LRDiskProvider *base)
{
    LRCHDProvider *p = container_of(base, LRCHDProvider, provider);
    lr_chd_release(p->request);
    p->request = NULL; p->chd = NULL;
}
static BlockAIOCB *lr_disk_chd_read_view(BlockBackend *blk, int64_t offset,
        size_t len, const void **data, void **owner, BlockCompletionFunc *cb, void *opaque)
{
    if (offset < 0 || !len || len > LR_CHD_MAX_READ || offset > blk->m.length ||
        len > (uint64_t)(blk->m.length - offset))
        return lr_disk_submit(blk, -EIO, cb, opaque);
    for (unsigned i = 0; i < LR_DISK_REQS; i++) {
        LRCHDProvider *p = &blk->chd_req[i];
        if (p->chd) continue;
        *p = (LRCHDProvider){.provider = {lr_chd_provider_ready, lr_chd_provider_abandon},
            .chd = blk->m.chd, .offset = blk->m.base + offset, .length = len,
            .data = data, .owner = owner};
        /* Submit immediately; queue exhaustion remains deferred without
         * falling back to guest mapping or a synchronous read. */
        int ret = lr_chd_submit(p->chd, p->offset, len, &p->request);
        if (ret && ret != -EAGAIN) {
            p->chd = NULL;
            return lr_disk_submit(blk, ret, cb, opaque);
        }
        return lr_disk_submit_deferred(blk, &p->provider, cb, opaque);
    }
    return lr_disk_submit(blk, -EAGAIN, cb, opaque);
}

static BlockAIOCB *lr_disk_aio_read_view_uncached(BlockBackend *blk, int64_t offset, size_t size,
                                 const void **data, void **owner,
                                 BlockCompletionFunc *cb, void *opaque)
{
    *data = NULL;
    *owner = NULL;
    if (blk && blk->m.chd)
        return lr_disk_chd_read_view(blk, offset, size, data, owner, cb, opaque);
    if (blk && blk->m.kind == LR_MEDIUM_FILE && !blk->m.writable &&
        offset >= 0 && offset <= blk->m.length &&
        size <= (uint64_t)(blk->m.length - offset) &&
        blk->m.base <= INT64_MAX &&
        (uint64_t)offset <= (uint64_t)INT64_MAX - blk->m.base) {
        *data = lr_file_retain_read_view(blk->m.file, blk->m.base + offset,
                                        size, owner);
        if (*data) {
            return lr_disk_submit(blk, 0, cb, opaque);
        }
    }
    if (!blk || blk->m.kind != LR_MEDIUM_QCOW2) {
        return NULL;
    }
    LRQcow2ReadView view;
    int ret = lr_qcow2_read_view(blk->m.qcow2, offset, size, &view);
    if (!ret) {
        return NULL;
    }
    if (ret > 0) {
        *data = view.data;
        *owner = view.owner;
        ret = 0;
    }
    return lr_disk_submit(blk, ret, cb, opaque);
}

#include "patches/doa3/xemu-doa3-sector-cache.inc"

BlockAIOCB *blk_aio_preadv(BlockBackend *blk, int64_t offset,
                           QEMUIOVector *qiov, BdrvRequestFlags flags,
                           BlockCompletionFunc *cb, void *opaque)
{
    return lr_disk_submit(blk, lr_disk_rw(blk, offset, qiov, false), cb,
                          opaque);
}

BlockAIOCB *blk_aio_pwritev(BlockBackend *blk, int64_t offset,
                            QEMUIOVector *qiov, BdrvRequestFlags flags,
                            BlockCompletionFunc *cb, void *opaque)
{
    return lr_disk_submit(blk, lr_disk_rw(blk, offset, qiov, true), cb,
                          opaque);
}

BlockAIOCB *blk_aio_flush(BlockBackend *blk, BlockCompletionFunc *cb,
                          void *opaque)
{
    int ret = blk->m.kind == LR_MEDIUM_NONE ? -ENOMEDIUM : 0;

    /* a qcow2's tables to the disk when they changed (a cluster made, one
     * given back): what the guest wrote stays findable on the host going
     * down; the data itself is the page cache's, as on a raw image */
    if (blk->m.kind == LR_MEDIUM_QCOW2) {
        ret = lr_qcow2_flush(blk->m.qcow2);
    }
    return lr_disk_submit(blk, ret, cb, opaque);
}

BlockAIOCB *blk_aio_pdiscard(BlockBackend *blk, int64_t offset, int64_t bytes,
                             BlockCompletionFunc *cb, void *opaque)
{
    return lr_disk_submit(blk, lr_disk_zero(blk, offset, bytes), cb, opaque);
}

BlockAIOCB *blk_abort_aio_request(BlockBackend *blk, BlockCompletionFunc *cb,
                                  void *opaque, int ret)
{
    return lr_disk_submit(blk, ret, cb, opaque);
}

void *blk_aio_get(const AIOCBInfo *aiocb_info, BlockBackend *blk,
                  BlockCompletionFunc *cb, void *opaque)
{
    return qemu_aio_get(aiocb_info, NULL, cb, opaque);
}

void blk_aio_cancel_async(BlockAIOCB *acb)
{
    if (acb->aiocb_info == &lr_disk_aiocb_info) {
        LRDiskReq *r = container_of(acb, LRDiskReq, common);
        if (r->busy && !r->completing && r->provider) {
            lr_disk_abandon_deferred(r);
            lr_disk_req_done(r);
        }
        return;
    }
    if (acb->aiocb_info->cancel_async) {
        acb->aiocb_info->cancel_async(acb);
    }
}

void blk_aio_cancel(BlockAIOCB *acb)
{
    if (acb->aiocb_info == &lr_disk_aiocb_info) {
        LRDiskReq *r = container_of(acb, LRDiskReq, common);
        if (r->busy && !r->completing) {
            lr_disk_abandon_deferred(r);
            lr_disk_req_done(r);
        }
        return;
    }
    /* a DMA (dma-helpers' own AIOCB) over these: its requests' completions
     * until it is done */
    qemu_aio_ref(acb);
    blk_aio_cancel_async(acb);
    while (acb->refcnt > 1 && lr_disk_progress()) {
    }
    qemu_aio_unref(acb);
}

void blk_inc_in_flight(BlockBackend *blk)
{
    blk->in_flight++;
}

void blk_dec_in_flight(BlockBackend *blk)
{
    blk->in_flight--;
}

void blk_drain(BlockBackend *blk)
{
    while (blk->in_flight > 0 && lr_disk_progress()) {
    }
}

static int lr_disk_in_flight(void)
{
    BlockBackend *blk;
    int n = 0;

    QTAILQ_FOREACH(blk, &lr_disks, link) {
        n += blk->in_flight;
    }
    return n;
}

void bdrv_drain_all(void)
{
    while (lr_disk_in_flight() > 0 && lr_disk_progress()) {
    }
}

void bdrv_drain_all_begin(void)
{
    bdrv_drain_all();
}

void bdrv_drain_all_end(void)
{
}

int bdrv_flush_all(void)
{
    return 0;
}

static void lr_disk_close_chd(BlockBackend *blk);

void bdrv_close_all(void)
{
    BlockBackend *blk;

    lr_disk_close_async_media();
    bdrv_drain_all();
    QTAILQ_FOREACH(blk, &lr_disks, link) {
        lr_medium_close(&blk->m);
    }
}

/* Content shutdown: device retirement first, then join its storage owner.
 * A reset/state load only abandons requests and keeps the source alive. */
static void lr_disk_close_chd(BlockBackend *blk)
{
    if (!blk->m.chd) return;
    if (blk->dev_ops && blk->dev_ops->change_media_cb)
        blk->dev_ops->change_media_cb(blk->dev_opaque, false, &error_abort);
    for (unsigned i = 0; i < LR_DISK_REQS; i++) {
        LRDiskReq *r = &blk->req[i];
        if (r->busy && !r->completing) blk_aio_cancel(&r->common);
    }
    lr_medium_close(&blk->m);
    blk->media_id++;
    doa3_cache_media_changed(blk);
}

void lr_disk_close_async_media(void)
{
    BlockBackend *blk;
    QTAILQ_FOREACH(blk, &lr_disks, link) lr_disk_close_chd(blk);
}

void lr_disk_sync_all(void)
{
    BlockBackend *blk;

    QTAILQ_FOREACH(blk, &lr_disks, link) {
        if (blk->m.qcow2 && blk->m.writable) {
            lr_qcow2_flush(blk->m.qcow2);
        }
        if (blk->m.file && blk->m.writable) {
            lr_file_sync(blk->m.file);
        }
    }
}

void bdrv_init_with_whitelist(void)
{
}

/* the whole request now, as the devices' set-up and the core ask */
int blk_pread(BlockBackend *blk, int64_t offset, int64_t bytes, void *buf,
              BdrvRequestFlags flags)
{
    QEMUIOVector qiov;

    qemu_iovec_init_buf(&qiov, buf, bytes);
    return lr_disk_rw(blk, offset, &qiov, false);
}

int blk_pwrite(BlockBackend *blk, int64_t offset, int64_t bytes,
               const void *buf, BdrvRequestFlags flags)
{
    QEMUIOVector qiov;

    qemu_iovec_init_buf(&qiov, (void *)buf, bytes);
    return lr_disk_rw(blk, offset, &qiov, true);
}

int blk_pwrite_zeroes(BlockBackend *blk, int64_t offset, int64_t bytes,
                      BdrvRequestFlags flags)
{
    return lr_disk_zero(blk, offset, bytes);
}

int blk_flush(BlockBackend *blk)
{
    return 0;
}

void *blk_blockalign(BlockBackend *blk, size_t size)
{
    return qemu_memalign(4096, size);
}

/* ---- what the devices ask of a drive ------------------------------------ */

const char *blk_name(const BlockBackend *blk)
{
    return blk->name ? blk->name : "";
}

BlockBackend *blk_by_name(const char *name)
{
    BlockBackend *blk;

    QTAILQ_FOREACH(blk, &lr_disks, link) {
        if (blk->name && !strcmp(blk->name, name)) {
            return blk;
        }
    }
    return NULL;
}

BlockBackend *blk_by_dev(void *dev)
{
    BlockBackend *blk;

    QTAILQ_FOREACH(blk, &lr_disks, link) {
        if (blk->dev == dev) {
            return blk;
        }
    }
    return NULL;
}

/* an empty drive the IDE makes itself (a CD drive with no -drive) */
BlockBackend *blk_new(AioContext *ctx, uint64_t perm, uint64_t shared_perm)
{
    return lr_disk_alloc();
}

void blk_unref(BlockBackend *blk)
{
    if (blk && --blk->refcnt == 0) {
        lr_disk_close_chd(blk);
        bdrv_drain_all();
        lr_medium_close(&blk->m);
        QTAILQ_REMOVE(&lr_disks, blk, link);
        g_free(blk->dinfo);
        g_free(blk->name);
        g_free(blk);
    }
}

int blk_attach_dev(BlockBackend *blk, DeviceState *dev)
{
    if (blk->dev) {
        return -EBUSY;
    }
    blk->refcnt++;
    blk->dev = dev;
    return 0;
}

void blk_detach_dev(BlockBackend *blk, DeviceState *dev)
{
    assert(blk->dev == dev);
    blk->dev = NULL;
    blk->dev_ops = NULL;
    blk->dev_opaque = NULL;
    blk_unref(blk);
}

void blk_set_dev_ops(BlockBackend *blk, const BlockDevOps *ops, void *opaque)
{
    blk->dev_ops = ops;
    blk->dev_opaque = opaque;
}

bool blk_dev_is_tray_open(BlockBackend *blk)
{
    return lr_disk_has_tray(blk) && blk->dev_ops->is_tray_open(blk->dev_opaque);
}

DriveInfo *blk_legacy_dinfo(BlockBackend *blk)
{
    return blk->dinfo;
}

DriveInfo *blk_set_legacy_dinfo(BlockBackend *blk, DriveInfo *dinfo)
{
    assert(!blk->dinfo);
    return blk->dinfo = dinfo;
}

BlockBackend *blk_by_legacy_dinfo(DriveInfo *dinfo)
{
    BlockBackend *blk;

    QTAILQ_FOREACH(blk, &lr_disks, link) {
        if (blk->dinfo == dinfo) {
            return blk;
        }
    }
    abort();
}

DriveInfo *drive_get(BlockInterfaceType type, int bus, int unit)
{
    BlockBackend *blk;

    QTAILQ_FOREACH(blk, &lr_disks, link) {
        DriveInfo *d = blk->dinfo;
        if (d && d->type == type && d->bus == bus && d->unit == unit) {
            return d;
        }
    }
    return NULL;
}

DriveInfo *drive_get_by_index(BlockInterfaceType type, int index)
{
    /* two drives to an IDE bus, as QEMU counts them */
    return type == IF_IDE ? drive_get(type, index / 2, index % 2)
                          : drive_get(type, 0, index);
}

bool blk_is_inserted(BlockBackend *blk)
{
    return blk->m.kind != LR_MEDIUM_NONE;
}

bool blk_is_writable(BlockBackend *blk)
{
    return blk->m.writable;
}

bool blk_supports_write_perm(BlockBackend *blk)
{
    return blk->m.kind == LR_MEDIUM_NONE || blk->m.writable;
}

int blk_set_perm(BlockBackend *blk, uint64_t perm, uint64_t shared_perm,
                 Error **errp)
{
    if ((perm & BLK_PERM_WRITE) && blk->m.kind != LR_MEDIUM_NONE &&
        !blk->m.writable) {
        error_setg(errp, "%s is read only", blk_name(blk));
        return -EPERM;
    }
    return 0;
}

int64_t blk_getlength(BlockBackend *blk)
{
    return blk->m.kind == LR_MEDIUM_NONE ? -ENOMEDIUM : blk->m.length;
}

void blk_get_geometry(BlockBackend *blk, uint64_t *nb_sectors_ptr)
{
    *nb_sectors_ptr = blk->m.kind == LR_MEDIUM_NONE ? 0 :
                      (uint64_t)blk->m.length >> BDRV_SECTOR_BITS;
}

int blk_probe_blocksizes(BlockBackend *blk, BlockSizes *bsz)
{
    return -ENOTSUP;
}

int blk_probe_geometry(BlockBackend *blk, HDGeometry *geo)
{
    return -ENOTSUP;
}

bool blk_enable_write_cache(BlockBackend *blk)
{
    return blk->wce;
}

void blk_set_enable_write_cache(BlockBackend *blk, bool wce)
{
    blk->wce = wce;
}

void blk_set_on_error(BlockBackend *blk, BlockdevOnError on_read_error,
                      BlockdevOnError on_write_error)
{
    blk->on_read_error = on_read_error;
    blk->on_write_error = on_write_error;
}

BlockdevOnError blk_get_on_error(BlockBackend *blk, bool is_read)
{
    return is_read ? blk->on_read_error : blk->on_write_error;
}

BlockErrorAction blk_get_error_action(BlockBackend *blk, bool is_read,
                                      int error)
{
    return blk_get_on_error(blk, is_read) == BLOCKDEV_ON_ERROR_IGNORE ?
           BLOCK_ERROR_ACTION_IGNORE : BLOCK_ERROR_ACTION_REPORT;
}

void blk_error_action(BlockBackend *blk, BlockErrorAction action,
                      bool is_read, int error)
{
    if (!blk->error_logged) {
        blk->error_logged = true;
        error_report("%s: %s failed: %s", blk_name(blk),
                     is_read ? "a read" : "a write", strerror(error));
    }
}

void blk_iostatus_enable(BlockBackend *blk)
{
}

/* Save states only need to detect completed guest writes since their save.
 * Keep the former IDE write-completion count without block telemetry locks. */
void blk_note_guest_write(BlockBackend *blk)
{
    retro_atomic_fetch_add_64(&blk->guest_write_generation, 1);
}

uint64_t blk_get_guest_write_generation(BlockBackend *blk)
{
    return (uint64_t)retro_atomic_load_relaxed_64(&blk->guest_write_generation);
}

AioContext *blk_get_aio_context(BlockBackend *blk)
{
    return qemu_get_aio_context();
}

/* the host's drive's lock and eject: an image has none */
void blk_lock_medium(BlockBackend *blk, bool locked)
{
}

void blk_eject(BlockBackend *blk, bool eject_flag)
{
}

/* No block nodes: a drive is its medium. The drive property's paths for
 * nodes (hw/core/qdev-properties-system.c) find none. */
BlockDriverState *blk_bs(BlockBackend *blk)
{
    return NULL;
}

BlockDriverState *bdrv_lookup_bs(const char *device, const char *node_name,
                                 Error **errp)
{
    error_setg(errp, "no block node '%s'", node_name ? node_name : device);
    return NULL;
}

const char *bdrv_get_node_name(const BlockDriverState *bs)
{
    return "";
}

AioContext *bdrv_get_aio_context(BlockDriverState *bs)
{
    return qemu_get_aio_context();
}

int blk_insert_bs(BlockBackend *blk, BlockDriverState *bs, Error **errp)
{
    error_setg(errp, "no block nodes in the core");
    return -ENOTSUP;
}

int blk_replace_bs(BlockBackend *blk, BlockDriverState *new_bs, Error **errp)
{
    error_setg(errp, "no block nodes in the core");
    return -ENOTSUP;
}

void blockdev_auto_del(BlockBackend *blk)
{
}

/* every byte data: what hw/block/block.c's read of a whole backend asks */
int bdrv_block_status(BlockDriverState *bs, int64_t offset, int64_t bytes,
                      int64_t *pnum, int64_t *map, BlockDriverState **file)
{
    *pnum = bytes;
    return BDRV_BLOCK_DATA;
}

/* The core makes its drives itself (system/vl.c); -drive is refused */
void override_max_devs(BlockInterfaceType type, int max_devs)
{
}

void drive_check_orphaned(void)
{
}

QemuOpts *drive_add(BlockInterfaceType type, int index, const char *file,
                    const char *optstr)
{
    error_report("-drive and its kin are not taken by the libretro core");
    return NULL;
}

DriveInfo *drive_new(QemuOpts *all_opts, BlockInterfaceType block_default_type,
                     Error **errp)
{
    error_setg(errp, "-drive is not taken by the libretro core");
    return NULL;
}

/* ---- what the rest of QEMU asks of a block layer ------------------------ */

/* Snapshots in the disks (savevm, loadvm): the core's states are its own
 * (ui/libretro-state.c), and its images keep none */
bool bdrv_all_can_snapshot(bool has_devices, strList *devices, Error **errp)
{
    error_setg(errp, "the libretro core keeps no snapshots in its disks");
    return false;
}

int bdrv_all_delete_snapshot(const char *name, bool has_devices,
                             strList *devices, Error **errp)
{
    return 0;
}

int bdrv_all_goto_snapshot(const char *name, bool has_devices,
                           strList *devices, Error **errp)
{
    error_setg(errp, "the libretro core keeps no snapshots in its disks");
    return -ENOTSUP;
}

int bdrv_all_has_snapshot(const char *name, bool has_devices,
                          strList *devices, Error **errp)
{
    return 0;
}

int bdrv_all_create_snapshot(QEMUSnapshotInfo *sn, BlockDriverState *vm_state_bs,
                             uint64_t vm_state_size, bool has_devices,
                             strList *devices, Error **errp)
{
    error_setg(errp, "the libretro core keeps no snapshots in its disks");
    return -ENOTSUP;
}

BlockDriverState *bdrv_all_find_vmstate_bs(const char *vmstate_bs,
                                           bool has_devices, strList *devices,
                                           Error **errp)
{
    error_setg(errp, "the libretro core keeps no snapshots in its disks");
    return NULL;
}

int bdrv_snapshot_find(BlockDriverState *bs, QEMUSnapshotInfo *sn_info,
                       const char *name)
{
    return -ENOENT;
}

int bdrv_snapshot_list(BlockDriverState *bs, QEMUSnapshotInfo **psn_info)
{
    *psn_info = NULL;
    return 0;
}

/* Migration: the images are never handed to another process */
bool migration_block_activate(Error **errp)
{
    return true;
}

bool migration_block_inactivate(void)
{
    return true;
}

void dirty_bitmap_mig_init(void)
{
}

void dirty_bitmap_mig_before_vm_start(void)
{
}

void dirty_bitmap_mig_cancel_outgoing(void)
{
}

void dirty_bitmap_mig_cancel_incoming(void)
{
}

bool check_dirty_bitmap_mig_alias_map(const BitmapMigrationNodeAliasList *bbm,
                                      Error **errp)
{
    if (bbm) {
        error_setg(errp, "the libretro core has no dirty bitmaps to migrate");
        return false;
    }
    return true;
}

/* Jobs (the block jobs, QMP's snapshot-save and -load): none run */
void *job_create(const char *job_id, const JobDriver *driver, JobTxn *txn,
                 AioContext *ctx, int flags, BlockCompletionFunc *cb,
                 void *opaque, Error **errp)
{
    error_setg(errp, "the libretro core runs no jobs");
    return NULL;
}

void job_start(Job *job)
{
    abort();
}

void job_progress_update(Job *job, uint64_t done)
{
    abort();
}

void job_progress_set_remaining(Job *job, uint64_t remaining)
{
    abort();
}

void job_cancel_sync_all(void)
{
}
