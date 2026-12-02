/* SPDX-License-Identifier: GPL-2.0-or-later */
int dspdiff_main(int argc, char **argv);
#define main dspdiff_main
#include "dspdiff.c"
#undef main
#include "hw/xbox/mcpx/apu/dsp/dsp_dma_regs.h"
#include "qemu/bswap.h"
enum MemoryForm {
    MAP_INDIRECT_Y_LOAD,
    MAP_ABSOLUTE_Y_LOAD,
    MAP_LONG_XY_LOAD,
    MAP_ABSOLUTE_Y_STORE,
    MAP_LONG_XY_STORE,
    MAP_CLASS_II_Y_STORE,
    MAP_CLASS_I_Y_LOAD,
    MAP_VSL_XY_STORE,
    MAP_Y_BIT_SET,
    MAP_DUAL_INDIRECT_XY_LOAD,
    MAP_INDIRECT_X_LOAD,
    MAP_ABSOLUTE_X_LOAD,
    MAP_ABSOLUTE_X_STORE,
    MAP_FORM_COUNT,
};
static unsigned checks, programs, case_jit, case_gp, case_kind, case_addr;
#define MAP_CHECK(x)                                                           \
    do {                                                                       \
        if (!(x)) {                                                            \
            fprintf(stderr, "Core map line %u jit%u gp%u kind%u addr%x: %s\n", \
                    __LINE__, case_jit, case_gp, case_kind, case_addr, #x);    \
            exit(1);                                                           \
        }                                                                      \
        checks++;                                                              \
    } while (0)
static void dispose(Machine *m)
{
    m->dsp->ops->finalize(m->dsp);
    free(m->dsp);
    free(m);
}
static void identity(Machine *m, bool gp)
{
    dsp_core_t *c = m->dsp->backend;
    /* machine_new constructs a GP. Check that constructor identity before
     * deliberately changing roles for the EP half of the same corpus. */
    MAP_CHECK(m->dsp->is_gp && m->dsp->core.is_gp && c->is_gp);
    m->dsp->is_gp = m->dsp->core.is_gp = c->is_gp = gp;
}
static uint32_t known_rom(unsigned addr)
{
    static const uint32_t words[] = { 0x005501, 0x002a80, 0, 1,
                                      2,        4,        0, 0x800000 };
    if (addr >= 0xf10 && addr < 0xf18)
        return words[addr - 0xf10];
    if (addr == 0x800)
        return 0x80b652;
    if (addr == 0xfff)
        return 0;
    abort();
}
static uint32_t expected_y(bool gp, uint32_t addr)
{
    if (addr < (gp ? 0x800u : 0x100u))
        return 0x123456;
    if (!gp && addr >= 0x800 && addr < 0x1000)
        return known_rom(addr);
    return 0;
}
static uint32_t expected_x(bool gp, uint32_t addr)
{
    if (addr < 0xc00)
        return 0x123456;
    return gp && ((addr >= 0xc00 && addr < 0x1000) ||
                  (addr >= 0x1400 && addr < 0x1800)) ?
               0x345678 :
               0;
}
static void instruction_case(unsigned jit, bool gp, unsigned kind,
                             uint32_t addr)
{
    Machine *m = machine_new(jit);
    identity(m, gp);
    dsp_core_t *c = m->dsp->backend;
    case_jit = jit;
    case_gp = gp;
    case_kind = kind;
    case_addr = addr;
    for (unsigned i = 0; i < DSP_XRAM_SIZE; i++)
        c->xram[i] = 0x123456;
    for (unsigned i = 0; i < DSP_YRAM_SIZE; i++)
        c->yram[i] = 0x123456;
    for (unsigned i = 0; i < DSP_MIXBUFFER_SIZE; i++)
        c->mixbuffer[i] = 0x345678;
    uint32_t code[16];
    unsigned used = 0;
    if (kind == MAP_INDIRECT_Y_LOAD) {
        uint32_t p[] = { 0x64f400, addr, 0x4fe400 };
        memcpy(code, p, sizeof(p));
        used = 3;
    } else if (kind == MAP_ABSOLUTE_Y_LOAD) {
        code[used++] = 0x4ff000;
        code[used++] = addr;
    } else if (kind == MAP_LONG_XY_LOAD) {
        code[used++] = 0x42f000;
        code[used++] = addr;
    } else if (kind == MAP_ABSOLUTE_Y_STORE) {
        code[used++] = 0x4c7000;
        code[used++] = addr;
        c->registers[DSP_REG_X0] = 0xabcdef;
    } else if (kind == MAP_LONG_XY_STORE) {
        code[used++] = 0x427000;
        code[used++] = addr;
        c->registers[DSP_REG_X0] = 0x654321;
        c->registers[DSP_REG_X1] = 0xabcdef;
    } else if (kind == MAP_CLASS_II_Y_STORE) {
        code[used++] = 0x08b000;
        code[used++] = addr;
        c->registers[DSP_REG_A1] = 0x234567;
    } else if (kind == MAP_CLASS_I_Y_LOAD) {
        code[used++] = 0x10f000;
        code[used++] = addr;
    } else if (kind == MAP_VSL_XY_STORE) {
        code[used++] = 0x0af0c0;
        code[used++] = addr;
        c->registers[DSP_REG_A1] = 0x234567;
        c->registers[DSP_REG_A0] = 0x654321;
    } else if (kind == MAP_Y_BIT_SET) {
        code[used++] = 0x0a7060;
        code[used++] = addr;
    } else if (kind == MAP_DUAL_INDIRECT_XY_LOAD) {
        code[used++] = 0xc08000;
        c->registers[DSP_REG_R0] = c->registers[DSP_REG_R4] = addr;
    } else if (kind == MAP_INDIRECT_X_LOAD) {
        code[used++] = 0x45e400;
        c->registers[DSP_REG_R4] = addr;
    } else if (kind == MAP_ABSOLUTE_X_LOAD) {
        code[used++] = 0x45f000;
        code[used++] = addr;
    } else {
        code[used++] = 0x447000;
        code[used++] = addr;
        c->registers[DSP_REG_X0] = 0xabcdef;
    }
    code[used++] = 0x08f484;
    code[used++] = 1;
    memcpy(c->pram, code, used * 4);
    c->pc = 0;
    c->is_idle = false;
    dspjit_test_reset_entry_count();
    dspjit_test_reset_fallback_count();
    m->dsp->ops->run(m->dsp, 10000);
    MAP_CHECK(c->is_idle);
    if (jit) {
        MAP_CHECK(dspjit_test_entry_count() > 0);
        MAP_CHECK(!dspjit_test_fallback_count());
    }
    uint32_t y = expected_y(gp, addr);
    if (kind <= MAP_ABSOLUTE_Y_LOAD)
        MAP_CHECK(c->registers[DSP_REG_Y1] == y);
    else if (kind == MAP_LONG_XY_LOAD) {
        MAP_CHECK(c->registers[DSP_REG_X0] == y);
        MAP_CHECK(c->registers[DSP_REG_X1] == expected_x(gp, addr));
    } else if (kind == MAP_CLASS_I_Y_LOAD ||
               kind == MAP_DUAL_INDIRECT_XY_LOAD) {
        MAP_CHECK(c->registers[DSP_REG_Y0] == y);
        if (kind == MAP_DUAL_INDIRECT_XY_LOAD)
            MAP_CHECK(c->registers[DSP_REG_X0] == expected_x(gp, addr));
    } else if (kind == MAP_INDIRECT_X_LOAD || kind == MAP_ABSOLUTE_X_LOAD) {
        if (c->registers[DSP_REG_X1] != expected_x(gp, addr))
            fprintf(stderr,
                    "X case jit=%u gp=%u kind=%u addr=%x got=%x expected=%x\n",
                    jit, gp, kind, addr, c->registers[DSP_REG_X1],
                    expected_x(gp, addr));
        MAP_CHECK(c->registers[DSP_REG_X1] == expected_x(gp, addr));
    } else if (kind == MAP_ABSOLUTE_X_STORE) {
        MAP_CHECK(dsp56k_read_memory(c, DSP_SPACE_X, addr) ==
                  (gp || addr < 0xc00 ? 0xabcdef : 0));
        if (!gp && addr >= 0xc00 && addr < 0x1000)
            MAP_CHECK(c->mixbuffer[addr - 0xc00] == 0x345678);
        if (!gp && addr >= 0x1400 && addr < 0x1800)
            MAP_CHECK(c->mixbuffer[addr - 0x1400] == 0x345678);
    } else {
        uint32_t val = kind == MAP_ABSOLUTE_Y_STORE ? 0xabcdef :
                       kind == MAP_CLASS_II_Y_STORE ? 0x234567 :
                       kind == MAP_VSL_XY_STORE     ? 0xca8642 :
                       kind == MAP_Y_BIT_SET        ? 0x123457 :
                                                      0x654321;
        MAP_CHECK(dsp56k_read_memory(c, DSP_SPACE_Y, addr) ==
                  (addr < (gp ? 0x800u : 0x100u) ? val : y));
        MAP_CHECK(c->yram[addr < 0x800 ? addr : 0x7ff] ==
                  (addr < (gp ? 0x800u : 0x100u) ? val : 0x123456));
    }
    programs++;
    dispose(m);
}
int main(void)
{
    const uint32_t addresses[] = { 0,     0xff,  0x100, 0x7ff, 0x800,  0xbff,
                                   0xc00, 0xf10, 0xf11, 0xf12, 0xf13,  0xf14,
                                   0xf15, 0xf16, 0xf17, 0xfff, 0x1400, 0x17ff };
    for (unsigned jit = 0; jit < 2; jit++)
        for (unsigned gp = 0; gp < 2; gp++) {
            Machine *m = machine_new(jit);
            identity(m, gp);
            dsp_core_t *c = m->dsp->backend;
            for (unsigned i = 0; i < DSP_XRAM_SIZE; i++)
                c->xram[i] = 0x123456;
            for (unsigned i = 0; i < DSP_YRAM_SIZE; i++)
                c->yram[i] = 0x123456;
            for (unsigned i = 0; i < DSP_MIXBUFFER_SIZE; i++)
                c->mixbuffer[i] = 0x345678;
            for (unsigned i = 0; i < 0x1000; i++) {
                uint32_t v = dsp56k_read_memory(c, DSP_SPACE_Y, i);
                if (i < (gp ? 0x800u : 0x100u))
                    MAP_CHECK(v == 0x123456);
                else if (gp || i < 0x800)
                    MAP_CHECK(v == 0);
                dsp56k_write_memory(c, DSP_SPACE_Y, i, 0xabcdef);
                MAP_CHECK(dsp56k_read_memory(c, DSP_SPACE_Y, i) ==
                          (i < (gp ? 0x800u : 0x100u) ? 0xabcdef : v));
            }
            for (unsigned i = 0; i < ARRAY_SIZE(addresses); i++) {
                unsigned a = addresses[i];
                MAP_CHECK((dsp56k_memory_ptr(c, DSP_SPACE_Y, a, 1, false) !=
                           NULL) == (a < (gp ? 0x800u : 0x100u)));
                MAP_CHECK(!dsp56k_memory_ptr(
                    c, DSP_SPACE_Y, (gp ? 0x800 : 0x100) - 1, 2, true));
            }
            for (unsigned a = 0xc00; a < 0x1000; a++) {
                MAP_CHECK(dsp56k_read_memory(c, DSP_SPACE_X, a) ==
                          (gp ? 0x345678 : 0));
                dsp56k_write_memory(c, DSP_SPACE_X, a, 0x654321);
                MAP_CHECK(dsp56k_read_memory(c, DSP_SPACE_X, a) ==
                          (gp ? 0x654321 : 0));
                MAP_CHECK(c->xram[a] == 0x123456);
            }
            for (unsigned a = 0x1400; a < 0x1800; a++) {
                MAP_CHECK(dsp56k_read_memory(c, DSP_SPACE_X, a) ==
                          (gp ? 0x654321 : 0));
                MAP_CHECK((dsp56k_memory_ptr(c, DSP_SPACE_X, a, 1, true) !=
                           NULL) == !!gp);
            }
            /* Actual DMA flat Y ends at07ff:2000 is a hole, not CPU Y:0800 ROM.
             */
            const uint32_t flat[] = { 0xbff,  0xc00,  0x1400, 0x18ff,
                                      0x1900, 0x1fff, 0x2000, 0x27ff };
            for (unsigned n = 0; n < ARRAY_SIZE(flat); n++)
                for (unsigned incoming = 0; incoming < 2; incoming++) {
                    unsigned a = flat[n];
                    uint32_t expected =
                        a < 0x1800 ?
                            (a < 0xc00 ? c->xram[a] :
                             gp && a >= 0xc00 && a < 0x1000 ?
                                         c->mixbuffer[a - 0xc00] :
                             gp && a >= 0x1400 ? c->mixbuffer[a - 0x1400] :
                                                 0) :
                        a < 0x2000 ? (a - 0x1800 < (gp ? 0x800u : 0x100u) ?
                                          c->yram[a - 0x1800] :
                                          0) :
                                     0;
                    uint32_t node[] = {
                        NODE_POINTER_EOL,
                        (6 << 10) | (15 << 5) |
                            (incoming ? 0 : NODE_CONTROL_DIRECTION) | (1 << 14),
                        1,
                        a,
                        0,
                        0,
                        31
                    };
                    memcpy(c->xram + 0x40, node, sizeof(node));
                    stl_le_p(m->scratch, 0xabcdef);
                    dsp_dma_write(&m->dsp->dma, DMA_NEXT_BLOCK, 0x40);
                    dsp_dma_write(&m->dsp->dma, DMA_CONTROL,
                                  DMA_CONTROL_ACTION_START);
                    MAP_CHECK(m->dsp->dma.eol);
                    if (!incoming)
                        MAP_CHECK(ldl_le_p(m->scratch) == expected);
                    MAP_CHECK(dsp56k_read_memory(c, DSP_SPACE_Y, 0xf13) ==
                              (gp ? 0 : 1));
                }
            dispose(m);
            for (unsigned i = 0; i < ARRAY_SIZE(addresses); i++)
                for (unsigned kind = 0; kind < MAP_FORM_COUNT; kind++) {
                    unsigned a = addresses[i];
                    if (!gp && a >= 0x800 && a != 0x800 && a < 0xf10)
                        continue;
                    instruction_case(jit, gp, kind, a);
                }
        }
    printf("DSP core map: %u checks, %u actual interpreter/native "
           "scalar/absolute/longXY programs PASS\n",
           checks, programs);
    return 0;
}
