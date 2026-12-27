/* Declarations for use by board files for creating devices.  */

#ifndef HW_BOARDS_H
#define HW_BOARDS_H

#include "system/memory.h"
#include "system/blockdev.h"
#include "qemu/module.h"
#include "qom/object.h"
#include "hw/core/cpu.h"
#include "hw/resettable.h"

#define TYPE_MACHINE_SUFFIX "-machine"

/* Machine class name that needs to be used for class-name-based machine
 * type lookup to work.
 */
#define MACHINE_TYPE_NAME(machinename) (machinename TYPE_MACHINE_SUFFIX)

#define TYPE_MACHINE "machine"
#undef MACHINE  /* BSD defines it and QEMU does not use it */
OBJECT_DECLARE_TYPE(MachineState, MachineClass, MACHINE)

extern MachineState *current_machine;

/**
 * MachineClass:
 * @name: the machine's name in a saved state
 * @init: builds the board
 * @reset: resets the devices and the CPU
 */
struct MachineClass {
    /*< private >*/
    ObjectClass parent_class;
    /*< public >*/

    const char *name;
    void (*init)(MachineState *state);
    void (*reset)(MachineState *state, ResetType type);
};

/**
 * MachineState: one CPU, one RAM, set up by qemu_init (system/vl.c)
 */
struct MachineState {
    /*< private >*/
    Object parent_obj;

    /*< public >*/

    char *firmware;
    bool suppress_vmdesc;
    ram_addr_t ram_size;
    const char *cpu_type;
};

#endif
