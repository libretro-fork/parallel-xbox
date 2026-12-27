#ifndef HW_I386_X86_H
#define HW_I386_X86_H

#include "hw/irq.h"

/* The CPU's interrupt pin, which the i8259 pair drives */
qemu_irq x86_allocate_cpu_irq(void);

#endif
