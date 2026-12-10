/* Pure deferred-MOT continuation proof. No writes or source leases.
 * This validates the native frame, not MM ownership or permission to copy.
 * Runtime must additionally prove fresh native owner/maps/DSP/source lease.
 * A failed frame/owner proof MUST NOT fall through to fix an old fixed bank.
 */
#ifndef XEMU_DOA3_READY_MOTION_FIX_H
#define XEMU_DOA3_READY_MOTION_FIX_H
#include "xemu-doa3-ready-motion.h"
typedef struct {
    uint32_t pc, sp, cr3, worker_item, bank_word;
    uint32_t motion_physical, motion_bytes;
    /* Distinct domains: epoch is this fresh FIX preflight boundary;
     * request_epoch identifies the host token created at READ. Neither
     * permits retaining a guest mapping/preflight plan across the yield. */
    uint64_t epoch, request_epoch;
} Doa3ReadyMotionFixContext;
typedef struct {
    uint32_t asset, bank, destination, bank_word, fix_sp;
    uint32_t retry_pc, retry_sp, main_fiber, main_sp, loading_profile;
    uint8_t frame[44];
} Doa3ReadyMotionFixProof;

static inline bool doa3_ready_motion_fix_frame(
    Doa3ReadyFileRead read, void *opaque, const Doa3ReadyMotionProof *initial,
    uint32_t paired_word, const Doa3ReadyMotionFixContext *actual,
    Doa3ReadyMotionFixProof *out)
{
    Doa3ReadyMotionFixProof value = {0};
    uint8_t keys[4][8];
    uint32_t word;
    if (!read || !initial || !actual || !out ||
        initial->context.pc != 0x7e720 || !initial->context.epoch ||
        initial->context.sp > UINT32_MAX - 52 ||
        (initial->context.sp & 3) || initial->bank >= 4 ||
        initial->character >= 26 || initial->category >= 4 ||
        initial->context.worker_item != 0x4a1062 + initial->bank * 8 ||
        (initial->bank_word & 255) != initial->bank ||
        actual->pc != 0x7e030 || actual->sp != initial->context.sp + 8 ||
        actual->cr3 != initial->context.cr3 || !actual->cr3 ||
        (actual->cr3 & 4095) || actual->epoch <= initial->context.epoch ||
        actual->request_epoch != initial->context.epoch ||
        actual->worker_item != initial->context.worker_item ||
        actual->bank_word != initial->bank_word ||
        actual->motion_physical != initial->context.motion_physical ||
        actual->motion_bytes != initial->context.motion_bytes ||
        !actual->motion_physical || (actual->motion_physical & 4095) ||
        actual->motion_physical < 0x04012000 ||
        (actual->motion_bytes != 0x800000 && actual->motion_bytes != 0x9b3000) ||
        actual->motion_physical > 0x08000000 - actual->motion_bytes ||
        initial->destination != UINT32_C(0x80000000) +
            actual->motion_physical + initial->bank * 0x200000 ||
        !doa3_ready_motion_call_guards(read, opaque)) {
        return false;
    }
    const Doa3RetainProfile *profile = doa3_retain_profile(initial->asset);
    if (!profile || initial->file_bytes != profile->bytes ||
        initial->rounded_bytes != ((profile->bytes + 2047u) & ~2047u) ||
        initial->index_bytes != profile->index_bytes ||
        initial->source_fnv64 != profile->source_fnv64 ||
        doa3_retain_ids[initial->category][initial->character] != initial->asset ||
        doa3_ready_u32(initial->frame) != 0x8007f ||
        doa3_ready_u32(initial->frame + 4) != initial->asset ||
        doa3_ready_u32(initial->frame + 8) != initial->destination ||
        doa3_ready_u32(initial->frame + 12) != 0x800b9 ||
        doa3_ready_u32(initial->frame + 16) != initial->asset ||
        doa3_ready_u32(initial->frame + 20) != initial->destination ||
        doa3_ready_u32(initial->frame + 28) != 0x80783 ||
        initial->frame[36] != initial->character ||
        doa3_ready_u32(initial->frame + 40) != initial->bank_word ||
        initial->frame[44] != initial->category ||
        !doa3_ready_read(read, opaque, actual->sp, value.frame, sizeof(value.frame)) ||
        doa3_ready_u32(value.frame) != 0x800bf ||
        doa3_ready_u32(value.frame + 4) != initial->bank_word ||
        memcmp(value.frame + 8, initial->frame + 16, 32) ||
        /* 80750 XOR ECX / MOV CL,[ESI+2], then PUSH ECX: paired word is
         * zero-extended, unlike the full bank word retained above. */
        paired_word != initial->keys[initial->bank][2] ||
        doa3_ready_u32(value.frame + 40) != paired_word ||
        !doa3_ready_read(read, opaque, 0x4a1062, keys, sizeof(keys)) ||
        memcmp(keys, initial->keys, sizeof(keys)) ||
        keys[initial->bank][0] != 2 ||
        keys[initial->bank][1] != initial->character ||
        keys[initial->bank][3] != initial->category ||
        !doa3_ready_word(read, opaque, 0x488a28 + initial->bank * 4, 4, &word) ||
        word != initial->destination ||
        !doa3_ready_word(read, opaque, 0x4a10c8, 4, &word) || word != 0x80070 ||
        !doa3_ready_word(read, opaque, 0x4a2150, 4, &word) || word != 5) {
        return false;
    }
    value.asset = initial->asset; value.bank = initial->bank;
    value.destination = initial->destination; value.bank_word = initial->bank_word;
    value.fix_sp = actual->sp;
    /* At 800B3, [SP]=ID,[SP+4]=nativeDest. The live saved EBX and outer
     * arguments remain in place. CALL callback, then PUSH EBX/CALL 7E030
     * recreates exactly this T frame. No allocator or source-frame overlay. */
    value.retry_pc = 0x800b3; value.retry_sp = actual->sp + 8;
    *out = value;
    return true;
}

static inline bool doa3_ready_motion_fix_attest(
    Doa3ReadyFileRead read, void *opaque, const Doa3ReadyMotionProof *initial,
    uint32_t paired_word, const Doa3ReadyMotionFixContext *actual,
    Doa3ReadyMotionFixProof *out)
{
    Doa3ReadyMotionFixProof value;
    Doa3ReadyMotionProof loading;
    if (!out || !doa3_ready_motion_fix_frame(read, opaque, initial, paired_word,
                                            actual, &value)) { return false; }
    loading = *initial;
    if (!doa3_ready_motion_loading(read, opaque, &loading)) { return false; }
    value.main_fiber = loading.main_fiber; value.main_sp = loading.main_sp;
    value.loading_profile = loading.loading_profile;
    *out = value;
    return true;
}
#endif
