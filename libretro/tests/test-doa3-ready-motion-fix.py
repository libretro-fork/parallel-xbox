#!/usr/bin/env python3
"""Actual fix header + existing caller fixture; no guest payloads or writes."""
from pathlib import Path
import os, shlex, subprocess, tempfile
root=Path(__file__).resolve().parents[2]
# Reuse the caller driver's immutable-source transport generation and optional
# original XBE hash validation. Its execution/build section is not imported.
prelude=(root/'libretro/tests/test-doa3-ready-motion.py').read_text().split('with tempfile.TemporaryDirectory() as td:')[0]
scope={'__file__':str(root/'libretro/tests/test-doa3-ready-motion.py')}
exec(compile(prelude,'caller-fixture-transport','exec'),scope)
headers=scope['headers']
actual=(root/'patches/doa3/xemu-doa3-ready-motion-fix.h').read_text()
mutants={
 'omit-source':('!doa3_ready_motion_call_guards(read, opaque)','false'),
 'wrong-stack-shift':('initial->context.sp + 8','initial->context.sp + 4'),
 'omit-full-bank-register':('actual->bank_word != initial->bank_word','false'),
 'omit-native-frame':('memcmp(value.frame + 8, initial->frame + 16, 32)','false'),
 'omit-paired-word':('doa3_ready_u32(value.frame + 40) != paired_word','false'),
 'omit-fresh-keys':('memcmp(keys, initial->keys, sizeof(keys))','false'),
 'omit-loading':('!doa3_ready_motion_loading(read, opaque, &loading)','false'),
 'wrong-retry-stack':('value.retry_sp = actual->sp + 8','value.retry_sp = actual->sp + 4'),
 'omit-fresh-boundary':('actual->epoch <= initial->context.epoch','false'),
 'omit-origin-identity':('actual->request_epoch != initial->context.epoch','false'),
 'omit-receipt-domain':('receipt->domain != domain','false'),
 'omit-receipt-self':('receipt->self != receipt','false'),
 'omit-receipt-transport':('receipt->read != read','false'),
 'omit-receipt-opaque':('receipt->opaque != opaque','false'),
 'omit-receipt-context':('memcmp(&receipt->actual, actual, sizeof(*actual))','false'),
 'omit-receipt-request':('memcmp(&receipt->initial, initial, sizeof(*initial))','false'),
 'omit-receipt-pair':('receipt->paired_word != paired_word','((void)paired_word, false)'),
}
with tempfile.TemporaryDirectory(prefix='doa3-motion-fix-') as name:
 t=Path(name)
 for n,h in headers.items():(t/n).write_text(h)
 for n in ['test-doa3-ready-motion.c','test-doa3-ready-motion-fix.c']:
  (t/n).write_text((root/'libretro/tests'/n).read_text())
 cc=shlex.split(os.environ.get('CC','gcc'));flags=shlex.split(os.environ.get('CFLAGS','-O1 -g'))
 runner=shlex.split(os.environ.get('TEST_RUNNER',''))
 def run(label,text,negative=False):
  (t/'xemu-doa3-ready-motion-fix.h').write_text(text)
  exe=t/(label+('.exe' if os.name=='nt' else ''))
  subprocess.run(cc+flags+['-std=c11','-Wall','-Wextra','-Werror','-I'+str(t),
   '-DREADY_MOTION_HEADER="'+str(t/'xemu-doa3-ready-motion.h')+'"',
   '-DREADY_MOTION_FIX_HEADER="'+str(t/'xemu-doa3-ready-motion-fix.h')+'"',
   str(t/'test-doa3-ready-motion-fix.c'),'-o',str(exe)],check=True)
  p=subprocess.run(runner+[str(exe)],capture_output=True,text=True,timeout=60)
  assert (p.returncode!=0)==negative,(label,p.returncode,p.stdout,p.stderr)
  if negative:assert 'assert' in p.stderr.lower(),(label,p.stderr);print('rejected',label)
  else:print(p.stdout.strip())
 run('positive',actual)
 if not os.environ.get('READY_MOTION_FIX_SKIP_MUTANTS'):
  for label,(old,new) in mutants.items():
   assert actual.count(old)==1,(label,old)
   run(label,actual.replace(old,new),True)
print('ready-motion-fix driver PASS')
