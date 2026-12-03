#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Optional original full blink/RNG reference. Requires private USA RAM and captured FS base."""
import argparse,json,re,struct
from pathlib import Path
from unicorn import *
from unicorn.x86_const import *
p=argparse.ArgumentParser(description=__doc__);p.add_argument('--ram',type=Path,required=True);p.add_argument('--kpcr',type=lambda x:int(x,0),required=True);p.add_argument('--output',type=Path,required=True);args=p.parse_args()
r=args.ram.read_bytes();assert len(r)==128*1024*1024;fsbase=args.kpcr
root=Path(__file__).resolve().parents[2];h=(root / 'patches/doa3/xemu-doa3-blink-code.h').read_text()
j={'helpers':[(int(a,16),int(n),bytes(int(v,16)for v in b.split(',')).hex())for a,n,b in re.findall(r'\{(0x[0-9a-f]+),(\d+),\{([^}]+)\}\}',h.split('doa3_blink_helpers[]=')[1].split('};')[0])], 'sites':[(int(a,16),bytes(int(v,16)for v in n.split(',')).hex(),bytes(int(v,16)for v in b.split(',')).hex())for a,size,n,b in re.findall(r'\{(0x[0-9a-f]+),(\d+),\{([^}]+)\},\{([^}]+)\}\}',h.split('doa3_blink_sites[]=')[1].split('};')[0])]}
entries=[int(re.search('DOA3_BLINK_'+n+'=(0x[0-9a-f]+)',h)[1],16)for n in ['INIT','FORWARD','REVERSE','DRAW']];entries[:3]=[0x12a520,0x12a580,0x12a5e0];cases=[]
def rv(a,n):
 out=bytearray()
 while n:
  d=struct.unpack_from('<I',r,0xf000+4*((a>>22)&1023))[0];assert d&1
  if d&128:physical=(d&0xffc00000)+(a&0x3fffff)
  else:
   t=struct.unpack_from('<I',r,(d&~4095)+4*((a>>12)&1023))[0];assert t&1;physical=(t&~4095)+(a&4095)
  take=min(n,4096-(a&4095));out+=r[physical:physical+take];a+=take;n-=take
 return bytes(out)
class Solver:
 def __init__(self):
  self.u=Uc(UC_ARCH_X86,UC_MODE_32);self.pages=set();self.u.hook_add(UC_HOOK_MEM_UNMAPPED,self.missing);self.u.mem_map(0x7f000000,0x100000);self.pages.update(range(0x7f000000,0x7f100000,4096));self.u.reg_write(UC_X86_REG_FPCW,0x37f)
 def missing(self,u,t,a,n,v,d):
  a&=~4095
  try:b=rv(a,4096)
  except:return False
  u.mem_map(a,4096);u.mem_write(a,b);self.pages.add(a);return True
 def ensure(self,a,n):
  for p in range(a&~4095,(a+n+4095)&~4095,4096):
   if p not in self.pages:assert self.missing(self.u,0,p,4096,0,None)
 def write(self,a,b):self.ensure(a,len(b));self.u.mem_write(a,b)
 def read(self,a,n):self.ensure(a,n);return bytes(self.u.mem_read(a,n))
assert rv(0x47e727,1)==b"\x01" and rv(0x484d74+rv(0x48e611,1)[0],1)==b"\x3b"
assert struct.unpack("<I",rv(0x8ec220,4))[0]==0x868860 and rv(0x36aff8+2*rv(0x8688f4,1)[0],2)==b"\x3b\x00"
# Pin every consumed span against the actual immutable snapshot, before any emulation.
for address,size,want in re.findall(r'\{(0x[0-9a-f]+),(\d+),UINT64_C\((0x[0-9a-f]+)\)\}',h.split('doa3_blink_source[]=')[1].split('};')[0]):
 value=14695981039346656037
 for byte in rv(int(address,16),int(size)):value=((value^byte)*1099511628211)&((1<<64)-1)
 assert value==int(want,16),(address,'source fingerprint')
# Counter pages must be writable in the captured guest page tables.
for address in [0x39cc98,0x39cd47]:
 directory=struct.unpack_from('<I',r,0xf000+4*((address>>22)&1023))[0]
 entry=directory if directory&128 else struct.unpack_from('<I',r,(directory&~4095)+4*((address>>12)&1023))[0]
 assert directory&2 and entry&2
def machine(owned,rate):
 z=Solver();z.u.mem_map(0,4096);z.u.mem_write(0,rv(fsbase,4096));z.pages.add(0);z.write(0x2fd55c,struct.pack('<I',rate));z.rng=[]
 z.u.hook_add(UC_HOOK_CODE,lambda u,a,n,d:z.rng.append(u.reg_read(UC_X86_REG_EAX)),begin=0x18ee81,end=0x18ee81)
 if owned:
  for a,n,b in j['helpers']:z.write(a,bytes.fromhex(b))
  for a,n,b in j['sites']:z.write(a,bytes.fromhex(b))
  for page in {a&~4095 for a,n,b in j['helpers']}|{a&~4095 for a,n,b in j['sites']}:
   z.u.mem_protect(page,4096,UC_PROT_READ|UC_PROT_EXEC)
 # Original RNG text RX as well; only actual data/TLS writes are permitted.
 for a in [0x159000,0x18e000,0x192000]:z.ensure(a,4096);z.u.mem_protect(a,4096,UC_PROT_READ|UC_PROT_EXEC)
 return z
def call(z,a):
 z.write(0x7f0fe000,struct.pack('<2I',0x7f0ff000,0));z.u.reg_write(UC_X86_REG_ESP,0x7f0fe000);z.u.emu_start(a,0x7f0ff000,count=1000000);assert z.u.reg_read(UC_X86_REG_EIP)==0x7f0ff000
 return z.u.reg_read(UC_X86_REG_EAX)
def records(z):return [list(struct.unpack('<2I',z.read(0x39cc98+i*24,8)))for i in range(8)]
def decoded(z):return [[c&65535 if c&0x80000000 else c,s]for c,s in records(z)]
for direction,a,entry in [('forward',0x12a580,entries[1]),('reverse',0x12a5e0,entries[2])]:
 stock=machine(False,60);call(stock,0x12a520);history=[records(stock)];rng=[list(stock.rng)]
 for n in range(360):call(stock,a);history.append(records(stock));rng.append(list(stock.rng))
 for rate,frames,step in [(60,360,6),(90,540,4),(120,720,3)]:
  z=machine(True,rate);call(z,entries[0]);assert decoded(z)==history[0]and z.rng==rng[0]
  for n in range(1,frames+1):
   call(z,entry);tick=n*step//6
   assert decoded(z)==history[tick],(direction,rate,n,tick,decoded(z),history[tick]);assert z.rng==rng[tick],(direction,rate,n,'rng')
   # Draw adapter exposes the same native sprite-selector input on EVERY draw.
   for c,s in records(z):
    z.u.reg_write(UC_X86_REG_ECX,c);z.u.reg_write(UC_X86_REG_EFLAGS,0x247);call(z,entries[3]);assert z.u.reg_read(UC_X86_REG_ECX)==(c&65535)and z.u.reg_read(UC_X86_REG_EAX)==0x55555556 and z.u.reg_read(UC_X86_REG_EFLAGS)==0x247
  cases.append({'direction':direction,'rate':rate,'draws':frames,'native_ticks':360,'rng_calls':len(z.rng),'all_records_and_rng_exact':True,'helper_and_rng_pages':'RX'})
 print(direction,'PASS native recurrence/RNG allrates')
# Legacy active partial cycles decrement unchanged and type only at real transition.
for direction,entry,orig in [('forward',entries[1],0x12a580),('reverse',entries[2],0x12a5e0)]:
 for rate in [60,90,120]:
  z=machine(True,rate);stock=machine(False,rate)
  for n in range(1,4):
   call(z,entry);call(stock,orig)
   # first three updates no counter reaches boundary in supplied32
   assert records(z)==records(stock)
# Every supplied legacy record reaches precisely its native original per-call
# first boundary; no guessed saved-FPS migration or immediate high-bit marking.
for direction,entry in [('forward',entries[1]),('reverse',entries[2])]:
 for rate in [60,90,120]:
  z=machine(True,rate);initial=records(z);first={}
  for draw in range(1,151):
   call(z,entry)
   for i,(counter,state)in enumerate(records(z)):
    if i in first:continue
    old,oldstate=initial[i]
    if counter&0x80000000:
     expected=old+1 if direction=='forward' else ((rate*2 if oldstate else 80)-old)//2+1
     assert draw==expected,(direction,rate,i,draw,expected)
     assert state==1-oldstate and(counter&65535)<=120
     first[i]=draw
    else:assert state==oldstate and counter==(old-draw if direction=='forward' else old+2*draw)
  assert len(first)==8
# Mixed rates preserve sixth remainder; OFF is six not a destructive rebase.
z=machine(True,120);call(z,entries[0]);call(z,entries[1]);before=records(z);assert all((c>>16)&7==3 for c,s in before)
z.write(0x2fd55c,struct.pack('<I',60));call(z,entries[1]);assert all((c>>16)&7==3 for c,s in records(z))
args.output.write_text(json.dumps({'cases':cases,'legacy_partial_cycle':True,'OFF_fraction_retained':True,'physical_scanout':'not tested'},indent=2));print('PASS legacy and OFF phase')
