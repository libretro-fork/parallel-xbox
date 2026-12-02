# SPDX-License-Identifier: GPL-2.0-or-later
"""Compile actual DMA descriptor mapping and reject required fault controls."""
from pathlib import Path
import os,shlex,subprocess,sys,tempfile
r=Path(sys.argv[1]).resolve();cc=shlex.split(sys.argv[2] if len(sys.argv)>2 else 'cc')
code=(r/'hw/xbox/mcpx/apu/dsp/dsp_dma.c').read_text()
code='\n'.join(line for line in code.splitlines() if not line.startswith('#include'))
fixture=Path(__file__).with_suffix('.c').read_text()
faults={
 'short-envelope':('dma_map_span(addr, DSP_DMA_DESC_WORDS,','dma_map_span(addr, 1,'),
 'lost-word':('i < DSP_DMA_DESC_WORDS; i++','i + 1 < DSP_DMA_DESC_WORDS; i++'),
 'wrong-window':('addr + i, 1, &space, &offset','addr, 1, &space, &offset'),
 'unmapped-high':('space, offset) : 0;','space, offset) : 0xffffff;'),
 'writeback-address':('addr + DSP_DMA_DESC_SCRATCH_OFFSET, scratch_offset','addr, scratch_offset'),
 'drop-writeback':('if (dma_map_span(addr, 1, &space, &offset)) {','if (false && dma_map_span(addr, 1, &space, &offset)) {'),
 'empty-terminates':('if (!words) {','if (!words) { break;'),
 'skip-empty-writeback':('if (buffer_offset_writeback) {\n                dma_flat_write','if (false && buffer_offset_writeback) {\n                dma_flat_write'),
}
flags=['-O2','-std=gnu11','-Wall','-Wextra','-Werror','-I'+str(r)]
flags+=shlex.split(os.environ.get('DSP_DMA_DESCRIPTOR_CFLAGS','-fsanitize=undefined -fsanitize-undefined-trap-on-error'))
runner=shlex.split(os.environ.get('DSP_DMA_DESCRIPTOR_RUNNER',''))
with tempfile.TemporaryDirectory(prefix='dsp-descriptor-') as tmp:
 p=Path(tmp)
 for name in ['production',*faults]:
  source=code
  if name in faults:
   old,new=faults[name];assert source.count(old)==(3 if name=='unmapped-high' else 2 if name=='writeback-address' else 1),(name,source.count(old))
   source=source.replace(old,new)
  c=p/'test.c';binary=p/'test.exe';c.write_text(fixture.replace('/* PRODUCTION */',source))
  subprocess.run(cc+flags+[str(c),'-o',str(binary)],check=True)
  result=subprocess.run(runner+[str(binary)],capture_output=True,timeout=60)
  if name=='production':
   sys.stdout.buffer.write(result.stdout)
   if result.returncode:sys.stderr.buffer.write(result.stderr)
   result.check_returncode()
  else:
   assert result.returncode and b'DMA descriptor line' in result.stderr,(name,result.stdout,result.stderr)
   print('Required negative control rejected:',name)
