/* SPDX-License-Identifier: GPL-2.0-or-later */
/* DOATEC HK's 1000-shard pool keeps its exact native recurrence.
 * The original batch renderer still publishes at every selected frame. */
#ifndef XEMU_DOA3_GLASS_H
#define XEMU_DOA3_GLASS_H
#include "xemu-doa3-glass-code.h"
enum { DOA3_GLASS_WRITES = sizeof(doa3_glass_helpers) /
                                sizeof(doa3_glass_helpers[0]) + sizeof(doa3_glass_sites)/sizeof(doa3_glass_sites[0]),
       DOA3_GLASS_INSTALL_BYTES = DOA3_GLASS_BYTES };
typedef struct Doa3GlassWrite {
    uint32_t address;
    unsigned size;
    bool code;
    uint8_t bytes[15];
} Doa3GlassWrite;
typedef struct Doa3GlassPlan {
    unsigned count;
    Doa3GlassWrite writes[DOA3_GLASS_WRITES];
} Doa3GlassPlan;
static inline bool doa3_glass_read(Doa3Read read, void *opaque, uint32_t address,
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
static inline void doa3_glass_canonical(uint32_t address, uint8_t *bytes,
                                           unsigned size)
{
    for (unsigned i=0;i<sizeof(doa3_glass_sites)/sizeof(doa3_glass_sites[0]);i++)
        for (unsigned k=0;k<doa3_glass_sites[i].size;k++) {
            uint32_t at=doa3_glass_sites[i].address+k;
            if(at>=address && at-address<size)
                bytes[at-address]=doa3_glass_sites[i].original[k];
        }
}
static inline bool doa3_glass_profile(Doa3Read read, void *opaque,
                                        bool *installed, bool *hooked)
{
    bool native = false, owned = false;
    uint8_t bytes[128];
    for (unsigned i = 0; i < sizeof(doa3_glass_helpers)/sizeof(doa3_glass_helpers[0]); i++) {
        uint32_t a = doa3_glass_helpers[i].address;
        unsigned n = doa3_glass_helpers[i].size;
        if (!doa3_glass_read(read, opaque, a - 16, bytes, 16) ||
            doa3_fps_fingerprint(bytes, 16) != doa3_glass_prefix_hash[i] ||
            !read(opaque, a, bytes, n))
            return false;
        if (!memcmp(bytes, doa3_glass_helpers[i].bytes, n)) {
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
    *hooked=true;
    for (unsigned i=0;i<sizeof(doa3_glass_sites)/sizeof(doa3_glass_sites[0]);i++) {
        unsigned n=doa3_glass_sites[i].size;
        if(!read(opaque,doa3_glass_sites[i].address,bytes,n))return false;
        if(!memcmp(bytes,doa3_glass_sites[i].owned,n)) {
            if(!owned)return false;
        } else if(!memcmp(bytes,doa3_glass_sites[i].original,n)) *hooked=false;
        else return false;
    }
    *installed = owned;
    return true;
}
static inline bool doa3_glass_supported(Doa3Read read, void *opaque)
{
    bool installed, hooked;
    if (!doa3_glass_profile(read, opaque, &installed, &hooked))
        return false;
    for (unsigned i = 0; i < sizeof(doa3_glass_source) /
                                 sizeof(doa3_glass_source[0]); i++) {
        uint8_t bytes[128];
        unsigned n = doa3_glass_source[i].size;
        uint32_t a = doa3_glass_source[i].address;
        if (!doa3_glass_read(read, opaque, a, bytes, n))
            return false;
        doa3_glass_canonical(a, bytes, n);
        if (doa3_fps_fingerprint(bytes, n) != doa3_glass_source[i].hash)
            return false;
    }
    return true;
}
/* Install this bounded immutable owner in its own native-timing transaction.
 * Once installed, the CALL and bodies remain retained through OFF and saves.
 * Subsequent aggregate plans need no extra write intents or larger index.
 */
static inline bool doa3_glass_preparing(Doa3Read read, void *opaque,
                                          unsigned fps, bool *preparing)
{
    bool installed, hooked;
    *preparing = false;
    if (!doa3_glass_profile(read, opaque, &installed, &hooked))
        return false;
    if (fps && fps != 60 && fps != 90 && fps != 120)
        return false;
    *preparing = (fps == 90 || fps == 120) && (!installed || !hooked);
    return true;
}
static inline bool doa3_glass_plan(Doa3Read read, void *opaque,
                                      unsigned fps, Doa3GlassPlan *plan)
{
    bool installed, hooked, preparing;
    plan->count = 0;
    if (!doa3_glass_supported(read, opaque) ||
        !doa3_glass_profile(read, opaque, &installed, &hooked) ||
        !doa3_glass_preparing(read, opaque, fps, &preparing))
        return false;
    if (!preparing)
        return true;
    if (!installed) {
        for (unsigned i = 0; i < sizeof(doa3_glass_helpers)/sizeof(doa3_glass_helpers[0]); i++) {
            Doa3GlassWrite *w = &plan->writes[plan->count++];
            w->address = doa3_glass_helpers[i].address;
            w->size = doa3_glass_helpers[i].size;
            w->code = true;
            memcpy(w->bytes, doa3_glass_helpers[i].bytes, w->size);
        }
    }
    for (unsigned i=0;i<sizeof(doa3_glass_sites)/sizeof(doa3_glass_sites[0]);i++) {
        uint8_t bytes[6];unsigned n=doa3_glass_sites[i].size;
        if(!read(opaque,doa3_glass_sites[i].address,bytes,n))return false;
        if(!memcmp(bytes,doa3_glass_sites[i].owned,n))continue;
        Doa3GlassWrite *w=&plan->writes[plan->count++];
        w->address=doa3_glass_sites[i].address;w->size=n;w->code=true;
        memcpy(w->bytes,doa3_glass_sites[i].owned,n);
    }
    return true;
}
#endif
