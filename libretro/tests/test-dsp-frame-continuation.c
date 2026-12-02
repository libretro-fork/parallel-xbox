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

#define CHECK(x)                                                              \
    do {                                                                      \
        if (!(x)) {                                                           \
            fprintf(stderr, "DSP frame continuation line %u: %s\n", __LINE__, \
                    #x);                                                      \
            exit(1);                                                          \
        }                                                                     \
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


static unsigned visible_acks, init_acks, invisible_acks;
static void count_write(dsp_core_t *core, uint32_t address, uint32_t value)
{
    DSPState *d = core->opaque;
    if (address == 0xffffc5 && (value & 2)) {
        if (!d->frame_start_ready)
            init_acks++;
        else if (d->interrupts & 2)
            visible_acks++;
        else
            invisible_acks++;
    }
    write_peripheral(d, address, value);
}
static void program(DSPState *d, const uint32_t *words, size_t bytes)
{
    dsp_core_t *c = d->backend;
    Machine *m = d->dma.rw_opaque;
    CHECK(bytes <= 0x800 * sizeof(uint32_t));
    memset(m->scratch, 0, 0x800 * sizeof(uint32_t));
    for (unsigned i = 0; i < bytes / sizeof(uint32_t); i++) {
        stl_le_p(m->scratch + i * sizeof(uint32_t), words[i]);
    }
    dsp_bootstrap(d);
    CHECK(!d->frame_start_ready);
    c->pc = 0;
    c->write_peripheral = count_write;
    d->ops->invalidate_opcache(d);
    dsp_set_halt_requested(d, false);
    visible_acks = init_acks = invisible_acks = 0;
}
/* MOVEP #2,C5; MOVEP #1,C4; JMP 0. First ACK clears initialization;
 * subsequent ACKs consume exactly the START exposed by the prior C4. */
static const uint32_t consumer[] = { 0x08f485, 2, 0x08f484, 1, 0x0af080, 0 };
static const uint32_t poll[] = { 0x0a8587, 0 }; /* JCLR #7,X:C5,self */
static void accounting(bool jit)
{
    const int openings[] = {
        -100000, -900, -10, -2, 0, 100, 100000, INT32_MAX
    };
    for (unsigned i = 0; i < ARRAY_SIZE(openings); i++) {
        Machine *m = new_device(jit, true);
        DSPState *d = m->dsp;
        dsp_reset(d);
        program(d, poll, sizeof(poll));
        d->save_cycles = openings[i];
        dsp_service_frames(d, 1000);
        unsigned retired = dsp_get_cycle_count(d);
        int expected = 1000 + MIN(openings[i], 0);
        CHECK((int64_t)retired + d->save_cycles == expected);
        CHECK(retired <= 1008 && !dsp_get_halt_requested(d));
        CHECK(d->save_cycles <= 0);
        done(m);
    }
    Machine *a = new_device(jit, true), *b = new_device(jit, true);
    dsp_reset(a->dsp);
    dsp_reset(b->dsp);
    program(a->dsp, poll, sizeof(poll));
    program(b->dsp, poll, sizeof(poll));
    b->dsp->save_cycles = INT32_MAX;
    for (unsigned tick = 0; tick < 100; tick++) {
        dsp_service_frames(a->dsp, 1000);
        dsp_service_frames(b->dsp, 1000);
        CHECK(dsp_get_cycle_count(a->dsp) == dsp_get_cycle_count(b->dsp));
        CHECK(a->dsp->save_cycles == b->dsp->save_cycles);
    }
    done(a);
    done(b);
}
static unsigned refunds;
static void full_refund(DSPState *d, int cycles)
{
    d->save_cycles += cycles;
    refunds++;
}
static void refund_test(bool jit)
{
    Machine *m = new_device(jit, true);
    DSPState *d = m->dsp;
    dsp_reset(d);
    DSPOps ops = *d->ops;
    const DSPOps *original = d->ops;
    ops.run = full_refund;
    d->ops = &ops;
    refunds = 0;
    dsp_service_frames(d, 88875);
    CHECK(refunds == 1 && !d->save_cycles && !dsp_get_halt_requested(d));
    d->ops = original;
    done(m);
}
static void backlog(bool jit, bool gp)
{
    Machine *m = new_device(jit, gp);
    DSPState *d = m->dsp;
    dsp_reset(d);
    program(d, consumer, sizeof(consumer));
    for (unsigned i = 0; i < 1550; i++)
        dsp_start_frame(d);
    CHECK(d->frame_starts_pending == 1550 && (d->interrupts & 2));
    write_peripheral(d, 0xffffc5, 2); /* blind clear, no observing read */
    CHECK(d->frame_starts_pending == 1550 && !(d->interrupts & 2));
    dsp_service_frames(d, 88875);
    CHECK(init_acks == 1 && visible_acks == 1550 && !invisible_acks);
    CHECK(!d->frame_starts_pending && d->frame_start_ready);
    CHECK(dsp_get_halt_requested(d) && !(d->interrupts & 2));
    CHECK(dsp_get_cycle_count(d) < 88875);
    done(m);
}
static void double_ack(bool jit)
{
    /* Real guest ACK; wait on host-visible X20; second ACK while busy;
     * sample C5; C4. This defines the conservative W1C policy under test;
     * silicon double-ACK behavior is not established by donor evidence. */
    const uint32_t words[] = { 0x08f485, 2,        0x0a2080, 2,    0x08f485,
                               2,        0x084e05, 0x547000, 0x10, 0x08f484,
                               1,        0x0af080, 0xb };
    Machine *m = new_device(jit, true);
    DSPState *d = m->dsp;
    dsp_reset(d);
    program(d, words, sizeof(words));
    d->frame_start_ready = true;
    d->frame_starts_pending = 1;
    d->interrupts = 2;
    d->ops->write_memory(d, 'X', 0x20, 0);
    dsp_service_frames(d, 1000);
    CHECK(!d->frame_starts_pending && !d->interrupts && visible_acks == 1);
    for (unsigned i = 0; i < 3; i++)
        dsp_start_frame(d);
    CHECK(d->frame_starts_pending == 3 && !(d->interrupts & 2));
    d->ops->write_memory(d, 'X', 0x20, 1);
    dsp_run(d, 1000);
    CHECK(dsp_get_halt_requested(d) && d->frame_starts_pending == 3);
    CHECK(d->ops->read_memory(d, 'X', 0x10) == 0 && (d->interrupts & 2));
    CHECK(visible_acks == 1 && invisible_acks == 1);
    done(m);
}
/* Published reader before the frame-start subsection. */
static const VMStateDescription published_reader = {
    .name = "mcpx-apu/dsp-state",
    .pre_load = vp_dsp_execution_pre_load,
    .version_id = 1,
    .minimum_version_id = 1,
    .fields =
        (VMStateField[]){
            VMSTATE_STRUCT(core, DSPState, 1, vmstate_vp_dsp_core_state,
                           DspCoreState),
            VMSTATE_STRUCT(dma, DSPState, 1, vmstate_vp_dsp_dma_state,
                           DSPDMAState),
            VMSTATE_INT32(save_cycles, DSPState),
            VMSTATE_UINT32(interrupts, DSPState), VMSTATE_END_OF_LIST() },
    .subsections =
        (const VMStateDescription *const[]){
            &vmstate_vp_dsp_execution,
            &vmstate_vp_dsp_timer,
            NULL,
        },
};
static bool try_load(const VMStateDescription *schema, DSPState *d, size_t n)
{
    QEMUFile f;
    Error *err = NULL;
    qemu_file_init_input(&f, bytes, n);
    int result = vmstate_load_state(&f, schema, d, 1, &err);
    bool complete = !result && !qemu_file_get_error(&f) &&
                    qemu_file_transferred(&f) == n - 1;
    if (err)
        error_free(err);
    qemu_fclose(&f);
    if (complete)
        d->ops->sync_from_vm(d);
    return complete;
}
static void bootstrap_read_restore(void)
{
    const uint32_t observed[] = { 0x084e05, 0x0a2080, 1, 0x08f485,
                                  2,        0x08f484, 1 };
    const uint32_t blind[] = { 0x08f485, 2, 0x0a2080, 2, 0x08f484, 1 };
    for (unsigned src = 0; src < 2; src++)
        for (unsigned dst = 0; dst < 2; dst++)
            for (unsigned gp = 0; gp < 2; gp++)
                for (unsigned read = 0; read < 2; read++) {
                    Machine *a = new_device(src, gp), *b = new_device(dst, gp);
                    DSPState *d = a->dsp;
                    dsp_reset(d);
                    program(d, read ? observed : blind,
                            read ? sizeof(observed) : sizeof(blind));
                    dsp_start_frame(d);
                    CHECK((d->interrupts & 2) && !d->frame_start_ready);
                    d->ops->write_memory(d, 'X', 0x20, 0);
                    dsp_run(d, 1000); /* real MOVEP followed by an X20 gate */
                    CHECK(d->frame_start_ready == read &&
                          d->frame_starts_pending == 1);
                    CHECK(!!(d->interrupts & 2) == read);
                    size_t n = save(&vmstate_vp_dsp_state, d);
                    bool old = try_load(&published_reader, b->dsp, n);
                    CHECK(old == read);
                    if (old) {
                        b->dsp->ops->write_memory(b->dsp, 'X', 0x20, 1);
                        dsp_run(b->dsp, 1000);
                        CHECK(dsp_get_halt_requested(b->dsp) &&
                              !(b->dsp->interrupts & 2));
                    }
                    load(&vmstate_vp_dsp_state, b->dsp, n);
                    CHECK(b->dsp->frame_start_ready == read &&
                          b->dsp->frame_starts_pending == 1);
                    b->dsp->ops->write_memory(b->dsp, 'X', 0x20, 1);
                    dsp_run(b->dsp, 1000);
                    CHECK(dsp_get_halt_requested(b->dsp));
                    CHECK(b->dsp->frame_start_ready);
                    CHECK(b->dsp->frame_starts_pending == !read);
                    CHECK(!!(b->dsp->interrupts & 2) == !read);
                    done(a);
                    done(b);
                }
}
static void held_bootstrap(void)
{
    for (unsigned jit = 0; jit < 2; jit++)
        for (unsigned gp = 0; gp < 2; gp++) {
            Machine *a = new_device(jit, gp), *b = new_device(!jit, gp);
            dsp_reset(a->dsp);
            CHECK(a->dsp->frame_start_ready);
            size_t n = save(&vmstate_vp_dsp_state, a->dsp);
            load(&published_reader, b->dsp, n);
            CHECK(b->dsp->frame_start_ready && !b->dsp->frame_starts_pending);
            program(b->dsp, consumer, sizeof(consumer));
            dsp_start_frame(b->dsp);
            write_peripheral(b->dsp, 0xffffc5, 2);
            CHECK(!b->dsp->frame_start_ready &&
                  b->dsp->frame_starts_pending == 1);
            write_peripheral(b->dsp, 0xffffc4, 1);
            CHECK(b->dsp->interrupts & 2);
            write_peripheral(b->dsp, 0xffffc5, 2);
            CHECK(b->dsp->frame_start_ready && !b->dsp->frame_starts_pending);
            done(a);
            done(b);
        }
}
static void migration(void)
{
    for (unsigned source = 0; source < 2; source++)
        for (unsigned target = 0; target < 2; target++)
            for (unsigned gp = 0; gp < 2; gp++)
                for (unsigned init = 0; init < 2; init++) {
                    Machine *a = new_device(source, gp),
                            *b = new_device(target, gp);
                    DSPState *d = a->dsp;
                    dsp_reset(d);
                    program(d, consumer, sizeof(consumer));
                    d->frame_starts_pending = 1550;
                    d->frame_start_ready = init;
                    d->interrupts = init ? 2 : 0;
                    dsp_set_halt_requested(d, init);
                    size_t n = save(&vmstate_vp_dsp_state, d);
                    b->dsp->frame_starts_pending = 999999;
                    b->dsp->frame_start_ready = !init;
                    load(&vmstate_vp_dsp_state, b->dsp, n);
                    CHECK(b->dsp->frame_starts_pending == 1550 &&
                          b->dsp->frame_start_ready == init);
                    ((dsp_core_t *)b->dsp->backend)->write_peripheral =
                        count_write;
                    visible_acks = init_acks = invisible_acks = 0;
                    dsp_service_frames(b->dsp, 88875);
                    CHECK(visible_acks == 1550 && init_acks == !init &&
                          !invisible_acks);
                    CHECK(!b->dsp->frame_starts_pending &&
                          dsp_get_halt_requested(b->dsp));
                    done(a);
                    done(b);
                }
    for (unsigned jit = 0; jit < 2; jit++)
        for (unsigned gp = 0; gp < 2; gp++)
            for (unsigned visible = 0; visible < 2; visible++) {
                Machine *m = new_device(jit, gp);
                DSPState *d = m->dsp;
                dsp_reset(d);
                d->interrupts = visible * 2;
                d->frame_starts_pending = visible;
                d->frame_start_ready = true;
                size_t n = save(&vmstate_vp_dsp_state_baseline, d);
                uint8_t expected[sizeof(bytes)];
                memcpy(expected, bytes, n);
                CHECK(save(&vmstate_vp_dsp_state, d) == n &&
                      !memcmp(expected, bytes, n));
                d->frame_starts_pending = 999999;
                d->frame_start_ready = false;
                load(&vmstate_vp_dsp_state, d, n);
                CHECK(d->frame_start_ready &&
                      d->frame_starts_pending == visible);
                done(m);
            }
}
#ifndef DSP_FRAME_CONTINUATION_HELPERS_ONLY
int main(void)
{
    for (unsigned jit = 0; jit < 2; jit++) {
        accounting(jit);
        refund_test(jit);
        double_ack(jit);
        for (unsigned gp = 0; gp < 2; gp++)
            backlog(jit, gp);
    }
    bootstrap_read_restore();
    held_bootstrap();
    migration();
    puts("PASS real DSP bounded polls/debt/positive normalization, short C4 "
         "credit/backlog1550, double-ACK policy, zero-work refunds,16 "
         "cross-engine streams and8 legacy byte/default cases");
    return 0;
}

#endif
