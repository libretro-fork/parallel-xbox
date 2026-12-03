#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Production frontend checkpoint ownership and old-domain clock continuity."""
from pathlib import Path
import os,shlex,subprocess,tempfile
r=Path(__file__).resolve().parents[2]
s=(r/'ui/libretro.c').read_text(encoding='utf8')
def fn(signature):
 a=s.index(signature);end=s.index('{',a)+1;depth=1
 while depth:depth+=(s[end]=='{')-(s[end]=='}');end+=1
 return s[a:end]
parts=[fn(signature) for signature in ['static void libretro_doa3_cancel_checkpoint(', 'static void invalidate_doa3_patch(', 'static void lr_doa3_publish_cadence(', 'static unsigned lr_doa3_choose_guest(', 'static void lr_doa3_prepare_checkpoint(', 'static void lr_doa3_consume_checkpoint(']]
code=Path(__file__).with_suffix('.c').read_text().replace('/* PRODUCTION */','\n'.join(parts))
with tempfile.TemporaryDirectory(prefix='doa3-checkpoint-owner-') as tmp:
 p=Path(tmp);exe=p/('test.exe' if os.name=='nt' else 'test')
 cc=shlex.split(os.environ.get('CC','cc'))+['-std=gnu11','-O2','-Wall','-Wextra','-Werror','-Wno-unused-parameter','-Wno-unused-function']+shlex.split(os.environ.get('CFLAGS',''))
 for name,body in [('positive',code),('reset-deadline',code.replace('lr_guest_grid_fps = fps;','lr_guest_grid_fps = fps; lr_vblank_next_vt = 0;',1)),('adopt-at-observation',code.replace('cpu_breakpoint_insert_host(cpu, XEMU_DOA3_CHECKPOINT_PC, &doa3_checkpoint);','cpu_breakpoint_insert_host(cpu, XEMU_DOA3_CHECKPOINT_PC, &doa3_checkpoint); unsigned bad; xemu_doa3_adopt_transaction(desired, &bad);',1))]:
  source=p/(name+'.c');source.write_text(body);subprocess.run(cc+[str(source),'-o',str(exe)],check=True)
  result=subprocess.run(shlex.split(os.environ.get('CHECKPOINT_RUNNER',''))+[str(exe)],capture_output=True,text=True)
  if name=='positive':assert result.returncode==0,result.stderr;print(result.stdout.strip())
  else:assert result.returncode!=0,name;print('Rejected negative control:',name)
