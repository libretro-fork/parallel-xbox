/*
 * Real guest qualification of independent PCM/S/PDIF payload sources and clocks.
 * Runs after flash.asm setup, stops the APU monitor producer, unmutes PCM,
 * starts both ACI playback engines and samples their positions a guest-second
 * apart. Current default monitors remain silent: this does not add a sink.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
typedef unsigned char u8;
typedef unsigned short u16;
typedef unsigned int u32;

#define ACI_STATUS   0x00300008u
#define ACI_DELTA    0x0030000Cu
#define ACI_SR       0x00300010u
#define ACI_START    0x00300014u
#define SO_DELTA     0x00300018u
#define SO_SR_VALUE  0x0030001Cu
#define PCM_HASH     0x00300020u
#define CARRIER_HASH 0x00300024u
#define RATE_VALUE   0x00300028u
#define SO_START     0x0030002Cu

#define BDL          0x00400000u   /* 32 descriptors, 8 bytes each */
#define SO_BDL       0x00401000u
#define SO_BUF       0x00420000u
#ifndef PO_RATE
#define PO_RATE      48000u
#endif
#define PCM_BUF      0x00410000u   /* one buffer, shared by all of them */
#define BUF_SAMPLES  4800u         /* 16-bit samples: 2400 stereo frames */

#define PCI_ADDR     0xCF8
#define PCI_DATA     0xCFC
#define ACI_DEV      6             /* 0:6.0, mcpx-aci */
#define ACI_BAR      0xFEC00000u   /* BAR 2: mixer at 0, bus master at 0x100 */

#define NABM         (ACI_BAR + 0x100)
#define PO_BDBAR     0x10
#define PO_CIV       0x14
#define PO_LVI       0x15
#define PO_SR        0x16
#define PO_PICB      0x18
#define PO_CR        0x1B

#define SO_INDEX     0x70u
#define CR_RPBM      1u
#define SR_DCH       1u
#define SR_BCIS      8u
#define BD_IOC       (1u << 31)

static inline void outl(u16 port, u32 v)
{
    __asm__ volatile("outl %0, %1" : : "a"(v), "Nd"(port));
}

static inline void wr(u32 a, u32 v)
{
    *(volatile u32 *)a = v;
}

static inline void wr8(u32 a, u8 v)
{
    *(volatile u8 *)a = v;
}

static inline u8 rd8(u32 a)
{
    return *(volatile u8 *)a;
}

static inline u16 rd16(u32 a)
{
    return *(volatile u16 *)a;
}

static inline unsigned long long rdtsc(void)
{
    u32 lo, hi;
    __asm__ volatile("rdtsc" : "=a"(lo), "=d"(hi));
    return ((unsigned long long)hi << 32) | lo;
}

/* the TSC runs at 733.33 MHz of the guest's time; between reads, a
 * register-only count the core's idle detection moves time past (pad.c) */
static void wait_until(unsigned long long t)
{
    while (rdtsc() < t) {
        u32 n = 8192;
        __asm__ volatile("1: dec %0\n\tjnz 1b" : "+r"(n));
    }
}

static void pci_cfg_wr(u32 dev, u32 reg, u32 v)
{
    outl(PCI_ADDR, 0x80000000u | (dev << 11) | (reg & 0xFC));
    outl(PCI_DATA, v);
}

static void fail(u32 step)
{
    wr(ACI_STATUS, step);
    for (;;) {
        __asm__ volatile("hlt");
    }
}

/* samples taken so far: whole buffers before the current one, and what
 * the current one has given; read twice so CIV and PICB agree */
static u32 position(u32 base)
{
    for (;;) {
        u8 civ = rd8(NABM + base + 4) & 31;
        u16 picb = rd16(NABM + base + 8);
        if ((rd8(NABM + base + 4) & 31) == civ) {
            return civ * BUF_SAMPLES + (BUF_SAMPLES - picb);
        }
    }
}

/* The host can locate each level change in the captured PCM stream without
 * assuming that guest milliseconds coincide with frontend callbacks. */
static void mixer_edge(unsigned long long start, u32 ms, u32 event,
                       u32 reg, u16 value)
{
    u32 record = 0x00310000u + event * 12;
    wait_until(start + (unsigned long long)ms * 733333);
    wr(record, position(0x10));
    *(volatile u16 *)(ACI_BAR + reg) = value;
    wr(record + 4, position(0x10));
    wr(record + 8, rd16(ACI_BAR + reg));
}

static u32 hash_words(u32 base)
{
    u32 hash = 2166136261u;
    for (u32 i = 0; i < BUF_SAMPLES * 2; i++) {
        hash ^= *(volatile u8 *)(base + i);
        hash *= 16777619u;
    }
    return hash;
}
void aci_payload_main(void)
{
    unsigned long long t0;
    u32 p0, p1, s0, s1;
    wr(ACI_STATUS, 1);
    /* Keep monitor policy unchanged while isolating the ACI producer. */
    wr(0xFE802000u, 0); /* APU SECTL: OFF -> normal monitor silence */
    pci_cfg_wr(ACI_DEV, 0x18, ACI_BAR);
    pci_cfg_wr(ACI_DEV, 0x04, 0x6);
    *(volatile u16 *)(ACI_BAR + 0x02) = 0; /* master unmute */
    *(volatile u16 *)(ACI_BAR + 0x18) = 0x0808; /* PCM unity */
    *(volatile u16 *)(ACI_BAR + 0x2a) = 1; /* variable sample rate */
    *(volatile u16 *)(ACI_BAR + 0x2c) = PO_RATE;
    wr(RATE_VALUE, rd16(ACI_BAR + 0x2c));
    if (rd16(ACI_BAR + 0x2c) != PO_RATE) fail(2);
    for (u32 i = 0; i < BUF_SAMPLES / 2; i++) {
        u32 left = (i * 73u + 1234u) & 65535u;
        wr(PCM_BUF + 4*i, left | ((left ^ 65535u) << 16));
        /* IEC61937-like non-PCM carrier, intentionally not a valid AC3 frame.
         * It must never be treated as ordinary audible signed PCM. */
        wr(SO_BUF + 4*i, i == 0 ? 0x4e1ff872u :
                         i == 1 ? 0x00100001u :
                         i == 2 ? 0x0000770bu : 0u);
    }
    wr(PCM_HASH, hash_words(PCM_BUF));
    wr(CARRIER_HASH, hash_words(SO_BUF));
    for (u32 i = 0; i < 32; i++) {
        wr(BDL + 8*i, PCM_BUF);
        wr(BDL + 8*i + 4, BD_IOC | BUF_SAMPLES);
        wr(SO_BDL + 8*i, SO_BUF);
        wr(SO_BDL + 8*i + 4, BD_IOC | BUF_SAMPLES);
    }
    wr(NABM + PO_BDBAR, BDL);
    wr8(NABM + PO_LVI, 31);
    wr(NABM + SO_INDEX, SO_BDL);
    wr8(NABM + SO_INDEX + 5, 31);
    t0 = rdtsc();
    wr8(NABM + PO_CR, CR_RPBM);
    wr8(NABM + SO_INDEX + 11, CR_RPBM);
    wait_until(t0 + 100ull * 733333);
    p0 = position(0x10); s0 = position(SO_INDEX);
    wr(ACI_START, p0); wr(SO_START, s0);
    wr(ACI_STATUS, 3); /* live streams: suitable for host save/restore */
    mixer_edge(t0, 200, 0, 0x02, 0x0400); /* left master -6 dB */
    mixer_edge(t0, 350, 1, 0x18, 0x0800); /* right PCM +12 dB */
    mixer_edge(t0, 500, 2, 0x02, 0x8400); /* master mute */
    mixer_edge(t0, 650, 3, 0x02, 0x0000); /* master unity */
    mixer_edge(t0, 800, 4, 0x18, 0x8800); /* PCM mute */
    mixer_edge(t0, 950, 5, 0x18, 0x0808); /* PCM unity */
    wait_until(t0 + 1100ull * 733333);
    p1 = position(0x10); s1 = position(SO_INDEX);
    wr(ACI_DELTA, p1-p0);
    wr(SO_DELTA, s1-s0);
    wr(ACI_SR, rd16(NABM + PO_SR));
    wr(SO_SR_VALUE, rd16(NABM + SO_INDEX + 6));
    if (p1 <= p0 || s1 <= s0) fail(4);
    if (hash_words(PCM_BUF) != *(volatile u32 *)PCM_HASH ||
        hash_words(SO_BUF) != *(volatile u32 *)CARRIER_HASH) fail(5);
    wr(ACI_STATUS, 0);
    for (;;) __asm__ volatile("hlt");
}
