/* SPDX-License-Identifier: GPL-2.0-or-later */
/* A vector wait includes its remaining subperiod. At 120 FPS the final half
 * draw evaluates the old curve through its normal local/world publisher.
 * The next command captures the next native pose with matching sample phase.
 * Parent adoption also validates the complete existing camera/FPS owner.
 */
#ifndef XEMU_DOA3_CAMERA_PERIOD_H
#define XEMU_DOA3_CAMERA_PERIOD_H
#include "xemu-doa3-camera-period-code.h"
#include "xemu-doa3-particles.h"
static inline bool doa3_camera_period_read(Doa3Read read, void *opaque,
                                          uint32_t address, uint8_t *bytes,
                                          unsigned size)
{
    while (size) {
        unsigned chunk = 4096 - (address & 4095);
        if (chunk > size)
            chunk = size;
        if (!read(opaque, address, bytes, chunk))
            return false;
        address += chunk;
        bytes += chunk;
        size -= chunk;
    }
    return true;
}
enum { DOA3_CAMERA_PERIOD_WRITES = sizeof(doa3_camera_period_helpers) /
                                       sizeof(doa3_camera_period_helpers[0]) + 2,
       DOA3_CAMERA_PERIOD_INSTALL_BYTES = DOA3_CAMERA_PERIOD_BYTES };
typedef struct Doa3CameraPeriodWrite {
    uint32_t address;
    unsigned size;
    bool code;
    uint8_t bytes[15];
} Doa3CameraPeriodWrite;
typedef struct Doa3CameraPeriodPlan {
    unsigned count;
    Doa3CameraPeriodWrite writes[DOA3_CAMERA_PERIOD_WRITES];
} Doa3CameraPeriodPlan;
static inline void doa3_camera_period_call(uint8_t *bytes)
{
    uint32_t relative = DOA3_CAMERA_PERIOD_ENTRY - 0x34a96u;
    bytes[0] = 0x2e;
    bytes[1] = 0xe8;
    for (unsigned i = 0; i < 4; i++)
        bytes[i + 2] = relative >> (8 * i);
}
static inline void doa3_camera_period_dispatch_call(uint8_t *bytes)
{
    uint32_t relative = DOA3_CAMERA_PERIOD_DISPATCH - 0x34aa5u;
    /* Address-size and CS prefixes do not change near rel32 CALL semantics.
     * The single seven-byte instruction preserves the original return PC. */
    bytes[0] = 0x67;
    bytes[1] = 0x2e;
    bytes[2] = 0xe8;
    for (unsigned i = 0; i < 4; i++)
        bytes[i + 3] = relative >> (8 * i);
}
static inline void doa3_camera_period_canonical(uint32_t address, uint8_t *bytes,
                                               unsigned size)
{
    const uint8_t original[] = {0x8b, 0x8b, 0x84, 0, 0, 0};
    for (unsigned k = 0; k < 6; k++) {
        uint32_t a = 0x34a90u + k;
        if (a >= address && a - address < size)
            bytes[a - address] = original[k];
    }
    const uint8_t dispatch[] = {0xff, 0x14, 0x8d, 0xb0, 0x8c, 0x2e, 0};
    for (unsigned k = 0; k < 7; k++) {
        uint32_t a = 0x34a9eu + k;
        if (a >= address && a - address < size)
            bytes[a - address] = dispatch[k];
    }
    for (unsigned k = 0; k < 4; k++) {
        uint32_t a = 0x32815u + k;
        if (a >= address && a - address < size)
            bytes[a - address] = 0x4a0d94u >> (8 * k);
    }
}
static inline bool doa3_camera_period_profile(Doa3Read read, void *opaque,
                                             bool *installed, bool *hooked)
{
    bool native = false, owned = false;
    uint8_t bytes[128];
    for (unsigned i = 0; i + 2 < DOA3_CAMERA_PERIOD_WRITES; i++) {
        uint32_t a = doa3_camera_period_helpers[i].address;
        unsigned n = doa3_camera_period_helpers[i].size;
        if (!doa3_camera_period_read(read, opaque, a - 16, bytes, 16) ||
            doa3_fps_fingerprint(bytes, 16) != doa3_camera_period_prefix_hash[i] ||
            !read(opaque, a, bytes, n))
            return false;
        if (!memcmp(bytes, doa3_camera_period_helpers[i].bytes, n)) {
            owned = true;
        } else {
            for (unsigned k = 0; k < n; k++)
                if (bytes[k] != 0x90)
                    return false;
            native = true;
        }
    }
    if (native && owned)
        return false;
    uint8_t original[6] = {0x8b, 0x8b, 0x84, 0, 0, 0}, target[6];
    doa3_camera_period_call(target);
    if (!read(opaque, 0x34a90, bytes, 6))
        return false;
    *hooked = !memcmp(bytes, target, 6);
    if ((!*hooked && memcmp(bytes, original, 6)) || (*hooked && !owned))
        return false;
    const uint8_t dispatch_native[] = {0xff, 0x14, 0x8d, 0xb0, 0x8c, 0x2e, 0};
    uint8_t dispatch_target[7];
    doa3_camera_period_dispatch_call(dispatch_target);
    if (!read(opaque, 0x34a9e, bytes, 7) ||
        memcmp(bytes, *hooked ? dispatch_target : dispatch_native, 7))
        return false;
    *installed = owned;
    return true;
}
static inline bool doa3_camera_period_supported(Doa3Read read, void *opaque)
{
    bool installed, hooked;
    if (!doa3_camera_period_profile(read, opaque, &installed, &hooked))
        return false;
    uint8_t wait_operand[4];
    if (!read(opaque, 0x32815, wait_operand, 4) ||
        (doa3_fps_u32(wait_operand) != 0x4a0d94u &&
         doa3_fps_u32(wait_operand) != 0x203560u))
        return false;
    bool particles_validated = false;
    for (unsigned i = 0; i < sizeof(doa3_camera_period_source) /
                                 sizeof(doa3_camera_period_source[0]); i++) {
        uint8_t bytes[128];
        unsigned n = doa3_camera_period_source[i].size;
        uint32_t a = doa3_camera_period_source[i].address;
        if (!read(opaque, a, bytes, n))
            return false;
        doa3_camera_period_canonical(a, bytes, n);
        if (doa3_fps_fingerprint(bytes, n) == doa3_camera_period_source[i].hash)
            continue;
        /* Matrix-library source spans also contain two original RET-padding
         * slots owned by the independent Ice Cave particle profile. Validate
         * that complete owner before treating its exact packets as padding;
         * arbitrary edits, hooked partial sets and bad callers still refuse. */
        for (unsigned j = 0; j < sizeof(doa3_particle_helpers) /
                                     sizeof(doa3_particle_helpers[0]); j++) {
            uint32_t first = doa3_particle_helpers[j].address;
            unsigned size = doa3_particle_helpers[j].size;
            if ((uint64_t)first + size <= a || (uint64_t)a + n <= first)
                continue;
            for (unsigned k = 0; k < size; k++) {
                uint32_t address = first + k;
                if (address < a || address - a >= n ||
                    bytes[address - a] == 0x90)
                    continue;
                if (!particles_validated) {
                    if (!doa3_particle_supported(read, opaque))
                        return false;
                    particles_validated = true;
                }
                bytes[address - a] = 0x90;
            }
        }
        if (doa3_fps_fingerprint(bytes, n) != doa3_camera_period_source[i].hash)
            return false;
    }
    return true;
}
static inline bool doa3_camera_period_preparing(Doa3Read read, void *opaque,
                                               unsigned fps, bool *preparing)
{
    bool installed, hooked;
    *preparing = false;
    if (!doa3_camera_period_profile(read, opaque, &installed, &hooked) ||
        (fps && fps != 60 && fps != 90 && fps != 120))
        return false;
    *preparing = fps == 120 && (!installed || !hooked);
    return true;
}
/* Standalone native-coherent preparation; retained CALL and bodies require no
 * subsequent ordinary aggregate write intents or persistent data conversion. */
static inline bool doa3_camera_period_plan(Doa3Read read, void *opaque,
                                          unsigned fps, Doa3CameraPeriodPlan *plan)
{
    bool installed, hooked, preparing;
    plan->count = 0;
    if (!doa3_camera_period_supported(read, opaque) ||
        !doa3_camera_period_profile(read, opaque, &installed, &hooked) ||
        !doa3_camera_period_preparing(read, opaque, fps, &preparing))
        return false;
    if (!preparing)
        return true;
    if (!installed) {
        for (unsigned i = 0; i + 2 < DOA3_CAMERA_PERIOD_WRITES; i++) {
            Doa3CameraPeriodWrite *w = &plan->writes[plan->count++];
            w->address = doa3_camera_period_helpers[i].address;
            w->size = doa3_camera_period_helpers[i].size;
            w->code = true;
            memcpy(w->bytes, doa3_camera_period_helpers[i].bytes, w->size);
        }
    }
    if (!hooked) {
        Doa3CameraPeriodWrite *w = &plan->writes[plan->count++];
        w->address = 0x34a90;
        w->size = 6;
        w->code = true;
        doa3_camera_period_call(w->bytes);
        w = &plan->writes[plan->count++];
        w->address = 0x34a9e;
        w->size = 7;
        w->code = true;
        doa3_camera_period_dispatch_call(w->bytes);
    }
    return true;
}
#endif
