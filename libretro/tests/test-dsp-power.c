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

#define CHECK(x)                                                      \
    do {                                                              \
        if (!(x)) {                                                   \
            fprintf(stderr, "DSP power line %u: %s\n", __LINE__, #x); \
            exit(1);                                                  \
        }                                                             \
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


static void program(DSPState *d, uint32_t op)
{
    dsp_core_t *c = d->backend;
    for (unsigned i = 0; i < DSP_PRAM_SIZE; i++)
        c->pram[i] = 0x200000;
    c->pram[0] = op;
    c->pram[1] = 0x08f484; /* MOVEP #1,X:$FFFFC4 */
    c->pram[2] = 1;
    c->pc = 0;
    c->cycle_count = 0;
    c->is_idle = false;
    c->power_state = DSP_POWER_RUNNING;
    c->interrupt_state = DSP_INTERRUPT_NONE;
    c->interrupt_pipeline_count = 0;
    c->interrupt_counter = 0;
    memset(c->interrupt_is_pending, 0, sizeof(c->interrupt_is_pending));
    d->save_cycles = 0;
    dsp_invalidate_opcache(d);
}
static unsigned cases;
static void park_tests(bool jit, bool gp, unsigned state)
{
    Machine *m = new_device(jit, gp);
    DSPState *d = m->dsp;
    dsp_core_t *c = d->backend;
    program(d, state == DSP_POWER_WAIT ? 0x86 : 0x87);
    dspjit_test_reset_fallback_count();
    dspjit_test_reset_entry_count();
    dsp_run_until_halt(d);
    CHECK(dsp_get_power_state(d) == state && dsp_is_parked(d));
    CHECK(c->pc == 1 && c->cycle_count == 10 && !dsp_get_halt_requested(d));
    CHECK(d->save_cycles == 0);
    if (jit) {
        CHECK(dspjit_test_entry_count() > 0);
        CHECK(!dspjit_test_fallback_count());
    }
    for (unsigned n = 0; n < 3; n++) {
        dsp_set_halt_requested(d, false);
        dsp_start_frame(d);
        dsp_run(d, 1000);
        CHECK(c->pc == 1 && c->cycle_count == 10 && d->save_cycles == 0);
        CHECK(dsp_get_power_state(d) == state && !dsp_get_halt_requested(d));
        CHECK(read_peripheral(d, 0xffffc5) & 2);
        write_peripheral(d, 0xffffc5, 2);
        CHECK(!(read_peripheral(d, 0xffffc5) & 2));
    }
    dsp_set_engine(d, !jit);
    CHECK(dsp_get_power_state(d) == state && !dsp_get_halt_requested(d));
    dsp_run_until_halt(d);
    CHECK(dsp_get_cycle_count(d) == 10);
    dsp_reset(d);
    CHECK(dsp_get_power_state(d) == DSP_POWER_RUNNING);
    done(m);
    cases++;
}
static void irq_tests(bool jit, bool gp)
{
    /* STOP does not consume an already-pending architectural interrupt. */
    Machine *stopped = new_device(jit, gp);
    DSPState *sd = stopped->dsp;
    dsp_core_t *sc = sd->backend;
    program(sd, 0x87);
    sc->interrupt_ipl[DSP_INTER_TRAP] = 3;
    dsp56k_add_interrupt(sc, DSP_INTER_TRAP);
    dsp_run(sd, 10);
    CHECK(dsp_get_power_state(sd) == DSP_POWER_STOP && sc->pc == 1);
    CHECK(sc->interrupt_counter == 1 && !sc->interrupt_pipeline_count);
    dsp_run(sd, 1000);
    CHECK(sc->cycle_count == 10 && sc->interrupt_counter == 1);
    done(stopped);
    cases++;

    for (unsigned state = DSP_POWER_WAIT; state <= DSP_POWER_STOP; state++)
        for (int level = -1; level <= 3; level++)
            for (unsigned mask = 0; mask <= 3; mask++) {
                Machine *m = new_device(jit, gp);
                DSPState *d = m->dsp;
                dsp_core_t *c = d->backend;
                program(d, state == DSP_POWER_WAIT ? 0x86 : 0x87);
                c->registers[DSP_REG_SR] = mask << DSP_SR_I0;
                c->interrupt_ipl[DSP_INTER_TRAP] = level;
                dsp_run_until_halt(d);
                dsp56k_add_interrupt(c, DSP_INTER_TRAP);
                bool eligible = state == DSP_POWER_WAIT && level >= 0 &&
                                (level == 3 || level >= (int)mask);
                dsp_run(d, 2);
                if (eligible) {
                    CHECK(dsp_get_power_state(d) == DSP_POWER_RUNNING);
                    CHECK(c->pc == 3 && c->is_idle && c->cycle_count > 10);
                    CHECK(!c->interrupt_is_pending[DSP_INTER_TRAP]);
                } else {
                    CHECK(dsp_get_power_state(d) == state);
                    CHECK(c->pc == 1 && !c->is_idle && c->cycle_count == 10 &&
                          d->save_cycles == 0);
                }
                done(m);
                cases++;
            }
    /* IRQ already eligible when WAIT retires: its pending bit transfers to
     * the entry pipeline, which must own the wake and survive a real save. */
    for (unsigned dest = 0; dest < 2; dest++) {
        Machine *m = new_device(jit, gp), *z = new_device(dest, gp);
        DSPState *d = m->dsp;
        dsp_core_t *c = d->backend;
        program(d, 0x86);
        c->interrupt_ipl[DSP_INTER_TRAP] = 3;
        dsp56k_add_interrupt(c, DSP_INTER_TRAP);
        dsp_run(d, 10);
        CHECK(c->pc == 1 && c->cycle_count == 10);
        CHECK(dsp_get_power_state(d) == DSP_POWER_RUNNING);
        CHECK(c->interrupt_pipeline_count == 5 && c->interrupt_counter == 0);
        load(&vmstate_vp_dsp_state, z->dsp, save(&vmstate_vp_dsp_state, d));
        dsp_core_t *zc = z->dsp->backend;
        CHECK(zc->interrupt_pipeline_count == 5 &&
              zc->power_state == DSP_POWER_RUNNING);
        dsp_run(d, 2);
        dsp_run(z->dsp, 2);
        CHECK(c->pc == zc->pc && c->cycle_count == zc->cycle_count &&
              c->is_idle == zc->is_idle);
        CHECK(c->interrupt_pipeline_count == zc->interrupt_pipeline_count);
        /* A donor-style stranded WAIT+accepted-pipeline restore is recoverable.
         */
        c->power_state = DSP_POWER_WAIT;
        c->is_idle = false;
        c->pc = 3;
        c->interrupt_state = DSP_INTERRUPT_DISABLED;
        c->interrupt_pipeline_count = 5;
        d->save_cycles = 0;
        load(&vmstate_vp_dsp_state, z->dsp, save(&vmstate_vp_dsp_state, d));
        dsp_run(z->dsp, 2);
        CHECK(!dsp_is_parked(z->dsp) && zc->cycle_count > c->cycle_count);
        done(m);
        done(z);
        cases++;
    }
}
static void migration_tests(bool jit, bool gp)
{
    for (unsigned dest = 0; dest < 2; dest++)
        for (unsigned state = DSP_POWER_WAIT; state <= DSP_POWER_STOP;
             state++) {
            Machine *m = new_device(jit, gp), *z = new_device(dest, gp);
            DSPState *d = m->dsp, *target = z->dsp;
            program(d, state == DSP_POWER_WAIT ? 0x86 : 0x87);
            dsp_run_until_halt(d);
            load(&vmstate_vp_dsp_state, target, save(&vmstate_vp_dsp_state, d));
            CHECK(dsp_get_power_state(target) == state);
            CHECK(!dsp_get_halt_requested(target));
            dsp_run(target, 10000);
            CHECK(dsp_get_cycle_count(target) == 10 &&
                  ((dsp_core_t *)target->backend)->pc == 1);
            /* Baseline streams have no power subsection: do not inherit a live
             * park. */
            ((dsp_core_t *)d->backend)->power_state = DSP_POWER_RUNNING;
            load(&vmstate_vp_dsp_state, target,
                 save(&vmstate_vp_dsp_state_baseline, d));
            CHECK(!dsp_is_parked(target) && !dsp_get_halt_requested(target));
            done(m);
            done(z);
            cases++;
        }
}
static void corrupt_power_stream_test(void)
{
    Machine *m = new_device(false, true), *z = new_device(true, true);
    program(m->dsp, 0x87);
    dsp_run_until_halt(m->dsp);
    size_t size = save(&vmstate_vp_dsp_state, m->dsp);
    const char name[] = "mcpx-apu/dsp-state/power";
    size_t offset = 0;
    for (size_t i = 0; i + sizeof(name) + 4 < size; i++)
        if (!memcmp(bytes + i, name, sizeof(name) - 1)) {
            offset = i + sizeof(name) - 1 + 4;
            break;
        }
    CHECK(offset && bytes[offset] == DSP_POWER_STOP);
    bytes[offset] = 3;
    QEMUFile f;
    Error *err = NULL;
    qemu_file_init_input(&f, bytes, size);
    CHECK(vmstate_load_state(&f, &vmstate_vp_dsp_state, z->dsp, 1, &err) < 0);
    error_free(err);
    qemu_fclose(&f);
    done(m);
    done(z);
    puts("DSP_POWER_INVALID_STREAM_REJECTED");
}
int main(void)
{
    corrupt_power_stream_test();
    for (unsigned gp = 0; gp < 2; gp++)
        for (unsigned jit = 0; jit < 2; jit++) {
            park_tests(jit, gp, DSP_POWER_WAIT);
            park_tests(jit, gp, DSP_POWER_STOP);
            irq_tests(jit, gp);
            migration_tests(jit, gp);
        }
    printf("DSP_POWER_PASS cases=%u C/nativeJIT GP/EP park, masks, "
           "pending-entry, migration, backend switch, frame/C4 separation\n",
           cases);
    return 0;
}
