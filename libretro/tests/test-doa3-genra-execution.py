#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Execute retained genra constructor and countdown packets without game assets."""
import os,re,struct,shlex,subprocess,tempfile
from pathlib import Path
root=Path(__file__).resolve().parents[2]
h=(root / 'patches/doa3/xemu-doa3-genra-code.h').read_text()
blocks=re.findall(r"\{\s*(0x[0-9a-f]+),\s*(\d+),\s*\{([^}]+)\}\s*\}",h.split('doa3_genra_helpers[]=')[1].split('};')[0])
assert len(blocks)==29
arrays=[];installs=[]
for i,(a,n,b) in enumerate(blocks):
 assert len(b.split(','))==int(n)
 arrays.append(f'static const unsigned char code{i}[]={{{b}}};')
 installs.append(f'copy({a},code{i},sizeof(code{i}));')
sites=re.findall(r"\{(0x[0-9a-f]+),(\d+),\{[^}]+\},\{([^}]+)\}\}",h.split('doa3_genra_sites[]=')[1].split('};')[0])
assert len(sites)==7
entries=[]
for a,n,b in sites:
 code=bytes(int(v,16) for v in b.split(','));entries.append(int(a,16)+int(n)+struct.unpack('<i',code[-4:])[0])
protects=[f'if(sys(125,{int(a,16)&~4095},4096,5))finish(1);'for a,n,b in blocks]
protects +=[f'if(sys(125,{int(a,16)&~4095},4096,5))finish(1);'for a,n,b in sites]
source=Path(__file__).with_suffix('.c').read_text().replace('/* HELPERS */','\n'.join(arrays)).replace('/* INSTALL */','\n'.join(installs)).replace('/* PROTECT */','\n'.join(protects)).replace('READ',hex(entries[0])).replace('ADVANCE',hex(entries[-1]))

cc=shlex.split(os.environ.get('READY_EXEC_CC','cc'));runner=shlex.split(os.environ.get('READY_EXEC_RUNNER',''))
def execute(s,expected):
    with tempfile.TemporaryDirectory() as d:
        c=Path(d)/'case.c';exe=Path(d)/'case';c.write_text(s)
        subprocess.run(cc+['-m32','-nostdlib','-ffreestanding','-fno-builtin','-fno-stack-protector','-fno-pie','-no-pie','-O1','-Wall','-Wextra','-Werror','-Wl,-e,_start',str(c),'-o',str(exe)],check=True)
        r=subprocess.run(runner+[str(exe)],capture_output=True,text=True,timeout=30)
        assert (r.returncode==0)==expected,r.stdout+r.stderr
        print(r.stdout.strip() if expected else 'Rejected prior mutable-text storage under RXcode protection')
execute(source,True)
execute('#define GENRA_TEST_RO_WRITE 1\n'+source,False)
