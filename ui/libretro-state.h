/*
 * The core's savestates (libretro-state.c)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef UI_LIBRETRO_STATE_H
#define UI_LIBRETRO_STATE_H
#include "patches/ngb/xemu-ngb-empty-mm-transaction.h"
bool lr_state_empty_restore_proof_begin(NgbEmptyRestoreTicket *);
bool lr_state_empty_restore_commit_enter(const NgbEmptyRestoreTicket *);

/* The most a state can take for the machine as built */
size_t lr_state_size(void);
bool lr_state_save(void *data, size_t size, Error **errp);
bool lr_state_load(const void *data, size_t size, bool *disk_newer,
                   Error **errp);
/* A state would be refused now, for work of the game's start or of a disc read
 * that ends by itself as the game runs */
bool lr_state_load_pending(void);
/* Latched cache policy, distinct from mounted-media identity and motion RAM. */
bool lr_doa3_cache_requested(void);
bool lr_state_restoring(void);

#endif
