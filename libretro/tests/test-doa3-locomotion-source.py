#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Rebuild variable retained packets from owned assembly, without game bytes."""
from pathlib import Path
import re
import struct
import subprocess
import tempfile
root=Path(__file__).resolve().parents[2]
header=(root / 'patches/doa3/xemu-doa3-locomotion-code.h').read_text()
blocks=re.findall(r'\{(0x[0-9a-f]+), (\d+), \{([^}]+)\}\}',header.split('doa3_locomotion_helpers[] = {')[1].split('\n};')[0])
expected=[(int(a,16),int(n),bytes(int(v.strip(),16)for v in b.split(',')))for a,n,b in blocks]
assert len(expected)==169 and all(8<=n<=15 and n==len(b)for a,n,b in expected)
assert int(re.search(r'DOA3_LOCOMOTION_HELPER_BYTES = (\d+)',header)[1])==sum(n for a,n,b in expected)
base=0x7000000
with tempfile.TemporaryDirectory(prefix='doa3-locomotion-source-')as td:
    obj,raw=Path(td)/'source.o',Path(td)/'source.bin'
    subprocess.run(['as','--32',str(root/'libretro/patches/doa3-locomotion-guest.S'),'-o',str(obj)],check=True)
    subprocess.run(['ld','-m','elf_i386','-Ttext',hex(base),'-e','locomotion_entry','--oformat','binary',str(obj),'-o',str(raw)],check=True)
    text=subprocess.check_output(['objdump','-D','-b','binary','-m','i386','--insn-width=16','--adjust-vma='+hex(base),str(raw)],text=True)
    code=raw.read_bytes()
ins=[]
for m in re.finditer(r'^\s*([0-9a-f]+):\s*((?:[0-9a-f]{2} )+)',text,re.M):
 a=int(m[1],16);b=bytes.fromhex(m[2]);target=None
 if b[0]==0xeb:target=a+len(b)+int.from_bytes(b[1:],'little',signed=True);b=b'\xe9'+b'\0'*4
 elif 0x70<=b[0]<=0x7f:target=a+len(b)+int.from_bytes(b[1:],'little',signed=True);b=bytes([0x0f,b[0]+0x10])+b'\0'*4
 elif b[0]in [0xe8,0xe9]:target=a+len(b)+int.from_bytes(b[1:],'little',signed=True)
 elif b[:1]==b'\x0f'and 0x80<=b[1]<=0x8f:target=a+len(b)+int.from_bytes(b[2:],'little',signed=True)
 ins.append((a,b,target,b[0]in [0xe9,0xc3]))
assert sum(1 for _ in re.finditer(r'^\s*([0-9a-f]+):',text,re.M))==len(ins)
available=[(a,n)for a,n,b in expected]
groups=[];mapping={};index=0
while index<len(ins):
 candidates=[(0x701c1,15)]if not groups else available
 best=None
 for address,size in candidates:
  group=[];used=0;terminal=False
  for item in ins[index:]:
   a,b,t,end=item
   if used+len(b)>(size if end else size-5):break
   group.append(item);used+=len(b);terminal=end
   if end:break
  if not group:continue
  score=(used/size,len(group),-size,-address)
  if best is None or score>best[0]:best=(score,address,size,group,terminal)
 assert best is not None, index
 _,address,size,group,terminal=best;available.remove((address,size));offset=0
 for a,b,t,end in group:mapping[a]=address+offset;offset+=len(b)
 groups.append((address,size,group,terminal));index+=len(group)
helpers=[]
for i,(address,size,group,terminal)in enumerate(groups):
 packet=bytearray()
 for old,b,t,end in group:
  if t is not None:
   target=mapping[t]if base<=t<base+len(code)else t
   b=b[:-4]+struct.pack('<i',target-address-len(packet)-len(b))
  packet+=b
 if not terminal:packet+=b'\xe9'+struct.pack('<i',groups[i+1][0]-address-len(packet)-5)
 packet+=b'\x90'*(size-len(packet));assert len(packet)==size;helpers.append((address,bytes(packet)))
assert helpers==[(a,b)for a,n,b in expected]
assert mapping[base]==0x701c1
print('PASS locomotion assembly reproduces all169 variable packets and exact byte bound')
