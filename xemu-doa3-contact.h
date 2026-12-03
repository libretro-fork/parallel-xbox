/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Paired defensive-hold stage penetration is a discrete native-time solve.
 * Poses and rendering continue at the selected rate. No velocity or camera
 * delta is scaled. The retained wrapper derives opportunities from each
 * unfrozen, unit-rate action clock, rather than global input/Present parity.
 */
#ifndef XEMU_DOA3_CONTACT_H
#define XEMU_DOA3_CONTACT_H
#include "xemu-doa3-contact-code.h"
enum { DOA3_CONTACT_WRITES = sizeof(doa3_contact_helpers) /
                                sizeof(doa3_contact_helpers[0]) + 1,
       DOA3_CONTACT_INSTALL_BYTES = DOA3_CONTACT_BYTES };
typedef struct Doa3ContactWrite {
    uint32_t address;
    unsigned size;
    bool code;
    uint8_t bytes[15];
} Doa3ContactWrite;
typedef struct Doa3ContactPlan {
    unsigned count;
    Doa3ContactWrite writes[DOA3_CONTACT_WRITES];
} Doa3ContactPlan;
static inline bool doa3_contact_read(Doa3Read read, void *opaque, uint32_t address,
                                      uint8_t *bytes, unsigned size)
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
static inline void doa3_contact_canonical(uint32_t address, uint8_t *bytes,
                                           unsigned size)
{
    uint32_t original = 0x8d180u - 0x93307u;
    for (unsigned k = 0; k < 4; k++) {
        uint32_t at = 0x93303u + k;
        if (at >= address && at - address < size)
            bytes[at - address] = original >> (8 * k);
    }
}
static inline bool doa3_contact_profile(Doa3Read read, void *opaque,
                                        bool *installed, bool *hooked)
{
    bool native = false, owned = false;
    uint8_t bytes[128];
    for (unsigned i = 0; i + 1 < DOA3_CONTACT_WRITES; i++) {
        uint32_t a = doa3_contact_helpers[i].address;
        unsigned n = doa3_contact_helpers[i].size;
        if (!doa3_contact_read(read, opaque, a - 16, bytes, 16) ||
            doa3_fps_fingerprint(bytes, 16) != doa3_contact_prefix_hash[i] ||
            !read(opaque, a, bytes, n))
            return false;
        if (!memcmp(bytes, doa3_contact_helpers[i].bytes, n)) {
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
    if (!read(opaque, 0x93302, bytes, 5) || bytes[0] != 0xe8)
        return false;
    uint32_t operand = doa3_fps_u32(bytes + 1);
    *hooked = operand == (uint32_t)(DOA3_CONTACT_ENTRY - 0x93307u);
    if ((!*hooked && operand != (uint32_t)(0x8d180u - 0x93307u)) ||
        (*hooked && !owned))
        return false;
    *installed = owned;
    return true;
}
static inline bool doa3_contact_supported(Doa3Read read, void *opaque)
{
    bool installed, hooked;
    if (!doa3_contact_profile(read, opaque, &installed, &hooked))
        return false;
    for (unsigned i = 0; i < sizeof(doa3_contact_source) /
                                 sizeof(doa3_contact_source[0]); i++) {
        uint8_t bytes[128];
        unsigned n = doa3_contact_source[i].size;
        uint32_t a = doa3_contact_source[i].address;
        if (!read(opaque, a, bytes, n))
            return false;
        doa3_contact_canonical(a, bytes, n);
        if (doa3_fps_fingerprint(bytes, n) != doa3_contact_source[i].hash)
            return false;
    }
    return true;
}
/* Install this bounded immutable owner in its own native-timing transaction.
 * Once installed, the CALL and bodies remain retained through OFF and saves.
 * Subsequent aggregate plans need no extra write intents or larger index.
 */
static inline bool doa3_contact_preparing(Doa3Read read, void *opaque,
                                          unsigned fps, bool *preparing)
{
    bool installed, hooked;
    *preparing = false;
    if (!doa3_contact_profile(read, opaque, &installed, &hooked))
        return false;
    if (fps && fps != 60 && fps != 90 && fps != 120)
        return false;
    *preparing = (fps == 90 || fps == 120) && (!installed || !hooked);
    return true;
}
static inline bool doa3_contact_plan(Doa3Read read, void *opaque,
                                      unsigned fps, Doa3ContactPlan *plan)
{
    bool installed, hooked, preparing;
    plan->count = 0;
    if (!doa3_contact_supported(read, opaque) ||
        !doa3_contact_profile(read, opaque, &installed, &hooked) ||
        !doa3_contact_preparing(read, opaque, fps, &preparing))
        return false;
    if (!preparing)
        return true;
    if (!installed) {
        for (unsigned i = 0; i + 1 < DOA3_CONTACT_WRITES; i++) {
            Doa3ContactWrite *w = &plan->writes[plan->count++];
            w->address = doa3_contact_helpers[i].address;
            w->size = doa3_contact_helpers[i].size;
            w->code = true;
            memcpy(w->bytes, doa3_contact_helpers[i].bytes, w->size);
        }
    }
    if (!hooked) {
        Doa3ContactWrite *w = &plan->writes[plan->count++];
        w->address = 0x93303;
        w->size = 4;
        w->code = true;
        uint32_t operand = DOA3_CONTACT_ENTRY - 0x93307u;
        for (unsigned k = 0; k < 4; k++)
            w->bytes[k] = operand >> (8 * k);
    }
    return true;
}
#endif
