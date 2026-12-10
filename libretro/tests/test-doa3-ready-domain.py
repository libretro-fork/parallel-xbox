#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
from pathlib import Path
import tempfile,subprocess,os,shlex
runner=shlex.split(os.environ.get('TEST_RUNNER',''));flags=shlex.split(os.environ.get('CFLAGS','-O1 -g -fsanitize=address,undefined -fno-sanitize-recover=all'))
r=Path(__file__).resolve().parents[2]
memory=(r/'patches/doa3/xemu-doa3-ready-memory-runtime.inc').read_text();domain=(r/'patches/doa3/xemu-doa3-ready-domain.inc').read_text()
mutants={'owner-publisher':('((d)->pfifo.unlocked_work != 0)','false'),'ahead-before-read':('!ready_domain_ahead_clear(&c->domain.owner->pgraph, pa, n)','false'),'DSP-before-read':('lr_dsp_ownership_match(m->ram, pa, n)','false'),'physical-canonical-host':('h==m->ram_host+pa','true'),'readonly-section':('(!write || !s.readonly)','((void)write,true)')}
for cc in shlex.split(os.environ.get('TEST_COMPILERS','gcc clang')):
 with tempfile.TemporaryDirectory() as td:
  t=Path(td)
  for f in ['xemu-doa3-ready-read.h','xemu-doa3-ready-memory.h']:(t/f).write_bytes((r/'patches/doa3'/f).read_bytes())
  def run(m,d,negative=False):
   (t/'memory-runtime.inc').write_text('\n'.join(x for x in m.splitlines()if not x.startswith('#include')));(t/'domain.inc').write_text('\n'.join(x for x in d.splitlines()if not x.startswith('#include')))
   exe=t/'test';subprocess.run([cc,'-DCONFIG_VULKAN=1',*flags,'-Wall','-Wextra','-Werror','-I'+str(t),str(r/'libretro/tests/test-doa3-ready-domain.c'),'-o',str(exe)],check=True)
   x=subprocess.run([*runner,str(exe)],capture_output=True,text=True);assert(x.returncode!=0)==negative,(cc,x.returncode,x.stdout,x.stderr)
   if not negative:print(cc,x.stdout.strip(),flush=True)
  run(memory,domain)
  for name,(a,b)in mutants.items():
   assert a in memory or a in domain;run(memory.replace(a,b),domain.replace(a,b),True);print(cc,'killed',name,flush=True)

  # Compile the actual complete header with Vulkan declarations removed.
  # No Vulkan enum/type/renderer field is available in this adapter.
  body=(r/'libretro/tests/test-doa3-ready-domain.c').read_text().split('int main(void)')[0]
  body=body.replace('#define CONFIG_DISPLAY_RENDERER_VULKAN 2','').replace('typedef struct{void*device;}VkFixture;','').replace('VkFixture*vk_renderer_state;','')
  body=body.replace('static VkFixture vk;vk.device=(void*)1;d.pgraph.vk_renderer_state=&vk;','')
  body+='int main(void){mainram.host=calloc(1,0x8000000);assert(mainram.host);other=mainram;reset();Doa3ReadyDomainMemory c={0};assert(!ready_domain_memory_init(&c,&cpu,1)&&!mainram.refs&&!d.pfifo.lock.held);Doa3ReadyMemory m;assert(ready_memory_init(&m,&cpu,2));ready_memory_close(&m);free(mainram.host);return 0;}'
  (t/'novk.c').write_text(body)
  (t/'memory-runtime.inc').write_text('\n'.join(x for x in memory.splitlines()if not x.startswith('#include')));(t/'domain.inc').write_text('\n'.join(x for x in domain.splitlines()if not x.startswith('#include')))
  subprocess.run([cc,*flags,'-Wall','-Wextra','-Werror','-Wno-unused-function','-Wno-unused-variable','-I'+str(t),str(t/'novk.c'),'-o',str(t/'novk')],check=True)
  subprocess.run([*runner,str(t/'novk')],check=True);print(cc,'no-Vulkan compile/native-fallback PASS',flush=True)
