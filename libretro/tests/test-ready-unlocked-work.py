#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
from pathlib import Path
import os,shlex,subprocess,tempfile
runner=shlex.split(os.environ.get('TEST_RUNNER',''));flags=shlex.split(os.environ.get('CFLAGS','-O1 -g -fsanitize=address,undefined -fno-sanitize-recover=all'))
root=Path(__file__).resolve().parents[2];h=(root/'hw/xbox/nv2a/nv2a_int.h').read_text()
a=h.index('static inline void pfifo_renderer_work_publish');b=h.index('/* A PFIFO register:',a);helpers=h[a:b]
assert '#if'not in helpers and '#else'not in helpers
windows=[('hw/xbox/nv2a/pfifo.c','static inline void pfifo_idle_wait(','/* Both locks held'),('hw/xbox/nv2a/pgraph/vk/renderer.c','static void pgraph_vk_process_pending(','/* A flip rotates'),('hw/xbox/nv2a/pgraph/gl/renderer.c','static void pgraph_gl_process_pending(','static void pgraph_gl_pre_savevm_trigger('),('hw/xbox/nv2a/pgraph/null/renderer.c','static void pgraph_null_process_pending(','static void pgraph_null_clear_report_value('),('hw/xbox/nv2a/pgraph/pgraph.c','if (retro_atomic_load_acquire_int(&pg->renderer_switch_phase) ==\n        PGRAPH_RENDERER_SWITCH_PHASE_CPU_WAITING)','void pgraph_process_pending_reports')]
for f,start,end in windows:
 s=(root/f).read_text();i=s.index(start);part=s[i:s.index(end,i)]
 assert part.count('pfifo_renderer_work_unlock(d);')==1 and part.count('pfifo_renderer_work_lock(d);')==1,f
 # The idle-wait body also contains a separate sleep-only mutex window.
 if 'pfifo.c' not in f:assert 'qemu_mutex_unlock(&d->pfifo.lock);'not in part and 'qemu_mutex_lock(&d->pfifo.lock);'not in part,f
print('PASS all5 actual unlocked-renderer scopes covered; sleep/yield/park left original',flush=True)
with tempfile.TemporaryDirectory() as td:
 p=Path(td)
 for cc in shlex.split(os.environ.get('TEST_COMPILERS','gcc clang')):
  def run(text,args=(),negative=False):
   (p/'publisher.inc').write_text(text);exe=p/'test'
   subprocess.run([cc,*flags,'-Wall','-Wextra','-Werror','-I'+str(p),str(root/'libretro/tests/test-ready-unlocked-work.c'),'-o',str(exe)],check=True)
   x=subprocess.run([*runner,str(exe),*args],capture_output=True);assert (x.returncode!=0)==negative,(cc,x.returncode,x.stderr)
  run(helpers);run(helpers,('o',),True);run(helpers,('u',),True)
  no_publish=helpers.replace('pfifo_renderer_work_publish(d);','((void)0);');run(no_publish,negative=True)
  a='    qemu_mutex_lock(&(d)->pfifo.lock); '+chr(92)+chr(10)+'    pfifo_renderer_work_retire(d);'
  b='    pfifo_renderer_work_retire(d); '+chr(92)+chr(10)+'    qemu_mutex_lock(&(d)->pfifo.lock);'
  assert a in helpers;run(helpers.replace(a,b),negative=True)
  print(cc,'always-on publisher ordering/nesting/saturation PASS',flush=True)
