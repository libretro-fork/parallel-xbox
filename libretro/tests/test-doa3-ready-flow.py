#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Asset-free hash transport controls plus optional exact original-source run."""
from pathlib import Path
import os,re,shlex,struct,subprocess,tempfile
r=Path(__file__).resolve().parents[2]
h=(r/'patches/doa3/xemu-doa3-ready-flow.h').read_text()
rows=[(int(a,16),int(n),int(v,16)) for a,n,v in re.findall(r'\{0x([0-9a-f]+),(\d+),UINT64_C\(0x([0-9a-f]+)\)\}',h)]
assert rows
for a,n,v in rows:
 for lo,hi in [(0x77fe8,0x77fee),(0x7e538,0x7e540),(0x79d72,0x79d7f)]:assert a+n<=lo or a>=hi
def fnv(b):
 v=14695981039346656037
 for c in b:v=((v^c)*1099511628211)&0xffffffffffffffff
 return v
synthetic=h;blob=b''
for a,n,v in rows:
 b=bytes(((a+i)*17+29)&255 for i in range(n));blob+=b
 synthetic=synthetic.replace('0x%016x'%v,'0x%016x'%fnv(b))
variants=[('asset-free',synthetic,blob)]
if os.environ.get('DOA3_XBE'):
 x=Path(os.environ['DOA3_XBE']).read_bytes();u=lambda a:struct.unpack_from('<I',x,a)[0]
 secs=[struct.unpack_from('<5I',x,u(0x120)-u(0x104)+i*56) for i in range(u(0x11c))];blob=b''
 for a,n,v in rows:
  found=[x[o+a-va:o+a-va+n] for _,va,z,o,raw in secs if va<=a and a+n<=va+raw]
  assert len(found)==1 and fnv(found[0])==v,hex(a);blob+=found[0]
 variants.append(('actual-original',h,blob))
mutants={
 'ignore-hash':('if(hash!=doa3_ready_flow_spans[i].hash)return false;','(void)hash;'),
 'skip-last-span':('i<sizeof(doa3_ready_flow_spans)/sizeof(*doa3_ready_flow_spans)','i+1<sizeof(doa3_ready_flow_spans)/sizeof(*doa3_ready_flow_spans)'),
 'omit-task-stop-producer':('uint32_t a=doa3_ready_flow_spans[i].address;','if(doa3_ready_flow_spans[i].address==0x9e4d3){continue;} uint32_t a=doa3_ready_flow_spans[i].address;'),
}
with tempfile.TemporaryDirectory() as td:
 p=Path(td)
 for cc in shlex.split(os.environ.get('TEST_COMPILERS','gcc clang')):
  def run(text,blob,negative=False):
   (p/'flow.h').write_text(text);(p/'source.bin').write_bytes(blob);exe=p/'flow'
   subprocess.run([cc,'-O1','-g','-Wall','-Wextra','-Werror','-fsanitize=address,undefined','-fno-sanitize-recover=all','-DREADY_FLOW_HEADER="'+str(p/'flow.h')+'"',str(r/'libretro/tests/test-doa3-ready-flow.c'),'-o',str(exe)],check=True)
   z=subprocess.run([str(exe),str(p/'source.bin')],capture_output=True,text=True)
   assert (z.returncode!=0)==negative,(cc,z.returncode,z.stdout,z.stderr)
   if not negative:print(cc,z.stdout.strip(),flush=True)
  for name,text,blob in variants:run(text,blob);print(name,'PASS',flush=True)
  for name,(old,new) in mutants.items():assert old in synthetic;run(synthetic.replace(old,new),variants[0][2],True);print(cc,'killed',name,flush=True)
