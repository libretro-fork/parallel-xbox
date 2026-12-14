/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
typedef struct {int env;} CPUState;
#define X86_CPU(p) (p)
#include "patches/doa3/xemu-doa3-kernel-boot.h"
static CPUState *first_cpu,*current_cpu,*doa3_handoff_cpu;
static uint64_t doa3_handoff_pc,xemu_doa3_mm_init_entry;
static bool locked;
static bool bql_locked(void){return locked;}
/* Explicit kernel-register predicate adapter. CPU identity, BQL and actual
 * consumer PC/watchpoint binding below are the unmodified staged function. */
static bool doa3_mm_context(int *env){return *env!=0;}
#include "ngb-handoff-cpu-actual.inc"
int main(void){unsigned count=0;
 for(unsigned finishing=0;finishing<2;finishing++)for(unsigned fault=0;fault<11;fault++){
  CPUState a={1},b={1};first_cpu=current_cpu=doa3_handoff_cpu=&a;locked=true;
  uint64_t pc=finishing?DOA3_MM_BOOT_FINISH:DOA3_MM_BOOT_ENTRY;
  doa3_handoff_pc=xemu_doa3_mm_init_entry=pc;
  switch(fault){case 1:first_cpu=NULL;break;case 2:current_cpu=NULL;break;
  case 3:current_cpu=&b;break;case 4:doa3_handoff_cpu=NULL;break;
  case 5:doa3_handoff_cpu=&b;break;case 6:locked=false;break;
  case 7:doa3_handoff_pc=0;break;case 8:xemu_doa3_mm_init_entry=0;break;
  case 9:a.env=0;break;case 10:doa3_handoff_pc=finishing?DOA3_MM_BOOT_ENTRY:DOA3_MM_BOOT_FINISH;break;}
  assert(doa3_handoff_cpu_context(finishing)==(fault==0));count++;
 }
 printf("PASS %u actual CPU/BQL/consumer-PC binding controls\n",count);
}
