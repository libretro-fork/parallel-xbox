/* SPDX-License-Identifier: GPL-2.0-or-later */
int dspdiff_main(int argc, char **argv);
#define main dspdiff_main
#include "dsp-execution-dspdiff.inc"
#undef main
#include "migration/vmstate.h"
#include "migration/qemu-file.h"
#include "qemu/error-report.h"
#include "qapi/error.h"
#include "qobject/json-writer.h"
#include "dsp-execution-schema.inc"
/* Frozen base-v1 descriptor: the format predating execution subsections.
 * It deliberately has no preload hook and no execution subsection. */
static const VMStateDescription vmstate_vp_dsp_state_baseline = {
    .name = "mcpx-apu/dsp-state",
    .version_id = 1,
    .minimum_version_id = 1,
    .fields =
        (VMStateField[]){
            VMSTATE_STRUCT(core, DSPState, 1, vmstate_vp_dsp_core_state,
                           DspCoreState),
            VMSTATE_STRUCT(dma, DSPState, 1, vmstate_vp_dsp_dma_state,
                           DSPDMAState),
            VMSTATE_INT32(save_cycles, DSPState),
            VMSTATE_UINT32(interrupts, DSPState), VMSTATE_END_OF_LIST() }
};
/* Metadata/diagnostics only: no QEMUFile, VMState field or subsection mocks. */
void json_writer_start_object(JSONWriter *w, const char *n)
{
    (void)n;
    assert(!w);
}
void json_writer_end_object(JSONWriter *w)
{
    assert(!w);
}
void json_writer_start_array(JSONWriter *w, const char *n)
{
    (void)n;
    assert(!w);
}
void json_writer_end_array(JSONWriter *w)
{
    assert(!w);
}
void json_writer_int64(JSONWriter *w, const char *n, int64_t v)
{
    (void)n;
    (void)v;
    assert(!w);
}
void json_writer_str(JSONWriter *w, const char *n, const char *v)
{
    (void)n;
    (void)v;
    assert(!w);
}
int error_vprintf(const char *fmt, va_list ap)
{
    return vfprintf(stderr, fmt, ap);
}
int error_printf(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    int n = vfprintf(stderr, fmt, ap);
    va_end(ap);
    return n;
}
void error_report(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
    fputc('\n', stderr);
}

#define CHECK(x)                                                         \
    do {                                                                 \
        if (!(x)) {                                                      \
            fprintf(stderr, "DSP GP timer line %u: %s\n", __LINE__, #x); \
            exit(1);                                                     \
        }                                                                \
    } while (0)
static uint8_t bytes[131072];
static Machine *new_device(bool jit, bool gp)
{
    Machine *m = calloc(1, sizeof(*m));
    DSPState *d = calloc(1, sizeof(*d));
    CHECK(m && d);
    d->is_gp = d->core.is_gp = gp;
    d->dma.rw_opaque = m;
    d->dma.scratch_walk = scratch_walk;
    d->dma.fifo_walk = fifo_walk;
    if (jit)
        dsp_jit_init(d);
    else
        dsp_c_init(d);
    d->ops->reset(d);
    m->dsp = d;
    return m;
}
static void done(Machine *m)
{
    m->dsp->ops->finalize(m->dsp);
    free(m->dsp);
    free(m);
}
static size_t save(const VMStateDescription *schema, DSPState *d)
{
    QEMUFile f;
    Error *err = NULL;
    d->ops->sync_to_vm(d);
    qemu_file_init_output(&f, bytes, sizeof(bytes));
    CHECK(!vmstate_save_state(&f, schema, d, NULL, &err) && !err);
    /* Real outer device streams supply a following section/EOF marker. */
    qemu_put_byte(&f, 0);
    size_t n = qemu_file_transferred(&f);
    CHECK(!qemu_fclose(&f));
    return n;
}
static void load(const VMStateDescription *schema, DSPState *d, size_t n)
{
    QEMUFile f;
    Error *err = NULL;
    qemu_file_init_input(&f, bytes, n);
    CHECK(!vmstate_load_state(&f, schema, d, 1, &err) && !err);
    CHECK(!qemu_file_get_error(&f));
    CHECK(qemu_file_transferred(&f) == n - 1);
    CHECK(!qemu_fclose(&f));
    d->ops->sync_from_vm(d);
}

typedef struct TimerTrace {
    DSPState *dsp;
    uint32_t reads[1024], positions[1024], write_positions[3];
    unsigned nreads, nwrites;
} TimerTrace;
static TimerTrace traces[2];
static TimerTrace *trace_for(dsp_core_t *core)
{
    for (unsigned i = 0; i < 2; i++)
        if (traces[i].dsp == core->opaque)
            return &traces[i];
    abort();
}
static uint32_t trace_read(dsp_core_t *core, uint32_t address)
{
    DSPState *d = core->opaque;
    uint32_t value = read_peripheral(d, address);
    if (address == 0xffffb3) {
        TimerTrace *t = trace_for(core);
        CHECK(t->nreads < 1024);
        t->positions[t->nreads] = dsp_get_cycle_count(d);
        t->reads[t->nreads++] = value;
    }
    return value;
}
static void trace_write(dsp_core_t *core, uint32_t address, uint32_t value)
{
    if (address >= 0xffffb0 && address <= 0xffffb2) {
        TimerTrace *t = trace_for(core);
        CHECK(t->nwrites < 3);
        t->write_positions[t->nwrites++] = dsp_get_cycle_count(core->opaque);
    }
    write_peripheral(core->opaque, address, value);
}
static void traced(DSPState *d, unsigned index)
{
    traces[index] = (TimerTrace){ .dsp = d };
    dsp_core_t *core = d->backend;
    core->read_peripheral = trace_read;
    core->write_peripheral = trace_write;
}
static void put(uint32_t *p, unsigned *n, uint32_t value)
{
    p[(*n)++] = value;
}
static unsigned guest_program(DSPState *d, unsigned repeat, bool restart)
{
    dsp_core_t *core = d->backend;
    memset(core->pram, 0, sizeof(core->pram));
    unsigned n = 0;
    for (unsigned i = 0; i < 17; i++)
        put(core->pram, &n, 0);
    put(core->pram, &n, 0x07f432);
    put(core->pram, &n, 0xffffff); /* B2 */
    put(core->pram, &n, 0x07f430);
    put(core->pram, &n, 1); /* B0 */
    put(core->pram, &n, 0x44f400);
    put(core->pram, &n, 1); /* X0 = 1 */
    unsigned start = n;
    put(core->pram, &n, 0x04c4d1); /* MOVEP X0,X:$FFFFB1 */
    unsigned read_start = n;
    if (repeat)
        put(core->pram, &n, 0x0600a0 | ((repeat & 255) << 8) | (repeat >> 8));
    put(core->pram, &n, 0x56f000);
    put(core->pram, &n, 0xffffb3);
    if (!repeat) {
        put(core->pram, &n, 0x57f000);
        put(core->pram, &n, 0xffffb3);
    }
    put(core->pram, &n, 0x547000);
    put(core->pram, &n, 0x100);
    if (!repeat) {
        put(core->pram, &n, 0x557000);
        put(core->pram, &n, 0x101);
    }
    put(core->pram, &n, 0x08f484);
    put(core->pram, &n, 1);
    put(core->pram, &n, 0x0af080);
    put(core->pram, &n, restart ? start : read_start);
    core->pc = 0;
    d->ops->invalidate_opcache(d);
    dsp_set_halt_requested(d, false);
    return n;
}
static void guest_tests(bool gp, unsigned repeat, bool restart)
{
    Machine *a = new_device(false, gp), *b = new_device(true, gp);
    Machine *machines[] = { a, b };
    for (unsigned i = 0; i < 2; i++) {
        dsp_reset(machines[i]->dsp);
        guest_program(machines[i]->dsp, repeat, restart);
        traced(machines[i]->dsp, i);
    }
    uint32_t previous[2] = { 0 };
    unsigned frames = repeat ? 4 : 256;
    for (unsigned frame = 0; frame < frames; frame++) {
        for (unsigned i = 0; i < 2; i++) {
            DSPState *d = machines[i]->dsp;
            traces[i].nreads = traces[i].nwrites = 0;
            if (gp)
                dsp_timer_frame_tick(d);
            dsp_set_cycle_count(d, 0);
            dsp_set_halt_requested(d, false);
            d->ops->run_until_halt(d);
            CHECK(dsp_get_halt_requested(d));
            CHECK(!((dsp_core_t *)d->backend)->jit_io_cycles);
            TimerTrace *t = &traces[i];
            CHECK(t->nreads == (repeat ? repeat : 2u));
            for (unsigned j = 0; j < t->nreads; j++) {
                if (!gp)
                    CHECK(t->reads[j] == 0);
                if (j) {
                    CHECK(t->positions[j] - t->positions[j - 1] == 4);
                    if (gp)
                        CHECK(((t->reads[j] - t->reads[j - 1]) & 0xffffff) ==
                              4);
                }
            }
            CHECK(dsp_read_memory(d, 'X', 0x100) ==
                  t->reads[repeat ? repeat - 1 : 0]);
            if (!repeat)
                CHECK(dsp_read_memory(d, 'X', 0x101) == t->reads[1]);
            if (!repeat && restart && gp)
                CHECK(t->reads[0] == 4 && t->reads[1] == 8);
            if (!repeat && !restart && gp && frame > 1)
                CHECK(((t->reads[0] - previous[i]) & 0xffffff) ==
                      DSP_GP_TIMER_FRAME_CYCLES);
            previous[i] = t->reads[0];
            if (!frame)
                CHECK(t->nwrites == 3 &&
                      t->write_positions[1] > t->write_positions[0] &&
                      t->write_positions[2] > t->write_positions[1]);
        }
        CHECK(!compare_machines(a, b));
        CHECK(traces[0].nreads == traces[1].nreads);
        CHECK(!memcmp(traces[0].reads, traces[1].reads, traces[0].nreads * 4));
        CHECK(!memcmp(traces[0].positions, traces[1].positions,
                      traces[0].nreads * 4));
        CHECK(!memcmp(traces[0].write_positions, traces[1].write_positions,
                      traces[0].nwrites * 4));
        CHECK(a->dsp->save_cycles == b->dsp->save_cycles);
    }
    printf("PASS %s actual guest %s%u/%s: %u frames, identical timer/callback "
           "positions and complete DSP state\n",
           gp ? "GP" : "EP-zero", repeat ? "REP" : "straight", repeat,
           restart ? "restart" : "free", frames);
    done(a);
    done(b);
}
static void clock_and_migration(void)
{
    for (unsigned from = 0; from < 2; from++)
        for (unsigned to = 0; to < 2; to++) {
            Machine *a = new_device(from, true), *b = new_device(to, true);
            DSPState *d = a->dsp, *z = b->dsp;
            dsp_reset(d);
            dsp_reset(z);
            CHECK(dsp_read_memory(d, 'X', 0xffffb3) == 0);
            write_peripheral(d, 0xffffb2, 0xffffff);
            write_peripheral(d, 0xffffb0, 1);
            write_peripheral(d, 0xffffb1, 1);
            CHECK(read_peripheral(d, 0xffffb0) == 1 &&
                  read_peripheral(d, 0xffffb2) == 0xffffff);
            d->ops->set_cycle_count(d, 200000);
            uint32_t before = read_peripheral(d, 0xffffb3);
            CHECK(before == 200000);
            /* A counter reset can occur after nonzero in-frame retirement, not
             * just at a source tick that already rebased the timer. */
            dsp_set_cycle_count(d, 17);
            CHECK(read_peripheral(d, 0xffffb3) == before);
            d->ops->set_cycle_count(d, 21);
            before += 4;
            CHECK(read_peripheral(d, 0xffffb3) == before);
            dsp_timer_frame_tick(d);
            dsp_set_cycle_count(d, 0);
            CHECK(read_peripheral(d, 0xffffb3) ==
                  before); /* over-budget must not go backwards */
            dsp_set_cycle_count(d, UINT32_MAX - 2);
            d->ops->set_cycle_count(d, 3);
            CHECK(((read_peripheral(d, 0xffffb3) - before) & 0xffffff) == 6);
            d->ops->set_cycle_count(d, 0x1000003);
            CHECK(read_peripheral(d, 0xffffb3) == ((before + 6) & 0xffffff));
            uint32_t value = read_peripheral(d, 0xffffb3);
            load(&vmstate_vp_dsp_state, z, save(&vmstate_vp_dsp_state, d));
            CHECK(read_peripheral(z, 0xffffb3) == value && z->timer_written);
            CHECK(z->timer_frame_cycles == d->timer_frame_cycles &&
                  z->timer_restart == d->timer_restart);
            dsp_timer_frame_tick(d);
            dsp_timer_frame_tick(z);
            dsp_set_cycle_count(d, 0);
            dsp_set_cycle_count(z, 0);
            CHECK(read_peripheral(d, 0xffffb3) == read_peripheral(z, 0xffffb3));
            write_peripheral(d, 0xffffb0, 0);
            CHECK(!read_peripheral(d, 0xffffb3));
            write_peripheral(d, 0xffffb0, 1);
            write_peripheral(d, 0xffffb1, 0);
            CHECK(!read_peripheral(d, 0xffffb3));
            dsp_reset(d);
            CHECK(!read_peripheral(d, 0xffffb3) && !d->timer_written &&
                  !d->timer_ctl && !d->timer_period);
            /* Legacy timer-less streams reset live timer metadata on load. */
            d->ops->set_cycle_count(d, 0);
            load(&vmstate_vp_dsp_state, z,
                 save(&vmstate_vp_dsp_state_baseline, d));
            CHECK(!z->timer_written && !z->timer_ctl && !z->timer_period &&
                  !read_peripheral(z, 0xffffb3));
            done(a);
            done(b);
        }
    puts("PASS GP counter rebase, 24/32-bit wrap, over-budget monotonic floor, "
         "reset, register reads, real streams across engines and legacy "
         "defaults");
}
int main(void)
{
    guest_tests(true, false, true);
    guest_tests(true, false, false);
    guest_tests(true, 96, true);
    guest_tests(true, 512, true);
    guest_tests(false, false, true);
    guest_tests(false, 96, true);
    guest_tests(false, 512, true);
    clock_and_migration();
    return 0;
}
