/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "hw/xbox/mcpx/aci-gain.h"
#include "hw/xbox/mcpx/apu/monitor.h"
#define ARRAY_SIZE(a) (sizeof(a) / sizeof((a)[0]))
typedef uint64_t hwaddr;
#define SCALE_MS 1000000LL
#define NANOSECONDS_PER_SECOND 1000000000LL
#define QEMU_CLOCK_VIRTUAL 0
#define MEMTXATTRS_UNSPECIFIED 0
#define MEMTX_OK 0
#define HOST_BIG_ENDIAN 0
#define MIN(a,b) ((a)<(b)?(a):(b))
#define MAX(a,b) ((a)>(b)?(a):(b))
/* CONSTANTS */
/* REGISTERS */
/* PACING */
typedef struct { bool irq; unsigned irq_calls; bool se_running; } PCIDevice;
typedef struct { int64_t deadline; bool armed; } QEMUTimer;
typedef struct { unsigned unused; } MemoryRegion;
typedef struct { unsigned reads, last_address; bool invalid; uint8_t data[0x4000]; } AddressSpace;
/* TYPES */
static int64_t now;
static unsigned checks;
#define REQUIRE(x) do { if (!(x)) { fprintf(stderr, "ACI playback: line %u: %s\n", __LINE__, #x); exit(1); } checks++; } while (0)
static int64_t qemu_clock_get_ns(int clock) { (void)clock; return now; }
static void timer_del(QEMUTimer *t) { t->armed = false; }
static void timer_mod(QEMUTimer *t, int64_t deadline) { t->armed = true; t->deadline = deadline; }
static void pci_irq_assert(PCIDevice *d) { d->irq = true; d->irq_calls++; }
static void pci_irq_deassert(PCIDevice *d) { d->irq = false; d->irq_calls++; }
static uint32_t ldl_le_p(const void *pointer)
{
    const uint8_t *p = pointer;
    return p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}
static int dma_memory_read(AddressSpace *as, uint32_t address, void *out, unsigned size, int attrs)
{
    (void)attrs;
    if (as->invalid) {
        as->reads++;
        memset(out, 0xa5, size); /* Failed reads may have modified the lend. */
        return 1;
    }
    REQUIRE(size == 8 && address >= 0x1000 && address + size <= sizeof(as->data));
    as->reads++; as->last_address = address;
    memcpy(out, as->data + address, size);
    return MEMTX_OK;
}
MCPXAudioSource mcpx_apu_monitor_aci_active(void) { return MCPX_AUDIO_APU; }
int16_t *mcpx_apu_monitor_aci_begin(size_t frames) { (void)frames; abort(); }
void mcpx_apu_monitor_aci_end(int16_t *out, size_t frames) { (void)out; (void)frames; abort(); }
#define MCPX_ACI_DEVICE(p) ((MCPXACIState *)(p))
static bool mcpx_apu_sound_engine_active(PCIDevice *apu)
{
    return apu->se_running;
}
static void aci_service_po(MCPXACIState *s, int64_t deadline_ns);
static void aci_service_so(MCPXACIState *s, int64_t deadline_ns);
/* PRODUCTION */
static void put32(AddressSpace *as, unsigned address, uint32_t value)
{
    for (unsigned i=0;i<4;i++) as->data[address+i] = value >> (i*8);
}
static void init(MCPXACIState *s, AddressSpace *as, QEMUTimer *po, QEMUTimer *so, int rate)
{
    memset(s,0,sizeof(*s)); memset(as,0,sizeof(*as)); memset(po,0,sizeof(*po)); memset(so,0,sizeof(*so));
    now=0; s->as=as; s->po_timer=po; s->so_timer=so;
    reset_bus_masters(s); po_open(s,rate);
    for(unsigned stream=0;stream<2;stream++) {
        unsigned index=stream?SO_INDEX:PO_INDEX, base=stream?0x2000:0x1000;
        for(unsigned i=0;i<32;i++) {
            put32(as,base+8*i,0x800000+0x10000*stream+0x4000*i);
            put32(as,base+8*i+4,BD_IOC|4800);
        }
        nabm_writel(s,index*16,base); nabm_writeb(s,index*16+5,31);
    }
}
static void start(MCPXACIState *s, unsigned index)
{ nabm_writeb(s,index*16+11,CR_RPBM|CR_IOCE|CR_LVBIE); }
static void tick(MCPXACIState *s, unsigned ms)
{ now=(int64_t)ms*SCALE_MS; po_tick(s); so_tick(s); }
static unsigned position(MCPXACIState *s, unsigned index)
{
    AC97BusMasterRegs *r=&s->bm_regs[index];
    return r->civ*9600+(4800-r->picb)*2;
}
static void independent_clocks(void)
{
    MCPXACIState s; AddressSpace as; QEMUTimer po,so;
    init(&s,&as,&po,&so,44100); start(&s,SO_INDEX);
    REQUIRE(so.armed && !po.armed && !s.po_active && s.so_active);
    for(unsigned ms=10;ms<=100;ms+=10) tick(&s,ms);
    unsigned begin=position(&s,SO_INDEX);
    for(unsigned ms=110;ms<=1100;ms+=10) tick(&s,ms);
    REQUIRE(position(&s,SO_INDEX)-begin==192000);
    REQUIRE(s.bm_regs[PO_INDEX].picb==0 && !s.po_active);
    start(&s,PO_INDEX);
    for(unsigned ms=1110;ms<=1200;ms+=10) tick(&s,ms);
    unsigned p=position(&s,PO_INDEX),d=position(&s,SO_INDEX);
    /* Measure within the remaining original descriptors. */
    for(unsigned ms=1210;ms<=1400;ms+=10) tick(&s,ms);
    REQUIRE(position(&s,PO_INDEX)-p==35280);
    REQUIRE(position(&s,SO_INDEX)-d==38400);
    nabm_writeb(&s,PO_CR,0); REQUIRE(!po.armed && so.armed);
    unsigned old=s.bm_regs[PO_INDEX].picb;
    tick(&s,1410); REQUIRE(s.bm_regs[PO_INDEX].picb==old && s.so_active);
    po_open(&s,0); REQUIRE(!po.armed && so.armed);
    unsigned prior=position(&s,SO_INDEX); tick(&s,1420);
    REQUIRE(position(&s,SO_INDEX)>prior);
    nabm_writeb(&s,SO_CR,0); REQUIRE(!so.armed && !s.so_active);
    puts("PASS: S/PDIF-only 192000 B/s; simultaneous 44100-Hz PCM and 48000-Hz S/PDIF; independent stop");
}
static void completion_and_resume(void)
{
    MCPXACIState s; AddressSpace as; QEMUTimer po,so;
    init(&s,&as,&po,&so,48000);
    /* Odd descriptor lengths are 16-bit units, and can split a stereo frame. */
    for(unsigned i=0;i<32;i++) put32(&as,0x2000+8*i+4,BD_IOC|1);
    nabm_writeb(&s,SO_LVI,2); start(&s,SO_INDEX);
    s.so_credit=6; transfer_so(&s,6);
    AC97BusMasterRegs *r=&s.bm_regs[SO_INDEX];
    REQUIRE(r->civ==0 && r->picb==1 && r->piv==0);
    REQUIRE((r->sr&(SR_BCIS|SR_LVBCI|SR_DCH|SR_CELV))==(SR_BCIS|SR_LVBCI));
    REQUIRE(s.dev.irq && (s.glob_sta&GS_SOINT));
    REQUIRE(as.reads==4);
    nabm_writew(&s,SO_SR,SR_INT_MASK); REQUIRE(!s.dev.irq);
    nabm_writeb(&s,SO_LVI,4); s.so_credit=4; transfer_so(&s,4);
    REQUIRE(r->civ==2 && r->picb==1 && as.reads==6);
    REQUIRE(s.dev.irq);
    nabm_writeb(&s,SO_CR,CR_RR); REQUIRE(!s.so_active && !so.armed && !s.dev.irq);
    REQUIRE(r->sr==SR_DCH && r->picb==0 && r->bdbar==0);
    puts("PASS: odd descriptors, IOC/end-of-list IRQs, W1C, LVI ring continuation and reset");
}
static void ring_and_empty(void)
{
    MCPXACIState s; AddressSpace as; QEMUTimer po,so;
    init(&s,&as,&po,&so,48000); start(&s,SO_INDEX);
    AC97BusMasterRegs *r=&s.bm_regs[SO_INDEX];
    r->civ=31; r->piv=0; r->lvi=1; r->bd_valid=0;
    put32(&as,0x2000+31*8+4,BD_IOC|2); put32(&as,0x2004,BD_IOC|2); put32(&as,0x200c,BD_IOC|2);
    s.so_credit=12; transfer_so(&s,12);
    REQUIRE(r->civ==0 && r->piv==0 && r->picb==2);
    init(&s,&as,&po,&so,48000);
    for(unsigned i=0;i<32;i++) put32(&as,0x2000+8*i+4,0);
    start(&s,SO_INDEX);
    for(unsigned ms=10;ms<=400;ms+=10) {
        unsigned before=as.reads;
        tick(&s,ms);
        REQUIRE(as.reads-before<=32);
        REQUIRE(r->picb==0 && !(r->sr&SR_DCH));
    }
    REQUIRE(s.dev.irq && (r->sr&SR_LVBCI));
    REQUIRE(s.so_credit>=0 && s.so_credit<=SO_CAP_BYTES);
    puts("PASS: ring wrap and bounded zero-length descriptor handling");
}
static void writable_civ_and_short_rings(void)
{
    MCPXACIState s; AddressSpace as; QEMUTimer po,so;
    for(unsigned index=0;index<LAST_INDEX;index++) {
        if(index!=PI_INDEX && index!=PO_INDEX && index!=MC_INDEX && index!=SO_INDEX) continue;
        init(&s,&as,&po,&so,48000);
        unsigned base=index*16;
        nabm_writel(&s,base,0x2000);
        AC97BusMasterRegs *r=&s.bm_regs[index];
        for(unsigned civ=0;civ<32;civ++) {
            nabm_writeb(&s,base+4,civ+32);
            REQUIRE(r->civ==civ && !r->bd_valid);
            r->piv=(civ+7)%32; /* Old migrated PIV must not leak on MMIO. */
            REQUIRE(nabm_read(&s,base+10,1)==civ);
            REQUIRE(((nabm_read(&s,base+8,4)>>16)&255)==civ);
            start(&s,index);
            REQUIRE(r->civ==civ && r->bd_valid && r->picb==4800);
            nabm_writeb(&s,base+4,(civ+1)%32);
            REQUIRE(r->civ==(civ+1)%32 && !r->bd_valid);
            nabm_writeb(&s,base+11,0);
        }
        nabm_writew(&s,base+4,0x0201);
        REQUIRE(r->civ==1 && r->lvi==2);
        nabm_writel(&s,base+4,0x001c0100);
        REQUIRE(r->civ==0 && r->lvi==1);
    }
    for(unsigned length=1;length<=3;length++) {
        init(&s,&as,&po,&so,48000);
        nabm_writeb(&s,SO_LVI,length-1);
        for(unsigned i=0;i<32;i++) put32(&as,0x2000+8*i+4,BD_IOC|2);
        start(&s,SO_INDEX);
        s.so_credit=length*12; transfer_so(&s,length*12);
        AC97BusMasterRegs *r=&s.bm_regs[SO_INDEX];
        REQUIRE(r->civ==0 && r->piv==0 && r->picb==2);
        REQUIRE(!(r->sr&(SR_DCH|SR_CELV)) && (r->sr&SR_LVBCI));
        nabm_writeb(&s,SO_SR,SR_INT_MASK);
        s.so_credit=length*4; transfer_so(&s,length*4);
        REQUIRE(r->civ==0 && s.dev.irq);
    }
    /* Skip an empty IOC descriptor, including LVI, in the same service call;
     * LVBCI is a real interrupt source even with IOCE disabled. */
    init(&s,&as,&po,&so,48000);
    put32(&as,0x2004,0); put32(&as,0x200c,2);
    nabm_writeb(&s,SO_LVI,1); nabm_writeb(&s,SO_CIV,1);
    nabm_writeb(&s,SO_CR,CR_RPBM|CR_LVBIE);
    s.so_credit=8; transfer_so(&s,8);
    REQUIRE(s.bm_regs[SO_INDEX].civ==0 && s.dev.irq);
    REQUIRE(!(s.bm_regs[SO_INDEX].sr&SR_BCIS));
    REQUIRE(s.so_credit==0);
    init(&s,&as,&po,&so,48000);
    as.invalid=true;
    nabm_writeb(&s,SO_LVI,0);
    start(&s,SO_INDEX);
    unsigned before=as.reads;
    int64_t credit=s.so_credit;
    transfer_so(&s,SO_CAP_BYTES);
    REQUIRE(as.reads-before<=32 && s.so_credit==credit);
    REQUIRE(s.bm_regs[SO_INDEX].picb==0 && s.dev.irq);
    /* A legacy state can retain the former ICH end-of-list halt and PIV.
     * Loading itself preserves that guest-visible IRQ/prefetch state. A later
     * LVI write resumes using the hardware ring successor, not saved PIV. */
    init(&s,&as,&po,&so,48000);
    AC97BusMasterRegs *legacy=&s.bm_regs[SO_INDEX];
    legacy->civ=legacy->lvi=1; legacy->piv=2;
    legacy->cr=CR_RPBM|CR_IOCE;
    legacy->sr=SR_DCH|SR_CELV|SR_BCIS;
    legacy->bd_valid=1; legacy->picb=0;
    s.glob_sta|=GS_SOINT; s.dev.irq=true;
    unsigned irq_calls=s.dev.irq_calls;
    REQUIRE(mcpx_aci_post_load(&s,3)==0);
    REQUIRE(legacy->piv==2 && legacy->bd_valid==1 && s.dev.irq_calls==irq_calls);
    REQUIRE(nabm_read(&s,SO_PIV,1)==1);
    nabm_writeb(&s,SO_LVI,3);
    REQUIRE(legacy->civ==0 && legacy->lvi==3 && legacy->picb==4800);
    REQUIRE(legacy->sr==SR_BCIS && s.dev.irq && s.dev.irq_calls==irq_calls);
    puts("PASS: writable CIV all streams/widths, old PIV read alias, 1/2/3-entry rings and empty same-call progress");
}

static void active_clock_and_rate(void)
{
    MCPXACIState s; AddressSpace as; QEMUTimer po, so;
    PCIDevice apu = {.se_running=true};
    const unsigned rates[] = {8000, 11025, 16000, 22050, 24000, 32000, 44100, 48000};
    for (unsigned ri=0;ri<ARRAY_SIZE(rates);ri++) {
        init(&s,&as,&po,&so,rates[ri]);
        s.apu=&apu;
        start(&s,PO_INDEX); start(&s,SO_INDEX);
        REQUIRE(s.po_credit==0 && s.so_credit==0);
        for (unsigned tick=1;tick<=59;tick++) {
            int64_t deadline=(tick*INT64_C(2000000)+2)/3;
            now=deadline+10000000; /* A late host callback catches up old ticks. */
            unsigned before_po=position(&s,PO_INDEX), before_so=position(&s,SO_INDEX);
            mcpx_aci_service(&s.dev,deadline);
            REQUIRE(position(&s,PO_INDEX)==(uint64_t)deadline*rates[ri]/NANOSECONDS_PER_SECOND*4);
            REQUIRE(position(&s,SO_INDEX)==tick*128);
            REQUIRE(position(&s,PO_INDEX)-before_po<=128);
            REQUIRE(position(&s,SO_INDEX)-before_so==128);
            int64_t po_last=s.po_last_ns, so_last=s.so_last_ns;
            po_tick(&s); so_tick(&s); /* Timers survive but cannot double-clock. */
            REQUIRE(position(&s,PO_INDEX)-before_po<=128);
            REQUIRE(s.po_last_ns==po_last && s.so_last_ns==so_last);
            REQUIRE(po.armed && so.armed);
        }
        /* A restored future anchor must not be rewound by an older callback. */
        int64_t last=s.po_last_ns;
        mcpx_aci_service(&s.dev,last-1);
        REQUIRE(s.po_last_ns==last);
    }
    init(&s,&as,&po,&so,48000); s.apu=&apu;
    start(&s,PO_INDEX); start(&s,SO_INDEX);
    uint64_t numerator=0;
    unsigned rate=48000;
    int64_t previous=0;
    for (unsigned tick=1;tick<=59;tick++) {
        now=(tick*INT64_C(2000000)+2)/3;
        numerator+=(now-previous)*rate;
        mcpx_aci_service(&s.dev,now);
        REQUIRE(position(&s,PO_INDEX)==numerator/NANOSECONDS_PER_SECOND*4);
        if(tick==13 || tick==34 || tick==46) {
            now+=12345; /* A real write between frame deadlines. */
            numerator+=(now-((tick*INT64_C(2000000)+2)/3))*rate;
            rate=tick==13?8000:tick==34?44100:48000;
            po_open(&s,rate);
            REQUIRE(position(&s,PO_INDEX)==numerator/NANOSECONDS_PER_SECOND*4);
            REQUIRE(s.po_rem==(int64_t)(numerator%NANOSECONDS_PER_SECOND));
        }
        previous=now;
    }
    /* Existing fallback cap is owed once at a cadence handoff, not refilled.
     * Treat an old saved credit/remainder exactly like the live ledger. */
    apu.se_running=false;
    init(&s,&as,&po,&so,44100); s.apu=&apu;
    start(&s,PO_INDEX); start(&s,SO_INDEX);
    s.po_credit=200; s.so_credit=202;
    s.po_rem=123; s.so_rem=456;
    now=12345;
    mcpx_aci_service(&s.dev,now);
    REQUIRE(s.po_credit==0 && s.so_credit==0);
    REQUIRE(s.po_rem==(12345*INT64_C(44100)+123)%NANOSECONDS_PER_SECOND);
    REQUIRE(s.so_rem==(12345*INT64_C(48000)+456)%NANOSECONDS_PER_SECOND);
    unsigned consumed_po=position(&s,PO_INDEX), consumed_so=position(&s,SO_INDEX);
    int64_t rem_po=s.po_rem, rem_so=s.so_rem;
    apu.se_running=true;
    mcpx_aci_service(&s.dev,now);
    REQUIRE(position(&s,PO_INDEX)==consumed_po && position(&s,SO_INDEX)==consumed_so);
    REQUIRE(s.po_rem==rem_po && s.so_rem==rem_so);
    now+=1000000;
    mcpx_aci_service(&s.dev,now);
    REQUIRE(position(&s,PO_INDEX)-consumed_po==176);
    REQUIRE(position(&s,SO_INDEX)-consumed_so==192);
    apu.se_running=false;
    unsigned before=position(&s,PO_INDEX);
    po_tick(&s); REQUIRE(position(&s,PO_INDEX)==before);
    now+=1000000; po_tick(&s);
    REQUIRE(position(&s,PO_INDEX)-before==176);
    puts("PASS: active SE starts without cap, 8 rates/59 phases, fallback exclusion, live rate settlement and preserved old credit ledger");
}

static void state_and_time(void)
{
    MCPXACIState s; AddressSpace as; QEMUTimer po,so;
    init(&s,&as,&po,&so,48000); start(&s,SO_INDEX); tick(&s,10);
    int64_t credit=s.so_credit; now=5*SCALE_MS; so_tick(&s);
    REQUIRE(s.so_credit<=credit && s.so_credit>=0);
    /* Version 2 states have no S/PDIF clock state; restart from guest CR. */
    s.so_active=true; s.so_credit=-5; s.so_last_ns=INT64_MAX; s.so_rem=77;
    now=100*SCALE_MS; REQUIRE(mcpx_aci_post_load(&s,2)==0);
    REQUIRE(s.so_active && s.so_credit==SO_CAP_BYTES && s.so_last_ns==now && s.so_rem==0);
    REQUIRE(so.armed && so.deadline==now+PO_PERIOD_NS);
    s.bm_regs[SO_INDEX].cr=0; REQUIRE(mcpx_aci_post_load(&s,1)==0);
    REQUIRE(!s.so_active && !so.armed);
    /* Version 3 continuation retains partial carrier credit and remainder. */
    s.so_active=true; s.so_credit=2; s.so_last_ns=now; s.so_rem=123; timer_mod(&so,now+PO_PERIOD_NS);
    REQUIRE(mcpx_aci_post_load(&s,3)==0);
    REQUIRE(s.so_credit==2 && s.so_rem==123 && so.armed);
    /* Fractional updates may not drift or accumulate unbounded time debt. */
    s.so_credit=0; s.so_rem=0; s.so_last_ns=0;
    uint64_t consumed=0;
    for(int64_t t=1000001;t<1000000000;t+=1000001) {
        so_earn(&s,t); consumed+=so_take(&s,SO_CAP_BYTES);
        REQUIRE(s.so_credit>=0 && s.so_credit<=SO_CAP_BYTES);
    }
    so_earn(&s,1000000000); consumed+=so_take(&s,SO_CAP_BYTES);
    REQUIRE(consumed==192000);
    s.so_last_ns=0; so_earn(&s,INT64_MAX/4);
    REQUIRE(s.so_credit==SO_CAP_BYTES && s.so_rem==0);
    puts("PASS: backwards virtual time, legacy state clock initialization and version-3 clock preservation");
}
/* Literal hardware register expectations are independent of SR_VALID_MASK and
 * the production width dispatch. Byte/word BDBAR writes remain unsupported
 * and ignored, matching the donor; its dword view is tested through MMIO. */
static void register_widths(void)
{
    const unsigned banks[] = {0, 1, 2, 7};
    MCPXACIState s; AddressSpace as; QEMUTimer po, so;
    init(&s, &as, &po, &so, 48000);
    for (unsigned bank = 0; bank < ARRAY_SIZE(banks); bank++) {
        unsigned base = banks[bank] * 16;
        AC97BusMasterRegs *r = &s.bm_regs[banks[bank]];
        r->cr = 0;
        update_sr(&s, r, 0xffff);
        REQUIRE(r->sr == 0x1f);
        for (unsigned initial = 0; initial < 32; initial++) {
            for (unsigned value = 0; value < 256; value++) {
                uint16_t word = value | ((value ^ 0x5a) << 8);
                const unsigned widths[] = {1, 2, 4};
                for (unsigned wi = 0; wi < ARRAY_SIZE(widths); wi++) {
                    r->cr = 0;
                    r->civ = 9;
                    r->lvi = 13;
                    r->sr = initial;
                    if (widths[wi] == 4) {
                        /* CIV/LVI/SR combined dword: only SR's top word is W1C. */
                        nabm_write(&s, base + 4, ((uint32_t)word << 16) | 0x0d09, 4);
                    } else {
                        nabm_write(&s, base + 6, word, widths[wi]);
                    }
                    unsigned expected = initial & ~(value & 0x1c);
                    REQUIRE(r->sr == expected);
                    REQUIRE(nabm_read(&s, base + 6, 1) == expected);
                    REQUIRE(nabm_read(&s, base + 6, 2) == expected);
                    REQUIRE(nabm_read(&s, base + 4, 4) == (expected << 16 | 0x0d09));
                }
            }
        }
        for (unsigned low = 0; low < 16; low++) {
            uint32_t value = 0x12345670 | low;
            nabm_write(&s, base, value, 4);
            REQUIRE(nabm_read(&s, base, 4) == (value & 0xfffffff8u));
            uint32_t old = r->bdbar;
            for (unsigned byte = 0; byte < 4; byte++)
                nabm_write(&s, base + byte, 0xff, 1);
            nabm_write(&s, base, 0xffff, 2);
            nabm_write(&s, base + 2, 0xffff, 2);
            REQUIRE(r->bdbar == old);
        }
    }
    puts("PASS: four-bank SR byte/word/composite-dword W1C, RO/reserved bits, BDBAR alignment and ignored narrow writes");
}
static void restored_registers(void)
{
    const unsigned banks[] = {0, 1, 2, 7};
    for (unsigned version = 2; version <= 3; version++) {
        for (unsigned pending = 0; pending < 16; pending++) {
            MCPXACIState s; AddressSpace as; QEMUTimer po, so;
            init(&s, &as, &po, &so, 48000);
            s.glob_sta = GS_MD3 | GS_RCS | GS_PIINT | GS_POINT | GS_MINT | GS_SOINT;
            /* Even inconsistent legacy aggregates must not pulse the line. */
            s.dev.irq = (pending & 1) != 0;
            s.so_credit = 2; s.so_rem = 123; s.so_last_ns = 765;
            for (unsigned i = 0; i < ARRAY_SIZE(banks); i++) {
                AC97BusMasterRegs *r = &s.bm_regs[banks[i]];
                r->bdbar = 0x1007 + i * 0x100;
                r->sr = 0xffe3 | ((pending & (1u << i)) ? 8 : 0);
                r->cr = 0x10; /* IOC enable without starting the carrier. */
                r->civ = 5; r->piv = 6; r->lvi = 17; r->picb = 27;
                r->bd_valid = 1; r->bd = (BD){0x80abcd, 0x12345678};
            }
            uint32_t saved_global = s.glob_sta;
            bool saved_irq = s.dev.irq;
            unsigned irq_before = s.dev.irq_calls;
            REQUIRE(mcpx_aci_post_load(&s, version) == 0);
            REQUIRE(s.dev.irq_calls == irq_before);
            for (unsigned i = 0; i < ARRAY_SIZE(banks); i++) {
                AC97BusMasterRegs *r = &s.bm_regs[banks[i]];
                REQUIRE(r->bdbar == 0x1000 + i * 0x100);
                REQUIRE(r->sr == (3u | ((pending & (1u << i)) ? 8u : 0u)));
                REQUIRE(r->civ == 5 && r->piv == 6 && r->lvi == 17 && r->picb == 27);
                REQUIRE(r->bd_valid == 1 && r->bd.addr == 0x80abcd && r->bd.ctl_len == 0x12345678);
                REQUIRE(nabm_read(&s, banks[i] * 16, 4) == 0x1000 + i * 0x100);
                /* Future descriptor fetches use the normalized list address. */
                fetch_bd(&s, r);
                REQUIRE(as.last_address == 0x1000 + i * 0x100 + 5 * 8);
            }
            REQUIRE(s.glob_sta == saved_global);
            REQUIRE(s.dev.irq == saved_irq);
            if (version == 3)
                REQUIRE(s.so_credit == 2 && s.so_rem == 123 && s.so_last_ns == 765);
        }
    }
    /* Version 1 serializes PCI only: the running session's link is retained. */
    MCPXACIState live; AddressSpace as; QEMUTimer po, so;
    init(&live, &as, &po, &so, 48000);
    live.bm_regs[PO_INDEX].sr = 0x0b;
    live.bm_regs[PO_INDEX].cr = 0x10;
    live.glob_sta = GS_RCS | GS_POINT;
    AC97BusMasterRegs before[LAST_INDEX];
    memcpy(before, live.bm_regs, sizeof(before));
    uint32_t global_before = live.glob_sta;
    REQUIRE(mcpx_aci_post_load(&live, 1) == 0);
    REQUIRE(!memcmp(before, live.bm_regs, sizeof(before)));
    REQUIRE(live.glob_sta == global_before);
    puts("PASS: v2/v3 reserved-register normalization, prefetched descriptor preservation, future aligned fetch and saved IRQ preservation without transient publication");
}
int main(void)
{
    independent_clocks(); completion_and_resume(); ring_and_empty(); writable_civ_and_short_rings(); active_clock_and_rate(); state_and_time();
    register_widths(); restored_registers();
    printf("ACI playback: %u checks passed\n",checks); return 0;
}
