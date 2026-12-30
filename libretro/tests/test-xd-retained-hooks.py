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
header=(r/'hw/xbox/xbe-runtime.h').read_text()
a=header.index('static inline bool xemu_doa3_file_pc(');b=header.index('\n}',a)+2
predicate=header[a:b]
stop=function('static unsigned xd_site_slot(')+'\n'+function('static bool xd_site_page_only(')+'\n'+function('static int xd_site_stop(')
guard='xemu_doa3_retain_hooks &&'
assert guard in context and guard in prepare
# The runtime helper being preserved must still cover these exact three PCs.
t=(r/'target/i386/tcg/translate.c').read_text()
for pc in ['0x7e720','0x7e7aa','0x7e030']:assert 'db->pc_first == '+pc in t
runtime=(r/'hw/xbox/xbe-runtime.c').read_text();start=runtime.index('static void doa3_retain_set_hooks(bool enabled)\n{');end=runtime.index('\n}',start)
assert 'tb_flush__exclusive_or_serial()' in runtime[start:end]
# Execute the actual TCG start OR-condition and actual split operation.
a=t.index('    if (xemu_doa3_file_pc(db->pc_first) ||');b=t.index('\n    }',a)+6
start=t[a:b]
a=t.index('    if (dc->base.is_jmp == DISAS_NEXT && (xemu_doa3_file_pc(dc->base.pc_next) || xemu_ngb_ram_hook_pc(dc->base.pc_next)))');b=t.index('\n    }',a)+6
split=t[a:b]
tcg='static void actual_tb_start(uint64_t pc) { DisasContext value={{pc}}; TestDisasBase *db=&value.base; eip_update_count=0;\n'+start+'\n}\n'
tcg+='static int actual_split(uint64_t pc,int state) { struct {struct {int is_jmp;uint64_t pc_next;}base;}value={{state,pc}},*dc=&value;\n'+split+'\nreturn dc->base.is_jmp;\n}\n'
ngb_source=(r/'patches/ngb/xemu-ngb-ram-runtime.inc').read_text()
original_source=s;s=ngb_source
ngb_predicates=function('bool xemu_ngb_ram_hook_pc(')+'\n'+function('bool xemu_ngb_ram_direct_block(')
s=original_source
body=ngb_predicates+'\n'+predicate+'\n'+stop+'\n'+context+'\n'+prepare+'\n'+tcg
positive_body=body
variants=[('positive',body,False),
 ('remove-common-live-eip',body.replace('gen_update_eip_cur(container_of(db, DisasContext, base));','(void)gen_update_eip_cur;',1),True),
 ('remove-ngb-recovery-gate',body.replace('!xemu_ngb_ram_direct_block(pc) && ','',1),True),
 ('remove-ngb-prepare-gate',body.replace('xemu_ngb_ram_direct_block(pc) || ','',1),True),
 ('remove-ngb-tcg-start',body.replace(' || xemu_ngb_ram_hook_pc(db->pc_first)','',1),True),
 ('remove-ngb-tcg-split',body.replace(' || xemu_ngb_ram_hook_pc(dc->base.pc_next)','',1),True),
 ('remove-recovery-gate',body.replace(guard,'false &&',1),True),
 ('remove-prepare-gate',body.replace(prepare,prepare.replace(guard,'false &&',1),1),True),
 ('remove-file-recovery-gate',body.replace('!xemu_doa3_file_pc(pc) && xd_active','xd_active',1),True),
 ('remove-file-prepare-gate',body.replace('if (xemu_ngb_ram_direct_block(pc) || xemu_doa3_file_pc(pc)) return false;','if (xemu_ngb_ram_direct_block(pc)) return false;',1),True),
 ('remove-file-stop-gate',body.replace('if (xemu_doa3_file_pc(pc)) return 1;','if (false) return 1;',1),True),
 ('duplicate-tcg-helper',body.replace('gen_helper_xemu_xbe_runtime(tcg_env, tcg_constant_tl(db->pc_first));','gen_helper_xemu_xbe_runtime(tcg_env, tcg_constant_tl(db->pc_first)); gen_helper_xemu_xbe_runtime(tcg_env, tcg_constant_tl(db->pc_first));',1),True),
 ('remove-tcg-split',body.replace('dc->base.is_jmp = DISAS_TOO_MANY;','dc->base.is_jmp = DISAS_NEXT;',1),True)]
with tempfile.TemporaryDirectory() as td:
 p=Path(td)
 for cc in shlex.split(os.environ.get('TEST_COMPILERS','gcc clang')):
  for name,body,negative in variants:
   if negative:assert body!=positive_body,('mutant did not alter source',name)
   (p/'retained-hook-policies.inc').write_text(body);exe=p/'test'
   subprocess.run([cc,'-O1','-g','-Wall','-Wextra','-Werror','-Wno-unused-parameter','-fsanitize=address,undefined','-fno-sanitize-recover=all','-I'+str(p),str(r/'libretro/tests/test-xd-retained-hooks.c'),'-o',str(exe)],check=True)
   z=subprocess.run([str(exe)],capture_output=True,text=True)
   assert (z.returncode!=0 and 'Assertion' in z.stdout+z.stderr) if negative else z.returncode==0,(name,z.returncode,z.stdout,z.stderr)
   print(cc,name,'killed' if negative else z.stdout.strip(),flush=True)
