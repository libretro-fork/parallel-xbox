/* SPDX-License-Identifier: GPL-2.0-or-later */
int dspdiff_main(int argc, char **argv);
#define main dspdiff_main
#include "dspdiff.c"
#undef main
#include "hw/xbox/mcpx/apu/apu_regs.h"
#include "hw/xbox/mcpx/apu/dsp/dsp_dma_regs.h"
#undef DPRINTF
#define DPRINTF(...) ((void)0)
#define TARGET_PAGE_SIZE 4096
#define GET_MASK(value, mask) ((value) & (mask))
#define APU_REG_SET_MASK(state, reg, mask, value) \
    ((state)->regs[reg] = ((state)->regs[reg] & ~(mask)) | ((value) & (mask)))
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
static uint8_t ram[0x10000], gold[0x10000];
static unsigned checks, cases, dirty, read_guards, write_guards, p_writes;
#define FIFO_CHECK(x)                                                    \
    do {                                                                 \
        if (!(x)) {                                                      \
            fprintf(stderr, "FIFO backend line %u: %s\n", __LINE__, #x); \
            exit(1);                                                     \
        }                                                                \
        checks++;                                                        \
    } while (0)
static bool ownership_is_worker, ownership_gp_dma_guard;
static int address_space_memory;
static uint32_t apu_reg_r(MCPXAPUState *s, unsigned addr)
{
    FIFO_CHECK(s == &d && addr < 0x8000);
    return s->regs[addr];
}
static uint32_t ldl_le_p(const void *p)
{
    const uint8_t *b = p;
    return (uint32_t)b[0] | (uint32_t)b[1] << 8 | (uint32_t)b[2] << 16 |
           (uint32_t)b[3] << 24;
}
static uint32_t ldl_le_phys(void *space, hwaddr addr)
{
    FIFO_CHECK(space == &address_space_memory && addr + 4 <= sizeof(ram));
    return ldl_le_p(ram + addr);
}
static uint64_t memory_region_size(void *p)
{
    FIFO_CHECK(p == ram);
    return sizeof(ram);
}
static uint64_t memory_region_get_ram_addr(void *p)
{
    FIFO_CHECK(p == ram);
    return 0x100000;
}
static void memory_region_set_stream_dirty(void *p, hwaddr addr, size_t bytes)
{
    FIFO_CHECK(p == ram && addr + bytes <= sizeof(ram));
    dirty++;
}
static void lr_dsp_ownership_ram(hwaddr addr, size_t bytes)
{
    FIFO_CHECK(addr >= 0x100000 && addr + bytes <= 0x100000 + sizeof(ram));
    write_guards++;
}
static void lr_dsp_ownership_read(hwaddr addr, size_t bytes)
{
    FIFO_CHECK(addr >= 0x100000 && addr + bytes <= 0x100000 + sizeof(ram));
    read_guards++;
}
/* PRODUCTION FIFO */
static dsp_dma_mem_write_func backend_write;
static void tracked_write(void *opaque, int space, uint32_t addr,
                          uint32_t value)
{
    if (space == DSP_SPACE_P)
        p_writes++;
    backend_write(opaque, space, addr, value);
}
int main(void)
{
    static const unsigned formats[] = { 0, 1, 2, 3, 6 };
    for (unsigned jit = 0; jit < 2; jit++)
        for (unsigned ep = 0; ep < 2; ep++)
            for (unsigned index = 0; index < 2; index++)
                for (unsigned f = 0; f < 5; f++)
                    for (unsigned worker = 0; worker < 2; worker++)
                        for (unsigned wrap = 0; wrap < 2; wrap++) {
                            Machine *m = machine_new(jit);
                            dsp_core_t *c = m->dsp->backend;
                            m->dsp->is_gp = m->dsp->core.is_gp = c->is_gp = !ep;
                            memset(c->xram, 0, sizeof(c->xram));
                            memset(c->yram, 0, sizeof(c->yram));
                            memset(c->pram, 0, sizeof(c->pram));
                            c->pram[0] = 0x200013;
                            c->pram[4] = 0x08f484;
                            c->pram[5] = 1;
                            m->dsp->ops->invalidate_opcache(m->dsp);
                            c->pc = 0;
                            c->registers[DSP_REG_A1] = 0x123456;
                            FIFO_CHECK(!run_frame(m, 10000, false));
                            FIFO_CHECK(c->registers[DSP_REG_A1] == 0);
                            memset(&d, 0, sizeof(d));
                            for (unsigned i = 0; i < sizeof(ram); i++)
                                ram[i] = (i * 13 + 0x37) & 255;
                            const uint32_t pages[] = { 0x9000, 0,      0x5000,
                                                       0,      0xb000, 0 };
                            memcpy(ram + 0x1000, pages, sizeof(pages));
                            d.ram = d.ram_ptr = ram;
                            d.monitor.point = MCPX_APU_DEBUG_MON_AC97;
                            d.regs[NV_PAPU_GPFADDR] = d.regs[NV_PAPU_EPFADDR] =
                                0x1000;
                            d.regs[NV_PAPU_GPFMAXSGE] =
                                d.regs[NV_PAPU_EPFMAXSGE] = 2;
                            unsigned block =
                                (ep ? NV_PAPU_EPIFBASE0 : NV_PAPU_GPIFBASE0) +
                                index * 0x10;
                            unsigned start = wrap ? 0x1ffd : 0x0ffd;
                            d.regs[block] = 0x1080;
                            d.regs[block + 4] = 0x2080;
                            d.regs[block + 8] = 0xcd000000 | start;
                            unsigned format = formats[f],
                                     width = format == 0 ? 1 :
                                             format == 1 ? 2 :
                                                           4,
                                     count = format == 3 ? 2 : 4;
                            unsigned bytes = width * count;
                            for (unsigned i = 0; i < bytes; i++) {
                                uint8_t value =
                                    format == 0 ? 0x80 :
                                    ((format == 2 || format == 6) &&
                                     i % 4 == (format == 2 ? 0 : 3)) ?
                                                  0xa5 :
                                                  0;
                                ram[i < 3 ? (wrap ? 0x5ffd : 0x9ffd) + i :
                                            0x5000 + i - 3] = value;
                            }
                            memcpy(gold, ram, sizeof(ram));
                            DSPDMAState *dma = &m->dsp->dma;
                            dma->rw_opaque = &d;
                            dma->fifo_walk = ep ? ep_fifo_walk : gp_fifo_walk;
                            dma->fifo_valid =
                                ep ? ep_fifo_valid : gp_fifo_valid;
                            backend_write = dma->mem_write;
                            dma->mem_write = tracked_write;
                            ownership_is_worker = worker;
                            ownership_gp_dma_guard = true;
                            dirty = read_guards = write_guards = p_writes = 0;
                            uint32_t node[] = { NODE_POINTER_EOL,
                                                (format << 10) | (index << 5) |
                                                    (1 << 14),
                                                count,
                                                0x2800,
                                                0,
                                                0,
                                                31 };
                            memcpy(c->xram + 0x100, node, sizeof(node));
                            dsp_dma_write(dma, DMA_NEXT_BLOCK, 0x100);
                            dsp_dma_write(dma, DMA_CONTROL, 1);
                            FIFO_CHECK(dma->eol && !dma->error &&
                                       dma->next_block == NODE_POINTER_EOL &&
                                       p_writes == 4);
                            FIFO_CHECK(
                                d.regs[block + 8] ==
                                (0xcd000000u |
                                 (wrap ? 0x1000 + bytes - 3 : start + bytes)));
                            FIFO_CHECK(!dirty && !write_guards &&
                                       read_guards == (worker ? 0u : 2u));
                            FIFO_CHECK(!memcmp(ram, gold, sizeof(ram)));
                            for (unsigned i = 0; i < 4; i++)
                                FIFO_CHECK(c->pram[i] == 0);
                            c->pc = 0;
                            c->registers[DSP_REG_A1] = 0x123456;
                            FIFO_CHECK(!run_frame(m, 10000, false));
                            FIFO_CHECK(c->registers[DSP_REG_A1] == 0x123456);
                            m->dsp->ops->finalize(m->dsp);
                            free(m->dsp);
                            free(m);
                            cases++;
                        }
    printf("DSP FIFO backends: %u GP/EP input-format/native/worker cases, "
           "cached-P replacement and %u checks PASS\n",
           cases, checks);
    return 0;
}
