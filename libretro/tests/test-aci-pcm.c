/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <retro_atomic.h>
#include "hw/xbox/mcpx/aci-gain.h"
#include "hw/xbox/mcpx/apu/apu_debug.h"
#define NUM_SAMPLES_PER_FRAME 32
#define SCALE_MS 1000000LL
#define NANOSECONDS_PER_SECOND 1000000000LL
#define QEMU_CLOCK_VIRTUAL 0
#define MEMTXATTRS_UNSPECIFIED 0
#define MEMTX_OK 0
#define HOST_BIG_ENDIAN 0
#define MIN(a, b) ((a) < (b) ? (a) : (b))
#define MAX(a, b) ((a) > (b) ? (a) : (b))
#define CHECK(x)                                  \
    do {                                          \
        if (!(x)) {                               \
            fprintf(stderr, "ACI PCM: %s\n", #x); \
            exit(1);                              \
        }                                         \
    } while (0)
typedef struct {
    bool engine;
} DSPState;
typedef struct {
    struct {
        int point;
    } monitor;
    struct {
        DSPState *dsp;
        bool realtime;
    } gp, ep;
} MCPXAPUState;
typedef int Error;
static void error_setg(Error **e, const char *t)
{
    (void)e;
    (void)t;
    abort();
}
static void mcpx_apu_dsp_post_silence(MCPXAPUState *);
static unsigned fences;
static int16_t *old_lend;
static void lr_dsp_ownership_quiesce(void);
static void dsp_set_engine(DSPState *d, bool engine)
{
    d->engine = engine;
}
static struct {
    struct {
        bool use_dsp, use_dsp_jit;
    } audio;
} g_config;
/* MONITOR */
static void mcpx_apu_dsp_post_silence(MCPXAPUState *d)
{
    (void)d;
    mcpx_apu_monitor_push_silence();
}
static void lr_dsp_ownership_quiesce(void)
{
    if (old_lend) {
        mcpx_apu_monitor_end_stream(old_lend, 256);
        old_lend = NULL;
    }
    fences++;
}
/* SELECTION */
/* CONSTANTS */
/* REGISTERS */
/* PACING */
typedef struct {
    bool irq;
    bool se_running;
} PCIDevice;
typedef struct {
    bool armed;
    int64_t deadline;
} QEMUTimer;
typedef struct {
    int unused;
} MemoryRegion;
typedef struct {
    uint8_t data[1 << 20];
    unsigned descriptors, payloads;
    bool error;
} AddressSpace;
/* TYPES */
static int64_t now;
static void timer_del(QEMUTimer *t)
{
    t->armed = false;
}
static void timer_mod(QEMUTimer *t, int64_t n)
{
    t->armed = true;
    t->deadline = n;
}
static int64_t qemu_clock_get_ns(int c)
{
    (void)c;
    return now;
}
static void pci_irq_assert(PCIDevice *d)
{
    d->irq = true;
}
static void pci_irq_deassert(PCIDevice *d)
{
    d->irq = false;
}
static uint32_t ldl_le_p(const void *p)
{
    const uint8_t *b = p;
    return b[0] | (uint32_t)b[1] << 8 | (uint32_t)b[2] << 16 |
           (uint32_t)b[3] << 24;
}
static int dma_memory_read(AddressSpace *as, uint32_t addr, void *out,
                           unsigned size, int attrs)
{
    (void)attrs;
    CHECK(addr <= sizeof(as->data) && size <= sizeof(as->data) - addr);
    if (addr < 0x2000) {
        CHECK(size == 8);
        as->descriptors++;
    } else {
        const void *final = NULL;
        CHECK(retro_spsc_write_begin(&apu_queue, (void **)&final) >= size);
        /* A split frame uses only its two-byte carry outside the queue.
         * Its next DMA starts after the carried left word in the final lend. */
        if (addr == 0x21004 && size == 2) {
            CHECK(out != final);
        } else if (addr == 0x22000) {
            CHECK(out == (int16_t *)final + 1);
        } else {
            CHECK(out == final);
        }
        as->payloads++;
        if (as->error)
            return 1;
    }
    memcpy(out, as->data + addr, size);
    return MEMTX_OK;
}
#define MCPX_ACI_DEVICE(p) ((MCPXACIState *)(p))
static bool mcpx_apu_sound_engine_active(PCIDevice *apu)
{
    return apu->se_running;
}
static void aci_service_po(MCPXACIState *s, int64_t deadline_ns);
static void aci_service_so(MCPXACIState *s, int64_t deadline_ns);
typedef void Object;
typedef enum { RESET_TYPE_COLD } ResetType;
/* PRODUCTION */
static AddressSpace memory;
static void put32(unsigned addr, uint32_t value)
{
    for (unsigned i = 0; i < 4; i++)
        memory.data[addr + i] = value >> (8 * i);
}
static int16_t sample(unsigned frame, unsigned channel)
{
    uint16_t left = (frame % 2400 * 73 + 1234) & 65535;
    return (int16_t)(channel ? left ^ 65535 : left);
}
static void setup(MCPXACIState *s, QEMUTimer *po, QEMUTimer *so, unsigned rate)
{
    memset(s, 0, sizeof(*s));
    memset(&memory, 0, sizeof(memory));
    memset(po, 0, sizeof(*po));
    memset(so, 0, sizeof(*so));
    s->as = &memory;
    s->po_timer = po;
    s->so_timer = so;
    now = 0;
    reset_bus_masters(s);
    po_open(s, rate);
    for (unsigned i = 0; i < 2400; i++)
        put32(0x10000 + i * 4,
              (uint16_t)sample(i, 0) | (uint32_t)(uint16_t)sample(i, 1) << 16);
    for (unsigned index = 0; index < 2; index++) {
        unsigned base = index ? 0x1800 : 0x1000;
        for (unsigned i = 0; i < 32; i++) {
            put32(base + i * 8, index ? 0x20000 : 0x10000);
            put32(base + i * 8 + 4, BD_IOC | 4800);
        }
        unsigned bm = index ? SO_INDEX : PO_INDEX;
        nabm_writel(s, bm * 16, base);
        nabm_writeb(s, bm * 16 + 5, 31);
        nabm_writeb(s, bm * 16 + 11, CR_RPBM);
    }
}
static void drain(void)
{
    const int16_t *p;
    size_t n = libretro_audio_read_begin(&p);
    libretro_audio_read_end(n);
}
static void select_source(MCPXAPUState *d, MCPXAudioSource aci)
{
    MCPXAudioSource previous = mcpx_apu_monitor_aci_active();
    libretro_audio_request_aci(aci);
    unsigned before = fences;
    mcpx_apu_update_dsp_preference(d);
    CHECK(previous == aci || fences > before);
    CHECK(mcpx_apu_monitor_aci_active() == aci);
    CHECK(d->monitor.point == (aci ? MCPX_APU_DEBUG_MON_AC97 :
                               g_config.audio.use_dsp ?
                                     MCPX_APU_DEBUG_MON_GP_OR_EP :
                                     MCPX_APU_DEBUG_MON_VP));
}
static void ownership_tests(MCPXAPUState *d)
{
    g_config.audio.use_dsp = g_config.audio.use_dsp_jit = true;
    libretro_audio_request_aci(false);
    mcpx_apu_update_dsp_preference(d);
    drain();
    old_lend = mcpx_apu_monitor_begin_ahead(256);
    CHECK(old_lend);
    for (unsigned i = 0; i < 512; i++)
        old_lend[i] = 12345;
    libretro_audio_request_aci(true);
    CHECK(!mcpx_apu_monitor_aci_active() && old_lend);
    mcpx_apu_update_dsp_preference(d);
    CHECK(!old_lend && mcpx_apu_monitor_aci_active());
    const int16_t *fresh;
    CHECK(libretro_audio_read_begin(&fresh) == 64);
    for (unsigned i = 0; i < 128; i++)
        CHECK(!fresh[i]);
    drain();
    CHECK(!mcpx_apu_monitor_begin(32) && !mcpx_apu_monitor_begin_ahead(256));
    mcpx_apu_monitor_push_silence();
    int64_t mix[32][2] = { { 0 } };
    mcpx_apu_monitor_push_mix(mix, 32);
    const int16_t *p;
    CHECK(!libretro_audio_read_begin(&p));
    select_source(d, false);
    drain();
    CHECK(mcpx_apu_monitor_begin(32));
    mcpx_apu_monitor_push_silence();
    CHECK(libretro_audio_read_begin(&p) == 32);
    drain();
    puts("ACI_PCM_OWNERSHIP_PASS fenced source handoff, old lend retirement, "
         "APU/EP/silence exclusion");
}
static void payload_and_clock_tests(MCPXAPUState *d)
{
    MCPXACIState s;
    QEMUTimer po, so;
    select_source(d, true);
    setup(&s, &po, &so, 48000);
    uint64_t consumed = 0;
    for (unsigned frame = 1; frame <= 60; frame++) {
        int64_t target = (int64_t)frame * 1001 * NANOSECONDS_PER_SECOND / 60000;
        while (po.deadline <= target) {
            now = po.deadline;
            po_tick(&s);
            so_tick(&s);
        }
        size_t want =
            (uint64_t)frame * 4004 / 5 - (uint64_t)(frame - 1) * 4004 / 5;
        const int16_t *p;
        CHECK(libretro_audio_read_begin(&p) >= want);
        for (unsigned i = 0; i < want; i++, consumed++)
            for (unsigned ch = 0; ch < 2; ch++) {
                int16_t expected =
                    consumed < 64 ? 0 : sample(consumed - 64, ch);
                CHECK(p[i * 2 + ch] == expected);
            }
        libretro_audio_read_end(want);
        CHECK(!apu_ahead);
    }
    CHECK(memory.payloads > 100 && memory.descriptors > 20);
    CHECK(s.bm_regs[PO_INDEX].civ == s.bm_regs[SO_INDEX].civ);
    CHECK(s.bm_regs[PO_INDEX].picb == s.bm_regs[SO_INDEX].picb);
    /* Queue snapshots retain PCM exactly without adding an engine-frame credit.
     */
    static int16_t saved[16384 * 2];
    uint32_t ahead;
    size_t n = mcpx_apu_monitor_save(saved, 16384, &ahead);
    CHECK(n > 0 && !ahead);
    drain();
    mcpx_apu_monitor_restore(saved, n, ahead);
    const int16_t *p;
    CHECK(libretro_audio_read_begin(&p) == n && !memcmp(p, saved, n * 4));
    puts("ACI_PCM_VALUES_PASS 48048 frontend frames, descriptor crossings, "
         "queue wrap and exact snapshot");
}
static void short_ring_payload_tests(MCPXAPUState *d)
{
    MCPXACIState s;
    QEMUTimer po, so;
    select_source(d, MCPX_AUDIO_AC97_PCM);
    for (unsigned length = 1; length <= 3; length++) {
        drain();
        setup(&s, &po, &so, 48000);
        nabm_writeb(&s, PO_LVI, length - 1);
        /* An ordinary automatic walk must never reach the descriptor beyond
         * LVI, even when it has a valid length and inaccessible payload. */
        put32(0x1000 + length * 8, 0xfffff000);
        uint64_t consumed = 0;
        for (unsigned tick = 1; tick <= 24; tick++) {
            now = tick * 10 * SCALE_MS;
            po_tick(&s);
            const int16_t *p;
            size_t frames = libretro_audio_read_begin(&p);
            CHECK(frames == (tick == 1 ? 1024 : 480));
            for (unsigned frame = 0; frame < frames; frame++, consumed++) {
                CHECK(p[frame * 2] == sample(consumed, 0));
                CHECK(p[frame * 2 + 1] == sample(consumed, 1));
            }
            libretro_audio_read_end(frames);
            CHECK(s.bm_regs[PO_INDEX].civ < length);
            CHECK(!(s.bm_regs[PO_INDEX].sr & SR_DCH));
        }
        CHECK(consumed == 12064);
    }
    puts("ACI_RING_PCM_PASS 36192 exact stereo frames across 1/2/3-entry rings");
}

static void policy_tests(MCPXAPUState *d)
{
    MCPXACIState s;
    QEMUTimer po, so;
    select_source(d, false);
    drain();
    setup(&s, &po, &so, 48000);
    now = 10 * SCALE_MS;
    po_tick(&s);
    so_tick(&s);
    CHECK(!memory.payloads && s.bm_regs[PO_INDEX].picb == 2752);
    select_source(d, true);
    drain();
    setup(&s, &po, &so, 44100);
    now = 10 * SCALE_MS;
    po_tick(&s);
    so_tick(&s);
    CHECK(!memory.payloads);
    const int16_t *p;
    CHECK(!libretro_audio_read_begin(&p));
    setup(&s, &po, &so, 48000);
    int16_t *full = mcpx_apu_monitor_aci_begin(16384);
    CHECK(full);
    memset(full, 0, 65536);
    mcpx_apu_monitor_aci_end(full, 16384);
    now = 10 * SCALE_MS;
    po_tick(&s);
    CHECK(!memory.payloads && s.bm_regs[PO_INDEX].picb == 2752);
    drain();
    now = 20 * SCALE_MS;
    po_tick(&s);
    CHECK(memory.payloads && libretro_audio_read_begin(&p) == 480 &&
          p[0] == sample(1024, 0));
    drain();
    setup(&s, &po, &so, 48000);
    memory.error = true;
    now = 10 * SCALE_MS;
    po_tick(&s);
    CHECK(libretro_audio_read_begin(&p) == 1024);
    for (unsigned i = 0; i < 2048; i++)
        CHECK(!p[i]);
    drain();
    setup(&s, &po, &so, 48000);
    libretro_audio_set_volume(0);
    now = 10 * SCALE_MS;
    po_tick(&s);
    CHECK(libretro_audio_read_begin(&p) == 1024);
    for (unsigned i = 0; i < 2048; i++)
        CHECK(!p[i]);
    drain();
    libretro_audio_set_volume(1);
    puts("ACI_PCM_POLICY_PASS default no reads, unsupported rate/SO silence, "
         "queue-full progress, DMA error and gain");
}
/* Independent floating-point oracle; no production table or gain helper. */
static int16_t analog_expected(int16_t input, uint16_t master, uint16_t pcm,
                               unsigned channel)
{
    if ((master | pcm) & 0x8000) return 0;
    unsigned shift = channel ? 0 : 8;
    unsigned steps = ((master >> shift) & 63) + ((pcm >> shift) & 31);
    long double gain = powl(10.0L, 0.075L * (8 - (int)steps));
    long double output = input * gain;
    if (output >= 32767) return 32767;
    if (output <= -32768) return -32768;
    return (int16_t)output;
}

static void analog_tests(MCPXAPUState *d)
{
    MCPXACIState s;
    QEMUTimer po, so;
    /* Both ACI producers share the final queue but never retain one another's
     * samples across a live source change. */
    select_source(d, MCPX_AUDIO_AC97_PCM);
    for (unsigned source = MCPX_AUDIO_AC97_ANALOG;
         source >= MCPX_AUDIO_AC97_PCM; source--) {
        drain();
        int16_t *old = mcpx_apu_monitor_aci_begin(32);
        CHECK(old);
        for (unsigned i = 0; i < 64; i++) old[i] = 12345;
        mcpx_apu_monitor_aci_end(old, 32);
        select_source(d, source);
        const int16_t *fresh;
        CHECK(libretro_audio_read_begin(&fresh) == 64);
        for (unsigned i = 0; i < 128; i++) CHECK(!fresh[i]);
    }
    const uint16_t controls[][2] = {
        { 0, 0x0808 },      { 0, 0 },           { 0x0207, 0x0913 },
        { 0x3f3f, 0x1f1f }, { 0x8000, 0x0808 }, { 0, 0x8808 },
        { 0x0001, 0x0708 }, { 0x0100, 0x0807 },
    };
    for (unsigned source = MCPX_AUDIO_AC97_PCM;
         source <= MCPX_AUDIO_AC97_ANALOG; source++) {
        select_source(d, source);
        for (unsigned vector = 0; vector < sizeof(controls) / sizeof(*controls);
             vector++) {
            drain();
            setup(&s, &po, &so, 48000);
            nam_writew(&s, AC97_Master_Volume_Mute, controls[vector][0]);
            nam_writew(&s, AC97_PCM_Out_Volume_Mute, controls[vector][1]);
            uint16_t master = mixer_load(&s, AC97_Master_Volume_Mute);
            uint16_t pcm = mixer_load(&s, AC97_PCM_Out_Volume_Mute);
            CHECK(master == controls[vector][0] && pcm == controls[vector][1]);
            now = 10 * SCALE_MS;
            po_tick(&s);
            const int16_t *p;
            CHECK(libretro_audio_read_begin(&p) == 1024);
            for (unsigned i = 0; i < 1024; i++) {
                for (unsigned ch = 0; ch < 2; ch++) {
                    if (source == MCPX_AUDIO_AC97_ANALOG) {
                        CHECK(p[i * 2 + ch] ==
                              analog_expected(sample(i, ch), master, pcm, ch));
                    } else {
                        CHECK(p[i * 2 + ch] == sample(i, ch));
                    }
                }
            }
        }
    }
    mixer_reset(&s);
    CHECK(mixer_load(&s, AC97_Master_Volume_Mute) == 0x8000);
    CHECK(mixer_load(&s, AC97_PCM_Out_Volume_Mute) == 0x8808);
    nam_writew(&s, AC97_Master_Volume_Mute, 0xffff);
    nam_writew(&s, AC97_PCM_Out_Volume_Mute, 0xffff);
    CHECK(mixer_load(&s, AC97_Master_Volume_Mute) == 0xbf3f);
    CHECK(mixer_load(&s, AC97_PCM_Out_Volume_Mute) == 0x9f1f);
    puts("ACI_ANALOG_VALUES_PASS actual codec writes/reset, asymmetric gains, "
         "clipping, mute and raw compatibility");
}

static void split_frame_test(MCPXAPUState *d)
{
    MCPXACIState s;
    QEMUTimer po, so;
    select_source(d, MCPX_AUDIO_AC97_PCM);
    drain();
    setup(&s, &po, &so, 48000);
    put32(0x1000, 0x21000);
    put32(0x1004, BD_IOC | 3);
    put32(0x1008, 0x22000);
    put32(0x100c, BD_IOC | 5);
    for (unsigned i = 0; i < 8; i++) {
        unsigned addr = i < 3 ? 0x21000 + 2 * i : 0x22000 + 2 * (i - 3);
        memory.data[addr] = 0x60 + i;
        memory.data[addr + 1] = 0xab;
    }
    AC97BusMasterRegs *r = &s.bm_regs[PO_INDEX];
    r->bd_valid = 0;
    transfer_po(&s, 6);
    CHECK(r->civ == 1 && r->picb == 5 && s.po_left_pending);
    CHECK(s.po_left_word == 0xab62);
    transfer_po(&s, 10);
    CHECK(!s.po_left_pending);
    const int16_t *out;
    CHECK(libretro_audio_read_begin(&out) == 4);
    for (unsigned i = 0; i < 8; i++)
        CHECK((uint16_t)out[i] == 0xab60 + i);
    drain();
    puts("ACI partial stereo frame survived noncontiguous 3/5-word descriptors");
}

static void machine_reset_test(void)
{
    MCPXACIState s;
    QEMUTimer po, so;
    setup(&s, &po, &so, 44100);
    CHECK(po.armed && so.armed);
    nam_writew(&s, AC97_Master_Volume_Mute, 0x0202);
    s.glob_cnt = 1;
    s.cas = 1;
    s.po_left_word = 0x1234;
    s.po_left_pending = s.po_left_loaded = true;
    s.bm_regs[PO_INDEX].cr |= CR_IOCE;
    update_sr(&s, &s.bm_regs[PO_INDEX], SR_BCIS);
    CHECK(s.dev.irq);

    mcpx_aci_reset_hold(&s, RESET_TYPE_COLD);
    CHECK(!po.armed && !so.armed && !s.po_active && !s.so_active);
    CHECK(!s.dev.irq && !s.glob_sta && !s.glob_cnt && !s.cas);
    CHECK(!s.po_left_word && !s.po_left_pending && !s.po_left_loaded);
    CHECK(s.po_freq == 48000 && mixer_load(&s, AC97_Master_Volume_Mute) == 0x8000);
    const unsigned banks[] = { PI_INDEX, PO_INDEX, MC_INDEX, SO_INDEX };
    for (unsigned i = 0; i < sizeof(banks) / sizeof(banks[0]); ++i) {
        AC97BusMasterRegs *stream = &s.bm_regs[banks[i]];
        CHECK(stream->sr == SR_DCH && !stream->cr && !stream->bd_valid);
        CHECK(!stream->bdbar && !stream->picb && !stream->lvi && !stream->civ);
    }
    puts("ACI machine reset stopped both clocks and restored codec and DMA state");
}

int main(void)
{
    MCPXAPUState d = { 0 };
    DSPState gp = { 0 }, ep = { 0 };
    d.gp.dsp = &gp;
    d.ep.dsp = &ep;
    Error *e = NULL;
    mcpx_apu_monitor_init(&d, &e);
    CHECK(!e);
    ownership_tests(&d);
    payload_and_clock_tests(&d);
    short_ring_payload_tests(&d);
    policy_tests(&d);
    analog_tests(&d);
    split_frame_test(&d);
    machine_reset_test();
    mcpx_apu_monitor_finalize(&d);
    CHECK(!mcpx_apu_monitor_aci_active());
    return 0;
}
