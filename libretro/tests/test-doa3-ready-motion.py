#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
from pathlib import Path
import os,re,shlex,struct,subprocess,tempfile
r=Path(__file__).resolve().parents[2];d=r/'patches/doa3'
names=['xemu-doa3-ready-motion.h','xemu-doa3-ready-read.h','xemu-doa3-ready-flow.h','xemu-doa3-retain-profiles.h']
original={n:(d/n).read_text() for n in names};headers=dict(original)
ids=re.search(r'doa3_retain_ids\[5\]\[26\] = \{(.*?)\n\};',headers['xemu-doa3-retain-profiles.h'],re.S)[1]
ids=[[int(v) for v in re.findall(r'\d+',row)] for row in re.findall(r'\{([^}]+)\}',ids)]
patch={}
for cat,base in enumerate([0x30856a,0x3085d2,0x3086a2,0x30870a,0x30863a]):
 for ch,v in enumerate(ids[cat]):
  for j,b in enumerate(struct.pack('<H',v)):patch[base+ch*4+j]=b
def fnv(b):
 h=14695981039346656037
 for x in b:h=((h^x)*1099511628211)&0xffffffffffffffff
 return h
pattern=r'\{0x([0-9a-f]+),\s*(\d+),\s*UINT64_C\(0x([0-9a-f]+)\)\}'
for name in ['xemu-doa3-ready-motion.h','xemu-doa3-ready-flow.h','xemu-doa3-retain-profiles.h']:
 def replace(m):
  a,n=int(m[1],16),int(m[2]);b=bytes(patch.get(a+j,((a+j)*17+29)&255) for j in range(n))
  return '{0x%x,%d,UINT64_C(0x%016x)}'%(a,n,fnv(b))
 headers[name]=re.sub(pattern,replace,headers[name])
if os.environ.get('DOA3_XBE'):
 x=Path(os.environ['DOA3_XBE']).read_bytes();u=lambda a:struct.unpack_from('<I',x,a)[0];ss=[struct.unpack_from('<5I',x,u(0x120)-u(0x104)+i*56) for i in range(u(0x11c))]
 for name in ['xemu-doa3-ready-motion.h','xemu-doa3-ready-flow.h','xemu-doa3-retain-profiles.h']:
  for a,n,v in re.findall(pattern,original[name]):
   a,n,v=int(a,16),int(n),int(v,16);b=[x[o+a-va:o+a-va+n] for _,va,z,o,raw in ss if va<=a and a+n<=va+raw]
   assert len(b)==1 and fnv(b[0])==v,(name,hex(a))
 print('MOT exact original consumed-source manifests PASS',flush=True)
mutants={
 'omit-source':('!doa3_ready_motion_call_guards(read,o)','false'),
 'omit-ESI':('c->worker_item!=0x4a1062+p.bank*8','false'),
 'full-bank-word':('p.bank=p.bank_word&255','p.bank=p.bank_word'),
 'full-character-word':('p.character=p.frame[36]','p.character=doa3_ready_u32(p.frame+36)'),
 'omit-early-outer':('v!=0x77c30','false'),
 'omit-active-key':('p.keys[p.bank][0]!=2','false'),
 'omit-binding':('v!=p.destination','false'),
 'omit-suspended-check':('((v&1)&&!(v&32))','false'),
}
with tempfile.TemporaryDirectory() as td:
 p=Path(td)
 for name,text in headers.items():(p/name).write_text(text)
 for cc in shlex.split(os.environ.get('TEST_COMPILERS','gcc clang')):
  def run(text,negative=False):
   (p/'xemu-doa3-ready-motion.h').write_text(text);exe=p/'mot'
   subprocess.run([cc,'-O1','-g','-Wall','-Wextra','-Werror','-fsanitize=address,undefined','-fno-sanitize-recover=all','-I'+str(p),'-DREADY_MOTION_HEADER="'+str(p/'xemu-doa3-ready-motion.h')+'"',str(r/'libretro/tests/test-doa3-ready-motion.c'),'-o',str(exe)],check=True)
   z=subprocess.run([str(exe)],capture_output=True,text=True);assert (z.returncode!=0)==negative,(cc,z.returncode,z.stdout,z.stderr)
   if not negative:print(cc,z.stdout.strip(),flush=True)
  run(headers['xemu-doa3-ready-motion.h'])
  for name,(old,new) in mutants.items():assert old in headers['xemu-doa3-ready-motion.h'];run(headers['xemu-doa3-ready-motion.h'].replace(old,new),True);print(cc,'killed',name,flush=True)
