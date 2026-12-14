/* SPDX-License-Identifier: GPL-2.0-or-later */
/* CPU transport only. Real pool/PFN/source validation has separate tests.
 * These bounded adapters never masquerade as guest allocator qualification. */
#define DOA3_MOTION_RUNTIME_FIXTURE
#define main reservation_transport_original
#include "test-doa3-expansion-reservation.c"
#undef main
#include "patches/doa3/xemu-doa3-motion-runtime.h"
#include "patches/doa3/xemu-doa3-kernel-owners.h"
#include "patches/doa3/xemu-doa3-motion-bank.h"
typedef struct {CPUState *cpu;unsigned count,tables;struct {uint32_t va,pa;}map[64];uint32_t table[64];} Doa3StartupMemory;

static bool ready=true,owned=true,stopped,publisher=true,bank_owned,bank_valid=true;
static unsigned published;static uint32_t watch;
static bool doa3_mm_ready_state=true;
static Doa3UpperLayout actual;
bool xemu_doa3_kernel_ready(void){return ready;}
static void doa3_mm_set_entry(uint32_t v){watch=v;}
static bool doa3_mm_context(CPUX86State *e)
{return !(e->hflags&3) && !e->segs[R_CS].base && !e->segs[R_SS].base &&
    (e->hflags&48)==48 && (e->cr[3]&~4095u)==0xf000 &&
    (e->cr[0]&0x80010001)==0x80010001 && (e->cr[4]&16) && !(e->cr[4]&32);}
static bool doa3_mm_read(void *p,uint32_t a,void*out,size_t n)
{return read_guest(&X86_CPU(((Doa3StartupMemory*)p)->cpu)->env,a,out,n);}
static bool transport_attest(Doa3UpperRead r,void*p,const Doa3UpperLayout *o)
{(void)r;(void)p;return owned&&o->cache_physical==actual.cache_physical&&o->motion_physical==actual.motion_physical&&o->motion_bytes==actual.motion_bytes;}
static bool transport_bank(Doa3MotionBankRead r,void*p,uint32_t va,Doa3MotionBankPlan*out)
{(void)r;(void)p;(void)va;out->count=bank_owned?0:3;return bank_valid;}
#define doa3_kernel_layout_attest transport_attest
#define doa3_motion_bank_plan transport_bank
#define RUN_STATE_INTERNAL_ERROR 7
#define error_report(fmt,reason) ((void)(fmt),(void)(reason))
#define info_report(...) ((void)0)
static void vm_stop(int reason){assert(reason==7);stopped=true;}
static void globals(void)
{
    for(unsigned i=0;i<4;i++) {
        uint32_t low=0x81000000+i*0x400000,first=(low-0x80000000)>>12;
        stl_le_p(ram+0x488a28+i*4,0x86000000+i*0x200000);
        stl_le_p(ram+0x4889b8+i*28,low);stl_le_p(ram+0x4889bc+i*28,low+0x200000);
        stl_le_p(ram+0x4889c0+i*28,low+0x218000);
        for(unsigned k=0;k<0x298;k++)stl_le_p(ram+0x03ff0000+(first+k)*4,
            (first+k)*4096+0x63+(k==0x297?0x200:0));
    }
}
static unsigned metadata_calls;static bool metadata_ok=true;
static bool doa3_retain_owner_ready(CPUState*c,uint32_t physical,uint32_t bytes)
{(void)c;assert(physical==0x06000000&&bytes==DOA3_RETAIN_BYTES);metadata_calls++;return metadata_ok;}
static bool doa3_motion_entry_publish(CPUState*c,uint32_t va)
{(void)c;assert(va==0x86000000);published++;if(publisher){bank_owned=true;globals();}return publisher;}
/* Generation transport is covered by the actual handoff protocol/provider
 * fixtures; this adapter keeps the original motion lifecycle scope explicit. */
void xemu_doa3_retire_cancel(void) {}
#include "patches/doa3/xemu-doa3-motion-runtime.inc"
static bool motion_enter(CPUState*c,uint32_t pc)
{if(!setjmp(escaped)){xemu_doa3_motion_entry(c,pc);return false;}return true;}
static void reset_test(CPUState*c)
{
    setup(c);load_xbe(NULL);memset(&motion_runtime,0,sizeof(motion_runtime));
    c->env.cr[0]|=0x10001;ready=owned=publisher=bank_valid=true;stopped=false;published=0;
    bank_owned=false;actual=(Doa3UpperLayout){0};watch=0;metadata_calls=0;metadata_ok=true;
    for(unsigned i=1;i<16;i++)stl_le_p(ram+0xf000+(512+i)*4,i*0x400000+0x83);
    writes=0;
}
static void enabled(CPUState*c)
{
    reset_test(c);assert(xemu_doa3_motion_begin_reset(0,0));
    xemu_doa3_motion_configure(true,0x08000000,true);
    assert(xemu_doa3_motion_requested()&&xemu_doa3_motion_pending());
    xemu_doa3_motion_boot_finished(true);assert(xemu_doa3_motion_pending());
}
static void allocated(CPUState*c)
{
    assert(motion_enter(c,0x1651a5)&&!stopped);
    assert(xemu_doa3_motion_native_pending());
    assert(ldl_le_p(ram+c->env.regs[R_ESP]+4)==DOA3_RETAIN_BYTES);
    c->env.regs[R_ESP]+=24;c->env.regs[R_EAX]=0x86000000;
    actual.motion_physical=0x06000000;actual.motion_bytes=DOA3_RETAIN_BYTES;
    assert(motion_enter(c,0x1651a5)&&!stopped);
    assert(xemu_doa3_motion_pending()&&watch==0x81d31);
    assert(!xemu_doa3_motion_native_pending()); /* FastIO may now run at1651A5 */
    assert(!motion_enter(c,0x81d31)&&!stopped&&!xemu_doa3_motion_pending());
}
int main(void)
{
    ram=malloc(0x08000000);assert(ram);CPUState c;Doa3MotionState state;
    reset_test(&c);assert(xemu_doa3_motion_state(&state)&&!state.flags);
    enabled(&c);CPUX86State initial=c.env;uint8_t stack[24];memcpy(stack,ram+initial.regs[R_ESP]-24,24);
    allocated(&c);
    assert(!memcmp(c.env.regs,initial.regs,sizeof(initial.regs)));
    assert(!memcmp(c.env.fpbytes,initial.fpbytes,sizeof(initial.fpbytes))&&c.env.eflags==initial.eflags);
    assert(!memcmp(stack,ram+initial.regs[R_ESP]-24,24));
    assert(xemu_doa3_motion_state(&state)&&state.flags==7&&state.motion_physical==0x06000000);
    assert(state.version==DOA3_RETAIN_STATE_VERSION&&state.motion_bytes==DOA3_RETAIN_BYTES&&metadata_calls==1);
    uint32_t physical,bytes;assert(xemu_doa3_motion_owner(&physical,&bytes)&&physical==0x06000000&&bytes==DOA3_RETAIN_BYTES);
    Doa3MotionState old=state;old.version=1;old.motion_bytes=DOA3_MOTION_BYTES;
    actual.motion_bytes=DOA3_MOTION_BYTES;assert(xemu_doa3_motion_restore(&old));
    assert(!xemu_doa3_motion_restore_retained(&old));assert(metadata_calls==1);
    assert(xemu_doa3_motion_state(&old)&&old.version==1&&old.motion_bytes==DOA3_MOTION_BYTES);
    assert(xemu_doa3_motion_owner(&physical,&bytes)&&bytes==DOA3_MOTION_BYTES);
    actual.motion_bytes=DOA3_RETAIN_BYTES;
    assert(!xemu_doa3_motion_restore(&state));assert(xemu_doa3_motion_restore_retained(&state));
    stl_le_p(ram+0x488a2c,0x86000000);assert(!xemu_doa3_motion_restore_retained(&state));globals();
    bank_valid=false;assert(!xemu_doa3_motion_restore_retained(&state));bank_valid=true;
    Doa3MotionState bad=state;bad.flags|=16;assert(!xemu_doa3_motion_restore_retained(&bad));
    bad=state;bad.motion_physical+=4096;assert(!xemu_doa3_motion_restore_retained(&bad));
    reservation.physical=0x04012000;actual.cache_physical=reservation.physical;
    assert(xemu_doa3_motion_state(&state)&&state.flags==15);
    assert(!xemu_doa3_motion_restore(&state));assert(xemu_doa3_motion_restore_retained(&state));
    reservation.physical=0; /* unused cache allocation has no active view */
    assert(xemu_doa3_motion_state(&state)&&state.flags==15&&state.cache_physical==0x04012000);
    uint8_t sample[4];stl_le_p(ram+0x1dc6c,0x76543210);
    c.env.cr[3]=0; /* reset CPU cannot invalidate fixed retirement proof */
    assert(motion_retired_read(NULL,0x8001dc6c,sample,4)&&ldl_le_p(sample)==0x76543210);
    assert(!motion_retired_read(NULL,0x488a28,sample,4));
    assert(!motion_retired_read(NULL,0x84011fff,sample,4));
    Doa3UpperLayout retiring;
    assert(xemu_doa3_motion_begin_reset(0,0));
    assert(xemu_doa3_motion_retiring_layout(&retiring)&&retiring.cache_physical==0x04012000&&retiring.motion_physical==0x06000000);
    assert(!xemu_doa3_motion_state(&state));
    xemu_doa3_expansion_reset();actual=(Doa3UpperLayout){0};bank_owned=false;c.env.cr[3]=0xf000;
    xemu_doa3_motion_boot_finished(true);assert(!xemu_doa3_motion_retiring_layout(&retiring));
    allocated(&c);
    assert(xemu_doa3_motion_unload(0,0)&&!xemu_doa3_motion_pending());
    assert(xemu_doa3_motion_state(&state)&&!state.flags);
    assert(xemu_doa3_motion_retiring_layout(&retiring)&&retiring.motion_physical==0x06000000);
    assert(xemu_doa3_motion_begin_reset(0,0));
    assert(xemu_doa3_motion_retiring_layout(&retiring)&&retiring.motion_physical==0x06000000);
    xemu_doa3_motion_configure(false,0x08000000,false);assert(!xemu_doa3_motion_pending());
    assert(xemu_doa3_motion_restore_legacy());xemu_doa3_motion_configure(true,0x08000000,true);
    xemu_doa3_motion_boot_finished(false);assert(!xemu_doa3_motion_pending());
    assert(xemu_doa3_motion_state(&state)&&!state.flags);
    /* Reset/unload discard the guest graph, unlike saving. Constructor
     * completion is not required once exact upper ownership is established. */
    for(unsigned unload=0;unload<2;unload++) {
        enabled(&c);assert(motion_enter(&c,0x1651a5));
        c.env.regs[R_ESP]+=24;c.env.regs[R_EAX]=0x86000000;
        actual=(Doa3UpperLayout){0,0x06000000,DOA3_RETAIN_BYTES};
        assert(motion_enter(&c,0x1651a5)&&!stopped&&motion_runtime.constructor);
        assert(!xemu_doa3_motion_state(&state)&&!xemu_doa3_motion_native_pending());
        stl_le_p(ram+0x488a30,0); /* incomplete lower constructor, irrelevant to retirement */
        owned=false;
        assert(!xemu_doa3_motion_begin_reset(0,0)&&motion_runtime.constructor&&motion_runtime.physical);
        owned=true;
        assert(unload?xemu_doa3_motion_unload(0,0):xemu_doa3_motion_begin_reset(0,0));
        assert(!motion_runtime.constructor&&!motion_runtime.physical);
        assert(xemu_doa3_motion_retiring_layout(&retiring)&&retiring.motion_physical==0x06000000&&retiring.motion_bytes==DOA3_RETAIN_BYTES);
        if(unload)assert(!xemu_doa3_motion_pending());
    }
    enabled(&c);assert(motion_enter(&c,0x1651a5)&&xemu_doa3_motion_native_pending());
    assert(!xemu_doa3_motion_begin_reset(0,0)&&!xemu_doa3_motion_unload(0,0));
    assert(xemu_doa3_motion_native_pending()); /* native Ex still incomplete */
    /* An old v3 layout stays8M with retention inactive until the next reset. */
    enabled(&c);allocated(&c);assert(xemu_doa3_motion_state(&state));
    Doa3MotionState old_reset=state;old_reset.version=1;old_reset.motion_bytes=DOA3_MOTION_BYTES;
    actual.motion_bytes=DOA3_MOTION_BYTES;assert(xemu_doa3_motion_restore(&old_reset));
    assert(xemu_doa3_motion_begin_reset(0,0));
    assert(xemu_doa3_motion_retiring_layout(&retiring)&&retiring.motion_bytes==DOA3_MOTION_BYTES);
    xemu_doa3_expansion_reset();actual=(Doa3UpperLayout){0};bank_owned=false;
    xemu_doa3_motion_configure(true,0x08000000,true);xemu_doa3_motion_boot_finished(true);allocated(&c);
    assert(xemu_doa3_motion_state(&state)&&state.version==2&&state.motion_bytes==DOA3_RETAIN_BYTES);
    enabled(&c);assert(motion_enter(&c,0x1651a5));
    c.env.regs[R_ESP]+=24;c.env.regs[R_EAX]=0x86000000;
    actual=(Doa3UpperLayout){0,0x06000000,DOA3_RETAIN_BYTES};metadata_ok=false;
    assert(motion_enter(&c,0x1651a5)&&stopped&&metadata_calls==1&&!published);
    for(unsigned fault=0;fault<7;fault++) {
        enabled(&c);
        if(fault==0)ready=false;
        if(fault==1)owned=false;
        if(fault==2)c.env.cr[4]|=32;
        if(fault==3)c.env.regs[R_ESP]=0xf000+24;
        if(fault==4)c.env.regs[R_ESP]=0x1651a5+24;
        if(fault==5)c.env.hflags&=~HF_SS32_MASK;
        if(fault==6)ram[0x1651a5]^=1;
        assert(motion_enter(&c,0x1651a5)&&stopped&&!writes&&!published);
    }
    enabled(&c);assert(motion_enter(&c,0x1651a5));
    c.env.regs[R_ESP]+=24;c.env.regs[R_EAX]=0;assert(motion_enter(&c,0x1651a5)&&!stopped);
    assert(!xemu_doa3_motion_pending()&&xemu_doa3_motion_state(&state)&&state.flags==1);
    free(ram);puts("PASS motion runtime transport:lifecycle,MMfailure,nativezero,firstconfigure,constructor/savegate,legacy,mixedroles,reset/unload,7 no-write admissions");return 0;
}
