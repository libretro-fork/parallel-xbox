/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef XEMU_DOA3_READY_LIFECYCLE_H
#define XEMU_DOA3_READY_LIFECYCLE_H
#include <stdbool.h>
/* Transient RAW lease, never serialized. Query under the CPU/BQL owner.
 * Cancel after reset/stop abandons the continuation, before media closure or
 * upper-owner retirement; never as a side effect of an option change. */
bool xemu_doa3_ready_motion_pending(void);
void xemu_doa3_ready_motion_cancel(void);
#endif
