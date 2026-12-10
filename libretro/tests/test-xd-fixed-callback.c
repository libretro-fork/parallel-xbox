/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Actual fixed-exit code, normal link/unlink functions and native CPU oracle.
 * This fixture supplies the patch transport and a cold callback, not the
 * production recovery admission policy (tested separately). */
#include <assert.h>
#include <stdbool.h>
typedef int64_t retro_atomic_64_t;
typedef int retro_atomic_int_t;
typedef struct TranslationBlock {
    uint32_t cflags;unsigned xd_entry,jmp_lock;
    struct {uint8_t *ptr;unsigned size;}tc;
    unsigned jmp_insn_offset[2],jmp_reset_offset[2];
    uintptr_t jmp_list_head,jmp_list_next[2];retro_atomic_64_t jmp_dest[2];
} TranslationBlock;
#define XD_AVAILABLE 1
#define CF_INVALID 0x1000
#define TARGET_PAGE_MASK (~0xfffu)
#define ARRAY_SIZE(a) ((int)(sizeof(a)/sizeof((a)[0])))
#define CPU_LOG_EXEC 0
#define qemu_log_mask(...) ((void)0)
#define qemu_thread_jit_write() ((void)0)
#define retro_atomic_fetch_and_64(p,v) __atomic_fetch_and(p,v,__ATOMIC_SEQ_CST)
#define retro_atomic_store_relaxed_int(p,v) __atomic_store_n(p,v,__ATOMIC_RELAXED)
static bool retro_atomic_cas_64(retro_atomic_64_t *p,int64_t old,int64_t value)
{return __atomic_compare_exchange_n(p,&old,value,0,__ATOMIC_SEQ_CST,__ATOMIC_SEQ_CST);}
static void qemu_spin_lock(unsigned *p){assert(!*p);*p=1;}
static void qemu_spin_unlock(unsigned *p){assert(*p);*p=0;}
static uint32_t tb_cflags(const TranslationBlock *tb){return tb->cflags;}
static unsigned lduw_le_p(const void *p){uint16_t v;memcpy(&v,p,2);return v;}
static uint32_t ldl_le_p(const void *p){uint32_t v;memcpy(&v,p,4);return v;}
#define TB_FOR_EACH_TAGGED(head,tb,n,field) \
 for(n=(head)&1,tb=(TranslationBlock*)((head)&~(uintptr_t)1);tb; \
 tb=(TranslationBlock*)tb->field[n],n=(uintptr_t)tb&1,tb=(TranslationBlock*)((uintptr_t)tb&~(uintptr_t)1))
#define TB_FOR_EACH_JMP(head,tb,n) TB_FOR_EACH_TAGGED((head)->jmp_list_head,tb,n,jmp_list_next)
static void tb_set_jmp_target(TranslationBlock *tb,int n,uintptr_t to)
{
    uint8_t *at=tb->tc.ptr+tb->jmp_insn_offset[n];
    int32_t rel=(int32_t)(to-(uintptr_t)(at+4));
    memcpy(at,&rel,4);__builtin___clear_cache((char*)at,(char*)at+4);
}
/* LINK_PRODUCTION */
static TranslationBlock fixed_from,fixed_target;
static unsigned callback_calls,target_entries,expected_slot,expected_fp;
static unsigned expected_budget,callback_budget_delta,expected_calls;
static uint32_t expected_pc;
static void fixed_callback(Env *env,TranslationBlock *from,unsigned slot)
{
    callback_calls++;
    assert(callback_calls==expected_calls&&from==&fixed_from&&slot==expected_slot);
    assert(env->eip==expected_pc&&!env->fp_live&&env->fp_left==expected_fp);
    assert(env->budget_low==expected_budget&&env->budget_high==0);
    assert((uintptr_t)from->jmp_dest[slot]==(uintptr_t)&fixed_target);
    /* A pending IRQ and an explicit low-budget update must survive return. */
    env->budget_high=-1;
    env->budget_low-=callback_budget_delta;
    fixed_target.cflags|=CF_INVALID;
    tb_jmp_unlink(&fixed_target);
    assert(!from->jmp_dest[slot]&&!fixed_target.jmp_list_head);
    uint8_t *at=from->tc.ptr+from->jmp_insn_offset[slot];int32_t rel;
    memcpy(&rel,at,4);
    assert(at+4+rel==from->tc.ptr+from->jmp_reset_offset[slot]);
}
static void __attribute__((ms_abi)) fixed_callback_win(Env *env,TranslationBlock *from,unsigned slot)
{fixed_callback(env,from,slot);}
static int __attribute__((ms_abi)) fixed_fill_win(Env *env){return test_fp_fill(env);}
static void __attribute__((ms_abi)) fixed_spill_win(Env *env){test_fp_spill(env);}
static XDAddr fixed_addr(const void *p)
{uint64_t x=(uintptr_t)p;return (XDAddr){(uint32_t)x,(uint32_t)(x>>32)};}
static void fixed_target_stub(uint8_t *p)
{
    *p++=0x49;*p++=0xbb;uint64_t x=(uintptr_t)&target_entries;memcpy(p,&x,8);p+=8;
    *p++=0x41;*p++=0xff;*p++=0x03;
    *p++=0xe9;int32_t rel=(int32_t)((uint8_t*)xd_test_ret0-(p+4));memcpy(p,&rel,4);
}
static int fixed_tests(XDConfig cfg)
{
    unsigned cases=0,cold=0,warm=0,irq=0;
    assert(XD_LEFT_COMPUTED==2);
    for(unsigned win=0;win<2;win++)for(unsigned budget=0;budget<2;budget++)
    for(unsigned fp=0;fp<2;fp++)for(unsigned kind=0;kind<3;kind++)
    for(unsigned taken=0;taken<2;taken++)for(unsigned delta=0;delta<2;delta++)
    for(unsigned guard=0;guard<3;guard++) {
        if(guard==1&&!budget)continue;
        XDConfig c=cfg;c.win64=win;
        c.left=fixed_addr(win?(void*)fixed_callback_win:(void*)fixed_callback);
        if(win){c.fp_fill=fixed_addr(fixed_fill_win);c.fp_spill=fixed_addr(fixed_spill_win);}
        assert(xd_emit_thunks(&c,jit+0x8000,fixed_addr(jit+0x8000))<=XD_THUNKS_SIZE);
        uint8_t source[16];unsigned len=0;
        source[len++]=0x40; /* INC EAX: source replay is observable. */
        if(fp){source[len++]=0xd9;source[len++]=0xe8;}
        if(kind==2){source[len++]=0x0f;source[len++]=0x84;}
        else source[len++]=kind==1?0xe8:0xe9;
        int32_t rel=(int32_t)(PAD_TAKEN-(CODE_PC+len+4));memcpy(source+len,&rel,4);len+=4;
        unsigned count=fp?3:2;
        unsigned slot=kind==2&&!taken?1:0;
        uint32_t target=slot?CODE_PC+len:PAD_TAKEN;
        memset(&fixed_from,0,sizeof(fixed_from));memset(&fixed_target,0,sizeof(fixed_target));
        fixed_target_stub(jit+0x4000);fixed_target.tc.ptr=jit+0x4000;
        XDBlock b={0};b.code=source;b.pc=CODE_PC;b.code_len=len;b.max_insns=count;
        b.use_budget=budget;b.irq_check=b.same_page_only=1;b.fp=XD_FP_X87|XD_FP_SSE;
        b.tb=fixed_addr(&fixed_from);b.out=jit;b.out_addr=fixed_addr(jit);
        assert(xd_translate(&c,&b)==(int)count);
        fixed_from.tc.ptr=jit;fixed_from.tc.size=b.out_len;fixed_from.xd_entry=b.n_entry;
        for(unsigned n=0;n<2;n++) {
            fixed_from.jmp_insn_offset[n]=b.jmp_insn[n];
            fixed_from.jmp_reset_offset[n]=b.jmp_reset[n];
        }
        assert(b.jmp_insn[slot]>=0&&b.jmp_reset[slot]>=0);
        uint32_t limit=2;memcpy(jit+b.out_len-XD_META_SIZE+slot*4,&limit,4);
        tb_add_jump(&fixed_from,slot,&fixed_target);
        assert((uintptr_t)fixed_from.jmp_dest[slot]==(uintptr_t)&fixed_target);
        target_entries=callback_calls=0;
        for(unsigned visit=0;visit<2;visit++) {
            small_env(&(Env){0});rnd_fx(fx_init,0);
            uint8_t starting[512];memcpy(starting,fx_init,512);
            memcpy((void*)(uintptr_t)FX_IN,fx_init,512);
            memcpy((void*)(uintptr_t)CODE_PC,source,len);
            uint8_t *end=(void*)(uintptr_t)(CODE_PC+len);*end++=0xe9;
            rel=(int32_t)(PAD_TAKEN-(CODE_PC+len+5));memcpy(end,&rel,4);
            State32 initial={0},*s=(void*)(uintptr_t)STATE;
            for(unsigned n=0;n<8;n++)initial.regs[n]=rnd();
            initial.regs[0]=taken?UINT32_MAX:7;initial.regs[4]=STACK_TOP-0x100;
            initial.eflags=0x202|(rnd()&FLAGS);*s=initial;run32();State32 wanted=*s;
            uint8_t wanted_fx[512];memcpy(wanted_fx,(void*)(uintptr_t)FX_OUT,512);fx_mask(wanted_fx);
            Env env;small_env(&env);memcpy(fx_init,starting,512);
            memcpy(env.regs,initial.regs,sizeof(env.regs));env.cc_src=initial.eflags&FLAGS;
            if(guard==1)env.budget_low=1;
            if(guard==2)env.budget_high=-1;
            expected_pc=target;expected_slot=slot;expected_fp=fp;
            expected_budget=1000-(budget?count:0);callback_budget_delta=budget&&delta?7:0;
            expected_calls=1;
            uint64_t by=xd_test_enter(&env,jit);
            if(guard) {
                assert(by==((uintptr_t)&fixed_from|3)&&!callback_calls&&!target_entries);
                assert(env.eip==CODE_PC&&!memcmp(env.regs,initial.regs,sizeof(env.regs)));
                if(guard==2)assert(env.budget_high==-1);
                irq++;cases++;continue;
            }
            assert(env.eip==target&&!memcmp(env.regs,wanted.regs,sizeof(env.regs)));
            assert(env.cc_src==(wanted.eflags&FLAGS)&&!env.fp_live&&env.fp_left==fp);
            assert(env.budget_low==expected_budget-(visit?callback_budget_delta:0));
            assert(fp_fills==fp&&fp_spills==fp);
            if(fp){fx_mask(fx_block);assert(!memcmp(fx_block,wanted_fx,512));}
            if(kind==1)assert(*(uint32_t*)(uintptr_t)(initial.regs[4]-4)==CODE_PC+len);
            if(!visit){assert(by==0&&target_entries==1&&!callback_calls);warm++;}
            else {assert(by==((uintptr_t)&fixed_from|slot)&&target_entries==1&&callback_calls==1);
                assert(env.budget_high==-1&&(fixed_target.cflags&CF_INVALID));cold++;}
            cases++;
        }
    }
    printf("FIXED_RECOVERY_PASS native_cases=%u warm_linked_tcg=%u cold_unlinked_exit=%u guarded=%u\n",
        cases,warm,cold,irq);
    return 0;
}
