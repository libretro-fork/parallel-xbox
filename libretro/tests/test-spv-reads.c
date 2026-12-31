/*
 * What of its block a shader reads (pgraph/spv/reads.c): shaders with known
 * answers through the core's compiler, modules the core's generators made
 * against a plain walk of theirs, and modules cut short or changed at random.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "hw/xbox/nv2a/pgraph/spv/glslc.h"
#include "hw/xbox/nv2a/pgraph/spv/reads.h"

static int failures;

#define CHECK(ok, ...) do {                                               \
        if (!(ok)) {                                                      \
            fprintf(stderr, "FAIL %s:%d: ", __FILE__, __LINE__);          \
            fprintf(stderr, __VA_ARGS__);                                 \
            fputc('\n', stderr);                                          \
            failures++;                                                   \
        }                                                                 \
    } while (0)

/* Ascending, apart, inside the block, whole units but for its end */
static void check_shape(const char *name, const SpvReads *r, size_t size)
{
    size_t end = 0;
    unsigned i;

    CHECK(r->n <= SPV_READS, "%s: %u ranges", name, r->n);
    for (i = 0; i < r->n && i < SPV_READS; i++) {
        size_t at = r->r[i].at, to = at + r->r[i].bytes;

        CHECK(r->r[i].bytes && !(at % 16) && (!i || at > end) && to <= size &&
                  (!(to % 16) || to == size),
              "%s: range %u is %zu to %zu of %zu", name, i, at, to, size);
        end = to;
    }
}

static bool covered(const SpvReads *r, size_t at)
{
    unsigned i;

    for (i = 0; i < r->n; i++) {
        if (at >= r->r[i].at && at < (size_t)r->r[i].at + r->r[i].bytes) {
            return true;
        }
    }
    return false;
}

static bool is_chain(uint32_t word)
{
    return (word & 0xFFFF) == 65 || (word & 0xFFFF) == 66;
}

/* what: the ranges as text, "at+bytes at+bytes" */
static void shader(const char *name, const char *block, const char *body,
                   size_t size, const char *what)
{
    char source[8192], got[512] = "";
    GlslcOptions options;
    GlslcResult res;
    SpvReads reads;
    size_t len = 0, k;
    uint8_t *from, *to;
    unsigned i;

    memset(&options, 0, sizeof(options));
    memset(&res, 0, sizeof(res));
    options.emit_layout = true;
    snprintf(source, sizeof(source),
             "#version 450\n%s"
             "layout(location = 0) in vec4 v;\n"
             "void main() { %s }\n", block, body);
    if (!glslc_compile(GLSLC_STAGE_VERTEX, source, &options, &res)) {
        CHECK(0, "%s does not compile: %s", name, res.error);
        return;
    }
    CHECK(res.uniforms.size == size, "%s: a block of %zu, not %zu", name,
          res.uniforms.size, size);
    memset(&reads, 0xEE, sizeof(reads));
    spv_block_reads(res.words, res.num_words, res.uniforms.size, &reads);
    check_shape(name, &reads, size);
    for (i = 0; i < reads.n && i < SPV_READS; i++) {
        len += (size_t)snprintf(got + len, sizeof(got) - len, "%s%u+%u",
                                i ? " " : "", reads.r[i].at,
                                reads.r[i].bytes);
    }
    CHECK(!strcmp(got, what), "%s: reads %s, not %s", name, got, what);

    /* those bytes and no others are copied */
    from = malloc(size + 1);
    to = malloc(size + 1);
    memset(from, 0x5A, size + 1);
    memset(to, 0xA5, size + 1);
    spv_reads_copy(&reads, to, from);
    for (k = 0; k <= size; k++) {
        if (to[k] != (covered(&reads, k) ? 0x5A : 0xA5)) {
            CHECK(0, "%s: byte %zu is not as it should be", name, k);
            break;
        }
    }
    free(from);
    free(to);
    glslc_result_free_words(&res);
    free(res.uniforms.members);
    free(res.push_constants.members);
}

#define BLOCK "layout(binding = 0, std140) uniform U { vec4 a; vec4 c[192];" \
              " vec4 t[8]; float last; };\n"
#define SIZE (16 + 3072 + 128 + 16)

static void known(void)
{
    char body[2048] = "gl_Position = v";
    int i;

    shader("first", BLOCK, "gl_Position = a;", SIZE, "0+16");
    shader("constant", BLOCK, "gl_Position = c[96];", SIZE, "1552+16");
    shader("matrix", BLOCK,
           "gl_Position = vec4(dot(v, c[4]), dot(v, c[5]), dot(v, c[6]),"
           " dot(v, c[7]));", SIZE, "80+64");
    shader("near", BLOCK, "gl_Position = c[0] + c[4];", SIZE, "16+80");
    shader("apart", BLOCK, "gl_Position = c[0] + c[5];", SIZE, "16+16 96+16");
    shader("two arrays", BLOCK, "gl_Position = c[100] + t[1];", SIZE,
           "1616+16 3104+16");
    shader("a component", BLOCK, "gl_Position = vec4(c[50].y);", SIZE,
           "816+16");
    shader("any of it", BLOCK, "gl_Position = c[int(v.x)];", SIZE, "16+3072");
    shader("any of the short one", BLOCK,
           "gl_Position = t[int(v.x)] + a;", SIZE, "0+16 3088+128");
    shader("any and one", BLOCK, "gl_Position = c[int(v.x)] + c[3];", SIZE,
           "16+3072");
    shader("the end", BLOCK, "gl_Position = vec4(last);", SIZE, "3216+16");
    shader("nothing", BLOCK, "gl_Position = v;", SIZE, "");
    /* more places than there are ranges: some become one */
    for (i = 0; i < 24; i++) {
        snprintf(body + strlen(body), sizeof(body) - strlen(body),
                 " + c[%d]", i * 8);
    }
    strcat(body, ";");
    shader("many", BLOCK, body, SIZE, "16+2960");
}

/* An instruction more at the end of a shader that reads c[3] alone: with
 * the pointer to the array or to the block it reads all of either */
static void uses(void)
{
    static const struct {
        const char *name;
        uint32_t op, words;     /* the pointer the last of them */
        bool block;
        uint32_t at, bytes;
    } more[] = {
        { "nothing more", 0, 1, false, 64, 16 },
        { "the array loaded", 61, 4, false, 16, 3072 },
        { "the array copied", 63, 3, false, 16, 3072 },
        { "the array handed on", 57, 5, false, 16, 3072 },
        { "the block loaded", 61, 4, true, 0, SIZE },
        { "the block copied", 63, 3, true, 0, SIZE },
        { "the block handed on", 57, 5, true, 0, SIZE },
        { "cut short", 61, 0, false, 0, SIZE }
    };
    GlslcOptions options;
    GlslcResult res;
    uint32_t *w, array = 0, block = 0;
    size_t i, n;

    memset(&options, 0, sizeof(options));
    memset(&res, 0, sizeof(res));
    if (!glslc_compile(GLSLC_STAGE_VERTEX, "#version 450\n" BLOCK
                       "void main() { gl_Position = c[3]; }\n", &options,
                       &res)) {
        CHECK(0, "uses: does not compile: %s", res.error);
        return;
    }
    n = res.num_words;
    for (i = 5; i < n; i += res.words[i] >> 16) {
        if ((res.words[i] & 0xFFFF) == 59 && res.words[i + 3] == 2) {
            block = res.words[i + 2];
        }
        if (is_chain(res.words[i]) && res.words[i + 3] == block &&
            res.words[i] >> 16 == 5) {
            array = res.words[i + 2];
        }
    }
    CHECK(array && block, "uses: no pointer to the array");
    w = malloc((n + 8) * 4);
    for (i = 0; i < sizeof(more) / sizeof(*more); i++) {
        uint32_t words = more[i].words;
        SpvReads reads;

        memcpy(w, res.words, n * 4);
        memset(w + n, 0, 8 * 4);
        w[n] = (words ? words : 9) << 16 | more[i].op;
        if (words > 1) {
            w[n + words - 1] = more[i].block ? block : array;
        }
        spv_block_reads(w, n + (words ? words : 4), SIZE, &reads);
        CHECK(reads.n == 1 && reads.r[0].at == more[i].at &&
                  reads.r[0].bytes == more[i].bytes,
              "%s: %u ranges, the first %u+%u", more[i].name, reads.n,
              reads.r[0].at, reads.r[0].bytes);
    }
    free(w);
    glslc_result_free_words(&res);
    free(res.uniforms.members);
    free(res.push_constants.members);
}

/* --- modules of the generators' ----------------------------------------- */

static uint32_t constant_of(const uint32_t *w, size_t n, uint32_t id, bool *is)
{
    size_t i;

    for (i = 5; i < n; i += w[i] >> 16) {
        if ((w[i] & 0xFFFF) == 43 && w[i + 2] == id) {
            *is = true;
            return w[i + 3];
        }
    }
    *is = false;
    return 0;
}

static uint32_t find_op(const uint32_t *w, size_t n, uint32_t op, size_t at,
                        uint32_t id, size_t *where)
{
    size_t i;

    for (i = 5; i < n; i += w[i] >> 16) {
        if ((w[i] & 0xFFFF) == op && w[i + at] == id) {
            *where = i;
            return 1;
        }
    }
    return 0;
}

static uint32_t decoration(const uint32_t *w, size_t n, uint32_t op,
                           uint32_t id, int64_t member, uint32_t what,
                           bool *is)
{
    size_t i;

    for (i = 5; i < n; i += w[i] >> 16) {
        size_t k = member >= 0 ? 3 : 2;

        if ((w[i] & 0xFFFF) == op && w[i + 1] == id &&
            (member < 0 || w[i + 2] == (uint32_t)member) && w[i + k] == what) {
            *is = true;
            return w[i + k + 1];
        }
    }
    *is = false;
    return 0;
}

/* The member's element that index names, or with 0 the member, is covered */
static void place(const char *name, const uint32_t *w, size_t n,
                  const SpvReads *reads, uint32_t type, size_t st,
                  uint32_t member, uint32_t index)
{
    bool is;
    uint32_t offset = decoration(w, n, 72, type, member, 35, &is);
    uint32_t stride, length, which, m, k;
    size_t at;

    CHECK(is, "%s: member %u has no offset", name, member);
    if (!find_op(w, n, 28, 1, w[st + 2 + member], &at)) {
        CHECK(covered(reads, offset), "%s: %u is left out", name, offset);
        return;
    }
    stride = decoration(w, n, 71, w[st + 2 + member], -1, 6, &is);
    length = constant_of(w, n, w[at + 3], &is);
    which = constant_of(w, n, index, &is);
    for (m = 0; m < length; m++) {
        for (k = 0; k < stride && (!is || m == which); k++) {
            CHECK(covered(reads, offset + (size_t)m * stride + k),
                  "%s: %u[%u] is left out", name, offset, m);
        }
    }
}

/* Every place the module names is among those found, and so is all of an
 * array it picks from as it runs. How many chains were looked at. */
static unsigned walk(const char *name, const uint32_t *w, size_t n,
                     bool *narrow)
{
    uint32_t var = 0, type = 0;
    size_t i, at, size = 0, st = 0;
    unsigned chains = 0, members;
    SpvReads reads;
    bool is;

    for (i = 5; i < n; i += w[i] >> 16) {
        if ((w[i] & 0xFFFF) == 59 && w[i + 3] == 2) {
            var = w[i + 2];
            if (find_op(w, n, 32, 1, w[i + 1], &at)) {
                type = w[at + 3];
            }
        }
    }
    if (!var || !find_op(w, n, 30, 1, type, &st)) {
        return 0;
    }
    members = (w[st] >> 16) - 2;
    /* its size: the last member's end, an array's by its length */
    {
        uint32_t last = w[st + 1 + members], length = 1, stride = 16;
        uint32_t offset = decoration(w, n, 72, type, members - 1, 35, &is);

        if (find_op(w, n, 28, 1, last, &at)) {
            length = constant_of(w, n, w[at + 3], &is);
            stride = decoration(w, n, 71, last, -1, 6, &is);
        }
        size = offset + (size_t)length * stride;
    }
    spv_block_reads(w, n, size, &reads);
    check_shape(name, &reads, size);
    *narrow = !(reads.n == 1 && reads.r[0].bytes == size);
    for (i = 5; i < n; i += w[i] >> 16) {
        uint32_t member;
        size_t j, uses = 0;

        if (!is_chain(w[i]) || w[i + 3] != var) {
            continue;
        }
        chains++;
        member = constant_of(w, n, w[i + 4], &is);
        CHECK(is && member < members, "%s: a member by no constant", name);
        for (j = i; w[i] >> 16 == 5 && j < n; j += w[j] >> 16) {
            /* the member first and the element of that next */
            if (is_chain(w[j]) && w[j + 3] == w[i + 2]) {
                place(name, w, n, &reads, type, st, member, w[j + 4]);
                uses++;
            }
        }
        if (!uses) {
            place(name, w, n, &reads, type, st, member,
                  w[i] >> 16 > 5 ? w[i + 5] : 0);
        }
    }
    return chains;
}

static uint32_t *load(const char *path, size_t *words)
{
    uint32_t *w;
    long bytes;
    FILE *f;

    f = fopen(path, "rb");
    if (!f) {
        CHECK(0, "%s is not there", path);
        return NULL;
    }
    fseek(f, 0, SEEK_END);
    bytes = ftell(f);
    fseek(f, 0, SEEK_SET);
    w = malloc((size_t)bytes);
    *words = fread(w, 4, (size_t)bytes / 4, f);
    fclose(f);
    return w;
}

static unsigned rnd(void)
{
    static uint32_t x = 2463534242u;

    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    return x;
}

/* Whatever the words are, no more than they and the block are touched */
static void broken(const uint32_t *w, size_t n)
{
    int i, k;

    for (i = 0; i < 3000; i++) {
        size_t cut = i & 1 ? n : rnd() % (n + 1);
        uint32_t *copy = malloc(cut * 4 + 1);
        size_t size = rnd() % 8192;
        SpvReads reads;

        memcpy(copy, w, cut * 4);
        for (k = 0; cut > 5 && k < 1 + i % 4; k++) {
            size_t at = 5 + rnd() % (cut - 5);

            copy[at] = rnd() & 1 ? rnd() : copy[at] ^ 1u << rnd() % 32;
        }
        spv_block_reads(copy, cut, size, &reads);
        check_shape("broken", &reads, size);
        free(copy);
    }
}

int main(int argc, char **argv)
{
    unsigned chains = 0, narrow = 0;
    SpvReads reads;
    int i;

    if (argc < 2) {
        fprintf(stderr, "usage: %s MODULE...\n", argv[0]);
        return 2;
    }
    known();
    uses();
    spv_block_reads(NULL, 0, 100, &reads);
    CHECK(reads.n == 1 && !reads.r[0].at && reads.r[0].bytes == 100,
          "no module: not the whole block");
    spv_block_reads(NULL, 0, 0, &reads);
    CHECK(!reads.n, "no block: something of it");
    for (i = 1; i < argc; i++) {
        size_t n = 0;
        uint32_t *w = load(argv[i], &n);
        bool is = false;

        if (w) {
            chains += walk(argv[i], w, n, &is);
            narrow += is;
            broken(w, n);
        }
        free(w);
    }
    CHECK(chains > 30 && narrow, "%u places in the modules, %u narrower",
          chains, narrow);
    if (failures) {
        fprintf(stderr, "%d failures\n", failures);
        return 1;
    }
    printf("what shaders read of their block: ok (%u places in %d modules)\n",
           chains, argc - 1);
    return 0;
}
