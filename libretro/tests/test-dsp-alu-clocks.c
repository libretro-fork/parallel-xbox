/* SPDX-License-Identifier: GPL-2.0-or-later */
#define DSP_FRAME_CONTINUATION_HELPERS_ONLY
#include "test-dsp-frame-continuation.c"
static Machine *repeat_program(bool jit, unsigned count, uint32_t opcode)
{
    Machine *m = new_device(jit, true);
    DSPState *d = m->dsp;
    dsp_reset(d);
    uint32_t words[] = { 0x0600a0 | ((count & 255) << 8) | (count >> 8),
                         opcode,
                         0x56f000,
                         0xffffb3,
                         0x547000,
                         0x100,
                         0x08f484,
                         1 };
    program(d, words, sizeof(words));
    d->core.registers[DSP_REG_X0] = 0x100000;
    d->core.registers[DSP_REG_Y0] = 0x100000;
    write_peripheral(d, 0xffffb0, 1);
    write_peripheral(d, 0xffffb1, 1);
    return m;
}
static void clocks(uint32_t opcode)
{
    const unsigned counts[] = { 1, 64, 512, 1025, 4095 };
    for (unsigned jit = 0; jit < 2; jit++) {
        uint32_t first_cycles = 0, first_timer = 0;
        for (unsigned n = 0; n < ARRAY_SIZE(counts); n++) {
            Machine *m = repeat_program(jit, counts[n], opcode);
            DSPState *d = m->dsp;
            dsp_run_until_halt(d);
            CHECK(dsp_get_halt_requested(d));
            uint32_t cycles = dsp_get_cycle_count(d),
                     timer = d->ops->read_memory(d, 'X', 0x100);
            if (!n) {
                first_cycles = cycles;
                first_timer = timer;
            }
            CHECK(cycles - first_cycles == counts[n] - 1);
            CHECK(timer - first_timer == counts[n] - 1);
            CHECK(read_peripheral(d, 0xffffb3) == cycles);
            dsp_set_cycle_count(d, 0);
            CHECK(read_peripheral(d, 0xffffb3) == cycles);
            dsp_timer_frame_tick(d);
            CHECK(read_peripheral(d, 0xffffb3) == 88875);
            done(m);
        }
    }
}
static void streams(uint32_t opcode)
{
    for (unsigned src = 0; src < 2; src++)
        for (unsigned dst = 0; dst < 2; dst++) {
            Machine *a = repeat_program(src, 4095, opcode),
                    *b = new_device(dst, true);
            dsp_run(a->dsp, 1000);
            CHECK(!dsp_get_halt_requested(a->dsp));
            CHECK(((dsp_core_t *)a->dsp->backend)->loop_rep);
            size_t n = save(&vmstate_vp_dsp_state, a->dsp);
            load(&vmstate_vp_dsp_state, b->dsp, n);
            dsp_run_until_halt(a->dsp);
            dsp_run_until_halt(b->dsp);
            CHECK(dsp_get_halt_requested(a->dsp) &&
                  dsp_get_halt_requested(b->dsp));
            CHECK(dsp_get_cycle_count(a->dsp) == dsp_get_cycle_count(b->dsp));
            CHECK(read_peripheral(a->dsp, 0xffffb3) ==
                  read_peripheral(b->dsp, 0xffffb3));
            CHECK(a->dsp->ops->read_memory(a->dsp, 'X', 0x100) ==
                  b->dsp->ops->read_memory(b->dsp, 'X', 0x100));
            done(a);
            done(b);
        }
}
static void reserved_retries(void)
{
    const uint32_t reserved[] = { 0x200004, 0x200008, 0x20000c, 0x200015 };
    for (unsigned jit = 0; jit < 2; jit++)
        for (unsigned n = 0; n < ARRAY_SIZE(reserved); n++) {
            Machine *m = new_device(jit, true);
            dsp_reset(m->dsp);
            program(m->dsp, &reserved[n], sizeof(reserved[n]));
            ((dsp_core_t *)m->dsp->backend)->exception_debugging = false;
            dsp_run(m->dsp, 102);
            dsp_core_t *core = m->dsp->backend;
            CHECK(core->pc == 0 && core->instr_cycle == 102);
            CHECK(dsp_get_cycle_count(m->dsp) == 102 && !m->dsp->save_cycles);
            done(m);
        }
}
static void sine_budget(void)
{
    uint32_t p[4096] = { 0 }, x[4096] = { 0 }, y[2048] = { 0 };
    bool xy = false;
    CHECK(!load_program("libretro/tests/rom/gp.inc", p, x, y, &xy));
    const unsigned passes[] = { 1, 16, 20 };
    for (unsigned jit = 0; jit < 2; jit++)
        for (unsigned n = 0; n < ARRAY_SIZE(passes); n++) {
            Machine *m = new_device(jit, true);
            dsp_reset(m->dsp);
            program(m->dsp, p, 22 * sizeof(*p));
            m->dsp->ops->write_memory(m->dsp, 'X', 0, passes[n]);
            dsp_start_frame(m->dsp);
            dsp_timer_frame_tick(m->dsp);
            dsp_set_cycle_count(m->dsp, 0);
            dsp_service_frames(m->dsp, 88875);
            CHECK(dsp_get_halt_requested(m->dsp) == (passes[n] < 20));
            if (passes[n] < 20)
                CHECK(dsp_get_cycle_count(m->dsp) == 28 + 4683 * passes[n]);
            else
                CHECK(dsp_get_cycle_count(m->dsp) >= 88875 &&
                      dsp_get_cycle_count(m->dsp) <= 88880);
            done(m);
        }
}
int main(void)
{
    for (unsigned low = 0; low < 256; low++)
        CHECK(dsp56k_base_cycles(0x200000 | low) == 1);
    CHECK(dsp56k_base_cycles(0x2100d2) == 2 &&
          dsp56k_base_cycles(0x200100) == 2);
    reserved_retries();
    sine_budget();
    CHECK(dsp56k_base_cycles(0) == 1);
    clocks(0x2000d2);
    streams(0x2000d2);
    clocks(0);
    streams(0);
    clocks(0x200000);
    streams(0x200000);
    puts("PASS bare/parallel NOP and pure ALU one-clock REP1/64/512/1025/4095, "
         "in-block B3 and "
         "source rebasing,12 mid-REP cross-engine streams");
    return 0;
}
