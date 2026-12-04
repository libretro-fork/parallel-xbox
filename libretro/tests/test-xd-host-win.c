/* SPDX-License-Identifier: GPL-2.0-or-later */
/* The x86 direct CPU core's mirror of guest memory on Windows
 * (target/i386/direct/xd-host.c): what Windows asks of section views and
 * placeholders that mmap does not, each of which once turned an ordinary
 * page fault into the unmapping of every page.
 *
 * The pages of RAM and the guest pages are 64 KiB apart: Wine (9.0) maps
 * a view only at such offsets and addresses, Windows at any page. The
 * two pages that are not (around the one between them) are expected to
 * be refused there, and only there.
 *
 *   x86_64-w64-mingw32-gcc -I target/i386/direct test-xd-host-win.c \
 *       target/i386/direct/xd-host.c
 */
#include <stdio.h>
#include <string.h>
#include <windows.h>
#include "xd-host.h"

#define RAM_PAGES 1024u
#define STEP      16u       /* pages between the pages of RAM used */

static unsigned char *mirror, *ram;

/* 0 nothing there, 1 a page to read, 2 a page to read and write */
static int shows(unsigned int vpage)
{
    MEMORY_BASIC_INFORMATION mbi;

    if (!VirtualQuery(mirror + (size_t)vpage * 4096u, &mbi, sizeof(mbi)) ||
        mbi.State != MEM_COMMIT) {
        return 0;
    }
    return mbi.Protect == PAGE_READWRITE ? 2
           : mbi.Protect == PAGE_READONLY ? 1 : 0;
}

static unsigned char *page(unsigned int n)
{
    return ram + (size_t)n * STEP * 4096u;
}

static int check(int ok, const char *what)
{
    if (!ok) {
        unsigned long fails, full, err;

        xd_mirror_counts(&fails, &full, &err);
        fprintf(stderr, "FAIL: %s (%lu mappings refused, last error %lu, "
                "%lu times out of mappings)\n", what, fails, err, full);
    }
    return ok;
}

int main(void)
{
    const char *why;
    unsigned long fails, full, err;
    unsigned int i;
    int around;
    int wine = GetProcAddress(GetModuleHandleA("ntdll.dll"),
                              "wine_get_version") != NULL;

    if (!xd_host_init(&why)) {
        printf("test-xd-host-win: no mirror on this host (%s), skipped\n",
               why);
        return 0;
    }
    mirror = xd_mirror_base();
    ram = (unsigned char *)xd_ram_alloc((size_t)RAM_PAGES * 4096u);
    if (!ram) {
        fprintf(stderr, "FAIL: no RAM\n");
        return 1;
    }
    memset(ram, 0x5A, (size_t)RAM_PAGES * 4096u);

    /* a page shown to read, then to write: the same view, raised (a view
     * mapped read-only could not be), and the page beside it stays */
    if (!check(xd_mirror_map(0x200, page(1), 0, xd_mirror_epoch()) &&
               xd_mirror_map(0x300, page(2), 1, xd_mirror_epoch()) &&
               shows(0x200) == 1 && shows(0x300) == 2 &&
               mirror[0x200 * 4096u + 5] == 0x5A, "a page to read") ||
        !check(xd_mirror_map(0x200, page(1), 1, xd_mirror_epoch()) &&
               shows(0x200) == 2, "a page shown to read, then to write") ||
        !check(shows(0x300) == 2, "the other pages when one is raised")) {
        return 1;
    }
    mirror[0x200 * 4096u + 5] = 0x11;
    if (!check(page(1)[5] == 0x11, "a store through the raised page")) {
        return 1;
    }

    /* protected (another thread's doing in the core), then written again */
    xd_mirror_protect(page(1), 4096);
    if (!check(shows(0x200) == 1 && shows(0x300) == 2, "a protected page") ||
        !check(xd_mirror_map(0x200, page(1), 1, xd_mirror_epoch()) &&
               shows(0x200) == 2, "a protected page shown to write again")) {
        return 1;
    }

    /* the page between two pages that have their placeholders already */
    around = xd_mirror_map(0x4FF, page(3), 1, xd_mirror_epoch()) +
             xd_mirror_map(0x501, page(4), 1, xd_mirror_epoch());
    if (!check(around == (wine ? 0 : 2), "the pages around a page") ||
        !check(xd_mirror_map(0x500, page(5), 0, xd_mirror_epoch()) &&
               shows(0x500) == 1 && shows(0x200) == 2,
               "the page between two pages with placeholders")) {
        return 1;
    }

    /* unmapped and mapped again, to another page of RAM; a run of pages */
    xd_mirror_unmap(0x500);
    if (!check(shows(0x500) == 0 && shows(0x300) == 2,
               "unmapping one page") ||
        !check(xd_mirror_map(0x500, page(6), 1, xd_mirror_epoch()) &&
               shows(0x500) == 2, "a page mapped again after unmapping")) {
        return 1;
    }
    for (i = 0; i < 32; i++) {
        if (!check(xd_mirror_map(0x1000 + 16 * i, page(8 + i), (int)(i & 1),
                                 xd_mirror_epoch()) &&
                   shows(0x1000 + 16 * i) == 1 + (int)(i & 1),
                   "a run of pages")) {
            return 1;
        }
    }
    xd_mirror_counts(&fails, &full, &err);
    if (!check(fails == (wine ? 2ul : 0ul) && full == 0 &&
               shows(0x200) == 2 &&
               shows(0x300) == 2, "no mapping refused, nothing unmapped")) {
        return 1;
    }

    /* everything unmapped, and mapped again where it was */
    xd_mirror_flush();
    if (!check(shows(0x200) == 0 && shows(0x1050) == 0 && !xd_mirror_busy(),
               "a flushed mirror") ||
        !check(xd_mirror_map(0x200, page(1), 0, xd_mirror_epoch()) &&
               xd_mirror_map(0x500, page(5), 1, xd_mirror_epoch()) &&
               shows(0x200) == 1 && shows(0x500) == 2 &&
               mirror[0x200 * 4096u + 5] == 0x11, "pages after a flush")) {
        return 1;
    }
    xd_mirror_counts(&fails, &full, &err);
    if (!check(fails == (wine ? 2ul : 0ul) && full == 0,
               "no mapping refused at the end")) {
        return 1;
    }
    printf("test-xd-host-win: views raised, lowered, split and mapped again\n");
    return 0;
}
