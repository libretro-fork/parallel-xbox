#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Execute retained blink packets with code RX and only original counters RW."""
import os,re,struct,shlex,subprocess,tempfile
from pathlib import Path
root=Path(__file__).resolve().parents[2];h=(root / 'patches/doa3/xemu-doa3-blink-code.h').read_text()
helpers=re.findall(r'\{(0x[0-9a-f]+),(\d+),\{([^}]+)\}\}',h.split('doa3_blink_helpers[]=')[1].split('};')[0]);arrays=[];installs=[]
for i,(a,n,b)in enumerate(helpers):
 arrays.append(f'static const unsigned char code{i}[]={{{b}}};');installs.append(f'copy({a},code{i},sizeof(code{i}));')
# Exported logical entries are encoded in a generated enum, not inferred from private manifests.
entries={k:int(v,16)for k,v in re.findall(r'DOA3_BLINK_(INIT|FORWARD|REVERSE|DRAW)=(0x[0-9a-f]+)',h)}
protects=[f'if(sys(125,{p},4096,5))finish(1);'for p in sorted({int(a,16)&~4095 for a,n,b in helpers})]
s=Path(__file__).with_suffix('.c').read_text().replace('/* HELPERS */','\n'.join(arrays)).replace('/* INSTALL */','\n'.join(installs)).replace('/* PROTECT */','\n'.join(protects)).replace('REVERSE',hex(entries['REVERSE'])).replace('FORWARD',hex(entries['FORWARD'])).replace('TEXT_PAGE',helpers[0][0])
cc=shlex.split(os.environ.get('READY_EXEC_CC','cc'));runner=shlex.split(os.environ.get('READY_EXEC_RUNNER',''))
for negative in [False,True]:
 with tempfile.TemporaryDirectory()as d:
  c=Path(d)/'case.c';exe=Path(d)/'case';c.write_text(('#define BLINK_TEST_TEXT_WRITE 1\n'if negative else'')+s)
  subprocess.run(cc+['-m32','-nostdlib','-ffreestanding','-fno-builtin','-fno-stack-protector','-fno-pie','-no-pie','-O1','-Wall','-Wextra','-Werror','-Wl,-e,_start',str(c),'-o',str(exe)],check=True)
  p=subprocess.run(runner+[str(exe)],capture_output=True,text=True,timeout=60);assert(p.returncode==0)!=negative,p.stdout+p.stderr
  print('Rejected RXtext data write'if negative else p.stdout.strip())
