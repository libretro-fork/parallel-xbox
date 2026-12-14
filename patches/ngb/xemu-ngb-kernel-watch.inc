static uint32_t xemu_ngb_mm_init_entry;
static bool ngb_mm_ready_state, ngb_mm_pending_state, ngb_mm_requested;
static bool ngb_mm_cleanup_state,ngb_mm_empty_installed;
bool xemu_ngb_empty_mm_active(void)
{return ngb_mm_empty_installed&&ngb_mm_ready_state&&!ngb_mm_pending_state;}
static void ngb_mm_set_entry(uint32_t entry)
{
    if (entry != xemu_ngb_mm_init_entry) {
        xemu_ngb_mm_init_entry = entry;
        if (first_cpu) {
            RunState saved = runstate_get();
            bool pause = runstate_is_running() && !current_cpu;
            if (pause) vm_stop(RUN_STATE_PAUSED);
            tb_flush__exclusive_or_serial();
            if (pause) vm_resume(saved);
        }
    }
}
static void xemu_ngb_mm_watch(bool enable)
{
    ngb_mm_empty_installed=false;
    if(!enable)ngb_mm_cleanup_state=false;
    ngb_mm_requested = enable;
    ngb_mm_ready_state = ngb_mm_pending_state = false;
    ngb_mm_set_entry(enable ? UINT32_C(0x8001e88a) : 0);
}
