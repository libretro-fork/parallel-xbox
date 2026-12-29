#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Draws recorded ahead of a flip read their vertices as the guest has them at
the flip, whatever it wrote after a draw and whether the draw reads the mirror
of guest RAM, a snapshot or part of one; and what submissions that have not
run read is left as it was. A page seen written like that the first time may
be read as it was, that once."""
from pathlib import Path
import re, subprocess, sys, tempfile

root = Path(sys.argv[1]).resolve()
cc = sys.argv[2] if len(sys.argv) > 2 else 'cc'
vk = root / 'hw/xbox/nv2a/pgraph/vk'
draw, vertex = (vk / 'draw.c').read_text(), (vk / 'vertex.c').read_text()
header = (vk / 'renderer.h').read_text()


def function(source, name):
    m = re.search(r'^(?:static )?(?:void|bool|int|VertexCowCacheEntry \*)\s*' +
                  name + r'\([^;{]*\)\n\{', source, re.M)
    if not m:
        print(f'FAIL: no {name}')
        sys.exit(1)
    return source[m.start():source.index('\n}\n', m.start()) + 3]


types = re.search(r'typedef struct VertexCowCacheEntry \{.*?\} '
                  r'VertexCowCacheEntry;', header, re.S)[0] + \
    re.search(r'typedef struct VertexCowDispatch \{.*?\} VertexCowDispatch;',
              draw, re.S)[0]
state = header[header.index('    StorageBuffer vertex_arena[2];'):
               header.index('    MemorySyncRequirement vertex_attr_span[')]
ahead_names = ['vertex_ahead_can_use', 'vertex_ahead_copied',
               'vertex_ahead_read', 'pgraph_vk_ahead_latch']
code = r'''
#include <assert.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define ARRAY_SIZE(a) (sizeof(a) / sizeof((a)[0]))
#define MAX(a, b) ((a) > (b) ? (a) : (b))
#define MIN(a, b) ((a) < (b) ? (a) : (b))
#define ROUND_UP(x, a) (((x) + (a) - 1) & ~((uint64_t)(a) - 1))
#define TARGET_PAGE_SIZE 4096u
#define TARGET_PAGE_MASK (~UINT64_C(4095))
#define TARGET_PAGE_ALIGN(x) ROUND_UP(x, TARGET_PAGE_SIZE)
#define NV2A_VERTEXSHADER_ATTRIBUTES 16
#define container_of(p, t, m) ((t *)((char *)(p) - offsetof(t, m)))
#define NV2A_VK_DPRINTF(...) ((void)0)
#define NV2A_VK_DGROUP_BEGIN(...) ((void)0)
#define NV2A_VK_DGROUP_END() ((void)0)
#define nv2a_profile_inc_counter(n) ((void)0)
#define PAGES 64u
#define ARENA (1u << 20)
enum { BUFFER_VERTEX_RAM, VK_FINISH_REASON_NEED_BUFFER_SPACE,
       VK_FINISH_REASON_VERTEX_BUFFER_DIRTY };
typedef uint64_t hwaddr, VkDeviceSize;
#define VERTEX_COW_SHARED 0x8000u
typedef struct { hwaddr addr, size; } MemorySyncRequirement;
typedef struct {
    uint8_t *mapped;
    VkDeviceSize buffer_offset, buffer_size;
} StorageBuffer;
''' + types + r'''
typedef struct {
''' + state + r'''
    MemorySyncRequirement vertex_attr_span[16], vertex_ram_buffer_syncs[16];
    int num_vertex_ram_buffer_syncs;
    int vertex_attribute_to_description_location[16];
    hwaddr vertex_attribute_offsets[16];
    bool vertex_attr_cow[16];
    uint8_t vertex_attr_cow_slot[16];
    VkDeviceSize vertex_attr_cow_offset[16];
    VertexCowCacheEntry vertex_cow_cache[512];
    uint16_t vertex_cow_page[4096];
    unsigned vertex_cow_recent[4], vertex_cow_tail[2], vertex_cow_cache_rr;
    uint32_t vertex_arena_epoch[2], submit_count, settled_submit;
    struct {
        struct { uint64_t nonCoherentAtomSize; } limits;
    } device_props;
    unsigned long vertex_stale_bitmap[2];
    uint32_t vertex_mirror_reader[64];
    size_t bitmap_size;
    bool vertex_ram_coherent;
    MemorySyncRequirement vertex_ram_dirty;
    StorageBuffer storage_buffers[1];
} PGRAPHVkState;
typedef struct { PGRAPHVkState *vk_renderer_state; } PGRAPHState;
typedef struct {
    PGRAPHState pgraph;
    uint8_t *vram_ptr;
    struct { struct { bool on; } ahead; } pfifo;
} NV2AState;
static PGRAPHVkState r;
static uint8_t ram[PAGES * 4096], mirror[PAGES * 4096], arena[2][ARENA];
static NV2AState d = { { &r }, ram, { { false } } };
static bool written[PAGES];
static unsigned seed = 1;
static unsigned rnd(void) { return (seed = seed * 1103515245u + 12345u) >> 8; }
static bool test_bit(size_t n, const unsigned long *p)
{
    return p[n / 64] >> (n % 64) & 1;
}
static void set_bit(size_t n, unsigned long *p) { p[n / 64] |= 1ul << n % 64; }
static void clear_bit(size_t n, unsigned long *p)
{
    p[n / 64] &= ~(1ul << n % 64);
}
static size_t find_next_bit(const unsigned long *p, size_t end, size_t at)
{
    while (at < end && !test_bit(at, p)) {
        at++;
    }
    return MIN(at, end);
}
static void bitmap_set(unsigned long *p, size_t at, size_t n)
{
    for (; n; n--, at++) {
        set_bit(at, p);
    }
}
static void bitmap_clear(unsigned long *p, size_t at, size_t n)
{
    for (; n; n--, at++) {
        clear_bit(at, p);
    }
}
static bool pgraph_vk_vertex_range_dirty(NV2AState *s, hwaddr addr,
                                         hwaddr size, bool again)
{
    bool found = false;
    size_t p;

    (void)again;
    assert(s == &d);
    for (p = addr / 4096; p < (addr + size + 4095) / 4096; p++) {
        found |= written[p];
        written[p] = false;
    }
    return found;
}
static void pgraph_vk_download_surfaces_in_range_if_dirty(PGRAPHState *pg,
                                                          hwaddr a,
                                                          VkDeviceSize n)
{
    (void)pg; (void)a; (void)n;
}
static void poll_completed_draw_submissions(PGRAPHVkState *s) { (void)s; }
static void pgraph_vk_poll_submissions(PGRAPHVkState *s) { (void)s; }
static void pgraph_vk_finish(PGRAPHState *pg, int why)
{
    (void)pg; (void)why;
    assert(!"a wait");
}
static void pgraph_vk_settle_all_slots(PGRAPHState *pg) { (void)pg; }
static void pgraph_vk_vertex_cow_cache_invalidate(PGRAPHVkState *r, hwaddr a,
                                                  VkDeviceSize n);
''' + ''.join(function(vertex, n) for n in [
    'pgraph_vk_vertex_mirror_read', 'pgraph_vk_vertex_mirror_busy',
    'pgraph_vk_update_vertex_ram_buffer',
    'pgraph_vk_vertex_cow_cache_invalidate']) + \
    ''.join(function(draw, n) for n in [
        'compare_memory_sync_requirement_by_addr', 'vertex_cow_remember',
        'vertex_cow_contains', 'vertex_cow_lookup', 'vertex_cow_cover',
        'vertex_cow_store', 'vertex_cow_reaches',
        'vertex_cow_extendable'] + ahead_names + [
        'vertex_arena_free', 'vertex_cow_snapshot',
        'vertex_cow_bind_attributes', 'merge_vertex_sync_ranges',
        'sync_vertex_ram_buffer']) + r'''
/* what a draw reads, and what it has to find there */
static struct Read {
    const uint8_t *at;
    hwaddr addr;
    unsigned size;
    uint32_t serial;
    uint8_t want[12288];
} reads[4096];
static unsigned n_reads, copied_draws, mirror_draws;

static void draw(void)
{
    struct Read *q = &reads[n_reads++];
    hwaddr addr = rnd() % ((PAGES - 4) * 4096 / 16) * 16;
    unsigned size = 16 + rnd() % (rnd() % 3 ? 2000 : 12000);

    assert(n_reads <= ARRAY_SIZE(reads));
    memset(r.vertex_attr_cow, 0, sizeof(r.vertex_attr_cow));
    r.vertex_attr_span[0].addr = addr;
    r.vertex_attr_span[0].size = size;
    /* the array may begin well before what is read of it */
    r.vertex_attribute_offsets[0] = addr - (rnd() & 1 ? 0 :
                                            rnd() % (addr / 16 + 1) * 16);
    r.vertex_ram_buffer_syncs[0] = r.vertex_attr_span[0];
    r.num_vertex_ram_buffer_syncs = 1;
    sync_vertex_ram_buffer(&d.pgraph);
    r.vertex_arena_pending = 0;
    if (r.vertex_attr_cow[0]) {
        unsigned slot = r.vertex_attr_cow_slot[0];

        assert(r.vertex_attr_cow_offset[0] < ARENA);
        q->at = arena[slot] + r.vertex_attr_cow_offset[0] +
                (addr - r.vertex_attribute_offsets[0]);
        copied_draws++;
        r.vertex_arena_used = true;
        r.vertex_arena_reader[slot] = r.submit_count + 1;
    } else {
        q->at = mirror + addr;
        mirror_draws++;
    }
    q->addr = addr;
    q->size = size;
    q->serial = r.submit_count + 1;
    memcpy(q->want, ram + addr, size);
    assert(!memcmp(q->at, q->want, size));
}

static void guest_writes(unsigned hot)
{
    /* mostly the same places */
    hwaddr at = (rnd() % 8 ? rnd() % hot : rnd() % PAGES) * 4096 +
                rnd() % 4096;

    ram[at]++;
    written[at / 4096] = true;
}

static void submit(void)
{
    r.submit_count++;
    r.vertex_arena_used = false;
}

/* the GPU has run all but the last two submissions */
static void retire(void)
{
    unsigned i, kept = 0;

    r.settled_submit = r.submit_count < 2 ? 0 : r.submit_count - 2;
    for (i = 0; i < n_reads; i++) {
        if (memcmp(reads[i].at, reads[i].want, reads[i].size)) {
            printf("FAIL: a submission reads what was written after it\n");
            exit(1);
        }
        if (reads[i].serial > r.settled_submit) {
            if (kept != i) {
                reads[kept] = reads[i];
            }
            kept++;
        }
    }
    n_reads = kept;
}

int main(void)
{
    static unsigned long maps[4][2];
    unsigned frame, i, n, first = 0, checked = 0;

    for (i = 0; i < 2; i++) {
        r.vertex_arena[i].mapped = arena[i];
        r.vertex_arena[i].buffer_size = ARENA;
        r.vertex_arena_coherent[i] = i;
        r.vertex_arena_dirty_start[i] = UINT64_MAX;
    }
    for (i = 0; i < 16; i++) {
        r.vertex_attribute_to_description_location[i] = i ? -1 : 0;
    }
    r.storage_buffers[0].mapped = mirror;
    r.device_props.limits.nonCoherentAtomSize = 64;
    r.bitmap_size = PAGES;
    r.ahead.read = maps[0];
    r.ahead.changed = maps[1];
    r.ahead.mirror = maps[2];
    r.ahead.late = maps[3];
    r.ahead.lo = PAGES;
    r.ahead.serial = 1;
    for (i = 0; i < sizeof(ram); i++) {
        ram[i] = (uint8_t)rnd();
    }
    memcpy(mirror, ram, sizeof(ram));
    for (frame = 0; frame < 3000; frame++) {
        static unsigned long late[2];
        unsigned from;

        for (n = rnd() % 5; n; n--) {
            draw(); /* before the flip */
            guest_writes(12);
        }
        submit();
        retire();
        memcpy(late, r.ahead.late, sizeof(late));
        d.pfifo.ahead.on = true;
        from = n_reads;
        for (n = rnd() % 24; n; n--) {
            draw();
            for (i = rnd() % 4; i; i--) {
                guest_writes(12);
            }
        }
        pgraph_vk_ahead_latch(&d);
        d.pfifo.ahead.on = false;
        for (i = from; i < n_reads; i++) {
            struct Read *q = &reads[i];
            bool known = true;
            hwaddr p;

            for (p = q->addr / 4096; p <= (q->addr + q->size - 1) / 4096;
                 p++) {
                known &= !test_bit(p, r.ahead.late) || test_bit(p, late);
            }
            if (memcmp(q->at, ram + q->addr, q->size)) {
                if (known) {
                    printf("FAIL: frame %u: a draw reads what was there when "
                           "it was recorded\n", frame);
                    return 1;
                }
                first++;
                memcpy(q->want, q->at, q->size);
            } else {
                memcpy(q->want, ram + q->addr, q->size);
                checked++;
            }
        }
        if (r.ahead.n || r.ahead.lo < r.ahead.hi || maps[0][0] ||
            maps[1][0] || maps[2][0]) {
            puts("FAIL: something is left for the next flip");
            return 1;
        }
        /* now and then everything has run (teardown_after_settle) */
        if (rnd() % 16 == 0) {
            submit();
            retire();
            r.settled_submit = r.submit_count;
            n_reads = 0;
        }
    }
    if (checked < 20000 || first > PAGES * 8) {
        printf("FAIL: %u draws right, %u read a page the first time\n",
               checked, first);
        return 1;
    }
    printf("PASS: %u draws ahead read what was there at the flip\n", checked);
    /* Vertices written once while a submission read them, and drawn in every
     * frame after: a snapshot until that has run, and then the mirror again,
     * with the GPU always two submissions behind. */
    for (n = 0; n < PAGES - 4; n++) {
        for (frame = 0; frame < 12; frame++) {
            if (frame == 1) {
                ram[n * 4096 + 5]++;
                written[n] = true;
            }
            r.vertex_attr_cow[0] = false;
            r.vertex_attr_span[0].addr = n * 4096;
            r.vertex_attr_span[0].size = 4096;
            r.vertex_attribute_offsets[0] = n * 4096;
            r.vertex_ram_buffer_syncs[0] = r.vertex_attr_span[0];
            r.num_vertex_ram_buffer_syncs = 1;
            sync_vertex_ram_buffer(&d.pgraph);
            r.vertex_arena_pending = 0;
            if (frame == 1 && !r.vertex_attr_cow[0]) {
                puts("FAIL: vertices overwritten under a submission");
                return 1;
            }
            if (frame > 6 && r.vertex_attr_cow[0]) {
                puts("FAIL: vertices written once are copied for good");
                return 1;
            }
            submit();
            retire();
        }
    }
    puts("PASS: vertices written once are read in place again");
    return 0;
}
'''
with tempfile.TemporaryDirectory() as work:
    c, exe = Path(work) / 't.c', Path(work) / 't'

    def run(text):
        c.write_text(text)
        subprocess.run([cc, '-std=gnu11', '-O1', '-g', '-Wall', '-Werror',
                        '-Wno-unused-variable', '-Wno-unused-function',
                        '-fsanitize=address,undefined',
                        '-fno-sanitize-recover=all', str(c), '-o', str(exe)],
                       check=True)
        return subprocess.run([str(exe)], capture_output=True, text=True)

    result = run(code)
    print(result.stdout + result.stderr, end='')
    if result.returncode:
        sys.exit(1)
    for name, old, new in (
            ('a draw with a snapshot marks the mirror read',
             'if (!dispatch[i].cow) {', 'if (true) {'),
            ('the mirror written under a submission',
             'return ahead != 0;', 'return false;')):
        assert code.count(old) == 1, name
        if not run(code.replace(old, new)).returncode:
            print('FAIL: passes with', name)
            sys.exit(1)
        print('Negative control rejected:', name)
