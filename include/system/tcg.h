/*
 * QEMU TCG support
 *
 * This work is licensed under the terms of the GNU GPL, version 2 or later.
 * See the COPYING file in the top-level directory.
 */

/* header to be included in non-TCG-specific code */

#ifndef SYSTEM_TCG_H
#define SYSTEM_TCG_H

/* The CPU's accesses to memory go through the core's own TLB: they can be
 * watched. (KVM's could not; the GPU code says what that would need.) */
#define tcg_enabled() true

/* The recompiler's own setup, before the machine's CPU is made */
void tcg_accel_init(void);

#endif
