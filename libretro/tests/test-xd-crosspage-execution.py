#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Actual generated crossing MOV/FMUL vs independent 32-bit processor oracle.

Reuses existing test support read-only; does not change/run the old corpus.
Transport/fetch/SMC ownership is tested separately, not implied by this test.
"""
import os,platform,shlex,subprocess,sys,tempfile
from pathlib import Path
r=Path(sys.argv[1]).resolve();cc=shlex.split(sys.argv[2] if len(sys.argv)>2 else 'cc')
if platform.system()!='Linux' or platform.machine()!='x86_64':
    print('crosspage execution requires x86-64 Linux compatibility-mode oracle');sys.exit(0)
import resource
resource.setrlimit(resource.RLIMIT_CORE,(0,0))
here=r/'libretro/tests';source=(here/'test-xd-translate.c').read_text()
source=source.replace('#if defined(__SANITIZE_ADDRESS__)',
    '#ifndef __has_feature\n#define __has_feature(x) 0\n#endif\n#if defined(__SANITIZE_ADDRESS__) || __has_feature(address_sanitizer)')
# The compatibility trampoline explicitly switches to the low guest stack.
# Isolate that assembly boundary from ASan's instrumented C frame; the actual
# translator, generated-code callbacks and comparisons remain instrumented.
source=source.replace('static void run32(void)',
    '__attribute__((noinline,no_sanitize("address","undefined"))) static void run32(void)')
source=source[:source.index('    /* A block that leaves XD_LEAVES')]
source+='    printf("CROSSPAGE_EXEC_PASS cuts=8 executions=%u original32bit=exact\\n",total);return 0;\n}\n'
source=source.replace('#define CODE_PC    (LOW_BASE + 0x1000u)',
    'static uint32_t xd_cross_pc=LOW_BASE+0x1000u;\n#define CODE_PC xd_cross_pc')
source=source.replace('int main(int argc, char **argv)',(here/'test-xd-crosspage-execution.c').read_text()+'\nint main(int argc, char **argv)')
source=source.replace('        const XDCase *c = &xd_cases[n];','        cross_case(n);\n        const XDCase *c = &xd_cases[n];')
source=source.replace('            init.eflags = 0x202',
    '            if(n<2)init.regs[0]=DATA+0x400+(rnd()&0xfc);\n            init.eflags = 0x202')
source=source.replace('b.max_insns = XD_MAX_INSNS;','b.max_insns = 1;')
source=source.replace('b.code_len = c->len + 5;','b.code_len = c->len;')
source=source.replace('            got = xd_translate(&cfg, &b);',
    '            cross_ordinary_identity(&cfg,&b);\n            got = xd_translate(&cfg, &b);')
source=source.replace('unsigned n, total = 0, skipped = 0, fp_total = 0, bailed = 0;',
    'unsigned n, total = 0, skipped = 0, fp_total = 0, bailed = 0;\n    (void)skipped;(void)fp_total;(void)bailed;')
rows=[]
for n in range(8):
    code=[0x89,0x50,0x24] if n<2 else [0xd8,0x0c,0x85,0x48,0xf5,0x1b,0]
    rows.append('{"hot%d",\'%s\',1,%d,0,0,0x8d5,{%s}}'%(n,'m' if n<2 else 'f',len(code),','.join(map(str,code))))
header='typedef struct XDCase {const char*name;char profile;unsigned char insns,len,leaves,rep;unsigned flags_mask;unsigned char code[48];} XDCase;\nstatic const XDCase xd_cases[]={'+','.join(rows)+'};\n'
with tempfile.TemporaryDirectory(prefix='xd-crosspage-execution-') as d:
    p=Path(d);(p/'test.c').write_text(source);(p/'xd-cases.h').write_text(header)
    args=cc+['-O1','-g','-Wall','-Wextra','-Werror','-Wno-unused-function','-I'+str(r/'target/i386/direct'),'-I'+str(p)]
    args+=shlex.split(os.environ.get('XD_CFLAGS','-fsanitize=undefined'))
    # an ordinary block is as without the lookup at a page's end
    baseline=(r/'target/i386/direct/xd-translate.c').read_text()
    rule='int boundary_lookup = e_boundary_lookup(e, pc);'
    assert baseline.count(rule)==1
    baseline=baseline.replace(rule,'int boundary_lookup = 0; (void)e_boundary_lookup;')
    (p/'parent.c').write_text(baseline)
    renames=['-D'+n+'=parent_'+n for n in ('xd_translate','xd_emit_thunks','xd_insn_len','xd_fault_fix','xd_host_reg','xd_first_insn_probe')]
    subprocess.run(args+renames+['-c',str(p/'parent.c'),'-o',str(p/'parent.o')],check=True)
    subprocess.run(args+[str(p/'test.c'),str(r/'target/i386/direct/xd-translate.c'),str(p/'parent.o'),'-o',str(p/'test')],check=True)
    subprocess.run([str(p/'test'),os.environ.get('XD_ITERS','192')],check=True,timeout=120)
