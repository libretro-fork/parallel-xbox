/*
 * The x86 direct CPU core's mirror of guest memory (xd-host.c): what a
 * page shows, and the protection of pages from another thread while the
 * CPU thread maps them.
 *
 * One thread stands for the guest's CPU: it maps a page writable when the
 * page is dirty, as the core does after asking the soft TLB, and stores
 * through the mirror. Another stands for a device: it takes the dirty bit
 * and protects the page. A store that goes through a page whose bit was
 * taken, after the protection finished, is the bug: the device would
 * never hear of it. Stores are made by read(2) into the mirror, which
 * fails instead of faulting.
 *
 * x86-64 Linux. With a thread sanitizer too (XD_CFLAGS).
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/mman.h>
#include <sys/syscall.h>

#include "xd-host.h"

#if defined(__SANITIZE_THREAD__) || defined(__SANITIZE_ADDRESS__)
#define COUNT_MAPS 0            /* mmap is the sanitizer's */
#else
#define COUNT_MAPS 1
static atomic_long maps;

void *mmap(void *at, size_t len, int prot, int flags, int fd, off_t off)
{
    atomic_fetch_add(&maps, 1);
    return (void *)syscall(SYS_mmap, at, len, prot, flags, fd, off);
}
#endif

#define VPAGES 8
#define ROUNDS 400000

static unsigned char *ram, *mirror;
static atomic_int dirty[VPAGES];      /* the device's bit per page of RAM */
static atomic_long started, done;     /* protections */
static atomic_int stop;
static int zero_fd;

static int store(unsigned vpage)
{
    /* one byte of zero into the mirror: 1 if the page takes stores */
    return pread(zero_fd, mirror + vpage * 4096u + 16, 1, 0) == 1;
}

static void *device(void *arg)
{
    unsigned n = 0, spin;

    (void)arg;
    while (!atomic_load(&stop)) {
        unsigned p = n++ % VPAGES;

        atomic_fetch_add(&started, 1);
        atomic_store(&dirty[p], 0);
        xd_mirror_protect(ram + p * 4096u, 4096);
        atomic_store(&done, atomic_load(&started));
        /* (time for the other thread to map and store) */
        for (spin = 0; spin < (n & 63u) * 64u; spin++) {
            atomic_load(&stop);
        }
    }
    return NULL;
}

int main(void)
{
    const char *why;
    pthread_t th;
    unsigned i, r;
    long stores = 0, refused = 0;

    if (!xd_host_init(&why)) {
        printf("test-xd-host: no mirror on this host (%s), skipped\n", why);
        return 0;
    }
    mirror = xd_mirror_base();
    ram = xd_ram_alloc(VPAGES * 4096u);
    zero_fd = open("/dev/zero", O_RDONLY);
    if (!ram || zero_fd < 0) {
        fprintf(stderr, "FAIL: no RAM\n");
        return 1;
    }

    /* what a page shows: RAM, read-only or writable, at two addresses;
     * nothing once unmapped or flushed */
    memset(ram, 0x5A, 4096);
    if (store(100)) {
        fprintf(stderr, "FAIL: an unmapped page takes stores\n");
        return 1;
    }
    if (!xd_mirror_map(100, ram, 0, xd_mirror_epoch()) ||
        mirror[100 * 4096u + 7] != 0x5A || store(100)) {
        fprintf(stderr, "FAIL: a read-only page\n");
        return 1;
    }
    if (!xd_mirror_map(100, ram, 1, xd_mirror_epoch()) || !store(100) ||
        ram[16] != 0 || !xd_mirror_map(0xFFFFF, ram, 1, xd_mirror_epoch()) ||
        mirror[0xFFFFFu * 4096u + 16] != 0) {
        fprintf(stderr, "FAIL: a writable page at two addresses\n");
        return 1;
    }
    ram[16] = 0x77;
    xd_mirror_protect(ram, 4096);
    if (store(100) || store(0xFFFFF) || mirror[100 * 4096u + 16] != 0x77) {
        fprintf(stderr, "FAIL: protected pages take stores\n");
        return 1;
    }
#if COUNT_MAPS
    {
        /* A page shown already changes its protection, both ways, and is not
         * mapped anew; another page of RAM in its place is. */
        long before = atomic_load(&maps);

        if (!xd_mirror_map(100, ram, 1, xd_mirror_epoch()) || !store(100) ||
            store(0xFFFFF) ||
            !xd_mirror_map(100, ram, 0, xd_mirror_epoch()) || store(100) ||
            atomic_load(&maps) != before) {
            fprintf(stderr, "FAIL: a page shown already was mapped anew\n");
            return 1;
        }
        ram[4096 + 16] = 0x33;
        if (!xd_mirror_map(100, ram + 4096, 1, xd_mirror_epoch()) ||
            mirror[100 * 4096u + 16] != 0x33 || !store(100) ||
            ram[4096 + 16] != 0 || atomic_load(&maps) == before ||
            !xd_mirror_map(100, ram, 0, xd_mirror_epoch())) {
            fprintf(stderr, "FAIL: another page of RAM at an address\n");
            return 1;
        }
        ram[16] = 0x77;
    }
#endif
    xd_mirror_unmap(100);
    if (pread(zero_fd, mirror + 100 * 4096u, 1, 0) == 1 ||
        mirror[0xFFFFFu * 4096u + 16] != 0x77) {
        fprintf(stderr, "FAIL: unmapping one page\n");
        return 1;
    }
    xd_mirror_flush();
    if (store(0xFFFFF) || xd_mirror_busy()) {
        fprintf(stderr, "FAIL: a flushed mirror\n");
        return 1;
    }
    /* a page of RAM that is watched now is shown nowhere, the next one
     * still is */
    if (!xd_mirror_map(7, ram, 1, xd_mirror_epoch()) ||
        !xd_mirror_map(8, ram, 0, xd_mirror_epoch()) ||
        !xd_mirror_map(9, ram + 4096, 1, xd_mirror_epoch())) {
        fprintf(stderr, "FAIL: mapping pages to unmap by their RAM\n");
        return 1;
    }
    xd_mirror_unmap_ram(ram + 16, 32);
    if (pread(zero_fd, mirror + 7 * 4096u, 1, 0) == 1 ||
        pread(zero_fd, mirror + 8 * 4096u, 1, 0) == 1 || !store(9)) {
        fprintf(stderr, "FAIL: unmapping the pages that show a page of RAM\n");
        return 1;
    }
    xd_mirror_flush();
    /* a map that began before a protection ends read-only */
    {
        unsigned e = xd_mirror_epoch();

        xd_mirror_protect(ram, 4096);
        if (!xd_mirror_map(3, ram, 1, e) || store(3)) {
            fprintf(stderr, "FAIL: a page mapped across a protection\n");
            return 1;
        }
        xd_mirror_flush();
    }

    for (i = 0; i < VPAGES; i++) {
        atomic_store(&dirty[i], 1);
    }
    pthread_create(&th, NULL, device, NULL);
    for (r = 0; r < ROUNDS; r++) {
        unsigned p = ((r / 2) * 3u) % VPAGES;

        if (!(r & 1)) {
            /* as the core's fault path: look, ask, map */
            unsigned e = xd_mirror_epoch();

            if (atomic_load(&dirty[p])) {
                if (!xd_mirror_map(p, ram + p * 4096u, 1, e)) {
                    fprintf(stderr, "FAIL: map\n");
                    return 1;
                }
            } else {
                /* a clean page: the store is made the slow way */
                atomic_store(&dirty[p], 1);
            }
        } else {
            /* A store through a page whose dirty bit a protection took
             * is fine while that protection runs (the device looks at the
             * page after it). Once every protection that began has
             * finished, such a page takes no store. */
            int clean = !atomic_load(&dirty[p]);
            long s1 = atomic_load(&started);
            long d1 = atomic_load(&done);

            if (store(p)) {
                stores++;
                if (clean && s1 == d1) {
                    fprintf(stderr, "FAIL: a store went through a page "
                            "protected before it (round %u)\n", r);
                    return 1;
                }
            } else {
                refused++;
            }
        }
    }
    atomic_store(&stop, 1);
    pthread_join(th, NULL);
    xd_mirror_flush();
    printf("test-xd-host: %ld stores went through, %ld were refused, "
           "none past a protection\n", stores, refused);
    return 0;
}
