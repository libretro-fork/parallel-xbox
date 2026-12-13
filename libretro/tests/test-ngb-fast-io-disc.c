/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Sparse metadata-only XDVDFS fixtures exercise the production parser. */
#include <assert.h>
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include "xemu-ngb-fast-io-disc.h"

#define ARCHIVES (sizeof(ngb_io_archives) / sizeof(ngb_io_archives[0]))
#define NODES (ARCHIVES + 1)
#define ROOT 81920u
#define LOAD 131072u
#define LOAD_SIZE 37596u
typedef struct { const char *name; int archive; } Row;
typedef struct {
    uint8_t volume[2048], root[NODES * 32], loader[LOAD_SIZE], headers[ARCHIVES][8];
    uint64_t extent[ARCHIVES], bytes;
    unsigned slot[ARCHIVES], next, calls, fail, max_read;
} Fixture;
static Fixture f;
static void put32(uint8_t *p, uint32_t v)
{ for (unsigned i = 0; i < 4; i++) p[i] = v >> (8 * i); }
static void put16(uint8_t *p, unsigned v) { p[0] = v; p[1] = v >> 8; }
static int order(const void *a, const void *b)
{
    /* XDVDFS sorts upper-case names: '_' follows 'C', unlike lower-case
     * strcmp ordering. Keep this independent of the production comparator. */
    const unsigned char *x = (const unsigned char *)((const Row *)a)->name;
    const unsigned char *y = (const unsigned char *)((const Row *)b)->name;
    while (*x && toupper(*x) == toupper(*y)) { x++; y++; }
    return toupper(*x) - toupper(*y);
}
static unsigned tree(Row *r, unsigned begin, unsigned end)
{
    unsigned middle = begin + (end - begin) / 2, at = f.next++ * 32;
    uint8_t *p = f.root + at;
    if (begin < middle) put16(p, tree(r, begin, middle) / 4);
    if (middle + 1 < end) put16(p + 2, tree(r, middle + 1, end) / 4);
    int i = r[middle].archive;
    put32(p + 4, i < 0 ? LOAD / 2048 : f.extent[i] / 2048);
    put32(p + 8, i < 0 ? LOAD_SIZE : ngb_io_archives[i].bytes);
    p[13] = strlen(r[middle].name);
    assert(p[13] < 18);
    memcpy(p + 14, r[middle].name, p[13]);
    if (i >= 0) f.slot[i] = at;
    return at;
}
static void initialize(void)
{
    Row rows[NODES]; uint64_t next = 196608;
    memset(&f, 0, sizeof(f));
    memcpy(f.volume, "MICROSOFT*XBOX*MEDIA", 20);
    memcpy(f.volume + 2028, "MICROSOFT*XBOX*MEDIA", 20);
    put32(f.volume + 20, ROOT / 2048);
    put32(f.volume + 24, sizeof(f.root));
    for (unsigned i = 0; i < ARCHIVES; i++) {
        rows[i] = (Row){ngb_io_archives[i].name, i};
        f.extent[i] = next;
        next += (ngb_io_archives[i].bytes + UINT64_C(2047)) & ~UINT64_C(2047);
        memcpy(f.headers[i], "AFS\0", 4);
        put32(f.headers[i] + 4, ngb_io_archives[i].entries);
    }
    f.bytes = next;
    rows[ARCHIVES] = (Row){"load_img.bin", -1};
    qsort(rows, NODES, sizeof(*rows), order);
    assert(tree(rows, 0, NODES) == 0 && f.next == NODES);
}
static bool span(uint64_t a, unsigned n, uint64_t start, size_t size)
{ return a >= start && a - start <= size && n <= size - (a - start); }
static bool readmeta(void *opaque, uint64_t a, void *p, unsigned n)
{
    Fixture *v = opaque;
    assert(n <= 2048);
    if (n > v->max_read) v->max_read = n;
    if (++v->calls == v->fail) return false;
    if (span(a, n, 65536, sizeof(v->volume))) memcpy(p, v->volume + a - 65536, n);
    else if (span(a, n, ROOT, sizeof(v->root))) memcpy(p, v->root + a - ROOT, n);
    else if (span(a, n, LOAD, sizeof(v->loader))) {
        assert(n <= 512);
        memcpy(p, v->loader + a - LOAD, n);
    } else {
        for (unsigned i = 0; i < ARCHIVES; i++) if (span(a, n, v->extent[i], 8)) {
            assert(n == 8); memcpy(p, v->headers[i], n); return true;
        }
        /* There are no archive payloads in this sparse fixture. */
        return false;
    }
    return true;
}
static bool eligible(uint64_t bytes)
{ f.calls = f.max_read = 0; return ngb_fast_io_disc_eligible(readmeta, &f, bytes); }
static NgbIoDisc disc(void)
{ return (NgbIoDisc){readmeta, &f, f.bytes, ROOT, sizeof(f.root)}; }
static void parser_tests(void)
{
    uint64_t offset; uint32_t bytes; NgbIoDisc d = disc();
    Row under = {"chr_army.afs", 0}, letter = {"chrch_06.afs", 0};
    assert(strcmp(under.name, letter.name) < 0 && order(&under, &letter) > 0);
    assert(ngb_io_name_compare(under.name, (const uint8_t *)letter.name,
                               strlen(letter.name)) > 0);
    assert(ngb_io_disc_file(&d, under.name, &offset, &bytes));
    assert(ngb_io_disc_file(&d, "chrch_02.afs", &offset, &bytes));
    assert(ngb_io_disc_file(&d, letter.name, &offset, &bytes));
    for (unsigned i = 0; i < ARCHIVES; i++) {
        assert(ngb_io_disc_file(&d, ngb_io_archives[i].name, &offset, &bytes));
        assert(offset == f.extent[i] && bytes == ngb_io_archives[i].bytes);
        uint8_t *node = f.root + f.slot[i];
        node[14] = '!';
        assert(!ngb_io_disc_file(&d, ngb_io_archives[i].name, &offset, &bytes));
        node[14] = ngb_io_archives[i].name[0];
        node[12] = 16;
        assert(!ngb_io_disc_file(&d, ngb_io_archives[i].name, &offset, &bytes));
        node[12] = 0;
        d.bytes = f.extent[i] + ngb_io_archives[i].bytes - 1;
        assert(!ngb_io_disc_file(&d, ngb_io_archives[i].name, &offset, &bytes));
        d.bytes = f.bytes;
    }
    assert(!ngb_io_disc_file(&d, "not-present.afs", &offset, &bytes));
    assert(ngb_io_disc_file(&d, "load_img.bin", &offset, &bytes) && offset == LOAD && bytes == LOAD_SIZE);
    uint8_t saved[32]; memcpy(saved, f.root, 32);
    f.root[13] = 0; assert(!ngb_io_disc_file(&d, "a", &offset, &bytes));
    memcpy(f.root, saved, 32);
    f.root[13] = 255; d.root_bytes = 32;
    assert(!ngb_io_disc_file(&d, "a", &offset, &bytes));
    d.root_bytes = sizeof(f.root); memcpy(f.root, saved, 32);
    put16(f.root, 0xffff); assert(!ngb_io_disc_file(&d, "a", &offset, &bytes));
    memcpy(f.root, saved, 32);
    /* A non-root node pointing to itself must terminate as a miss. */
    unsigned child = (saved[0] | (unsigned)saved[1] << 8) * 4;
    uint8_t old[2]; memcpy(old, f.root + child, 2);
    put16(f.root + child, child / 4);
    assert(!ngb_io_disc_file(&d, "a", &offset, &bytes));
    memcpy(f.root + child, old, 2);
    d.root = UINT64_MAX - 4;
    assert(!ngb_io_disc_file(&d, "a", &offset, &bytes));
    assert(ngb_io_name_compare("bgm.afs", (const uint8_t *)"BGM.AFS", 7) == 0);
    assert(ngb_io_name_compare("bgm.afs", (const uint8_t *)"bgm", 3) > 0);
    puts("PASS: public sparse directory lookup, 206 missing/directory/truncated files, bounds and cycle controls");
}
static void private_tests(const char *path)
{
    FILE *in = fopen(path, "rb"); assert(in);
    assert(fread(f.loader, 1, LOAD_SIZE, in) == LOAD_SIZE && fgetc(in) == EOF);
    fclose(in);
    assert(eligible(f.bytes)); unsigned calls = f.calls;
    assert(f.max_read == 2048);
    for (unsigned i = 1; i <= calls; i++) { f.fail = i; assert(!eligible(f.bytes)); }
    f.fail = 0;
    for (unsigned i = 0; i < LOAD_SIZE; i++) {
        f.loader[i] ^= 1; assert(!eligible(f.bytes)); f.loader[i] ^= 1;
    }
    for (unsigned i = 0; i < ARCHIVES; i++) {
        uint8_t *node = f.root + f.slot[i];
        node[14] = '!'; assert(!eligible(f.bytes)); node[14] = ngb_io_archives[i].name[0];
        node[12] = 16; assert(!eligible(f.bytes)); node[12] = 0;
        put32(node + 8, ngb_io_archives[i].bytes - 1); assert(!eligible(f.bytes));
        put32(node + 8, ngb_io_archives[i].bytes);
        f.headers[i][0] ^= 1; assert(!eligible(f.bytes)); f.headers[i][0] ^= 1;
        f.headers[i][4] ^= 1; assert(!eligible(f.bytes)); f.headers[i][4] ^= 1;
        assert(!eligible(f.extent[i] + ngb_io_archives[i].bytes - 1));
    }
    assert(eligible(f.bytes));
    printf("PASS: private exact loader; %u callback failures, %u loader-byte mutations, 206 archive controls\n", calls, LOAD_SIZE);
}
int main(int argc, char **argv)
{
    initialize(); parser_tests();
    assert(!ngb_fast_io_disc_eligible(NULL, &f, f.bytes));
    assert(!eligible(65536 + 2047));
    f.volume[0] ^= 1; assert(!eligible(f.bytes)); f.volume[0] ^= 1;
    f.volume[2028] ^= 1; assert(!eligible(f.bytes)); f.volume[2028] ^= 1;
    put32(f.volume + 24, 13); assert(!eligible(f.bytes));
    put32(f.volume + 24, 8u * 1024u * 1024u + 1); assert(!eligible(f.bytes));
    put32(f.volume + 24, sizeof(f.root));
    put32(f.volume + 20, UINT32_MAX); assert(!eligible(f.bytes));
    put32(f.volume + 20, ROOT / 2048);
    assert(!eligible(f.bytes)); /* Synthetic loader is never an accepted revision. */
    if (argc == 2) private_tests(argv[1]);
    else puts("UNQUALIFIED: exact private load_img.bin positive eligibility and digest/archive mutation coverage (set NGB_LOAD_IMG)");
    return 0;
}
