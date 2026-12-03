/* Verified USA scripted-camera clocks. */
#ifndef XEMU_DOA3_CAMERA_H
#define XEMU_DOA3_CAMERA_H
#include "xemu-doa3-camera-period.h"
#define DOA3_CAMERA_OPERANDS 30
#define DOA3_CAMERA_WRITES 41
#define DOA3_CAMERA_ORIGINAL UINT32_C(0x4a0d94)
#define DOA3_CAMERA_HALF UINT32_C(0x203560)
static const struct {
    uint32_t address;
    uint64_t hash;
} doa3_camera_operands[] = {
    { 0x28568, UINT64_C(0xa4dbb2e1937929fe) },
    { 0x2863e, UINT64_C(0x0705926800d73ca9) },
    { 0x3233e, UINT64_C(0x2ce78e89f6323049) },
    { 0x32370, UINT64_C(0xe7ca5e46622c068a) },
    { 0x323a2, UINT64_C(0xe7751ecbc587cf9a) },
    { 0x323d4, UINT64_C(0x24d96ec1d421027d) },
    { 0x32450, UINT64_C(0x49d9cd8d558e177f) },
    { 0x3247d, UINT64_C(0x11d71f446df1808e) },
    { 0x324aa, UINT64_C(0xd0ebeec7e79c7372) },
    { 0x324d7, UINT64_C(0x86f98ea4d0f1d10d) },
    { 0x32515, UINT64_C(0xbee93f72fd17497b) },
    { 0x32815, UINT64_C(0x2b5ca422d2770718) },
    { 0x329cf, UINT64_C(0x37e6fd5127415490) },
    { 0x34ae1, UINT64_C(0x504151470ae67df3) },
    { 0x34bc9, UINT64_C(0x1160b6bcf0b3925c) },
    { 0x34bff, UINT64_C(0x504151470ae67df3) },
    { 0x34ccc, UINT64_C(0x23fd868045f42603) },
    { 0x34cf0, UINT64_C(0xe23f73539d72cb3f) },
    { 0x353a9, UINT64_C(0xe6a602f9c87416af) },
    { 0x353db, UINT64_C(0xd8a752ea94ce088f) },
    { 0x35432, UINT64_C(0x91fac2249cf280a3) },
    { 0x3544d, UINT64_C(0x73b287156f62a85d) },
    { 0x355d8, UINT64_C(0x49d12703b76919e2) },
    { 0x35de2, UINT64_C(0xddb24bcda4e63df1) },
    { 0x35e30, UINT64_C(0x141d50ba4f17f1b8) },
    { 0x3735d, UINT64_C(0xabf52977d2109419) },
    { 0x37504, UINT64_C(0xf1be8ad3d26dd06e) },
    { 0x3752e, UINT64_C(0x55aa422738ee32d4) },
    { 0x393c7, UINT64_C(0xb50b6277d754f47e) },
    { 0x394d3, UINT64_C(0x27137587973bcfda) },
};
static const struct {
    uint32_t address;
    uint64_t hash;
} doa3_camera_endpoints[] = {
    { 0x34d2d, UINT64_C(0x404430098ce19c65) },
    { 0x35470, UINT64_C(0x109d1752738b1371) },
};
typedef struct Doa3CameraWrite {
    uint32_t address, value;
    unsigned size;
    bool code;
} Doa3CameraWrite;
typedef struct Doa3CameraPlan {
    unsigned count;
    Doa3CameraWrite writes[DOA3_CAMERA_WRITES];
} Doa3CameraPlan;
static inline bool doa3_camera_u32(Doa3Read read, void *opaque,
                                   uint32_t address, uint32_t *value)
{
    uint8_t bytes[4];
    if (!read(opaque, address, bytes, 4))
        return false;
    *value = doa3_fps_u32(bytes);
    return true;
}
static inline bool doa3_camera_supported(Doa3Read read, void *opaque)
{
    if (!doa3_camera_period_supported(read, opaque))
        return false;
    uint32_t literal;
    if (!doa3_camera_u32(read, opaque, DOA3_CAMERA_HALF, &literal) ||
        literal != 1)
        return false;
    for (unsigned i = 0; i < DOA3_CAMERA_OPERANDS; i++) {
        uint8_t bytes[14];
        if (!read(opaque, doa3_camera_operands[i].address - 2, bytes,
                  sizeof(bytes)))
            return false;
        uint32_t value = doa3_fps_u32(bytes + 2);
        if (value != DOA3_CAMERA_ORIGINAL && value != DOA3_CAMERA_HALF)
            return false;
        for (unsigned j = 0; j < 4; j++)
            bytes[j + 2] = DOA3_CAMERA_ORIGINAL >> (8 * j);
        if (doa3_fps_fingerprint(bytes, sizeof(bytes)) !=
            doa3_camera_operands[i].hash)
            return false;
    }
    for (unsigned i = 0; i < 2; i++) {
        uint8_t bytes[14];
        if (!read(opaque, doa3_camera_endpoints[i].address - 2, bytes,
                  sizeof(bytes)) ||
            (bytes[2] != 0x7e && bytes[2] != 0xeb))
            return false;
        bytes[2] = 0x7e;
        if (doa3_fps_fingerprint(bytes, sizeof(bytes)) !=
            doa3_camera_endpoints[i].hash)
            return false;
    }
    /* Generic VM ownership: mode3 dispatch, initialization and script
     * selection. Canonicalize only the already-validated period operands. */
    static const struct {
        uint32_t address;
        unsigned size;
        uint64_t hash;
    } vm[] = {
        { 0x39350, 528, UINT64_C(0x079ec4b4d180f8d8) },
        { 0x39930, 112, UINT64_C(0xf3ae97509c1d7451) },
        { 0x39c34, 108, UINT64_C(0x054c954c8777c5e5) },
        { 0x247f0, 73, UINT64_C(0x2ee47d19a2c0f41e) },
    };
    for (unsigned i = 0; i < sizeof(vm) / sizeof(vm[0]); i++) {
        uint64_t hash = UINT64_C(14695981039346656037);
        for (unsigned offset = 0; offset < vm[i].size;) {
            uint8_t bytes[64];
            unsigned n = vm[i].size - offset;
            if (n > 64)
                n = 64;
            uint32_t a = vm[i].address + offset;
            if (!read(opaque, a, bytes, n))
                return false;
            for (unsigned j = 0; j < DOA3_CAMERA_OPERANDS; j++)
                for (unsigned k = 0; k < 4; k++) {
                    uint32_t at = doa3_camera_operands[j].address + k;
                    if (at >= a && at - a < n)
                        bytes[at - a] = DOA3_CAMERA_ORIGINAL >> (8 * k);
                }
            doa3_camera_period_canonical(a, bytes, n);
            for (unsigned k = 0; k < n; k++) {
                hash ^= bytes[k];
                hash *= UINT64_C(1099511628211);
            }
            offset += n;
        }
        if (hash != vm[i].hash)
            return false;
    }
    static const struct {
        uint32_t address;
        uint64_t hash;
    } scenes[] = {
        { 0x259e94, UINT64_C(0xbe9930fa0064a604) },
        { 0x24f6c8, UINT64_C(0x32beaa2d87b248e0) },
    };
    for (unsigned i = 0; i < 2; i++) {
        uint8_t bytes[32];
        if (!read(opaque, scenes[i].address, bytes, sizeof(bytes)) ||
            doa3_fps_fingerprint(bytes, sizeof(bytes)) != scenes[i].hash) {
            return false;
        }
    }
    return true;
}
/* Mode3 dispatch39970 always runs the ordinary script VM39350; its clock
 * does not depend on fighter or action IDs. During battle phase1 admit that
 * VM contract directly. Entrance phase0 retains its exact terminal cue. */
static inline bool doa3_timed_camera(Doa3Read read, void *opaque, bool *active,
                                     uint32_t *camera)
{
    uint8_t state;
    uint8_t flags[16];
    uint32_t phase = 0;
    uint32_t index;
    *active = false;
    *camera = 0;
    if (!read(opaque, 0x480b70, &state, 1) || state > 4) {
        return false;
    }
    if (state != 1) {
        return true;
    }
    if (!doa3_camera_u32(read, opaque, 0x4a0474, &phase) || phase > 6) {
        return false;
    }
    if (phase > 1) {
        return true;
    }
    if (!doa3_camera_u32(read, opaque, 0x3c7ed8, &index) || index >= 5) {
        return false;
    }
    *camera = 0x3c29c0 + index * 0xcc0;
    if (!read(opaque, *camera + 0xaf4, flags, sizeof(flags)) || flags[0] > 1) {
        return false;
    }
    if (!flags[0] || flags[3] != 3 || flags[14]) {
        return true;
    }
    if (phase == 0) {
        uint32_t script;
        if (!doa3_camera_u32(read, opaque, *camera + 0x73c, &script)) {
            return false;
        }
        *active = script == 0x24f6e4;
        return true;
    }
    *active = true;
    return true;
}
static inline void doa3_camera_add(Doa3CameraPlan *plan, uint32_t address,
                                   uint32_t value, bool code)
{
    plan->writes[plan->count++] = (Doa3CameraWrite){ address, value, 4, code };
}
static inline bool doa3_camera_period(Doa3Read read, void *opaque,
                                      Doa3CameraPlan *plan, uint32_t address,
                                      bool enable)
{
    uint32_t value;
    if (!doa3_camera_u32(read, opaque, address, &value) ||
        value > (enable ? 1u : 2u))
        return false;
    /* Zero is an already-due event, not an old positive period. */
    unsigned next = value ? (enable ? 2 : 1) : 0;
    if (value != next)
        doa3_camera_add(plan, address, next, false);
    return true;
}
static inline bool doa3_camera_plan(Doa3Read read, void *opaque, unsigned fps,
                                    Doa3CameraPlan *plan)
{
    memset(plan, 0, sizeof(*plan));
    if (fps && fps != 60 && fps != 90 && fps != 120)
        return false;
    bool shot;
    uint32_t camera, literal, current = 0;
    if (!doa3_timed_camera(read, opaque, &shot, &camera) ||
        !doa3_camera_u32(read, opaque, DOA3_CAMERA_HALF, &literal) ||
        literal != 1)
        return false;
    for (unsigned i = 0; i < DOA3_CAMERA_OPERANDS; i++) {
        uint32_t value;
        if (!doa3_camera_u32(read, opaque, doa3_camera_operands[i].address,
                             &value) ||
            (value != DOA3_CAMERA_ORIGINAL && value != DOA3_CAMERA_HALF) ||
            (i && value != current))
            return false;
        current = value;
    }
    bool enable = fps == 120 && shot;
    uint32_t next = enable ? DOA3_CAMERA_HALF : DOA3_CAMERA_ORIGINAL;
    /* Preserve the full endpoint at period2: the old subcounter>0 early
     * retirement is correct only when the divisor wraps every call. */
    for (unsigned i = 0; i < 2; i++) {
        uint8_t value;
        if (!read(opaque, doa3_camera_endpoints[i].address, &value, 1) ||
            (value != 0x7e && value != 0xeb))
            return false;
        uint8_t target = enable ? 0xeb : 0x7e;
        if (value != target) {
            plan->writes[plan->count++] =
                (Doa3CameraWrite){ doa3_camera_endpoints[i].address, target, 1,
                                   true };
        }
    }
    if (current == next)
        return true;
    for (unsigned i = 0; i < DOA3_CAMERA_OPERANDS; i++)
        doa3_camera_add(plan, doa3_camera_operands[i].address, next, true);
    /* Inactive/changed camera state owns its own initialization. Rebase only
     * live script/curve periods of this verified shot, never arbitrary state.
     */
    if (!shot)
        return true;
    uint32_t remaining;
    if (!doa3_camera_u32(read, opaque, camera + 0x734, &remaining))
        return false;
    if ((int32_t)remaining >= 0 &&
        !doa3_camera_period(read, opaque, plan, camera + 0x738, enable))
        return false;
    for (unsigned i = 0; i < 2; i++) {
        uint32_t base = camera + (i ? 0x4ac : 0x3e0), type, wait, sub;
        if (!doa3_camera_u32(read, opaque, base + 0x6c, &type) || type > 6 ||
            !doa3_camera_u32(read, opaque, base + 0x84, &wait))
            return false;
        if (type && (int32_t)wait > 0 &&
            !doa3_camera_period(read, opaque, plan, base + 0x88, enable))
            return false;
        if (!enable && type) {
            if (!doa3_camera_u32(read, opaque, base + 0x80, &sub) || sub > 1)
                return false;
            if (sub)
                doa3_camera_add(plan, base + 0x80, 0, false);
        }
    }
    for (unsigned i = 0; i < 2; i++) {
        uint32_t base = camera + (i ? 0x5d4 : 0x578), type, wait, sub;
        if (!doa3_camera_u32(read, opaque, base + 0x34, &type) || type > 4 ||
            !doa3_camera_u32(read, opaque, base + 0x48, &wait))
            return false;
        if (type && (int32_t)wait > 0 &&
            !doa3_camera_period(read, opaque, plan, base + 0x4c, enable))
            return false;
        if (!enable && type) {
            if (!doa3_camera_u32(read, opaque, base + 0x44, &sub) || sub > 1)
                return false;
            if (sub)
                doa3_camera_add(plan, base + 0x44, 0, false);
        }
    }
    return true;
}
#endif
