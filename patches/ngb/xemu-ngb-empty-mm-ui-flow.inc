/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Private draft for libretro-state.c. Only that UI TU owns this flow and the
 * drained marker. No game/runtime caller can manufacture a LOADED phase. */
#include "patches/ngb/xemu-ngb-empty-mm-transaction.h"
static NgbEmptyRestoreFlow lr_empty_restore={.generation=1};
static bool lr_empty_restore_drained;
static bool lr_empty_restore_stopped(void)
{
    return bql_locked()&&lr_empty_restore_drained&&!current_cpu&&first_cpu&&
        first_cpu->stopped&&!runstate_is_running()&&
        MACHINE(qdev_get_machine())->ram_size==UINT64_C(0x08000000);
}
bool lr_state_empty_restore_proof_begin(NgbEmptyRestoreTicket *out)
{
    NgbEmptyRestoreTicket proposed;
    if(!out||!lr_empty_restore_stopped()||
       !ngb_empty_restore_query(&lr_empty_restore,&proposed)||
       !ngb_empty_restore_proof_enter(&lr_empty_restore,&proposed,
           xemu_ngb_retire_generation(),xemu_doa3_retire_generation()))return false;
    *out=proposed;return true;
}
bool lr_state_empty_restore_commit_enter(const NgbEmptyRestoreTicket *ticket)
{
    return lr_empty_restore_stopped()&&
        ngb_empty_restore_commit_enter(&lr_empty_restore,ticket,
            xemu_ngb_retire_generation(),xemu_doa3_retire_generation());
}
