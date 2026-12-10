#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
from pathlib import Path
import os,shlex,subprocess,tempfile
r=Path(__file__).resolve().parents[2]
s=(r/'patches/doa3/xemu-doa3-ready-motion-pending.inc').read_text()
mutants={
 'lose-retry-pending':('return ready_motion_pending.state != READY_MOTION_IDLE','return ready_motion_pending.state == READY_MOTION_ARMED'),
 'overwrite-active':('ready_motion_pending.state != READY_MOTION_IDLE ||','false ||'),
 'leak-retry-owner':('lr_disk_release_read_view(p->owner);','(void)p->owner;'),
 'consume-leaves-retry':('memset(&ready_motion_pending, 0, sizeof(ready_motion_pending));\n    return true;', 'return true;'),
 'cancel-retains-owner':('memset(&ready_motion_pending, 0, sizeof(ready_motion_pending));','ready_motion_pending.state = READY_MOTION_IDLE;'),
 'CHD-leak':('lr_disk_release_chd_batch(&p->batch);','(void)p;'),
 'mixed-owner':('!p->batch.decoded.count &&','true &&'),
 'duplicate-requests':('p->batch.decoded.request[1] != p->batch.decoded.request[0]','true'),
}
with tempfile.TemporaryDirectory() as td:
 assert all(a in s for a,b in mutants.values())
 t=Path(td);(t/'test.c').write_text(Path(__file__).with_suffix('.c').read_text())
 for cc in shlex.split(os.environ.get('CCS','gcc clang')):
  for name,src in [('actual',s)]+[(k,s.replace(a,b)) for k,(a,b) in mutants.items()]:
   (t/'pending.inc').write_text(src)
   subprocess.run([cc,'-std=c11','-O1','-g','-fsanitize=address,undefined','-fno-omit-frame-pointer','-I'+str(r/'libretro/tests/data'),str(t/'test.c'),'-o',str(t/'test')],check=True)
   p=subprocess.run([str(t/'test')],capture_output=True,text=True)
   assert (p.returncode==0)==(name=='actual'),(cc,name,p.stdout,p.stderr)
  print(cc,'actual RAW/CHD ownership machine +8 compiled mutants PASS',flush=True)
