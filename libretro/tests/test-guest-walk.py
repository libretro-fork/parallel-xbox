#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""The page walk target/i386/helper.c does in main memory (x86_walk_ram) against
the one x86_cpu_get_phys_page_attrs_debug() does, on random page tables.

  test-guest-walk.py CHECKOUT [CC]
"""
import os, subprocess, sys, tempfile

HARNESS = r'''
#include <stdint.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
typedef uint64_t hwaddr;
#define CR0_PG_MASK (1u << 31)
#define CR4_PSE_MASK (1u << 4)
#define CR4_PAE_MASK (1u << 5)
#define HF_SMM_MASK (1u << 19)
#define PG_PRESENT_MASK 1u
#define PG_PSE_MASK (1u << 7)
#define PG_ADDRESS_MASK 0x000ffffffffff000ULL
#define TARGET_PAGE_MASK (~0xfff)
typedef struct { uint32_t cr[5]; uint32_t hflags; int32_t a20_mask; } CPUX86State;
typedef struct { CPUX86State env; } CPUState;
typedef struct { hwaddr lr_ram_size; uint8_t *lr_ram_host; uint64_t lr_ram_addr; } FlatView;
static FlatView view;
static unsigned told;
#define cpu_env(cs) (&(cs)->env)
#define cpu_get_address_space(cs, i) 0
#define address_space_to_flatview(as) (&view)
static void lr_dsp_ownership_read(uint64_t addr, uint64_t len)
{ if (addr < view.lr_ram_addr || addr + len > view.lr_ram_addr + view.lr_ram_size || len != 4) abort(); told++; }
static uint32_t ldl_le_p(const void *p) { uint32_t v; memcpy(&v, p, 4); return v; }
@SLICE@
#define RAM (64u << 12)
static uint8_t ram[RAM];
static uint32_t rnd_state = 12345;
static uint32_t rnd(void) { rnd_state = rnd_state * 1664525u + 1013904223u; return rnd_state >> 8; }
/* the debug walk, for memory wherever the entries are; -2: not in RAM */
static hwaddr reference(CPUX86State *env, uint32_t addr, hwaddr size)
{
    hwaddr at = (env->cr[3] & ~0xfffu) + ((addr >> 20) & 0xffc);
    uint64_t pte; uint32_t pde; unsigned page_size;
    if (at + 4 > size) return (hwaddr)-2;
    pde = ldl_le_p(ram + at);
    if (!(pde & PG_PRESENT_MASK)) return (hwaddr)-1;
    if ((pde & PG_PSE_MASK) && (env->cr[4] & CR4_PSE_MASK)) {
        pte = pde | ((pde & 0x1fe000LL) << (32 - 13)); page_size = 4096 * 1024;
    } else {
        at = (pde & ~0xfffu) + ((addr >> 10) & 0xffc);
        if (at + 4 > size) return (hwaddr)-2;
        pte = ldl_le_p(ram + at);
        if (!(pte & PG_PRESENT_MASK)) return (hwaddr)-1;
        page_size = 4096;
    }
    pte &= PG_ADDRESS_MASK & ~(uint64_t)(page_size - 1);
    return pte | ((addr & TARGET_PAGE_MASK) & (page_size - 1));
}
int main(void)
{
    CPUState cs; unsigned i, answered = 0, large = 0, absent = 0, outside = 0;
    hwaddr got, want;
    memset(&cs, 0, sizeof(cs));
    view.lr_ram_host = ram; view.lr_ram_addr = 0x40000;
    for (i = 0; i < 400000; i++) {
        uint32_t addr = rnd() << 8 | (rnd() & 0xff), e;
        unsigned k;
        if (!(i & 1023)) {
            for (k = 0; k < RAM; k += 4) {
                /* entries: mostly present, pointing in or just past RAM */
                e = ((rnd() % 80) << 12) | (rnd() & 0xfe) | (rnd() % 8 != 0);
                if (rnd() % 16 == 0) e |= rnd() << 12;
                memcpy(ram + k, &e, 4);
            }
            cs.env.cr[3] = ((rnd() % 70) << 12) | (rnd() & 0xfff);
            cs.env.cr[4] = (rnd() & 1) ? CR4_PSE_MASK : 0;
            view.lr_ram_size = (hwaddr)(1 + rnd() % 64) << 12;
        }
        cs.env.cr[0] = CR0_PG_MASK; cs.env.a20_mask = -1; cs.env.hflags = 0;
        want = reference(&cs.env, addr, view.lr_ram_size);
        told = 0;
        if (!x86_walk_ram(&cs, addr, &got)) {
            if (want != (hwaddr)-2) { printf("refused %x\n", addr); return 1; }
            outside++; continue;
        }
        if (want != got) { printf("%x: %llx, want %llx\n", addr, (unsigned long long)got, (unsigned long long)want); return 1; }
        if (told < 1 || told > 2) { printf("ownership told %u times\n", told); return 1; }
        answered++; absent += got == (hwaddr)-1;
        large += told == 1 && got != (hwaddr)-1;
    }
    /* the cases it leaves to the debug walk */
    cs.env.cr[0] = 0; if (x86_walk_ram(&cs, 0x1000, &got)) return 2;
    cs.env.cr[0] = CR0_PG_MASK; cs.env.cr[4] |= CR4_PAE_MASK; if (x86_walk_ram(&cs, 0x1000, &got)) return 3;
    cs.env.cr[4] = 0; cs.env.hflags = HF_SMM_MASK; if (x86_walk_ram(&cs, 0x1000, &got)) return 4;
    cs.env.hflags = 0; cs.env.a20_mask = ~(1 << 20); if (x86_walk_ram(&cs, 0x1000, &got)) return 5;
    cs.env.a20_mask = -1; view.lr_ram_host = 0; if (x86_walk_ram(&cs, 0x1000, &got)) return 6;
    if (!answered || !large || !absent || !outside) { printf("cases not reached %u %u %u %u\n", answered, large, absent, outside); return 7; }
    printf("test-guest-walk: %u walks agree (%u large pages, %u absent, %u left to the debug walk)\n", answered, large, absent, outside);
    return 0;
}
'''


def main():
    root = os.path.abspath(sys.argv[1]) if len(sys.argv) > 1 else os.getcwd()
    cc = sys.argv[2] if len(sys.argv) > 2 else os.environ.get('CC', 'cc')
    text = open(os.path.join(root, 'target', 'i386', 'helper.c')).read()
    a = text.index('static bool x86_walk_ram(')
    b = text.index('hwaddr x86_cpu_get_phys_page_attrs_debug(', a)
    with tempfile.TemporaryDirectory() as tmp:
        src = os.path.join(tmp, 'walk.c')
        exe = os.path.join(tmp, 'walk')
        open(src, 'w').write(HARNESS.replace('@SLICE@', text[a:b]))
        subprocess.check_call([cc, '-O1', '-g', '-Wall', '-Wextra', '-Werror']
                              + os.environ.get('XD_CFLAGS', '').split()
                              + ['-o', exe, src])
        return subprocess.call([exe])


if __name__ == '__main__':
    sys.exit(main())
