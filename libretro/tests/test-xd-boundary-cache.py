#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Actual bounded static-exit policy; original corpus stays unchanged."""
from pathlib import Path
import os,platform,shlex,subprocess,sys,tempfile
def git_directory(root):
    marker = root / '.git'
    if marker.is_dir():
        return str(marker)
    text = marker.read_text().strip()
    assert text.startswith('gitdir:'), 'invalid Git worktree marker'
    directory = text.split(':', 1)[1].strip()
    if os.name != 'nt' and len(directory) > 2 and directory[1] == ':':
        directory = '/mnt/' + directory[0].lower() + directory[2:].replace('\\', '/')
    path = Path(directory)
    if not path.is_absolute():
        path = root / path
    return str(path.resolve())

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
gd=git_directory(r)
baseline=subprocess.check_output(['git','--git-dir',gd,'--work-tree',str(r),'show','11cf9c1713c:target/i386/direct/xd-translate.c'],text=True)
# (since then the table's second half has key words of its own)
word='(unsigned int)(-8 * (e->b->ret_id + 1))'
half=baseline.index(word,baseline.index('16u << e->cfg->ret_cache_bits'))
baseline=baseline[:half]+word.replace('(e->b','(XD_RET_IDS + e->b')+baseline[half+len(word):]
production=(r/'target/i386/direct/xd-translate.c').read_text()
with tempfile.TemporaryDirectory(prefix='xd-boundary-cache-') as d:
 p=Path(d);(p/'test.c').write_text(source);(p/'parent.c').write_text(baseline)
 (p/'xd-cases.h').write_text('typedef struct XDCase {const char*name;unsigned len;unsigned char code[48];}XDCase;\n')
 args=cc+['-O1','-g','-Wall','-Wextra','-Werror','-Wno-unused-function','-Wno-unused-parameter','-I'+str(r/'target/i386/direct'),'-I'+str(p)]+shlex.split(os.environ.get('XD_CFLAGS','-fsanitize=address,undefined -fno-sanitize-recover=all'))
 renames=['-D'+n+'=parent_'+n for n in ('xd_translate','xd_emit_thunks','xd_insn_len','xd_fault_fix','xd_host_reg')]
 subprocess.run(args+renames+['-c',str(p/'parent.c'),'-o',str(p/'parent.o')],check=True)
 def build(text):
  (p/'candidate.c').write_text(text)
  subprocess.run(args+[str(p/'test.c'),str(p/'candidate.c'),str(p/'parent.o'),'-o',str(p/'test')],check=True)
 build(production)
 subprocess.run([str(p/'test')],check=True,timeout=60)
 rule='int boundary_lookup = e_boundary_lookup(e, pc);'
 assert rule in production
 a=production.index('static int e_leave_r10(');b=production.index('\n/*',a)
 computed=production[a:b]
 mutants={
  'old static route loses warm hit':production.replace(rule,'int boundary_lookup = 0;'),
  'legal edge target changed':production.replace(rule,'int boundary_lookup = e->b->ret_cache && (pc & 0xFFFu) > 0xFF1u;'),
  'retcache disabled changed':production.replace('if (!b->ret_cache || pc < b->pc','if (pc < b->pc'),
  'partial loan overread':production.replace('avail > b->code_len - offset','0'),
  'warm hit flags not restored':production[:a]+computed.replace('e_flags_restore(e);','/* not restored */',1)+production[b:]}
 for name,text in mutants.items():
  assert text!=production,name;build(text)
  result=subprocess.run([str(p/'test')],stdout=subprocess.PIPE,stderr=subprocess.STDOUT,timeout=60)
  expected=(b'Assertion' in result.stdout or b'policy kind' in result.stdout)
  if name=='partial loan overread':
   expected=expected or (b'AddressSanitizer' in result.stdout and
       (b'xd_get8' in result.stdout or b'xd_decode_internal' in result.stdout))
  assert result.returncode and expected,(name,result.stdout)
  print('Required negative rejected:',name,flush=True)
