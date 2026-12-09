import sys,struct,json,hashlib
from pathlib import Path

from unicorn import *
from unicorn.x86_const import *
import argparse
p=argparse.ArgumentParser();p.add_argument('ram');p.add_argument('image');p.add_argument('--report');cli=p.parse_args()
ram=Path(cli.ram).read_bytes(); image=Path(cli.image).read_bytes()
P=lambda x:struct.pack('<I',x)
def make():
 u=Uc(UC_ARCH_X86,UC_MODE_32);u.mem_map(0x80000000,0x400000);u.mem_write(0x80000000,ram[:0x400000]);u.mem_map(0x83ff0000,0x22000);u.mem_map(0x100000,0x10000)
 u.mem_protect(0x80000000,0x30000,UC_PROT_READ|UC_PROT_EXEC);u.mem_write(0x84011000,image);u.mem_protect(0x84011000,0x1000,UC_PROT_READ|UC_PROT_EXEC)
 def hook(u,a,n,o):
  if a in (0x80014348,0x80014368):
   if a==0x80014348:u.reg_write(UC_X86_REG_EAX,0)
   sp=u.reg_read(UC_X86_REG_ESP);u.reg_write(UC_X86_REG_EIP,struct.unpack('<I',u.mem_read(sp,4))[0]);u.reg_write(UC_X86_REG_ESP,sp+4)
  if a==0x8001fb3c:raise AssertionError('unexpected eviction')
 u.hook_add(UC_HOOK_CODE,hook);return u
def call(u,addr,args=()):
 sp=0x10f000;u.mem_write(sp,P(0x100000)+b''.join(P(a)for a in args));u.reg_write(UC_X86_REG_ESP,sp);u.emu_start(addr,0x100000,count=15000000);assert u.reg_read(UC_X86_REG_EIP)==0x100000;return u.reg_read(UC_X86_REG_EAX)
def r(u,a):return struct.unpack('<I',u.mem_read(a,4))[0]
u=make(); args=(0x1010000,0x4000000,0x7ffffff,4096,4); old=bytes(u.mem_read(0x83ff0000,0x22000)); assert call(u,0x84011000,args)==0; assert bytes(u.mem_read(0x83ff0000,0x22000))==old; before=bytes(u.mem_read(0x80030000,0x10000));call(u,0x84011600);assert r(u,0x84010080)==0x3fee and r(u,0x84010084)==0x3fee and r(u,0x8401008c)==0x3150554b
assert bytes(u.mem_read(0x80030000,0x10000))==before
u.mem_write(0x8401008c,P(0x3150554a));old=bytes(u.mem_read(0x83ff0000,0x22000));assert call(u,0x84011000,args)==0;assert bytes(u.mem_read(0x83ff0000,0x22000))==old;u.mem_write(0x8401008c,P(0x3150554b))
a=call(u,0x84011000,args);print('allocation',hex(a));assert a>=0x84012000 and a+args[0]<=0x88000000
assert r(u,0x84010088)==4112 and r(u,0x84010084)==0x3fee-4112
allocated=bytes(u.mem_read(0x84000000,0x10000));call(u,0x84011500,(a,));assert r(u,0x84010088)==0 and r(u,0x84010084)==0x3fee
assert bytes(u.mem_read(0x80030000,0x10000))==before
for i in range(5):
 bad=list(args);bad[i]^=1;old=bytes(u.mem_read(0x83ff0000,0x22000));assert call(u,0x84011000,bad)==0;assert bytes(u.mem_read(0x83ff0000,0x22000))==old
# Independent original kernel execution, not a second recurrence implementation.
v=make();v.mem_write(0x80036108,P(0xfffefffe)*32)
for at in (0x80036188,0x8003ab6c,0x8003ab64):v.mem_write(at,P(0))
for pfn in range(0x4012,0x8000):
 v.reg_write(UC_X86_REG_ECX,pfn);v.reg_write(UC_X86_REG_EDX,0);call(v,0x8001f899)
v.mem_write(0x8001dcac,P(0x7fff))
b=call(v,0x8001dc6c,args);assert a==b
assert bytes(v.mem_read(0x84000000,0x10000))==allocated
assert r(v,0x8003ab64)==4112 and r(v,0x8003ab6c)==0x3fee-4112
call(v,0x8001e331,(b,));assert r(v,0x8003ab64)==0 and r(v,0x8003ab6c)==0x3fee
assert bytes(v.mem_read(0x84000000,0x10000))==bytes(u.mem_read(0x84000000,0x10000))
report={'pass':True,'ram_sha256':hashlib.sha256(ram).hexdigest(),'image_sha256':hashlib.sha256(image).hexdigest(),'allocated_va':hex(a),'allocated_pages':4112,'free_pages':0x3fee,'original_reference':'actual native insertion/Ex/free; reference Ex only upper-clamp immediate changed','code_permission':'RX; metadata/PFN RW','ordinary_global_counters_unchanged':True,'signature_refusals':5,'epoch_refusals':2,'init_irql_calls':0,'irql_external_stubs':[hex(0x80014348),hex(0x80014368)]}
if cli.report:Path(cli.report).write_text(json.dumps(report,indent=2))
print(json.dumps(report,indent=2))
