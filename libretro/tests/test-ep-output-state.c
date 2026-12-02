/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "qemu/osdep.h"
#include "migration/vmstate.h"
#include "migration/qemu-file.h"
#include "qemu/error-report.h"
#include "qapi/error.h"
#include "qobject/json-writer.h"
#include "hw/xbox/mcpx/apu/apu_int.h"
#include "hw/xbox/mcpx/apu/sample.h"
#include "libretro/dsp-ownership.h"
static unsigned fences, resets;
void lr_dsp_ownership_fence(unsigned reason)
{
    assert(reason == LR_DSP_FENCE_STATE);
    fences++;
}
void mcpx_apu_dsp_post_silence(MCPXAPUState *d)
{
    (void)d;
}
static void mcpx_apu_reset_locked(MCPXAPUState *d)
{
    (void)d;
    resets++;
}
static int64_t restored_deadline;
static unsigned rearmed;
void timer_mod_ns(QEMUTimer *timer, int64_t deadline)
{
    (void)timer;
    restored_deadline = deadline;
}
void mcpx_apu_dsp_sync_regs(MCPXAPUState *d) { (void)d; }
static void apu_tick_rearm(MCPXAPUState *d) { (void)d; rearmed++; }
#include "ep-output-schema.inc"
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

#define CHECK(x)                                                            \
    do {                                                                    \
        if (!(x)) {                                                         \
            fprintf(stderr, "EP output state line %u: %s\n", __LINE__, #x); \
            exit(1);                                                        \
        }                                                                   \
    } while (0)

static uint8_t bytes[8 * 1024 * 1024];
static int16_t samples[16384 * 6];
static MCPXAPUState source, target;
static size_t save_output(const VMStateDescription *schema)
{
    QEMUFile f;
    Error *err = NULL;
    qemu_file_init_output(&f, bytes, sizeof(bytes));
    CHECK(!vmstate_save_state(&f, schema, &source, NULL, &err) && !err);
    qemu_put_byte(&f, 0);
    size_t n = qemu_file_transferred(&f);
    CHECK(!qemu_fclose(&f));
    return n;
}
static bool read_output(const VMStateDescription *schema, size_t n,
                        unsigned version)
{
    QEMUFile f;
    Error *err = NULL;
    CHECK(!mcpx_apu_pre_load(&target));
    qemu_file_init_input(&f, bytes, n);
    int result = vmstate_load_state(&f, schema, &target, version, &err);
    bool complete = !result && !qemu_file_get_error(&f) &&
                    qemu_file_transferred(&f) == n - 1;
    if (err)
        error_free(err);
    qemu_fclose(&f);
    return complete;
}
static int legacy_pre_save(void *opaque)
{
    MCPXAPUState *d = opaque;
    d->saved_output.frames = mcpx_apu_monitor_save(
        d->saved_output.samples, 2048, &d->saved_output.ahead);
    return 0;
}
static void queue(unsigned frames)
{
    for (unsigned i = 0; i < frames * 2; i++)
        samples[i] = (int16_t)(i * 13 + 7);
    mcpx_apu_monitor_restore(samples, frames, frames / 32);
    source.next_tick_ns = 1234567;
    source.tick_rem = 2;
    source.ep_frame_div = 123;
}
static void check_queue(unsigned frames, bool tail)
{
    CHECK(target.saved_output.loaded &&
          target.saved_output.tail_loaded == tail);
    CHECK(target.saved_output.frames == frames &&
          target.saved_output.ahead == frames / 32);
    CHECK(!memcmp(target.saved_output.samples, samples,
                  frames * 2 * sizeof(*samples)));
    CHECK(target.next_tick_ns == 1234567 && target.tick_rem == 2 &&
          target.ep_frame_div == 123);
}
static void source_tag_tests(const VMStateDescription *legacy)
{
    for (unsigned saved_aci=0;saved_aci<3;saved_aci++)
        for(unsigned selected_aci=0;selected_aci<3;selected_aci++)
            for(unsigned tail=0;tail<2;tail++) {
                unsigned frames=tail?4096:1024;
                mcpx_apu_monitor_select_aci(saved_aci);
                queue(frames);
                size_t n=save_output(&vmstate_mcpx_apu_output);
                CHECK(read_output(&vmstate_mcpx_apu_output,n,4));
                CHECK(target.saved_output.aci == (saved_aci == MCPX_AUDIO_AC97_PCM));
                CHECK(target.saved_output.analog == (saved_aci == MCPX_AUDIO_AC97_ANALOG));
                mcpx_apu_monitor_select_aci(selected_aci);
                CHECK(!mcpx_apu_post_load(&target,1));
                const int16_t *p;size_t available=libretro_audio_read_begin(&p);
                if(saved_aci==selected_aci) {
                    CHECK(available==frames && !memcmp(p,samples,frames*4));
                } else {
                    CHECK(available==64);
                    for(unsigned i=0;i<128;i++)CHECK(!p[i]);
                }
                CHECK(restored_deadline==target.next_tick_ns && !rearmed);
            }
    mcpx_apu_monitor_select_aci(false);queue(1024);
    size_t n=save_output(legacy);
    target.saved_output.aci=true;
    target.saved_output.analog=true;
    CHECK(read_output(&vmstate_mcpx_apu_output,n,4));
    CHECK(!target.saved_output.aci && !target.saved_output.analog);
    mcpx_apu_monitor_select_aci(true);
    CHECK(!mcpx_apu_post_load(&target,1));
    const int16_t *p;CHECK(libretro_audio_read_begin(&p)==64);
    mcpx_apu_monitor_select_aci(false);
    puts("PASS actual source-tag streams:18 APU/raw/analog same/cross-source restores, legacy default, preference and timer phase");
}
static void surround_stream_tests(const VMStateDescription *legacy)
{
    const unsigned formats[][4] = {
        {0,2,1,6}, {0,2,1,2}, {1,6,0,2}, {1,2,0,2},
        {1,6,1,6}, {1,2,1,2}, {1,6,1,2}, {1,2,1,6}
    };
    for (unsigned f=0;f<sizeof(formats)/sizeof(*formats);f++) {
        for (unsigned tail=0;tail<3;tail++) {
            unsigned frames=tail==2?16384:tail?12000:1024;
            CHECK(libretro_audio_configure_gp51(formats[f][0],formats[f][1]==6));
            mcpx_apu_monitor_select_aci(MCPX_AUDIO_APU);
            for(unsigned i=0;i<frames*formats[f][1];i++) samples[i]=(int16_t)(i*67+11);
            mcpx_apu_monitor_restore(samples,frames,0);
            if(frames==16384) CHECK(!mcpx_apu_monitor_begin(32));
            source.next_tick_ns=1234567; source.tick_rem=2; source.ep_frame_div=123;
            size_t n=save_output(&vmstate_mcpx_apu_output);
            memset(target.saved_output.samples,0x5a,sizeof(target.saved_output.samples));
            CHECK(read_output(&vmstate_mcpx_apu_output,n,4));
            CHECK(target.saved_output.gp51==formats[f][0]);
            CHECK(target.saved_output.channels==formats[f][1]);
            CHECK(libretro_audio_configure_gp51(formats[f][2],formats[f][3]==6));
            CHECK(!mcpx_apu_post_load(&target,1));
            const int16_t *p;size_t available=libretro_audio_read_begin(&p);
            if(formats[f][0]==formats[f][2] && formats[f][1]==formats[f][3]) {
                CHECK(available==frames && !memcmp(p,samples,frames*formats[f][1]*2));
            } else {
                CHECK(available==64);
                for(unsigned i=0;i<available*formats[f][3];i++) CHECK(!p[i]);
            }
            CHECK(restored_deadline==1234567 && !rearmed);
            if(formats[f][0]) CHECK(!read_output(legacy,n,4));
        }
    }
    CHECK(libretro_audio_configure_gp51(false,false));
    puts("PASS actual GP51 streams:24 same/cross-source/layout restores, exact6-channel saturated tail, classic fallback and old-reader rejection");
}

int main(void)
{
    Error *err = NULL;
    mcpx_apu_monitor_init(&source, &err);
    CHECK(!err);
    /* Frozen output-v4 field order and lengths, independent of the current
     * parent descriptor. Nested voice-filter formats are unchanged here. */
    VMStateDescription legacy = {
        .name = "mcpx-apu/output",
        .version_id = 4,
        .minimum_version_id = 1,
        .pre_save = legacy_pre_save,
        .post_load = mcpx_apu_output_post_load,
        .fields =
            (VMStateField[]){
                VMSTATE_INT64(next_tick_ns, MCPXAPUState),
                VMSTATE_INT32(tick_rem, MCPXAPUState),
                VMSTATE_INT32(ep_frame_div, MCPXAPUState),
                VMSTATE_UINT32(saved_output.ahead, MCPXAPUState),
                VMSTATE_UINT32(saved_output.frames, MCPXAPUState),
                {
                    .name = "saved_output.samples",
                    .num = 4096,
                    .size = sizeof(int16_t),
                    .info = &vmstate_info_int16,
                    .flags = VMS_ARRAY,
                    .offset = offsetof(MCPXAPUState, saved_output.samples),
                },
                VMSTATE_STRUCT_ARRAY(
                    vp.filters, MCPXAPUState, MCPX_HW_MAX_VOICES, 1,
                    vmstate_vp_voice_filter, MCPXAPUVoiceFilter),
                VMSTATE_INT32(vp.hrtf.current_entry, MCPXAPUState),
                VMSTATE_BUFFER_UNSAFE(
                    vp.hrtf.entries, MCPXAPUState, 1,
                    sizeof(((MCPXAPUVPState *)0)->hrtf.entries)),
                VMSTATE_END_OF_LIST() },
    };
    for (unsigned version = 1; version <= 4; version++)
        for (unsigned frames = 0; frames <= 2048; frames += 1024) {
            legacy.version_id = version;
            queue(frames);
            size_t n = save_output(&legacy);
            memset(&target, 0xa7, sizeof(target));
            CHECK(read_output(&vmstate_mcpx_apu_output, n, version));
            check_queue(frames, false);
        }
    /* Ordinary current states retain exact legacy bytes and reader scope. */
    queue(1024);
    legacy.version_id = 4;
    size_t old_n = save_output(&legacy);
    uint8_t *old = malloc(old_n);
    CHECK(old);
    memcpy(old, bytes, old_n);
    size_t new_n = save_output(&vmstate_mcpx_apu_output);
    CHECK(old_n == new_n && !memcmp(old, bytes, new_n));
    free(old);
    CHECK(read_output(&legacy, new_n, 4));
    check_queue(1024, false);
    /* Burst tails are actual nested subsections, parsed before parent
     * post_load. */
    const unsigned sizes[] = { 2049, 4096, 16384 };
    for (unsigned i = 0; i < ARRAY_SIZE(sizes); i++) {
        queue(sizes[i]);
        size_t n = save_output(&vmstate_mcpx_apu_output);
        memset(&target, 0xa7, sizeof(target));
        CHECK(read_output(&vmstate_mcpx_apu_output, n, 4));
        check_queue(sizes[i], true);
        CHECK(!read_output(&legacy, n, 4));
        CHECK(!read_output(&vmstate_mcpx_apu_output, n - 100, 4));
    }
    /* A legacy header cannot promise an unsaved tail over a live destination.
     */
    queue(2048);
    size_t n = save_output(&legacy);
    bytes[20] = 0;
    bytes[21] = 0;
    bytes[22] = 0x10;
    bytes[23] = 0;
    target.saved_output.tail_loaded = true;
    CHECK(!read_output(&vmstate_mcpx_apu_output, n, 4));
    CHECK(!target.saved_output.tail_loaded && fences && resets);
    source_tag_tests(&legacy);
    surround_stream_tests(&legacy);
    mcpx_apu_monitor_finalize(&source);
    puts("PASS actual output VMState/QEMUFile:12 legacy v1-v4 loads, exact "
         "ordinary bytes/old reader,3 burst tails/old-reader "
         "rejection/truncations, absent-tail live default");
    return 0;
}
