# SPDX-License-Identifier: GPL-2.0-or-later
"""Run the complete production DMA module against bounded DSP/host memory."""
from pathlib import Path
import os, shlex, subprocess, sys, tempfile
root = Path(sys.argv[1]).resolve()
source = (root / 'hw/xbox/mcpx/apu/dsp/dsp_dma.c').read_text()
source = '\n'.join(line for line in source.splitlines() if not line.startswith('#include'))
fixture = Path(__file__).with_suffix('.c').read_text()
compiler = shlex.split(sys.argv[2] if len(sys.argv) > 2 else 'cc')
flags = ['-O2','-std=gnu11','-Wall','-Wextra','-Werror','-I'+str(root)]
flags += shlex.split(os.environ.get('DSP_DMA_ZERO_CFLAGS','-fsanitize=undefined -fsanitize-undefined-trap-on-error'))
runner = shlex.split(os.environ.get('DSP_DMA_ZERO_RUNNER',''))
mutations = {
 'ring-alignment': ('*offset &= ~3u;', '*offset &= ~0u;'),
 'ring-rounding': ('(MIN(ring_size, address_space) + 3u) & ~3u', 'MIN(ring_size, address_space)'),
 'ring-outside': ('*offset < ring_end', '(ring_size || *offset < ring_end)'),
 'linear-base': ('dma_scratch_walk(s, 0, &scratch_offset, 0, transfer_size, true, &t, run);','dma_scratch_walk(s, scratch_base, &scratch_offset, 0, transfer_size, true, &t, run);'),
 'linear-writeback-out': ('dma_scratch_walk(s, 0, &scratch_offset, 0, transfer_size, true, &t, run);','{ uint32_t ignored=scratch_offset; dma_scratch_walk(s, 0, &ignored, 0, transfer_size, true, &t, run); }'),
 'linear-writeback-in': ('dma_scratch_walk(s, 0, &scratch_offset, 0, transfer_size, false, &t, run);','{ uint32_t ignored=scratch_offset; dma_scratch_walk(s, 0, &ignored, 0, transfer_size, false, &t, run); }'),
 'forced-zero': ('bool zero_aperture = low >= 0x4000 && high < 0x8000;', 'bool zero_aperture = true;'),
 'spurious-hole-read': ('else if (mapped) value = t->s->mem_read(t->s->mem_opaque, space, offset);', 'else value = t->s->mem_read(t->s->mem_opaque, space, offset);'),
 'wrong-fill': ('memset(host, 0, bytes);','memset(host, 0xA5, bytes);'),
 'mapped-hole': ('if (addr < 0x1800) {\n        *space = DSP_SPACE_X;', 'if (addr < 0x2800) {\n        *space = DSP_SPACE_X;'),
 'scratch-address-width': ('uint32_t address = (base + *offset) & (address_space - 1);','uint32_t address = base + *offset;'),
 'physical-carry-chunk': ('chunk = MIN(chunk, address_space - address);','(void)address;'),
 'offset-carry-reset': ('if (*offset == end) {','if (*offset == end && end != address_space) {'),
 'initial-modulo': ('*offset &= ~3u;','*offset &= ~3u;\n        *offset %= ring_end;'),
 'signed-offset-sum': ('uint32_t address = (base + *offset) & (address_space - 1);','uint32_t address = base + (*offset & 0x800000 ? *offset - address_space : *offset);'),
}
with tempfile.TemporaryDirectory(prefix='dsp-dma-zero-') as temporary:
 path=Path(temporary)
 for name in ('production',*mutations):
  production=source
  if name in mutations:
   old,new=mutations[name]; assert production.count(old)==1; production=production.replace(old,new,1)
  c=path/'test.c'; exe=path/'test.exe'; c.write_text(fixture.replace('/* PRODUCTION */',production))
  subprocess.run(compiler+flags+[str(c),'-o',str(exe)],check=True)
  result=subprocess.run(runner+[str(exe)],capture_output=True,timeout=30)
  if name=='production':
   sys.stdout.buffer.write(result.stdout)
   if result.returncode: sys.stderr.buffer.write(result.stderr)
   result.check_returncode()
  else:
   assert result.returncode and b'DMA zero:' in result.stderr,(name,result.stderr)
   print('Negative control rejected:',name)
