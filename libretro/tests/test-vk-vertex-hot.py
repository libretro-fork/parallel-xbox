#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Vulkan: pages of vertices the game writes every frame are not write
protected at every draw, which made each frame's first write to each fault.
Every write a draw can count on is still seen, pages written once in a while
stay protected, and a page that has gone quiet is protected again."""
from pathlib import Path
import subprocess, sys, tempfile

root = Path(sys.argv[1]).resolve()
cc = sys.argv[2] if len(sys.argv) > 2 else 'cc'
vk = root / 'hw/xbox/nv2a/pgraph/vk'
vertex = (vk / 'vertex.c').read_text()
start = vertex.find('/* Vertices a game writes every frame.')
if start < 0:
    print('FAIL: vertices written every frame fault at every write')
    sys.exit(1)
production = vertex[start:vertex.index(
    '/* For a foreign consumer of the NV2A dirty bit', start)]
if 'memory_region_test_and_clear_dirty(' in (vk / 'draw.c').read_text():
    print('FAIL: a draw protects pages without asking for those it compares')
    sys.exit(1)
header = (vk / 'renderer.h').read_text()
at = header.index('    struct {\n        unsigned long *map; /* pages')
fields = header[at:header.index(';', header.index('vertex_hot_base', at)) + 1]
code = r'''
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <retro_atomic.h>
#define TARGET_PAGE_SIZE 4096
#define PAGES 64
#define DIRTY_MEMORY_NV2A 3
#define NV_PFIFO_CACHE1_DMA_PUT 0
#define g_new0(t, n) ((t *)calloc(n, sizeof(t)))
#define g_malloc0(n) calloc(1, n)
#define g_free free
typedef uint64_t hwaddr;
typedef struct MemoryRegion MemoryRegion;
typedef struct PGRAPHVkState {
    size_t bitmap_size;
''' + fields + r'''
} PGRAPHVkState;
typedef struct { PGRAPHVkState *vk_renderer_state; int frame_time; }
    PGRAPHState;
typedef struct {
    PGRAPHState pgraph;
    struct { retro_atomic_int_t regs[1], guest_kicks; } pfifo;
    uint8_t *vram_ptr;
    MemoryRegion *vram;
} NV2AState;
static unsigned long *bitmap_new(size_t n)
{ return calloc(n / 64 + 1, sizeof(unsigned long)); }
static bool test_bit(size_t i, const unsigned long *m)
{ return m[i / 64] >> (i % 64) & 1; }
static void set_bit(size_t i, unsigned long *m) { m[i / 64] |= 1ul << i % 64; }
static void clear_bit(size_t i, unsigned long *m)
{ m[i / 64] &= ~(1ul << i % 64); }
static size_t find_next_bit(const unsigned long *m, size_t end, size_t i)
{ while (i < end && !test_bit(i, m)) i++; return i; }
/* the dirty bits, and which pages a write faults on */
static bool bits[PAGES], guarded[PAGES];
static unsigned faults;
static void memory_region_set_client_dirty(MemoryRegion *m, hwaddr a,
                                           hwaddr n, unsigned c)
{ (void)m; (void)n; (void)c; bits[a / TARGET_PAGE_SIZE] = true; }
static bool memory_region_test_and_clear_dirty_ranges(MemoryRegion *m,
    hwaddr a, hwaddr n, unsigned c, void (*notify)(void *, hwaddr, hwaddr),
    void *opaque)
{
    size_t p, first = a / TARGET_PAGE_SIZE, end = (a + n) / TARGET_PAGE_SIZE;
    bool any = false;

    (void)m; (void)c;
    for (p = first; p < end; p++) {
        if (bits[p]) {
            size_t run = p;

            for (; p < end && bits[p]; p++) {
                bits[p] = false;
            }
            notify(opaque, (run - first) * TARGET_PAGE_SIZE,
                   (p - run) * TARGET_PAGE_SIZE);
            any = true;
        }
    }
    for (p = first; any && p < end; p++) {
        guarded[p] = true;
    }
    return any;
}
/* PRODUCTION */
static uint8_t ram[PAGES][TARGET_PAGE_SIZE];
static bool written[PAGES];     /* since a draw last asked */
static NV2AState d;
static void guest_write(unsigned p)
{
    ram[p][rand() % TARGET_PAGE_SIZE]++;
    written[p] = true;
    if (guarded[p]) {
        faults++;
        guarded[p] = false;
        bits[p] = true;
    }
}
static void kick(void)
{
    retro_atomic_fetch_add_int(&d.pfifo.regs[0], 64);
    retro_atomic_fetch_add_int(&d.pfifo.guest_kicks, 1);
}
static bool draw(unsigned p, unsigned n, bool again)
{
    bool want = false, got;
    unsigned i;

    for (i = p; i < p + n; i++) {
        want |= written[i];
        written[i] = false;
    }
    got = pgraph_vk_vertex_range_dirty(&d, (hwaddr)p * TARGET_PAGE_SIZE,
                                       (hwaddr)n * TARGET_PAGE_SIZE, again);
    if (want && !got) {
        printf("FAIL: a write to page %u was missed\n", p);
        exit(1);
    }
    return got;
}
int main(void)
{
    static PGRAPHVkState r;
    unsigned f, i, p, reused = 0;

    r.bitmap_size = PAGES;
    d.pgraph.vk_renderer_state = &r;
    d.vram_ptr = ram[0];
    memset(guarded, 1, sizeof(guarded));
    pgraph_vk_vertex_hot_init(&r);
    /* pages 0-15 every frame, 16-31 now and then, in several pieces with
     * draws of windows over all of them in between */
    srand(3);
    for (f = 0; f < 2000; f++, d.pgraph.frame_time++) {
        if (f == 1000) {
            faults = 0;
        }
        for (i = 0; i < 4; i++) {
            for (p = i * 4; p < i * 4 + 4; p++) {
                guest_write(p);
            }
            if (rand() % 40 == 0) {
                guest_write(16 + rand() % 16);
            }
            kick();
            draw(i * 4, 4, false);
            draw(rand() % 24, 1 + rand() % 8, rand() % 8 == 0);
            /* nothing written since: what was copied is good yet */
            reused += !draw(i * 4, 4, false);
        }
        draw(0, 32, false);
    }
    if (reused < 7900) {
        printf("FAIL: unchanged vertices were copied again, %u\n", reused);
        return 1;
    }
    if (faults > 1000 * 4 / 40 * 2) {
        printf("FAIL: %u faults in 1000 frames\n", faults);
        return 1;
    }
    if (find_next_bit(r.vertex_hot.map, PAGES, 16) != PAGES) {
        puts("FAIL: a page written now and then is compared");
        return 1;
    }
    /* the game writes no more: protected again, and the next write seen */
    for (f = 0; f < 60; f++, d.pgraph.frame_time++) {
        kick();
        draw(0, 32, false);
    }
    if (find_next_bit(r.vertex_hot.map, PAGES, 0) != PAGES ||
        r.vertex_hot.nfree != VERTEX_HOT_PAGES) {
        puts("FAIL: quiet pages are compared for good");
        return 1;
    }
    guest_write(3);
    kick();
    draw(0, 8, false);
    pgraph_vk_vertex_hot_finalize(&r);
    puts("PASS: vertices written every frame are compared, not protected");
    return 0;
}
'''
code = code.replace('/* PRODUCTION */', production)
with tempfile.TemporaryDirectory() as work:
    c, exe = Path(work) / 't.c', Path(work) / 't'
    c.write_text(code)
    subprocess.run([cc, '-std=gnu11', '-O1', '-g', '-Wall', '-Werror',
                    '-fsanitize=address,undefined',
                    '-fno-sanitize-recover=all',
                    '-I' + str(root / 'libretro-common/include'), str(c),
                    '-o', str(exe)], check=True)
    sys.exit(subprocess.run([str(exe)]).returncode)
