#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Execute retained Get Ready and public KO packets without game assets."""
import os,re,shlex,subprocess,tempfile
from pathlib import Path
root=Path(__file__).resolve().parents[2]
blocks=[]
for name,symbol in [('ko','doa3_ko_helpers'),('ready','doa3_ready_helpers')]:
    h=(root/f'patches/doa3/xemu-doa3-{name}-code.h').read_text()
    blocks+=re.findall(r'\{(0x[0-9a-f]+),\s*(\d+),\s*\{([^}]+)\}\}',h.split(symbol+'[]=')[1].split('};')[0])
assert len(blocks)==23
arrays=[];installs=[]
for i,(a,n,b) in enumerate(blocks):
    assert len(b.split(','))==int(n)
    arrays.append(f'static const unsigned char code{i}[]={{{b}}};')
    installs.append(f'copy({a},code{i},sizeof(code{i}));')
h=(root / 'patches/doa3/xemu-doa3-ready-code.h').read_text()
a,n,native,owned=re.findall(r'\{(0x[0-9a-f]+),\s*(\d+),\s*\{([^}]+)\},\s*\{([^}]+)\}\}',h.split('doa3_ready_sites[]=')[1].split('};')[0])[0]
assert int(n)==7
installs.append(f'{{const unsigned char load[]={{{owned},0xc3}};copy({a},load,sizeof(load));}}')
a,n,native,owned=next(t for t in re.findall(r'\{(0x[0-9a-f]+),\s*(\d+),\s*\{([^}]+)\},\s*\{([^}]+)\}\}',h.split('doa3_ready_sites[]=')[1].split('};')[0]) if int(t[0],16)==0x52fa5)
assert int(n)==7
installs.append(f'{{const unsigned char load[]={{{owned},0xc3}};copy({a},load,sizeof(load));}}')
source=Path(__file__).with_suffix('.c').read_text().replace('/* HELPERS */','\n'.join(arrays)).replace('/* INSTALL */','\n'.join(installs)).replace('STORE',blocks[8][0])
cc=shlex.split(os.environ.get('READY_EXEC_CC','cc'));runner=shlex.split(os.environ.get('READY_EXEC_RUNNER',''))
def execute(s,expected):
    with tempfile.TemporaryDirectory() as d:
        c=Path(d)/'case.c';exe=Path(d)/'case';c.write_text(s)
        subprocess.run(cc+['-m32','-nostdlib','-ffreestanding','-fno-builtin','-fno-stack-protector','-fno-pie','-no-pie','-O1','-Wall','-Wextra','-Werror','-Wl,-e,_start',str(c),'-o',str(exe)],check=True)
        r=subprocess.run(runner+[str(exe)],capture_output=True,text=True,timeout=30)
        assert (r.returncode==0)==expected,r.stdout+r.stderr
        print(r.stdout.strip() if expected else 'Rejected deliberately wrong Ready dispatcher')
execute(source,True)
for before,after in [('0x83,0xe8,0x02','0x83,0xe8,0x05'),('0x80,0x3d,0x52,0x2e,0x05,0x00,0x67','0x80,0x3d,0x52,0x2e,0x05,0x00,0x0f'),('0x83,0x3d,0xc8,0x17,0x49,0x00,0x14','0x83,0x3d,0xc8,0x17,0x49,0x00,0x15')]:
    # Mutate only the newly owned packet, not the retained public KO bytes.
    start=source.index('static const unsigned char code8')
    mutant=source[:start]+source[start:].replace(before,after)
    assert mutant!=source
    execute(mutant,False)
