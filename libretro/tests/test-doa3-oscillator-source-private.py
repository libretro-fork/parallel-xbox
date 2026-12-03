#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Optional original USA setter/pause/RNG-tail recurrence; private RAM is not distributed."""
import argparse,json,re,struct
from pathlib import Path
from unicorn import *
from unicorn.x86_const import *
p=argparse.ArgumentParser(description=__doc__);p.add_argument('--ram',type=Path,required=True);p.add_argument('--kpcr',type=lambda x:int(x,0),required=True);p.add_argument('--output',type=Path,required=True);args=p.parse_args();r=args.ram.read_bytes();assert len(r)==128*1024*1024
root=Path(__file__).resolve().parents[2];h=(root / 'patches/doa3/xemu-doa3-oscillator-code.h').read_text();gh=(root / 'patches/doa3/xemu-doa3-genra-code.h').read_text();decode=lambda s:bytes(int(v,16)for v in s.split(','))
j={'helpers':[(int(a,16),int(n),decode(b).hex())for a,n,b in re.findall(r'\{(0x[0-9a-f]+),(\d+),\{([^}]+)\}\}',h.split('doa3_oscillator_helpers[]=')[1].split('};')[0])], 'sites':[(int(a,16),decode(n).hex(),decode(b).hex())for a,size,n,b in re.findall(r'\{(0x[0-9a-f]+),(\d+),\{([^}]+)\},\{([^}]+)\}\}',h.split('doa3_oscillator_sites[]=')[1].split('};')[0])]}
g={'helpers':[(a,decode(b).hex())for a,n,b in re.findall(r'\{(0x[0-9a-f]+),(\d+),\{([^}]+)\}\}',gh.split('doa3_genra_helpers[]=')[1].split('};')[0])]}
site=next((int(a,16),int(size),decode(b))for a,size,n,b in re.findall(r'\{(0x[0-9a-f]+),(\d+),\{([^}]+)\},\{([^}]+)\}\}',gh.split('doa3_genra_sites[]=')[1].split('};')[0])if int(a,16)==0xf07f0);gentry=site[0]+site[1]+struct.unpack('<i',site[2][-4:])[0];results=[]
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
assert rv(0x480b70,1)==b'\x01' and rv(0x4a0474,4)==struct.pack('<I',2) and rv(0x484d74+rv(0x48e611,1)[0],1)==b'\x49'
for address,size,want in re.findall(r'\{(0x[0-9a-f]+),(\d+),UINT64_C\((0x[0-9a-f]+)\)\}',h.split('doa3_oscillator_source[]=')[1].split('};')[0]):
 value=14695981039346656037
 for byte in rv(int(address,16),int(size)):value=((value^byte)*1099511628211)&((1<<64)-1)
 assert value==int(want,16),(address,'source fingerprint')
def create(owned,rate):
 z=Solver();z.u.mem_map(0,4096);z.u.mem_write(0,rv(args.kpcr,4096));z.pages.add(0);z.write(0x2fd55c,struct.pack('<I',rate));z.write(0x48e613,bytes([rate!=60]));z.write(0x2fd558,struct.pack('<I',{60:0x3f800000,90:0x3f2aaaab,120:0x3f000000}[rate]));z.rng=[];z.calls=0
 z.u.hook_add(UC_HOOK_CODE,lambda u,a,n,d:z.rng.append(u.reg_read(UC_X86_REG_EAX)),begin=0x18ee81,end=0x18ee81)
 if owned:
  for a,n,b in j['helpers']:z.write(a,bytes.fromhex(b))
  for a,n,b in j['sites']:z.write(a,bytes.fromhex(b))
  for a,b in g['helpers']:z.write(int(a,0)if isinstance(a,str)else a,bytes.fromhex(b))
  pages={a&~4095 for a,n,b in j['helpers']}|{(int(a,0)if isinstance(a,str)else a)&~4095 for a,b in g['helpers']}|{0xeb000}
  for page in pages:z.ensure(page,4096);z.u.mem_protect(page,4096,UC_PROT_READ|UC_PROT_EXEC)
 for a in [0x159000,0x18e000,0x192000]:z.ensure(a,4096);z.u.mem_protect(a,4096,UC_PROT_READ|UC_PROT_EXEC)
 return z
def call(z,a,frame=False):
 sp=0x7f0fe000
 if frame:
  z.write(sp,struct.pack('<8I',0x44444444,0,0,0,0,0,0,0x7f0ff000));z.u.reg_write(UC_X86_REG_EBX,0)
 else:z.write(sp,struct.pack('<I',0x7f0ff000))
 z.u.reg_write(UC_X86_REG_ESP,sp)
 try:z.u.emu_start(a,0x7f0ff000,count=1000000)
 except Exception as e:raise RuntimeError((str(e),hex(z.u.reg_read(UC_X86_REG_EIP)),state(z)))
 assert z.u.reg_read(UC_X86_REG_EIP)==0x7f0ff000,hex(z.u.reg_read(UC_X86_REG_EIP))
def state(z):return {'current':z.read(0x373e28,1)[0],'target':z.read(0x373e29,1)[0],'wait':struct.unpack('<I',z.read(0x86cf6c,4))[0],'active':z.read(0x86cb24,1)[0],'previous_active':z.read(0x86caae,1)[0]}
base=create(False,60);states=[state(base)];streams=[[]]
for n in range(360):call(base,0xebac9,True);states.append(state(base));streams.append(list(base.rng))
print('baseline',states[:2],states[-1],len(base.rng))
for rate,frames,step in[(60,360,6),(90,540,4),(120,720,3)]:
 z=create(True,rate)
 for draw in range(1,frames+1):
  call(z,0xebac9,True);call(z,gentry);tick=draw*step//6
  assert state(z)==states[tick],(rate,draw,tick,state(z),states[tick]);assert z.rng==streams[tick],(rate,draw,'rng')
 results.append({'rate':rate,'world_passes':frames,'native_opportunities':360,'full_original_setter_pause_tail_state_and_RNG_stream_match':True,'RNG_calls':len(z.rng),'counter_write_owner':'only existingGenraAdvance','helper_and_source_RX':True});print('PASS',rate,frames)
# Controlled pause, OFF/rate switches and a complete mapped-memory restore.
z=create(True,120);reference=create(False,60);native_steps=0;restored=False
schedule=[120]*15+[60]*10+[90]*21+[120]*12
for draw,rate in enumerate(schedule):
 step={60:6,90:4,120:3}[rate];z.write(0x2fd55c,struct.pack('<I',rate));z.write(0x48e613,bytes([rate!=60]));z.write(0x2fd558,struct.pack('<I',{60:0x3f800000,90:0x3f2aaaab,120:0x3f000000}[rate]));paused=draw in[4,5,6,30,31]
 z.write(0x47e795,bytes([paused]));reference.write(0x47e795,bytes([paused]));word=struct.unpack('<I',z.read(0x86cd50,4))[0];phase=(word&0x7fffffff)%6 if word&0x80000000 else 0;opportunity=rate==60 or phase+step>=6
 call(z,0xebac9,True)
 if paused or opportunity:call(reference,0xebac9,True)
 if not paused:call(z,gentry);native_steps+=opportunity
 assert state(z)==state(reference)and z.rng==reference.rng,('switch',draw,rate,state(z),state(reference))
 if draw==17:
  old=z;z=create(True,rate)
  for page in old.pages:z.ensure(page,4096);z.u.mem_write(page,bytes(old.u.mem_read(page,4096)))
  z.u.context_restore(old.u.context_save());z.rng=list(old.rng);restored=True
assert restored
print('PASS pause/OFF/rate-switch/fullmappedrestore',native_steps)
args.output.write_text(json.dumps({'scope':'actual frozen38 originalEBAC9setter/pause/oscillator/cleanup +originalRNG/TLS; fixed originalstageinputs while recurrence evolves. ExistingGenraAdvance drives mathematicalworldpasscounter; not GPU nor completeF0750callee replay','results':results,'pause_OFF_rate_switch_and_full_mapped_restore':True,'native_steps_in_switch_control':native_steps},indent=2))
