/* Verified USA completed-frame checkpoint; no guest state is changed here. */
#ifndef XEMU_DOA3_CHECKPOINT_H
#define XEMU_DOA3_CHECKPOINT_H
#include "xemu-doa3-cloth-tick.h"
#define DOA3_CHECKPOINT_PC UINT32_C(0xa0736)
typedef struct Doa3CheckpointCpu {
    uint32_t pc, esp, cs_base, cs_limit, fs_base, fs_limit;
    uint32_t cr0, cr3, cr4, cpl;
} Doa3CheckpointCpu;
static bool doa3_checkpoint_u32(Doa3Read read, void *opaque, uint32_t a, uint32_t *v)
{
    uint8_t bytes[4];
    if (a > UINT32_MAX - 3 || !read(opaque, a, bytes, 4)) return false;
    *v = doa3_fps_u32(bytes);
    return true;
}
static bool doa3_checkpoint_pointer(uint32_t address, unsigned bytes)
{
    return address >= 0x10000 && !(address & 3) && address <= UINT32_MAX - bytes;
}
/* Current TLS fiber must be the main fiber created by9E59C, not a task's
 * suspended stack. The CRT and main-loop returns remain at the active ESP.
 * These are architecture/ABI contracts, not an idle-PC or halt heuristic. */
static bool doa3_checkpoint_context(Doa3Read read, void *opaque,
                                    const Doa3CheckpointCpu *cpu)
{
    if (cpu->pc != DOA3_CHECKPOINT_PC || cpu->cs_base || cpu->cs_limit < 0xa074c ||
        (cpu->cr0 & UINT32_C(0x80000001)) != UINT32_C(0x80000001) ||
        cpu->cr3 != 0xf000 || (cpu->cr4 & 0x20) || cpu->cpl ||
        cpu->fs_limit < 0x2b || !cpu->fs_base || cpu->fs_base > UINT32_MAX - 0x2b ||
        !doa3_checkpoint_pointer(cpu->esp, 8)) return false;
    uint8_t seam[7];
    if (!read(opaque, DOA3_CHECKPOINT_PC, seam, 7) ||
        doa3_fps_fingerprint(seam, 7) != UINT64_C(0xfc1ccbce56c9e3de)) return false;
    uint32_t magic, cert, title, first, second, task, turn, main_fiber, tls, index;
    if (!doa3_checkpoint_u32(read, opaque, 0x10000, &magic) || magic != 0x48454258 ||
        !doa3_checkpoint_u32(read, opaque, 0x10118, &cert) || cert < 0x10178 || cert > 0x17ff4 ||
        !doa3_checkpoint_u32(read, opaque, cert + 8, &title) || title != 0x54430001 ||
        !doa3_checkpoint_u32(read, opaque, cpu->esp, &first) || first != 0xa074a ||
        !doa3_checkpoint_u32(read, opaque, cpu->esp + 4, &second) || second != 0x165192 ||
        !doa3_checkpoint_u32(read, opaque, 0x5e5c4c, &task) || task != UINT32_MAX ||
        !doa3_checkpoint_u32(read, opaque, 0x5e5c50, &turn) || turn > 1 ||
        !doa3_checkpoint_u32(read, opaque, 0x5e5c48, &main_fiber) ||
        !doa3_checkpoint_pointer(main_fiber, 16) ||
        !doa3_checkpoint_u32(read, opaque, cpu->fs_base + 4, &tls) ||
        !doa3_checkpoint_pointer(tls, 4) ||
        !doa3_checkpoint_u32(read, opaque, 0xb228c8, &index)) return false;
    /* Xbox static TLS indices can be negative (observed original index-9).
     * Bound the signed byte offset; never wrap unchecked pointer arithmetic. */
    int32_t signed_index = (int32_t)index;
    if (signed_index < -4096 || signed_index > 4095) return false;
    int64_t slot = (int64_t)tls + (int64_t)signed_index * 4;
    if (slot < 0x10000 || slot > UINT32_MAX - 3) return false;
    uint32_t context, current, thread, stack_base, fiber_base, data;
    if (!doa3_checkpoint_u32(read, opaque, (uint32_t)slot, &context) ||
        !doa3_checkpoint_pointer(context, 24) || main_fiber != context + 8 ||
        !doa3_checkpoint_u32(read, opaque, context + 4, &current) || current != main_fiber ||
        !doa3_checkpoint_u32(read, opaque, cpu->fs_base + 0x28, &thread) ||
        !doa3_checkpoint_pointer(thread, 0x20) ||
        !doa3_checkpoint_u32(read, opaque, thread + 0x1c, &stack_base) ||
        !doa3_checkpoint_u32(read, opaque, main_fiber + 4, &fiber_base) ||
        fiber_base != stack_base || !stack_base || cpu->esp >= stack_base ||
        !doa3_checkpoint_u32(read, opaque, main_fiber, &data) || data != 0) return false;
    return true;
}
static void doa3_checkpoint_patch(uint32_t first, uint8_t *bytes, unsigned size,
                                  uint32_t address, const uint8_t *native, unsigned n)
{
    for (unsigned i = 0; i < n; i++)
        if ((uint64_t)address + i >= first && (uint64_t)address + i < (uint64_t)first + size)
            bytes[address + i - first] = native[i];
}
/* The corresponding source owners must validate native/owned forms FIRST.
 * Canonicalize only their exact fields while hashing the full writer bodies. */
static void doa3_checkpoint_canonical(uint32_t first, uint8_t *bytes, unsigned size)
{
    uint8_t native[4];
    uint32_t value = DOA3_CAMERA_ORIGINAL;
    for (unsigned b = 0; b < 4; b++) native[b] = value >> (8 * b);
    for (unsigned i = 0; i < sizeof(doa3_camera_operands) / sizeof(doa3_camera_operands[0]); i++)
        doa3_checkpoint_patch(first, bytes, size, doa3_camera_operands[i].address, native, 4);
    const uint8_t endpoint = 0x7e;
    for (unsigned i = 0; i < 2; i++)
        doa3_checkpoint_patch(first, bytes, size, doa3_camera_endpoints[i].address, &endpoint, 1);
    for (unsigned i = 0; i < sizeof(doa3_follow_callers) / sizeof(doa3_follow_callers[0]); i++) {
        value = doa3_follow_callers[i].original;
        for (unsigned b = 0; b < 4; b++) native[b] = value >> (8 * b);
        doa3_checkpoint_patch(first, bytes, size, doa3_follow_callers[i].address, native, 4);
    }
    doa3_checkpoint_patch(first, bytes, size, 0x8c65e, doa3_select_branch[0], 2);
    doa3_checkpoint_patch(first, bytes, size, 0x8c6a4, doa3_blend_caller[0], 6);
    doa3_checkpoint_patch(first, bytes, size, 0x42595, doa3_hair_caller[0], 6);
    doa3_mode4_canonical(first, bytes, size);
    doa3_ko_canonical(first, bytes, size);
    doa3_camera_period_canonical(first, bytes, size);
    doa3_cloth_tick_canonical(first, bytes, size);
}
static bool doa3_checkpoint_immutable(Doa3Read read, void *opaque)
{
    bool tick_installed=false,tick_hooked=false;
    if (!doa3_cloth_tick_profile(read,opaque,&tick_installed,&tick_hooked)) return false;
    /* Conservative defaults also keep cross-compiler out-parameter analysis sound. */
    bool ko_owned=false,ko_helpers=false;
    if (!doa3_ko_profile(read,opaque,&ko_owned,&ko_helpers)) return false;
    uint32_t mode4_mask; bool mode4_installed;
    if (!doa3_mode4_profile(read,opaque,&mode4_mask,&mode4_installed)) return false;
    bool period_installed, period_hooked;
    if (!doa3_camera_period_profile(read, opaque, &period_installed, &period_hooked))
        return false;
    static const struct { uint32_t address, size; uint64_t hash; } spans[] = {
#define DOA3_CHECKPOINT_CODE(a, n, h) {a, n, h},
#include "xemu-doa3-checkpoint-code.inc"
#undef DOA3_CHECKPOINT_CODE
    };
    uint8_t bytes[128];
    for (unsigned i = 0; i < sizeof(spans) / sizeof(spans[0]); i++) {
        if (spans[i].size > sizeof(bytes) || !read(opaque, spans[i].address, bytes, spans[i].size))
            return false;
        doa3_checkpoint_canonical(spans[i].address, bytes, spans[i].size);
        if (doa3_fps_fingerprint(bytes, spans[i].size) != spans[i].hash) return false;
    }
    return true;
}
#endif
