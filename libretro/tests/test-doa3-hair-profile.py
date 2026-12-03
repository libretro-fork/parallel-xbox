#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Whole strand-helper ownership; no game executable or assets required."""
import os,shlex,subprocess,tempfile
from pathlib import Path
root=Path(__file__).resolve().parents[2]
header=(root / 'patches/doa3/xemu-doa3-hair.h').read_text()
source=Path(__file__).with_suffix('.c').read_text()
compiler=shlex.split(os.environ.get('CC','cc'))
def run(text,label,expected):
 with tempfile.TemporaryDirectory(prefix='doa3-hair-profile-') as name:
  p=Path(name);(p/'xemu-doa3-hair.h').write_text(text);(p/'test.c').write_text(source)
  exe=p/('test.exe' if os.name=='nt' else 'test')
  subprocess.run(compiler+['-std=c11','-O1','-Wall','-Wextra','-Werror','-Wno-unused-function']+shlex.split(os.environ.get('CFLAGS',''))+[str(p/'test.c'),'-o',str(exe)],check=True)
  r=subprocess.run(shlex.split(os.environ.get('DOA3_HAIR_PROFILE_RUNNER',''))+[str(exe)],capture_output=True,text=True,timeout=60)
  assert (r.returncode==0)==expected,(label,r.stdout,r.stderr)
  print(r.stdout.strip() if expected else 'Rejected ownership fault: '+label)
run(header,'production',True)
for before,after,label in [('if (native && installed) return false;','if (native && installed && false) return false;','mixed helper set'),('(installed && !memcmp(bytes, doa3_hair_caller[1], 6))','(!memcmp(bytes, doa3_hair_caller[1], 6))','dangling high call')]:
 assert header.count(before)==1
 run(header.replace(before,after,1),label,False)
