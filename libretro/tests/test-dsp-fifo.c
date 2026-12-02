/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "hw/xbox/mcpx/apu/dsp/dsp.h"
#include "hw/xbox/mcpx/apu/dsp/dsp_dma_regs.h"
#include "hw/xbox/mcpx/apu/dsp/interp/dsp_cpu_regs.h"
#include "hw/xbox/mcpx/apu/apu_regs.h"
static unsigned checks, cases;
#define CHECK(x)                                                     \
    do {                                                             \
        if (!(x)) {                                                  \
            fprintf(stderr, "DSP FIFO line %u: %s\n", __LINE__, #x); \
            exit(1);                                                 \
        }                                                            \
        checks++;                                                    \
    } while (0)
#define assert(x) CHECK(x)
#define MIN(a, b) ((a) < (b) ? (a) : (b))
#define DPRINTF(...) ((void)0)
#define TARGET_PAGE_SIZE 4096
#define INTERRUPT_START_FRAME (1 << 1)
#define INTERRUPT_DMA_EOL (1 << 7)
typedef uint64_t hwaddr;
enum {
    MCPX_APU_DEBUG_MON_AC97,
    MCPX_APU_DEBUG_MON_VP,
    MCPX_APU_DEBUG_MON_GP,
    MCPX_APU_DEBUG_MON_EP,
    MCPX_APU_DEBUG_MON_GP_OR_EP
};
typedef struct {
    uint8_t *ram_ptr;
    void *ram;
    uint32_t regs[0x8000];
    struct {
        unsigned point;
    } monitor;
    struct {
        int16_t ep_spare[256][2];
        unsigned ep_monitor_drops;
    } dsp_state;
    struct {
        DSPState *dsp;
    } gp, ep;
} MCPXAPUState;
/* These FIFO vectors select the AC97 monitor and must bypass the EP sink. */
static int16_t *mcpx_apu_monitor_begin_ahead(size_t frames)
{
    (void)frames;
    abort();
}
static void mcpx_apu_monitor_end_stream(int16_t *samples, size_t frames)
{
    (void)samples;
    (void)frames;
    abort();
}
static MCPXAPUState d;
static DSPState core;
static uint8_t ram[0x10000], gold[0x10000];
static uint32_t memory[3][0x1800], expected[3][0x1800];
static unsigned reads, writes, register_reads, dirty, read_guards, write_guards,
    preflights;
static bool ownership_is_worker, ownership_gp_dma_guard;
static int address_space_memory;
#define GET_MASK(value, mask) ((value) & (mask))
#define APU_REG_SET_MASK(state, reg, mask, value) \
    ((state)->regs[reg] = ((state)->regs[reg] & ~(mask)) | ((value) & (mask)))
static uint32_t apu_reg_r(MCPXAPUState *s, unsigned addr)
{
    CHECK(s == &d && addr < 0x8000);
    register_reads++;
    return s->regs[addr];
}
static uint32_t ldl_le_p(const void *p)
{
    uint32_t v;
    memcpy(&v, p, 4);
    return v;
}
static uint32_t ldl_le_phys(void *space, hwaddr addr)
{
    CHECK(space == &address_space_memory && addr + 4 <= sizeof(ram));
    return ldl_le_p(ram + addr);
}
static uint64_t memory_region_size(void *p)
{
    CHECK(p == ram);
    return sizeof(ram);
}
static uint64_t memory_region_get_ram_addr(void *p)
{
    CHECK(p == ram);
    return 0x100000;
}
static void memory_region_set_stream_dirty(void *p, hwaddr addr, size_t bytes)
{
    CHECK(p == ram && addr + bytes <= sizeof(ram));
    dirty++;
}
static void lr_dsp_ownership_ram(hwaddr addr, size_t bytes)
{
    CHECK(addr >= 0x100000 && addr + bytes <= 0x100000 + sizeof(ram));
    write_guards++;
}
static void lr_dsp_ownership_read(hwaddr addr, size_t bytes)
{
    CHECK(addr >= 0x100000 && addr + bytes <= 0x100000 + sizeof(ram));
    read_guards++;
}
static uint32_t read_word(void *opaque, int space, uint32_t addr)
{
    CHECK(opaque == &core && space >= 0 && space < 3 && addr < 0x1800);
    reads++;
    return memory[space][addr];
}
static void write_word(void *opaque, int space, uint32_t addr, uint32_t value)
{
    CHECK(opaque == &core && space >= 0 && space < 3 && addr < 0x1800);
    writes++;
    memory[space][addr] = value;
}
uint32_t dsp_get_cycle_count(DSPState *s)
{
    return s->core.cycle_count;
}
void dsp_set_halt_requested(DSPState *s, bool halted)
{
    (void)s;
    (void)halted;
}
/* PRODUCTION DMA */
/* PRODUCTION FIFO */
/* PRODUCTION PERIPHERALS */
static bool checked_valid(void *opaque, unsigned index, size_t len, bool dir)
{
    preflights++;
    return core.dma.fifo_walk == ep_fifo_walk ?
               ep_fifo_valid(opaque, index, len, dir) :
               gp_fifo_valid(opaque, index, len, dir);
}
static unsigned block(bool ep, unsigned index, bool output)
{
    return (ep ? (output ? 0x4024 : 0x4064) : (output ? 0x3024 : 0x3064)) +
           index * 16;
}
static unsigned physical(unsigned pos)
{
    const unsigned pages[] = { 0x9000, 0x5000, 0xb000 };
    CHECK(pos / 4096 < 3);
    return pages[pos / 4096] + pos % 4096;
}
static void init(bool ep)
{
    memset(&d, 0, sizeof(d));
    memset(&core, 0, sizeof(core));
    memset(memory, 0, sizeof(memory));
    for (unsigned i = 0; i < sizeof(ram); i++)
        ram[i] = (i * 13 + 0x37) & 255;
    const uint32_t pages[] = { 0x9000, 0, 0x5000, 0, 0xb000, 0 };
    memcpy(ram + 0x1000, pages, sizeof(pages));
    d.ram = d.ram_ptr = ram;
    d.gp.dsp = d.ep.dsp = &core;
    d.monitor.point = MCPX_APU_DEBUG_MON_AC97;
    d.regs[NV_PAPU_GPFADDR] = d.regs[NV_PAPU_EPFADDR] = 0x1000;
    d.regs[NV_PAPU_GPFMAXSGE] = d.regs[NV_PAPU_EPFMAXSGE] = 2;
    core.dma = (DSPDMAState){ .mem_opaque = &core,
                              .mem_read = read_word,
                              .mem_write = write_word,
                              .rw_opaque = &d,
                              .fifo_walk = ep ? ep_fifo_walk : gp_fifo_walk,
                              .fifo_valid = checked_valid };
    ownership_gp_dma_guard = true;
    ownership_is_worker = false;
    reads = writes = register_reads = dirty = read_guards = write_guards =
        preflights = 0;
}
static void node(unsigned at, unsigned next, unsigned index, bool output,
                 unsigned count)
{
    const uint32_t words[] = {
        next,  (6 << 10) | (index << 5) | 16 | (output ? 2 : 0) | (1 << 14),
        count, 0x100,
        7,     0,
        31
    };
    memcpy(memory[0] + at, words, sizeof(words));
}
static void start(unsigned at)
{
    write_peripheral(&core, 0xffffd4, at);
    write_peripheral(&core, 0xffffd6, 1);
}
static void valid_vectors(void)
{
    static const struct {
        unsigned raw_base, raw_end, cur, base, end, count, max_sge;
    } vectors[] = {
        { 0x180, 0x380, 0xf9, 0x100, 0x300, 4, 2 },
        { 0x180, 0x380, 0x2f9, 0x100, 0x300, 4, 2 },
        { 0x80, 0x280, 0x1fd, 0, 0x200, 2, 2 },
        { 0x1080, 0x2080, 0xffd, 0x1000, 0x2000, 4, 2 },
        { 0x1080, 0x2080, 0x1ffd, 0x1000, 0x2000, 4, 2 },
        { 0, 0x180, 0xfc, 0, 0x100, 2, 2 },
        { 0x280, 0x380, 0x2ff, 0x200, 0x300, 1, 2 },
        { 0x80, 0x180, 0xfd, 0, 0x100, 132, 2 },
        /* Do not clamp a valid initial page into an unpopulated BASE page. */
        { 0x1080, 0x2080, 0xfd, 0x1000, 0x2000, 1, 0 },
    };
    for (unsigned ep = 0; ep < 2; ep++)
        for (unsigned output = 0; output < 2; output++)
            for (unsigned index = 0; index < (output ? 4 : 2); index++)
                for (unsigned worker = 0; worker < 2; worker++)
                    for (unsigned v = 0; v < sizeof(vectors) / sizeof(*vectors);
                         v++) {
                        init(ep);
                        ownership_is_worker = worker;
                        d.regs[NV_PAPU_GPFMAXSGE] = d.regs[NV_PAPU_EPFMAXSGE] =
                            vectors[v].max_sge;
                        unsigned r = block(ep, index, output);
                        d.regs[r] = 0xa5000000 | vectors[v].raw_base;
                        d.regs[r + 4] = 0xb6000000 | vectors[v].raw_end;
                        d.regs[r + 8] = 0xcd000000 | vectors[v].cur;
                        node(16, NODE_POINTER_EOL, index, output,
                             vectors[v].count);
                        for (unsigned i = 0; i < 4; i++)
                            memory[0][0x100 + i] = 0x123456 + i * 0x10307;
                        memcpy(expected, memory, sizeof(memory));
                        memcpy(gold, ram, sizeof(ram));
                        unsigned cursor = vectors[v].cur;
                        for (unsigned i = 0; i < vectors[v].count; i++) {
                            uint32_t value = memory[0][0x100 + i], input = 0;
                            for (unsigned b = 0; b < 4; b++) {
                                unsigned p = physical(cursor);
                                if (output)
                                    gold[p] = (value >> (8 * b)) & 255;
                                else
                                    input |= (uint32_t)ram[p] << (8 * b);
                                if (++cursor == vectors[v].end)
                                    cursor = vectors[v].base;
                            }
                            if (!output)
                                expected[0][0x100 + i] = input & 0xffffff;
                        }
                        start(16);
                        CHECK(core.dma.eol && !core.dma.error &&
                              core.dma.next_block == NODE_POINTER_EOL);
                        CHECK(preflights == 1 &&
                              d.regs[r + 8] == (0xcd000000 | cursor));
                        CHECK(!memcmp(ram, gold, sizeof(ram)) &&
                              !memcmp(memory, expected, sizeof(memory)));
                        CHECK(output ? (dirty > 0 && !read_guards) :
                                       (!dirty && !write_guards));
                        CHECK(worker ? (!read_guards && !write_guards) :
                                       (output ? write_guards > 0 :
                                                 read_guards > 0));
                        cases++;
                    }
}
static void blocked_nodes(void)
{
    static const struct {
        unsigned base, end, cur;
    } bad[] = {
        { 0, 0, 0 },
        { 0x100, 0x180, 0 },
        { 0x200, 0x100, 0 },
        { 0x100, 0x300, 0x300 },
        { 0x100, 0x300, 0x301 },
        { 0x80, 0x80, 0 },
        { 0x180, 0x380, 0x310 },
    };
    for (unsigned ep = 0; ep < 2; ep++)
        for (unsigned output = 0; output < 2; output++)
            for (unsigned b = 0; b < sizeof(bad) / sizeof(*bad); b++) {
                init(ep);
                unsigned r = block(ep, 0, output);
                d.regs[r] = bad[b].base;
                d.regs[r + 4] = bad[b].end;
                d.regs[r + 8] = bad[b].cur;
                node(16, NODE_POINTER_EOL, 0, output, 4);
                memcpy(expected, memory, sizeof(memory));
                memcpy(gold, ram, sizeof(ram));
                start(16);
                CHECK(core.dma.control == DMA_CONTROL_RUNNING &&
                      core.dma.next_block == 16 && !core.dma.eol);
                for (unsigned poll = 0; poll < 5; poll++)
                    CHECK(read_peripheral(&core, 0xffffc5) == 0);
                CHECK(preflights == 6 && !writes && !dirty && !read_guards &&
                      !write_guards);
                CHECK(!memcmp(ram, gold, sizeof(ram)) &&
                      !memcmp(memory, expected, sizeof(memory)));
                CHECK(!core.dma.dma_read_count && !core.dma.error &&
                      !core.dma.eol_held);
                write_peripheral(&core, 0xffffd6, 2);
                unsigned previous = preflights;
                CHECK(read_peripheral(&core, 0xffffc5) == 0 &&
                      preflights == previous && !core.dma.control);
                d.regs[r] = 0x80;
                d.regs[r + 4] = 0x280;
                d.regs[r + 8] = 0x1fd;
                write_peripheral(&core, 0xffffd6, 1);
                CHECK(core.dma.eol && core.dma.next_block == NODE_POINTER_EOL);
                cases++;
            }
    /* Unsupported input indices fail before reading any nonexistent FIFO regs.
     */
    for (unsigned ep = 0; ep < 2; ep++)
        for (unsigned index = 2; index < 4; index++) {
            init(ep);
            node(16, NODE_POINTER_EOL, index, false, 1);
            start(16);
            CHECK(core.dma.next_block == 16 && core.dma.control == 16 &&
                  !core.dma.eol && !writes && !register_reads);
            cases++;
        }
}
static void empty_nodes(void)
{
    for (unsigned ep = 0; ep < 2; ep++)
        for (unsigned output = 0; output < 2; output++)
            for (unsigned index = 0; index < 4; index++) {
                init(ep);
                node(16, NODE_POINTER_EOL, index, output, 0);
                start(16);
                CHECK(core.dma.eol && core.dma.next_block == NODE_POINTER_EOL &&
                      !preflights && !register_reads);
                CHECK(writes == 1 && memory[0][20] == 7 && !dirty);
                cases++;
            }
}
static void chain_resume(void)
{
    for (unsigned ep = 0; ep < 2; ep++)
        for (unsigned output = 0; output < 2; output++)
            for (unsigned prior_eol = 0; prior_eol < 2; prior_eol++)
                for (unsigned stop = 0; stop < 2; stop++) {
                    init(ep);
                    unsigned r0 = block(ep, 0, output),
                             r1 = block(ep, 1, output);
                    d.regs[r0] = 0x80;
                    d.regs[r0 + 4] = 0x280;
                    d.regs[r0 + 8] = 0x1fd;
                    node(16, 0xab0020, 0, output, 1);
                    node(32, NODE_POINTER_EOL, 1, output, 1);
                    memory[0][35] = 0x101;
                    memory[0][0x100] = 0x123456;
                    memory[0][0x101] = 0x654321;
                    core.dma.eol = prior_eol;
                    core.dma.start_block = 16;
                    core.dma.configuration = 0x123;
                    start(16);
                    CHECK(d.regs[r0 + 8] == 1 && !d.regs[r1 + 8] &&
                          preflights == 2);
                    CHECK(core.dma.next_block == 0xab0020 &&
                          core.dma.control == 16 &&
                          core.dma.eol == !!prior_eol);
                    unsigned completed_writes = writes, completed_dirty = dirty;
                    memcpy(expected, memory, sizeof(memory));
                    memcpy(gold, ram, sizeof(ram));
                    /* Restore only the existing saved metadata; callback owners
                     * stay live. Full QEMU stream/firmware recovery is separate
                     * qualification. */
                    DSPDMAState saved = core.dma;
                    core.dma.configuration = core.dma.control =
                        core.dma.start_block = core.dma.next_block = 0;
                    core.dma.error = core.dma.eol = core.dma.eol_held = false;
                    core.dma.dma_read_count = 9;
                    core.dma.configuration = saved.configuration;
                    core.dma.control = saved.control;
                    core.dma.start_block = saved.start_block;
                    core.dma.next_block = saved.next_block;
                    core.dma.error = saved.error;
                    core.dma.eol = saved.eol;
                    core.dma.eol_held = saved.eol_held;
                    core.dma.dma_read_count = saved.dma_read_count;
                    CHECK(core.dma.fifo_valid == checked_valid &&
                          core.dma.rw_opaque == &d);
                    for (unsigned poll = 0; poll < 3; poll++) {
                        CHECK(read_peripheral(&core, 0xffffc5) ==
                              (prior_eol ? 0x80 : 0));
                        CHECK(core.dma.control == 16 &&
                              core.dma.next_block == 0xab0020 &&
                              !core.dma.dma_read_count);
                    }
                    CHECK(preflights == 5 && writes == completed_writes &&
                          dirty == completed_dirty);
                    CHECK(!memcmp(ram, gold, sizeof(ram)) &&
                          !memcmp(memory, expected, sizeof(memory)));
                    write_peripheral(&core, 0xffffc5, 0x80);
                    CHECK(!core.dma.eol);
                    if (stop) {
                        write_peripheral(&core, 0xffffd6, 2);
                        CHECK(!core.dma.control &&
                              core.dma.next_block == 0xab0020);
                        CHECK(read_peripheral(&core, 0xffffc5) == 0 &&
                              preflights == 5);
                    }
                    d.regs[r1] = 0x180;
                    d.regs[r1 + 4] = 0x380;
                    d.regs[r1 + 8] = 0x2fd;
                    if (stop)
                        write_peripheral(&core, 0xffffd6, 1);
                    CHECK(read_peripheral(&core, 0xffffc5) == 0x80 &&
                          !core.dma.control);
                    CHECK(preflights == 6 &&
                          core.dma.next_block == NODE_POINTER_EOL &&
                          d.regs[r0 + 8] == 1 && d.regs[r1 + 8] == 0x101);
                    CHECK(writes == completed_writes + (output ? 1 : 2));
                    unsigned settled_writes = writes, settled_dirty = dirty;
                    for (unsigned poll = 0; poll < 3; poll++)
                        CHECK(read_peripheral(&core, 0xffffc5) == 0x80);
                    CHECK(preflights == 6 && writes == settled_writes &&
                          dirty == settled_dirty);
                    cases++;
                }
}
int main(void)
{
    valid_vectors();
    blocked_nodes();
    empty_nodes();
    chain_resume();
    printf("DSP FIFO: %u valid/below-base/wrap/preflight/stop/empty cases, %u "
           "checks PASS\n",
           cases, checks);
    return 0;
}
