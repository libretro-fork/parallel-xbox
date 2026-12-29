#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""A breakpoint that is added makes the direct CPU core forget the blocks
its computed jumps go to (cpu-common.c): it enters those without the lookup
that finds a breakpoint, and the host's own breakpoint for Dead or Alive 3's
patch transaction, at an address the game returns to, was run past for
hundreds of frames.

  test-breakpoint-direct.py CHECKOUT [CC]

The two functions that add a breakpoint are taken from cpu-common.c and
run; and the test has to fail with the forgetting taken out of either.
What is entered while there are breakpoints is remembered unless it is in
the page of one (cpu-exec.c): the patch keeps one for whole scenes, and a
third of the game's jumps asked the lookup every time.
"""
import os, re, subprocess, sys, tempfile

HARNESS = r'''
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdbool.h>
#include <stdint.h>
typedef uint64_t vaddr;
#define BP_GDB 0x10
#define BP_CPU 0x20
#define BP_HOST_YIELD 0x100
#define XD_AVAILABLE 1
typedef struct CPUBreakpoint { vaddr pc; int flags; struct CPUBreakpoint *next; } CPUBreakpoint;
typedef struct CPUClass { vaddr (*gdb_adjust_breakpoint)(void *cpu, vaddr pc); } CPUClass;
typedef struct CPUState { CPUClass *cc; int cpu_index; CPUBreakpoint *breakpoints; } CPUState;
#define QTAILQ_INSERT_HEAD(head, bp, entry) ((bp)->next = *(head), *(head) = (bp))
#define QTAILQ_INSERT_TAIL(head, bp, entry) QTAILQ_INSERT_HEAD(head, bp, entry)
#define QTAILQ_FOREACH(bp, head, entry) for ((bp) = *(head); (bp); (bp) = (bp)->next)
#define TARGET_PAGE_MASK ((vaddr)-0x1000)
#define g_assert assert
#define g_malloc malloc
#define trace_breakpoint_insert(i, pc, flags) ((void)0)
static int xd_active, purges, linked_at_purge;
static CPUState cpu;
static void xd_ret_cache_purge(void) { purges++; linked_at_purge = cpu.breakpoints != NULL; }
@SLICE@
int main(void)
{
    static CPUClass cc;
    static CPUBreakpoint host;
    CPUBreakpoint *bp = NULL;

    cpu.cc = &cc;
    /* the recompiler alone: nothing of the direct core's is touched */
    xd_active = 0;
    cpu_breakpoint_insert_host(&cpu, 0xa0736, &host);
    assert(!purges && cpu.breakpoints == &host && host.flags == BP_HOST_YIELD);
    cpu.breakpoints = NULL; host.flags = 0;
    /* the direct core: forgotten once the breakpoint is in the list (a
     * block remembered between the two would be remembered for good) */
    xd_active = 1;
    cpu_breakpoint_insert_host(&cpu, 0xa0736, &host);
    assert(purges == 1 && linked_at_purge && cpu.breakpoints == &host);
    assert(!cpu_breakpoint_insert(&cpu, 0x1000, BP_CPU, &bp));
    assert(purges == 2 && linked_at_purge && cpu.breakpoints == bp && bp->pc == 0x1000);
    /* and what is remembered while they are there is not in their pages */
    assert(breakpoint_near(&cpu, 0xa0736) && breakpoint_near(&cpu, 0xa0000));
    assert(breakpoint_near(&cpu, 0xa0fff) && breakpoint_near(&cpu, 0x1fff));
    assert(!breakpoint_near(&cpu, 0xa1000) && !breakpoint_near(&cpu, 0x9ffff));
    assert(!breakpoint_near(&cpu, 0x2000));
    cpu.breakpoints = NULL;
    assert(!breakpoint_near(&cpu, 0xa0736));
    puts("test-breakpoint-direct: both ways of adding a breakpoint make the direct core forget its computed jumps");
    return 0;
}
'''


def function(text, start):
    a = text.index(start)
    b = text.index('\n}\n', a) + 3
    return text[a:b]


def main():
    root = os.path.abspath(sys.argv[1]) if len(sys.argv) > 1 else os.getcwd()
    cc = sys.argv[2] if len(sys.argv) > 2 else os.environ.get('CC', 'cc')
    text = open(os.path.join(root, 'cpu-common.c')).read()
    code = '\n'.join(function(text, s) for s in (
        'static void breakpoint_inserted(void)',
        'int cpu_breakpoint_insert(CPUState *cpu, vaddr pc, int flags,',
        'void cpu_breakpoint_insert_host(CPUState *cpu, vaddr pc, CPUBreakpoint *bp)'))
    lookup = open(os.path.join(root, 'accel/tcg/cpu-exec.c')).read()
    near = function(lookup, 'static bool breakpoint_near(CPUState *cpu, vaddr pc)')
    user = function(lookup, 'const void *xd_lookup_tb_ptr(')
    keep = user[user.index('    keep ='):]
    assert '!breakpoint_near(cpu, s.pc)' in keep[:keep.index(';')], keep
    puts = keep[keep.index('    if (keep) {'):]
    assert user.count('_cache_put(') == puts.count('_cache_put(') == 2, user
    code = near + code
    calls = [m.start() for m in re.finditer(r'\n    breakpoint_inserted\(\);', code)]
    assert len(calls) == 2, calls
    with tempfile.TemporaryDirectory() as tmp:
        exe = os.path.join(tmp, 'bp.exe')

        def build(body):
            src = os.path.join(tmp, 'bp.c')
            open(src, 'w').write(HARNESS.replace('@SLICE@', body))
            subprocess.check_call([cc, '-O1', '-Wall', '-Werror', '-o', exe, src])
            return subprocess.run([exe], stdout=subprocess.PIPE,
                                  stderr=subprocess.DEVNULL).returncode

        if build(code):
            print('FAIL: test-breakpoint-direct')
            return 1
        for at in calls:
            mutant = code[:at] + code[at + len('\n    breakpoint_inserted();'):]
            if build(mutant) == 0:
                print('FAIL: test-breakpoint-direct passes without the forgetting')
                return 1
        build(code)
        return subprocess.call([exe])


if __name__ == '__main__':
    sys.exit(main())
