#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Run retained oscillator instructions under RXcode/RWdata protection."""
import os,re,struct,shlex,subprocess,tempfile
from pathlib import Path
r=Path(__file__).resolve().parents[2];h=(r / 'patches/doa3/xemu-doa3-oscillator-code.h').read_text();blocks=re.findall(r'\{(0x[0-9a-f]+),(\d+),\{([^}]+)\}\}',h.split('doa3_oscillator_helpers[]=')[1].split('};')[0]);a=[];install=[]
for i,(address,n,b)in enumerate(blocks):a.append(f'static const unsigned char code{i}[]={{{b}}};');install.append(f'copy({address},code{i},sizeof(code{i}));')
source=Path(__file__).with_suffix('.c').read_text().replace('/* HELPERS */','\n'.join(a)).replace('/* INSTALL */','\n'.join(install)).replace('/* PROTECT */','\n'.join(f'if(sys(125,{page},4096,5))finish(1);'for page in sorted({int(address,16)&~4095 for address,n,b in blocks}))).replace('ENTRY',blocks[0][0]).replace('TEXT_PAGE',blocks[0][0])
cc=shlex.split(os.environ.get('OSCILLATOR_GUEST_CC','cc'));runner=shlex.split(os.environ.get('OSCILLATOR_GUEST_RUNNER',''))
for negative in[False,True]:
 with tempfile.TemporaryDirectory()as d:
  c=Path(d)/'guest.c';exe=Path(d)/'guest';c.write_text(('#define OSCILLATOR_TEXT_WRITE 1\n'if negative else'')+source);subprocess.run(cc+['-m32','-nostdlib','-static','-ffreestanding','-fno-pie','-no-pie','-fno-stack-protector','-fno-builtin','-O1','-Wall','-Wextra','-Werror','-Wl,-e,_start',str(c),'-o',str(exe)],check=True);p=subprocess.run(runner+[str(exe)],capture_output=True,text=True,timeout=30);assert(p.returncode==0)!=negative,p.stdout+p.stderr;print('PASS deliberateRXwritefault'if negative else p.stdout.strip())
