#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Execute retained cloth cadence packets without game assets (Linux i386)."""
import os,re,shlex,subprocess,tempfile
from pathlib import Path
r=Path(__file__).resolve().parents[2];h=(r / 'patches/doa3/xemu-doa3-cloth-tick-code.h').read_text()
blocks=re.findall(r'\{(0x[0-9a-f]+),(\d+),\{([^}]+)\}\}',h.split('doa3_cloth_tick_helpers[]=')[1].split('};')[0])
entry=int(re.search(r'DOA3_CLOTH_TICK_ENTRY=(0x[0-9a-f]+)',h)[1],16)
a=[];install=[]
for i,(address,n,b) in enumerate(blocks):
 assert len(b.split(','))==int(n);a.append(f'static const unsigned char code{i}[]={{{b}}};');install.append(f'copy({address},code{i},sizeof(code{i}));')
rel=(entry-0x42afa)&0xffffffff;call=[0x2e,0xe8]+list(rel.to_bytes(4,'little'));a.append('static const unsigned char caller[]={'+','.join(str(v)for v in call)+'};');install.append('copy(0x42af4,caller,sizeof(caller));')
s=Path(__file__).with_suffix('.c').read_text().replace('/* HELPERS */','\n'.join(a)).replace('/* INSTALL */','\n'.join(install))
cc=shlex.split(os.environ.get('CLOTH_TICK_CC','cc'));runner=shlex.split(os.environ.get('CLOTH_TICK_RUNNER',''))
for mutation in [None,'rate90','counter']:
 t=s
 if mutation=='rate90':t=t.replace('0x5a','0x5b')
 if mutation=='counter':t=t.replace('0x60,0x33,0x1c','0x64,0x33,0x1c')
 if mutation:assert t!=s
 with tempfile.TemporaryDirectory()as d:
  c=Path(d)/'guest.c';exe=Path(d)/'guest';c.write_text(t)
  subprocess.run(cc+['-m32','-nostdlib','-static','-ffreestanding','-fno-pie','-no-pie','-fno-stack-protector','-fno-builtin','-O2','-Wall','-Wextra','-Werror','-Wl,-e,_start',str(c),'-o',str(exe)],check=True)
  result=subprocess.run(runner+[str(exe)],capture_output=True,text=True,timeout=60)
  assert (result.returncode==0)==(mutation is None),result.stdout+result.stderr
  print(result.stdout.strip()if mutation is None else 'PASS wrong '+mutation+' gate rejected')
