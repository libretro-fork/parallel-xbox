#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Asset-free production admission policy, including preservation mutants."""
from pathlib import Path
import os,shlex,subprocess,tempfile
here=Path(__file__).resolve().parent
root=here.parent.parent
source=(root/'patches/doa3/xemu-doa3-retain-profiles.h').read_text()
flags=shlex.split(os.environ.get('CFLAGS','-O1 -g -fsanitize=address,undefined -fno-sanitize-recover=all'))
compilers=shlex.split(os.environ.get('TEST_COMPILERS','gcc clang'))
mutants={
 'wrong-mode':('actual_mode != 3','actual_mode == 3'),
 'wrong-bank':('bank != 0','bank == 0'),
 'wrong-current-state':('keys[0][0] == 2','keys[0][0] == 0'),
 'omit-profile-id-match':('doa3_retain_ids[keys[0][3]][keys[0][1]] == id','true'),
 'drop-old-fallback':('return doa3_retain_admit(bank, id, keys);','return NULL;'),
}
with tempfile.TemporaryDirectory() as td:
 p=Path(td)
 for cc in compilers:
  def run(text,negative=False):
   h=p/'policy.h';h.write_text(text);exe=p/'policy'
   subprocess.run([cc,*flags,'-Wall','-Wextra','-Werror','-DRETAIN_POLICY_HEADER="'+str(h)+'"',str(here/'test-doa3-retain-bank0.c'),'-o',str(exe)],check=True)
   x=subprocess.run([str(exe)],capture_output=True,text=True)
   assert (x.returncode!=0)==negative,(cc,x.returncode,x.stdout,x.stderr)
   if not negative:print(cc,x.stdout.strip(),flush=True)
  run(source)
  for name,(old,new) in mutants.items():
   assert old in source,name
   run(source.replace(old,new),True);print(cc,'killed',name,flush=True)
