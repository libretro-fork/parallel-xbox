#ifndef QEMU_MIGRATION_RAM_H
#define QEMU_MIGRATION_RAM_H

#include "exec/cpu-common.h"

/*
 * RAM_SAVE_FLAG_ZERO is a page of one byte value, always zero; it is no
 * longer written, and read from the states of older versions.
 */
#define RAM_SAVE_FLAG_ZERO                    0x002
#define RAM_SAVE_FLAG_MEM_SIZE                0x004
#define RAM_SAVE_FLAG_PAGE                    0x008
#define RAM_SAVE_FLAG_EOS                     0x010
#define RAM_SAVE_FLAG_CONTINUE                0x020

/* Should be holding either ram_list.mutex, or the RCU lock. */
#define RAMBLOCK_FOREACH_MIGRATABLE(block)             \
    INTERNAL_RAMBLOCK_FOREACH(block)                   \
        if (!qemu_ram_is_migratable(block)) {} else

/* Registers the RAM, the first section of a state */
void ram_mig_init(void);

#endif
