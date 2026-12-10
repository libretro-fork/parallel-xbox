#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Compile actual cross-page source helpers with bounded map/lock transport."""
from pathlib import Path
import os,re,shlex,subprocess,sys,tempfile
r=Path(sys.argv[1]).resolve();cc=shlex.split(sys.argv[2] if len(sys.argv)>2 else 'cc')
if os.name!='nt':
 import resource
 resource.setrlimit(resource.RLIMIT_CORE,(0,0))
s=(r/'accel/tcg/translate-all.c').read_text()
def function(name):
 m=re.search(r'^static (?:void|int) '+name+r'\(',s,re.M);assert m,name
 end=s.index('{',m.start())+1;depth=1
 while depth:depth+=(s[end]=='{')-(s[end]=='}');end+=1
 return s[m.start():end]
code=Path(__file__).with_suffix('.c').read_text().replace('/* PRODUCTION */',function('xd_drop_code_page1')+'\n'+function('xd_gen_code_cross_page'))
with tempfile.TemporaryDirectory(prefix='xd-crosspage-fetch-') as d:
 p=Path(d);(p/'test.c').write_text(code)
 args=cc+['-O1','-g','-D_GNU_SOURCE','-Wall','-Wextra','-Werror','-Wno-unused-function','-I'+str(r/'target/i386/direct')]+shlex.split(os.environ.get('XD_CFLAGS','-fsanitize=address,undefined -fno-sanitize-recover=all'))
 subprocess.run(args+['-c',str(r/'target/i386/direct/xd-translate.c'),'-o',str(p/'translate.o')],check=True)
 def build(text):
  (p/'test.c').write_text(text)
  subprocess.run(args+[str(p/'test.c'),str(p/'translate.o'),'-o',str(p/'test')],check=True)
 build(code)
 subprocess.run([str(p/'test')],check=True,timeout=60)
 for name,old,new in (
  ('lost second-page dependency','tb_set_page_addr1(tb, physical2);','tb_set_page_addr1(tb, -1);'),
  ('missing page lock','tb_lock_page1(tb_page_addr0(tb), physical2);',''),
  ('leaked declined dependency','tb_set_page_addr1(tb, -1);','/* leaked */'),
  ('lost restart','return restart;','return 0;'),
  ('borrowed stack code pointer','cross.code = b->code;','/* stack pointer leaked */'),
  ('wrong code hash','*hash = xxh3_64(bytes, length, 0);','*hash = 0;'),
  ('same-PFN alias accepted','if ((physical2 >> TARGET_PAGE_BITS) ==','if (false && (physical2 >> TARGET_PAGE_BITS) ==')):
  assert old in code,name
  build(code.replace(old,new))
  result=subprocess.run([str(p/'test')],stdout=subprocess.PIPE,stderr=subprocess.STDOUT,timeout=30)
  assert result.returncode and b'Assertion' in result.stdout,(name,result.stdout)
  print('Required negative rejected:',name,flush=True)
