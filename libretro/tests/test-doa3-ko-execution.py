#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Execute the owned KO helper and 7-byte immediate instructions without game bytes."""
import os,re,shlex,subprocess,tempfile
from pathlib import Path
root=Path(__file__).resolve().parents[2];h=(root / 'patches/doa3/xemu-doa3-ko-code.h').read_text()
blocks=re.findall(r'\{(0x[0-9a-f]+),\s*(\d+),\s*\{([^}]+)\}\}',h.split('doa3_ko_helpers[]=')[1].split('};')[0]);assert len(blocks)==8
arrays=[];installs=[]
for i,(a,n,b)in enumerate(blocks):
 assert len(b.split(','))==int(n);arrays.append(f'static const unsigned char code{i}[]={{{b}}};');installs.append(f'copy({a},code{i},sizeof(code{i}));')
source=Path(__file__).with_suffix('.c').read_text().replace('/* HELPERS */','\n'.join(arrays))
sites=re.findall(r'\{(0x[0-9a-f]+),\s*(\d+),\s*\{([^}]+)\},\s*\{([^}]+)\},(?:true|false)\}',h.split('doa3_ko_sites[]=')[1].split('};')[0])
for address in [0x52e52,0x53210]:
 a,n,native,owned=next(t for t in sites if int(t[0],16)==address)
 assert int(n)==7
 installs.append(f'{{const unsigned char load[]={{{owned},0xc3}};copy({a},load,sizeof(load));}}')
source=source.replace('/* INSTALL */','\n'.join(installs)).replace('STORE',blocks[0][0])
cc=shlex.split(os.environ.get('KO_EXEC_CC','cc'));runner=shlex.split(os.environ.get('KO_EXEC_RUNNER',''))
def execute(s,expected):
 with tempfile.TemporaryDirectory()as d:
  c=Path(d)/'case.c';exe=Path(d)/'case';c.write_text(s)
  subprocess.run(cc+['-m32','-nostdlib','-ffreestanding','-fno-builtin','-fno-stack-protector','-fno-pie','-no-pie','-O1','-Wall','-Wextra','-Werror','-Wl,-e,_start',str(c),'-o',str(exe)],check=True)
  r=subprocess.run(runner+[str(exe)],capture_output=True,text=True,timeout=30)
  assert (r.returncode==0)==expected,r.stdout+r.stderr
  print(r.stdout.strip()if expected else 'Rejected deliberately wrong KO helper')
execute(source,True)
for a,b in [('0x83,0xe8,0x02','0x83,0xe8,0x05'),('0x83,0x3d,0xc8,0x17,0x49,0x00,0x05','0x83,0x3d,0xc8,0x17,0x49,0x00,0x04')]:
 mutant=source.replace(a,b);assert mutant!=source;execute(mutant,False)
