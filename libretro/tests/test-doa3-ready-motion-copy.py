#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
from pathlib import Path
import os,re,shlex,subprocess,tempfile
try:
 import resource
 resource.setrlimit(resource.RLIMIT_CORE,(0,0))
except ImportError:pass
root=Path(__file__).resolve().parents[2]
header=root/'patches/doa3/xemu-doa3-ready-motion-copy.h';source=header.read_text()
mutants={
 'third-span':source.replace('count > DOA3_READY_DECODED_SPANS','false'),
 'same-owner':source.replace('s->owner == spans[j].owner','false'),
 'gap-overlap':source.replace('s->offset != source_offset + covered','false'),
 'short-total':source.replace('covered != rounded','false'),
 'unbounded-span':source.replace('s->bytes > DOA3_READY_DECODED_MAX','false'),
 'outside-owner':source.replace('s->host + s->bytes > s->owner_host + s->owner_bytes','false'),
 'shifted-subview':source.replace('s->offset != s->owner_source_offset + (s->host - s->owner_host)','false'),
 'guest-RAM-source':re.sub(r'doa3_ready_map_overlap\(s->owner_host, s->owner_bytes,\s*t->ram_host, t->cpu.ram_bytes\)','false',source),
 'overlapping-allocations':re.sub(r'doa3_ready_map_overlap\(s->owner_host, s->owner_bytes,\s*spans\[j\].owner_host, spans\[j\].owner_bytes\)','false',source),
 'stale-snapshot':source.replace('s->snapshot != t->cpu.epoch','false'),
 'flatten-sources':source.replace('p.sources[i] = spans[i]','p.sources[i] = spans[0]'),
 'overwrite-first-span':source.replace('p.destination.segments[0].physical + covered','p.destination.segments[0].physical'),
 'flatten-write-source':source.replace('p.destination.segments[0].host + covered, spans[i].host','p.destination.segments[0].host + covered, spans[0].host'),
}
assert all(s!=source for s in mutants.values())
for cc in shlex.split(os.environ.get('TEST_COMPILERS','gcc clang')):
 with tempfile.TemporaryDirectory() as d:
  d=Path(d)
  for f in (root/'patches/doa3').glob('*.h'):(d/f.name).write_bytes(f.read_bytes())
  for name,text in [('actual',source)]+list(mutants.items()):
   target=d/header.name;target.write_text(text);exe=d/'test'
   subprocess.run([cc,'-O1','-g','-fsanitize=address,undefined','-fno-sanitize-recover=all','-Wall','-Wextra','-Werror',
    '-DREADY_MOTION_MAP_HEADER="'+str(d/'xemu-doa3-ready-motion-map.h')+'"',
    '-DREADY_MOTION_COPY_HEADER="'+str(target)+'"',str(root/'libretro/tests/test-doa3-ready-motion-copy.c'),'-o',str(exe)],check=True)
   p=subprocess.run([str(exe)],capture_output=True,text=True,timeout=60)
   assert (p.returncode==0)==(name=='actual'),(cc,name,p.stdout,p.stderr)
   if name=='actual':print(cc,p.stdout.strip(),flush=True)
  print(cc,'13 decoded-source/copy-plan mutants killed',flush=True)
