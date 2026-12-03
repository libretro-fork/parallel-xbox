#!/usr/bin/env python3
"""Bounded terrain owner, stage budget, and actual i386 contact-history controls."""
import argparse,os,platform,re,shlex,struct,subprocess,tempfile
from pathlib import Path
parser=argparse.ArgumentParser(description=__doc__)
parser.add_argument('--xbe',type=Path)
args=parser.parse_args();source=Path(__file__).with_suffix('.c');root=source.parents[2]
cc=shlex.split(os.environ.get('CC','cc'));runner=shlex.split(os.environ.get('DOA3_STAGE_RUNNER',''))
for src in [source,source.with_name('test-doa3-stage-budget.c')]:
 with tempfile.TemporaryDirectory(prefix='doa3-terrain-owner-')as tmp:
  exe=Path(tmp)/('test.exe'if os.name=='nt'else'test')
  flags=['-std=c11','-O2','-Wall','-Wextra','-Werror','-Wno-unused-function']+shlex.split(os.environ.get('CFLAGS',''))
  subprocess.run(cc+flags+[str(src),'-o',str(exe)],check=True)
  subprocess.run(runner+[str(exe)]+([str(args.xbe.resolve())]if args.xbe else[]),check=True)
if os.name!='posix'or platform.machine().lower()not in('i386','i686','x86_64')or runner:
 print('Actual i386 terrain execution requires native Linux x86; skipped on this host')
 raise SystemExit(0)
header=(root / 'patches/doa3/xemu-doa3-snowterrain.h').read_text();helpers=[]
for m in re.finditer(r'\{\s*(0x[0-9a-f]+),\s*(\d+),\s*\{([^}]+)\}\s*\}',header):
 b=bytes(int(v.strip(),16)for v in m[3].split(',')if v.strip());assert len(b)==int(m[2]);helpers.append((int(m[1],16),b))
assert sum(len(b)for a,b in helpers)+8==int(re.search(r'DOA3_SNOWTERRAIN_BYTES = (\d+)',header)[1])
entries={name:int(re.search(r'#define DOA3_SNOWTERRAIN_'+name+'_ENTRY (0x[0-9a-f]+)',header)[1],16)for name in ['HALF_HISTORY','TURN','HISTORY']}
template=source.with_name('test-doa3-snowterrain-guest.c').read_text()
for key,value in entries.items():template=template.replace(('HALF'if key=='HALF_HISTORY'else key)+'_ENTRY',hex(value))
original=None
if args.xbe:
 x=args.xbe.read_bytes();u32=lambda o:struct.unpack_from('<I',x,o)[0];base=u32(0x104);table=u32(0x120)-base
 for i in range(u32(0x11c)):
  va,size,raw=struct.unpack_from('<III',x,table+i*56+4)
  if va<=0x1443c0 and 0x14451d<=va+size:original=x[raw+0x1443c0-va:raw+0x14451d-va]
 assert original is not None and len(original)==349

def execute(rows,game,good,label):
 install='\n'.join('static const B h%d[]={%s};copy((B*)0x%x,h%d,sizeof(h%d));'%(i,','.join(str(v)for v in b),a,i,i)for i,(a,b)in enumerate(rows))
 if game:orig='static const B original[]={%s};copy((B*)0x1443c0,original,sizeof(original));'%','.join(str(v)for v in original)
 else:orig='*(B*)0x1443c0=0xb8;*(U*)0x1443c1=(U)native_history_reference;*(B*)0x1443c5=0xff;*(B*)0x1443c6=0xe0;'
 text=template.replace('/* INSTALL_HELPERS */',install).replace('/* INSTALL_ORIGINAL */',orig)
 with tempfile.TemporaryDirectory(prefix='doa3-terrain-guest-')as tmp:
  src=Path(tmp)/'guest.c';exe=Path(tmp)/'guest';src.write_text(text)
  flags=['-m32','-static','-nostdlib','-fno-pie','-no-pie','-fno-stack-protector','-fno-builtin','-mno-sse','-mfpmath=387','-mpreferred-stack-boundary=2','-mincoming-stack-boundary=2','-O2']
  subprocess.run(cc+flags+[str(src),'-o',str(exe)],check=True)
  r=subprocess.run([str(exe)],capture_output=True,text=True)
  if good:assert r.returncode==0,r.stdout+r.stderr;print(label+': '+r.stdout.strip())
  else:assert r.returncode!=0,'negative control passed';print('Negative control rejected: '+label)
execute(helpers,False,True,'typed native reference')
if original:execute(helpers,True,True,'original private pure history')
rows=list(helpers)
for i,(a,b)in enumerate(rows):
 if a==entries['TURN']:assert len(b)>=6;rows[i]=(a,b'\xb8\0\0\0\0\xc3'+b[6:]);break
else:raise AssertionError('turn entry missing')
execute(rows,False,False,'permanent native fallback instead of native-rate sampling')

rows=list(helpers);changed=False
for i,(a,b)in enumerate(rows):
 if bytes.fromhex('39cb')in b:
  rows[i]=(a,b.replace(bytes.fromhex('39cb'),bytes.fromhex('85db'),1));changed=True;break
assert changed,'fresh-copy comparison missing'
execute(rows,False,False,'fresh bank must not regress to a prior midpoint')
