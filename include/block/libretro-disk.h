/*
 * The libretro core's disks (block/libretro-disk.c), in place of QEMU's
 * block layer: the Xbox's hard disk and DVD drive, and the Chihiro media
 * board's interface. The devices (hw/ide, hw/block) reach them through
 * the BlockBackend calls of system/block-backend-*.h; the core creates and
 * changes them with these.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef BLOCK_LIBRETRO_DISK_H
#define BLOCK_LIBRETRO_DISK_H

#include "system/blockdev.h"
#include "system/block-backend.h"

/* Requests done, their completions not yet run (fixed owner slots): the
 * frame loop waits for them as for the GPU (ui/libretro.c). The emulator
 * thread only. */
extern int lr_disk_pending;

/* Dispatch a snapshot of completed disk requests on the emulation owner. */
bool lr_disk_poll(void);
/* Content lifecycle metadata only; CHD waits/decodes never enter guest I/O. */
int lr_disk_read_metadata(BlockBackend *blk, uint64_t offset, void *data, size_t len);
int lr_disk_probe_chd(const char *path, Error **errp);
void lr_disk_discard_chd_probe(void);
/* Content shutdown only: retire CD commands, then stop/join decoder owners. */
void lr_disk_close_async_media(void);

/* Immutable bytes of a read-only mapped image; no read/copy. NULL means use
 * blk_pread. The loan ends on eject/change, and never exposes a writable HDD. */
const uint8_t *lr_disk_view(BlockBackend *blk, int64_t offset, size_t size);

/* Cached media identity from the existing load-time partition probe. No I/O
 * occurs when querying it; failed media replacement leaves the old identity. */
void lr_disk_set_xbox_disc(BlockBackend *blk, bool xbox_disc);
bool lr_disk_is_xbox_disc(BlockBackend *blk);

/* A drive, empty: bus and unit as -drive gives them (ide0-hd0, ide0-cd1).
 * locked: the hard disk's ATA lock (hw/block's blkconf_locked). */
BlockBackend *lr_disk_new(const char *name, BlockInterfaceType type,
                          int bus, int unit, bool cdrom, bool locked);

/* The image at path in the drive, from offset (a Redump image's game
 * partition) to its end; on the host's own file calls, or through the
 * frontend's VFS for a path only it can open (saf://, content://). The
 * tray is not involved: for a drive the devices have not seen yet. */
bool lr_disk_open(BlockBackend *blk, const char *path, uint64_t offset,
                  bool writable, Error **errp);

/* size bytes of an address space as the medium (the Chihiro's interface) */
void lr_disk_open_memory(BlockBackend *blk, AddressSpace *as, uint64_t size);

/* Another image into a drive the guest has: its tray opens, the medium
 * goes, the new one goes in and the tray closes, as the guest's drive sees
 * a disc changed by hand (QEMU's blockdev-change-medium). An empty path
 * leaves the tray open and the drive empty (eject). */
bool lr_disk_change(BlockBackend *blk, const char *path, uint64_t offset,
                    Error **errp);

/* The range reads zeroes, freed from the image where its file system can
 * (a hole); the hard disk's cache partitions. 0 or -errno. */
int lr_disk_zero(BlockBackend *blk, int64_t offset, int64_t bytes);

/* The guest's writes to a range of an image are counted (the hard disk's
 * cache partitions: ui/libretro.c tells from the count whether a session
 * that never closed was cut off writing them). */
void lr_disk_count_writes(BlockBackend *blk, int64_t offset, int64_t bytes);
int lr_disk_counted_writes(void);

/* every writable image's data to the host's disk (the guest's flushes do
 * not wait for that: block/libretro-disk.c) */
void lr_disk_sync_all(void);

/* the space the image takes on the host's disk, -1 when not known */
int64_t lr_disk_allocated(BlockBackend *blk);

/* Optional retained compressed or mapped read-only read. NULL means use ordinary preadv. A
 * non-NULL request completes through the existing deferred owner queue. */
BlockAIOCB *lr_disk_aio_read_view(BlockBackend *blk, int64_t offset, size_t size,
                                 const void **data, void **owner,
                                 BlockCompletionFunc *cb, void *opaque);
void lr_disk_release_read_view(void *owner);

#endif
