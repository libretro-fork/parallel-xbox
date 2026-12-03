#!/usr/bin/env python3
"""Pure snowfall owner guards and actual scattered i386 phase/return ABI controls."""
import argparse
import os
from pathlib import Path
import platform
import re
import shlex
import subprocess
import tempfile
parser=argparse.ArgumentParser(description=__doc__)
parser.add_argument('--xbe',type=Path)
args=parser.parse_args()
source=Path(__file__).with_suffix('.c')
cc=shlex.split(os.environ.get('CC','cc'))
runner=shlex.split(os.environ.get('DOA3_STAGE_RUNNER',''))
with tempfile.TemporaryDirectory(prefix='doa3-snowfall-owner-')as tmp:
 exe=Path(tmp)/('test.exe'if os.name=='nt'else'test')
 flags=['-std=c11','-O2','-Wall','-Wextra','-Werror','-Wno-unused-function']+shlex.split(os.environ.get('CFLAGS',''))
 subprocess.run(cc+flags+[str(source),'-o',str(exe)],check=True)
 subprocess.run(runner+[str(exe)]+([str(args.xbe.resolve())]if args.xbe else[]),check=True)
if os.name=='posix'and platform.machine().lower()in('i386','i686','x86_64')and not runner:
 header=(source.parents[2] / 'patches/doa3/xemu-doa3-snowfall.h').read_text()
 helpers=[]
 for m in re.finditer(r'\{\s*(0x[0-9a-f]+),\s*(\d+),\s*\{([^}]+)\}\s*\}',header):
  b=bytes(int(v.strip(),16)for v in m[3].split(',')if v.strip());assert len(b)==int(m[2]);helpers.append((int(m[1],16),b))
 assert len(helpers)>40
 normal=int(re.search(r'#define DOA3_SNOWFALL_NORMAL_ENTRY (0x[0-9a-f]+)',header)[1],16)
 blizzard=int(re.search(r'#define DOA3_SNOWFALL_BLIZZARD_ENTRY (0x[0-9a-f]+)',header)[1],16)
 template=source.with_name('test-doa3-snowfall-guest.c').read_text().replace('NORMAL_ENTRY',hex(normal)).replace('BLIZZARD_ENTRY',hex(blizzard))
 def execute(rows,good,name):
  definitions='\n'.join('static const B h%d[]={%s};'%(i,','.join(str(v)for v in b))for i,(a,b)in enumerate(rows))
  install='\n'.join('copy((B*)0x%x,h%d,sizeof(h%d));'%(a,i,i)for i,(a,b)in enumerate(rows))
  text=template.replace('/* HELPERS */',definitions).replace('/* INSTALL_HELPERS */',install)
  with tempfile.TemporaryDirectory(prefix='doa3-snowfall-guest-')as tmp:
   guest=Path(tmp)/'guest.c';exe=Path(tmp)/'guest';guest.write_text(text)
   flags=['-m32','-static','-nostdlib','-fno-pie','-no-pie','-fno-stack-protector','-fno-builtin','-mno-sse','-mfpmath=387','-mpreferred-stack-boundary=2','-mincoming-stack-boundary=2','-O2']
   subprocess.run(cc+flags+[str(guest),'-o',str(exe)],check=True)
   result=subprocess.run([str(exe)],capture_output=True,text=True)
   if good:assert result.returncode==0,result.stdout+result.stderr;print(result.stdout.strip())
   else:assert result.returncode!=0,'negative control passed: '+name;print('Negative snowfall control rejected:',name)
 execute(helpers,True,'qualified packet')
 for pattern,replacement,name in [(bytes.fromhex('8144245080000000'),bytes.fromhex('8144245000000000'),'stale cached X angle'),(bytes.fromhex('66ff4630'),b'\x90'*4,'missing phase update')]:
  rows=list(helpers);changed=False
  for i,(a,b)in enumerate(rows):
   if pattern in b:rows[i]=(a,b.replace(pattern,replacement,1));changed=True;break
  assert changed,name
  execute(rows,False,name)
else:print('Actual scattered i386 payload execution requires native Linux x86; this host did not execute it')
