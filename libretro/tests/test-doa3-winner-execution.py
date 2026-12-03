#!/usr/bin/env python3
"""Actual scattered winner helper and original pure Start predicate; optional private XBE."""
import sys,re,json,struct,itertools,argparse
from pathlib import Path
from unicorn import *
from unicorn.x86_const import *
p=argparse.ArgumentParser();p.add_argument('--xbe',required=True,type=Path);args=p.parse_args()
R=Path(__file__).resolve().parents[2];H=R / 'patches/doa3/xemu-doa3-wait.h';header=(R / 'patches/doa3/xemu-doa3-winner-code.h').read_text()
helpers=[(int(m[1],16),int(m[2]),m[3].replace('0x','').replace(',','')) for m in re.finditer(r'\{(0x[0-9a-f]+),(\d+),\{([^}]+)\}\}',header)]
entry=int(re.search('DOA3_WINNER_ENTRY=(0x[0-9a-f]+)',header)[1],16);man={'entry':entry,'helpers':helpers}
resume_pcs={int(v,16) for v in re.findall(r'DOA3_WINNER_RESUME[12]=(0x[0-9a-f]+)',header)}
x=args.xbe.read_bytes();u32=lambda o:struct.unpack_from('<I',x,o)[0];secs=[]
for j in range(u32(0x11c)):
 h=u32(0x120)-u32(0x104)+j*56;secs.append((u32(h+4),u32(h+12),u32(h+16)))
def xv(a,n):
 for va,raw,sz in secs:
  if va<=a and a+n<=va+sz:return x[raw+a-va:raw+a-va+n]
 raise ValueError(hex(a))
u=Uc(UC_ARCH_X86,UC_MODE_32);u.mem_map(0x10000,0x990000)
for a,n in [(0x705c0,0x4c),(0x7e4e0,0x26)]:u.mem_write(a,xv(a,n))
for m in re.finditer(r'\{(0x[0-9a-f]+), \{([^}]+)\}\}',H.read_text()):
 b=bytes(int(v,16) for v in m[2].split(','));u.mem_write(int(m[1],16),b)
for a,n,b in man['helpers']:u.mem_write(a,bytes.fromhex(b))
S=0x800000;stop=0x71cb7;calls=[];edge=None
regs=[UC_X86_REG_EAX,UC_X86_REG_ECX,UC_X86_REG_EDX,UC_X86_REG_EBX,UC_X86_REG_EBP,UC_X86_REG_ESI,UC_X86_REG_EDI]
init=[0x1234,0x2345,0x3456,0x4567,100,0x6789,0x789a]
def w(a,v,n=4):u.mem_write(a,v.to_bytes(n,'little'))
def rd(a,n=4):return int.from_bytes(u.mem_read(a,n),'little')
def hook(u,a,n,d):
 if a==stop:u.emu_stop();return
 if a!=0x9e562:return
 sp=u.reg_read(UC_X86_REG_ESP);arg=rd(sp+4)
 # Real native-yield saved return includes any scatter tail jump before LEA.
 if rd(sp)!=stop:assert rd(sp) in resume_pcs,hex(rd(sp))
 calls.append(arg);w(0x1c3360,rd(0x1c3360)+arg)
 for p in range(4):w(0x5e5ee0+44*p,(16 if len(calls)==1 and edge==p else 0))
 for r,v in zip(regs[:3],[0xaabb,0xbbcc,0xccdd]):u.reg_write(r,v)
 u.reg_write(UC_X86_REG_EFLAGS,0x246)
 u.reg_write(UC_X86_REG_ESP,sp+4);u.reg_write(UC_X86_REG_EIP,rd(sp))
u.hook_add(UC_HOOK_CODE,hook)
count=0
for rate,local,busy,human,partner,team,ed in itertools.product([60,90,120],[0,1,2],[0,1],range(4),range(4),[0,1],[None,0,1,2,3]):
 calls.clear();edge=ed
 for r,v in zip(regs,init):u.reg_write(r,v)
 u.reg_write(UC_X86_REG_ESP,S);u.reg_write(UC_X86_REG_EFLAGS,0x246)
 w(S,stop);w(S+4,1);w(S+28,local)
 w(0x480b70,1,1);w(0x4a0474,3);w(0x48e613,1,1);w(0x2fd55c,rate,1);w(0x2fd558,{60:0x3f800000,90:0x3f2aaaab,120:0x3f000000}[rate]);w(0x1c3360,2 if rate==90 else 1)
 w(0x4a1048,busy,1);w(0x4a1010,0,1);w(0x4a2120,0,1)
 for j in range(2):w(0x484c48+104*j,1 if human&(1<<j) else 0,1);w(0x47e730+j,1 if partner&(1<<j) else 0,1)
 w(0x48e612,team,1);u.mem_write(0x2fd550,bytes([0,1,2,3]))
 for p in range(4):w(0x5e5ee0+44*p,0)
 valid=local in [0,1] and(local==1 or not busy) and ed is not None and any(human&(1<<j) and(ed==j or(team and partner&(1<<j) and ed==j+2)) for j in range(2))
 u.emu_start(man['entry'],0,count=20000)
 expected=[1] if rate==60 or valid else [1,1]
 assert calls==expected,(rate,local,busy,human,partner,team,ed,calls,expected)
 assert u.reg_read(UC_X86_REG_ESP)==S+4
 assert [u.reg_read(r) for r in regs]==[0xaabb,0xbbcc,0xccdd]+init[3:]
 assert u.reg_read(UC_X86_REG_EFLAGS)&0xcd5==0x44
 count+=1
report={'cases':count,'passed':True,'actual_scattered_bytes':True,'native_yield':'ABI stub publishes next-draw edge and clobbers volatile registers; source705C0/7E4E0 executed unchanged','scope':'Start selected human/partner, local0/1/2, busy and teams; OFF/native fallback; exact1+1sleep withoutacceptededge; no guest pad writes'}
print(report)
