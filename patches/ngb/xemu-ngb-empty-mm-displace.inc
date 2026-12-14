/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Sole caller of commit is the original DOA restore routine, after its full
 * new loaded-RAM owner/source/bindings proof and this generation precheck. */
static bool ngb_empty_mm_doa_admissible(void)
{
    if(!bql_locked()||current_cpu||!first_cpu||!first_cpu->stopped||runstate_is_running()||
       MACHINE(qdev_get_machine())->ram_size!=UINT64_C(0x08000000)||
       xemu_ngb_retire_pending()||ngb_retire_clock.generation>=UINT64_MAX-1||
       ngb_mm_pending_state||ngb_mm_cleanup_state||xemu_ngb_mm_init_entry||
       ngb_reservation.state==NGB_ALLOCATING||ngb_reservation.physical||
       ngb_ram_bank_stage||ngb_ram_bank_attempted||ngb_ram_reduced||ngb_ram_move_seen||
       ngb_ram_rollback_pointer)return false;
    return ngb_mm_empty_installed ? ngb_mm_ready_state : !ngb_mm_ready_state;
}
static bool ngb_empty_mm_doa_prepare(uint64_t *generation)
{
    if(!generation||!ngb_empty_mm_doa_admissible())return false;
    uint64_t before=ngb_retire_clock.generation;
    if(ngb_mm_empty_installed)tb_flush__exclusive_or_serial();
    if(before!=ngb_retire_clock.generation||!ngb_empty_mm_doa_admissible())return false;
    *generation=before;return true;
}
static bool ngb_empty_mm_doa_commit_ready(uint64_t generation)
{return generation==ngb_retire_clock.generation&&ngb_empty_mm_doa_admissible();}
static void ngb_empty_mm_doa_commit(void)
{
    if(!ngb_mm_empty_installed)return;
    /* No reads/callbacks or failure after the immediately preceding precheck. */
    ngb_mm_requested=ngb_mm_ready_state=ngb_mm_pending_state=false;
    ngb_mm_empty_installed=ngb_mm_cleanup_state=false;xemu_ngb_mm_init_entry=0;
    ngb_handoff_cancel(&ngb_retire_clock);
}
