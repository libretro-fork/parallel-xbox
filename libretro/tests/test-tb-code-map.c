/*
 * A page's code map (accel/tcg/tb-maint.c): a store that page_store_is_data()
 * lets go is one the slow way would have left the page as it is for, and
 * nearly every store to data is let go. The production functions, against
 * the bytes of blocks that come and go.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define TARGET_PAGE_BITS 12
#define TARGET_PAGE_MASK (~UINT64_C(4095))
#define MIN(a, b) ((a) < (b) ? (a) : (b))
#define CHECK(c) do { if (!(c)) { \
    printf("FAIL: line %d: %s\n", __LINE__, #c); exit(1); } } while (0)

typedef uint64_t tb_page_addr_t;
typedef struct QemuSpin { int value; } QemuSpin;
typedef struct TranslationBlock {
    uint64_t page_addr[2];
    uintptr_t page_next[2];
    unsigned size;
    bool there;
} TranslationBlock;
typedef struct PageDesc PageDesc;
typedef int PageForEachNext;

static unsigned looked_up;
static TranslationBlock *running;

static TranslationBlock *tcg_tb_lookup(uintptr_t ra)
{
    CHECK(ra);
    looked_up++;
    return running;
}

static uint64_t tb_page_addr0(const TranslationBlock *t)
{
    return t->page_addr[0];
}

static uint64_t tb_page_addr1(const TranslationBlock *t)
{
    return t->page_addr[1];
}

#define assert_page_locked(p) (void)(p)
#define tlb_protect_code(a) (void)(a)
#define assert(c) CHECK(c)
#define g_assert_not_reached() CHECK(!"reached")

/* PRODUCTION */

#define PAGE UINT64_C(0x7000)
#define OTHER UINT64_C(0xA000)
#define BLOCKS 40

static uint32_t rnd(void)
{
    static uint64_t s = UINT64_C(0x9E3779B97F4A7C15);

    s ^= s << 13;
    s ^= s >> 7;
    s ^= s << 17;
    return (uint32_t)(s >> 20);
}

int main(void)
{
    static TranslationBlock blocks[BLOCKS];
    static uint8_t code[4096];          /* how many blocks have each byte */
    static uint8_t near[256];           /* ...or had since the page's last */
    TranslationBlock here = { .page_addr = { PAGE + 100, -1 }, .size = 9 };
    TranslationBlock second = { .page_addr = { OTHER, PAGE }, .size = 9 };
    TranslationBlock away = { .page_addr = { OTHER, -1 }, .size = 9 };
    PageDesc page = { 0 };
    unsigned long went = 0, slow = 0, credited = 0, own = 0;
    unsigned there = 0, turn, i;

    for (turn = 0; turn < 60000; turn++) {
        unsigned k = rnd() % BLOCKS;
        TranslationBlock *tb = &blocks[k];
        unsigned slot = k & 1;

        /* a block comes or goes, now and then all of them */
        if (tb->there || rnd() % 400 == 0) {
            bool all = !tb->there;

            for (i = all ? 0 : k; i < (all ? BLOCKS : k + 1); i++) {
                tb_page_addr_t a, b;

                if (!blocks[i].there) {
                    continue;
                }
                tb_page_remove(&page, &blocks[i]);
                tb_range_on_page(&blocks[i], i & 1, &a, &b);
                for (; a <= b; a++) {
                    code[a & 4095]--;
                }
                blocks[i].there = false;
                there--;
            }
        } else {
            unsigned a, b;

            tb->size = 1 + rnd() % 90;
            if (slot) {
                /* its second page is this one: from its first byte */
                tb->page_addr[0] = OTHER + 4096 - 1 - rnd() % 15;
                tb->page_addr[1] = PAGE;
                a = 0;
                b = (unsigned)(tb->page_addr[0] & 4095) + tb->size;
                if (b <= 4096) {
                    continue;
                }
                b -= 4096;
            } else {
                a = rnd() % 4096;
                b = MIN(a + tb->size, 4096);
                tb->page_addr[0] = PAGE + a;
                tb->page_addr[1] = a + tb->size > 4096 ? OTHER : UINT64_MAX;
            }
            if (!there) {
                memset(near, 0, sizeof(near));
            }
            tb_page_add(&page, tb, slot);
            tb->there = true;
            there++;
            for (; a < b; a++) {
                code[a]++;
                near[a / 16] = 1;
            }
        }

        for (i = 0; i < 8; i++) {
            unsigned width = 1u << (rnd() & 3), n;
            unsigned at = (rnd() & 4095) & ~(rnd() & 3 ? width - 1 : 0);
            unsigned credit = (unsigned[]){ 0, EMPTIED_KEEP,
                                            EMPTIED_KEEP + 1,
                                            2 * EMPTIED_KEEP }[rnd() & 3];
            uintptr_t ra = rnd() % 16 != 0;
            bool hits = false, close = false, is_own, data;
            TranslationBlock *who[4] = { &here, &second, &away, NULL };

            at = MIN(at, 4096 - width);
            running = who[rnd() & 3];
            is_own = running == &here || running == &second;
            page.credit = credit;
            for (n = at; n < at + width; n++) {
                hits |= code[n] != 0;
                close |= near[n / 16] != 0;
            }
            looked_up = 0;
            data = page_store_is_data(&page, PAGE + at, PAGE + at + width - 1,
                                      ra);
            CHECK(!data || (there && ra && !hits));
            /* every one that is clear of code and that the page keeps it
             * for, and no other */
            CHECK(data == (there && ra && !close &&
                           (credit > EMPTIED_KEEP || is_own)));
            CHECK(page.credit == credit - (data && credit > EMPTIED_KEEP));
            CHECK(looked_up <= (credit <= EMPTIED_KEEP));
            went += data;
            slow += !data;
            credited += data && credit > EMPTIED_KEEP;
            own += data && credit <= EMPTIED_KEEP;
        }
    }
    CHECK(went > 50000 && slow > 50000 && credited > 20000 && own > 20000);
    printf("test-tb-code-map: %lu stores to data let go, %lu looked at\n",
           went, slow);
    return 0;
}
