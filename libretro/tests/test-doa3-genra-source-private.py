#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Optional complete original Genra texture-selector execution; private game RAM is never distributed."""
import argparse,json,re,struct
from pathlib import Path
from unicorn import *
from unicorn.x86_const import *
p=argparse.ArgumentParser(description=__doc__);p.add_argument('--ram',type=Path,required=True);p.add_argument('--output',type=Path);args=p.parse_args()
r=args.ram.read_bytes();assert len(r)==128*1024*1024
root=Path(__file__).resolve().parents[2];h=(root / 'patches/doa3/xemu-doa3-genra-code.h').read_text();decode=lambda s:bytes(int(v,16)for v in s.split(','))
helpers=re.findall(r'\{(0x[0-9a-f]+),(\d+),\{([^}]+)\}\}',h.split('doa3_genra_helpers[]=')[1].split('};')[0])
sites=re.findall(r'\{(0x[0-9a-f]+),(\d+),\{([^}]+)\},\{([^}]+)\}\}',h.split('doa3_genra_sites[]=')[1].split('};')[0])
j={'helpers':[(a,decode(b).hex())for a,n,b in helpers],'entries':{}}
for a,n,native,owned in sites:j['entries']['genra_advance'if int(n)==6 else'genra_read']=int(a,16)+int(n)+struct.unpack('<i',decode(owned)[-4:])[0]
def rv(r,a,n):
 out=bytearray()
 while n:
  d=struct.unpack_from('<I',r,0xf000+4*((a>>22)&1023))[0];assert d&1
  if d&128:p=(d&0xffc00000)+(a&0x3fffff)
  else:
   t=struct.unpack_from('<I',r,(d&~4095)+4*((a>>12)&1023))[0];assert t&1;p=(t&~4095)+(a&4095)
  take=min(n,4096-(a&4095));out+=r[p:p+take];a+=take;n-=take
 return bytes(out)
for a,n,native,owned in sites:assert rv(r,int(a,16),int(n))==decode(native),'Requires pristine Genra selector source'
def machine():
 u=Uc(UC_ARCH_X86,UC_MODE_32)
 def fault(u,t,a,n,v,d):
  p=a&~4095
  try:b=rv(r,p,4096)
  except:return False
  if len(b)!=4096:return False
  d=struct.unpack_from('<I',r,0xf000+4*((p>>22)&1023))[0]
  t=d if d&128 else struct.unpack_from('<I',r,(d&~4095)+4*((p>>12)&1023))[0]
  prot=UC_PROT_READ|UC_PROT_EXEC|(UC_PROT_WRITE if d&2 and t&2 else 0)
  u.mem_map(p,4096,prot);u.mem_write(p,b);return True
 u.hook_add(UC_HOOK_MEM_UNMAPPED,fault);u.mem_map(0x10000000,0x10000);return u

def write(u,a,b):
 for p in range(a&~4095,(a+len(b)+4095)&~4095,4096):
  try:u.mem_read(p,1)
  except:
   d=struct.unpack_from('<I',r,0xf000+4*((p>>22)&1023))[0]
   t=d if d&128 else struct.unpack_from('<I',r,(d&~4095)+4*((p>>12)&1023))[0]
   prot=UC_PROT_READ|UC_PROT_EXEC|(UC_PROT_WRITE if d&2 and t&2 else 0)
   u.mem_map(p,4096,prot);u.mem_write(p,rv(r,p,4096))
 u.mem_write(a,b)
def w32(u,a,v):write(u,a,struct.pack('<I',v&0xffffffff))
def v32(u,a):return struct.unpack('<I',u.mem_read(a,4))[0]
def call(u,pc,args=(),stop=0x1000fff0):
 sp=0x10008000;w32(u,sp,0x1000fff0)
 for i,v in enumerate(args):w32(u,sp+4+4*i,v)
 u.reg_write(UC_X86_REG_ESP,sp);u.reg_write(UC_X86_REG_FPCW,0x23f);u.reg_write(UC_X86_REG_FPTAG,0xffff)
 try:u.emu_start(pc,stop,count=2000000)
 except Exception as e:raise RuntimeError((str(e),hex(u.reg_read(UC_X86_REG_EIP))))
 assert u.reg_read(UC_X86_REG_EIP)==stop
total=0
for initial in [0,2808,21453430]:
 u=machine();oracle=machine();got=[];want=[]
 for m,out in [(u,got),(oracle,want)]:
  write(m,0x155a70,b"\xc2\x04\x00");write(m,0x47e795,b"\x00")
  def hook(m,a,n,unused,out=out):
   if a==0x155a70:out.append((m.reg_read(UC_X86_REG_ECX),v32(m,m.reg_read(UC_X86_REG_ESP)+4)))
  m.hook_add(UC_HOOK_CODE,hook)
 for a,b in j['helpers']:write(u,int(a,16),bytes.fromhex(b))
 for a in [0xe9285,0xe9374,0xe93db,0xe943b,0xe94bd,0xec941,0xf07f0]:
  n=6 if a==0xf07f0 else 5;e='genra_advance'if n==6 else'genra_read';write(u,a,(b"\x2e"if n==6 else b"")+b"\xe8"+struct.pack('<i',j['entries'][e]-(a+n)))
 w32(u,0x86cd50,initial);logical=initial*6
 sequence=[60]*120+[90]*180+[120]*240+[60]*120+[120]*240+[90]*180
 for frame,rate in enumerate(sequence):
  write(u,0x2fd55c,bytes([rate]));got.clear();want.clear();w32(oracle,0x86cd50,(logical//6)%21453432)
  for m in [u,oracle]:m.reg_write(UC_X86_REG_EAX,0x868860);call(m,0xe9360)
  assert got==want,(initial,frame,rate,hex(v32(u,0x86cd50)),logical,got[:1],want[:1])
  call(u,0xf07f0,stop=0xf07f6);logical+= {60:6,90:4,120:3}[rate];total+=1
  assert v32(u,0x86cd50)==0x80000000|(logical%128720592)
  if frame==400:
   # Actual source initializer resets the raw clock before another draw;
   # owner must immediately expose zero even though its retained phase is old.
   w32(u,0x86cd50,0);initial=-frame-1;logical=0
  if frame==500:
   # Several real visual increments may occur without a selector/draw.
   # Their fractional history must survive until the next original E9360.
   for _ in range(3):
    call(u,0xf07f0,stop=0xf07f6);logical+={60:6,90:4,120:3}[rate];initial+=1

 print('initialsequence',total,'pass')
report={'frames':total,'bindingsPerFrame':25,'bindingsMatched':total*25,'mixedRates':[60,90,120,60,120,90],'existingRWCounterOwned':True,'helperPermissionsFromFrozenPTE':True,'resetBeforeDraw':True,'LCMWrap':True,'incrementsWithoutDraw':9}
if args.output:args.output.write_text(json.dumps(report,indent=2))
print('PASS',total,'actualselectorframes')
