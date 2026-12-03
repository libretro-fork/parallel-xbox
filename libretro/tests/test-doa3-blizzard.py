#!/usr/bin/env python3
"""Bounded blizzard source owner and actual scattered i386 force/reference cases."""
import argparse,os,platform,re,shlex,subprocess,tempfile
from pathlib import Path
p=argparse.ArgumentParser(description=__doc__);p.add_argument('--xbe',type=Path);args=p.parse_args()
source=Path(__file__).with_suffix('.c');root=source.parents[2]
cc=shlex.split(os.environ.get('CC','cc'));runner=shlex.split(os.environ.get('DOA3_STAGE_RUNNER',''))
with tempfile.TemporaryDirectory()as tmp:
 exe=Path(tmp)/'owner';subprocess.run(cc+['-std=c11','-O2','-Wall','-Wextra','-Werror','-Wno-unused-function']+shlex.split(os.environ.get('CFLAGS',''))+[str(source),'-o',str(exe)],check=True)
 subprocess.run(runner+[str(exe)]+([str(args.xbe.resolve())]if args.xbe else[]),check=True)
if os.name!='posix' or platform.machine().lower() not in ('i386','i686','x86_64') or runner:
 print('Actual i386 blizzard execution requires native Linux x86; skipped on this host')
 raise SystemExit(0)
rows=[]
for file in ['xemu-doa3-blizzard-code.h','xemu-doa3-snowterrain.h']:
 h=(root/'patches/doa3'/file).read_text()
 for q in re.finditer(r'\{\s*(0x[0-9a-f]+),\s*(\d+),\s*\{([^}]+)\}\s*\}',h):
  b=bytes(int(v.strip(),16)for v in q[3].split(',')if v.strip());assert len(b)==int(q[2]);rows.append((int(q[1],16),b))
h=(root / 'patches/doa3/xemu-doa3-blizzard-code.h').read_text();sites=re.findall(r'\{\s*0x[0-9a-f]+,\s*\{[^}]+\},\s*\{([^}]+)\}\s*\}',h)
assert len(sites)==3
entries=[]
for site,v in zip([0x145346,0x145362,0x14537e],sites):
 b=bytes(int(x.strip(),16)for x in v.split(','));assert b[:2]==b'\x2e\xe8';entries.append(site+6+int.from_bytes(b[2:],'little',signed=True))
template=source.with_name('test-doa3-blizzard-guest.c').read_text()
install='\n'.join('static const B h%d[]={%s};copy((B*)0x%x,h%d,sizeof(h%d));'%(i,','.join(str(v)for v in b),a,i,i)for i,(a,b)in enumerate(rows))
template=template.replace('INSTALL',install)
for name,entry in zip(['X','Y','Z'],entries):template=template.replace('call '+name,'call '+hex(entry))
with tempfile.TemporaryDirectory()as tmp:
 src=Path(tmp)/'guest.c';exe=Path(tmp)/'guest';src.write_text(template)
 flags=['-m32','-static','-nostdlib','-fno-pie','-no-pie','-fno-stack-protector','-fno-builtin','-mno-sse','-mfpmath=387','-mpreferred-stack-boundary=2','-mincoming-stack-boundary=2','-O2']
 subprocess.run(cc+flags+[str(src),'-o',str(exe)],check=True);subprocess.run([str(exe)],check=True)
