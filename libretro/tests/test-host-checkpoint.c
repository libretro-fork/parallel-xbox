/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include "qemu/queue.h"
typedef uint64_t vaddr;
/* FLAGS */
/* NODE */
typedef struct CPUState CPUState;
typedef struct TCGCPUOps { bool (*debug_check_breakpoint)(CPUState *); } TCGCPUOps;
typedef struct CPUClass {
    vaddr (*gdb_adjust_breakpoint)(CPUState *, vaddr);
    const TCGCPUOps *tcg_ops;
} CPUClass;
struct CPUState {
    QTAILQ_HEAD(, CPUBreakpoint) breakpoints;
    int cpu_index, singlestep_enabled, exception_index;
    CPUClass *cc;
};
enum { EXCP_INTERRUPT=0x10000, EXCP_DEBUG=0x10002, CF_COUNT_MASK=0xffff,
       CF_NO_GOTO_TB=0x10000, CF_BP_PAGE=0x20000 };
#define TARGET_PAGE_MASK (~UINT64_C(0xfff))
#define g_assert assert
#define trace_breakpoint_insert(...) ((void)0)
#define trace_breakpoint_remove(...) ((void)0)
static unsigned allocations, frees, arch_checks;
static void *g_malloc(size_t size) { allocations++; return malloc(size); }
static CPUBreakpoint *static_node;
static void g_free(void *p) { assert(p != static_node); frees++; free(p); }
static bool arch_accept;
static bool arch_check(CPUState *cpu) { arch_checks++; return arch_accept; }
void cpu_breakpoint_remove_by_ref(CPUState *, CPUBreakpoint *);
/* the direct CPU core is running: a breakpoint added, by a debugger or as
 * a host node, makes it forget the computed jumps it remembers */
#define XD_AVAILABLE 1
static bool xd_active = true;
static unsigned purges;
static __attribute__((unused)) void xd_ret_cache_purge(void) { purges++; }
/* PRODUCTION */
int main(void)
{
    TCGCPUOps ops={arch_check}; CPUClass cc={NULL,&ops};
    CPUState cpu={.cc=&cc}; CPUBreakpoint owned={0}, *gdb, *hardware;
    static_node=&owned; QTAILQ_INIT(&cpu.breakpoints);
    uint32_t flags=0x55;
    assert(!check_for_breakpoints_slow(&cpu,0xa0736,&flags) && flags==0x55);
    cpu_breakpoint_insert_host(&cpu,0xa0736,&owned);
    assert(owned.flags==BP_HOST_YIELD && allocations==0 && purges==1);
    assert(!check_for_breakpoints_slow(&cpu,0xb0736,&flags) && flags==0x55);
    assert(!check_for_breakpoints_slow(&cpu,0xa0735,&flags));
    assert(flags==(CF_NO_GOTO_TB|CF_BP_PAGE|1));
    cpu.exception_index=0;
    assert(check_for_breakpoints_slow(&cpu,0xa0736,&flags));
    assert(cpu.exception_index==EXCP_INTERRUPT && arch_checks==0);
    cpu.singlestep_enabled=1; cpu.exception_index=0;
    assert(!check_for_breakpoints_slow(&cpu,0xa0736,&flags) && !cpu.exception_index);
    cpu.singlestep_enabled=0;
    assert(cpu_breakpoint_insert(&cpu,0xa0736,BP_GDB,&gdb)==0 && purges==2);
    xd_active=false;
    cpu.exception_index=0;
    assert(check_for_breakpoints_slow(&cpu,0xa0736,&flags));
    assert(cpu.exception_index==EXCP_DEBUG);
    cpu_breakpoint_remove_all(&cpu,BP_ANY);
    assert(owned.flags==BP_HOST_YIELD && frees==1);
    cpu_breakpoint_remove_by_ref(&cpu,&owned);
    assert(owned.flags==0 && QTAILQ_EMPTY(&cpu.breakpoints) && frees==1);
    assert(cpu_breakpoint_insert(&cpu,0xa0736,BP_CPU,&hardware)==0);
    assert(purges==2); /* the other CPU cores remember none */
    flags=0x55; cpu.exception_index=0; arch_accept=false;
    assert(!check_for_breakpoints_slow(&cpu,0xa0736,&flags));
    assert(!cpu.exception_index && arch_checks==1 && flags==0x55);
    arch_accept=true;
    assert(check_for_breakpoints_slow(&cpu,0xa0736,&flags));
    assert(cpu.exception_index==EXCP_DEBUG && arch_checks==2);
    cpu_breakpoint_remove_by_ref(&cpu,hardware);
    unsigned before=allocations, before_frees=frees;
    for (unsigned i=0;i<10000;i++) {
        cpu_breakpoint_insert_host(&cpu,0xa0736,&owned);
        cpu.exception_index=0;
        assert(check_for_breakpoints_slow(&cpu,0xa0736,&flags));
        assert(cpu.exception_index==EXCP_INTERRUPT);
        cpu_breakpoint_remove_all(&cpu,-1);
        assert(owned.flags==0 && QTAILQ_EMPTY(&cpu.breakpoints));
    }
    assert(allocations==before && frees==before_frees);
    puts("PASS host checkpoint: exact PC, neighboring TBs, debugger/hardware coexistence, 10000 allocation-free re-arms and remove-all lifetime");
    return 0;
}
