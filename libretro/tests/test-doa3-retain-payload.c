/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "patches/doa3/xemu-doa3-retain-payload.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
static uint8_t image[DOA3_RETAIN_SLOT_BYTES],
    scratch[DOA3_RETAIN_PAYLOAD_SCRATCH_BYTES];
static unsigned calls, fail;
static bool rd(void *o, uint32_t va, void *out, unsigned n)
{
    (void)o;
    calls++;
    if (calls == fail || va < 0x86800000u || n > sizeof(image) ||
        va - 0x86800000u > sizeof(image) - n)
        return false;
    memcpy(out, image + va - 0x86800000u, n);
    return true;
}
static bool run(const Doa3RetainProfile *p)
{
    uint64_t a = 11, b = 22;
    bool ok = doa3_retain_payload_validate(rd, NULL, 0x86800000u, p, scratch,
                                           sizeof(scratch), &a, &b);
    if (!ok) {
        assert(a == 11 && b == 22);
    } else {
        uint64_t ih = UINT64_C(14695981039346656037), fh = ih;
        for (unsigned i = 0; i < p->bytes; i++) {
            fh = (fh ^ image[i]) * UINT64_C(1099511628211);
            if (i < p->index_bytes)
                ih = (ih ^ image[i]) * UINT64_C(1099511628211);
        }
        assert(a == ih && b == fh);
    }
    return ok;
}
int main(int argc, char **argv)
{
    const Doa3RetainProfile *p = doa3_retain_profile(262);
    FILE *f;
    unsigned count;
    if (argc == 1) {
        uint64_t a = 11, b = 22;
        assert(!doa3_retain_payload_validate(NULL, NULL, 0, p, scratch,
                                             sizeof(scratch), &a, &b));
        assert(a == 11 && b == 22);
        puts("asset-free refusal PASS");
        return 0;
    }
    if (argc > 2)
        p = doa3_retain_profile((unsigned)strtoul(argv[2], NULL, 0));
    assert(p);
    f = fopen(argv[1], "rb");
    assert(f);
    assert(fread(image, 1, p->bytes, f) == p->bytes);
    assert(fgetc(f) == EOF);
    fclose(f);
    assert(run(p));
    count = calls;
    if (argc > 2) {
        printf("native payload %u PASS\n", p->id);
        return 0;
    }
    for (unsigned i = 1; i <= count; i++) {
        calls = 0;
        fail = i;
        assert(!run(p));
    }
    fail = 0;
    /* Every byte of a real native-fixed image is bound to the source
     * fingerprint. */
    for (unsigned i = 0; i < p->bytes; i += 997) {
        image[i] ^= 1;
        calls = 0;
        assert(!run(p));
        image[i] ^= 1;
    }
    Doa3RetainProfile bad = *p;
    bad.source_fnv64 ^= 1;
    assert(!run(&bad));
    bad = *p;
    bad.bytes -= 4;
    assert(!run(&bad));
    bad = *p;
    bad.index_bytes += 4;
    assert(!run(&bad));
    uint64_t a = 11, b = 22;
    assert(!doa3_retain_payload_validate(rd, NULL, 0xfffff000u, p, scratch,
                                         sizeof(scratch), &a, &b));
    assert(!doa3_retain_payload_validate(rd, NULL, 0x86800001u, p, scratch,
                                         sizeof(scratch), &a, &b));
    assert(!doa3_retain_payload_validate(rd, NULL, 0x86800000u, p, scratch,
                                         sizeof(scratch) - 1, &a, &b));
    assert(a == 11 && b == 22);
    printf("native Ryu payload PASS; %u read-fault controls\n", count);
    return 0;
}
