/* All-owner logical adoption. No mutation until the caller reserves every map.
 * Plans and mapped pages never survive a stopped-CPU invocation. */
#ifndef XEMU_DOA3_ADOPTION_H
#define XEMU_DOA3_ADOPTION_H
#include "xemu-doa3-fps.h"
#include "xemu-doa3-hair.h"
#include "xemu-doa3-select.h"
#include "xemu-doa3-reticle.h"
#include "xemu-doa3-crowd.h"
#include "xemu-doa3-wind.h"
#include "xemu-doa3-wind-scene.h"
#include "xemu-doa3-wind-wisps.h"
#include "xemu-doa3-snow.h"
#include "xemu-doa3-particles.h"
#include "xemu-doa3-blizzard.h"
#include "xemu-doa3-snowfall.h"
#include "xemu-doa3-checkpoint.h"
#include "xemu-doa3-contact.h"
#include "xemu-doa3-tank.h"
#include "xemu-doa3-iron.h"
#include "xemu-doa3-glass.h"
#include "xemu-doa3-fog.h"
#include "xemu-doa3-genra.h"
#include "xemu-doa3-blink.h"
#include "xemu-doa3-debris.h"
#include "xemu-doa3-bubble.h"
#include "xemu-doa3-radial.h"
#define DOA3_COUNT(a) (sizeof(a) / sizeof((a)[0]))
/* A fresh camera install and a fresh KO/winner install occupy different scenes.
 * Count the actual pair before appending either plan. A legacy KO cleanup
 * crossing the first camera install commits natively first, then the next
 * completed-frame transaction may install the requested camera clock. */
#define DOA3_SCENE_BYTES DOA3_MODE4_BYTES
_Static_assert(DOA3_MODE4_RETAINED_BYTES + DOA3_KO_BYTES <= DOA3_SCENE_BYTES,
               "retained camera plus complete KO owner fits scene ceiling");
_Static_assert(DOA3_MODE4_RETAINED_BYTES + DOA3_KO_NATIVE_BYTES +
               DOA3_WAIT_MAX_BYTES - DOA3_WAIT_BYTES <= DOA3_SCENE_BYTES,
               "winner upgrade plus retained scene cleanup fits scene ceiling");
/* Stage recipes are mutually exclusive under the stopped-CPU immutable stage
 * tuple: Ice Cave37 owns particles; Snow44 owns snowfall and terrain. Every
 * inactive recipe still emits its native CALL/source operand intents. */
#define DOA3_STAGE_BYTES \
    ((DOA3_PARTICLE_BYTES + DOA3_SNOWFALL_NATIVE_BYTES + DOA3_SNOWTERRAIN_NATIVE_BYTES + DOA3_BLIZZARD_NATIVE_BYTES) > \
     (DOA3_SNOWFALL_BYTES + DOA3_SNOWTERRAIN_BYTES + DOA3_PARTICLE_NATIVE_BYTES + DOA3_BLIZZARD_BYTES) ? \
      (DOA3_PARTICLE_BYTES + DOA3_SNOWFALL_NATIVE_BYTES + DOA3_SNOWTERRAIN_NATIVE_BYTES + DOA3_BLIZZARD_NATIVE_BYTES) : \
      (DOA3_SNOWFALL_BYTES + DOA3_SNOWTERRAIN_BYTES + DOA3_PARTICLE_NATIVE_BYTES + DOA3_BLIZZARD_BYTES))
/* Source-derived upper bound, including mutually exclusive stage recipes. */
/* Exact typed packet ceilings. Tests sum every variable-size packet and
 * source operand independently; retained native bodies remain covered by guards.
 * These are byte ceilings, not number-of-intents times a maximum packet size. */
enum {
    DOA3_COMMAND_WORD_BYTES = 734,
    DOA3_FOLLOW_BYTES = 336,
    DOA3_AMBIENT_BYTES = 54,
    DOA3_HAIR_BYTES = 84,
    DOA3_BLEND_BYTES = 443,
    DOA3_WIND_BYTES = 50,
    DOA3_SNOW_AMBIENT_BYTES = 73,
    DOA3_WIND_SCENE_BYTES = 76,
    DOA3_WIND_WISPS_BYTES = 55,
    DOA3_CAMERA_BYTES = 158, /* thirty operands, nine data words, two byte endpoints */
    DOA3_CROWD_BYTES = 16, /* two copies of 2+4+2 */
    /* Kind3 is invariant: eleven changing source words, helper14+12,
     * and six two-byte phase rebases. Tests prove all three rate values. */
    DOA3_RETICLE_BYTES = 82,
    DOA3_ADOPTION_BYTES =
        DOA3_STAGE_BYTES + DOA3_SCENE_BYTES + 128 + 6 * DOA3_COMMAND_SITES + DOA3_COMMAND_GATES +
        DOA3_COMMAND_WORD_BYTES + 2 * DOA3_COMMAND_STATE_WRITES +
        DOA3_CAMERA_BYTES + DOA3_RETICLE_BYTES +
        DOA3_LOCOMOTION_BYTES + DOA3_WAIT_BYTES + DOA3_CROWD_BYTES + DOA3_WIND_BYTES +
        DOA3_WIND_SCENE_BYTES + DOA3_SNOW_AMBIENT_BYTES + DOA3_WIND_WISPS_BYTES +
        DOA3_CLOTH_MAX_WRITES * DOA3_CLOTH_PARAMETER_BYTES +
        DOA3_FOLLOW_BYTES + DOA3_AMBIENT_BYTES + DOA3_HAIR_BYTES + DOA3_BLEND_BYTES
};
_Static_assert(DOA3_ADOPTION_BYTES < 8192, "bounded half-full adoption index");
_Static_assert((unsigned)DOA3_CONTACT_INSTALL_BYTES +
               (unsigned)DOA3_CAMERA_PERIOD_INSTALL_BYTES <= (unsigned)DOA3_ADOPTION_BYTES,
               "standalone contact and camera owners fit existing adoption workspace");
_Static_assert((unsigned)DOA3_TANK_BYTES <= (unsigned)DOA3_ADOPTION_BYTES &&
               (unsigned)DOA3_CLOTH_TICK_BYTES <= (unsigned)DOA3_ADOPTION_BYTES &&
               (unsigned)DOA3_IRON_INSTALL_BYTES <= (unsigned)DOA3_ADOPTION_BYTES &&
               (unsigned)DOA3_GLASS_INSTALL_BYTES <= (unsigned)DOA3_ADOPTION_BYTES &&
               (unsigned)DOA3_FOG_INSTALL_BYTES <= (unsigned)DOA3_ADOPTION_BYTES &&
               (unsigned)DOA3_GENRA_BYTES <= (unsigned)DOA3_ADOPTION_BYTES &&
               (unsigned)DOA3_BLINK_BYTES <= (unsigned)DOA3_ADOPTION_BYTES,
               "individual visual and physics owners fit existing adoption workspace");
/* Independent immutable epochs can share one native transaction after ordinary
 * cleanup. This is their complete union, without relying on stage exclusion. */
_Static_assert((unsigned)DOA3_TANK_BYTES + DOA3_CLOTH_TICK_BYTES +
               DOA3_IRON_INSTALL_BYTES + DOA3_GLASS_INSTALL_BYTES +
               DOA3_FOG_INSTALL_BYTES + DOA3_GENRA_BYTES + DOA3_BLINK_BYTES +
               DOA3_DEBRIS_INSTALL_BYTES + DOA3_BUBBLE_INSTALL_BYTES +
               DOA3_OSCILLATOR_BYTES + DOA3_RADIAL_BYTES <=
               (unsigned)DOA3_ADOPTION_BYTES,
               "complete immutable epoch union fits existing adoption workspace");
typedef struct Doa3AdoptionByte {
    uint32_t address;
    uint8_t value;
    bool code, changed;
} Doa3AdoptionByte;
typedef struct Doa3AdoptionPlan {
    Doa3Read read;
    void *opaque;
    unsigned count, changed, effective_fps, rate;
    uint16_t index[16384];
    bool failed, overlay, full_overlay, code, stage_valid;
    uint8_t stage_tuple[4];
    Doa3AdoptionByte bytes[DOA3_ADOPTION_BYTES];
    Doa3WaveClock water, snow;
} Doa3AdoptionPlan;
static const uint32_t doa3_adoption_stage_addresses[4] = {
    0x48e611, 0x484d74, 0x484d75, 0x8688f8
};
/* Snapshot every byte which selects mutually exclusive stage recipes. Reads
 * remain ordinary RAM reads; subsequent observations must match the snapshot. */
static bool doa3_adoption_stage_check(Doa3AdoptionPlan *p)
{
    uint8_t observed[4];
    for(unsigned i=0;i<4;i++)
        if(!p->read(p->opaque,doa3_adoption_stage_addresses[i],&observed[i],1))return false;
    if(p->stage_valid)return !memcmp(observed,p->stage_tuple,4);
    memcpy(p->stage_tuple,observed,4);p->stage_valid=true;return true;
}
static bool doa3_adoption_read(void *opaque, uint32_t address, void *data,
                               unsigned size)
{
    Doa3AdoptionPlan *p = opaque;
    if (!p->read(p->opaque, address, data, size))
        return false;
    if(p->stage_valid)for(unsigned i=0;i<4;i++) {
        uint32_t a=doa3_adoption_stage_addresses[i];
        if(a>=address && a-address<size && ((uint8_t*)data)[a-address]!=p->stage_tuple[i])
            return false;
    }
    if (p->full_overlay) {
        /* Independent final-image validation: migration planners still use
         * the scalar-only overlay below and see every owner's old domain. */
        for (unsigned b = 0; b < size; b++) {
            uint32_t a = address + b;
            unsigned slot = (a * UINT32_C(2654435761)) & 16383;
            while (p->index[slot] && p->bytes[p->index[slot] - 1].address != a)
                slot = (slot + 1) & 16383;
            if (p->index[slot])
                ((uint8_t *)data)[b] = p->bytes[p->index[slot] - 1].value;
        }
        return true;
    }
    if (!p->overlay)
        return true;
    /* Overlay only future global scalars. Each owner's old code/data domain
     * remains visible while it computes its migration. */
    for (unsigned b = 0; b < size; b++) {
        uint32_t a = address + b;
        if (!(a == 0x2fd55c || a == 0x480d5e ||
              (a >= 0x2fd558 && a < 0x2fd55c) ||
              (a >= 0x30a420 && a < 0x30a424) || a == 0x48e613))
            continue;
        for (unsigned i = 0; i < p->count; i++)
            if (p->bytes[i].address == a)
                ((uint8_t *)data)[b] = p->bytes[i].value;
    }
    return true;
}
static bool doa3_adoption_command_code(uint32_t a)
{
    if ((a >= DOA3_COMMAND_SCALE_ADDRESS &&
         a < DOA3_COMMAND_SCALE_ADDRESS + 4) ||
        (a >= DOA3_COMMAND_AGE_LIMIT_ADDRESS &&
         a < DOA3_COMMAND_AGE_LIMIT_ADDRESS + 2))
        return true;
    for (unsigned i = 0; i < DOA3_COMMAND_SITES; i++)
        if ((a >= doa3_command_sib[i] && a < doa3_command_sib[i] + 2) ||
            (a >= doa3_command_magic[i] && a < doa3_command_magic[i] + 4))
            return true;
    for (unsigned i = 0; i < DOA3_COMMAND_GATES; i++)
        if (a == doa3_command_gates[i].address)
            return true;
    for (unsigned i = 0; i < DOA3_COMMAND_WORDS; i++)
        if (a >= doa3_command_words[i].address &&
            a < doa3_command_words[i].address + doa3_command_words[i].size)
            return true;
    return false;
}
static void doa3_adoption_write(void *opaque, uint32_t address,
                                const void *data, unsigned size)
{
    Doa3AdoptionPlan *p = opaque;
    const uint8_t *bytes = data;
    if (p->failed || size > UINT32_MAX - address) {
        p->failed = true;
        return;
    }
    uint8_t old[128];
    if (size > sizeof(old) || !p->read(p->opaque, address, old, size)) {
        p->failed = true;
        return;
    }
    for (unsigned b = 0; b < size; b++) {
        uint32_t a = address + b;
        bool code = p->code || doa3_adoption_command_code(a);
        unsigned slot = (a * UINT32_C(2654435761)) & 16383;
        while (p->index[slot] && p->bytes[p->index[slot] - 1].address != a)
            slot = (slot + 1) & 16383;
        if (p->index[slot]) {
            const Doa3AdoptionByte *prior = &p->bytes[p->index[slot] - 1];
            if (prior->value != bytes[b] || prior->code != code)
                p->failed = true;
            continue;
        }
        if (p->count == DOA3_ADOPTION_BYTES) {
            p->failed = true;
            return;
        }
        bool changed = old[b] != bytes[b];
        p->index[slot] = p->count + 1;
        p->bytes[p->count++] = (Doa3AdoptionByte){ a, bytes[b], code, changed };
        p->changed += changed;
    }
}
static void doa3_adoption_word(Doa3AdoptionPlan *p, uint32_t a, uint32_t v,
                               unsigned n, bool code)
{
    uint8_t bytes[4] = { v, v >> 8, v >> 16, v >> 24 };
    p->code = code;
    doa3_adoption_write(p, a, bytes, n);
    p->code = false;
}
/* Return a data domain, not frontend OFF/exact-60 policy. Special native0.3
 * is explicit. Never infer ownership from a lone denominator or stale key. */
static bool doa3_adoption_domain(Doa3Read read, void *opaque, unsigned *domain)
{
    Doa3AdoptionPlan p = { .read = read, .opaque = opaque };
    uint8_t rate;
    if (!read(opaque, 0x2fd55c, &rate, 1))
        return false;
    bool ordinary = doa3_fps_apply_verified(doa3_adoption_read,
                                            doa3_adoption_write, &p, 60);
    if (p.failed)
        return false;
    if (ordinary || p.changed) {
        *domain = rate;
        return true;
    }
    uint8_t timer, fractional, phase, dash[2], step[4], desired[4];
    if (rate != 60 || !read(opaque, 0x480d5e, &timer, 1) || timer != 60 ||
        !read(opaque, 0x48e613, &fractional, 1) || fractional > 1 ||
        !read(opaque, 0x85ceae, &phase, 1) || phase >= 60 ||
        !read(opaque, 0x3393bf, dash, 1) ||
        !read(opaque, 0x3393cb, dash + 1, 1) || dash[0] != 16 ||
        dash[1] != 16 || doa3_command_rate(read, opaque) != 60 ||
        !read(opaque, 0x2fd558, step, 4) ||
        !read(opaque, 0x30a420, desired, 4) ||
        !((doa3_fps_u32(step) == 0x3e99999a &&
           (doa3_fps_u32(desired) == 0x3e99999a ||
            doa3_fps_u32(desired) == 0x3f800000)) ||
          (doa3_fps_u32(step) == 0x3f800000 &&
           doa3_fps_u32(desired) == 0x3e99999a)))
        return false;
    *domain = 60;
    return true;
}
static bool doa3_adoption_sources(Doa3Read read, void *opaque)
{
    return doa3_fps_supported(read, opaque) &&
           doa3_camera_supported(read, opaque) &&
           doa3_follow_supported(read, opaque) &&
           doa3_ambient_supported(read, opaque) &&
           doa3_hair_supported(read, opaque) &&
           doa3_select_supported(read, opaque) &&
           doa3_reticle_supported(read, opaque) &&
           doa3_crowd_supported(read, opaque) &&
           doa3_wind_supported(read, opaque) &&
           doa3_wind_scene_supported(read, opaque) &&
           doa3_snow_supported(read, opaque) &&
           doa3_snowfall_supported(read, opaque) &&
           doa3_blizzard_supported(read, opaque) &&
           doa3_snowterrain_supported(read, opaque) &&
           doa3_wind_wisps_supported(read, opaque) &&
           doa3_cloth_supported(read, opaque) &&
           doa3_cloth_tick_supported(read, opaque) &&
           doa3_particle_supported(read, opaque) &&
           doa3_ko_supported(read, opaque) &&
           doa3_contact_supported(read, opaque) &&
           doa3_tank_supported(read, opaque) &&
           doa3_iron_supported(read, opaque) &&
           doa3_glass_supported(read, opaque) &&
           doa3_fog_supported(read, opaque) &&
           doa3_debris_supported(read, opaque) &&
           doa3_bubble_supported(read, opaque) &&
           /* Radial validates the full oscillator and Genra dependency chain. */
           doa3_radial_supported(read, opaque) &&
           doa3_blink_supported(read, opaque) &&
           doa3_checkpoint_immutable(read, opaque);
}
static bool doa3_adoption_prepare(Doa3Read read, void *opaque, unsigned fps,
                                  Doa3AdoptionPlan *p)
{
    bool cleanup_retry = false;
retry_scene_cleanup:
    memset(p, 0, sizeof(*p));
    p->read = read;
    p->opaque = opaque;
    unsigned domain;
    if (!doa3_adoption_stage_check(p) || (fps && fps != 60 && fps != 90 && fps != 120) ||
        !doa3_adoption_domain(read, opaque, &domain))
        return false;
    bool preparing_debris, preparing_bubble, preparing_oscillator, preparing_radial;
    if (!doa3_debris_preparing(read, opaque, fps, &preparing_debris) ||
        !doa3_bubble_preparing(read, opaque, fps, &preparing_bubble) ||
        !doa3_oscillator_preparing(read, opaque, fps, &preparing_oscillator) ||
        !doa3_radial_preparing(read, opaque, fps, &preparing_radial))
        return false;
    bool preparing_blink;
    if (!doa3_blink_preparing(read, opaque, fps, &preparing_blink))
        return false;
    bool preparing_genra;
    if (!doa3_genra_preparing(read, opaque, fps, &preparing_genra))
        return false;
    bool preparing_fog;
    if (!doa3_fog_preparing(read, opaque, fps, &preparing_fog))
        return false;
    bool preparing_glass;
    if (!doa3_glass_preparing(read, opaque, fps, &preparing_glass))
        return false;
    bool preparing_iron;
    if (!doa3_iron_preparing(read, opaque, fps, &preparing_iron))
        return false;
    bool preparing_cloth, cloth_installed, cloth_hooked;
    if (!doa3_cloth_tick_preparing(read, opaque, fps, &preparing_cloth) ||
        !doa3_cloth_tick_profile(read, opaque, &cloth_installed, &cloth_hooked))
        return false;
    bool preparing_tank;
    if (!doa3_tank_preparing(read, opaque, fps, &preparing_tank))
        return false;
    Doa3TankPlan tank;
    if (!doa3_tank_plan(read, opaque, false, &tank))
        return false;
    bool preparing_contact;
    if (!doa3_contact_preparing(read, opaque, fps, &preparing_contact))
        return false;
    bool preparing_period;
    if (!doa3_camera_period_preparing(read, opaque, fps, &preparing_period))
        return false;
    bool preparing_wait;
    if (!doa3_wait_preparing(read, opaque, fps, &preparing_wait))
        return false;
    bool preparing_reset;
    if (!doa3_mode4_reset_preparing(read, opaque, fps, &preparing_reset))
        return false;
    bool preparing_ready;
    if (!doa3_ready_preparing(read, opaque, fps, &preparing_ready))
        return false;
    /* Reset admission precedes UI admission, so independent fresh packets
     * never compete with the305-byte first camera install. */
    bool install_ready = preparing_ready && !preparing_reset;
    bool native_preparation = preparing_wait || preparing_reset ||
                              preparing_ready || preparing_contact ||
                              preparing_period || preparing_tank ||
                              preparing_cloth || preparing_iron || preparing_glass ||
                              preparing_genra || preparing_blink || preparing_fog ||
                              preparing_debris || preparing_bubble ||
                              preparing_oscillator || preparing_radial;
    bool accepted = doa3_fps_apply_verified_mode(doa3_adoption_read,
                       doa3_adoption_write, p, native_preparation ? 0 : fps, true);
    p->effective_fps = accepted && !native_preparation ? fps : 0;
    p->rate = p->effective_fps == 90 || p->effective_fps == 120 ?
                  p->effective_fps :
                  60;
    Doa3CommandStatePlan commands;
    Doa3CameraPlan camera;
    Doa3FishClock fish;
    if (!doa3_command_state_plan(read, opaque, p->rate, &commands) ||
        !doa3_camera_plan(read, opaque, p->effective_fps, &camera) ||
        !doa3_fish_values(read, opaque, &fish) ||
        !doa3_wave_values(read, opaque, &p->water) ||
        !doa3_snow_values(read, opaque, &p->snow))
        return false;
    Doa3Mode4Plan mode4;
    if (!doa3_mode4_plan(read, opaque, p->effective_fps, &mode4))
        return false;
    Doa3Mode4Plan reset;
    if (!doa3_mode4_reset_plan(read, opaque, preparing_reset, &reset))
        return false;
    Doa3KoPlan ko;
    if (!doa3_ko_plan(read, opaque, p->effective_fps, &ko))
        return false;
    Doa3ReadyPlan ready;
    if (!doa3_ready_plan(read, opaque, install_ready, &ready))
        return false;
    Doa3WaitPlan waits;
    if (!doa3_wait_plan(read, opaque, preparing_wait ? fps : p->effective_fps,
                       &waits))
        return false;
    unsigned wait_bytes = 0;
    for (unsigned i=0;i<waits.count;i++) wait_bytes += waits.writes[i].size;
    if (wait_bytes > DOA3_WAIT_MAX_BYTES) return false;
    unsigned scene_bytes = 0;
    for (unsigned i=0;i<reset.count;i++) scene_bytes += reset.writes[i].size;
    for (unsigned i=0;i<ready.count;i++) scene_bytes += ready.writes[i].size;
    for (unsigned i=0;i<mode4.count;i++) scene_bytes += mode4.writes[i].size;
    for (unsigned i=0;i<ko.count;i++) scene_bytes += ko.writes[i].size;
    if (wait_bytes > DOA3_WAIT_BYTES)
        scene_bytes += wait_bytes - DOA3_WAIT_BYTES;
    if (scene_bytes > DOA3_SCENE_BYTES) {
        if (cleanup_retry || !fps) return false;
        cleanup_retry = true;
        fps = 0;
        goto retry_scene_cleanup;
    }
    for (unsigned i=0;i<ko.count;i++) {
        if (install_ready && ko.writes[i].address==0x533c3) continue;
        p->code=ko.writes[i].code;
        doa3_adoption_write(p,ko.writes[i].address,ko.writes[i].bytes,
                            ko.writes[i].size);
        p->code=false;
    }
    for (unsigned i=0;i<mode4.count;i++) {
        p->code=mode4.writes[i].code;
        doa3_adoption_write(p,mode4.writes[i].address,mode4.writes[i].bytes,
                            mode4.writes[i].size);
        p->code=false;
    }
    for (unsigned i=0;i<reset.count;i++) {
        p->code=reset.writes[i].code;
        doa3_adoption_write(p,reset.writes[i].address,reset.writes[i].bytes,
                            reset.writes[i].size);
        p->code=false;
    }
    for (unsigned i=0;i<ready.count;i++) {
        p->code=ready.writes[i].code;
        doa3_adoption_write(p,ready.writes[i].address,ready.writes[i].bytes,
                            ready.writes[i].size);
        p->code=false;
    }
    for (unsigned i = 0; i < waits.count; i++) {
        p->code = waits.writes[i].code;
        doa3_adoption_write(p, waits.writes[i].address, waits.writes[i].bytes,
                            waits.writes[i].size);
        p->code = false;
    }
    Doa3LocomotionPlan locomotion;
    if (!doa3_locomotion_plan(read, opaque, p->effective_fps, &locomotion))
        return false;
    for (unsigned i = 0; i < locomotion.count; i++) {
        p->code = true;
        doa3_adoption_write(p, locomotion.writes[i].address,
                            locomotion.writes[i].bytes, locomotion.writes[i].size);
        p->code = false;
    }
    doa3_command_state_apply(doa3_adoption_write, p, &commands);
    doa3_fish_apply(doa3_adoption_write, p, p->effective_fps, &fish);
    for (unsigned i = 0; i < camera.count; i++) {
        const Doa3CameraWrite *w = &camera.writes[i];
        doa3_adoption_word(p, w->address, w->value, w->size, w->code);
    }
    if (p->water.interval != (p->water.active ? p->rate / 6 : 10))
        doa3_adoption_word(p, 0x1048af, p->water.active ? p->rate / 6 : 10, 4,
                           true);
    for (unsigned which = 0; which < 2; which++) {
        const Doa3WaveClock *w = which ? &p->snow : &p->water;
        if (w->active && w->rate != p->rate)
            for (unsigned i = 0; i < 3; i++)
                doa3_adoption_word(
                    p, (which ? 0x871104 : 0x87cd0c) + 4 * i,
                    doa3_wave_coefficients[(p->rate - 60) / 30][i], 4, false);
    }
    bool high = p->rate != 60;
    for (unsigned i = 0; i < DOA3_COUNT(doa3_follow_helpers); i++)
        if (high) {
            p->code = true;
            doa3_adoption_write(p, doa3_follow_helpers[i].address,
                                doa3_follow_helpers[i].bytes, 15);
            p->code = false;
        }
    for (unsigned i = 0; i < DOA3_COUNT(doa3_follow_callers); i++)
        doa3_adoption_word(p, doa3_follow_callers[i].address,
                           high ? doa3_follow_callers[i].patched :
                                  doa3_follow_callers[i].original,
                           4, true);
    uint8_t area, stage, device[4];
    if (!read(opaque, 0x48e611, &area, 1) || area > 1 ||
        !read(opaque, 0x484d74 + area, &stage, 1))
        return false;
    unsigned mode = (p->rate - 60) / 30;
    for (unsigned h = 0; h < 2; h++) {
        unsigned n = h ? DOA3_COUNT(doa3_ambient_helpers) :
                         DOA3_COUNT(doa3_ambient_callers);
        for (unsigned i = 0; i < n; i++) {
            const Doa3AmbientSite *s =
                h ? &doa3_ambient_helpers[i] : &doa3_ambient_callers[i];
            unsigned selected =
                (s->fish ? stage == 0x48 : stage == 0x3a) ? mode : 0;
            if (h && (!selected || (!s->fish && selected != 1)))
                continue;
            p->code = true;
            doa3_adoption_write(p, s->address, s->bytes[h ? 0 : selected],
                                s->size);
            p->code = false;
        }
    }
    if (high && (!read(opaque, 0x1c3390, device, 4) ||
                 doa3_fps_u32(device) != 0x1c0800))
        return false;
    for (unsigned i = 0; i < DOA3_COUNT(doa3_hair_helpers); i++)
        if (high) {
            p->code = true;
            doa3_adoption_write(p, doa3_hair_helpers[i].address,
                                doa3_hair_helpers[i].bytes,
                                doa3_hair_helpers[i].size);
            p->code = false;
        }
    p->code = true;
    doa3_adoption_write(p, 0x42595, doa3_hair_caller[high], 6);
    p->code = false;
    Doa3SelectPlan select;
    if (!doa3_select_plan(read, opaque, p->effective_fps, &select))
        return false;
    for (unsigned i = 0; i < select.count; i++) {
        p->code = true;
        doa3_adoption_write(p, select.address[i], select.bytes[i],
                            select.size[i]);
        p->code = false;
    }
    Doa3ClothPlan cloth;
    if (!doa3_cloth_plan(read, opaque, cloth_hooked ? 0 : p->effective_fps, &cloth))
        return false;
    for (unsigned i = 0; i < cloth.count; i++)
        doa3_adoption_write(p, cloth.writes[i].address, cloth.writes[i].bytes,
                            20);
    p->overlay = true;
    Doa3ReticlePlan reticle;
    Doa3CrowdPlan crowd;
    Doa3WindPlan wind;
    Doa3WindScenePlan scene;
    Doa3SnowAmbientPlan ambient;
    Doa3SnowfallPlan snowfall;
    Doa3BlizzardPlan blizzard;
    Doa3SnowterrainPlan terrain;
    Doa3WindWispsPlan wisps;
    Doa3ParticlePlan particles;
    if (!doa3_reticle_plan(doa3_adoption_read, p, p->effective_fps, &reticle) ||
        !doa3_crowd_plan(doa3_adoption_read, p, p->effective_fps, &crowd) ||
        !doa3_wind_plan(doa3_adoption_read, p, p->effective_fps, &wind) ||
        !doa3_wind_scene_plan(doa3_adoption_read, p, p->effective_fps,
                              &scene) ||
        !doa3_snow_ambient_plan(doa3_adoption_read, p, p->effective_fps,
                                &ambient) ||
        !doa3_snowfall_plan(doa3_adoption_read, p, p->effective_fps, &snowfall) ||
        !doa3_blizzard_plan(doa3_adoption_read, p, p->effective_fps, &blizzard) ||
        !doa3_snowterrain_plan(doa3_adoption_read, p, p->effective_fps, &terrain) ||
        !doa3_wind_wisps_plan(doa3_adoption_read, p, p->effective_fps,
                              &wisps) ||
        !doa3_particle_plan(doa3_adoption_read, p, p->effective_fps,
                            &particles))
        return false;
    p->overlay = false;
    for (unsigned i = 0; i < reticle.count; i++)
        doa3_adoption_word(p, reticle.writes[i].address,
                           reticle.writes[i].value, reticle.writes[i].size,
                           reticle.writes[i].code);
    for (unsigned i = 0; i < crowd.count; i++)
        doa3_adoption_word(p, crowd.writes[i].address, crowd.writes[i].value,
                           crowd.writes[i].size, true);
#define DOA3_COLLECT_PLAN(o)                                                   \
    do {                                                                       \
        for (unsigned i = 0; i < (o).count; i++) {                             \
            p->code = true;                                                    \
            doa3_adoption_write(p, (o).writes[i].address, (o).writes[i].bytes, \
                                (o).writes[i].size);                           \
            p->code = false;                                                   \
        }                                                                      \
    } while (0)
    DOA3_COLLECT_PLAN(wind);
    DOA3_COLLECT_PLAN(scene);
    DOA3_COLLECT_PLAN(ambient);
    DOA3_COLLECT_PLAN(snowfall);
    DOA3_COLLECT_PLAN(blizzard);
    DOA3_COLLECT_PLAN(terrain);
    DOA3_COLLECT_PLAN(wisps);
    DOA3_COLLECT_PLAN(particles);
#undef DOA3_COLLECT_PLAN
    /* First finish the ordinary native cleanup, including velocity domains.
     * Only an unchanged native packet may become a standalone immutable
     * contact/camera installation. Keeping the two packets separate preserves the
     * existing all-owner bound and source/mapping validation at commit. */
    if ((preparing_contact || preparing_period) && !p->failed && !p->changed &&
        (!p->water.active || p->water.rate == p->rate) &&
        (!p->snow.active || p->snow.rate == p->rate)) {
        Doa3ContactPlan contact;
        Doa3CameraPeriodPlan period;
        if (!doa3_contact_plan(read, opaque, fps, &contact) ||
            !doa3_camera_period_plan(read, opaque, fps, &period))
            return false;
        p->count = 0;
        memset(p->index, 0, sizeof(p->index));
        for (unsigned i = 0; i < contact.count; i++) {
            const Doa3ContactWrite *w = &contact.writes[i];
            p->code = w->code;
            doa3_adoption_write(p, w->address, w->bytes, w->size);
        }
        for (unsigned i = 0; i < period.count; i++) {
            const Doa3CameraPeriodWrite *w = &period.writes[i];
            p->code = w->code;
            doa3_adoption_write(p, w->address, w->bytes, w->size);
        }
        p->code = false;
    } else if ((preparing_tank || preparing_cloth || preparing_iron ||
                preparing_glass || preparing_fog || preparing_genra ||
                preparing_blink || preparing_debris || preparing_bubble ||
                preparing_oscillator || preparing_radial) && !p->failed && !p->changed &&
               (!p->water.active || p->water.rate == p->rate) &&
               (!p->snow.active || p->snow.rate == p->rate)) {
        p->count = 0;
        memset(p->index, 0, sizeof(p->index));
        /* Reserve and validate every participating owner before publishing
         * any byte. No counter or clock is converted by this code-only union. */
        if (preparing_tank) {
            if (!doa3_tank_plan(read, opaque, true, &tank))
                return false;
            for (unsigned i = 0; i < tank.count; i++) {
                const Doa3TankWrite *w = &tank.writes[i];
                p->code = w->code;
                doa3_adoption_write(p, w->address, w->bytes, w->size);
            }
            p->code = false;
        }
        if (preparing_cloth) {
            /* Legacy gi coefficients are native before the complete nonlinear
             * recurrence owner can be published. Mesh publication stays on every
             * draw, while only native integration opportunities are gated. */
            Doa3ClothTickPlan tick;
            if (!doa3_cloth_tick_plan(read, opaque, true, &tick))
                return false;
            p->code = true;
            for (unsigned i = 0; i < tick.count; i++)
                doa3_adoption_write(p, tick.writes[i].address, tick.writes[i].bytes,
                                   tick.writes[i].size);
            p->code = false;
        }
        if (preparing_iron) {
            Doa3IronPlan iron;
            if (!doa3_iron_plan(read, opaque, fps, &iron))
                return false;
            for (unsigned i = 0; i < iron.count; i++) {
                const Doa3IronWrite *w = &iron.writes[i];
                p->code = w->code;
                doa3_adoption_write(p, w->address, w->bytes, w->size);
            }
            p->code = false;
        }
        if (preparing_glass) {
            Doa3GlassPlan glass;
            if (!doa3_glass_plan(read, opaque, fps, &glass))
                return false;
            for (unsigned i = 0; i < glass.count; i++) {
                const Doa3GlassWrite *w = &glass.writes[i];
                p->code = w->code;
                doa3_adoption_write(p, w->address, w->bytes, w->size);
            }
            p->code = false;
        }
        if (preparing_fog) {
            Doa3FogPlan fog;
            if (!doa3_fog_plan(read, opaque, fps, &fog))
                return false;
            for (unsigned i = 0; i < fog.count; i++) {
                const Doa3FogWrite *w = &fog.writes[i];
                p->code = w->code;
                doa3_adoption_write(p, w->address, w->bytes, w->size);
            }
            p->code = false;
        }
        if (preparing_genra) {
            Doa3GenraPlan genra;
            if (!doa3_genra_plan(read, opaque, true, &genra))
                return false;
            for (unsigned i = 0; i < genra.count; i++) {
                const Doa3GenraWrite *w = &genra.writes[i];
                p->code = w->code;
                doa3_adoption_write(p, w->address, w->bytes, w->size);
            }
            p->code = false;
        }
        if (preparing_blink) {
            /* Counter epochs are constructor/transition owned. Install only code,
             * after every ordinary owner has completed native cleanup. */
            Doa3BlinkPlan blink;
            if (!doa3_blink_plan(read, opaque, fps, &blink))
                return false;
            for (unsigned i = 0; i < blink.count; i++) {
                const Doa3BlinkWrite *w = &blink.writes[i];
                p->code = w->code;
                doa3_adoption_write(p, w->address, w->bytes, w->size);
            }
            p->code = false;
        }
        if (preparing_debris) {
            Doa3DebrisPlan debris;
            if (!doa3_debris_plan(read, opaque, fps, &debris))
                return false;
            for (unsigned i=0;i<debris.count;i++) {
                const Doa3DebrisWrite *w=&debris.writes[i];
                p->code=w->code;
                doa3_adoption_write(p,w->address,w->bytes,w->size);
            }
            p->code=false;
        }
        if (preparing_bubble) {
            Doa3BubblePlan bubble;
            if (!doa3_bubble_plan(read, opaque, fps, &bubble))
                return false;
            for (unsigned i=0;i<bubble.count;i++) {
                const Doa3BubbleWrite *w=&bubble.writes[i];
                p->code=w->code;
                doa3_adoption_write(p,w->address,w->bytes,w->size);
            }
            p->code=false;
        }
        if (preparing_oscillator) {
            Doa3OscillatorPlan oscillator;
            if (!doa3_oscillator_plan(read, opaque, fps, &oscillator))
                return false;
            for (unsigned i=0;i<oscillator.count;i++) {
                const Doa3OscillatorWrite *w=&oscillator.writes[i];
                p->code=w->code;
                doa3_adoption_write(p,w->address,w->bytes,w->size);
            }
            p->code=false;
        }
        if (preparing_radial) {
            Doa3RadialPlan radial;
            if (!doa3_radial_plan(read, opaque, true, &radial))
                return false;
            for (unsigned i=0;i<radial.count;i++) {
                const Doa3RadialWrite *w=&radial.writes[i];
                p->code=w->code;
                doa3_adoption_write(p,w->address,w->bytes,w->size);
            }
            p->code=false;
        }
    }
    return !p->failed && doa3_adoption_stage_check(p);
}
#undef DOA3_COUNT
#endif
