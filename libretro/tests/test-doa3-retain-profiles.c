/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../../patches/doa3/xemu-doa3-retain-profiles.h"

static uint8_t ram[0xd00000];
static unsigned reads, fail_read, refusals;
static uint32_t u32(const void *p)
{
    uint32_t x;
    memcpy(&x, p, sizeof(x));
    return x;
}
static bool readmem(void *opaque, uint32_t address, void *out, unsigned n)
{
    (void)opaque;
    if (++reads == fail_read || address >= sizeof(ram) ||
        n > sizeof(ram) - address || n > 4096 - (address & 4095)) {
        return false;
    }
    memcpy(out, ram + address, n);
    return true;
}
static void admission(void)
{
    uint8_t keys[4][8];
    unsigned positives = 0;
    assert(!doa3_retain_admit(0, 262, NULL));
    assert(DOA3_RETAIN_PROFILE_COUNT ==
           sizeof(doa3_retain_profiles) / sizeof(*doa3_retain_profiles));
    for (unsigned i = 0; i < DOA3_RETAIN_PROFILE_COUNT; i++) {
        const Doa3RetainProfile *p = &doa3_retain_profiles[i];
        assert(p->bytes && p->bytes <= DOA3_RETAIN_SLOT_BYTES);
        assert(p->index_bytes >= 8 && !(p->index_bytes & 3));
        assert(p->index_bytes <= DOA3_RETAIN_INDEX_BYTES);
        assert(p->index_bytes < p->bytes && p->source_fnv64);
        assert(doa3_retain_profile(p->id) == p);
        if (i) {
            assert(p[-1].id < p->id);
        }
    }
    for (unsigned id = 0; id <= 0xffff; id++) {
        const Doa3RetainProfile *p = doa3_retain_profile(id);
        if (id >= 1032 && id <= 1045) {
            assert(!p); /* Unterminated sixteen-byte source stubs. */
        }
    }
    assert(!doa3_retain_profile(0x10000));
    for (unsigned bank = 0; bank < 4; bank++) {
        for (unsigned other = 0; other < 4; other++) {
            if (bank == other) {
                continue;
            }
            for (unsigned mode = 0; mode < 4; mode++) {
                for (unsigned ch = 0; ch < 26; ch++) {
                    unsigned id = doa3_retain_ids[mode][ch];
                    const Doa3RetainProfile *p = doa3_retain_profile(id);
                    for (unsigned m = 0; m < 4; m++) {
                        for (unsigned c = 0; c < 26; c++) {
                            memset(keys, 0, sizeof(keys));
                            keys[bank][0] = 2;
                            keys[bank][1] = ch;
                            keys[bank][3] = mode;
                            keys[other][0] = 1;
                            keys[other][1] = c;
                            keys[other][3] = m;
                            bool match = p && doa3_retain_ids[m][c] == id;
                            assert(doa3_retain_admit(bank, id, keys) ==
                                   (match ? p : NULL));
                            positives += match;
                        }
                    }
                }
            }
        }
    }
    assert(positives);
    memset(keys, 0, sizeof(keys));
    keys[0][0] = 2;
    keys[0][1] = 3;
    keys[1][0] = 1;
    keys[1][1] = 3;
    unsigned id = doa3_retain_ids[0][3];
    assert(doa3_retain_admit(0, id, keys));
    for (unsigned state = 0; state < 256; state++) {
        keys[1][0] = state;
        assert(!!doa3_retain_admit(0, id, keys) == (state == 1));
        keys[1][0] = 1;
        keys[0][0] = state;
        assert(!!doa3_retain_admit(0, id, keys) == (state == 2));
        keys[0][0] = 2;
    }
    /* No-current/sibling publication races never wait or admit a filling bank. */
    keys[1][0] = 2;
    assert(!doa3_retain_admit(0, id, keys));
    keys[1][0] = 1;
    for (unsigned v = 4; v < 256; v++) {
        keys[1][3] = v;
        assert(!doa3_retain_admit(0, id, keys));
        keys[1][3] = 0;
        keys[0][3] = v;
        assert(!doa3_retain_admit(0, id, keys));
        keys[0][3] = 0;
    }
    for (unsigned v = 26; v < 256; v++) {
        keys[1][1] = v;
        assert(!doa3_retain_admit(0, id, keys));
        keys[1][1] = 3;
        keys[0][1] = v;
        assert(!doa3_retain_admit(0, id, keys));
        keys[0][1] = 3;
    }
    /* Active identity, pair request and pair identity are not pending keys. */
    for (unsigned v = 0; v < 256; v++) {
        keys[0][2] = keys[0][4] = keys[0][5] = keys[0][6] = keys[0][7] = v;
        keys[1][2] = keys[1][4] = keys[1][5] = keys[1][6] = keys[1][7] = v;
        assert(doa3_retain_admit(0, id, keys));
    }
    assert(!doa3_retain_admit(4, id, keys));
    assert(!doa3_retain_admit(0, 0xffff, keys));
    keys[1][0] = 0;
    assert(!doa3_retain_admit(0, id, keys));
    printf("PASS retained profiles/admission: 60 profiles, %u queued matches, "
           "pending/state/mode/character/race controls\n", positives);
}
static void sources(const char *path)
{
    FILE *f = fopen(path, "rb");
    assert(f);
    assert(!fseek(f, 0, SEEK_END));
    long length = ftell(f);
    assert(length > 0);
    rewind(f);
    uint8_t *xbe = malloc((size_t)length);
    assert(xbe && fread(xbe, 1, (size_t)length, f) == (size_t)length);
    fclose(f);
    uint32_t count = u32(xbe + 0x11c);
    uint32_t table = u32(xbe + 0x120) - u32(xbe + 0x104);
    assert(count <= 32 && table + count * 56 <= (size_t)length);
    for (unsigned i = 0; i < count; i++) {
        const uint8_t *s = xbe + table + i * 56;
        uint32_t va = u32(s + 4), raw = u32(s + 12), n = u32(s + 16);
        assert(va <= sizeof(ram) && n <= sizeof(ram) - va);
        assert(raw <= (size_t)length && n <= (size_t)length - raw);
        memcpy(ram + va, xbe + raw, n);
    }
    free(xbe);
    assert(doa3_retain_sources(readmem, NULL));
    unsigned total = reads;
    for (unsigned i = 1; i <= total; i++) {
        reads = 0;
        fail_read = i;
        assert(!doa3_retain_sources(readmem, NULL));
        refusals++;
    }
    fail_read = 0;
    for (unsigned i = 0;
         i < sizeof(doa3_retain_source_spans) / sizeof(*doa3_retain_source_spans);
         i++) {
        for (unsigned j = 0; j < doa3_retain_source_spans[i].bytes; j++) {
            uint32_t a = doa3_retain_source_spans[i].address + j;
            ram[a] ^= 1;
            assert(!doa3_retain_sources(readmem, NULL));
            ram[a] ^= 1;
            refusals++;
        }
    }
    assert(doa3_retain_sources(readmem, NULL));
    puts("PASS original lookup/table/queue/worker source identity and all "
         "single-byte/read faults");
}
int main(int argc, char **argv)
{
    assert(argc == 1 || argc == 2);
    admission();
    assert(!doa3_retain_sources(NULL, NULL));
    if (argc == 2) {
        sources(argv[1]);
    }
    printf("PASS source refusal controls: %u\n", refusals);
    return 0;
}
