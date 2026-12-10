/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
typedef struct CPUState CPUState;
typedef struct CPUClass { uint64_t (*get_pc)(CPUState *); } CPUClass;
struct CPUState { CPUClass *cc; };
typedef struct CPUBreakpoint { uint64_t pc; unsigned flags; } CPUBreakpoint;
typedef enum XemuDoa3AdoptionStatus { XEMU_DOA3_ADOPTION_CLEAN, XEMU_DOA3_ADOPTION_DIRTY, XEMU_DOA3_ADOPTION_REFUSED } XemuDoa3AdoptionStatus;
#define XEMU_DOA3_CHECKPOINT_PC 0xa0736u
#define EXCP_INTERRUPT 0x10000
#define QEMU_CLOCK_VIRTUAL 0
#define LR_VBLANK_LEAD_NS 1000000
#define g_assert assert
#define LRLOG_INFO(...) ((void)0)
#define retro_atomic_load_acquire_int(p) (*(p))
#define retro_atomic_store_release_int(p,v) (*(p)=(v))
static CPUBreakpoint doa3_checkpoint;
static CPUState *doa3_checkpoint_cpu;
static bool doa3_clock_recover;
static int doa3_supported=1,lr_effective_fps,lr_guest_candidate_fps=120;
static unsigned lr_guest_grid_fps,domain=60,arm_count,write_count,invalidations;
static int64_t lr_vblank_next_vt=20000000;
static int32_t lr_vblank_rem=7;
static bool valid_context=true,high_refused,native_refused,new_owner,special,movie;
static uint64_t pc=0xa0736;
static uint64_t get_pc(CPUState *cpu) { return pc; }
static int64_t qemu_clock_get_ns(int clock) { return 1000000; }
static int64_t lr_cadence_step_ns(unsigned fps,int32_t *rem) { *rem=2;return fps==120?8333333:11111111; }
static unsigned libretro_doa3_accepted_fps(void) { return 120; }
static unsigned libretro_doa3_effective_fps(void) { return lr_effective_fps; }
static double lr_cadence_fps(unsigned fps) { return fps?fps:60000.0/1001; }
static void cpu_breakpoint_insert_host(CPUState *cpu,uint64_t at,CPUBreakpoint *bp) { assert(!bp->flags);bp->flags=0x100;bp->pc=at;arm_count++; }
static void cpu_breakpoint_remove_by_ref(CPUState *cpu,CPUBreakpoint *bp) { assert(cpu==doa3_checkpoint_cpu&&bp->flags);bp->flags=0; }
static void xemu_doa3_fps_invalidate(void) { invalidations++; }
static bool xemu_doa3_checkpoint_valid(void) { return valid_context; }
static bool xemu_doa3_classify_domain(unsigned *out) { *out=domain;return true; }
static bool xemu_doa3_get_fmv_active(bool *out) { *out=movie;return true; }
static bool xemu_doa3_get_native_scene(bool *out) { *out=false;return true; }
static bool xemu_doa3_get_round_transition(bool *out) { *out=false;return true; }
static bool xemu_doa3_get_timed_camera(bool *out) { *out=false;return true; }
static bool xemu_doa3_plan_round_wait(unsigned fps,unsigned *out) { *out=0;return true; }
static XemuDoa3AdoptionStatus xemu_doa3_probe_adoption(unsigned fps,unsigned *out)
{
 if ((fps&&high_refused)||(!fps&&native_refused)) return XEMU_DOA3_ADOPTION_REFUSED;
 *out=special?0:fps;
 return domain==(*out?*out:60)&&!new_owner?XEMU_DOA3_ADOPTION_CLEAN:XEMU_DOA3_ADOPTION_DIRTY;
}
static bool xemu_doa3_adopt_transaction(unsigned fps,unsigned *out)
{
 if ((fps&&high_refused)||(!fps&&native_refused)) return false;
 *out=special?0:fps;domain=*out?*out:60;new_owner=false;write_count++;return true;
}
static unsigned instruction_policy;
static void libretro_instruction_clock_set_fps(unsigned fps) { instruction_policy=fps; }
#if HAVE_NGB_CHECKPOINT_BRANCH
static int ngb_supported;
static unsigned ngb_calls,ngb_requested;
static unsigned xemu_ngb_fps_adopt(unsigned fps)
{
 assert(!doa3_supported&&ngb_supported&&!doa3_checkpoint.flags);
 ngb_calls++;ngb_requested=fps;return fps;
}
#endif
/* PRODUCTION */
int main(void)
{
 CPUClass cc={get_pc};CPUState cpu={&cc};
 lr_doa3_prepare_checkpoint(&cpu);
 assert(doa3_checkpoint.flags&&arm_count==1&&!write_count&&lr_guest_grid_fps==0&&instruction_policy==0);
 assert(lr_vblank_next_vt==20000000&&lr_vblank_rem==7);
 pc++;lr_doa3_consume_checkpoint(&cpu,EXCP_INTERRUPT);assert(doa3_checkpoint.flags&&!write_count);
 pc--;valid_context=false;lr_doa3_consume_checkpoint(&cpu,EXCP_INTERRUPT);
 assert(!doa3_checkpoint.flags&&!write_count&&domain==60);
 valid_context=true;lr_doa3_prepare_checkpoint(&cpu);lr_doa3_consume_checkpoint(&cpu,EXCP_INTERRUPT);
 assert(domain==120&&lr_guest_grid_fps==120&&write_count==1&&instruction_policy==120);
 assert(lr_vblank_next_vt==20000000&&lr_vblank_rem==7);
 lr_guest_candidate_fps=90;lr_doa3_prepare_checkpoint(&cpu);lr_guest_candidate_fps=60;
 lr_doa3_consume_checkpoint(&cpu,EXCP_INTERRUPT);assert(domain==60&&lr_guest_grid_fps==60&&write_count==2);
 lr_guest_candidate_fps=120;lr_doa3_prepare_checkpoint(&cpu);invalidate_doa3_patch();
 lr_doa3_consume_checkpoint(&cpu,EXCP_INTERRUPT);assert(write_count==2&&!doa3_checkpoint.flags&&invalidations==1);
 doa3_supported=1;high_refused=true;
 lr_doa3_prepare_checkpoint(&cpu);assert(!doa3_checkpoint.flags&&lr_guest_grid_fps==0&&domain==60);
 high_refused=false;lr_doa3_prepare_checkpoint(&cpu);lr_doa3_consume_checkpoint(&cpu,EXCP_INTERRUPT);
 assert(domain==120&&write_count==3);
 high_refused=true;lr_doa3_prepare_checkpoint(&cpu);assert(doa3_checkpoint.flags);
 lr_doa3_consume_checkpoint(&cpu,EXCP_INTERRUPT);assert(domain==60&&lr_guest_grid_fps==0&&write_count==4);
 high_refused=false;special=true;lr_doa3_prepare_checkpoint(&cpu);
 assert(!doa3_checkpoint.flags&&lr_guest_grid_fps==0&&write_count==4);
 special=false;lr_doa3_prepare_checkpoint(&cpu);lr_doa3_consume_checkpoint(&cpu,EXCP_INTERRUPT);
 new_owner=true;lr_doa3_prepare_checkpoint(&cpu);assert(doa3_checkpoint.flags);
 high_refused=native_refused=true;lr_doa3_consume_checkpoint(&cpu,EXCP_INTERRUPT);
 assert(domain==120&&lr_guest_grid_fps==120&&new_owner);
 lr_doa3_prepare_checkpoint(&cpu);assert(!doa3_checkpoint.flags&&domain==120);
 high_refused=native_refused=false;new_owner=false;domain=90;doa3_clock_recover=true;lr_guest_candidate_fps=90;
 lr_doa3_prepare_checkpoint(&cpu);assert(!doa3_clock_recover&&lr_guest_grid_fps==90&&lr_vblank_next_vt==11111111);
#if HAVE_NGB_CHECKPOINT_BRANCH
 unsigned old_writes=write_count,old_domain=domain;int64_t old_deadline=lr_vblank_next_vt;
 doa3_supported=0;ngb_supported=0;lr_doa3_prepare_checkpoint(&cpu);
 assert(!doa3_checkpoint.flags&&!ngb_calls&&lr_guest_grid_fps==0&&instruction_policy==0);
 ngb_supported=1;lr_guest_candidate_fps=90;lr_doa3_prepare_checkpoint(&cpu);
 assert(ngb_calls==1&&ngb_requested==90&&lr_guest_grid_fps==90&&instruction_policy==90);
 assert(write_count==old_writes&&domain==old_domain&&lr_vblank_next_vt==old_deadline);
 puts("PASS checkpoint non-DOA3 branch: native fallback and actual NGB adoption call/cadence, no DOA3 writes or deadline reset");
#endif
 puts("PASS checkpoint frontend: pending old-domain execution, wrong PC/context, re-request, load cancellation, clean special/native modes, late refusal and preserved vblank deadline");
 return 0;
}
