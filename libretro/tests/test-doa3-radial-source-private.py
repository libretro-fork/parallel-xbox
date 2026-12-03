#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Optional full original constructor/FX execution against a private RAM image.

Requires Unicorn and a 128MiB original USA DOA3 physical-RAM capture with the
reported stage49 phase2 context. The input is read-only and never distributed.
This verifies source parameter preparation, not GPU pixels or performance.
"""
import argparse,hashlib,json,math,mmap,re,struct
from pathlib import Path
from unicorn import Uc,UC_ARCH_X86,UC_MODE_32,UC_HOOK_MEM_UNMAPPED,UC_PROT_READ,UC_PROT_WRITE,UC_PROT_EXEC
from unicorn.x86_const import UC_X86_REG_EIP,UC_X86_REG_ESP,UC_X86_REG_FPCW,UC_X86_REG_FPTAG
p=argparse.ArgumentParser(description=__doc__);p.add_argument('--ram',type=Path,required=True);p.add_argument('--output',type=Path);args=p.parse_args()
root=Path(__file__).resolve().parents[2];h=(root / 'patches/doa3/xemu-doa3-radial-code.h').read_text()
blocks=[(int(a,16),bytes(int(v,16)for v in b.split(',')))for a,n,b in re.findall(r'\{(0x[0-9a-f]+),(\d+),\{([^}]+)\}\}',h.split('doa3_radial_helpers[] = {')[1].split('};')[0])]
sites=[]
for a,n,old,new in re.findall(r'\{(0x[0-9a-f]+),(\d+),\{([^}]+)\},\{([^}]+)\}\}',h.split('doa3_radial_sites[] = {')[1].split('};')[0]):
 sites.append((int(a,16),bytes(int(v,16)for v in old.split(',')),bytes(int(v,16)for v in new.split(','))))
assert len(sites)==4
stream=args.ram.open('rb');ram=mmap.mmap(stream.fileno(),0,access=mmap.ACCESS_READ);assert len(ram)==128*1024*1024
u32=lambda b:struct.unpack('<I',b)[0]
def physical(a):
 pde=u32(ram[0xf000+(a>>22)*4:0xf004+(a>>22)*4]);assert pde&1
 if pde&0x80:return (pde&0xffc00000)+(a&0x3fffff),bool(pde&2)
 q=(pde&~4095)+((a>>12)&1023)*4;pte=u32(ram[q:q+4]);assert pte&1
 return (pte&~4095)+(a&4095),bool((pde&pte)&2)
def original(a,n):
 out=bytearray()
 while n:
  q,w=physical(a);k=min(n,4096-(a&4095));out+=ram[q:q+k];a+=k;n-=k
 return bytes(out)
def machine(install=True):
 u=Uc(UC_ARCH_X86,UC_MODE_32);mapped=set()
 def page(a):
  a&=~4095
  if a in mapped:return
  q,w=physical(a);u.mem_map(a,4096,UC_PROT_READ|UC_PROT_EXEC|(UC_PROT_WRITE if w else 0));u.mem_write(a,ram[q:q+4096]);mapped.add(a)
 def fault(u,t,a,n,v,d):
  try:page(a);return True
  except (AssertionError,ValueError):return False
 u.hook_add(UC_HOOK_MEM_UNMAPPED,fault);u.mem_map(0x10000000,0x10000)
 if install:
  for a,b in blocks:
   assert original(a,len(b))==b'\x90'*len(b),(hex(a),'helper not pristine')
   page(a);u.mem_write(a,b)
  for a,old,new in sites:
   assert original(a,len(old))==old,(hex(a),'caller not original')
   page(a);u.mem_write(a,new)
  for a,b in blocks:u.mem_protect(a&~4095,4096,UC_PROT_READ|UC_PROT_EXEC)
 return u,page
def write(m,a,b):
 u,page=m
 for q in range(a&~4095,(a+len(b)+4095)&~4095,4096):
  if not 0x10000000<=q<0x10010000:page(q)
 u.mem_write(a,b)
def put(m,a,v):write(m,a,struct.pack('<I',v))
def get(m,a):
 u,page=m;page(a);return u32(u.mem_read(a,4))
def call(m,pc,params=()):
 u,page=m;sp=0x10008000;put(m,sp,0x1000fff0)
 for i,v in enumerate(params):put(m,sp+4+i*4,v)
 u.reg_write(UC_X86_REG_ESP,sp);u.reg_write(UC_X86_REG_FPCW,0x23f);u.reg_write(UC_X86_REG_FPTAG,0xffff)
 u.emu_start(pc,0x1000fff0,count=2000000)
 assert u.reg_read(UC_X86_REG_EIP)==0x1000fff0,hex(u.reg_read(UC_X86_REG_EIP))
result={'scope':'actual original67790/671D0/68590 including6B390/67400/675E0; no APIstubs; parameter preparation, not GPU pixels','ram_sha256':hashlib.sha256(ram).hexdigest(),'onsets':[]}
for rate in [60,90,120]:
 for zoom in [0x3f8147ae,0x3f828f5c]:
  m=machine();write(m,0x2fd55c,bytes([rate]));write(m,0x49238d,b'\xfe');put(m,0x492338,0x80000112)
  write(m,0x10001000,struct.pack('<6I',6,3,0,200,0,0));call(m,0x67790,(0,0x10001000))
  assert get(m,0x492338)==0 and m[0].mem_read(0x49238d,1)[0]==254
  call(m,0x671d0,(zoom,));trace=[]
  for i in range(math.ceil(3*rate/60)+1):
   call(m,0x68590);trace.append([get(m,0x492338),m[0].mem_read(0x49238d,1)[0]])
  assert trace[0][1]==0 and trace[-1][1]==200 and all(q<=200 for t,q in trace)
  assert bool(trace[0][0]&0x80000000)==(rate!=60)
  result['onsets'].append({'rate':rate,'zoom':hex(zoom),'trace':trace})
for alpha,x,y in [(254,0x3f8147ae,0x3f8147ae),(240,0x3f828f5c,0x3f828f5c),(200,0x3f8147ae,0x3f828f5c),(200,0x3f81eb85,0x3f81eb85)]:
 m=machine();write(m,0x2fd55c,b'\x78');write(m,0x10001000,struct.pack('<6I',6,3,0,alpha,0,0));call(m,0x67790,(0,0x10001000));put(m,0x49235c,x);put(m,0x492360,y);call(m,0x68590);assert get(m,0x492338)==1
m=machine();write(m,0x2fd55c,b'\x78');put(m,0x492378,12345);put(m,0x492370,0);write(m,0x47e795,b'\x01');call(m,0x68590);assert get(m,0x492378)==0
# Exact native60 parameter-record continuation, with versus without owned CALLs.
a,b=machine(False),machine(True)
for m in [a,b]:write(m,0x2fd55c,b'\x3c')
for i in range(24):
 call(a,0x68590);call(b,0x68590)
 assert a[0].mem_read(0x4921b8,0x1d8)==b[0].mem_read(0x4921b8,0x1d8)
result.update(negative_controls=4,native60_record_comparisons=24,paused_transient_auxiliary_current_cleared=True)
if args.output:args.output.write_text(json.dumps(result,indent=2))
print('PASS: 6 original constructor/onset contexts, 4 unsupported controls, 24 exact native parameter records and paused auxiliary current')
ram.close();stream.close()
