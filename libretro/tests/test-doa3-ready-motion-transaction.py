#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
from pathlib import Path
import subprocess,tempfile,os,shlex,re
r=Path(__file__).resolve().parents[2]
parent=(r/'hw/xbox/xbe-runtime.c').read_text().split('void xemu_xbe_runtime_apply(',1)[1]
parent='void xemu_xbe_runtime_apply('+parent.split('    if (pc == DOA3_EXPANSION_ENTRY',1)[0]+'}\n'
assert 'doa3_file_entry(cpu, pc);' in parent, 'Current dispatcher must retain native file hook'
assert 'xemu_ngb_ram_apply(cpu,pc);' in parent, 'Current dispatcher must retain NGB RAM hook'
with tempfile.TemporaryDirectory() as td:
 t=Path(td)
 modules={}
 for name,file in [('memory-runtime','xemu-doa3-ready-memory-runtime.inc'),('domain','xemu-doa3-ready-domain.inc'),('commit','xemu-doa3-ready-motion-runtime.inc')]:
  s=(r/'patches/doa3'/file).read_text()
  if name=='commit':s=(r/'patches/doa3/xemu-doa3-ready-motion-pending.inc').read_text()+'\n'+s
  modules[name]='\n'.join(x for x in s.splitlines() if not x.startswith('#include'))
 (t/'test.c').write_text(Path(__file__).with_suffix('.c').read_text())
 original=modules['commit'];domain=modules['domain']
 changes={
  'parent-ngb-hook-omitted':('parent',parent.replace('    xemu_ngb_ram_apply(cpu,pc);','')),
  'parent-ngb-hook-after-file':('parent',parent.replace('    xemu_ngb_ram_apply(cpu,pc);','').replace('    doa3_file_entry(cpu, pc);','    doa3_file_entry(cpu, pc);\n    xemu_ngb_ram_apply(cpu,pc);')),
  'parent-empty-retain':('parent',parent.replace('if (ready_motion_action != READY_MOTION_PRE_COMMITTED_FIX)','if (1)')),
  'parent-file-hook-omitted':('parent',parent.replace('    doa3_file_entry(cpu, pc);','')),
  'parent-file-hook-after-ready':('parent',parent.replace('    doa3_file_entry(cpu, pc);','').replace('    unsigned ready_motion_action = ready_motion_commit_pre(cpu, pc);','    unsigned ready_motion_action = ready_motion_commit_pre(cpu, pc);\n    doa3_file_entry(cpu, pc);')),
  'stale-fix-epoch':('commit',original.replace('.epoch = epoch, .request_epoch = p->request.context.epoch','.epoch = p->request.context.epoch, .request_epoch = p->request.context.epoch')),
  'retry-without-owner':('commit',original.replace('doa3_ready_motion_owner(&m.tracker, &owners)','true')),
  'ignore-cancelled-token':('commit',re.sub(r'(static bool ready_motion_commit_same\([^;{]+\)\n\{)[^}]+\n}',r'\1 return true;\n}',original,count=1)),
  'read-before-DSP':('domain',domain.replace('lr_dsp_ownership_match(m->ram, pa, n)','false')),
  'read-before-AHEAD':('domain',domain.replace('!ready_domain_ahead_clear(&c->domain.owner->pgraph, pa, n)','false')),
  'wrong-CPU-backend':('domain',domain.replace('!qemu_cpu_is_self(m->cpu)','false')),
  'retry-rearms':('commit',original.replace('pc == 0x7e720 && !native_retry && ready_motion_commit_prepare','pc == 0x7e720 && ready_motion_commit_prepare')),
  'partial-write-continues':('commit',original.replace('if (!ok) {','if (false) {')),
  'accept-not-ready':('commit',original.replace('lr_disk_poll_chd_batch(&p->batch, ready) != 1','false')),
  'hash-padding':('commit',original.replace('uint32_t remaining = p->source.file_bytes','uint32_t remaining = p->source.rounded_bytes')),
  'hash-reset-per-span':('commit',original.replace('const uint8_t *bytes = (const uint8_t *)vector->sources[i].host;','hash = UINT64_C(14695981039346656037); const uint8_t *bytes = (const uint8_t *)vector->sources[i].host;')),
  'flatten-source-write':('commit',original.replace('(const void *)vector.writes[i].source_host','(const void *)vector.writes[0].source_host')),
  'cancel-between-writes':('commit',original.replace('if (!ready_motion_commit_fix_tuple(cpu, &origin)) {','if (false) {')),
  'detach-keeps-global-source':('commit',original.replace('    ready_motion_pending.owner = NULL;','    /* wrong: source still globally owned */').replace('    memset(&ready_motion_pending.batch, 0, sizeof(ready_motion_pending.batch));','    /* wrong: batch still globally owned */')),
 }
 assert all(v!=(parent if k=='parent' else domain if k=='domain' else original) for k,v in changes.values())
 for cc in shlex.split(os.environ.get('CCS','gcc clang')):
  for name,change in [('actual',None)]+list(changes.items()):
   current=dict(modules);current['parent']=parent
   if change:current[change[0]]=change[1]
   for key,value in current.items():(t/(key+'.inc')).write_text(value)
   subprocess.run([cc,'-O1','-g','-fsanitize=address,undefined','-fno-sanitize-recover=all','-I'+str(t),'-I'+str(r/'patches/doa3'),'-I'+str(r/'libretro/tests/data'),str(t/'test.c'),'-o',str(t/'test')],check=True)
   p=subprocess.run([str(t/'test')],capture_output=True,text=True,timeout=10)
   assert (p.returncode==0)==(name=='actual'),(cc,name,p.stdout,p.stderr)
   if change:assert p.returncode and 'assert' in p.stderr.lower(),(cc,name,p.stderr)
  print(cc,'actual production RAW/CHD memory/domain/adapter/parent +'+str(len(changes))+' compiled mutants PASS',flush=True)
