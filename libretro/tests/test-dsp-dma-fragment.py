# SPDX-License-Identifier: GPL-2.0-or-later
"""Exercise scalar carry ownership through expired/recycled DMA host lends."""
from pathlib import Path
import os,shlex,subprocess,sys,tempfile
r=Path(sys.argv[1]).resolve();cc=shlex.split(sys.argv[2] if len(sys.argv)>2 else 'cc')
production=(r/'hw/xbox/mcpx/apu/dsp/dsp_dma.c').read_text()
production='\n'.join(x for x in production.splitlines() if not x.startswith('#include'))
gp=(r/'hw/xbox/mcpx/apu/dsp/gp_ep.c').read_text()
walk=gp[gp.index('static void scatter_gather_walk('):gp.index('static void gp_scratch_walk(')]
base=(r/'libretro/tests/test-dsp-dma-stride.c').read_text()
fixture=Path(__file__).with_suffix('.c').read_text().replace('/* PRODUCTION SGE WALK */',walk)
faults={
 'strict-ram-end':('paddr + bytes_to_copy <= memory_region_size(d->ram)','paddr + bytes_to_copy < memory_region_size(d->ram)'),
 'lost-carry':('t->fragment_used = bytes;','t->fragment_used = 0;'),
 'wrong-carry-offset':('t->fragment + t->fragment_used','t->fragment + 0'),
 'early-input':('memcpy(t->fragment, host, bytes);','memcpy(t->fragment, host, bytes); t->convert(t, t->fragment, width);'),
 'lost-input-publication':('if (!t->to_host) t->convert(t, t->fragment, width);','if (!t->to_host) (void)t;'),
 'late-output-capture':('t->convert(t, t->fragment, width);\n            memcpy(host, t->fragment, bytes);','memset(t->fragment, 0, width);\n            memcpy(host, t->fragment, bytes);'),
 'pending-reset':('t->fragment_used = 0;\n        }','t->fragment_used = 1;\n        }'),
}
flags=['-O2','-std=gnu11','-Wall','-Wextra','-Werror','-I'+str(r)]+shlex.split(os.environ.get('DSP_DMA_FRAGMENT_CFLAGS','-fsanitize=undefined -fsanitize-undefined-trap-on-error'))
runner=shlex.split(os.environ.get('DSP_DMA_FRAGMENT_RUNNER',''))
with tempfile.TemporaryDirectory(prefix='dsp-fragment-') as tmp:
 p=Path(tmp)
 for name in ['production',*faults]:
  source='#define main original_stride_main\n'+base.replace('/* PRODUCTION */',production)+'\n#undef main\n'+fixture
  if name in faults:
   old,new=faults[name];assert source.count(old)==(2 if name=='wrong-carry-offset' else 1),(name,source.count(old));source=source.replace(old,new)
  c=p/'test.c';binary=p/'test.exe';c.write_text(source)
  subprocess.run(cc+flags+[str(c),'-o',str(binary)],check=True)
  result=subprocess.run(runner+[str(binary)],capture_output=True,timeout=60)
  if name=='production':
   sys.stdout.buffer.write(result.stdout)
   if result.returncode:sys.stderr.buffer.write(result.stderr)
   result.check_returncode()
   for args in (['--past-ram'],['--past-ram','write']):
    invalid=subprocess.run(runner+[str(binary),*args],capture_output=True,timeout=30)
    assert invalid.returncode and b'paddr + bytes_to_copy <= memory_region_size(d->ram)' in invalid.stderr,invalid.stderr
   print('Required RAM bounds rejected: past-end input and output before consumer')
  else:
   assert result.returncode and (b'DMA fragment line' in result.stderr or b'DMA stride line' in result.stderr),(name,result.stdout,result.stderr)
   print('Required DMA carry fault rejected:',name)
