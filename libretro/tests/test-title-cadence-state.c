/* SPDX-License-Identifier: GPL-2.0-or-later */
static unsigned instruction_policy;
static void libretro_instruction_clock_set_fps(unsigned fps) { instruction_policy=fps; }
#include "qemu/osdep.h"
#include <retro_atomic.h>
#include "migration/vmstate.h"
#include "migration/qemu-file.h"
#include "qapi/error.h"
#include "qobject/json-writer.h"
#include "ui/libretro-cadence.h"
#define LR_FRAME_NS_NUM 50050000LL
#define LR_VBLANK_LEAD_NS 1000000LL
static unsigned lr_frame_grid_fps, lr_guest_grid_fps;
static int64_t lr_vblank_next_vt, lr_frame_end_vt;
static int32_t lr_vblank_rem, lr_frame_rem, lr_audio_rem;
static bool lr_frame_rebase, doa3_clock_recover;
static retro_atomic_int_t lr_effective_fps;
/* SCHEMA */
/* Only JSON diagnostics are stubbed; VMState and QEMUFile remain real. */
/* DIAGNOSTICS */
static const VMStateDescription baseline = {
    .name = "libretro-frame",
    .version_id = 1,
    .minimum_version_id = 1,
    .fields = (const VMStateField[]){ VMSTATE_INT64(end_vt, LRFrameState),
                                      VMSTATE_INT32(frame_rem, LRFrameState),
                                      VMSTATE_INT32(audio_rem, LRFrameState),
                                      VMSTATE_END_OF_LIST() }
};
static uint8_t bytes[1024];
static size_t save(const VMStateDescription *schema)
{
    QEMUFile f;
    Error *err = NULL;
    qemu_file_init_output(&f, bytes, sizeof(bytes));
    assert(!vmstate_save_state(&f, schema, &lr_frame_state, NULL, &err) &&
           !err);
    qemu_put_byte(&f, 0);
    return qemu_file_transferred(&f);
}
static bool load(const VMStateDescription *schema, size_t n)
{
    QEMUFile f;
    Error *err = NULL;
    qemu_file_init_input(&f, bytes, n);
    int ret = vmstate_load_state(&f, schema, &lr_frame_state, 1, &err);
    bool ok =
        !ret && !qemu_file_get_error(&f) && qemu_file_transferred(&f) == n - 1;
    error_free(err);
    return ok;
}
int main(void)
{
    unsigned cases = 0;
    uint8_t legacy[1024];
    for (int frame = 0; frame < 3; frame++)
        for (int audio = 0; audio < 5; audio++) {
            lr_frame_state = (LRFrameState){ .end_vt = 1000000000,
                                             .frame_rem = frame,
                                             .audio_rem = audio };
            size_t n = save(&baseline);
            assert(n == 17);
            memcpy(legacy, bytes, n);
            lr_frame_grid_fps = lr_guest_grid_fps = 120;
            lr_frame_rem = 8;
            lr_audio_rem = 14;
            lr_vblank_rem = 8;
            lr_vblank_next_vt = 123;
            lr_frame_state.cadence_loaded = true;
            assert(load(&vmstate_lr_frame, n));
            assert(!lr_frame_grid_fps && !lr_guest_grid_fps && !instruction_policy);
            assert(lr_frame_rem == frame * 3 && lr_audio_rem == audio * 3 &&
                   lr_frame_end_vt == 1000000000);
            assert(save(&vmstate_lr_frame) == n && !memcmp(bytes, legacy, n));
            assert(load(&baseline, n));
            cases++;
        }
    VMStateDescription v1_cadence = vmstate_lr_frame_cadence;
    v1_cadence.version_id = 1;
    const VMStateDescription *v1_subsections[] = { &v1_cadence, NULL };
    VMStateDescription v1_frame = vmstate_lr_frame;
    v1_frame.subsections = v1_subsections;
    const unsigned modes[] = { 0, 60, 90, 120 };
    for (unsigned mode = 0; mode < 4; mode++)
      for (unsigned guest = 0; guest < 4; guest++)
        for (int frame = 0; frame < 9; frame++)
            for (int audio = 0; audio < 15; audio++) {
                lr_frame_end_vt = 2000000000;
                lr_frame_grid_fps = modes[mode];
                lr_guest_grid_fps = modes[guest];
                lr_frame_rem = frame;
                lr_audio_rem = audio;
                lr_vblank_rem = (frame + 1) % 9;
                lr_vblank_next_vt = 2010000000;
                size_t n = save(&vmstate_lr_frame);
                assert(n > 17);
                memcpy(legacy, bytes, n);
                /* An old reader must reject the extension rather than consume
                 * partial state. */
                assert(!load(&baseline, n));
                memcpy(bytes, legacy, n);
                assert(!load(&v1_frame, n));
                memcpy(bytes, legacy, n);
                lr_frame_grid_fps = lr_guest_grid_fps = 0;
                lr_frame_rem = lr_audio_rem = lr_vblank_rem = 0;
                lr_vblank_next_vt = 0;
                memset(&lr_frame_state, 0xa5, sizeof(lr_frame_state));
                assert(load(&vmstate_lr_frame, n));
                assert(lr_frame_grid_fps == modes[mode] &&
                       lr_guest_grid_fps == modes[guest] && instruction_policy == modes[guest]);
                assert(lr_frame_rem == frame && lr_audio_rem == audio &&
                       lr_vblank_rem == (frame + 1) % 9 &&
                       lr_vblank_next_vt == 2010000000);
                assert(save(&vmstate_lr_frame) == n &&
                       !memcmp(bytes, legacy, n));
                cases++;
            }
    /* Version-1 extended streams remain readable for their original grids. */
    for (unsigned mode = 1; mode < 4; mode++) {
        lr_frame_grid_fps = lr_guest_grid_fps = modes[mode];
        size_t n = save(&v1_frame);
        lr_frame_grid_fps = lr_guest_grid_fps = 0;
        assert(load(&vmstate_lr_frame, n));
        assert(lr_frame_grid_fps == modes[mode] && lr_guest_grid_fps == modes[mode] && instruction_policy == modes[mode]);
        cases++;
    }
    printf(
        "Title cadence streams: %u actual VMState round trips, byte-identical "
        "legacy writes and explicit old-reader rejection PASS\n",
        cases);
}
