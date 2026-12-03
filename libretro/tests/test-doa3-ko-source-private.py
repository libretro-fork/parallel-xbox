#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
import sys,struct,json
from pathlib import Path
from unicorn import *
from unicorn.x86_const import *
import argparse,re
parser=argparse.ArgumentParser(description='Optional private original-USA physical RAM source-execution probe; requires Unicorn, no game bytes distributed.')
parser.add_argument('--ram',type=Path,required=True);args=parser.parse_args()
r=args.ram.read_bytes();assert len(r)==128*1024*1024
root=Path(__file__).resolve().parents[2];h=(root / 'patches/doa3/xemu-doa3-ko-code.h').read_text()
helpers=re.findall(r'\{(0x[0-9a-f]+),\s*(\d+),\s*\{([^}]+)\}\}',h.split('doa3_ko_helpers[]=')[1].split('};')[0])
sites=re.findall(r'\{(0x[0-9a-f]+),\s*(\d+),\s*\{([^}]+)\},\s*\{([^}]+)\},(?:true|false)\}',h.split('doa3_ko_sites[]=')[1].split('};')[0])
decode=lambda s:bytes(int(v,16)for v in s.split(','))
m={'helpers':[(int(a,16),decode(b).hex())for a,n,b in helpers],'sites':[(int(a,16),decode(owned).hex())for a,n,native,owned in sites]}
def rv(r,a,n):
 out=bytearray()
 while n:
  d=struct.unpack_from('<I',r,0xf000+4*((a>>22)&1023))[0];assert d&1
  if d&128:p=(d&0xffc00000)+(a&0x3fffff)
  else:
   t=struct.unpack_from('<I',r,(d&~4095)+4*((a>>12)&1023))[0];assert t&1;p=(t&~4095)+(a&4095)
  take=min(n,4096-(a&4095));out+=r[p:p+take];a+=take;n-=take
 return bytes(out)
for a,n,native,owned in sites:assert rv(r,int(a,16),int(n))==decode(native),'Requires pristine KO source profile'

def machine():
 u=Uc(UC_ARCH_X86,UC_MODE_32)
 def fault(u,t,a,n,v,d):
  p=a&~4095
  try:b=rv(r,p,4096)
  except:return False
  u.mem_map(p,4096);u.mem_write(p,b);return True
 u.hook_add(UC_HOOK_MEM_UNMAPPED,fault);u.mem_map(0x10000000,0x10000);return u

def write(u,a,b):
 for p in range(a&~4095,(a+len(b)+4095)&~4095,4096):
  try:u.mem_read(p,1)
  except:u.mem_map(p,4096);u.mem_write(p,rv(r,p,4096))
 u.mem_write(a,b)
def w32(u,a,v):write(u,a,struct.pack('<I',v&0xffffffff))
def draw(t,owned):
 u=machine();records=[];gfx={'scale':None,'alpha':None}
 if owned:
  for a,h in m['helpers']+m['sites']:write(u,a,bytes.fromhex(h))
 def hook(u,a,n,d):
  if a in [0x69300,0x694d0,0x69460,0x69400,0x69420,0x6d1b0]:
   sp=u.reg_read(UC_X86_REG_ESP)
   if a==0x69400:gfx['scale']=bytes(u.mem_read(sp+4,8)).hex()
   if a==0x69420:gfx['alpha']=bytes(u.mem_read(sp+4,4)).hex()
   if a==0x6d1b0:
    p=struct.unpack('<I',u.mem_read(sp+4,4))[0];records.append((bytes(u.mem_read(p,8)).hex(),gfx.copy()))
   u.reg_write(UC_X86_REG_EIP,struct.unpack('<I',u.mem_read(sp,4))[0]);u.reg_write(UC_X86_REG_ESP,sp+4)
 u.hook_add(UC_HOOK_CODE,hook)
 sp=0x10008000;w32(u,sp,0x1000fff0);w32(u,sp+4,t);u.reg_write(UC_X86_REG_ESP,sp);u.reg_write(UC_X86_REG_FPCW,0x23f);u.reg_write(UC_X86_REG_FPTAG,0xffff)
 u.emu_start(0x51f40,0x1000fff0,count=1000000);assert u.reg_read(UC_X86_REG_EIP)==0x1000fff0
 return records
for t in range(61):
 a=draw(t,False);b=draw(t*6,True);assert a==b,(t,a,b)
old=draw(61,False);new=draw(6,True)
assert not old
print('PASS61 native/owned completeKOcurve glyph/scale/alpha pairs, old120 elapsed61 invisible reproduced')
Path(args.ram.name+'.ko-source-proof.json').write_text(json.dumps({'matched_native_samples':61,'method':'Complete original51F40 and6B430 on actual33RAM, only graphics API stubs record glyph ID/position/scale/alpha. No host frame model.','old120_elapsed61_draws':old,'owned_native_elapsed1_draws':new},indent=2))
