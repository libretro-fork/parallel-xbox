#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Exercise the actual startup dispatch prefix, including a rejected mutant."""
from pathlib import Path
import os, shlex, subprocess, tempfile
root = Path(__file__).resolve().parents[2]
source = (root / 'hw/xbox/xbe-runtime.c').read_text()
start = source.index('void xemu_xbe_runtime_apply(')
end = source.index('    uint8_t h[0x178]', start)
prefix = source[start:end] + '}\n'
fixture = r'''
#include <stdbool.h>
#include <stdint.h>
#include <assert.h>
typedef struct { int unused; } CPUState;
#define DOA3_EXPANSION_ENTRY 0x1651a5
static bool doa3_fast_io=true,constructor,native_call,cache_call,apply_ok=true;
static unsigned applications,disabled,cache_entries;
static void doa3_kernel_runtime_entry(CPUState*c,uint64_t p){(void)c;(void)p;}
static void xemu_doa3_motion_entry(CPUState*c,uint64_t p){(void)c;(void)p;}
static void doa3_retain_entry(CPUState*c,uint64_t p){(void)c;(void)p;}
static bool xemu_doa3_expansion_pending(void){return cache_call;}
bool xemu_doa3_motion_pending(void){return native_call||constructor;}
static bool xemu_doa3_motion_native_pending(void){return native_call;}
static bool doa3_startup_entry_apply(CPUState*c){(void)c;applications++;return apply_ok;}
static void xemu_doa3_expansion_set_reservation_required(bool v){assert(!v);disabled++;}
static void xemu_doa3_expansion_entry(CPUState*c,uint64_t p){(void)c;(void)p;cache_entries++;}
'''
checks = r'''
int main(void){CPUState cpu={0};constructor=true;
 xemu_xbe_runtime_apply(&cpu,DOA3_EXPANSION_ENTRY);assert(applications==1&&cache_entries==1);
 native_call=true;xemu_xbe_runtime_apply(&cpu,DOA3_EXPANSION_ENTRY);assert(applications==1);
 native_call=false;cache_call=true;xemu_xbe_runtime_apply(&cpu,DOA3_EXPANSION_ENTRY);assert(applications==1);
 cache_call=false;xemu_xbe_runtime_apply(&cpu,0x81d31);assert(applications==1);
 doa3_fast_io=false;xemu_xbe_runtime_apply(&cpu,DOA3_EXPANSION_ENTRY);assert(applications==1);
 doa3_fast_io=true;apply_ok=false;xemu_xbe_runtime_apply(&cpu,DOA3_EXPANSION_ENTRY);
 assert(applications==2&&disabled==1);return 0;}
'''
cc = shlex.split(os.environ.get('CC', 'cc'))
flags = shlex.split(os.environ.get('CFLAGS', '-fsanitize=address,undefined -fno-sanitize-recover=all'))
with tempfile.TemporaryDirectory() as work:
    work = Path(work)
    for mutant in (False, True):
        code = prefix.replace('!xemu_doa3_motion_native_pending()',
                              '!xemu_doa3_motion_pending()') if mutant else prefix
        path = work / ('mutant.c' if mutant else 'entry.c')
        path.write_text(fixture + code + checks)
        exe = path.with_suffix('')
        subprocess.run(cc + ['-std=c11','-O2','-Wall','-Wextra',
            '-Wno-unused-function','-I'+str(root),*flags,str(path),'-o',str(exe)],check=True)
        result = subprocess.run([str(exe)],capture_output=True,timeout=30)
        if mutant:
            assert result.returncode != 0 and b'assert' in result.stderr.lower(), result
        else:
            assert result.returncode == 0, result.stderr
print('PASS actual DOA3 startup dispatch: constructor allowed, native calls excluded; broad-gate mutant rejected')
