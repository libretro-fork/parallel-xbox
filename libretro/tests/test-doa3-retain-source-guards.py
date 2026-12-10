#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Actual retained source checker; asset-free by default, optional private RAM.

DOA3_RAM is an original128MiB physical RAM dump with CR3F000. Only the32KiB
code window is borrowed/read; no game bytes are committed or whole RAM copied.
"""
from pathlib import Path
import hashlib,json,mmap,os,re,shlex,struct,subprocess,tempfile
here=Path(__file__).resolve().parent
root=here.parent.parent
source=(root/'patches/doa3/xemu-doa3-retain-runtime.inc').read_text()
a=source.index('retain_loader_sources[] = {');z=source.index('};',a)
rows=[(int(a,16),int(n),int(h,16))for a,n,h in re.findall(r'\{0x([0-9a-f]+), (\d+), UINT64_C\(0x([0-9a-f]+)\)\}',source[a:z])]
assert (0x80020,70,0x25f0bb64ec49a65b)in rows and (0x80070,48,0xd88e61107b38f559)in rows
assert {a+i for a,n,h in rows if a in [0x80020,0x80070]for i in range(n)}==set(range(0x80020,0x800a0))-set(range(0x80066,0x80070))
a=source.index('static inline bool doa3_retain_runtime_sources(');b=source.index('{',a);depth=1;z=b+1
while depth:
 depth+=(source[z]=='{')-(source[z]=='}');z+=1
function=source[a:z]
code=bytearray(((i*17+29)&255)for i in range(0x8000))
code[0x80065-0x79000]=0xc3;code[0x80066-0x79000:0x80070-0x79000]=b'\x90'*10
private=bool(os.environ.get('DOA3_RAM'))
if private:
 with open(os.environ['DOA3_RAM'],'rb')as f:
  with mmap.mmap(f.fileno(),0,access=mmap.ACCESS_READ)as ram:
   assert len(ram)==0x8000000
   u=lambda p:struct.unpack_from('<I',ram,p)[0]
   for va in range(0x79000,0x81000,4096):
    pde=u(0xf000+(va>>22)*4);assert pde&1
    if pde&128:pa=(pde&0xffc00000)+(va&0x3fffff)
    else:
     pte=u((pde&~4095)+((va>>12)&1023)*4);assert pte&1;pa=(pte&~4095)+(va&4095)
    code[va-0x79000:va-0x79000+4096]=ram[pa:pa+4096]
 # Input may already own Blink; restore ONLY testedpadding for pristinecontrol.
 code[0x80066-0x79000:0x80070-0x79000]=b'\x90'*10

def fnv(data):
 h=14695981039346656037
 for x in data:h=((h^x)*1099511628211)&0xffffffffffffffff
 return h
if private:
 for a,n,h in rows:assert fnv(code[a-0x79000:a-0x79000+n])==h,hex(a)
compilers=shlex.split(os.environ.get('TEST_COMPILERS','gcc clang'))
flags=shlex.split(os.environ.get('CFLAGS','-O1 -g -fsanitize=address,undefined -fno-sanitize-recover=all'))
report={'private_original_source':private,'production_source_sha256':hashlib.sha256(source.encode()).hexdigest(),'compilers':[],'gpu_used':False}
with tempfile.TemporaryDirectory()as td:
 p=Path(td);data=p/'code.bin';data.write_bytes(code)
 def unit(rs,func):
  table='static const struct {uint32_t address;unsigned bytes;uint64_t hash;} retain_loader_sources[]={\n'
  for a,n,h in rs:table+='{0x%x,%d,UINT64_C(0x%x)},\n'%(a,n,h if private else fnv(code[a-0x79000:a-0x79000+n]))
  return table+'};\n'+func
 for cc in compilers:
  def run(rs,func,negative=False):
   (p/'source-under-test.inc').write_text(unit(rs,func));exe=p/'guard'
   subprocess.run([cc,*flags,'-Wall','-Wextra','-Werror','-I'+str(p),str(here/'test-doa3-retain-source-guards.c'),'-o',str(exe)],check=True)
   x=subprocess.run([str(exe),str(data)],capture_output=True,text=True)
   assert (x.returncode!=0)==negative,(cc,x.returncode,x.stdout,x.stderr)
   if not negative:print(cc,x.stdout.strip(),flush=True)
  run(rows,function)
  mutants={
   'old-padding-inclusive-span':([(a,n,h)for a,n,h in rows if a not in [0x80020,0x80070]]+[(0x80020,128,fnv(code[0x7020:0x70a0]))],function),
   'unguarded-ret':([(a,69 if a==0x80020 else n,h)for a,n,h in rows],function),
   'unguarded-last-byte':([(a,47 if a==0x80070 else n,h)for a,n,h in rows],function),
   'omit-source-hash':(rows,function.replace('hash != retain_loader_sources[i].hash','false && hash != retain_loader_sources[i].hash')),
   'omit-table-owner':(rows,function.replace('m.table[i] >= retain_runtime.physical','false')),
   'omit-data-owner':(rows,function.replace('m.map[i].pa >= retain_runtime.physical','false')),
  }
  # Mutatedtables are independentfixtures: their expectedhash covers THEIRspan.
  for name,(rs,func)in mutants.items():
   if private:rs=[(a,n,fnv(code[a-0x79000:a-0x79000+n]))for a,n,h in rs]
   run(rs,func,True);print(cc,'killed',name,flush=True)
  report['compilers'].append({'name':cc,'positive':True,'mutants_killed':list(mutants)})
if os.environ.get('TEST_OUTPUT'):
 out=Path(os.environ['TEST_OUTPUT']);out.mkdir(parents=True,exist_ok=True);(out/'retain-source-guards.json').write_text(json.dumps(report,indent=2)+'\n')
