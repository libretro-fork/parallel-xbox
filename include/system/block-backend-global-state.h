/*
 * QEMU Block backends
 *
 * Copyright (C) 2014-2016 Red Hat, Inc.
 *
 * Authors:
 *  Markus Armbruster <armbru@redhat.com>,
 *
 * This work is licensed under the terms of the GNU LGPL, version 2.1
 * or later.  See the COPYING.LIB file in the top-level directory.
 */

#ifndef BLOCK_BACKEND_GLOBAL_STATE_H
#define BLOCK_BACKEND_GLOBAL_STATE_H

#include "block-backend-common.h"

/*
 * Global state (GS) API. These functions run under the BQL.
 *
 * See include/block/block-global-state.h for more information about
 * the GS API.
 */

BlockBackend *blk_new(void);

void blk_unref(BlockBackend *blk);

BlockBackend *blk_by_name(const char *name);

int blk_attach_dev(BlockBackend *blk, DeviceState *dev);
void blk_set_dev_ops(BlockBackend *blk, const BlockDevOps *ops, void *opaque);

void blk_aio_cancel(BlockAIOCB *acb);
void blk_drain(BlockBackend *blk);
void blk_set_enable_write_cache(BlockBackend *blk, bool wce);

int blk_probe_geometry(BlockBackend *blk, HDGeometry *geo);

#endif /* BLOCK_BACKEND_GLOBAL_STATE_H */
