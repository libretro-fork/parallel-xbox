#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
from pathlib import Path
import os,shlex,subprocess,tempfile
r=Path(__file__).resolve().parents[2];s=(r/'accel/tcg/xd-glue.c').read_text()
def function(name):
 a=s.index(name);a=s.rfind('\n',0,a)+1;b=s.index('{',a);depth=1;e=b+1
 while depth:depth+=(s[e]=='{')-(s[e]=='}');e+=1
 return s[a:e]
context=function('static bool xd_site_context(')
prepare=function('bool xd_block_prepare(')
# Execute the complete actual initial-admission prefix. Later emitter setup
# is intentionally outside this fixture, not modeled as a successful block.
prepare=prepare[:prepare.index('    /* the mirror has one set')]
prepare=prepare.replace('xd_block_prepare(','xd_block_prepare_admission(',1)+'    (void)idx; return true;\n}'
guard='xemu_doa3_retain_hooks &&'
assert guard in context and guard in prepare
# The runtime helper being preserved must still cover these exact three PCs.
t=(r/'target/i386/tcg/translate.c').read_text()
for pc in ['0x7e720','0x7e7aa','0x7e030']:assert 'db->pc_first == '+pc in t
runtime=(r/'hw/xbox/xbe-runtime.c').read_text();start=runtime.index('static void doa3_retain_set_hooks(bool enabled)\n{');end=runtime.index('\n}',start)
assert 'tb_flush__exclusive_or_serial()' in runtime[start:end]
variants=[('positive',context+'\n'+prepare,False),
 ('remove-recovery-gate',context.replace(guard,'false &&',1)+'\n'+prepare,True),
 ('remove-prepare-gate',context+'\n'+prepare.replace(guard,'false &&',1),True)]
with tempfile.TemporaryDirectory() as td:
 p=Path(td)
 for cc in shlex.split(os.environ.get('TEST_COMPILERS','gcc clang')):
  for name,body,negative in variants:
   (p/'retained-hook-policies.inc').write_text(body);exe=p/'test'
   subprocess.run([cc,'-O1','-g','-Wall','-Wextra','-Werror','-Wno-unused-parameter','-fsanitize=address,undefined','-fno-sanitize-recover=all','-I'+str(p),str(r/'libretro/tests/test-xd-retained-hooks.c'),'-o',str(exe)],check=True)
   z=subprocess.run([str(exe)],capture_output=True,text=True);assert (z.returncode!=0)==negative,(name,z.returncode,z.stdout,z.stderr)
   print(cc,name,'killed' if negative else z.stdout.strip(),flush=True)
