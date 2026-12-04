/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <limits.h>
#include <pthread.h>
#include <sched.h>
#include <retro_atomic.h>
#include "qemu/barrier.h"
#undef assert
#define assert(x)                                                            \
    do {                                                                     \
        if (!(x)) {                                                          \
            fprintf(stderr, "FAIL stream-dirty line%d: %s\n", __LINE__, #x); \
            _Exit(1);                                                        \
        }                                                                    \
    } while (0)
#define likely(x) (x)
#define unlikely(x) (x)
#define MIN(a, b) ((a) < (b) ? (a) : (b))
typedef uint64_t ram_addr_t;
typedef uint64_t hwaddr;
#define TARGET_PAGE_BITS 12
#define TARGET_PAGE_SIZE UINT64_C(4096)
#define TARGET_PAGE_ALIGN(x) (((x) + 4095) & ~UINT64_C(4095))
/* CLIENTS */
#ifndef REAL_BLOCK_SIZE
#undef DIRTY_MEMORY_BLOCK_SIZE
#define DIRTY_MEMORY_BLOCK_SIZE 128u
#endif
/* CLIENT MASKS */
/* BITMAP ACCESS */
/* BITMAP MASKS */
#define WORDS (DIRTY_MEMORY_BLOCK_SIZE / BITS_PER_LONG)
typedef struct {
    unsigned long *blocks[3];
} DirtyMemoryBlocks;
static unsigned long data[2][DIRTY_MEMORY_NUM][3][WORDS];
static DirtyMemoryBlocks owners[2][DIRTY_MEMORY_NUM];
static struct {
    retro_atomic_ptr_t dirty_memory[DIRTY_MEMORY_NUM];
} ram_list;
static unsigned guard, enters, leaves, acquires, reads, rmws, fences, fallbacks,
    notifications;
static unsigned seen_clients, expected_mask;
static bool tracing, xen, publish_on_read, retire_pending;
static unsigned retirements;
static void install(unsigned bank);
static unsigned page_count;
static void enter(void)
{
    assert(!guard);
    guard = 1;
    if (tracing)
        enters++;
}
static void leave(void)
{
    assert(guard);
    guard = 0;
    if (retire_pending) {
        for (unsigned c = 0; c < DIRTY_MEMORY_NUM; c++)
            for (unsigned b = 0; b < 3; b++)
                owners[0][c].blocks[b] = NULL;
        retire_pending = false;
        retirements++;
    }
    if (tracing)
        leaves++;
}
#define WITH_RCU_READ_LOCK_GUARD() \
    for (unsigned once = (enter(), 1); once; once = 0, leave())
#define WITHOUT_OWNER() for (unsigned once = 1; once; once = 0)
static void full_fence(void)
{
    if (tracing)
        fences++;
    retro_atomic_thread_fence_seq_cst();
}
static void *load_owner(retro_atomic_ptr_t *address)
{
    if (tracing) {
        assert(guard);
        ptrdiff_t client = address - ram_list.dirty_memory;
        assert(client >= 0 && client < DIRTY_MEMORY_NUM &&
               (expected_mask & (1u << client)));
        assert(!(seen_clients & (1u << client)));
        seen_clients |= 1u << client;
        acquires++;
    }
    return retro_atomic_load_acquire_ptr(address);
}
static unsigned long read_word(const unsigned long *word)
{
    if (tracing) {
        assert(guard && fences);
        reads++;
    }
    unsigned long value = bitmap_word_read(word);
    if (publish_on_read) {
        assert(guard);
        publish_on_read = false;
        install(1);
        retire_pending = true;
    }
    return value;
}
static unsigned long or_word(unsigned long *word, unsigned long bits)
{
    if (tracing) {
        assert(guard);
        rmws++;
    }
    return bitmap_word_fetch_or(word, bits);
}
#undef retro_atomic_thread_fence_seq_cst
#define retro_atomic_thread_fence_seq_cst() full_fence()
#undef retro_atomic_load_acquire_ptr
#define retro_atomic_load_acquire_ptr(p) load_owner(p)
#undef bitmap_word_read
#undef bitmap_word_fetch_or
#define bitmap_word_read(p) read_word(p)
#define bitmap_word_fetch_or(p, v) or_word(p, v)
static bool xen_enabled(void)
{
    return xen;
}
static void xen_hvm_modified_memory(ram_addr_t start, ram_addr_t length)
{
    (void)start;
    (void)length;
    assert(!guard);
    if (tracing)
        notifications++;
}
/* BITMAP FUNCTIONS */
/* BASELINE */
static void physical_memory_set_dirty_range(ram_addr_t start, ram_addr_t length,
                                            uint8_t mask)
{
    if (tracing)
        fallbacks++;
    physical_memory_set_dirty_range_impl(start, length, mask);
}
/* STREAM */
typedef struct MemoryRegion {
    struct MemoryRegion *alias;
    hwaddr alias_offset, base;
    uint8_t mask;
    void *ram_block;
} MemoryRegion;
static unsigned mask_queries;
static ram_addr_t memory_region_get_ram_addr(MemoryRegion *mr)
{
    assert(mr->ram_block);
    return mr->base;
}
static uint8_t memory_region_get_dirty_log_mask(MemoryRegion *mr)
{
    assert(mr->ram_block);
    if (tracing)
        mask_queries++;
    return mr->mask;
}
/* WRAPPERS */
static void install(unsigned bank)
{
    for (unsigned c = 0; c < DIRTY_MEMORY_NUM; c++) {
        for (unsigned b = 0; b < 3; b++)
            owners[bank][c].blocks[b] = data[bank][c][b];
        retro_atomic_store_release_ptr(&ram_list.dirty_memory[c],
                                       &owners[bank][c]);
    }
}
static void reset_trace(unsigned mask)
{
    guard = enters = leaves = acquires = reads = rmws = fences = fallbacks =
        notifications = mask_queries = seen_clients = 0;
    expected_mask = mask & DIRTY_CLIENTS_ALL;
}
static void compare_case(hwaddr start, hwaddr length, unsigned mask,
                         unsigned pattern, bool use_wrapper, bool alias)
{
    const unsigned char values[] = { 0, 255, 170, 85 };
    memset(data, values[pattern], sizeof(data));
    MemoryRegion region = { .base = 0,
                            .mask = (uint8_t)mask,
                            .ram_block = &region };
    MemoryRegion a1 = { .alias = &region,
                        .alias_offset = 3 * TARGET_PAGE_SIZE };
    MemoryRegion a2 = { .alias = &a1, .alias_offset = 2 * TARGET_PAGE_SIZE };
    hwaddr address = start;
    if (use_wrapper) {
        region.base = TARGET_PAGE_SIZE;
        assert(start >= region.base);
        address = start - region.base;
        if (alias)
            address += a1.alias_offset + a2.alias_offset;
    }
    tracing = false;
    install(1);
    if (use_wrapper)
        memory_region_set_dirty(alias ? &a2 : &region, address, length);
    else
        physical_memory_set_dirty_range_impl(start, length, (uint8_t)mask);
    install(0);
    reset_trace(mask);
    tracing = true;
    if (use_wrapper)
        memory_region_set_stream_dirty(alias ? &a2 : &region, address, length);
    else
        physical_memory_set_stream_dirty(start, length, (uint8_t)mask);
    tracing = false;
    assert(!guard && enters == leaves);
    assert(!memcmp(data[0], data[1], sizeof(data[0])));
    unsigned selected = __builtin_popcount(mask & DIRTY_CLIENTS_ALL);
    bool fast = !alias && selected >= 2 && length &&
                length <= TARGET_PAGE_SIZE - (start & (TARGET_PAGE_SIZE - 1));
    assert(fallbacks == (unsigned)!fast);
    assert(notifications == (unsigned)xen);
    assert(enters == (unsigned)(expected_mask || xen));
    assert(acquires == selected && seen_clients == expected_mask);
    if (!expected_mask)
        assert(fences == 0);
    if (use_wrapper)
        assert(mask_queries == 1);
    if (fast) {
        assert(reads == selected && fences >= 1);
        if (pattern == 1)
            assert(fences == 1 && rmws == 0);
    } else
        assert(reads == 0);
    /* Independent page oracle includes the old zero-length/unaligned rule. */
    hwaddr first = start >> TARGET_PAGE_BITS,
           end = TARGET_PAGE_ALIGN(start + length) >> TARGET_PAGE_BITS;
    for (unsigned c = 0; c < DIRTY_MEMORY_NUM; c++)
        for (hwaddr page = first; page < end; page++) {
            unsigned long word =
                data[0][c][page / DIRTY_MEMORY_BLOCK_SIZE]
                    [(page % DIRTY_MEMORY_BLOCK_SIZE) / BITS_PER_LONG];
            if (mask & (1u << c))
                assert(word & (1UL << (page % BITS_PER_LONG)));
        }
    page_count++;
}
static retro_atomic_int_t phase, writer_done, reader_done, payload, observed;
static unsigned trials;
/* Three threads wait on each other here. With fewer cores than that free,
 * a waiter that only spins holds its core for a whole time slice while the
 * thread it waits for cannot run: 20,000 trials then take minutes. After a
 * short spin (the case with the cores free) the waiter gives its core up. */
static void litmus_wait(void)
{
    static __thread unsigned spins;
    if (++spins & 63) return;
    sched_yield();
}
static void *writer(void *unused)
{
    (void)unused;
    for (unsigned i = 1; i <= trials; i++) {
        while (retro_atomic_load_acquire_int(&phase) != (int)i) {
            litmus_wait();
        }
        retro_atomic_store_relaxed_int(&payload, 1);
        physical_memory_set_stream_dirty(0, 1, 3);
        retro_atomic_store_release_int(&writer_done, (int)i);
    }
    return NULL;
}
static void *reader(void *unused)
{
    (void)unused;
    for (unsigned i = 1; i <= trials; i++) {
        while (retro_atomic_load_acquire_int(&phase) != (int)i) {
            litmus_wait();
        }
        bitmap_test_and_clear_atomic(data[0][0][0], 0, 1);
        retro_atomic_store_relaxed_int(&observed,
                                       retro_atomic_load_relaxed_int(&payload));
        retro_atomic_store_release_int(&reader_done, (int)i);
    }
    return NULL;
}
static void litmus(unsigned count)
{
    pthread_t w, r;
    tracing = false;
    xen = false;
    trials = count;
    install(0);
    assert(!pthread_create(&w, NULL, writer, NULL) &&
           !pthread_create(&r, NULL, reader, NULL));
    unsigned stale = 0;
    for (unsigned i = 1; i <= count; i++) {
        retro_atomic_store_relaxed_int(&payload, 0);
        bitmap_word_set(data[0][0][0], 1);
        bitmap_word_set(data[0][1][0], 1);
        retro_atomic_store_release_int(&phase, (int)i);
        while (retro_atomic_load_acquire_int(&writer_done) != (int)i ||
               retro_atomic_load_acquire_int(&reader_done) != (int)i) {
            litmus_wait();
        }
        stale += retro_atomic_load_relaxed_int(&observed) == 0 &&
                 !(bitmap_word_read(data[0][0][0]) & 1);
    }
    assert(!pthread_join(w, NULL) && !pthread_join(r, NULL));
    printf("Actual-source concurrent clear/read: trials=%u "
           "stale-payload+clean-bit=%u\n",
           count, stale);
    assert(!stale);
}
int main(int argc, char **argv)
{
    if (argc > 1) {
        litmus((unsigned)strtoul(argv[1], NULL, 10));
        return 0;
    }
    const hwaddr starts[] = { 0,
                              1,
                              4095,
                              4096,
                              31 * 4096,
                              32 * 4096 + 1,
                              63 * 4096 + 4095,
                              64 * 4096,
                              (DIRTY_MEMORY_BLOCK_SIZE - 1) * 4096ull + 4095,
                              DIRTY_MEMORY_BLOCK_SIZE * 4096ull,
                              (2 * DIRTY_MEMORY_BLOCK_SIZE - 1) * 4096ull };
    const hwaddr lengths[] = { 0, 1, 2, 4, 4096, 4097 };
    for (unsigned z = 0; z < 2; z++)
        for (unsigned pattern = 0; pattern < 4; pattern++)
            for (unsigned m = 0; m < 256; m++)
                for (unsigned i = 0; i < sizeof(starts) / sizeof(*starts); i++)
                    for (unsigned n = 0; n < sizeof(lengths) / sizeof(*lengths);
                         n++) {
#ifdef REAL_BLOCK_SIZE
                        if (m != 0 && m != 1 && m != 3 && m != 63 && m != 128 &&
                            m != 255)
                            continue;
                        if (pattern > 1 || i > 2 || n > 2)
                            continue;
#endif
                        xen = z;
                        compare_case(starts[i], lengths[n], m, pattern, false,
                                     false);
                    }
    for (unsigned m = 0; m < 256; m++)
        for (unsigned a = 0; a < 2; a++)
#ifdef REAL_BLOCK_SIZE
            if (m == 0 || m == 1 || m == 3 || m == 63 || m == 128 || m == 255)
#endif
                compare_case((DIRTY_MEMORY_BLOCK_SIZE + 3) * 4096ull + 4095, 2,
                             m, 0, true, a);
    for (unsigned m = 0; m < 64; m++)
#ifdef REAL_BLOCK_SIZE
        if (m == 0 || m == 1 || m == 3 || m == 63)
#endif
            compare_case(64 * 4096ull, 4, m, 1, true, false);
    /* Publication may replace metadata during a lend. The captured owner
     * remains live through its final bitmap RMW, then is poisoned on exit. */
    memset(data, 0, sizeof(data));
    install(0);
    reset_trace(3);
    publish_on_read = tracing = true;
    physical_memory_set_stream_dirty(4096, 4, 3);
    tracing = false;
    assert(retirements == 1 && !retire_pending && !guard);
    assert((data[0][0][0][0] & 2) && !(data[0][1][0][0] & 2));
    assert(!(data[1][0][0][0] & 2) && (data[1][1][0][0] & 2));
    physical_memory_set_stream_dirty(4096, 4, 3);
    assert((data[1][0][0][0] & 2) && (data[1][1][0][0] & 2));
    /* A fresh metadata publication is observed by the next short lend. */
    memset(data, 0, sizeof(data));
    install(0);
    physical_memory_set_stream_dirty(4096, 4, 63);
    install(1);
    for (unsigned c = 0; c < DIRTY_MEMORY_NUM; c++)
        for (unsigned b = 0; b < 3; b++)
            owners[0][c].blocks[b] = NULL;
    physical_memory_set_stream_dirty(4096, 4, 63);
    for (unsigned c = 0; c < DIRTY_MEMORY_NUM; c++)
        assert(data[1][c][0][0] & 2);
    printf("Stream dirty: %u exact differential/page-oracle cases; %zu-bit "
           "words; block=%llu; owner/mask/alias/Xen/fence PASS\n",
           page_count, sizeof(unsigned long) * CHAR_BIT,
           (unsigned long long)DIRTY_MEMORY_BLOCK_SIZE);
    return 0;
}
