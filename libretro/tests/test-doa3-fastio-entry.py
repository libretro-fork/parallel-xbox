#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Exercise the actual startup dispatch prefix, including a rejected mutant."""
from pathlib import Path
import os, re, shlex, subprocess, tempfile
try:
    import resource
    resource.setrlimit(resource.RLIMIT_CORE, (0, 0))
except ImportError:
    pass
root = Path(__file__).resolve().parents[2]
revision = os.environ.get('FASTIO_ENTRY_REVISION')
source = subprocess.check_output(['git', '-C', str(root), 'show',
    revision + ':hw/xbox/xbe-runtime.c'], text=True) if revision else (root / 'hw/xbox/xbe-runtime.c').read_text()
start = source.index('void xemu_xbe_runtime_apply(')
end = source.index('    uint8_t h[0x178]', start)
prefix = source[start:end] + '}\n'
has_file_entry = 'doa3_file_entry(cpu, pc);' in prefix
has_ngb_entry = 'ngb_fast_io_entry_apply(cpu);' in prefix
has_ngb_ram_entry = 'xemu_ngb_ram_apply(cpu,pc);' in prefix
if not revision:assert has_ngb_ram_entry, 'Current dispatcher must retain NGB RAM hook'
if not revision:
    assert has_ngb_entry, 'Current dispatcher must retain NGB Fast I/O hook'
def require_current_file_entry(candidate, historical_revision):
    assert historical_revision or 'doa3_file_entry(cpu, pc);' in candidate, 'Current dispatcher must retain native file hook'
require_current_file_entry(prefix, revision)
if not revision:
    try:
        require_current_file_entry(prefix.replace('doa3_file_entry(cpu, pc);', ''), None)
    except AssertionError as error:
        assert str(error) == 'Current dispatcher must retain native file hook'
    else:
        raise AssertionError('Omitted current file hook silently selected legacy fixture')
fixture = r'''
#include <stdbool.h>
#include <stdint.h>
#include <assert.h>
#include <setjmp.h>
#include <string.h>
typedef struct { int unused; } CPUState;
typedef struct { bool valid; } Doa3ReadyMotionBefore;
enum { READY_MOTION_PRE_NATIVE, READY_MOTION_PRE_RETRY_READ, READY_MOTION_PRE_COMMITTED_FIX };
#define DOA3_EXPANSION_ENTRY 0x1651a5
#define NGB_FAST_IO_ENTRY 0x32b385
#if HAVE_NGB_ENTRY
static bool ngb_fast_io=true,ngb_fast_io_media=true,ngb_supported=true;
static unsigned ngb_applications,ngb_writes;
static bool ngb_fast_io_entry_apply(CPUState*c){(void)c;ngb_applications++;if(ngb_supported)ngb_writes++;return ngb_supported;}
#endif
static bool doa3_fast_io=true,constructor,native_call,cache_call,apply_ok=true;
static unsigned applications,disabled,cache_entries;
static unsigned ready_action,after_calls,armed;static bool retained_hit,last_retry,file_hit;
static jmp_buf escaped;static char dispatch[64];static unsigned dispatch_n;
static void record(char c){assert(dispatch_n+1<sizeof(dispatch));dispatch[dispatch_n++]=c;dispatch[dispatch_n]=0;}
static void clear_dispatch(void){dispatch_n=0;dispatch[0]=0;}
/* Explicit external NGB handler seam; native ownership is tested elsewhere. */
#if HAVE_NGB_RAM_ENTRY
static bool ngb_ram_hit;
static void xemu_ngb_ram_apply(CPUState*c,uint64_t p){(void)c;(void)p;record('N');if(ngb_ram_hit)longjmp(escaped,1);}
#endif

static void doa3_file_entry(CPUState*c,uint64_t p){(void)c;(void)p;record('F');if(file_hit)longjmp(escaped,1);}
static unsigned ready_motion_commit_pre(CPUState*c,uint64_t p){(void)c;(void)p;record('P');return ready_action;}
static Doa3ReadyMotionBefore ready_motion_before(CPUState*c,uint64_t p){(void)c;record('B');return (Doa3ReadyMotionBefore){p==0x7e720};}
static void ready_motion_commit_after(CPUState*c,uint64_t p,const Doa3ReadyMotionBefore*b,bool retry){(void)c;record('A');after_calls++;last_retry=retry;if(p==0x7e720&&b->valid&&!retry)armed++;}
static void doa3_kernel_runtime_entry(CPUState*c,uint64_t p){(void)c;(void)p;record('K');}
static void xemu_doa3_motion_entry(CPUState*c,uint64_t p){(void)c;(void)p;record('M');}
static void doa3_retain_entry(CPUState*c,uint64_t p){(void)c;record('R');if(p==0x7e720&&retained_hit)longjmp(escaped,1);}
static bool xemu_doa3_expansion_pending(void){return cache_call;}
bool xemu_doa3_motion_pending(void){return native_call||constructor;}
static bool xemu_doa3_motion_native_pending(void){return native_call;}
static bool doa3_startup_entry_apply(CPUState*c){(void)c;applications++;return apply_ok;}
static void xemu_doa3_expansion_set_reservation_required(bool v){assert(!v);disabled++;}
static void xemu_doa3_expansion_entry(CPUState*c,uint64_t p){(void)c;(void)p;record('E');cache_entries++;}
'''
checks = r'''
int main(void){CPUState cpu={0};constructor=true;
#if HAVE_NGB_ENTRY
 ngb_fast_io=false;xemu_xbe_runtime_apply(&cpu,NGB_FAST_IO_ENTRY);assert(!ngb_applications&&!ngb_writes);
 ngb_fast_io=true;ngb_fast_io_media=false;xemu_xbe_runtime_apply(&cpu,NGB_FAST_IO_ENTRY);assert(!ngb_applications&&!ngb_writes);
 ngb_fast_io_media=true;xemu_xbe_runtime_apply(&cpu,NGB_FAST_IO_ENTRY+1);assert(!ngb_applications&&!ngb_writes);
 ngb_supported=false;xemu_xbe_runtime_apply(&cpu,NGB_FAST_IO_ENTRY);assert(ngb_applications==1&&!ngb_writes);
 ngb_supported=true;xemu_xbe_runtime_apply(&cpu,NGB_FAST_IO_ENTRY);assert(ngb_applications==2&&ngb_writes==1);
 ngb_applications=ngb_writes=applications=disabled=cache_entries=0;clear_dispatch();
#endif
 xemu_xbe_runtime_apply(&cpu,DOA3_EXPANSION_ENTRY);assert(applications==1&&cache_entries==1);
 native_call=true;xemu_xbe_runtime_apply(&cpu,DOA3_EXPANSION_ENTRY);assert(applications==1);
 native_call=false;cache_call=true;xemu_xbe_runtime_apply(&cpu,DOA3_EXPANSION_ENTRY);assert(applications==1);
 cache_call=false;xemu_xbe_runtime_apply(&cpu,0x81d31);assert(applications==1);
 doa3_fast_io=false;xemu_xbe_runtime_apply(&cpu,DOA3_EXPANSION_ENTRY);assert(applications==1);
 doa3_fast_io=true;apply_ok=false;xemu_xbe_runtime_apply(&cpu,DOA3_EXPANSION_ENTRY);
 assert(applications==2&&disabled==1);
 clear_dispatch();xemu_xbe_runtime_apply(&cpu,0x7e720);assert(!strcmp(dispatch,FILE_PREFIX "PBKMRAE"));
 unsigned old_after=after_calls,old_armed=armed;retained_hit=true;clear_dispatch();
 if(!setjmp(escaped))xemu_xbe_runtime_apply(&cpu,0x7e720);
 assert(!strcmp(dispatch,FILE_PREFIX "PBKMR")&&after_calls==old_after&&armed==old_armed);retained_hit=false;
 ready_action=READY_MOTION_PRE_COMMITTED_FIX;clear_dispatch();xemu_xbe_runtime_apply(&cpu,0x7e030);
 assert(!strcmp(dispatch,FILE_PREFIX "PBKMAE")&&!last_retry&&armed==old_armed);
 ready_action=READY_MOTION_PRE_NATIVE;clear_dispatch();xemu_xbe_runtime_apply(&cpu,0x7e030);
 assert(!strcmp(dispatch,FILE_PREFIX "PBKMRAE"));
 ready_action=READY_MOTION_PRE_RETRY_READ;clear_dispatch();xemu_xbe_runtime_apply(&cpu,0x7e720);
 assert(!strcmp(dispatch,FILE_PREFIX "PBKMRAE")&&last_retry&&armed==old_armed);
#if HAVE_FILE_ENTRY
 clear_dispatch();file_hit=true;old_after=after_calls;old_armed=armed;
 if(!setjmp(escaped))xemu_xbe_runtime_apply(&cpu,0x169bd4);
 assert(!strcmp(dispatch,"F")&&after_calls==old_after&&armed==old_armed);
 file_hit=false;ready_action=READY_MOTION_PRE_NATIVE;clear_dispatch();
 xemu_xbe_runtime_apply(&cpu,0x169bd4);assert(!strcmp(dispatch,"FPBKMRAE"));
#endif
#if HAVE_NGB_ENTRY
 assert(!ngb_applications&&!ngb_writes);
#endif
 return 0;}
'''
checks=checks.replace('FILE_PREFIX "','RAM_PREFIX FILE_PREFIX "').replace('strcmp(dispatch,"F")','strcmp(dispatch,RAM_PREFIX "F")').replace('strcmp(dispatch,"FPBKMRAE")','strcmp(dispatch,RAM_PREFIX "FPBKMRAE")')
checks=checks.replace(' return 0;}','''
#if HAVE_NGB_RAM_ENTRY
 clear_dispatch();ngb_ram_hit=true;old_after=after_calls;
 if(!setjmp(escaped))xemu_xbe_runtime_apply(&cpu,0x16c4f0);
 assert(!strcmp(dispatch,"N")&&after_calls==old_after);ngb_ram_hit=false;
#endif
 return 0;}''')
cc = shlex.split(os.environ.get('CC', 'cc'))
flags = shlex.split(os.environ.get('CFLAGS', '-fsanitize=address,undefined -fno-sanitize-recover=all'))
fixture = '#define HAVE_NGB_RAM_ENTRY '+str(int(has_ngb_ram_entry))+'\n#define RAM_PREFIX "'+('N' if has_ngb_ram_entry else '')+'"\n'+fixture
fixture = ('#define HAVE_NGB_ENTRY ' + str(int(has_ngb_entry)) + '\n#define HAVE_FILE_ENTRY ' + str(int(has_file_entry)) +
    '\n#define FILE_PREFIX "' + ('F' if has_file_entry else '') + '"\n') + fixture
with tempfile.TemporaryDirectory() as work:
    work = Path(work)
    after=re.search(r'    ready_motion_commit_after\([^;]+;',prefix)[0]
    mutants={
        'broad-constructor-gate':prefix.replace('!xemu_doa3_motion_native_pending()','!xemu_doa3_motion_pending()'),
        'retain-after-ready':prefix.replace(after,'').replace('    if (ready_motion_action !=',after+'\n    if (ready_motion_action !='),
        'retained-hook-after-copy':prefix.replace('if (ready_motion_action != READY_MOTION_PRE_COMMITTED_FIX)','if (true)'),
        'lose-retry-local-skip':prefix.replace('ready_motion_action == READY_MOTION_PRE_RETRY_READ','false')}
    if has_file_entry:
        mutants['file-hook-omitted'] = prefix.replace('    doa3_file_entry(cpu, pc);', '')
        mutants['file-hook-after-ready'] = prefix.replace('    doa3_file_entry(cpu, pc);', '').replace(
            '    unsigned ready_motion_action = ready_motion_commit_pre(cpu, pc);',
            '    unsigned ready_motion_action = ready_motion_commit_pre(cpu, pc);\n    doa3_file_entry(cpu, pc);')
    if has_ngb_ram_entry:
        call='    xemu_ngb_ram_apply(cpu,pc);'
        mutants['ngb-ram-hook-omitted']=prefix.replace(call,'')
        mutants['ngb-ram-hook-after-file']=prefix.replace(call,'').replace('    doa3_file_entry(cpu, pc);','    doa3_file_entry(cpu, pc);\n'+call)
    if has_ngb_entry:
        gate = 'pc == NGB_FAST_IO_ENTRY && ngb_fast_io && ngb_fast_io_media'
        assert gate in prefix
        mutants['ngb-gate-omitted'] = prefix.replace('if ('+gate+')', 'if (true)')
        mutants['ngb-wrong-entry'] = prefix.replace('pc == NGB_FAST_IO_ENTRY', 'pc == DOA3_EXPANSION_ENTRY')
        mutants['ngb-media-bypassed'] = prefix.replace(' && ngb_fast_io_media', '')
        mutants['ngb-off-bypassed'] = prefix.replace(' && ngb_fast_io &&', ' &&')
    assert all(value!=prefix for value in mutants.values())
    for name,code in [('actual',prefix)]+list(mutants.items()):
        path = work / (name+'.c')
        path.write_text(fixture + code + checks)
        exe = path.with_suffix('')
        subprocess.run(cc + ['-std=c11','-O2','-Wall','-Wextra','-Werror',
            '-Wno-unused-function','-I'+str(root),*flags,str(path),'-o',str(exe)],check=True)
        result = subprocess.run([str(exe)],capture_output=True,timeout=30)
        if name!='actual':
            assert result.returncode != 0 and b'assert' in result.stderr.lower(), result
        else:
            assert result.returncode == 0, result.stderr
ngb_note = 'NGB OFF/media/entry/source exclusion, ' if has_ngb_entry else 'legacy revision excludes NGB checks, '
print('PASS actual startup/loading dispatch: original DOA3 FastIO checks, '+ngb_note+
      'file-hook precedence/exit, retained-first/copy-skip/retry; '+str(len(mutants))+' assertion mutants rejected')
