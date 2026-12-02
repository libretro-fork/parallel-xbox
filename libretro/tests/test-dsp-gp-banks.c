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
            fprintf(stderr, "DSP GP banks line %u: %s\n", __LINE__, #x); \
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


#include "hw/xbox/mcpx/apu/apu_debug.h"
#include "hw/xbox/mcpx/apu/apu_regs.h"
#include "hw/xbox/mcpx/apu/sample.h"
#define NUM_MIXBINS 32
#define NUM_SAMPLES_PER_FRAME 32
static bool ownership_gp_dma_guard, ownership_enabled, ownership_is_worker;
static retro_atomic_int_t ownership_ready, ownership_posted, ownership_done;
typedef struct MCPXAPUState {
    struct {
        DSPState *dsp;
        bool realtime;
    } gp;
    struct {
        uint32_t ep_rst, gp_rst;
    } dsp_state;
    struct {
        int point;
    } monitor;
} MCPXAPUState;
static int16_t *mcpx_apu_monitor_begin(size_t n)
{
    (void)n;
    return NULL;
}
static int32_t mcpx_apu_monitor_gain_q16(void)
{
    return 65536;
}
static int16_t mcpx_apu_monitor_scale_s16(int16_t v, int32_t g)
{
    (void)g;
    return v;
}
static void mcpx_apu_monitor_end(size_t n)
{
    (void)n;
}
static void mcpx_apu_monitor_push_silence(void)
{
}
static void mcpx_apu_monitor_gp51(const uint32_t *p) { (void)p; abort(); }
/* BANK CALLER */
static void reader(DSPState *d)
{
    dsp_core_t *c = d->backend;
    uint32_t program[] = { 0x56f000, 0xc00,  0x547000, 0x10, 0x0a2080, 4,
                           0x56f000, 0x1400, 0x547000, 0x11, 0x08f484, 1 };
    memcpy(c->pram, program, sizeof(program));
    c->pc = 0;
    d->ops->invalidate_opcache(d);
    d->ops->write_memory(d, 'X', 0x20, 0);
    dsp_set_halt_requested(d, false);
}
int main(void)
{
    for (unsigned source = 0; source < 2; source++)
        for (unsigned target = 0; target < 2; target++)
            for (unsigned ticks = 1; ticks < 5; ticks++) {
                Machine *m = new_device(source, true);
                DSPState *d = m->dsp;
                dsp_reset(d);
                reader(d);
                d->ops->write_memory(d, 'X', 0xc00, 0x111111);
                dsp_run(d, 1000);
                CHECK(d->ops->read_memory(d, 'X', 0x10) == 0x111111);
                CHECK(!dsp_get_halt_requested(d));
                for (unsigned tick = 1; tick <= ticks; tick++) {
                    dsp_gp_mixbuf_flip(d);
                    d->ops->write_memory(d, 'X', 0x1400, 0x200000 + tick);
                    dsp_run(d, 1000);
                    CHECK(d->dma.mem_ptr(d->dma.mem_opaque, DSP_SPACE_X, 0xc00,
                                         1, false)[0] == 0x200000 + tick);
                }
                uint32_t visible = d->ops->read_memory(d, 'X', 0xc00);
                dsp_gp_mixbuf_flip(d);
                uint32_t hidden = d->ops->read_memory(d, 'X', 0xc00);
                CHECK(visible == 0x200000 + ticks);
                CHECK(hidden == (ticks == 1 ? 0x111111 : 0x200000 + ticks - 1));
                dsp_gp_mixbuf_flip(d);
                size_t n = save(ticks == 4 ? &vmstate_vp_dsp_state_baseline :
                                             &vmstate_vp_dsp_state,
                                d);
                Machine *restored = new_device(target, true);
                DSPState *b = restored->dsp;
                load(&vmstate_vp_dsp_state, b, n);
                CHECK(b->ops->read_memory(b, 'X', 0xc00) == visible);
                dsp_gp_mixbuf_flip(b);
                CHECK(b->ops->read_memory(b, 'X', 0xc00) == hidden);
                dsp_gp_mixbuf_flip(b);
                b->ops->write_memory(b, 'X', 0x20, 1);
                /* Stop after completion to inspect C4 before scheduling owed
                 * work. */
                b->ops->run(b, 1000);
                CHECK(dsp_get_halt_requested(b));
                CHECK(b->ops->read_memory(b, 'X', 0x11) == visible);
                /* Both banks survive reset, without a swap or zeroing. */
                dsp_reset(b);
                CHECK(b->ops->read_memory(b, 'X', 0xc00) == visible);
                dsp_gp_mixbuf_flip(b);
                CHECK(b->ops->read_memory(b, 'X', 0xc00) == hidden);
                done(restored);
                done(m);
            }

    for (unsigned engine = 0; engine < 2; engine++) {
        Machine *m = new_device(engine, true);
        DSPState *d = m->dsp;
        reader(d);
        MCPXAPUState device = { .gp = { .dsp = d },
                                .dsp_state = { .gp_rst = 3 },
                                .monitor = { .point = MCPX_APU_DEBUG_MON_VP } };
        d->ops->write_memory(d, 'X', 0xc00, 0x18573c);
        dsp_gp_mixbuf_flip(d);
        d->ops->write_memory(d, 'X', 0xc00, 0x29764b);
        /* Real production GP caller receives NULL for a voiceless frame. */
        dsp_run_gp(&device, NULL);
        CHECK(d->ops->read_memory(d, 'X', 0xc00) == 0x18573c);
        dsp_run_gp(&device, NULL);
        CHECK(d->ops->read_memory(d, 'X', 0xc00) == 0x29764b);
        d->ops->write_memory(d, 'X', 0x20, 1);
        dsp_run(d, 1000);
        CHECK(d->ops->read_memory(d, 'X', 0x11) == 0x29764b);
        reader(d);
        int64_t input[32][32] = { { 0 } };
        input[0][0] = INT64_C(0x123456) * 65536;
        dsp_run_gp(&device, input);
        CHECK(d->ops->read_memory(d, 'X', 0xc00) ==
              (uint32_t)vp_mix_to_24(input[0][0]));
        dsp_run_gp(&device, NULL);
        CHECK(d->ops->read_memory(d, 'X', 0xc00) == 0x29764b);
        done(m);
    }
    puts("PASS 16 real guest late reads/dual-bank aliases, cross-engine actual "
         "stream restores, and reset retention");
    return 0;
}
