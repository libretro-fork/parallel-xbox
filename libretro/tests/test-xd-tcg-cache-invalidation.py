#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Actual shared invalidator + TCG computed-cache publication/generation.

No QEMU transport or GPU is started. Full-machine physical alias writes are
covered separately by test-direct-crosspage-rom.py.
"""
from pathlib import Path
import os,re,shlex,subprocess,sys,tempfile
r=Path(sys.argv[1]).resolve();cc=shlex.split(sys.argv[2] if len(sys.argv)>2 else 'cc')
if os.name!='nt':
 import resource
 resource.setrlimit(resource.RLIMIT_CORE,(0,0))
def function(path,name):
 s=(r/path).read_text();m=re.search(r'^(?:static )?(?:void|int) '+name+r'\(',s,re.M);assert m,name
 end=s.index('{',m.start())+1;depth=1
 while depth:depth+=(s[end]=='{')-(s[end]=='}');end+=1
 return s[m.start():end]
body='\n'.join(function('accel/tcg/xd-glue.c',n) for n in ('xd_ret_id','xd_ret_page_mark','xd_ret_half_purge','xd_ret_cache_purge','xd_ret_cache_forget','xd_tcg_cache_put','xd_tcg_cache_forget'))
body+='\n'+function('accel/tcg/tb-maint.c','do_tb_phys_invalidate')
code=Path(__file__).with_suffix('.c').read_text(encoding='utf-8-sig').replace('/* PRODUCTION */',body)
with tempfile.TemporaryDirectory(prefix='xd-tcg-cache-invalidation-') as d:
 p=Path(d);src=p/'test.c';args=cc+['-O1','-g','-Wall','-Wextra','-Werror','-I'+str(r/'target/i386/direct')]+shlex.split(os.environ.get('XD_CFLAGS','-fsanitize=address,undefined -fno-sanitize-recover=all'))
 def build(text):
  src.write_text(text);subprocess.run(args+[str(src),'-o',str(p/'test')],check=True)
 build(code);subprocess.run([str(p/'test')],check=True,timeout=60)
 for name,old,new in (
  ('stale TCG pointer generation','        xd_ret_half_purge(1);','        /* missing TCG generation retirement */'),
  ('direct half forgotten too','        xd_ret_half_purge(1);','        xd_ret_cache_purge();'),
  ('unpublished retirement purges','== 0xFE','!= 0xFD'),
  ('invalidated publication survives','if (tb_cflags(tb) & CF_INVALID) {','if (0) {'),
  ('paired fence missing','retro_atomic_thread_fence_seq_cst();','/* missing paired fence */'),
  ('marker not published','__atomic_store_n(&tb->xd_ret, (uint8_t)0xFE, __ATOMIC_RELAXED);','/* missing publication marker */'),
  ('inactive Direct changes cache','else if (xd_active)','else if (1)'),
  ('generation wrap retains ancient key','retro_atomic_store_relaxed_64(&XD_RET_T(2 * i), 0);','/* stale generation retained */')):
  assert old in code,name;build(code.replace(old,new))
  result=subprocess.run([str(p/'test')],stdout=subprocess.PIPE,stderr=subprocess.STDOUT,timeout=60)
  assert result.returncode and b'Assertion' in result.stdout,(name,result.stdout)
  print('Required negative rejected:',name,flush=True)
