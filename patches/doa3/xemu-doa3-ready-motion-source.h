/* Pure main-motion provenance. This proves metadata only; the caller
 * must separately attest loading/frame/native upper ownership, current media,
 * a retained RAW source loan and its original logical source fingerprint.
 * The compact native AFS table stores rounded sectors, not logical byte sizes.
 * Never use this result alone as permission to publish or copy a destination. */
#ifndef XEMU_DOA3_READY_MOTION_SOURCE_H
#define XEMU_DOA3_READY_MOTION_SOURCE_H
#include "xemu-doa3-ready-source-common.h"
#include "xemu-doa3-retain-profiles.h"

#define DOA3_READY_MOTION_SOURCE_PROFILE UINT32_C(0x54430001)
typedef struct Doa3ReadyMotionSource {
    uint64_t source_offset, source_fnv64;
    uint32_t file_bytes, rounded_bytes, index_bytes, profile_id, asset_id;
    uint32_t archive, cdrom, mounted_device;
} Doa3ReadyMotionSource;

static inline bool doa3_ready_motion_source_attest(
    Doa3ReadySourceRead read, void *opaque, unsigned id,
    Doa3ReadyMotionSource *out)
{
    const Doa3RetainProfile *profile = doa3_retain_profile(id);
    Doa3ReadyMotionSource value = {0};
    uint8_t bytes[32];
    uint32_t archive, sector = 256, count = 0;
    if (!read || !out || !profile || id >= 1102 ||
        !profile->bytes || profile->bytes > DOA3_RETAIN_SLOT_BYTES ||
        !profile->index_bytes || profile->index_bytes > profile->bytes ||
        profile->bytes > UINT32_MAX - 2047 ||
        !DOA3_READY_SOURCE_GUARDS(read, opaque) ||
        !drsdevice(read, opaque) || !drscache(read, opaque) ||
        !drsns(read, opaque, &value.cdrom, &value.mounted_device) ||
        !drsw(read, opaque, 0xc07644, &archive) ||
        !drsp(archive, 0x9b4) ||
        !drsr(read, opaque, archive, bytes, 32) || drs32(bytes) ||
        drs32(bytes + 8) != 1102 || drs32(bytes + 12) != 1102 ||
        memcmp(bytes + 16, "d:\\loadfile.afs", 16) ||
        !drsr(read, opaque, archive + 0x110, bytes, 8) ||
        drs32(bytes) || drs16(bytes + 4) != 256) {
        return false;
    }
    /* Exact original 168E50 compact member calculation: initial sector plus
     * each preceding WORD sector count, then this member's WORD count.
     * 1102 WORDs cannot overflow uint32_t; source span bounds remain the
     * responsibility of the separately retained host-media view. */
    for (unsigned member = 0; member <= id; member++) {
        if (!drsr(read, opaque, archive + 0x116 + member * 2, bytes, 2)) {
            return false;
        }
        unsigned n = drs16(bytes);
        if (member == id) { count = n; }
        else { sector += n; }
    }
    uint32_t rounded = (profile->bytes + 2047u) & ~2047u;
    if (count != rounded / 2048u) {
        return false;
    }
    value.source_offset = UINT64_C(637192192) + (uint64_t)sector * 2048u;
    value.source_fnv64 = profile->source_fnv64;
    value.file_bytes = profile->bytes;
    value.rounded_bytes = rounded;
    value.index_bytes = profile->index_bytes;
    value.profile_id = DOA3_READY_MOTION_SOURCE_PROFILE;
    value.asset_id = id;
    value.archive = archive;
    *out = value;
    return true;
}
#endif
