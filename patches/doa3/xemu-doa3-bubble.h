/* SPDX-License-Identifier: GPL-2.0-or-later */
/* DOATEC tank bubbles retain native birth and complete recurrence timing. */
#ifndef XEMU_DOA3_BUBBLE_H
#define XEMU_DOA3_BUBBLE_H
#include "xemu-doa3-debris.h"
#include "xemu-doa3-bubble-code.h"
#include "xemu-doa3-packet-read.h"
enum { DOA3_BUBBLE_WRITES = sizeof(doa3_bubble_helpers) /
                                sizeof(doa3_bubble_helpers[0]) + sizeof(doa3_bubble_sites)/sizeof(doa3_bubble_sites[0]),
       DOA3_BUBBLE_INSTALL_BYTES = DOA3_BUBBLE_BYTES };
typedef struct Doa3BubbleWrite {
    uint32_t address;
    unsigned size;
    bool code;
    uint8_t bytes[15];
} Doa3BubbleWrite;
typedef struct Doa3BubblePlan {
    unsigned count;
    Doa3BubbleWrite writes[DOA3_BUBBLE_WRITES];
} Doa3BubblePlan;
static inline bool doa3_bubble_read(Doa3Read read, void *opaque, uint32_t address,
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
static inline void doa3_bubble_canonical(uint32_t address, uint8_t *bytes,
                                           unsigned size)
{
    for (unsigned i=0;i<sizeof(doa3_bubble_sites)/sizeof(doa3_bubble_sites[0]);i++)
        for (unsigned k=0;k<doa3_bubble_sites[i].size;k++) {
            uint32_t at=doa3_bubble_sites[i].address+k;
            if(at>=address && at-address<size)
                bytes[at-address]=doa3_bubble_sites[i].original[k];
        }
}
static inline bool doa3_bubble_profile(Doa3Read read, void *opaque,
                                        bool *installed, bool *hooked)
{
    bool native = false, owned = false;
    uint8_t bytes[128];
    for (unsigned i = 0; i < sizeof(doa3_bubble_helpers)/sizeof(doa3_bubble_helpers[0]); i++) {
        uint32_t a = doa3_bubble_helpers[i].address;
        unsigned n = doa3_bubble_helpers[i].size;
        if (!doa3_packet_read(read, opaque, a, n, bytes) ||
            doa3_fps_fingerprint(bytes, 16) != doa3_bubble_prefix_hash[i])
            return false;
        if (!memcmp(bytes + 16, doa3_bubble_helpers[i].bytes, n)) {
            owned = true;
        } else {
            for (unsigned k = 0; k < n; k++)
                if (bytes[16 + k] != 0x90)
                    return false;
            native = true;
        }
    }
    if (native && owned)
        return false;
    *hooked=true;
    for (unsigned i=0;i<sizeof(doa3_bubble_sites)/sizeof(doa3_bubble_sites[0]);i++) {
        unsigned n=doa3_bubble_sites[i].size;
        if(!read(opaque,doa3_bubble_sites[i].address,bytes,n))return false;
        if(!memcmp(bytes,doa3_bubble_sites[i].owned,n)) {
            if(!owned)return false;
        } else if(!memcmp(bytes,doa3_bubble_sites[i].original,n)) *hooked=false;
        else return false;
    }
    bool callee_installed, callee_hooked;
    if (!doa3_debris_profile(read, opaque, &callee_installed, &callee_hooked) ||
        (owned && !callee_installed))
        return false;
    *installed = owned;
    return true;
}
static inline bool doa3_bubble_supported(Doa3Read read, void *opaque)
{
    bool installed, hooked;
    if (!doa3_debris_supported(read, opaque) ||
        !doa3_bubble_profile(read, opaque, &installed, &hooked))
        return false;
    for (unsigned i = 0; i < sizeof(doa3_bubble_source) /
                                 sizeof(doa3_bubble_source[0]); i++) {
        uint8_t bytes[128];
        unsigned n = doa3_bubble_source[i].size;
        uint32_t a = doa3_bubble_source[i].address;
        if (!doa3_bubble_read(read, opaque, a, bytes, n))
            return false;
        doa3_bubble_canonical(a, bytes, n);
        if (doa3_fps_fingerprint(bytes, n) != doa3_bubble_source[i].hash)
            return false;
    }
    return true;
}
/* Install this bounded immutable owner in its own native-timing transaction.
 * Once installed, the CALL and bodies remain retained through OFF and saves.
 * Subsequent aggregate plans need no extra write intents or larger index.
 */
static inline bool doa3_bubble_preparing(Doa3Read read, void *opaque,
                                          unsigned fps, bool *preparing)
{
    bool installed, hooked;
    *preparing = false;
    if (!doa3_bubble_profile(read, opaque, &installed, &hooked))
        return false;
    if (fps && fps != 60 && fps != 90 && fps != 120)
        return false;
    /* The profile above already checked the complete retained callee. These
     * cases cannot request installation, so no second dependency walk is needed. */
    if ((fps != 90 && fps != 120) || (installed && hooked))
        return true;
    bool callee_installed, callee_hooked;
    if (!doa3_debris_profile(read, opaque, &callee_installed, &callee_hooked))
        return false;
    /* Native acceptance precedes dependency installation. A later native
     * transaction may install this caller after the callee body is retained. */
    *preparing = callee_installed && (fps == 90 || fps == 120) &&
                 (!installed || !hooked);
    return true;
}
static inline bool doa3_bubble_plan(Doa3Read read, void *opaque,
                                      unsigned fps, Doa3BubblePlan *plan)
{
    bool installed, hooked, preparing;
    plan->count = 0;
    if (!doa3_bubble_supported(read, opaque) ||
        !doa3_bubble_profile(read, opaque, &installed, &hooked) ||
        !doa3_bubble_preparing(read, opaque, fps, &preparing))
        return false;
    if (!preparing)
        return true;
    if (!installed) {
        for (unsigned i = 0; i < sizeof(doa3_bubble_helpers)/sizeof(doa3_bubble_helpers[0]); i++) {
            Doa3BubbleWrite *w = &plan->writes[plan->count++];
            w->address = doa3_bubble_helpers[i].address;
            w->size = doa3_bubble_helpers[i].size;
            w->code = true;
            memcpy(w->bytes, doa3_bubble_helpers[i].bytes, w->size);
        }
    }
    for (unsigned i=0;i<sizeof(doa3_bubble_sites)/sizeof(doa3_bubble_sites[0]);i++) {
        uint8_t bytes[6];unsigned n=doa3_bubble_sites[i].size;
        if(!read(opaque,doa3_bubble_sites[i].address,bytes,n))return false;
        if(!memcmp(bytes,doa3_bubble_sites[i].owned,n))continue;
        Doa3BubbleWrite *w=&plan->writes[plan->count++];
        w->address=doa3_bubble_sites[i].address;w->size=n;w->code=true;
        memcpy(w->bytes,doa3_bubble_sites[i].owned,n);
    }
    return true;
}
#endif
