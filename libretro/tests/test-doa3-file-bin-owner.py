"""Portable actual BINowner composition, no assets or payload reads.
Explicit kernel/recipe seams reused from existing map fixture; original map main
is compiled/renamed but never executed. Native saved-RAM proof is separate.
"""
from pathlib import Path
import argparse,os,re,shlex,subprocess,tempfile,json,hashlib
ap=argparse.ArgumentParser();ap.add_argument('--root',type=Path,default=Path(__file__).resolve().parents[2]);ap.add_argument('--output',type=Path);a=ap.parse_args();root=a.root;here=Path(__file__).resolve().parent
actual=(root/'patches/doa3/xemu-doa3-file-bin-owner.h').read_text()
mutants={
 'omit-epoch':('p->epoch!=t->cpu.epoch','false'),
 'omit-destination':('bin!=destination','((void)destination,false)'),
 'omit-write-map':('doa3_ready_map_translate(t,bin+off,true,&pa)','doa3_ready_map_translate(t,bin+off,false,&pa)'),
 'omit-host-resolver':('!doa3_ready_map_resolve(t,pa,4096,true,&host)','((void)&host,false)'),
 'omit-metadata-alias':('else if(doa3_ready_map_overlap(first,0x18000,v->pa,v->bytes))return false;','else if(false)return false;'),
 'omit-prefix-coverage':('if(next==cursor)return false;','if(next==cursor)break;'),
 'omit-protected-alias':('if(doa3_ready_map_overlap(first,0x18000,\n  t->protected_pages[i].physical,4096))return false;','if(false)return false;'),
}
results=[]
for cc in shlex.split(os.environ.get('TEST_COMPILERS','gcc clang')):
 with tempfile.TemporaryDirectory(prefix='bin-owner-') as td:
  d=Path(td)
  for f in (root/'patches/doa3').glob('*.h'):(d/f.name).write_bytes(f.read_bytes())
  for f in (root/'libretro/tests/data').glob('*.h'):(d/f.name).write_bytes(f.read_bytes())
  fixture=(root/'libretro/tests/test-doa3-ready-motion-map.c').read_text().replace('../../patches/doa3/','').replace('data/doa3-ready-motion-map-raw-reference.h','reference.h')
  fixture=fixture.replace('static bool read_pa(', 'static bool allow_payload_transport;\nstatic bool read_pa(',1)
  old='(void)p;event(1,a,n,false);'
  new='(void)p;if(!allow_payload_transport)for(unsigned bank=0;bank<4;bank++){uint32_t bin=0x1200000+bank*0x300000;assert(!doa3_ready_map_overlap(a,n,bin,0x18000));}event(1,a,n,false);'
  assert old in fixture;fixture=fixture.replace(old,new,1)
  (d/'composition.c').write_text(fixture);(d/'reference.h').write_bytes((root/'libretro/tests/data/doa3-ready-motion-map-raw-reference.h').read_bytes())
  (d/'test.c').write_text((here/'test-doa3-file-bin-owner.c').read_text().replace('COMPOSITION_FIXTURE','composition.c'))
  for variant,text in [('actual',actual)]+[(k,actual.replace(x,y)) for k,(x,y) in mutants.items()]:
   if variant!='actual':assert text!=actual,variant
   (d/'xemu-doa3-file-bin-owner.h').write_text(text);exe=d/'test'
   subprocess.run([cc,'-std=c11','-O1','-g','-Wall','-Wextra','-Werror','-fsanitize=address,undefined','-fno-sanitize-recover=all','-I'+str(d),str(d/'test.c'),'-o',str(exe)],check=True)
   z=subprocess.run([str(exe)],capture_output=True,text=True,timeout=60)
   if variant=='actual':assert z.returncode==0,(cc,z.stdout,z.stderr)
   else:assert z.returncode!=0 and 'Assertion' in z.stderr,(cc,variant,z.returncode,z.stderr)
   results.append({'compiler':cc,'variant':variant,'status':'PASS' if variant=='actual' else 'assertion rejected','stdout':z.stdout,'stderr':z.stderr})
   print(cc,variant,results[-1]['status'],z.stdout.strip(),flush=True)
if a.output:a.output.write_text(json.dumps({'source_sha256':hashlib.sha256(actual.encode()).hexdigest(),'results':results},indent=2))
