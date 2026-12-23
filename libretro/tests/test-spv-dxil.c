/* SPIR-V to DXIL (hw/xbox/nv2a/pgraph/d3d/spv-dxil.c) against the modules
 * test-spv-dxbc.c uses (data/spv-dxbc, captured from a run of the
 * dashboard): each must translate to a container whose parts add up, with
 * a program header that matches its stage, bitcode whose blocks nest and
 * end where their lengths say, signed with a checksum that matches, and
 * byte for byte the container recorded here. A changed digest is a changed
 * translation: check the new output (vkd3d-compiler -x dxbc-dxil -b
 * d3d-asm disassembles it, -b spirv-binary converts it back to SPIR-V for
 * spirv-val) before recording it.
 *
 *   test-spv-dxil <data dir> [--print]
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "hw/xbox/nv2a/pgraph/d3d/spv-dxbc.h"
#include "hw/xbox/nv2a/pgraph/d3d/spv-dxil.h"

static const struct {
    const char *name;
    unsigned stage; /* the program type in the version word */
    const char *digest;
} cases[] = {
    { "vs-vertexid", 1, "0521080dbb2ebc9dc96ff57cbcff1960" },
    { "ps-plain", 0, "40bf0a84721d3ab2a463768edce8c1e5" },
    { "gs-triangle", 2, "3ff5ad7a9d3674b2e9a8835e0a8488d7" },
    /* quads: a function with out parameters */
    { "gs-quad", 2, "81a6de70ea2ee3c278586b5f7a55744c" },
    { "vs-switch-phi", 1, "fea1f7c58d729bc9b4053c9b49549f6c" },
    { "ps-loop-sample", 0, "126a7cac1e540bd91d58dcbc57321ce8" },
    { "ps-calls", 0, "6de5846c4ad9b09fbb82476d48cc0962" },
};

static unsigned rd32(const unsigned char *p)
{
    return p[0] | (p[1] << 8) | (p[2] << 16) | ((unsigned)p[3] << 24);
}

static int fails;

#define CHECK(cond, ...) \
    do { \
        if (!(cond)) { \
            fprintf(stderr, __VA_ARGS__); \
            fputc('\n', stderr); \
            fails++; \
        } \
    } while (0)

/* A reader of the bitstream as the writer makes it: no abbreviations */
typedef struct Bits {
    const unsigned char *p;
    size_t bits, at;
    int bad;
} Bits;

static unsigned long long get(Bits *b, unsigned w)
{
    unsigned long long v = 0;
    unsigned i;

    for (i = 0; i < w; i++) {
        if (b->at >= b->bits) {
            b->bad = 1;
            return 0;
        }
        v |= (unsigned long long)((b->p[b->at >> 3] >> (b->at & 7)) & 1) << i;
        b->at++;
    }
    return v;
}

static unsigned long long vbr(Bits *b, unsigned w)
{
    unsigned long long v = 0, piece;
    unsigned shift = 0;

    do {
        piece = get(b, w);
        v |= (piece & ((1u << (w - 1)) - 1)) << shift;
        shift += w - 1;
    } while ((piece >> (w - 1)) && !b->bad && shift < 64);
    return v;
}

/* Walks one block: returns the number of records in it and below.
 * functions, blocks and terminators are counted for the function block. */
static unsigned walk(Bits *b, unsigned width, unsigned id, unsigned depth,
                     unsigned *declared, unsigned *terminators)
{
    unsigned records = 0;

    while (!b->bad) {
        unsigned abbrev = (unsigned)get(b, width);

        if (abbrev == 0) { /* END_BLOCK */
            b->at = (b->at + 31) & ~(size_t)31;
            return records;
        } else if (abbrev == 1) { /* ENTER_SUBBLOCK */
            unsigned sub = (unsigned)vbr(b, 8), w = (unsigned)vbr(b, 4);
            size_t words, start;

            b->at = (b->at + 31) & ~(size_t)31;
            words = (size_t)get(b, 32);
            start = b->at;
            if (depth > 3 || !w || w > 8) {
                b->bad = 1;
                return records;
            }
            records += walk(b, w, sub, depth + 1, declared, terminators);
            if (b->at != start + words * 32) {
                b->bad = 1;
            }
        } else if (abbrev == 3) { /* UNABBREV_RECORD */
            unsigned code = (unsigned)vbr(b, 6);
            unsigned n = (unsigned)vbr(b, 6), i;
            unsigned long long first = 0;

            for (i = 0; i < n && !b->bad; i++) {
                unsigned long long v = vbr(b, 6);

                if (!i) {
                    first = v;
                }
            }
            if (id == 12) {
                if (code == 1) {
                    *declared = (unsigned)first;
                }
                /* ret, br, switch */
                if (code == 10 || code == 11 || code == 12) {
                    (*terminators)++;
                }
            }
            records++;
        } else {
            b->bad = 1; /* an abbreviation nobody defined */
        }
    }
    return records;
}

static void check_container(const char *name, const SpvDxilResult *r,
                            unsigned stage)
{
    const unsigned char *b = r->bytes;
    unsigned char sum[16];
    unsigned n, i, seen = 0;

    CHECK(r->size >= 52 && !memcmp(b, "DXBC", 4), "%s: no container", name);
    if (r->size < 52) {
        return;
    }
    CHECK(rd32(b + 24) == r->size, "%s: size field", name);
    spv_dxbc_checksum(b + 20, r->size - 20, sum);
    CHECK(!memcmp(sum, b + 4, 16), "%s: checksum", name);
    n = rd32(b + 28);
    for (i = 0; i < n; i++) {
        unsigned off = rd32(b + 32 + 4 * i), len;

        CHECK(off + 8 <= r->size, "%s: part %u offset", name, i);
        if (off + 8 > r->size) {
            return;
        }
        len = rd32(b + off + 4);
        CHECK(off + 8 + len <= r->size && !(len & 3), "%s: part %u size",
              name, i);
        if (off + 8 + len > r->size) {
            return;
        }
        if (!memcmp(b + off, "DXIL", 4)) {
            const unsigned char *t = b + off + 8;
            unsigned bc_off = rd32(t + 16), bc_len = rd32(t + 20);
            unsigned declared = 0, terminators = 0, records;
            Bits bits;

            seen |= 16;
            CHECK(rd32(t) == ((stage << 16) | 0x60), "%s: version", name);
            CHECK(rd32(t + 4) * 4 == len, "%s: program size", name);
            CHECK(!memcmp(t + 8, "DXIL", 4) && rd32(t + 12) == 0x100,
                  "%s: bitcode header", name);
            CHECK(bc_off == 16 && bc_len + 24 == len && !(bc_len & 3),
                  "%s: bitcode bounds", name);
            if (bc_off != 16 || bc_len + 24 != len || bc_len < 8) {
                continue;
            }
            CHECK(!memcmp(t + 24, "BC\xc0\xde", 4), "%s: bitcode magic",
                  name);
            bits.p = t + 24;
            bits.bits = (size_t)bc_len * 8;
            bits.at = 32;
            bits.bad = 0;
            /* the module block, then nothing */
            CHECK(get(&bits, 2) == 1 && vbr(&bits, 8) == 8,
                  "%s: no module block", name);
            {
                unsigned w = (unsigned)vbr(&bits, 4);
                size_t words;

                bits.at = (bits.at + 31) & ~(size_t)31;
                words = (size_t)get(&bits, 32);
                CHECK(bits.at + words * 32 == bits.bits,
                      "%s: module length", name);
                records = walk(&bits, w, 8, 1, &declared, &terminators);
            }
            CHECK(!bits.bad && bits.at == bits.bits, "%s: bitstream", name);
            CHECK(records > 20, "%s: %u records", name, records);
            CHECK(declared && declared == terminators,
                  "%s: %u blocks declared, %u ended", name, declared,
                  terminators);
        } else if (!memcmp(b + off, "ISG1", 4)) {
            seen |= 1;
            CHECK(len >= 8 && 8 + rd32(b + off + 8) * 32 <= len,
                  "%s: input signature", name);
        } else if (!memcmp(b + off, "OSG1", 4)) {
            seen |= 2;
            CHECK(len >= 8 && 8 + rd32(b + off + 8) * 32 <= len &&
                  rd32(b + off + 8) > 0, "%s: output signature", name);
        } else if (!memcmp(b + off, "PSV0", 4)) {
            seen |= 4;
            CHECK(len >= 32 && rd32(b + off + 8) == 24,
                  "%s: validation record", name);
        } else if (!memcmp(b + off, "SFI0", 4)) {
            seen |= 8;
        }
    }
    CHECK(seen == 31, "%s: parts %u", name, seen);
}

int main(int argc, char **argv)
{
    unsigned i, k;
    int print = argc > 2 && !strcmp(argv[2], "--print");
    SpvDxilResult r;
    unsigned bad[8] = { 0x07230203, 0x10000, 0, 8, 0, 0, 0, 0 };

    if (argc < 2) {
        fprintf(stderr, "usage: test-spv-dxil <data dir> [--print]\n");
        return 2;
    }
    for (i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        char path[1024], hex[33];
        FILE *f;
        long len;
        uint32_t *words;
        SpvDxbcResult x;

        snprintf(path, sizeof(path), "%s/%s.spv", argv[1], cases[i].name);
        f = fopen(path, "rb");
        if (!f) {
            fprintf(stderr, "%s: cannot open\n", path);
            return 2;
        }
        fseek(f, 0, SEEK_END);
        len = ftell(f);
        fseek(f, 0, SEEK_SET);
        words = malloc((size_t)len);
        if (!words || fread(words, 1, (size_t)len, f) != (size_t)len) {
            return 2;
        }
        fclose(f);
        if (!spv_to_dxil(words, (size_t)len / 4, &r)) {
            CHECK(0, "%s: %s", cases[i].name, r.error);
            free(words);
            continue;
        }
        check_container(cases[i].name, &r, cases[i].stage);
        /* a renderer binds both translations the same way */
        if (spv_to_dxbc(words, (size_t)len / 4, &x)) {
            CHECK(x.input_mask == r.input_mask &&
                  x.input_int_mask == r.input_int_mask &&
                  x.tex_mask == r.tex_mask && x.cb_mask == r.cb_mask &&
                  !memcmp(x.cb_bytes, r.cb_bytes, sizeof(x.cb_bytes)),
                  "%s: bindings differ from the DXBC translation",
                  cases[i].name);
            free(x.bytes);
        }
        for (k = 0; k < 16; k++) {
            snprintf(hex + k * 2, 3, "%02x", r.bytes[4 + k]);
        }
        if (print) {
            printf("%s %s %u bytes\n", cases[i].name, hex, (unsigned)r.size);
        } else {
            CHECK(!strcmp(hex, cases[i].digest), "%s: digest %s, expected %s",
                  cases[i].name, hex, cases[i].digest);
        }
        /* every truncation is an error or a module, never a fault */
        for (k = 5; k < (unsigned)len / 4; k += 1 + k / 16) {
            SpvDxilResult t;

            spv_to_dxil(words, k, &t);
            free(t.bytes);
        }
        free(r.bytes);
        free(words);
    }
    /* what it does not translate is refused, with a reason */
    CHECK(!spv_to_dxil(bad, 5, &r) && r.error[0] && !r.bytes,
          "an empty module was accepted");
    bad[0] = 0;
    CHECK(!spv_to_dxil(bad, 8, &r) && r.error[0], "a bad magic was accepted");
    if (fails) {
        fprintf(stderr, "test-spv-dxil: %d FAILED\n", fails);
        return 1;
    }
    if (!print) {
        printf("SPIR-V to DXIL: %u modules: PASS\n",
               (unsigned)(sizeof(cases) / sizeof(cases[0])));
    }
    return 0;
}
