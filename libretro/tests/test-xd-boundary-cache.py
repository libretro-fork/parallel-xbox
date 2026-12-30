#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Actual bounded static-exit policy; original corpus stays unchanged."""
from pathlib import Path
import os,platform,shlex,subprocess,sys,tempfile
r=Path(sys.argv[1]).resolve();cc=shlex.split(sys.argv[2] if len(sys.argv)>2 else 'cc')
if platform.system()!='Linux' or platform.machine()!='x86_64':
 print('SKIP: boundary-cache native execution requires x86-64 Linux')
 sys.exit(0)
import resource
resource.setrlimit(resource.RLIMIT_CORE,(0,0))
here=r/'libretro/tests';source=(here/'test-xd-translate.c').read_text()
source=source[:source.index('    for (n = 0; n < sizeof(xd_cases)')]
source+='    (void)n;(void)total;(void)skipped;(void)fp_total;(void)bailed;(void)host_daz;(void)iters;return policy_tests(cfg);\n}\n'
source=source.replace('#define CODE_PC    (LOW_BASE + 0x1000u)','#define CODE_PC (LOW_BASE+0x9000u)')
source=source.replace('XD_RET_IDS + 1 + 4 * 16]','XD_RET_IDS + 1 + 4 * 256]')
source=source.replace('#if defined(__SANITIZE_ADDRESS__)',
 '#ifndef __has_feature\n#define __has_feature(x) 0\n#endif\n#if defined(__SANITIZE_ADDRESS__) || __has_feature(address_sanitizer)')
source=source.replace('static void run32(void)','__attribute__((noinline,no_sanitize("address","undefined"))) static void run32(void)')
source=source.replace('static unsigned fp_fills, fp_spills;','static unsigned fp_fills, fp_spills;\nstatic unsigned policy_final,policy_handoff_spills,policy_final_spills,policy_have_spill;')
source=source.replace('    fp_spills++;','    fp_spills++;policy_have_spill=1;if(policy_final)policy_final_spills++;else policy_handoff_spills++;')
source=source.replace('memcpy(fp_area.image, fx_init, 512);','memcpy(fp_area.image, policy_have_spill?fx_block:fx_init, 512);')
source=source.replace('int main(int argc, char **argv)',(here/'test-xd-boundary-cache.c').read_text()+'\nint main(int argc, char **argv)')
production=(r/'target/i386/direct/xd-translate.c').read_text()
# every static exit but those of the rule is as without it
rule='int boundary_lookup = e_boundary_lookup(e, pc);'
assert production.count(rule)==1
baseline=production.replace(rule,'int boundary_lookup = 0; (void)e_boundary_lookup;')
with tempfile.TemporaryDirectory(prefix='xd-boundary-cache-') as d:
 p=Path(d);(p/'test.c').write_text(source);(p/'parent.c').write_text(baseline)
 (p/'xd-cases.h').write_text('typedef struct XDCase {const char*name;unsigned len;unsigned char code[48];}XDCase;\n')
 args=cc+['-O1','-g','-Wall','-Wextra','-Werror','-Wno-unused-function','-Wno-unused-parameter','-I'+str(r/'target/i386/direct'),'-I'+str(p)]+shlex.split(os.environ.get('XD_CFLAGS','-fsanitize=address,undefined -fno-sanitize-recover=all'))
 renames=['-D'+n+'=parent_'+n for n in ('xd_translate','xd_emit_thunks','xd_insn_len','xd_fault_fix','xd_host_reg','xd_first_insn_probe')]
 subprocess.run(args+renames+['-c',str(p/'parent.c'),'-o',str(p/'parent.o')],check=True)
 def build(text):
  (p/'candidate.c').write_text(text)
  subprocess.run(args+[str(p/'test.c'),str(p/'candidate.c'),str(p/'parent.o'),'-o',str(p/'test')],check=True)
 build(production)
 subprocess.run([str(p/'test')],check=True,timeout=60)
 a=production.index('static int e_leave_r10(');b=production.index('\n/*',a)
 computed=production[a:b]
 mutants={
  'old static route loses warm hit':production.replace(rule,'int boundary_lookup = 0;'),
  'legal edge target changed':production.replace(rule,'int boundary_lookup = e->b->ret_cache && (pc & 0xFFFu) > 0xFF1u;'),
  'retcache disabled changed':production.replace('if (!b->ret_cache || pc < b->pc','if (pc < b->pc'),
  'partial loan overread':production.replace('avail > b->code_len - offset','0'),
  'miss flags not restored':production[:a]+computed.replace('e_flags_restore(e);','/* not restored */',1)+production[b:],
  'flags not handed over':production.replace('    e_flags_save(e);    /* XD_FLAGS_SIZE bytes: the third way in */','    e8(e, 0x49); e8(e, 0x89); e8(e, 0xC0); e8(e, 0x9F); e8(e, 0x0F); e8(e, 0x90); e8(e, 0xC0); e8(e, 0xB4); e8(e, 0x02);'),
  'index unlike the caller\'s':production.replace('e32(e, ((1u << e->cfg->ret_cache_bits) - 1) << 2);','e32(e, ((1u << e->cfg->ret_cache_bits) - 1));')}
 for name,text in mutants.items():
  assert text!=production,name;build(text)
  result=subprocess.run([str(p/'test')],stdout=subprocess.PIPE,stderr=subprocess.STDOUT,timeout=60)
  expected=(b'Assertion' in result.stdout or b'policy kind' in result.stdout)
  if name=='partial loan overread':
   expected=expected or (b'AddressSanitizer' in result.stdout and
       (b'xd_get8' in result.stdout or b'xd_decode_internal' in result.stdout))
  assert result.returncode and expected,(name,result.stdout)
  print('Required negative rejected:',name,flush=True)
