#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""An invalid block's flag is not passed on to the block made after it, and
a second invalid block of the same code is no reason to stop.

  test-invalid-block-twice.py CHECKOUT [CC]

Invalid blocks are kept to be found again by their bytes (tb-maint.c). The
block that runs what is left of a time slice takes its flags from the block
that could not be entered whole (cpu-exec.c); with CF_INVALID among them no
lookup finds the new block again, a second one is made of the same code,
and the table of the kept ones met its like: an assertion, and the frontend
gone with it. The statement of cpu-exec.c and the keeping of tb-maint.c are
taken from the source and run.
"""
import os, re, subprocess, sys, tempfile

HARNESS = r'''
#include <assert.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#define CF_COUNT_MASK 0x000001ff
#define CF_INVALID    0x00040000
#define CF_USE_ICOUNT 0x00020000
#define g_assert(x) do { if (!(x)) abort(); } while (0)
typedef struct TranslationBlock {
    uint32_t pc, flags, cflags; uint16_t size, xd_entry;
} TranslationBlock;
typedef struct CPUState { uint32_t cflags_next_tb; } CPUState;
static struct { int inv_htable; } tb_ctx;
static uint32_t tb_cflags(const TranslationBlock *tb) { return tb->cflags; }
static void *kept; static int warned;
static bool qht_insert(int *ht, void *p, uint32_t h, void **existing)
{
    (void)ht; (void)h;
    if (kept) { *existing = kept; return false; }
    kept = p; return true;
}
static void warn_report(const char *fmt, ...) { (void)fmt; warned++; }
static void next_block(CPUState *cpu, TranslationBlock *tb, int insns_left)
{
@NEXT@
}
@SAID@
static void keep(TranslationBlock *tb, bool reusable, uint32_t h)
{
    void *existing = NULL;
    uint32_t orig_cflags = tb_cflags(tb);
@KEEP@
}
int main(void)
{
    CPUState cpu = { 0 };
    TranslationBlock a = { 0x1000, 3, CF_USE_ICOUNT | CF_INVALID | 40, 9, 0 };
    TranslationBlock b = a;

    next_block(&cpu, &a, 7);
    assert(cpu.cflags_next_tb == (CF_USE_ICOUNT | 7));
    keep(&a, true, 1);
    assert(kept == &a && !warned);
    keep(&b, true, 1);              /* its like: said, and no more */
    assert(kept == &a && warned == 1);
    keep(&a, true, 1);              /* itself: not said a second time */
    assert(warned == 1);
    puts("test-invalid-block-twice: CF_INVALID is not passed on, and a second invalid block of the same code is survived");
    return 0;
}
'''

def main():
    root = sys.argv[1]
    cc = sys.argv[2] if len(sys.argv) > 2 else 'cc'
    src = open(os.path.join(root, 'accel/tcg/cpu-exec.c')).read()
    m = re.search(r'cpu->cflags_next_tb = \(tb[^;]*insns_left;', src)
    if not m:
        sys.exit('test-invalid-block-twice: the statement of cpu_loop_exec_tb() was not found')
    nxt = m.group(0)
    src = open(os.path.join(root, 'accel/tcg/tb-maint.c')).read()
    m = re.search(r'    if \(reusable\) \{\n.*?\n    \}\n(?=\n    /\* remove the TB from the page list \*/)', src, re.S)
    if not m:
        sys.exit('test-invalid-block-twice: the keeping of do_tb_phys_invalidate() was not found')
    keep = m.group(0)
    m = re.search(r'^static void tb_kept_twice\(.*?^}\n', src, re.S | re.M)
    if not m:
        sys.exit('test-invalid-block-twice: tb_kept_twice() was not found')
    with tempfile.TemporaryDirectory() as d:
        c = os.path.join(d, 't.c'); exe = os.path.join(d, 't')
        open(c, 'w').write(HARNESS.replace('@NEXT@', nxt).replace('@KEEP@', keep).replace('@SAID@', m.group(0)))
        subprocess.check_call([cc, '-O1', '-Wall', '-Wno-unused', '-o', exe, c])
        subprocess.check_call([exe])

if __name__ == '__main__':
    main()
