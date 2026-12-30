/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Actual fixed-target route and original32-bit processor oracle. */
#include <assert.h>
#include <stdbool.h>
int parent_xd_translate(const XDConfig*,XDBlock*);
static uint32_t policy_target,policy_after,policy_return,policy_stop;
static uint8_t *policy_target_code,*policy_ret_code,*policy_sink_primary;
static unsigned policy_lookups;
static void *policy_lookup(Env *env)
{
    policy_lookups++;
    if(env->eip==policy_target)return policy_target_code;
    if(env->eip==policy_after&&policy_return)return policy_ret_code;
    return policy_sink_primary;
}
static XDAddr policy_addr(const void *p)
{uint64_t a=(uintptr_t)p;return (XDAddr){(uint32_t)a,(uint32_t)(a>>32)};}
static void policy_rel(uint8_t **p,uint8_t op,const void *to)
{*(*p)++=op;int32_t rel=(int32_t)((const uint8_t*)to-(*p+4));put32(p,(uint32_t)rel);}
static void policy_cache(uint32_t pc,const void *entry,uint64_t generation)
{uint64_t *pair=&ret_table[1+2*XD_RET_INDEX(pc,0,8)];pair[0]=pc|(generation<<32);pair[1]=(uintptr_t)entry;}
static XDBlock policy_block(XDConfig *cfg,uint32_t pc,uint8_t *bytes,unsigned len,
                            uint8_t *out,unsigned max,int cached)
{
    XDBlock b={0};b.code=bytes;b.pc=pc;b.code_len=len;b.max_insns=max;
    b.use_budget=b.irq_check=b.same_page_only=1;b.ret_cache=cached;b.fp=XD_FP_X87;
    b.tb.lo=0x1000;b.out=out;b.out_addr=policy_addr(out);
    assert(xd_translate(cfg,&b)==(int)max);return b;
}
static unsigned policy_loans(XDConfig *cfg)
{
    unsigned cases=0;
    uint8_t *map=mmap(NULL,8192,PROT_READ|PROT_WRITE,
        MAP_PRIVATE|MAP_ANONYMOUS,-1,0);assert(map!=MAP_FAILED);
    assert(!mprotect(map+4096,4096,PROT_NONE));
    const uint8_t forms[][7]={{0xc3},{0x90},{0xc7,0xc8},
        {0xd8,0x0c,0x85,0x48,0xf5,0x1b,0},{0x89,0x50,0x24}};
    const unsigned lengths[]={1,1,2,7,3};
    for(unsigned window=0;window<14;window++)for(unsigned form=0;form<5;form++)
    for(unsigned partial=0;partial<4;partial++)for(unsigned enabled=0;enabled<2;enabled++)
    for(unsigned fp=0;fp<2;fp++) {
        /* Suffix ends immediately before a real inaccessible host page.
         * Missing suffix, target outside loan, and an empty loan are distinct. */
        unsigned n=partial==0?4096:partial==1?4095:partial==2?7:0;
        uint8_t *loan=map+4096-n;unsigned offset=0xff2+window;
        memset(loan,0x90,n);
        if(n) {assert(n>=7);loan[0]=0xd9;loan[1]=0xe8;loan[2]=0xe9;
            int32_t rel=(int32_t)(offset-7);memcpy(loan+3,&rel,4);}
        if(offset<n)memcpy(loan+offset,forms[form],
            lengths[form]<n-offset?lengths[form]:n-offset);
        /* Even a declared empty loan must not be dereferenced by route
         * inspection; the source instruction itself needs its own bytes. */
        uint8_t source[7]={0xd9,0xe8,0xe9};
        int32_t rel=(int32_t)(offset-7);memcpy(source+3,&rel,4);
        XDBlock x={0},y={0};uint8_t a[XD_CODE_BOUND(3)],b[XD_CODE_BOUND(3)];
        x.pc=CODE_PC;x.code=n?loan:source;x.code_len=n?n:7;
        x.max_insns=2;x.ret_cache=enabled;x.same_page_only=1;
        x.fp=XD_FP_X87;x.out=a;x.out_addr=policy_addr(jit);
        /* The fp toggle applies to target classification; source uses FLD1
         * so keep the block admissible and use MOV/JMP for the disabled case. */
        if(!fp) {uint8_t *input=n?loan:source;input[0]=0x90;input[1]=0x90;x.max_insns=3;x.fp=0;}
        y=x;y.out=b;
        int nx=xd_translate(cfg,&x),ny=parent_xd_translate(cfg,&y);
        assert(nx==ny&&nx==(fp?2:3));
        bool more=n==4096&&enabled&&
            ((form==3&&fp&&4096-offset<7)||(form==4&&4096-offset<3)||
             (form==2&&4096-offset<2));
        if(more)assert(x.jmp_insn[0]<0&&y.jmp_insn[0]>=0);
        else assert(x.out_len==y.out_len&&!memcmp(a,b,x.out_len));
        cases++;
    }
    /* No backwards lookback or next-page inspection, even with cached exits. */
    const uint32_t unknown[]={CODE_PC-1,CODE_PC-14,CODE_PC+0x1000,CODE_PC+0x1001};
    for(unsigned i=0;i<sizeof(unknown)/sizeof(unknown[0]);i++) {
        uint8_t source[7]={0xd9,0xe8,0xe9};
        int32_t rel=(int32_t)(unknown[i]-(CODE_PC+7));memcpy(source+3,&rel,4);
        uint8_t a[XD_CODE_BOUND(2)],b[XD_CODE_BOUND(2)];
        XDBlock x={0};x.pc=CODE_PC;x.code=source;x.code_len=7;
        x.max_insns=2;x.ret_cache=x.same_page_only=1;x.fp=XD_FP_X87;
        x.out=a;x.out_addr=policy_addr(jit);XDBlock y=x;y.out=b;
        assert(xd_translate(cfg,&x)==2&&parent_xd_translate(cfg,&y)==2);
        assert(x.out_len==y.out_len&&!memcmp(a,b,x.out_len));cases++;
    }
    assert(!munmap(map,8192));
    return cases;
}
static int policy_tests(XDConfig cfg)
{
    unsigned cases=0,warm=0,misses=0,identity=0;
    unsigned loans=policy_loans(&cfg);
    float *table=mmap((void*)(uintptr_t)0x1bf000,4096,PROT_READ|PROT_WRITE,
        MAP_PRIVATE|MAP_ANONYMOUS|MAP_FIXED,-1,0);assert(table!=MAP_FAILED);
    table[(0x1bf548-0x1bf000)/4]=1.5f;
    assert(!mprotect(table,4096,PROT_READ));
    cfg.lookup=policy_addr(policy_lookup);
    cfg.ret_cache_bits=8;
    for(unsigned window=8;window<14;window++) {
    policy_target=LOW_BASE+0x9ff2+window;policy_after=policy_target+7;
    policy_target_code=jit+0x2000;policy_ret_code=jit+0x4000;
    policy_sink_primary=jit+0x6000;uint8_t *sink_entry=jit+0x6200,*sink_flags=sink_entry-6;
    uint8_t *p=policy_sink_primary;
    policy_rel(&p,0xe8,(void*)(uintptr_t)((uint64_t)cfg.fill.hi<<32|cfg.fill.lo));
    policy_rel(&p,0xe9,sink_entry);
    /* add al, 0x7F; sahf; mov rax, r8: the way in with the flags aside */
    memcpy(sink_flags,"\x04\x7f\x9e\x4c\x89\xc0",6);p=sink_entry;
    /* Fixture endpoint materializes exactly once, separate from handoffs. */
    *p++=0x49;*p++=0xbb;uint64_t flag=(uintptr_t)&policy_final;memcpy(p,&flag,8);p+=8;
    *p++=0x41;*p++=0xc7;*p++=0x03;put32(&p,1);
    *p++=0x49;*p++=0xbb;flag=(uintptr_t)&policy_stop;memcpy(p,&flag,8);p+=8;
    *p++=0x45;*p++=0x8b;*p++=0x13;
    *p++=0x45;*p++=0x89;*p++=0x56;*p++=offsetof(Env,eip);
    policy_rel(&p,0xe8,(void*)(uintptr_t)((uint64_t)cfg.spill.hi<<32|cfg.spill.lo));
    policy_rel(&p,0xe9,xd_test_ret0);
    uint8_t multiply[]={0xd8,0x0c,0x85,0x48,0xf5,0x1b,0};
    XDBlock callee=policy_block(&cfg,policy_target,multiply,7,policy_target_code,1,1);
    uint8_t ret=0xc3;XDBlock retb=policy_block(&cfg,policy_after,&ret,1,policy_ret_code,1,1);
    for(unsigned state=0;state<16;state++)for(unsigned kind=0;kind<3;kind++)for(unsigned hit=0;hit<2;hit++)
    for(unsigned taken=0;taken<2;taken++)for(unsigned guard=0;guard<3;guard++) {
        uint8_t source[8]={0xd9,0xe8};unsigned len;
        policy_return=kind==2?CODE_PC+7:0;
        if(kind==1){source[2]=0x0f;source[3]=0x84;len=8;}
        else {source[2]=kind==2?0xe8:0xe9;len=7;}
        int32_t rel=(int32_t)(policy_target-(CODE_PC+len));memcpy(source+len-4,&rel,4);
        uint8_t loan[4096];memset(loan,0x90,sizeof(loan));memcpy(loan,source,len);
        memcpy(loan+(policy_target-CODE_PC),multiply,4096-(policy_target-CODE_PC));
        XDBlock caller=policy_block(&cfg,CODE_PC,loan,sizeof(loan),jit,2,1);
        for(unsigned control=0;control<2;control++) {
            uint8_t a[XD_CODE_BOUND(2)],b[XD_CODE_BOUND(2)],ordinary[8];
            memcpy(ordinary,source,len);XDBlock x=caller,y=caller;
            if(control)x.ret_cache=y.ret_cache=0;
            else {int32_t r=(int32_t)((LOW_BASE+0x9ff1)-(CODE_PC+len));memcpy(ordinary+len-4,&r,4);}
            x.code=y.code=ordinary;x.out=a;y.out=b;
            int n=xd_translate(&cfg,&x),m=parent_xd_translate(&cfg,&y);
            assert(n==m&&x.out_len==y.out_len&&!memcmp(a,b,x.out_len));identity++;
        }
        memset(ret_words,0,sizeof(ret_words));ret_table[0]=(uint64_t)7<<32;
        policy_cache(policy_target,callee.out+callee.n_entry+XD_FLAGS_SIZE,hit?7:6);
        policy_cache(policy_after,policy_return?retb.out+retb.n_entry+XD_FLAGS_SIZE:sink_flags,7);
        if(policy_return)policy_cache(policy_return,sink_flags,7);
        State32 initial={0},*s=(void*)(uintptr_t)STATE;
        for(unsigned r=0;r<8;r++)initial.regs[r]=rnd();
        initial.regs[0]=0;initial.regs[4]=STACK_TOP-0x100;
        initial.eflags=(0x202|(rnd()&FLAGS))&~0x40u;initial.eflags|=taken?0x40:0;
        small_env(&(Env){0});if(state)rnd_fx(fx_init,0);
        uint8_t starting[512];memcpy(starting,fx_init,512);
        memcpy((void*)(uintptr_t)FX_IN,fx_init,512);
        memcpy((void*)(uintptr_t)CODE_PC,source,len);
        uint8_t *end=(void*)(uintptr_t)(CODE_PC+len);
        *end++=0xe9;uint32_t delta=(PAD_TAKEN+10)-(CODE_PC+len+5);memcpy(end,&delta,4);
        memcpy((void*)(uintptr_t)policy_target,multiply,7);end=(void*)(uintptr_t)policy_after;
        if(policy_return)*end++=0xc3;
        else {*end++=0xe9;delta=(PAD_TAKEN+10)-(policy_after+5);memcpy(end,&delta,4);}
        *s=initial;run32();State32 expected=*s;
        uint32_t return_word=*(uint32_t*)(uintptr_t)(initial.regs[4]-4);
        uint8_t wanted[512];memcpy(wanted,(void*)(uintptr_t)FX_OUT,512);fx_mask(wanted);
        Env env;small_env(&env);memcpy(fx_init,starting,512);memcpy(env.regs,initial.regs,sizeof(env.regs));
        env.eip=CODE_PC;env.cc_src=initial.eflags&FLAGS;
        if(guard==1)env.budget_low=1;
        if(guard==2)env.budget_high=-1;
        policy_stop=policy_return?policy_return:(kind==1&&!taken?CODE_PC+len:policy_after);
        policy_final=policy_handoff_spills=policy_final_spills=policy_have_spill=policy_lookups=0;
        uint64_t by=xd_test_enter(&env,jit);
        if(guard) {
            assert(by==0x1003&&env.eip==CODE_PC&&!policy_handoff_spills&&!policy_final_spills);
            assert(!memcmp(env.regs,initial.regs,sizeof(env.regs)));cases++;continue;
        }
        if(by!=(kind==1&&!taken?0x1000u:0u)||memcmp(env.regs,expected.regs,sizeof(env.regs))||env.eip!=policy_stop) {
            fprintf(stderr,"policy kind%u hit%u taken%u guard%u by%llu pc%x/%x spills%u/%u lookups%u\n",kind,hit,taken,guard,(unsigned long long)by,env.eip,policy_stop,policy_handoff_spills,policy_final_spills,policy_lookups);
            for(unsigned r=0;r<8;r++)fprintf(stderr,"r%u %x/%x\n",r,env.regs[r],expected.regs[r]);
            abort();
        }
        assert(env.cc_src==(expected.eflags&FLAGS));fx_mask(fx_block);assert(!memcmp(fx_block,wanted,512));
        bool routed=kind!=1||taken;
        assert(policy_handoff_spills==(routed?(hit?0u:1u):1u));
        assert(policy_final_spills==(routed?1u:0u));
        assert(policy_lookups==(routed&&!hit?1u:0u));
        assert(fp_fills==(routed&&!hit?2u:1u));
        assert(env.budget_low==1000-2-(routed?1:0)-(policy_return?1:0));
        if(routed&&hit)warm++;else misses++;
        if(policy_return) {
            assert(env.regs[4]==initial.regs[4]);
            assert(return_word==policy_return&&*(uint32_t*)(uintptr_t)(initial.regs[4]-4)==return_word);
        }
        cases++;
    }
    }
    printf("BOUNDARY_CACHE_PASS cases=%u warm_zero_handoff=%u materialized=%u parent_byte_identity=%u guarded_loans=%u\n",cases,warm,misses,identity,loans);
    return 0;
}
