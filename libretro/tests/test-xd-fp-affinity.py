#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Compile actual advisory learner functions; no emulator or GPU required."""
from pathlib import Path
import os,re,shlex,subprocess,sys,tempfile
r=Path(sys.argv[1]).resolve()
cc=shlex.split(sys.argv[2] if len(sys.argv)>2 else 'cc')
s=(r/'accel/tcg/xd-glue.c').read_text()
def fn(name):
 m=re.search(r'^(?:static )?(?:void|bool|int|unsigned|uint32_t) '+name+r'\(',s,re.M)
 assert m,name
 end=s.index('{',m.start())+1; depth=1
 while depth:
  depth+=(s[end]=='{')-(s[end]=='}'); end+=1
 return s[m.start():end]
header=(r/'hw/xbox/xbe-runtime.h').read_text()
a=header.index('static inline bool xemu_doa3_file_pc(');b=header.index('\n}',a)+2
file_predicate=header[a:b]
body=s[s.index('#define XD_SITES'):s.index('static unsigned xd_site_slot')]
body=file_predicate+'\n'+body
body+='\n'+'\n'.join(fn(n) for n in ('xd_site_slot','xd_site_page_only','xd_site_stop','xd_site_hit','xd_site_fp_affinity','xd_block_pc','xd_left','xd_left_by_lookup','xd_bail','xd_block_done'))
# Bind recycling/translation provenance to the actual production initializers.
assert 'tb->xd_fp = b->has_fp;' in s
assert 'tb->xd_fp = 0;' in (r/'accel/tcg/translate-all.c').read_text()
code=Path(__file__).with_suffix('.c').read_text().replace('/* PRODUCTION */',body)
guard='if (tb->xd_fp || env_cpu(env)->neg.xd_fp_left ||\n        xd_site_fp_affinity(xd_block_pc(tb)))'
with tempfile.TemporaryDirectory(prefix='xd-fp-affinity-') as d:
 p=Path(d); src=p/'test.c'; exe=p/'test'
 args=cc+['-O1','-g','-Wall','-Wextra','-Werror']+shlex.split(os.environ.get('XD_CFLAGS','-fsanitize=address,undefined -fno-sanitize-recover=all'))
 def run(text):
  src.write_text(text); subprocess.run(args+[str(src),'-o',str(exe)],check=True)
  return subprocess.run([str(exe)],stdout=subprocess.PIPE,stderr=subprocess.STDOUT,timeout=30)
 result=run(code); assert result.returncode==0,result.stdout; print(result.stdout.decode(),end='')
 for name,old,new in (
  ('lost affinity','tb->xd_fp = 1;','/* lost affinity */'),
  ('all integer blocks sticky',guard, 'if (1)'),
  ('invalid block learns','if (tb_cflags(tb) & CF_INVALID)', 'if (0)'),
  ('integer revisit clears',guard, 'if ((tb->xd_fp = 0) || env_cpu(env)->neg.xd_fp_left)'),
  ('countdown not replenished','stl_le_p(meta + 8, XD_LEAVES);','stl_le_p(meta + 8, 0);'),
  ('refused block not marked','tb->xd_fp = xd_stopped_page;','/* unmarked */'),
  ('fault threshold bypass','++xd_sites[i].n >= XD_SITE_MAX','++xd_sites[i].n >= XD_SITE_MAX + 1')):
  assert old in code,name
  result=run(code.replace(old,new)); assert result.returncode and b'Assertion' in result.stdout,(name,result.stdout)
  print('Required negative rejected:',name)
