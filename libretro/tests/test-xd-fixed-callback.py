#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Execute cold fixed-slot callbacks and actual current-jump reset/unlink."""
from pathlib import Path
import os,platform,shlex,subprocess,sys,tempfile
r=Path(sys.argv[1]).resolve();cc=shlex.split(sys.argv[2] if len(sys.argv)>2 else 'cc')
if platform.system()!='Linux' or platform.machine()!='x86_64':
 print('SKIP: fixed callback native execution requires x86-64 Linux')
 sys.exit(0)
import resource
resource.setrlimit(resource.RLIMIT_CORE,(0,0))
def function(path,start):
 s=(r/path).read_text();a=s.index(start);end=s.index('{',a)+1;depth=1
 while depth:depth+=(s[end]=='{')-(s[end]=='}');end+=1
 return s[a:end]
links='\n'.join(function(path,start) for path,start in [
 ('accel/tcg/xd-glue.c','static uint32_t xd_block_pc('),
 ('accel/tcg/xd-glue.c','static uint8_t *xd_chain_at('),
 ('accel/tcg/xd-glue.c','void xd_chain('),
 ('accel/tcg/tb-maint.c','void tb_reset_jump('),
 ('accel/tcg/tb-maint.c','static inline void tb_jmp_unlink('),
 ('accel/tcg/cpu-exec.c','static inline void tb_add_jump(')])
here=r/'libretro/tests';source=(here/'test-xd-translate.c').read_text()
source=source[:source.index('    for (n = 0; n < sizeof(xd_cases)')]
source+='    (void)n;(void)total;(void)skipped;(void)fp_total;(void)bailed;(void)host_daz;(void)iters;return fixed_tests(cfg);\n}\n'
source=source.replace('#if defined(__SANITIZE_ADDRESS__)',
 '#ifndef __has_feature\n#define __has_feature(x) 0\n#endif\n#if defined(__SANITIZE_ADDRESS__) || __has_feature(address_sanitizer)')
source=source.replace('static void run32(void)','__attribute__((noinline,no_sanitize("address","undefined"))) static void run32(void)')
fixture=(here/'test-xd-fixed-callback.c').read_text().replace('/* LINK_PRODUCTION */',links)
source=source.replace('int main(int argc, char **argv)',fixture+'\nint main(int argc, char **argv)')
production=(r/'target/i386/direct/xd-translate.c').read_text()
with tempfile.TemporaryDirectory(prefix='xd-fixed-recovery-') as d:
 p=Path(d);(p/'xd-cases.h').write_text('typedef struct XDCase {const char*name;unsigned len;unsigned char code[48];}XDCase;\n')
 args=cc+['-O1','-g','-Wall','-Wextra','-Werror','-Wno-unused-function','-Wno-unused-parameter','-I'+str(r/'target/i386/direct'),'-I'+str(p)]+shlex.split(os.environ.get('XD_CFLAGS','-fsanitize=address,undefined -fno-sanitize-recover=all'))
 def build(text,body=source):
  (p/'candidate.c').write_text(text);(p/'test.c').write_text(body)
  subprocess.run(args+[str(p/'test.c'),str(p/'candidate.c'),'-o',str(p/'test')],check=True)
 build(production);subprocess.run([str(p/'test')],check=True,timeout=120)
 a=production.index('            /* This way out is not to one');b=production.index('\n        } else {',a)
 cold=production[a:b]
 native_continuation=source.replace('assert(at+4+rel==from->tc.ptr+from->jmp_reset_offset[slot]);',
   '(void)rel; /* Negative must reach the actual emitted continuation. */')
 mutants={
  'wrong fixed slot':(production[:a]+cold.replace('e32(e, (unsigned int)lv[i].slot);','e32(e, XD_LEFT_COMPUTED);')+production[b:],source),
  'cold budget not published':(production[:a]+cold.replace('e_budget_publish(e);','/* missing */')+production[b:],source),
  'cold budget not reloaded':(production[:a]+cold.replace('e_budget_reload(e);','/* missing */')+production[b:],source),
  'wrong Windows third argument':(production[:a]+cold.replace('e8(e, 0x41); e8(e, 0xB8);','e8(e, 0x41); e8(e, 0xB9);')+production[b:],source),
  'warm path calls callback':(production[:a]+cold.replace('e8(e, 0x75);','e8(e, 0x74);',1)+production[b:],source),
  'future jump not reset':(production,native_continuation.replace('tb_set_jmp_target(tb, n, addr);','(void)addr; /* lost reset */')),
  'source replay after callback':(production,native_continuation.replace('tb_set_jmp_target(tb, n, addr);','(void)addr; tb_set_jmp_target(tb, n, (uintptr_t)tb->tc.ptr);')),
 }
 for name,(text,body) in mutants.items():
  assert text!=production or body!=source,name;build(text,body)
  result=subprocess.run([str(p/'test')],stdout=subprocess.PIPE,stderr=subprocess.STDOUT,timeout=120)
  expected=b'Assertion' in result.stdout or (b'AddressSanitizer' in result.stdout and b'SEGV' in result.stdout)
  assert result.returncode and expected,(name,result.stdout)
  print('Required negative rejected:',name,flush=True)
