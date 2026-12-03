#!/usr/bin/env python3
"""Compile the actual bounded snow ownership functions with RAM/translation stubs."""
import os
import argparse
from pathlib import Path
import shlex
import subprocess
import tempfile
parser=argparse.ArgumentParser(description=__doc__)
parser.add_argument('--xbe',type=Path)
args=parser.parse_args()
source=Path(__file__).with_suffix('.c')
runtime=(source.parents[2]/'xemu-xbe.c').read_text()
parts=[]
start=runtime.index('enum { DOA3_FPS_RANGES')
end=runtime.index('} Doa3FpsMemory;',start)+len('} Doa3FpsMemory;')
parts.append(runtime[start:end])
start=runtime.index('static void doa3_guest_write(')
end=runtime.index('bool xemu_doa3_apply_fps(',start)
parts.append(runtime[start:end])
start=runtime.index('bool xemu_doa3_apply_fps(')
body=runtime.index('{',start)
depth,end=1,body+1
while depth:
    depth+=(runtime[end]=='{')-(runtime[end]=='}')
    end+=1
parts.append(runtime[start:end].replace('doa3_camera_plan(', 'owner_camera_plan('))
start=runtime.index('static bool doa3_read_ram(void *opaque', runtime.index('bool xemu_doa3_get_round_transition'))
body=runtime.index('{',start)
depth,end=1,body+1
while depth:
    depth+=(runtime[end]=='{')-(runtime[end]=='}')
    end+=1
parts.insert(-1,runtime[start:end])
start=runtime.index('bool xemu_doa3_normalize_snow(')
body=runtime.index('{',start)
depth,end=1,body+1
while depth:
    depth+=(runtime[end]=='{')-(runtime[end]=='}')
    end+=1
parts.append(runtime[start:end])
with tempfile.TemporaryDirectory(prefix='doa3-snow-owner-') as temporary:
    (Path(temporary)/'doa3-snow-owner.inc').write_text('\n'.join(parts))
    binary=Path(temporary)/('test.exe' if os.name=='nt' else 'test')
    command=shlex.split(os.environ.get('CC','cc'))
    command+=['-std=c11','-O2','-Wall','-Wextra','-Werror','-Wno-unused-function','-I'+temporary]
    command+=shlex.split(os.environ.get('CFLAGS',''))
    subprocess.run(command+[str(source),'-o',str(binary)],check=True)
    subprocess.run(shlex.split(os.environ.get("DOA3_STAGE_RUNNER", ""))+[str(binary)]+([str(args.xbe.resolve())] if args.xbe else []),check=True)
