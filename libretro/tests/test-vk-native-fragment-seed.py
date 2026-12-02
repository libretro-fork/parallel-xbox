#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Actual seed parser/merge/streamed replacement over temporary real files."""
from pathlib import Path
import os,re,shlex,subprocess,sys,tempfile
from glib_fixture import compat_glib_flags
root=Path(sys.argv[1]).resolve();cc=sys.argv[2] if len(sys.argv)>2 else 'cc'
fixtures=['test-vk-native-fragment-seed.py','test-vk-native-fragment-seed.c']
introduced=[(root/'libretro/tests'/name).is_file() for name in fixtures]
runtime=[p for p in (root/'hw/xbox/nv2a/pgraph').rglob('*') if p.suffix in ('.c','.h','.inc')]
advertised=[p for p in runtime if re.search(r'\bvoid\s+vk_fragment_write\s*\(',p.read_text(encoding='utf-8'))]
if not any(introduced) and not advertised:
 history=subprocess.run(['git','log','-1','--format=%H','--',*[str(Path('libretro/tests')/name) for name in fixtures]],cwd=root,check=True,capture_output=True,text=True)
 assert not history.stdout.strip(),'Previously introduced native fragment retention contract removed'
 print('Historical revision: current-target native fragment retention not introduced')
 raise SystemExit(0)
assert all(introduced) and advertised,'Incomplete native fragment retention implementation/fixtures'
if '--scope-only' in sys.argv:
 print('Current-target native fragment retention contract present')
 raise SystemExit(0)
s=(root/'hw/xbox/nv2a/pgraph/seed.c').read_text(encoding='utf-8')
def function(text,name):
 m=re.search(r'^(?:static )?[^\n]*\b'+name+r'\([^;{]*\)\s*\{',text,re.M);assert m,name
 end=text.index('{',m.start())+1;depth=1
 while depth:depth+=(text[end]=='{')-(text[end]=='}');end+=1
 return text[m.start():end]
parts=[re.search(r'typedef struct '+n+r' \{.*?\} '+n+r';',s,re.S)[0] for n in ['SeedHeader','SeedSection']]
parts += [re.search(r'struct '+n+r' \{.*?\};',s,re.S)[0] for n in ['SeedFind','SeedRewrite']]
parts += [function(s,n) for n in ['seed_walk','seed_find_visit','seed_find_view','seed_find','pgraph_seed_read','seed_stream_write','seed_rewrite_visit','pgraph_seed_write','pgraph_seed_hash_set_new','pgraph_seed_hash_set_add','pgraph_seed_merge']]
vk=(root/'hw/xbox/nv2a/pgraph/vk/shaders.c').read_text(encoding='utf-8')
record=vk[vk.index('#define VK_FRAGMENT_DEMAND_VERSION'):vk.index('static void vk_fragment_key(')].replace('static uint64_t vk_fragment_device_generation;','')
record='static unsigned vk_fragment_count;\nstatic bool vk_fragment_dirty;\nstatic uint64_t vk_fragment_last_draw;\n'+record
record+='\n'+'\n'.join(function(vk,n) for n in ['vk_fragment_record','vk_fragment_find','vk_fragment_seed','pgraph_vk_fragment_native_draw','vk_fragment_write'])
code=Path(__file__).with_suffix('.c').read_text().replace('/* PRODUCTION */','\n'.join(parts)).replace('/* FRAGMENT */',record)
with tempfile.TemporaryDirectory(prefix='native-fragment-storage-') as d:
 p=Path(d);(p/'qemu').mkdir();(p/'qemu/osdep.h').write_text('#include <stdint.h>\n#include <stdbool.h>\n#include <stddef.h>\n#include <glib.h>\n');(p/'qemu/mstring.h').write_text('typedef struct MString MString;\n');src=p/'test.c';src.write_text(code);exe=p/('test.exe' if os.name=='nt' else 'test')
 cmd=[cc,'-O2','-g','-std=gnu11','-Wall','-Wextra','-Werror','-I'+str(p),'-I'+str(root),'-I'+str(root/'include'),str(src),*compat_glib_flags(root,cc),'-o',str(exe)]+shlex.split(os.environ.get('NATIVE_SEED_CFLAGS','-fsanitize=undefined -fsanitize-undefined-trap-on-error'))
 runner=shlex.split(os.environ.get('NATIVE_SEED_RUNNER',''))
 subprocess.run(cmd,check=True);subprocess.run(runner+[str(exe)],cwd=p,check=True,timeout=60)
 write=function(vk,'vk_fragment_write')
 controls=[
  ('old target global cap',code.replace(write,write.replace('pgraph_seed_write(PGRAPH_SEED_VK_NATIVE_FRAGMENT_DRAW,','pgraph_seed_merge(PGRAPH_SEED_VK_NATIVE_FRAGMENT_DRAW,').replace('vk_fragment_count))','vk_fragment_count, VK_FRAGMENT_DEMAND_CAP, &(unsigned){0}))'))),
  ('partial initialized history',code.replace(write,write.replace('    vk_fragment_seed();','    /* omitted current-title disk refill */'))),
  ('unknown title guard',code.replace(write,write.replace('!pgraph_seed_game_tag()', '(false && !pgraph_seed_game_tag())'))),
  ('failed write loses dirty',code.replace(write,write.replace('vk_fragment_count))','vk_fragment_count) || true)'))),
  ('observation dirty lost',code.replace('    vk_fragment_dirty = true;','    vk_fragment_dirty = false;')),
  ('unrelated sections lost',code.replace('if (sec->id == (uint32_t)w->section)', 'if (true)')),
 ]
 for name,mutant in controls:
  assert mutant!=code,name
  src.write_text(mutant);subprocess.run(cmd,check=True)
  bad=subprocess.run(runner+[str(exe)],cwd=p,capture_output=True,text=True,timeout=60)
  assert bad.returncode==1 and 'FAIL ' in bad.stderr,(name,bad.returncode,bad.stderr)
  print('Required native seed fault rejected:',name)
