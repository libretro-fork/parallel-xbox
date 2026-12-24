/* SPIR-V to DXBC (hw/xbox/nv2a/pgraph/d3d/spv-dxbc.c) against modules the
 * core's own generators made (data/spv-dxbc, captured from a run of the
 * dashboard): each must translate to a container whose chunks and
 * instruction lengths add up, signed with a checksum that matches, and
 * byte for byte the container recorded here. A changed digest is a changed
 * translation: check the new output (vkd3d-compiler -x dxbc-tpf -b d3d-asm
 * disassembles it and converts it back to SPIR-V) before recording it.
 *
 *   test-spv-dxbc <data dir> [--print]
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "hw/xbox/nv2a/pgraph/d3d/spv-dxbc.h"

static const struct {
    const char *name;
    unsigned stage; /* the program type in the version token */
    const char *digest;
} cases[] = {
    { "vs-vertexid", 1, "99f856d95312706f8d959cc5f329b876" },
    { "ps-plain", 0, "80216d3ce9d49f9e39579afe6a1b1463" },
    { "gs-triangle", 2, "1b31cd731b5b78a1c60788669ba66414" },
    /* quads: a function with out parameters */
    { "gs-quad", 2, "136a73a949f1a7720aee5bab94e55981" },
    { "vs-switch-phi", 1, "e6224afa682717640d8c050476a50784" },
    { "ps-loop-sample", 0, "eeb8f356bfd30443abbc2c557dce069d" },
    { "ps-calls", 0, "7f5e79f65b7b077e388fe96497a7dc52" },
    /* a depth buffer's words: its stencil plane is an integer texture */
    { "ps-stencil-fetch", 0, "7b9d340ae7e61ef4d4cb36769a3d1595" },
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

/* chunk sizes, the instruction stream's lengths, and a final ret */
static void check_container(const char *name, const SpvDxbcResult *r,
                            unsigned stage)
{
    const unsigned char *b = r->bytes;
    unsigned char sum[16];
    unsigned n, i, seen = 0;

    CHECK(r->size >= 44 && !memcmp(b, "DXBC", 4), "%s: no container", name);
    if (r->size < 44) {
        return;
    }
    CHECK(rd32(b + 24) == r->size, "%s: size field", name);
    spv_dxbc_checksum(b + 20, r->size - 20, sum);
    CHECK(!memcmp(sum, b + 4, 16), "%s: checksum", name);
    n = rd32(b + 28);
    for (i = 0; i < n; i++) {
        unsigned off = rd32(b + 32 + 4 * i), len;

        CHECK(off + 8 <= r->size, "%s: chunk %u offset", name, i);
        if (off + 8 > r->size) {
            return;
        }
        len = rd32(b + off + 4);
        CHECK(off + 8 + len <= r->size && !(len & 3), "%s: chunk %u size",
              name, i);
        if (!memcmp(b + off, "SHEX", 4)) {
            const unsigned char *t = b + off + 8;
            unsigned words = rd32(t + 4), at = 2, last = 0;

            seen |= 4;
            CHECK(rd32(t) == ((stage << 16) | 0x50), "%s: version", name);
            CHECK(words * 4 == len, "%s: token count", name);
            while (at < words) {
                unsigned tk = rd32(t + at * 4);
                unsigned ilen = (tk >> 24) & 0x7f;

                if (!ilen) {
                    break;
                }
                last = tk & 0x7ff;
                at += ilen;
            }
            CHECK(at == words, "%s: instruction lengths", name);
            /* ret, or the endloop of a body whose paths all returned */
            CHECK(last == 62 || last == 22, "%s: last opcode %u", name, last);
        } else if (!memcmp(b + off, "ISGN", 4)) {
            seen |= 1;
        } else if (!memcmp(b + off, "OSGN", 4)) {
            seen |= 2;
        }
    }
    CHECK(seen == 7, "%s: chunks %u", name, seen);
}

int main(int argc, char **argv)
{
    unsigned i, k;
    int print = argc > 2 && !strcmp(argv[2], "--print");
    SpvDxbcResult r;
    unsigned bad[8] = { 0x07230203, 0x10000, 0, 8, 0, 0, 0, 0 };

    if (argc < 2) {
        fprintf(stderr, "usage: test-spv-dxbc <data dir> [--print]\n");
        return 2;
    }
    for (i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        char path[1024], hex[33];
        FILE *f;
        long len;
        uint32_t *words;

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
        if (!spv_to_dxbc(words, (size_t)len / 4, &r)) {
            CHECK(0, "%s: %s", cases[i].name, r.error);
            free(words);
            continue;
        }
        check_container(cases[i].name, &r, cases[i].stage);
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
            SpvDxbcResult t;

            spv_to_dxbc(words, k, &t);
            free(t.bytes);
        }
        free(r.bytes);
        free(words);
    }
    /* what it does not translate is refused, with a reason */
    CHECK(!spv_to_dxbc(bad, 5, &r) && r.error[0] && !r.bytes,
          "an empty module was accepted");
    bad[0] = 0;
    CHECK(!spv_to_dxbc(bad, 8, &r) && r.error[0], "a bad magic was accepted");
    if (fails) {
        fprintf(stderr, "test-spv-dxbc: %d FAILED\n", fails);
        return 1;
    }
    if (!print) {
        printf("SPIR-V to DXBC: %u modules: PASS\n",
               (unsigned)(sizeof(cases) / sizeof(cases[0])));
    }
    return 0;
}
