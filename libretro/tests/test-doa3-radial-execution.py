#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Execute only owned radial packets and synthetic downstream contracts."""
import os,re,struct,shlex,subprocess,tempfile
from pathlib import Path
root=Path(__file__).resolve().parents[2]
h=(root / 'patches/doa3/xemu-doa3-radial-code.h').read_text()
blocks=re.findall(r'\{(0x[0-9a-f]+),(\d+),\{([^}]+)\}\}',h.split('doa3_radial_helpers[] = {')[1].split('};')[0])
arrays=[];installs=[];protect=[]
for i,(a,n,b) in enumerate(blocks):
 assert len(b.split(','))==int(n)
 arrays.append(f'static const unsigned char code{i}[]={{{b}}};')
 installs.append(f'copy({a},code{i},sizeof(code{i}));')
 protect.append(f'if(sys(125,{int(a,16)&~4095},4096,5))finish(1);')
sites=re.findall(r'\{(0x[0-9a-f]+),(\d+),\{[^}]+\},\{([^}]+)\}\}',h.split('doa3_radial_sites[] = {')[1].split('};')[0])
assert len(sites)==4
entries=[]
for a,n,b in sites:
 code=bytes(int(v,16)for v in b.split(','));entries.append(int(a,16)+5+struct.unpack('<i',code[-4:])[0])
expect='static const unsigned char expected_alpha[3][221]={'+','.join('{'+','.join(str(round(255*(a/255)**(60/rate)))for a in range(221))+'}'for rate in [60,90,120])+'};\n'
z=struct.unpack('<f',struct.pack('<f',1.02))[0]
expect+='static const u32 expected_zoom[3]={'+','.join(hex(struct.unpack('<I',struct.pack('<f',z**(60/r)))[0])for r in [60,90,120])+'};'
s=Path(__file__).with_suffix('.c').read_text().replace('/* HELPERS */','\n'.join(arrays)).replace('/* INSTALL */','\n'.join(installs)).replace('/* PROTECT */','\n'.join(protect)).replace('/* EXPECTATIONS */',expect)
for name,entry in zip(['CURVE','ZOOM','FADE','COMPOSITE'],entries):s=s.replace(name,hex(entry))
if os.environ.get('RADIAL_EXEC_SOURCE'):Path(os.environ['RADIAL_EXEC_SOURCE']).write_text(s)
cc=shlex.split(os.environ.get('READY_EXEC_CC','cc'));runner=shlex.split(os.environ.get('READY_EXEC_RUNNER',''))
with tempfile.TemporaryDirectory()as d:
 c=Path(d)/'case.c';exe=Path(d)/'case';c.write_text(s)
 subprocess.run(cc+['-m32','-nostdlib','-ffreestanding','-fno-builtin','-fno-stack-protector','-fno-pie','-no-pie','-O1','-Wall','-Wextra','-Werror','-Wl,-e,_start',str(c),'-o',str(exe)],check=True)
 r=subprocess.run(runner+[str(exe)],capture_output=True,text=True,timeout=30)
 assert r.returncode==0,r.stdout+r.stderr+f' exit={r.returncode}'
 print(r.stdout.strip())
