#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Actual code-admission/remap and SMC functions, independent byte oracle."""
from pathlib import Path
import os,re,shlex,subprocess,sys,tempfile
r=Path(sys.argv[1]).resolve();cc=shlex.split(sys.argv[2] if len(sys.argv)>2 else 'cc')
if os.name!='nt':
 import resource
 resource.setrlimit(resource.RLIMIT_CORE,(0,0))
def function(s,name):
 m=re.search(r'^(?:static )?(?:bool|int|tb_page_addr_t) '+name+r'\(',s,re.M);assert m,name
 end=s.index('{',m.start())+1;depth=1
 while depth:depth+=(s[end]=='{')-(s[end]=='}');end+=1
 return s[m.start():end]
tlb=(r/'accel/tcg/cputlb.c').read_text();execution=(r/'accel/tcg/cpu-exec.c').read_text()
body=function(tlb,'xd_tlb_probe')+'\n'+function(tlb,'get_page_addr_code_hostp')+'\n'+function(execution,'tb_lookup_cmp')
code=Path(__file__).with_suffix('.c').read_text().replace('/* PRODUCTION */',body)
# Reuse the old fixture's independent PHYSICAL-BYTE oracle; specialize inputs,
# not the production invalidator or its overlap formula, to our exact hot cuts.
smc=(r/'libretro/tests/test-tb-store-overlap.c').read_text()
s=(r/'accel/tcg/tb-maint.c').read_text();a=s.index('static void\ntb_invalidate_phys_page_range__locked');b=s.index('\n/*',a+15);a=s.index('static bool tb_overlaps')
n=s.index('static inline void tb_range_on_page')
smc=smc.replace('/* PRODUCTION */',s[n:s.index('\n/*',n)]+'\n'+s[a:b])
smc=smc.replace('for (unsigned second=0; second<2; second++)','for(unsigned hot=0;hot<8;hot++)\n    for (unsigned second=0; second<2; second++)')
smc=smc.replace('blocks[0]=(TranslationBlock){{0x1ff0,0x9000},32,single?1:8,0};',
    'blocks[0]=(TranslationBlock){{0x2000-(hot<2?hot+1:hot-1),0x9000},hot<2?3:7,single?1:8,0};')
with tempfile.TemporaryDirectory(prefix='xd-crosspage-ownership-') as d:
 p=Path(d);args=cc+['-O1','-g','-D_GNU_SOURCE','-Wall','-Wextra','-Werror','-Wno-unused-parameter','-Wno-sign-compare']+shlex.split(os.environ.get('XD_CFLAGS','-fsanitize=address,undefined -fno-sanitize-recover=all'))
 for name,text in (('ownership',code),('smc',smc)):
  (p/(name+'.c')).write_text(text)
  subprocess.run(args+[str(p/(name+'.c')),'-o',str(p/name)],check=True)
  subprocess.run([str(p/name)],check=True,timeout=60)
 for name,text,old,new in (
  ('lost_subpage_guard',code,'full->lg_page_size < TARGET_PAGE_BITS','false'),
  ('lost_remap_guard',code,'tb_phys_page1 == phys_page1','tb_phys_page1 == phys_page1 || true'),
  ('faulting_optional_probe',code,'access_type, mmu_idx, true,','access_type, mmu_idx, false,'),
  ('wrong_second_SMC_extent',smc,'*start = tb_page_addr1(tb);','*start = tb_page_addr0(tb);')):
  assert old in text,name
  src=p/(name+'.c');src.write_text(text.replace(old,new))
  subprocess.run(args+[str(src),'-o',str(p/name)],check=True)
  result=subprocess.run([str(p/name)],stdout=subprocess.PIPE,stderr=subprocess.STDOUT,timeout=60)
  assert result.returncode and b'Assertion' in result.stdout,(name,result.stdout)
  print('Required negative rejected:',name,flush=True)
