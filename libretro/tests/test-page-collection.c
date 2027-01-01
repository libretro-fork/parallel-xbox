/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * The production page collection (accel/tcg/tb-maint.c) against a
 * reference: the pages of a range and of every TB on them, collected and
 * locked in ascending order with contended trylocks, then unlocked.
 * test-page-collection.py puts the production code in place of
 * PRODUCTION.
 */
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define TARGET_PAGE_BITS 12
#define TARGET_PAGE_MASK (~UINT64_C(4095))
#define MIN(a, b) ((a) < (b) ? (a) : (b))
#define NPAGES 96
#define NTBS 160
#define g_assert(x) assert(x)
#define g_new(t, n) ((t *)malloc(sizeof(t) * (n)))
#define g_renew(t, p, n) ((t *)realloc((p), sizeof(t) * (n)))
#define g_free(p) free(p)
#define assert_page_locked(pd) assert((pd)->lock == 1)

typedef uint64_t tb_page_addr_t;
typedef uint64_t ram_addr_t;
typedef struct { int unused; } CPUState;
typedef struct PageDesc {
    int lock;
    uintptr_t first_tb;
} PageDesc;
typedef struct TranslationBlock {
    tb_page_addr_t page_addr[2];
    uintptr_t page_next[2];
} TranslationBlock;

static PageDesc pds[NPAGES];
static bool present[NPAGES];
static TranslationBlock tbs[NTBS];
static unsigned busy_left, busy_hits, allocs;
static unsigned finds;
static uint64_t seed = 42;

static uint64_t rnd(void)
{
    seed ^= seed << 13;
    seed ^= seed >> 7;
    seed ^= seed << 17;
    return seed;
}

static PageDesc *page_find(tb_page_addr_t index)
{
    finds++;
    return index < NPAGES && present[index] ? &pds[index] : NULL;
}
static void page_lock(PageDesc *pd)
{
    assert(pd->lock == 0);
    pd->lock = 1;
}
/* false on success; busy now and then, as another thread's lock would be */
static bool page_trylock(PageDesc *pd)
{
    assert(pd->lock == 0);
    if (busy_left && rnd() % 3 == 0) {
        busy_left--;
        busy_hits++;
        return true;
    }
    pd->lock = 1;
    return false;
}
static void page_unlock(PageDesc *pd)
{
    assert(pd->lock == 1);
    pd->lock = 0;
}
static void assert_no_pages_locked(void)
{
    for (unsigned i = 0; i < NPAGES; i++) {
        assert(pds[i].lock == 0);
    }
}
static tb_page_addr_t tb_page_addr0(const TranslationBlock *tb)
{
    return tb->page_addr[0];
}
static tb_page_addr_t tb_page_addr1(const TranslationBlock *tb)
{
    return tb->page_addr[1];
}

static unsigned moves;
static void *tracked_move(void *dest, const void *src, size_t size)
{
    assert(size != 0);
    moves++;
    return memmove(dest, src, size);
}
#define memmove tracked_move
/* PRODUCTION */

/* (test-tb-code-map.py is its) */
static bool page_store_is_data(PageDesc *p, tb_page_addr_t start,
                               tb_page_addr_t last, uintptr_t ra)
{
    assert(p && start <= last);
    return false;
}

static bool range_want[NPAGES];
static tb_page_addr_t range_next, range_last;
static unsigned range_calls, range_finds;
static uintptr_t expected_ra;
static bool fast_range;
static tb_page_addr_t fast_start;
static void tb_invalidate_phys_page_range__locked(CPUState *cpu,
    struct page_collection *pages, PageDesc *pd,
    tb_page_addr_t first, tb_page_addr_t last, uintptr_t ra)
{
    assert(cpu && pages && ra == expected_ra);
    if (!range_calls) range_finds = finds;
    assert(finds == range_finds); /* no descriptor lookups during invalidation */
    while (range_next < NPAGES && !present[range_next]) range_next++;
    assert(pd == &pds[range_next] && pd->lock);
    assert(first == (fast_range ? fast_start : range_next << TARGET_PAGE_BITS));
    assert(last == MIN(first | 4095, range_last));
    for (unsigned i = 0; i < NPAGES; i++) assert(pds[i].lock == (int)range_want[i]);
    range_next++;
    range_calls++;
}
/* RANGE */

/* pages and TBs at random: a TB on one page or two, its pages present */
static void build(void)
{
    memset(pds, 0, sizeof(pds));
    memset(tbs, 0, sizeof(tbs));
    for (unsigned i = 0; i < NPAGES; i++) {
        present[i] = rnd() % 4 != 0;
    }
    unsigned ntbs = rnd() % NTBS;
    for (unsigned t = 0; t < ntbs; t++) {
        TranslationBlock *tb = &tbs[t];
        unsigned p0 = rnd() % NPAGES, p1;

        present[p0] = true;
        tb->page_addr[0] = (tb_page_addr_t)p0 << TARGET_PAGE_BITS;
        tb->page_addr[1] = -1;
        if (rnd() % 3 == 0) {
            /* the second page: the next one, or (rarely) a far one */
            p1 = rnd() % 4 ? (p0 + 1) % NPAGES : rnd() % NPAGES;
            if (p1 != p0) {
                present[p1] = true;
                tb->page_addr[1] = (tb_page_addr_t)p1 << TARGET_PAGE_BITS;
            }
        }
        for (unsigned n = 0; n < 2; n++) {
            if (tb->page_addr[n] == (tb_page_addr_t)-1) {
                continue;
            }
            PageDesc *pd = &pds[tb->page_addr[n] >> TARGET_PAGE_BITS];
            tb->page_next[n] = pd->first_tb;
            pd->first_tb = (uintptr_t)tb | n;
        }
    }
}

static void check(tb_page_addr_t first, tb_page_addr_t last)
{
    bool want[NPAGES] = { 0 };
    unsigned nwant = 0;

    for (tb_page_addr_t i = first; i <= last; i++) {
        PageDesc *pd = page_find(i);
        TranslationBlock *tb;
        uintptr_t n;

        if (!pd) {
            continue;
        }
        want[i] = true;
        PAGE_FOR_EACH_TB(unused, unused, pd, tb, n) {
            want[tb->page_addr[0] >> TARGET_PAGE_BITS] = true;
            if (tb->page_addr[1] != (tb_page_addr_t)-1) {
                want[tb->page_addr[1] >> TARGET_PAGE_BITS] = true;
            }
        }
    }
    for (unsigned i = 0; i < NPAGES; i++) {
        nwant += want[i];
    }

    struct page_collection set;
    busy_left = rnd() % 8;
    page_collection_lock(&set, first << TARGET_PAGE_BITS,
                         (last << TARGET_PAGE_BITS) | (rnd() & 4095), NULL);
    assert(set.n == nwant);
    assert(set.n <= set.cap);
    assert((set.entries == set.inl) == (set.cap == PAGE_COLLECTION_INLINE));
    allocs += set.entries != set.inl;
    for (unsigned k = 0; k < set.n; k++) {
        assert(set.entries[k].locked);
        assert(set.entries[k].pd == &pds[set.entries[k].index]);
        assert(k == 0 || set.entries[k - 1].index < set.entries[k].index);
        assert(want[set.entries[k].index]);
    }
    for (unsigned i = 0; i < NPAGES; i++) {
        assert(pds[i].lock == (int)want[i]);
    }
    page_collection_unlock(&set);
    assert_no_pages_locked();

    CPUState cpu = {0};
    memcpy(range_want, want, sizeof(want));
    range_next = first;
    range_last = (last << TARGET_PAGE_BITS) | 127;
    range_calls = 0;
    busy_left = 0;
    tb_invalidate_phys_range(&cpu, (first << TARGET_PAGE_BITS) | 63, range_last);
    unsigned expected_calls = 0;
    for (tb_page_addr_t i = first; i <= last; i++) expected_calls += present[i];
    assert(range_calls == expected_calls);
    if (range_calls) assert(finds == range_finds);
    assert_no_pages_locked();
}

int main(void)
{
    unsigned cases = 0;

    /* Ascending range pages and repeated tail references never shift data.
     * Descending inserts still move entries and retain sorted lock order. */
    memset(present, 1, sizeof(present));
    for (unsigned reverse = 0; reverse < 2; reverse++) {
        struct page_collection set = {0};
        set.entries = set.inl;
        set.cap = PAGE_COLLECTION_INLINE;
        moves = 0;
        for (unsigned i = 0; i < NPAGES; i++) {
            unsigned page = reverse ? NPAGES - i - 1 : i;
            assert(!page_trylock_add(&set, (tb_page_addr_t)page << TARGET_PAGE_BITS, NULL));
            unsigned before = moves;
            assert(!page_trylock_add(&set, (tb_page_addr_t)page << TARGET_PAGE_BITS, NULL));
            assert(moves == before && set.n == i + 1);
            for (unsigned k = 1; k < set.n; k++) assert(set.entries[k - 1].index < set.entries[k].index);
        }
        assert(moves == (reverse ? NPAGES - 1 : 0));
        assert(!page_trylock_add(&set, (tb_page_addr_t)NPAGES << TARGET_PAGE_BITS, NULL));
        assert(set.n == NPAGES);
        page_collection_unlock(&set);
        assert_no_pages_locked();
    }

    /* Keep physical page identity separate from the first instruction's
     * offset. One-page TBs need only the range scan's descriptor lookup;
     * a different second page still has to be found and locked. */
    for (unsigned second = 0; second < 3; second++) {
        struct page_collection set;
        memset(pds, 0, sizeof(pds));
        memset(tbs, 0, sizeof(tbs));
        tbs[0].page_addr[0] = (2 << TARGET_PAGE_BITS) | 63;
        tbs[0].page_addr[1] = second == 0 ? (tb_page_addr_t)-1 :
                            (tb_page_addr_t)(second == 1 ? 2 : 3) << TARGET_PAGE_BITS;
        pds[2].first_tb = (uintptr_t)&tbs[0];
        finds = 0;
        page_collection_lock(&set, 2 << TARGET_PAGE_BITS, (3 << TARGET_PAGE_BITS) - 1, NULL);
        assert(finds == (second == 2 ? 2 : 1));
        assert(set.n == (second == 2 ? 2 : 1));
        assert(pds[2].lock && (pds[3].lock == (second == 2)));
        page_collection_unlock(&set);
        assert_no_pages_locked();

        CPUState cpu = {0};
        memset(range_want, 0, sizeof(range_want));
        range_want[2] = true;
        range_want[3] = second == 2;
        fast_range = true;
        expected_ra = 0x12345678;
        for (unsigned size = 1; size <= 8; size *= 2)
        for (unsigned offset = 0; offset < 4096; offset += size) {
            fast_start = (2 << TARGET_PAGE_BITS) + offset;
            range_next = 2; range_last = fast_start + size - 1;
            finds = range_calls = 0;
            tb_invalidate_phys_range_fast(&cpu, fast_start, size, expected_ra);
            assert(finds == (second == 2 ? 2 : 1) && range_calls == 1);
            assert_no_pages_locked();
        }
        fast_range = false;
        expected_ra = 0;
    }

    finds = range_calls = 0;
    present[2] = false;
    tb_invalidate_phys_range_fast(NULL, 2 << TARGET_PAGE_BITS, 8, 0);
    assert(finds == 1 && !range_calls);
    assert_no_pages_locked();

    for (unsigned trial = 0; trial < 20000; trial++) {
        build();
        for (unsigned r = 0; r < 8; r++) {
            tb_page_addr_t first = rnd() % NPAGES, last;

            /* one page (a code write), a few, or a large DMA range */
            last = r < 4 ? first
                 : r < 6 ? first + rnd() % 4
                 : first + rnd() % (NPAGES - first);
            if (last >= NPAGES) {
                last = NPAGES - 1;
            }
            check(first, last);
            cases++;
        }
    }
    assert(busy_hits > 1000 && allocs > 1000);
    printf("page collection: %u cases, %u busy retries, %u grown arrays\n",
           cases, busy_hits, allocs);
    return 0;
}
