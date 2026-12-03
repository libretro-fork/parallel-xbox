#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Execute retained tank constructor and countdown packets without game assets."""
import os,re,shlex,subprocess,tempfile
from pathlib import Path
root=Path(__file__).resolve().parents[2]
h=(root / 'patches/doa3/xemu-doa3-tank-code.h').read_text()
blocks=re.findall(r"\{\s*(0x[0-9a-f]+),\s*(\d+),\s*\{([^}]+)\}\s*\}",h.split('doa3_tank_helpers[] =')[1].split('};')[0])
assert len(blocks)==25
arrays=[];installs=[]
for i,(a,n,b) in enumerate(blocks):
 assert len(b.split(','))==int(n)
 arrays.append(f'static const unsigned char code{i}[]={{{b}}};')
 installs.append(f'copy({a},code{i},sizeof(code{i}));')
source=Path(__file__).with_suffix('.c').read_text().replace('/* HELPERS */','\n'.join(arrays)).replace('/* INSTALL */','\n'.join(installs)).replace('STORE',blocks[0][0]).replace('TICK',blocks[3][0])
cc=shlex.split(os.environ.get('READY_EXEC_CC','cc'));runner=shlex.split(os.environ.get('READY_EXEC_RUNNER',''))
def execute(s,expected):
    with tempfile.TemporaryDirectory() as d:
        c=Path(d)/'case.c';exe=Path(d)/'case';c.write_text(s)
        subprocess.run(cc+['-m32','-nostdlib','-ffreestanding','-fno-builtin','-fno-stack-protector','-fno-pie','-no-pie','-O1','-Wall','-Wextra','-Werror','-Wl,-e,_start',str(c),'-o',str(exe)],check=True)
        r=subprocess.run(runner+[str(exe)],capture_output=True,text=True,timeout=30)
        assert (r.returncode==0)==expected,r.stdout+r.stderr
        print(r.stdout.strip() if expected else 'Rejected deliberately wrong tank clock')
execute(source,True)
