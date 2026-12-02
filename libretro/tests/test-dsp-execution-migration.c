/* SPDX-License-Identifier: GPL-2.0-or-later */
int dspdiff_main(int argc, char **argv);
#define main dspdiff_main
#define read_peripheral dspdiff_read_peripheral
#define write_peripheral dspdiff_write_peripheral
#define dsp_start_frame_impl dspdiff_start_frame_impl
#include "dsp-execution-dspdiff.inc"
#undef main
#undef read_peripheral
#undef write_peripheral
#undef dsp_start_frame_impl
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

#define CHECK(x)                                                               \
    do {                                                                       \
        if (!(x)) {                                                            \
            fprintf(stderr, "DSP execution migration line %u: %s\n", __LINE__, \
                    #x);                                                       \
            exit(1);                                                           \
        }                                                                      \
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
    /* Construct the canonical held device, including shared wrapper phase. */
    dsp_reset(d);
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
static void wire_tests(void)
{
    Machine *m = new_device(false, true);
    DSPState *d = m->dsp;
    d->save_cycles = INT32_MIN;
    d->ops->set_cycle_count(d, 0);
    d->ops->set_halt_requested(d, false);
    size_t old = save(&vmstate_vp_dsp_state_baseline, d);
    uint8_t *prefix = malloc(old);
    CHECK(prefix);
    memcpy(prefix, bytes, old);
    size_t current = save(&vmstate_vp_dsp_state, d);
    CHECK(current == old && !memcmp(prefix, bytes, old));
    /* An omitted default subsection is readable by the baseline descriptor. */
    load(&vmstate_vp_dsp_state_baseline, d, current);
    d->ops->set_halt_requested(d, true);
    d->ops->set_cycle_count(d, UINT32_C(0x89abcdef));
    current = save(&vmstate_vp_dsp_state, d);
    CHECK(!memcmp(prefix, bytes, old - 1));
    free(prefix);
    const char name[] = "mcpx-apu/dsp-state/execution";
    size_t pos = old - 1;
    CHECK(bytes[pos++] == 5 && bytes[pos++] == sizeof(name) - 1);
    CHECK(!memcmp(bytes + pos, name, sizeof(name) - 1));
    pos += sizeof(name) - 1;
    /* Independent version, big-endian cycle counter, halt flag, outer EOF. */
    const uint8_t golden[] = { 0, 0, 0, 1, 0x89, 0xab, 0xcd, 0xef, 1, 0 };
    CHECK(current == pos + sizeof(golden));
    CHECK(!memcmp(bytes + pos, golden, sizeof(golden)));
    for (size_t cut = old - 1; cut < current; cut++) {
        QEMUFile f;
        Error *err = NULL;
        qemu_file_init_input(&f, bytes, cut);
        int ret = vmstate_load_state(&f, &vmstate_vp_dsp_state, d, 1, &err);
        CHECK(ret < 0 || qemu_file_get_error(&f) < 0);
        if (err)
            error_free(err);
        qemu_fclose(&f);
    }
    printf("PASS unchanged baseline/default bytes, optional execution golden "
           "bytes, %zu truncated tails rejected\n",
           current - old + 1);
    done(m);
}
static void resume_tests(bool from_jit, bool to_jit, bool gp)
{
    Machine *a = new_device(from_jit, gp), *b = new_device(to_jit, gp);
    DSPState *d = a->dsp, *z = b->dsp;
    dsp_core_t *core = d->backend;
    /* Poll ordinary X:$20 until the host gate opens, then frame-complete. */
    const uint32_t program[] = { 0x0a2080, 0, 0x08f484, 1 };
    memset(core->pram, 0, sizeof(core->pram));
    memcpy(core->pram, program, sizeof(program));
    core->pc = 0;
    d->ops->write_memory(d, 'X', 0x20, 0);
    d->ops->invalidate_opcache(d);
    d->ops->set_halt_requested(d, false);
    d->ops->run(d, 1000);
    CHECK(!d->ops->get_halt_requested(d));
    load(&vmstate_vp_dsp_state, z, save(&vmstate_vp_dsp_state, d));
    CHECK(!compare_machines(a, b));
    d->ops->write_memory(d, 'X', 0x20, 1);
    z->ops->write_memory(z, 'X', 0x20, 1);
    d->ops->run(d, 1000);
    z->ops->run(z, 1000);
    CHECK(d->ops->get_halt_requested(d) && z->ops->get_halt_requested(z));
    CHECK(!compare_machines(a, b) && d->save_cycles == z->save_cycles);
    /* Saving the stopped phase must prevent load from treating it as active. */
    load(&vmstate_vp_dsp_state, z, save(&vmstate_vp_dsp_state, d));
    CHECK(z->ops->get_halt_requested(z) && !compare_machines(a, b));
    done(a);
    done(b);
}
int main(int argc, char **argv)
{
    bool legacy_only = argc > 1 && !strcmp(argv[1], "--legacy-only");
    if (!legacy_only)
        wire_tests();
    const int credits[] = { 0, -5, INT32_MIN, INT32_MAX };
    const uint32_t clocks[] = { 0, 1234, UINT32_MAX };
    unsigned cases = 0, legacy = 0;
    for (unsigned gp = 0; gp < 2; gp++)
        for (unsigned source = 0; source < 2; source++)
            for (unsigned dest = 0; dest < 2; dest++) {
                Machine *a = new_device(source, gp), *b = new_device(dest, gp);
                DSPState *d = a->dsp, *z = b->dsp;
                if (!legacy_only)
                    for (unsigned c = 0; c < 4; c++)
                        for (unsigned halt = 0; halt < 2; halt++)
                            for (unsigned clk = 0; clk < 3; clk++) {
                                d->save_cycles = credits[c];
                                d->ops->set_halt_requested(d, halt);
                                d->ops->set_cycle_count(d, clocks[clk]);
                                z->save_cycles = 123;
                                z->ops->set_halt_requested(z, !halt);
                                z->ops->set_cycle_count(z, ~clocks[clk]);
                                z->ops->sync_to_vm(z);
                                z->core.is_gp = !gp;
                                load(&vmstate_vp_dsp_state, z,
                                     save(&vmstate_vp_dsp_state, d));
                                CHECK(z->save_cycles == credits[c]);
                                CHECK(z->ops->get_halt_requested(z) == halt);
                                CHECK(z->ops->get_cycle_count(z) ==
                                      clocks[clk]);
                                CHECK(z->core.is_gp == gp &&
                                      ((dsp_core_t *)z->backend)->is_gp == gp);
                                CHECK(!compare_machines(a, b));
                                cases++;
                            }
                /* Original descriptor, restored over stale live and fresh
                 * destinations. */
                for (unsigned fresh = 0; fresh < 2; fresh++) {
                    Machine *target = fresh ? new_device(dest, gp) : b;
                    z = target->dsp;
                    d->save_cycles = -17;
                    d->interrupts = 2;
                    d->ops->set_halt_requested(d, false);
                    d->ops->set_cycle_count(d, 0);
                    size_t n = save(&vmstate_vp_dsp_state_baseline, d);
                    if (!fresh) {
                        z->core.cycle_count = 999;
                        z->core.halt_requested = true;
                        z->core.is_gp = !gp;
                        z->save_cycles = INT32_MAX;
                    }
                    load(&vmstate_vp_dsp_state, z, n);
                    CHECK(z->save_cycles == -17 && z->interrupts == 2);
                    CHECK(!z->ops->get_halt_requested(z) &&
                          !z->ops->get_cycle_count(z));
                    CHECK(z->core.is_gp == gp &&
                          ((dsp_core_t *)z->backend)->is_gp == gp);
                    CHECK(!compare_machines(a, target));
                    if (fresh)
                        done(target);
                    legacy++;
                }
                done(a);
                done(b);
                if (!legacy_only)
                    resume_tests(source, dest, gp);
            }
    printf("PASS %u actual VMState/QEMUFile execution roundtrips, %u baseline "
           "loads over fresh/live GP/EP, 16 running/halted firmware restores "
           "across interpreter/JIT\n",
           cases, legacy);
    return 0;
}
