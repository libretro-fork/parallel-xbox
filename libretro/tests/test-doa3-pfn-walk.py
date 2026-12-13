"""Production-source PFN traversal regression. No execution without --run.
Install C+driver in libretro/tests and reference in libretro/tests/data; direct
output-directory use accepts --root. Synthetic metadata only, no guest payload.
"""
from pathlib import Path
import argparse,subprocess,tempfile,shutil,json,hashlib,os,shlex,re
here=Path(__file__).resolve().parent
ap=argparse.ArgumentParser();ap.add_argument('--run',action='store_true');ap.add_argument('--root',type=Path,default=Path(__file__).resolve().parents[2]);ap.add_argument('--output',type=Path);a=ap.parse_args()
reference=here/'doa3-pfn-pool-reference.inc'
if not reference.exists():reference=here/'data/doa3-pfn-pool-reference.inc'
ref=reference.read_text();assert hashlib.sha256(ref.encode()).hexdigest()=='3bdf3824b660ea38a7da197dec693880d3b2703e8ff2ddb51e95d24ea0d3e0a4'
actual=(a.root/'patches/doa3/xemu-doa3-kernel-owners.h').read_text()
# These mutants remove ONE predicate with a direct dedicated corruption case.
# Full suite must reject their executable; do not report success until run.
previous='v>>16!=prev[color]' if 'prev[color]' in actual else 'v>>16!=prev'
tails='if(prev[color]!=tail[color])return false;' if 'prev[color]' in actual else 'if(prev!=head>>16)return false;'
changes={
 'omit-backlink':(previous,'false'),
 'omit-tail':(tails,'if(false)return false;'),
 'omit-busy-owner':('if(!cache && !motion)return false;','if((void)cache,(void)motion,false)return false;'),
}
assert all(x in actual for x,y in changes.values()),'update extraction explicitly after source changes'
if not a.run:print('Prepared only; no compilation/testexecution or mutant claim.');raise SystemExit
results=[]
for cc in shlex.split(os.environ.get('CCS',os.environ.get('CC','gcc clang'))):
 with tempfile.TemporaryDirectory(prefix='doa3-pfn-walk-') as name:
  d=Path(name)
  for h in (a.root/'patches/doa3').glob('*.h'):shutil.copyfile(h,d/h.name)
  (d/'doa3-pfn-pool-reference.inc').write_text(ref);shutil.copyfile(here/'test-doa3-pfn-walk.c',d/'test.c')
  for label,h in [('actual',actual)]+[(k,actual.replace(x,y)) for k,(x,y) in changes.items()]:
   (d/'xemu-doa3-kernel-owners.h').write_text(h);exe=d/'test'
   subprocess.run([cc,'-std=c11','-O1','-g','-Wall','-Wextra','-Werror','-fsanitize=address,undefined','-fno-sanitize-recover=all','-I'+str(d),str(d/'test.c'),'-o',str(exe)],check=True)
   z=subprocess.run([str(exe)],capture_output=True,text=True,timeout=180)
   assert (z.returncode==0)==(label=='actual'),(cc,label,z.returncode,z.stdout,z.stderr)
   if label!='actual':assert 'Assertion' in z.stderr,(cc,label,'not assertion-controlled failure',z.stderr)
   results.append({'compiler':cc,'variant':label,'rc':z.returncode,'stdout':z.stdout,'stderr':z.stderr})
   print(cc,label,'PASS' if label=='actual' else 'assertion rejected',flush=True)
report={'status':'Actual production/source regression, stable synthetic metadata; not runtimecoherency/latency proof','header_sha256':hashlib.sha256(actual.encode()).hexdigest(),'reference_sha256':hashlib.sha256(ref.encode()).hexdigest(),'results':results}
if a.output:a.output.write_text(json.dumps(report,indent=2)+'\n')
