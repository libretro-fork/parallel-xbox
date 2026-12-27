/*
 * QEMU migration vmstate registration
 *
 * Copyright IBM, Corp. 2008
 *
 * Authors:
 *  Anthony Liguori   <aliguori@us.ibm.com>
 *
 * This work is licensed under the terms of the GNU GPL, version 2.  See
 * the COPYING file in the top-level directory.
 *
 */

#ifndef MIGRATION_REGISTER_H
#define MIGRATION_REGISTER_H

#include "hw/vmstate-if.h"

/**
 * struct SaveVMHandlers: what is saved and loaded by hand, without a
 * VMStateDescription: the RAM and the NAT's state. The machine is stopped.
 *
 * @save_state: the whole section, written in @opaque's latest format
 * @save_setup: the first of the RAM's two sections (its block list)
 * @save_complete: the second (its contents)
 * @load_state: takes any of these; @version_id is the one in the stream
 * @load_setup: before the first section is read
 *
 * All but @save_state return zero or a negative errno.
 */
typedef struct SaveVMHandlers {
    void (*save_state)(QEMUFile *f, void *opaque);
    int (*save_setup)(QEMUFile *f, void *opaque, Error **errp);
    int (*save_complete)(QEMUFile *f, void *opaque);
    int (*load_state)(QEMUFile *f, void *opaque, int version_id);
    int (*load_setup)(QEMUFile *f, void *opaque, Error **errp);
} SaveVMHandlers;

/**
 * register_savevm_live: Register a set of custom migration handlers
 *
 * @idstr: state section identifier
 * @instance_id: instance id
 * @version_id: version id supported
 * @ops: SaveVMHandlers structure
 * @opaque: data pointer passed to SaveVMHandlers handlers
 */
int register_savevm_live(const char *idstr,
                         uint32_t instance_id,
                         int version_id,
                         const SaveVMHandlers *ops,
                         void *opaque);

/**
 * unregister_savevm: Unregister custom migration handlers
 *
 * @obj: object associated with state section
 * @idstr:  state section identifier
 * @opaque: data pointer passed to register_savevm_live()
 */
void unregister_savevm(VMStateIf *obj, const char *idstr, void *opaque);

#endif
