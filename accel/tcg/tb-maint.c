/*
 * Translation Block Maintenance
 *
 *  Copyright (c) 2003 Fabrice Bellard
 *
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation; either
 * version 2.1 of the License, or (at your option) any later version.
 *
 * This library is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Lesser General Public License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public
 * License along with this library; if not, see <http://www.gnu.org/licenses/>.
 */

#include "qemu/osdep.h"
#include "qemu/interval-tree.h"
#include "exec/cputlb.h"
#include "exec/log.h"
#include "exec/page-protection.h"
#include "exec/mmap-lock.h"
#include "exec/tb-flush.h"
#include "exec/target_page.h"
#include "accel/tcg/cpu-ops.h"
#include "tb-internal.h"
#include "system/tcg.h"
#include "tcg/tcg.h"
#include "tb-hash.h"
#include "tb-context.h"
#include "tb-internal.h"
#include "xd-glue.h"
#include "internal-common.h"
#include "qemu/cpu-boost.h"
#include "system/runstate.h"
#include "qemu/error-report.h"
#include "trace.h"

/* List iterators for lists of tagged pointers in TranslationBlock. */
#define TB_FOR_EACH_TAGGED(head, tb, n, field)                          \
    for (n = (head) & 1, tb = (TranslationBlock *)((head) & ~1);        \
         tb; tb = (TranslationBlock *)tb->field[n], n = (uintptr_t)tb & 1, \
             tb = (TranslationBlock *)((uintptr_t)tb & ~1))

#define TB_FOR_EACH_JMP(head_tb, tb, n)                                 \
    TB_FOR_EACH_TAGGED((head_tb)->jmp_list_head, tb, n, jmp_list_next)

static bool tb_cmp(const void *ap, const void *bp)
{
    const TranslationBlock *a = ap;
    const TranslationBlock *b = bp;

    return ((tb_cflags(a) & CF_PCREL || a->pc == b->pc) &&
            a->cs_base == b->cs_base &&
            a->flags == b->flags &&
            (tb_cflags(a) & ~CF_INVALID) == (tb_cflags(b) & ~CF_INVALID) &&
            tb_page_addr0(a) == tb_page_addr0(b) &&
            tb_page_addr1(a) == tb_page_addr1(b));
}

static bool inv_tb_cmp(const void *ap, const void *bp)
{
    const TranslationBlock *a = ap, *b = bp;
    return tb_cmp(ap, bp) && a->ihash == b->ihash;
}

void tb_htable_init(void)
{
    unsigned int mode = QHT_MODE_AUTO_RESIZE;

    qht_init(&tb_ctx.htable, tb_cmp, CODE_GEN_HTABLE_SIZE, mode);
    qht_init(&tb_ctx.inv_htable, inv_tb_cmp, CODE_GEN_HTABLE_SIZE, mode);
}

typedef struct PageDesc PageDesc;

/*
 * In system mode we want L1_MAP to be based on ram offsets.
 */
#define L1_MAP_ADDR_SPACE_BITS  HOST_LONG_BITS

/* Size of the L2 (and L3, etc) page tables.  */
#define V_L2_BITS 10
#define V_L2_SIZE (1 << V_L2_BITS)

/*
 * L1 Mapping properties
 */
static int v_l1_size;
static int v_l1_shift;
static int v_l2_levels;

/*
 * The bottom level has pointers to PageDesc, and is indexed by
 * anything from 4 to (V_L2_BITS + 3) bits, depending on target page size.
 */
#define V_L1_MIN_BITS 4
#define V_L1_MAX_BITS (V_L2_BITS + 3)
#define V_L1_MAX_SIZE (1 << V_L1_MAX_BITS)

static retro_atomic_ptr_t l1_map[V_L1_MAX_SIZE];

/* A page's code map: 256 bits, each for 16 bytes of a page of 4 KiB */
#define CODE_MAP_WORDS 4
#define CODE_MAP_SHIFT (TARGET_PAGE_BITS - 8)

struct PageDesc {
    QemuSpin lock;
    /* list of TBs intersecting this ram page */
    uintptr_t first_tb;
    /* what emptying the page has cost, in stores: page_keeps_code() */
    unsigned credit;
    /* where its TBs have code, and where ones now gone had since the page
     * last was without any: written by the vCPU's thread alone, with the
     * page locked, and read by it without: page_store_is_data() */
    uint64_t code_map[CODE_MAP_WORDS];
};

void page_table_config_init(void)
{
    uint32_t v_l1_bits;

    assert(TARGET_PAGE_BITS);
    /* The bits remaining after N lower levels of page tables.  */
    v_l1_bits = (L1_MAP_ADDR_SPACE_BITS - TARGET_PAGE_BITS) % V_L2_BITS;
    if (v_l1_bits < V_L1_MIN_BITS) {
        v_l1_bits += V_L2_BITS;
    }

    v_l1_size = 1 << v_l1_bits;
    v_l1_shift = L1_MAP_ADDR_SPACE_BITS - TARGET_PAGE_BITS - v_l1_bits;
    v_l2_levels = v_l1_shift / V_L2_BITS - 1;

    assert(v_l1_bits <= V_L1_MAX_BITS);
    assert(v_l1_shift % V_L2_BITS == 0);
    assert(v_l2_levels >= 0);
}

static PageDesc *page_find_alloc(tb_page_addr_t index, bool alloc)
{
    PageDesc *pd;
    retro_atomic_ptr_t *lp;

    /* Level 1.  Always allocated.  */
    lp = l1_map + ((index >> v_l1_shift) & (v_l1_size - 1));

    /* Level 2..N-1.  */
    for (int i = v_l2_levels; i > 0; i--) {
        retro_atomic_ptr_t *p = retro_atomic_load_acquire_ptr(lp);

        if (p == NULL) {
            if (!alloc) {
                return NULL;
            }
            p = g_new0(retro_atomic_ptr_t, V_L2_SIZE);
            if (unlikely(!retro_atomic_cas_ptr(lp, NULL, p))) {
                g_free(p);
                p = retro_atomic_load_acquire_ptr(lp);
            }
        }

        lp = p + ((index >> (i * V_L2_BITS)) & (V_L2_SIZE - 1));
    }

    pd = retro_atomic_load_acquire_ptr(lp);
    if (pd == NULL) {
        if (!alloc) {
            return NULL;
        }

        pd = g_new0(PageDesc, V_L2_SIZE);
        for (int i = 0; i < V_L2_SIZE; i++) {
            qemu_spin_init(&pd[i].lock);
        }

        if (unlikely(!retro_atomic_cas_ptr(lp, NULL, pd))) {
            for (int i = 0; i < V_L2_SIZE; i++) {
                qemu_spin_destroy(&pd[i].lock);
            }
            g_free(pd);
            pd = retro_atomic_load_acquire_ptr(lp);
        }
    }

    return pd + (index & (V_L2_SIZE - 1));
}

static inline PageDesc *page_find(tb_page_addr_t index)
{
    return page_find_alloc(index, false);
}

/**
 * struct page_entry - page descriptor entry
 * @pd:     pointer to the &struct PageDesc of the page this entry represents
 * @index:  page index of the page
 * @locked: whether the page is locked
 *
 * This struct helps us keep track of the locked state of a page, without
 * bloating &struct PageDesc.
 *
 * A page lock protects accesses to all fields of &struct PageDesc.
 *
 * See also: &struct page_collection.
 */
struct page_entry {
    PageDesc *pd;
    tb_page_addr_t index;
    bool locked;
};

#define PAGE_COLLECTION_INLINE 16

/**
 * struct page_collection - tracks a set of pages (i.e. &struct page_entry's)
 * @entries: the pages, sorted by page index: @inl, or a heap array once
 *           more than PAGE_COLLECTION_INLINE pages are collected
 * @n:       number of pages in @entries
 * @cap:     room in @entries
 * @inl:     room for the usual few pages, so collecting them allocates
 *           nothing (a code write locks its page and the pages of the TBs
 *           on it)
 *
 * To avoid deadlock we lock pages in ascending order of page index.
 * When operating on a set of pages, we need to keep track of them so that
 * we can lock them in order and also unlock them later. For this we collect
 * pages (i.e. &struct page_entry's) in an array sorted by page index. Its
 * last entry has the highest index, so a page not in the set whose index is
 * higher can be locked without breaking the locking order rule.
 *
 * The collection lives on its user's stack; page_collection_unlock() frees
 * nothing but a grown array.
 *
 * Note on naming: 'struct page_set' would be shorter, but we already have a few
 * page_set_*() helpers, so page_collection is used instead to avoid confusion.
 *
 * See also: page_collection_lock().
 */
struct page_collection {
    struct page_entry *entries;
    unsigned n, cap;
    struct page_entry inl[PAGE_COLLECTION_INLINE];
};

typedef int PageForEachNext;
#define PAGE_FOR_EACH_TB(start, last, pagedesc, tb, n) \
    TB_FOR_EACH_TAGGED((pagedesc)->first_tb, tb, n, page_next)


static inline void page_lock__debug(const PageDesc *pd) { }
static inline void page_unlock__debug(const PageDesc *pd) { }
static inline void assert_page_locked(const PageDesc *pd) { }


static void page_lock(PageDesc *pd)
{
    page_lock__debug(pd);
    qemu_spin_lock(&pd->lock);
}

/* Like qemu_spin_trylock, returns false on success */
static bool page_trylock(PageDesc *pd)
{
    bool busy = qemu_spin_trylock(&pd->lock);
    if (!busy) {
        page_lock__debug(pd);
    }
    return busy;
}

static void page_unlock(PageDesc *pd)
{
    qemu_spin_unlock(&pd->lock);
    page_unlock__debug(pd);
}

void tb_lock_page0(tb_page_addr_t paddr)
{
    page_lock(page_find_alloc(paddr >> TARGET_PAGE_BITS, true));
}

void tb_lock_page1(tb_page_addr_t paddr0, tb_page_addr_t paddr1)
{
    tb_page_addr_t pindex0 = paddr0 >> TARGET_PAGE_BITS;
    tb_page_addr_t pindex1 = paddr1 >> TARGET_PAGE_BITS;
    PageDesc *pd0, *pd1;

    if (pindex0 == pindex1) {
        /* Identical pages, and the first page is already locked. */
        return;
    }

    pd1 = page_find_alloc(pindex1, true);
    if (pindex0 < pindex1) {
        /* Correct locking order, we may block. */
        page_lock(pd1);
        return;
    }

    /* Incorrect locking order, we cannot block lest we deadlock. */
    if (!page_trylock(pd1)) {
        return;
    }

    /*
     * Drop the lock on page0 and get both page locks in the right order.
     * Restart translation via longjmp.
     */
    pd0 = page_find_alloc(pindex0, false);
    page_unlock(pd0);
    page_lock(pd1);
    page_lock(pd0);
    siglongjmp(tcg_ctx->jmp_trans, -3);
}

void tb_unlock_page1(tb_page_addr_t paddr0, tb_page_addr_t paddr1)
{
    tb_page_addr_t pindex0 = paddr0 >> TARGET_PAGE_BITS;
    tb_page_addr_t pindex1 = paddr1 >> TARGET_PAGE_BITS;

    if (pindex0 != pindex1) {
        page_unlock(page_find_alloc(pindex1, false));
    }
}

static void tb_lock_pages(TranslationBlock *tb)
{
    tb_page_addr_t paddr0 = tb_page_addr0(tb);
    tb_page_addr_t paddr1 = tb_page_addr1(tb);
    tb_page_addr_t pindex0 = paddr0 >> TARGET_PAGE_BITS;
    tb_page_addr_t pindex1 = paddr1 >> TARGET_PAGE_BITS;

    if (unlikely(paddr0 == -1)) {
        return;
    }
    if (unlikely(paddr1 != -1) && pindex0 != pindex1) {
        if (pindex0 < pindex1) {
            page_lock(page_find_alloc(pindex0, true));
            page_lock(page_find_alloc(pindex1, true));
            return;
        }
        page_lock(page_find_alloc(pindex1, true));
    }
    page_lock(page_find_alloc(pindex0, true));
}

void tb_unlock_pages(TranslationBlock *tb)
{
    tb_page_addr_t paddr0 = tb_page_addr0(tb);
    tb_page_addr_t paddr1 = tb_page_addr1(tb);
    tb_page_addr_t pindex0 = paddr0 >> TARGET_PAGE_BITS;
    tb_page_addr_t pindex1 = paddr1 >> TARGET_PAGE_BITS;

    if (unlikely(paddr0 == -1)) {
        return;
    }
    if (unlikely(paddr1 != -1) && pindex0 != pindex1) {
        page_unlock(page_find_alloc(pindex1, false));
    }
    page_unlock(page_find_alloc(pindex0, false));
}

/* returns false on success */
static bool page_entry_trylock(struct page_entry *pe)
{
    bool busy = page_trylock(pe->pd);
    if (!busy) {
        g_assert(!pe->locked);
        pe->locked = true;
    }
    return busy;
}

static void do_page_entry_lock(struct page_entry *pe)
{
    page_lock(pe->pd);
    g_assert(!pe->locked);
    pe->locked = true;
}

/* every page of the set, in ascending order */
static void page_collection_lock_all(struct page_collection *set)
{
    for (unsigned i = 0; i < set->n; i++) {
        do_page_entry_lock(&set->entries[i]);
    }
}

static void page_collection_unlock_all(struct page_collection *set)
{
    for (unsigned i = 0; i < set->n; i++) {
        struct page_entry *pe = &set->entries[i];

        if (pe->locked) {
            pe->locked = false;
            page_unlock(pe->pd);
        }
    }
}

/*
 * Trylock a page, and if successful, add the page to a collection.
 * Returns true ("busy") if the page could not be locked; false otherwise.
 * pd may supply the already-resolved descriptor for addr; NULL resolves it.
 */
static bool page_trylock_add(struct page_collection *set, tb_page_addr_t addr,
                            PageDesc *pd)
{
    tb_page_addr_t index = addr >> TARGET_PAGE_BITS;
    struct page_entry *pe;
    unsigned lo = 0, hi = set->n;

    /* Range pages arrive in ascending order. Repeated references to the
     * current tail need neither a search nor a second lock attempt. */
    if (set->n && set->entries[set->n - 1].index <= index) {
        if (set->entries[set->n - 1].index == index) {
            return false;
        }
        lo = set->n;
    } else {
        /* the first entry with an index not below this one's */
        while (lo < hi) {
            unsigned mid = (lo + hi) / 2;

            if (set->entries[mid].index < index) {
                lo = mid + 1;
            } else {
                hi = mid;
            }
        }
        if (lo < set->n && set->entries[lo].index == index) {
            return false;
        }
    }

    if (pd == NULL) {
        pd = page_find(index);
    }
    if (pd == NULL) {
        return false;
    }

    if (set->n == set->cap) {
        /* a large range: the array moves to the heap */
        set->cap *= 2;
        if (set->entries == set->inl) {
            set->entries = g_new(struct page_entry, set->cap);
            memcpy(set->entries, set->inl, sizeof(set->inl));
        } else {
            set->entries = g_renew(struct page_entry, set->entries,
                                   set->cap);
        }
    }
    pe = &set->entries[lo];
    if (lo != set->n) {
        memmove(pe + 1, pe, (set->n - lo) * sizeof(*pe));
    }
    set->n++;
    pe->index = index;
    pe->pd = pd;
    pe->locked = false;

    /*
     * If this is either (1) the first insertion or (2) a page whose index
     * is higher than any other so far, just lock the page and move on.
     */
    if (lo == set->n - 1) {
        do_page_entry_lock(pe);
        return false;
    }
    /*
     * Try to acquire out-of-order lock; if busy, return busy so that we acquire
     * locks in order.
     */
    return page_entry_trylock(pe);
}

/*
 * Lock a range of pages ([@start,@last]) as well as the pages of all
 * intersecting TBs.
 * Locking order: acquire locks in ascending order of page index.
 */
static void page_collection_lock(struct page_collection *set,
                                 tb_page_addr_t start, tb_page_addr_t last,
                                 PageDesc *first_pd)
{
    tb_page_addr_t index;
    PageDesc *pd;

    start >>= TARGET_PAGE_BITS;
    last >>= TARGET_PAGE_BITS;
    g_assert(start <= last);

    set->entries = set->inl;
    set->n = 0;
    set->cap = PAGE_COLLECTION_INLINE;
    assert_no_pages_locked();

 retry:
    page_collection_lock_all(set);

    for (index = start; index <= last; index++) {
        TranslationBlock *tb;
        PageForEachNext n;

        /* The small-store caller already resolved its first descriptor
         * and retains it through invalidation, including lock retries. */
        pd = index == start && first_pd ? first_pd : page_find(index);
        if (pd == NULL) {
            continue;
        }
        if (page_trylock_add(set, index << TARGET_PAGE_BITS, pd)) {
            page_collection_unlock_all(set);
            goto retry;
        }
        assert_page_locked(pd);
        PAGE_FOR_EACH_TB(unused, unused, pd, tb, n) {
            tb_page_addr_t page0 = tb_page_addr0(tb);
            tb_page_addr_t page1 = tb_page_addr1(tb);

            /* The current page is already collected and locked. Only a
             * different TB page can extend the collection. page0 includes
             * the instruction's offset within its physical page. */
            if (((page0 >> TARGET_PAGE_BITS) != index &&
                 page_trylock_add(set, page0, NULL)) ||
                (page1 != -1 && (page1 >> TARGET_PAGE_BITS) != index &&
                 page_trylock_add(set, page1, NULL))) {
                /* drop all locks, and reacquire in order */
                page_collection_unlock_all(set);
                goto retry;
            }
        }
    }
}

static void page_collection_unlock(struct page_collection *set)
{
    for (unsigned i = 0; i < set->n; i++) {
        g_assert(set->entries[i].locked);
        page_unlock(set->entries[i].pd);
    }
    if (set->entries != set->inl) {
        g_free(set->entries);
    }
    set->n = 0;
}

/* Set to NULL all the 'first_tb' fields in all PageDescs. */
static void tb_remove_all_1(int level, retro_atomic_ptr_t *lp)
{
    int i;
    void *p = retro_atomic_load_acquire_ptr(lp);

    if (p == NULL) {
        return;
    }
    if (level == 0) {
        PageDesc *pd = p;

        for (i = 0; i < V_L2_SIZE; ++i) {
            page_lock(&pd[i]);
            pd[i].first_tb = (uintptr_t)NULL;
            page_unlock(&pd[i]);
        }
    } else {
        retro_atomic_ptr_t *pp = p;

        for (i = 0; i < V_L2_SIZE; ++i) {
            tb_remove_all_1(level - 1, pp + i);
        }
    }
}

static void tb_remove_all(void)
{
    int i, l1_sz = v_l1_size;

    for (i = 0; i < l1_sz; i++) {
        tb_remove_all_1(v_l2_levels, l1_map + i);
    }
}

/* The bytes of @tb on the page that links it by its slot @n. The second
 * page need not be adjacent to the first. */
static inline void tb_range_on_page(const TranslationBlock *tb, unsigned n,
                                    tb_page_addr_t *start,
                                    tb_page_addr_t *last)
{
    *start = tb_page_addr0(tb);
    *last = *start + tb->size - 1;
    if (n == 0) {
        *last = MIN(*last, *start | ~TARGET_PAGE_MASK);
    } else {
        *start = tb_page_addr1(tb);
        *last = *start + (*last & ~TARGET_PAGE_MASK);
    }
}

/*
 * Add the tb in the target page and protect it if necessary.
 * Called with @p->lock held.
 */
static void tb_page_add(PageDesc *p, TranslationBlock *tb, unsigned int n)
{
    bool page_already_protected;
    tb_page_addr_t start, last;

    assert_page_locked(p);

    tb->page_next[n] = p->first_tb;
    page_already_protected = p->first_tb != 0;
    p->first_tb = (uintptr_t)tb | n;

    if (!page_already_protected) {
        memset(p->code_map, 0, sizeof(p->code_map));
    }
    tb_range_on_page(tb, n, &start, &last);
    start = (start & ~TARGET_PAGE_MASK) >> CODE_MAP_SHIFT;
    last = (last & ~TARGET_PAGE_MASK) >> CODE_MAP_SHIFT;
    for (; start <= last; start++) {
        p->code_map[start >> 6] |= UINT64_C(1) << (start & 63);
    }

    /*
     * If some code is already present, then the pages are already
     * protected. So we handle the case where only the first TB is
     * allocated in a physical page.
     */
    if (!page_already_protected) {
        tlb_protect_code(tb->page_addr[n] & TARGET_PAGE_MASK);
    }
}

static void tb_record(TranslationBlock *tb)
{
    tb_page_addr_t paddr0 = tb_page_addr0(tb);
    tb_page_addr_t paddr1 = tb_page_addr1(tb);
    tb_page_addr_t pindex0 = paddr0 >> TARGET_PAGE_BITS;
    tb_page_addr_t pindex1 = paddr1 >> TARGET_PAGE_BITS;

    assert(paddr0 != -1);
    if (unlikely(paddr1 != -1) && pindex0 != pindex1) {
        tb_page_add(page_find_alloc(pindex1, false), tb, 1);
    }
    tb_page_add(page_find_alloc(pindex0, false), tb, 0);
}

static void tb_page_remove(PageDesc *pd, TranslationBlock *tb)
{
    TranslationBlock *tb1;
    uintptr_t *pprev;
    PageForEachNext n1;

    assert_page_locked(pd);
    pprev = &pd->first_tb;
    PAGE_FOR_EACH_TB(unused, unused, pd, tb1, n1) {
        if (tb1 == tb) {
            *pprev = tb1->page_next[n1];
            return;
        }
        pprev = &tb1->page_next[n1];
    }
    g_assert_not_reached();
}

static void tb_remove(TranslationBlock *tb)
{
    tb_page_addr_t paddr0 = tb_page_addr0(tb);
    tb_page_addr_t paddr1 = tb_page_addr1(tb);
    tb_page_addr_t pindex0 = paddr0 >> TARGET_PAGE_BITS;
    tb_page_addr_t pindex1 = paddr1 >> TARGET_PAGE_BITS;

    assert(paddr0 != -1);
    if (unlikely(paddr1 != -1) && pindex0 != pindex1) {
        tb_page_remove(page_find_alloc(pindex1, false), tb);
    }
    tb_page_remove(page_find_alloc(pindex0, false), tb);
}

/*
 * Flush all the translation blocks.
 * Must be called from a context in which no cpus are running,
 * e.g. start_exclusive() or vm_stop().
 */
void tb_flush__exclusive_or_serial(void)
{
    CPUState *cpu;

    trace_tb_flush();
    /* The core's TCG is serial: its one vCPU never runs in parallel. */
    assert(!runstate_is_running() || current_cpu);

    CPU_FOREACH(cpu) {
        tcg_flush_jmp_cache(cpu);
    }

    qht_reset_size(&tb_ctx.htable, CODE_GEN_HTABLE_SIZE);
    qht_reset_size(&tb_ctx.inv_htable, CODE_GEN_HTABLE_SIZE);
    tb_remove_all();

    tcg_region_reset_all();
    tb_ctx.flush_generation++;
    /* XXX: flush processor icache at this point if cache flush is expensive */
}

/* remove @orig from its @n_orig-th jump list */
static inline void tb_remove_from_jmp_list(TranslationBlock *orig, int n_orig)
{
    uintptr_t ptr, ptr_locked;
    TranslationBlock *dest;
    TranslationBlock *tb;
    uintptr_t *pprev;
    int n;

    /* mark the LSB of jmp_dest[] so that no further jumps can be inserted */
    ptr = (uintptr_t)retro_atomic_fetch_or_64(&orig->jmp_dest[n_orig], 1) | 1;
    dest = (TranslationBlock *)(ptr & ~1);
    if (dest == NULL) {
        return;
    }

    qemu_spin_lock(&dest->jmp_lock);
    /*
     * While acquiring the lock, the jump might have been removed if the
     * destination TB was invalidated; check again.
     */
    ptr_locked = (uintptr_t)retro_atomic_load_relaxed_64(&orig->jmp_dest[n_orig]);
    if (ptr_locked != ptr) {
        qemu_spin_unlock(&dest->jmp_lock);
        /*
         * The only possibility is that the jump was unlinked via
         * tb_jump_unlink(dest). Seeing here another destination would be a bug,
         * because we set the LSB above.
         */
        g_assert(ptr_locked == 1 && tb_cflags(dest) & CF_INVALID);
        return;
    }
    /*
     * We first acquired the lock, and since the destination pointer matches,
     * we know for sure that @orig is in the jmp list.
     */
    if (dest == orig) {
        /*
         * In the case of a TB that links to itself, removing the entry
         * from the list means that it won't be present later during
         * tb_jmp_unlink -- unlink now.
         */
        tb_reset_jump(orig, n_orig);
    }
    pprev = &dest->jmp_list_head;
    TB_FOR_EACH_JMP(dest, tb, n) {
        if (tb == orig && n == n_orig) {
            *pprev = tb->jmp_list_next[n];
            /* no need to set orig->jmp_dest[n]; setting the LSB was enough */
            qemu_spin_unlock(&dest->jmp_lock);
            return;
        }
        pprev = &tb->jmp_list_next[n];
    }
    g_assert_not_reached();
}

/*
 * Reset the jump entry 'n' of a TB so that it is not chained to another TB.
 */
void tb_reset_jump(TranslationBlock *tb, int n)
{
    uintptr_t addr = (uintptr_t)(tb->tc.ptr + tb->jmp_reset_offset[n]);
    tb_set_jmp_target(tb, n, addr);
#if XD_AVAILABLE
    if (tb->xd_entry) {
        xd_chain(tb, n, NULL);
    }
#endif
}

/* remove any jumps to the TB */
static inline void tb_jmp_unlink(TranslationBlock *dest)
{
    TranslationBlock *tb;
    int n;

    qemu_spin_lock(&dest->jmp_lock);

    TB_FOR_EACH_JMP(dest, tb, n) {
        tb_reset_jump(tb, n);
        retro_atomic_fetch_and_64(&tb->jmp_dest[n], 1);
        /* No need to clear the list entry; setting the dest ptr is enough */
    }
    dest->jmp_list_head = (uintptr_t)NULL;

    qemu_spin_unlock(&dest->jmp_lock);
}

static void tb_jmp_cache_inval_tb(TranslationBlock *tb, bool *flush_owed)
{
    CPUState *cpu;

    if (tb_cflags(tb) & CF_PCREL) {
        /*
         * A TB may be at any virtual address. CPU boost keeps the jump
         * caches: a stale entry fails the CF_INVALID cflags compare, and
         * remaps flush them on the tlb_flush paths.
         */
        if (!xemu_cpu_boost) {
            if (flush_owed) {
                *flush_owed = true;
                return;
            }
            CPU_FOREACH(cpu) {
                tcg_flush_jmp_cache(cpu);
            }
        }
    } else {
        uint32_t h = tb_jmp_cache_hash_func(tb->pc);

        CPU_FOREACH(cpu) {
            CPUJumpCache *jc = cpu->tb_jmp_cache;

            if (retro_atomic_load_relaxed_ptr(&jc->array[h].tb) == tb) {
                retro_atomic_store_relaxed_ptr(&jc->array[h].tb, NULL);
            }
            if (xemu_cpu_boost) {
                unsigned secondary = tb_jmp_cache_class_hash(tb->pc, tb->flags);
                if (retro_atomic_load_relaxed_ptr(&jc->classes[secondary].tb) == tb) {
                    retro_atomic_store_relaxed_ptr(&jc->classes[secondary].tb, NULL);
                }
            }
        }
    }
}

/* A block of the same code is kept already: this one is not kept to be
 * found again, which is all that is lost. Said once, with what tells the
 * two apart. */
static void tb_kept_twice(const TranslationBlock *tb,
                          const TranslationBlock *e)
{
    static bool said;

    if (!said) {
        said = true;
        warn_report("tcg: a second invalid block of the same code (%s): "
                    "pc %08x/%08x flags %x/%x cflags %x/%x size %u/%u "
                    "direct %d/%d", e == tb ? "itself" : "another",
                    (unsigned)tb->pc, (unsigned)e->pc, tb->flags, e->flags,
                    tb_cflags(tb), tb_cflags(e), (unsigned)tb->size,
                    (unsigned)e->size, (int)tb->xd_entry, (int)e->xd_entry);
    }
}

/*
 * In user-mode, call with mmap_lock held.
 * In !user-mode, if @rm_from_page_list is set, call with the TB's pages'
 * locks held.
 */
static void do_tb_phys_invalidate(TranslationBlock *tb, bool rm_from_page_list,
                                  bool reusable, bool *flush_owed)
{
    uint32_t h;
    tb_page_addr_t phys_pc;
    uint32_t orig_cflags = tb_cflags(tb);
    void *existing = NULL;

    assert_memory_lock();

    /* make sure no further incoming jumps will be chained to this TB */
    qemu_spin_lock(&tb->jmp_lock);
    retro_atomic_store_relaxed_int(&tb->cflags, tb_cflags(tb) | CF_INVALID);
    qemu_spin_unlock(&tb->jmp_lock);
#if XD_AVAILABLE
    if (tb->xd_entry) {
        xd_ret_cache_forget(tb);
    } else if (xd_active) {
        /* The computed cache's TCG half borrows raw code pointers, without
         * a per-hit CF_INVALID check. A PC-relative TB may have several
         * virtual aliases, so retire its generation rather than guessing
         * one virtual key. Keep Direct owners' exact-entry retirement above. */
        xd_tcg_cache_forget(tb);
    }
#endif

    /* remove the TB from the hash list */
    phys_pc = tb_page_addr0(tb);
    h = tb_hash_func(phys_pc, (orig_cflags & CF_PCREL ? 0 : tb->pc),
                     tb->flags, tb->cs_base, orig_cflags);
    if (!qht_remove(&tb_ctx.htable, tb, h)) {
        return;
    }

    if (reusable) {
        qht_insert(&tb_ctx.inv_htable, tb, h, &existing);
        if (existing) {
            tb_kept_twice(tb, existing);
        }
    }

    /* remove the TB from the page list */
    if (rm_from_page_list) {
        tb_remove(tb);
    }

    /* remove the TB from the hash list */
    tb_jmp_cache_inval_tb(tb, flush_owed);

    /* suppress this TB from the two jump lists */
    tb_remove_from_jmp_list(tb, 0);
    tb_remove_from_jmp_list(tb, 1);

    /* suppress any remaining jumps to this TB */
    tb_jmp_unlink(tb);

}

static void tb_phys_invalidate__locked(TranslationBlock *tb, bool *flush_owed)
{
    qemu_thread_jit_write();
    do_tb_phys_invalidate(tb, true, true, flush_owed);
    qemu_thread_jit_execute();
}

/*
 * Invalidate one TB.
 * Called with mmap_lock held in user-mode.
 */
static void tb_phys_invalidate_impl(TranslationBlock *tb,
                                     tb_page_addr_t page_addr, bool reusable)
{
    /* Watchpoints and I/O recompilation arrive from executing helpers;
     * both TB metadata and jump instructions live in the JIT allocation. */
    qemu_thread_jit_write();
    if (page_addr == -1 && tb_page_addr0(tb) != -1) {
        tb_lock_pages(tb);
        do_tb_phys_invalidate(tb, true, reusable, NULL);
        tb_unlock_pages(tb);
    } else {
        do_tb_phys_invalidate(tb, false, reusable, NULL);
    }
    qemu_thread_jit_execute();
}

void tb_phys_invalidate(TranslationBlock *tb, tb_page_addr_t page_addr)
{
    tb_phys_invalidate_impl(tb, page_addr, true);
}

/* I/O learning changes the required block boundary, not its guest bytes.
 * Reusing the old block by its byte hash would undo that learning and
 * rewind the same I/O instruction again on every execution. */
void tb_phys_invalidate_recompile(TranslationBlock *tb)
{
    tb_phys_invalidate_impl(tb, -1, false);
}

/*
 * Add a new TB and link it to the physical page tables.
 * Called with mmap_lock held for user-mode emulation.
 *
 * Returns a pointer @tb, or a pointer to an existing TB that matches @tb.
 * Note that in !user-mode, another thread might have already added a TB
 * for the same block of guest code that @tb corresponds to. In that case,
 * the caller should discard the original @tb, and use instead the returned TB.
 */
TranslationBlock *tb_link_page(TranslationBlock *tb)
{
    void *existing_tb = NULL;
    uint32_t h;

    assert_memory_lock();
    tcg_debug_assert(!(tb_cflags(tb) & CF_INVALID));

    tb_record(tb);

    /* add in the hash table */
    h = tb_hash_func(tb_page_addr0(tb), (tb_cflags(tb) & CF_PCREL ? 0 : tb->pc),
                     tb->flags, tb->cs_base, tb_cflags(tb));
    qht_insert(&tb_ctx.htable, tb, h, &existing_tb);

    /* remove TB from the page(s) if we couldn't insert it */
    if (unlikely(existing_tb)) {
        tb_remove(tb);
        tb_unlock_pages(tb);
        return existing_tb;
    }

    tb_unlock_pages(tb);
    return tb;
}

/* Whether [@start;@last] touches the bytes of @tb on the page that links it
 * by its slot @n. */
static bool tb_overlaps(const TranslationBlock *tb, unsigned n,
                        tb_page_addr_t start, tb_page_addr_t last)
{
    tb_page_addr_t tb_start, tb_last;

    tb_range_on_page(tb, n, &tb_start, &tb_last);
    return !(tb_last < start || tb_start > last);
}

/*
 * A store from another page empties a page of its code, so that the stores
 * after it are plain ones. Where data that is written all the time shares a
 * page with code that runs all the time, that is a fault, a translation and
 * two changes of protection each time. So the page pays in for each time it
 * is emptied by a store that hit no code, and once it has paid enough it
 * keeps its code, for as many slow stores as that was worth.
 */
#define EMPTIED_COST 128
#define EMPTIED_KEEP (16 * EMPTIED_COST)

static bool page_keeps_code(PageDesc *p, tb_page_addr_t start,
                            tb_page_addr_t last)
{
    TranslationBlock *tb;
    PageForEachNext n;

    PAGE_FOR_EACH_TB(start, last, p, tb, n) {
        if (tb_overlaps(tb, n, start, last)) {
            p->credit = 0;
            return false;
        }
    }
    if (p->credit >= EMPTIED_KEEP) {
        /* above it the page keeps its code, one store at a time */
        if (--p->credit >= EMPTIED_KEEP) {
            return true;
        }
        p->credit = 0;
        return false;
    }
    p->credit += EMPTIED_COST;
    if (p->credit >= EMPTIED_KEEP) {
        p->credit = 2 * EMPTIED_KEEP;
    }
    return false;
}

/*
 * @p must be non-NULL.
 * Call with all @pages locked.
 * (@cpu, @retaddr) may be (NULL, 0) outside of a cpu context,
 * in which case precise_smc need not be detected.
 */
static void
tb_invalidate_phys_page_range__locked(CPUState *cpu,
                                      struct page_collection *pages,
                                      PageDesc *p, tb_page_addr_t start,
                                      tb_page_addr_t last,
                                      uintptr_t retaddr)
{
    TranslationBlock *tb;
    PageForEachNext n;
    bool current_tb_modified = false;
    TranslationBlock *current_tb = NULL;
    bool whole_page = true;
    bool flush_owed = false;

    /* Range may not cross a page. */
    tcg_debug_assert(((start ^ last) & TARGET_PAGE_MASK) == 0);

    if (retaddr && cpu && cpu->cc->tcg_ops->precise_smc) {
        current_tb = tcg_tb_lookup(retaddr);
    }

    /* Keep bulk invalidation for writes from elsewhere: emptying the page
     * lets subsequent data stores bypass code protection. A store from code
     * on this page must instead test overlap, or each adjacent data write
     * discards the executing TB and forces a single-instruction restart.
     * Compare physical pages, including the second page of a spanning TB. */
    if (current_tb) {
        tb_page_addr_t page = start & TARGET_PAGE_MASK;
        whole_page = (tb_page_addr0(current_tb) & TARGET_PAGE_MASK) != page &&
                     (tb_page_addr1(current_tb) == -1 ||
                      (tb_page_addr1(current_tb) & TARGET_PAGE_MASK) != page);
    }
    if (whole_page && retaddr && p->first_tb &&
        page_keeps_code(p, start, last)) {
        return;
    }

    PAGE_FOR_EACH_TB(start, last, p, tb, n) {
        bool overlaps = whole_page;
        if (!whole_page) {
            overlaps = tb_overlaps(tb, n, start, last);
        }
        if (overlaps) {
            if (unlikely(current_tb == tb) &&
                (tb_cflags(current_tb) & CF_COUNT_MASK) != 1) {
                /*
                 * If we are modifying the current TB, we must stop
                 * its execution. We could be more precise by checking
                 * that the modification is after the current PC, but it
                 * would require a specialized function to partially
                 * restore the CPU state.
                 */
                current_tb_modified = true;
                cpu_restore_state_from_tb(cpu, current_tb, retaddr);
            }
            tb_phys_invalidate__locked(tb, &flush_owed);
        }
    }

    /* Every removed TB is already CF_INVALID and unlinked. Complete the
     * page's cache flush before unprotecting code or leaving via longjmp. */
    if (flush_owed) {
        CPUState *c;
        CPU_FOREACH(c) {
            tcg_flush_jmp_cache(c);
        }
    }

    /* if no code remaining, no need to continue to use slow writes */
    if (!p->first_tb) {
        tlb_unprotect_code(start);
    }

    if (unlikely(current_tb_modified)) {
        page_collection_unlock(pages);
        /* Force execution of one insn next time.  */
        cpu->cflags_next_tb = 1 | CF_NOIRQ | curr_cflags(cpu);
        cpu_loop_exit_noexc(cpu);
    }
}

/*
 * Invalidate all TBs which intersect with the target physical address range
 * [start;last]. NOTE: start and end may refer to *different* physical pages.
 * 'is_cpu_write_access' should be true if called from a real cpu write
 * access: the virtual CPU will exit the current TB if code is modified inside
 * this TB.
 */
void tb_invalidate_phys_range(CPUState *cpu, tb_page_addr_t start,
                              tb_page_addr_t last)
{
    struct page_collection pages;
    tb_page_addr_t index_first = start >> TARGET_PAGE_BITS;
    tb_page_addr_t index_last = last >> TARGET_PAGE_BITS;

    page_collection_lock(&pages, start, last, NULL);

    /* Collection already resolved and locked the descriptors in order.
     * It may include other pages of intersecting TBs outside this range;
     * those need their locks held, but are not invalidation targets here. */
    for (unsigned i = 0; i < pages.n; i++) {
        const struct page_entry *pe = &pages.entries[i];
        tb_page_addr_t index = pe->index;
        PageDesc *pd = pe->pd;
        tb_page_addr_t page_start, page_last;

        if (index < index_first) {
            continue;
        }
        if (index > index_last) {
            break;
        }
        assert_page_locked(pd);
        page_start = index << TARGET_PAGE_BITS;
        page_last = page_start | ~TARGET_PAGE_MASK;
        page_last = MIN(page_last, last);
        tb_invalidate_phys_page_range__locked(cpu, &pages, pd,
                                              page_start, page_last, 0);
    }
    page_collection_unlock(&pages);
}

/*
 * Whether a store of the vCPU to a page with code is one to data that the
 * slow way would leave the page as it is for: nearly all of them, where a
 * game keeps both on one page. The map tells that without a lock or a look
 * at the page's TBs. The page's credit pays for the store; where there is
 * none left, it is still as it is when the store comes from a TB on the
 * page itself.
 */
static bool page_store_is_data(PageDesc *p, tb_page_addr_t start,
                               tb_page_addr_t last, uintptr_t retaddr)
{
    unsigned a = (start & ~TARGET_PAGE_MASK) >> CODE_MAP_SHIFT;
    unsigned b = (last & ~TARGET_PAGE_MASK) >> CODE_MAP_SHIFT;
    const TranslationBlock *tb;
    tb_page_addr_t page = start & TARGET_PAGE_MASK;

    if (!retaddr || !p->first_tb ||
        (p->code_map[a >> 6] >> (a & 63) & 1) ||
        (p->code_map[b >> 6] >> (b & 63) & 1)) {
        return false;
    }
    if (p->credit > EMPTIED_KEEP) {
        p->credit--;
        return true;
    }
    tb = tcg_tb_lookup(retaddr);
    return tb && ((tb_page_addr0(tb) & TARGET_PAGE_MASK) == page ||
                  (tb_page_addr1(tb) != -1 &&
                   (tb_page_addr1(tb) & TARGET_PAGE_MASK) == page));
}

/*
 * len must be <= 8 and start must be a multiple of len.
 * Called via softmmu_template.h when code areas are written to with
 * iothread mutex not held.
 */
void tb_invalidate_phys_range_fast(CPUState *cpu, ram_addr_t start,
                                   unsigned len, uintptr_t ra)
{
    PageDesc *p = page_find(start >> TARGET_PAGE_BITS);

    if (p && !page_store_is_data(p, start, start + len - 1, ra)) {
        ram_addr_t last = start + len - 1;
        struct page_collection pages;

        page_collection_lock(&pages, start, last, p);
        tb_invalidate_phys_page_range__locked(cpu, &pages, p,
                                              start, last, ra);
        page_collection_unlock(&pages);
    }
}

