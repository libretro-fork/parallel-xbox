/* SPIR-V to AIR (hw/xbox/nv2a/pgraph/d3d/spv-air.c) against the modules
 * test-spv-dxbc.c uses (data/spv-dxbc): each must translate, the vertex
 * shaders on their own, as points and with each geometry shader, to a
 * library whose sizes and hash add up around wrapped bitcode, for macOS and
 * for iOS, and byte for byte the one recorded here; and a module that is cut
 * short must be refused, not read past.
 *
 * What the libraries recorded compute was compared with the SPIR-V's own on
 * a Vulkan driver, and LLVM 3.5, whose bitcode this is, takes them
 * (test-spv-air-gpu.py). A changed digest is a changed translation: run that
 * before recording it.
 *
 *   test-spv-air <data dir> [--print | --write <dir>]
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <lrc_hash.h>

#include "hw/xbox/nv2a/pgraph/d3d/spv-air.h"

static const struct {
    const char *name, *geometry; /* "points": none, each a square */
    int fragment;
    unsigned verts, prim;
    const char *digest;
} cases[] = {
    { "vs-vertexid", NULL, 0, 1, 3, "588a4f0688db4e5f80266c5b9bc7900e" },
    { "vs-switch-phi", "points", 0, 6, 3, "c22a798d8ee50315f2f9d7b17fd8e6e8" },
    { "vs-switch-phi", "gs-triangle", 0, 3, 3, "5b932cf8ef46ce22a9cbdfe4dd3dbb5f" },
    { "vs-switch-phi", "gs-quad", 0, 6, 3, "1b43fc2dff826767b7c81209da2cf487" },
    { "ps-plain", NULL, 1, 0, 0, "8ecfc422c90546fc0a42f53173f941d7" },
    { "ps-loop-sample", NULL, 1, 0, 0, "5e7b8c46a29f07090f91e056279286b8" },
    { "ps-calls", NULL, 1, 0, 0, "5e4421c844959d415bf90e5eaa8c7249" },
    { "ps-face-targets-depth", NULL, 1, 0, 0, "59a3be6f2dd2fe7f7e901f18fac38348" },
    { "ps-stencil-fetch", NULL, 1, 0, 0, "dc7834f0181534567bd338ddcea57789" },
};
#define CASES (sizeof(cases) / sizeof(cases[0]))

static int fails;

#define CHECK(cond, what) \
    do { \
        if (!(cond)) { \
            fprintf(stderr, "%s: %s\n", cases[i].name, what); \
            fails++; \
        } \
    } while (0)

static uint32_t *load(const char *dir, const char *name, size_t *words)
{
    char path[1024];
    uint32_t *w;
    FILE *f;
    long size;

    sprintf(path, "%.900s/%s.spv", dir, name);
    f = fopen(path, "rb");
    if (!f) {
        fprintf(stderr, "cannot read %s\n", path);
        exit(2);
    }
    fseek(f, 0, SEEK_END);
    size = ftell(f);
    rewind(f);
    w = (uint32_t *)malloc((size_t)size);
    *words = (size_t)size / 4;
    if (!w || fread(w, 4, *words, f) != *words) {
        exit(2);
    }
    fclose(f);
    return w;
}

static unsigned rd32(const uint8_t *p)
{
    return p[0] | p[1] << 8 | p[2] << 16 | (unsigned)p[3] << 24;
}

static void hash(const uint8_t *p, size_t n, uint8_t *to)
{
    struct sha256_state s;

    sha256_stream_init(&s, 0);
    sha256_stream_update(&s, p, n);
    sha256_stream_final(&s, to);
}

/* The container around the one function's bitcode */
static void library(size_t i, const SpvAirResult *r, int ios)
{
    const uint8_t *p = r->bytes, *tag;
    unsigned code = rd32(p + 72), size = rd32(p + 80), in, n;
    uint8_t is[32];

    CHECK(!memcmp(p, "MTLB", 4) && p[4] == 1 && p[5] == (ios ? 0 : 0x80),
          "not a library for that system");
    CHECK(rd32(p + 16) == r->size && code + size == r->size &&
              !(code & 15) && !(size & 15),
          "the sizes do not add up");
    CHECK(rd32(p + 24) == 88 && rd32(p + 40) == 92 + rd32(p + 32) &&
              rd32(p + 56) == rd32(p + 40) + rd32(p + 48) &&
              code == rd32(p + 56) + rd32(p + 64),
          "the parts are not one after another");
    in = rd32(p + code + 8);
    n = rd32(p + code + 12);
    CHECK(rd32(p + code) == 0x0b17c0deu && in == 20 && in + n <= size &&
              !memcmp(p + code + in, "BC\xc0\xde", 4),
          "not wrapped bitcode");
    for (tag = p + 96; tag + 38 < p + code && memcmp(tag, "HASH", 4); tag++) {
    }
    hash(p + code, size, is);
    CHECK(!memcmp(tag, "HASH", 4) && !memcmp(tag + 6, is, 32),
          "the hash is another's");
}

static int translate(size_t i, const uint32_t *w, size_t n, const uint32_t *g,
                     size_t gn, unsigned flags, SpvAirResult *r)
{
    if (cases[i].fragment) {
        return spv_to_air_fragment(w, n, flags, r);
    }
    if (cases[i].geometry && !g) {
        flags |= SPV_AIR_POINTS;
    }
    return spv_to_air_vertex(w, n, g, gn, flags, r);
}

int main(int argc, char **argv)
{
    int print = argc > 2 && !strcmp(argv[2], "--print");
    const char *write = argc > 3 && !strcmp(argv[2], "--write") ? argv[3]
                                                                : NULL;
    size_t i;

    if (argc < 2) {
        fprintf(stderr, "usage: test-spv-air <data dir> [--print | "
                        "--write <dir>]\n");
        return 2;
    }
    for (i = 0; i < CASES; i++) {
        size_t n, gn = 0, k, at = 0;
        uint32_t *w = load(argv[1], cases[i].name, &n), *g = NULL;
        SpvAirResult r[2];
        uint8_t both[64], digest[32];
        char hex[33];
        int ios;

        if (cases[i].geometry && strcmp(cases[i].geometry, "points")) {
            g = load(argv[1], cases[i].geometry, &gn);
        }
        for (ios = 0; ios < 2; ios++) {
            if (!translate(i, w, n, g, gn, ios ? SPV_AIR_IOS : 0, &r[ios])) {
                fprintf(stderr, "%s: %s\n", cases[i].name, r[ios].error);
                return 1;
            }
            library(i, &r[ios], ios);
            hash(r[ios].bytes, r[ios].size, both + 32 * ios);
        }
        CHECK(r[0].out_verts == cases[i].verts && r[0].out_prim == cases[i].prim,
              "another number of vertices");
        hash(both, 64, digest);
        for (k = 0; k < 16; k++) {
            sprintf(hex + 2 * k, "%02x", digest[k]);
        }
        if (print) {
            printf("%s %s %s\n", cases[i].name,
                   cases[i].geometry ? cases[i].geometry : "-", hex);
        } else {
            CHECK(!strcmp(hex, cases[i].digest), "another library");
        }
        if (write) {
            char path[1200];
            FILE *f;

            sprintf(path, "%.900s/%s-%s.metallib", write, cases[i].name,
                    cases[i].geometry ? cases[i].geometry : "alone");
            f = fopen(path, "wb");
            if (!f || fwrite(r[0].bytes, 1, r[0].size, f) != r[0].size) {
                fprintf(stderr, "cannot write %s\n", path);
                return 2;
            }
            fclose(f);
        }
        free(r[0].bytes);
        free(r[1].bytes);
        /* every length it could be cut to, in memory of its own */
        for (at = 0; at < n; at += at < 64 ? 1 : 1 + n / 97) {
            uint32_t *cut = (uint32_t *)malloc(at * 4 + 1);
            SpvAirResult c;

            memcpy(cut, w, at * 4);
            if (translate(i, cut, at, g, gn, 0, &c)) {
                fprintf(stderr, "%s: taken with %u of its %u words\n",
                        cases[i].name, (unsigned)at, (unsigned)n);
                fails++;
                free(c.bytes);
            }
            free(cut);
        }
        free(w);
        free(g);
    }
    if (!print) {
        printf("SPIR-V to AIR: %u functions: %s\n", (unsigned)CASES,
               fails ? "FAIL" : "PASS");
    }
    return fails != 0;
}
