#!/usr/bin/env python3
"""Compile the actual bounded wave ownership functions with RAM/translation stubs."""
import os
from pathlib import Path
import shlex
import subprocess
import tempfile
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
with tempfile.TemporaryDirectory(prefix='doa3-wave-owner-') as temporary:
    (Path(temporary)/'doa3-wave-owner.inc').write_text('\n'.join(parts))
    binary=Path(temporary)/('test.exe' if os.name=='nt' else 'test')
    command=shlex.split(os.environ.get('CC','cc'))
    command+=['-std=c11','-O2','-Wall','-Wextra','-Werror','-Wno-unused-function','-I'+temporary]
    command+=shlex.split(os.environ.get('CFLAGS',''))
    subprocess.run(command+[str(source),'-o',str(binary)],check=True)
    subprocess.run(shlex.split(os.environ.get("DOA3_STAGE_RUNNER", ""))+[str(binary)],check=True)
    original='\n'.join(parts)
    controls=[
        ('height-write','index * DOA3_WAVE_STRIDE + 4','index * DOA3_WAVE_STRIDE + 0',
         'ram[clock.base+i]==before[i]'),
        ('code-bypass','if (memory->code[i]) {','if (false) {',
         'code_writes==1 && !dirty'),
        ('idle-scan','if (!clock->active || clock->rate == rate) return true;',
         'if (!clock->active) return true;', '!maps && !memory.pages'),
        ('nonfinite-admitted',
         'if (!isfinite(value) || !isfinite(doa3_wave_velocity(value, clock->rate, rate)))',
         'if (0)', '!doa3_wave_reserve(&memory,&clock,60) && !dirty'),
    ]
    for name,before,after,marker in controls:
        assert original.count(before)==1,(name,'source scope')
        (Path(temporary)/'doa3-wave-owner.inc').write_text(original.replace(before,after))
        subprocess.run(command+[str(source),'-o',str(binary)],check=True)
        result=subprocess.run(shlex.split(os.environ.get("DOA3_STAGE_RUNNER", ""))+[str(binary)],stdout=subprocess.PIPE,stderr=subprocess.PIPE,text=True)
        assert result.returncode!=0 and marker in result.stderr,(name,result.returncode,result.stderr)
        print('PASS exact wave owner fault:',name)
