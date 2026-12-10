#define main ready_motion_caller_fixture_main
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wreturn-type"
#include "test-doa3-ready-motion.c"
#pragma GCC diagnostic pop
#undef main
#ifndef READY_MOTION_FIX_HEADER
#define READY_MOTION_FIX_HEADER "../../patches/doa3/xemu-doa3-ready-motion-fix.h"
#endif
#include READY_MOTION_FIX_HEADER
static unsigned fix_checks;
static Doa3ReadyMotionProof initial;
static Doa3ReadyMotionFixContext fix_setup(unsigned bank, unsigned cat, unsigned ch)
{
    Doa3ReadyMotionContext c = setup(bank, cat, ch);
    put(c.worker_item + 2, 0xfe, 1);
    assert(doa3_ready_motion_caller(rd, NULL, &c, &initial));
    Doa3ReadyMotionFixContext f = {0x7e030,c.sp+8,c.cr3,c.worker_item,
        initial.bank_word,c.motion_physical,c.motion_bytes,c.epoch+1,c.epoch};
    put(f.sp, 0x800bf, 4); put(f.sp+4, initial.bank_word, 4);
    put(f.sp+40, initial.keys[bank][2], 4); put(0x4a2150, 5, 4);
    return f;
}
static void fix_yes(Doa3ReadyMotionFixContext *f)
{
    Doa3ReadyMotionFixProof p;
    assert(doa3_ready_motion_fix_attest(rd,NULL,&initial,0xfe,f,&p));
    assert(p.retry_pc==0x800b3 && p.retry_sp==f->sp+8 && p.fix_sp==f->sp);
    assert(p.asset==initial.asset && p.destination==initial.destination);
    assert(p.bank==initial.bank && p.bank_word==initial.bank_word);
    assert(!memcmp(p.frame,ram+f->sp,sizeof(p.frame)));
    fix_checks++;
}
static void fix_no(Doa3ReadyMotionFixContext *f)
{
    Doa3ReadyMotionFixProof p, old;
    memset(&p,0xa5,sizeof(p));old=p;
    assert(!doa3_ready_motion_fix_attest(rd,NULL,&initial,0xfe,f,&p));
    assert(!memcmp(&p,&old,sizeof(p)));fix_checks++;
}
int main(void)
{
    ram=calloc(1,0x4000000);assert(ram);source_init();
    for(unsigned b=0;b<4;b++)for(unsigned cat=0;cat<4;cat++)for(unsigned ch=0;ch<26;ch++){
        if(!doa3_retain_profile(doa3_retain_ids[cat][ch]))continue;
        Doa3ReadyMotionFixContext f=fix_setup(b,cat,ch);fix_yes(&f);
        f.bank_word^=0x100;fix_no(&f);
    }
    Doa3ReadyMotionFixContext f=fix_setup(1,0,4);
    for(unsigned i=0;i<44;i++){
        ram[f.sp+i]^=1;fix_no(&f);ram[f.sp+i]^=1;
        fail_at=f.sp+i;fix_no(&f);fail_at=UINT32_MAX;
    }
    for(unsigned i=0;i<32;i++){
        ram[0x4a1062+i]^=1;fix_no(&f);ram[0x4a1062+i]^=1;
        fail_at=0x4a1062+i;fix_no(&f);fail_at=UINT32_MAX;
    }
    for(unsigned i=0;i<sizeof(doa3_ready_motion_call_sources)/sizeof(*doa3_ready_motion_call_sources);i++){
        uint32_t a=doa3_ready_motion_call_sources[i].address;
        unsigned n=doa3_ready_motion_call_sources[i].bytes;
        unsigned off[]={0,n/2,n-1};
        for(unsigned j=0;j<3;j++){
            ram[a+off[j]]^=1;fix_no(&f);ram[a+off[j]]^=1;
            fail_at=a+off[j];fix_no(&f);fail_at=UINT32_MAX;
        }
    }
    const uint32_t important[]={0x488a2c,0x4a10c8,0x4a2150,0x4a1048,
        0x4a0474,0x5e5c4c,0x110104c};
    for(unsigned i=0;i<sizeof(important)/sizeof(*important);i++){
        ram[important[i]]^=1;fix_no(&f);ram[important[i]]^=1;
        fail_at=important[i];fix_no(&f);fail_at=UINT32_MAX;
    }
    for(unsigned task=5;task<=14;task++){
        put(0x5e5a08+task*32,1,4);fix_no(&f);
        put(0x5e5a08+task*32,0x21,4);
    }
#define BAD(field,value) do {Doa3ReadyMotionFixContext old=f;f.field=(value);fix_no(&f);f=old;}while(0)
    BAD(pc,0x7e031);BAD(sp,f.sp+4);BAD(cr3,0xe000);BAD(worker_item,f.worker_item+8);
    BAD(epoch,0);BAD(epoch,initial.context.epoch);
    BAD(epoch,initial.context.epoch-1);BAD(request_epoch,f.request_epoch+1);
    BAD(motion_physical,f.motion_physical+4096);
    BAD(motion_bytes,0x800000);BAD(bank_word,f.bank_word^0x10000);
    initial.file_bytes++;fix_no(&f);initial.file_bytes--;
    initial.source_fnv64^=1;fix_no(&f);initial.source_fnv64^=1;
    initial.frame[0]^=1;fix_no(&f);initial.frame[0]^=1;
    initial.context.sp=UINT32_MAX-7;fix_no(&f);
    f=fix_setup(1,0,4);
    f.epoch+=10;fix_yes(&f); /* fresh FIX boundary is not the READ identity */
    /* No instruction may use READSP instead of FIXSP: overwritten outer cells
     * need the fresh native T frame, never a synthetic reader overlay. */
    put(f.sp,0x8007f,4);fix_no(&f);put(f.sp,0x800bf,4);fix_yes(&f);
    put(f.sp+40,0x100fe,4);fix_no(&f);put(f.sp+40,0xfe,4);
    f.motion_bytes=initial.context.motion_bytes=0x800000;fix_yes(&f);
    f=fix_setup(1,0,4);put(0x1101030,0x7e532,4);put(0x1101038,0x77ee9,4);
    fix_no(&f);put(0x484c9a,0,1);put(0x484d02,0,1);put(0x484c24,0,1);put(0x4705c2,255,1);
    fix_yes(&f);
    /* Loading loss can refuse accelerated copy while retaining a valid native
     * retry frame. Corruption of that live frame must still refuse retry. */
    {Doa3ReadyMotionFixProof p;
     put(0x4a0474,4,4);fix_no(&f);
     assert(doa3_ready_motion_fix_frame(rd,NULL,&initial,0xfe,&f,&p));
     assert(p.retry_pc==0x800b3&&p.retry_sp==f.sp+8);
     put(f.sp+8,initial.asset+1,4);
     assert(!doa3_ready_motion_fix_frame(rd,NULL,&initial,0xfe,&f,&p));
     put(f.sp+8,initial.asset,4);
     assert(!doa3_ready_motion_fix_frame(rd,NULL,&initial,0x100fe,&f,&p));
     fix_checks+=3;}
    free(ram);printf("MOT fix: %u exact continuation/refusal controls PASS\n",fix_checks);
}
