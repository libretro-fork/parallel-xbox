#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Compile ACTUAL old/new helpers separately and compare complete transcripts."""
from pathlib import Path
import subprocess,tempfile,os,shlex,json
runner=shlex.split(os.environ.get('TEST_RUNNER',''));flags=shlex.split(os.environ.get('CFLAGS','-O1 -g -fsanitize=address,undefined -fno-sanitize-recover=all'))
r=Path(__file__).resolve().parents[2];headers=r/'patches/doa3'
old=(r/'libretro/tests/reference/ready-memory-original.h').read_text();new=(headers/'xemu-doa3-ready-memory.h').read_text()
a=old.index('#define DOA3_READY_MAP_PROTECTED');b=len(old)
expected=old[a:b].replace('Doa3ReadyPoolRead','Doa3ReadyRead').replace('return doa3_ready_pool_word(doa3_ready_map_physical,t,a,v);','uint8_t b[4];if(a>UINT32_MAX-3||!doa3_ready_map_physical(t,a,b,4))return false;*v=(uint32_t)b[0]|((uint32_t)b[1]<<8)|((uint32_t)b[2]<<16)|((uint32_t)b[3]<<24);return true;')
assert new[new.index('#define DOA3_READY_MAP_PROTECTED'):new.rindex('#endif')]==expected
source=old;a=source.index('static inline uint32_t doa3_ready_u32');b=source.index('static inline bool doa3_ready_pool_word',a)
read=(headers/'xemu-doa3-ready-read.h').read_text();assert read[read.index('static inline uint32_t doa3_ready_u32'):read.rindex('#endif')]==source[a:b].replace('Doa3ReadyFileRead','Doa3ReadyRead')
assert '#include "xemu-doa3-ready-file.h"' not in new and '#include "xemu-doa3-ready-pool.h"' not in new
mutants={
 'omit-host-identity':('host!=t->ram_host+a','false'),
 'omit-PT-tracking':('!doa3_ready_map_protect(t,a,0,1)','false'),
 'omit-data-tracking':('!doa3_ready_map_protect(t,pa,a,2)','false'),
 'omit-RW-gate':('(write&&!(e&2))','false'),
 'omit-CPU-WP':('(c->cr0&0x80010001)!=0x80010001','(c->cr0&0x80000001)!=0x80000001'),
}
for cc in shlex.split(os.environ.get('TEST_COMPILERS','gcc clang')):
 with tempfile.TemporaryDirectory() as td:
  t=Path(td);(t/'xemu-doa3-ready-read.h').write_text(read)
  def build(header,negative=False):
   exe=t/'test';subprocess.run([cc,*flags,'-Wall','-Wextra','-Werror','-DREADY_MEMORY_HEADER="'+str(header)+'"',str(r/'libretro/tests/test-doa3-ready-memory.c'),'-o',str(exe)],check=True)
   x=subprocess.run([*runner,str(exe)],capture_output=True,text=True)
   if negative:assert x.returncode!=0,(cc,x.stdout,x.stderr)
   else:assert x.returncode==0,(cc,x.stdout,x.stderr)
   return x.stdout.strip()
  reference=build(r/'libretro/tests/reference/ready-memory-original.h');h=t/'memory.h';h.write_text(new);candidate=build(h);assert candidate==reference,(reference,candidate)
  print(cc,'original == extraction',candidate,flush=True)
  for name,(a,b) in mutants.items():
   assert a in new;h.write_text(new.replace(a,b));build(h,True);print(cc,'killed',name,flush=True)
print('Exact normalized source parity and no tiny planner/pool dependencies PASS',flush=True)
