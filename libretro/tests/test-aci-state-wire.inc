/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Test-only inclusion after the complete production ACI translation unit.
 * The runner substitutes this object into a separate core DLL; the clean core
 * and its regular object remain intact. No serializer or PCI/timer is modeled. */
#include "migration/qemu-file.h"
#include "qemu/main-loop.h"

#define ACI_WIRE_REQUIRE(x) do { \
    if (!(x)) { \
        fprintf(stderr, "ACI wire failure line %u: %s\n", __LINE__, #x); \
        abort(); \
    } \
} while (0)

static size_t aci_wire_save(MCPXACIState *s, unsigned version,
                            uint8_t *bytes, size_t capacity)
{
    QEMUFile file;
    Error *error = NULL;
    qemu_file_init_output(&file, bytes, capacity);
    ACI_WIRE_REQUIRE(vmstate_save_state_v(&file, &vmstate_mcpx_aci, s,
                                          NULL, version, &error) == 0);
    ACI_WIRE_REQUIRE(!error && !qemu_file_get_error(&file));
    /* A following non-subsection marker supplies the real container lookahead. */
    qemu_put_byte(&file, 0);
    size_t size = qemu_file_transferred(&file);
    ACI_WIRE_REQUIRE(qemu_fclose(&file) == 0);
    return size;
}

static void aci_wire_load(MCPXACIState *s, unsigned version,
                          const uint8_t *bytes, size_t size)
{
    QEMUFile file;
    Error *error = NULL;
    qemu_file_init_input(&file, bytes, size);
    ACI_WIRE_REQUIRE(vmstate_load_state(&file, &vmstate_mcpx_aci, s,
                                        version, &error) == 0);
    ACI_WIRE_REQUIRE(!error && qemu_file_transferred(&file) == size - 1);
    ACI_WIRE_REQUIRE(qemu_fclose(&file) == 0);
}

static void aci_wire_disk(unsigned version, uint8_t *bytes, size_t size)
{
    char name[64];
    snprintf(name, sizeof(name), "aci-v%u.section", version);
    FILE *file = fopen(name, "wb");
    ACI_WIRE_REQUIRE(file && fwrite(bytes, 1, size, file) == size);
    ACI_WIRE_REQUIRE(fclose(file) == 0);
    memset(bytes, 0xa5, size);
    file = fopen(name, "rb");
    ACI_WIRE_REQUIRE(file && fread(bytes, 1, size, file) == size);
    ACI_WIRE_REQUIRE(fgetc(file) == EOF && fclose(file) == 0);
}

__declspec(dllexport) int aci_state_wire_probe(void)
{
    static const unsigned streams[] = {PI_INDEX, PO_INDEX, MC_INDEX, SO_INDEX};
    uint8_t original[4096], wire[4096], continued[4096];
    size_t lengths[3] = {0};
    bql_lock();
    Object *object = object_resolve_path_type("", "mcpx-aci", NULL);
    ACI_WIRE_REQUIRE(object);
    MCPXACIState *s = MCPX_ACI_DEVICE(object);
    size_t original_size = aci_wire_save(s, 3, original, sizeof(original));

    for (unsigned version = 1; version <= 3; version++) {
        aci_wire_load(s, 3, original, original_size);
        for (unsigned i = 0; i < ARRAY_SIZE(streams); i++) {
            AC97BusMasterRegs *r = &s->bm_regs[streams[i]];
            r->bdbar = 0x1007 + i * 0x100;
            r->sr = 0xffeb;
            r->cr = CR_IOCE;
            r->civ = 5; r->piv = 6; r->lvi = 17; r->picb = 27;
            r->bd_valid = 1;
            r->bd = (BD){0x80abcc, 0x12345678};
        }
        /* Global/PCI state is deliberately independent of status-only bits.
         * The actual nested PCI descriptor serializes the live device. */
        s->glob_sta = GS_RCS | GS_POINT;
        s->dev.irq_state = 1;
        s->so_credit = 2; s->so_rem = 123; s->so_last_ns = 765;
        size_t size = aci_wire_save(s, version, wire, sizeof(wire));
        lengths[version - 1] = size;
        if (version >= 2) {
            /* Independent conventional-PCI + ACI field-offset oracle proves
             * the legacy file contains the unnormalized hardware bits. */
            for (unsigned i = 0; i < ARRAY_SIZE(streams); i++) {
                size_t offset = 276 + 12 + streams[i] * 24;
                ACI_WIRE_REQUIRE(ldl_be_p(wire + offset) == 0x1007 + i * 0x100);
                ACI_WIRE_REQUIRE(lduw_be_p(wire + offset + 6) == 0xffeb);
            }
        }
        aci_wire_disk(version, wire, size);

        if (version == 1) {
            /* PCI-only legacy files must retain the running AC97 session. */
            for (unsigned i = 0; i < ARRAY_SIZE(streams); i++) {
                AC97BusMasterRegs *r = &s->bm_regs[streams[i]];
                r->bdbar = 0x1800 + i * 0x100;
                r->sr = 0x0b;
                r->picb = 91;
                r->bd.addr = 0x123450;
            }
            AC97BusMasterRegs before[LAST_INDEX];
            memcpy(before, s->bm_regs, sizeof(before));
            uint32_t global_before = s->glob_sta;
            aci_wire_load(s, version, wire, size);
            ACI_WIRE_REQUIRE(!memcmp(before, s->bm_regs, sizeof(before)));
            ACI_WIRE_REQUIRE(s->glob_sta == global_before);
            ACI_WIRE_REQUIRE(s->dev.irq_state == 1);
        } else {
            /* Destination state is distinct, so successful checks require
             * actual field decoding and the production post-load hook. */
            memset(s->bm_regs, 0, sizeof(s->bm_regs));
            s->glob_sta = 0;
            s->so_credit = 99; s->so_rem = 88; s->so_last_ns = 77;
            aci_wire_load(s, version, wire, size);
            for (unsigned i = 0; i < ARRAY_SIZE(streams); i++) {
                AC97BusMasterRegs *r = &s->bm_regs[streams[i]];
                ACI_WIRE_REQUIRE(r->bdbar == 0x1000 + i * 0x100);
                ACI_WIRE_REQUIRE(r->sr == 0x0b);
                ACI_WIRE_REQUIRE(r->civ == 5 && r->piv == 6 &&
                                 r->lvi == 17 && r->picb == 27);
                ACI_WIRE_REQUIRE(r->bd_valid == 1 &&
                                 r->bd.addr == 0x80abcc &&
                                 r->bd.ctl_len == 0x12345678);
            }
            ACI_WIRE_REQUIRE(s->glob_sta == (GS_RCS | GS_POINT));
            ACI_WIRE_REQUIRE(s->dev.irq_state == 1);
            if (version == 3) {
                ACI_WIRE_REQUIRE(s->so_credit == 2 && s->so_rem == 123 &&
                                 s->so_last_ns == 765);
            } else {
                ACI_WIRE_REQUIRE(!s->so_active && !s->so_credit && !s->so_rem);
            }
            /* The normalized current-version state can itself round-trip. */
            size_t next = aci_wire_save(s, 3, continued, sizeof(continued));
            aci_wire_load(s, 3, continued, next);
            ACI_WIRE_REQUIRE(s->bm_regs[PO_INDEX].bd_valid == 1 &&
                             s->bm_regs[PO_INDEX].picb == 27);
        }
    }
    /* A conventional PCI body occupies 4 + 256 + 4*4 bytes; ACI version
     * additions must remain separate, with no silent wire-version change. */
    ACI_WIRE_REQUIRE(lengths[0] == 277);
    ACI_WIRE_REQUIRE(lengths[1] > lengths[0] && lengths[2] == lengths[1] + 33);
    aci_wire_load(s, 3, original, original_size);
    bql_unlock();
    printf("ACI actual VMState/QEMUFile disk sections PASS: v1=%zu v2=%zu v3=%zu; "
           "real PCI/timers, reserved bits, prefetched descriptor, live v1 and continuation\n",
           lengths[0], lengths[1], lengths[2]);
    return 0;
}
