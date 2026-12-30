/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <setjmp.h>
#define XD_META_SIZE 32
#define XD_LEAVES 64
#define XD_LEAVE_EVERY 2000
#define XD_LEFT_COMPUTED 2u
#define CF_INVALID 1
#define CF_COUNT_MASK 0xff00
#define CF_XD_OFF 0x10000
#define XEMU_TB_CF_ANY 0x20000
#define G_NORETURN
typedef struct CPUState { struct { unsigned xd_fp_left; } neg; uint32_t eip, cflags_next_tb; } CPUState;
typedef CPUState CPUX86State;
typedef CPUState CPUArchState;
typedef struct TranslationBlock {
    struct { void *ptr; unsigned size; } tc;
    uint8_t xd_fp, xd_ret;
    unsigned flags, xd_entry;
} TranslationBlock;
typedef struct XDBlock { unsigned n_insns,has_fp,n_entry,ret_cache,ret_id,out_len; void *out; } XDBlock;
static struct { unsigned left, sites, bails, refused, blocks, insns, fp_blocks; } xd_stats;
static CPUState *current_cpu;
static bool xemu_cpu_boost;
static jmp_buf bailout;
static uint64_t now;
static unsigned invalidations;
static uint32_t io_pc;
#define env_cpu(e) (e)
#ifndef MIN
#define MIN(a,b) ((a)<(b)?(a):(b))
#endif
#define tb_cflags(t) ((t)->flags)
static uint32_t ldl_le_p(const void *p) { uint32_t n; memcpy(&n,p,4); return n; }
static uint64_t ldq_le_p(const void *p) { uint64_t n; memcpy(&n,p,8); return n; }
static void stl_le_p(void *p,uint32_t n) { memcpy(p,&n,4); }
static void stq_le_p(void *p,uint64_t n) { memcpy(p,&n,8); }
static uint64_t xd_clock(CPUState *c) { (void)c; return now; }
static bool tb_io_insn_known(uint32_t pc) { return pc==io_pc; }
static void tb_phys_invalidate_recompile(TranslationBlock *t) { invalidations++; t->flags|=CF_INVALID; }
static unsigned curr_cflags(CPUState *c) { (void)c; return 0x123400; }
static void cpu_loop_exit(CPUState *c) { (void)c; longjmp(bailout,1); }
/* Historical corpus covers only the computed caller. Fixed-link ownership
 * is executed by the separate actual invalidator/native callback fixtures. */
static bool xd_recover_fp_link(CPUX86State *e,TranslationBlock*t,unsigned slot)
{(void)e;(void)t;assert(slot>=XD_LEFT_COMPUTED);return false;}
/* PRODUCTION */
static void invoke_bail(CPUState *c,TranslationBlock *t) {
    if(!setjmp(bailout)) xd_bail(c,t);
}
static void setup(TranslationBlock *t,uint8_t *m,uint32_t pc) {
    memset(m,0,64); memset(t,0,sizeof(*t));
    t->tc.ptr=m; t->tc.size=64; t->xd_ret=0x5a;
    stl_le_p(m+60,pc); stl_le_p(m+40,1);
    memset(xd_sites,0,sizeof(xd_sites)); memset(&xd_stats,0,sizeof(xd_stats));
    invalidations=0; now=100; io_pc=0;
}
int main(void) {
    uint8_t m[64], before[64]; TranslationBlock t; CPUState c={0};
    current_cpu=&c;
    for(unsigned pc=0x1234;pc<0x1274;pc++) {
        setup(&t,m,pc); c.neg.xd_fp_left=1;
        assert(!xd_site_fp_affinity(pc));
        xd_left_by_lookup(&c,&t);
        assert(t.xd_fp==1 && t.xd_ret==0x5a && !invalidations);
        for(unsigned j=0;j<3;j++) assert(ldl_le_p(m+32+4*j)==64);
        c.neg.xd_fp_left=0;
        for(unsigned j=0;j<130;j++) xd_left_by_lookup(&c,&t);
        assert(!invalidations && !xd_site_stop(NULL,pc));
        /* Affinity does not override the independent fault/IO learners. */
        assert(!xd_site_hit(pc,XD_SITE_FAULT,now)); assert(!xd_site_hit(pc,XD_SITE_FAULT,now));
        assert(xd_site_hit(pc,XD_SITE_FAULT,now)); assert(xd_site_stop(NULL,pc));
        setup(&t,m,pc); c.neg.xd_fp_left=0;
        xd_left_by_lookup(&c,&t);
        assert(invalidations==1 && !t.xd_fp && xd_site_stop(NULL,pc));
        setup(&t,m,pc); now=128000; xd_left(&c,&t,XD_LEFT_COMPUTED);
        assert(!invalidations && !t.xd_fp && ldq_le_p(m+44)==now);
        setup(&t,m,pc); t.flags=CF_INVALID; c.neg.xd_fp_left=1;
        memcpy(before,m,64); xd_left(&c,&t,XD_LEFT_COMPUTED);
        assert(!t.xd_fp && !memcmp(before,m,64) && !invalidations);
        setup(&t,m,pc); t.xd_fp=1; c.neg.xd_fp_left=0; xd_left(&c,&t,XD_LEFT_COMPUTED);
        assert(t.xd_fp && !invalidations);
        setup(&t,m,pc); io_pc=pc; assert(xd_site_stop(NULL,pc));
        /* Execute the real bailout path: affinity must not inhibit faults. */
        setup(&t,m,pc); t.xd_fp=1; c.eip=pc;
        for(unsigned j=0;j<3;j++) {
            invoke_bail(&c,&t);
            assert(c.cflags_next_tb==((0x123400 & ~CF_COUNT_MASK)|CF_XD_OFF|1));
        }
        assert(invalidations==1 && xd_stats.bails==3 && xd_site_stop(NULL,pc));
        /* TCG's for a page that trapped, and only for that: marked */
        for(unsigned page=0;page<2;page++) {
            setup(&t,m,pc);
            for(unsigned j=0;j<3;j++) xd_site_hit(pc,page?XD_SITE_PAGE:XD_SITE_FAULT,now);
            assert(xd_site_stop(NULL,pc)); xd_block_done(&t,NULL);
            assert(t.xd_fp==page && !t.xd_entry);
        }
        /* Rebuilding seeds affinity from instructions, not the old owner. */
        for(unsigned own=0;own<2;own++) {
            XDBlock b={.n_insns=3,.has_fp=own,.n_entry=1,.ret_cache=1,
                       .ret_id=2,.out_len=64,.out=m};
            setup(&t,m,pc); t.xd_fp=1; xd_block_done(&t,&b);
            assert(t.xd_fp==own && t.xd_entry==1 && t.xd_ret==2);
        }
    }
    puts("FP affinity: 64 mixed-context/invalid/integer/fault/IO sequences PASS");
}
