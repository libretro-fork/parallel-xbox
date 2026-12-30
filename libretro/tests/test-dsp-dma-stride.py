# SPDX-License-Identifier: GPL-2.0-or-later
"""Full DMA descriptors: signed stride, interleave, borrowing and mapped holes."""
from pathlib import Path
import os,shlex,subprocess,sys,tempfile
r=Path(sys.argv[1]).resolve();cc=shlex.split(sys.argv[2] if len(sys.argv)>2 else 'cc')
source=(r/'hw/xbox/mcpx/apu/dsp/dsp_dma.c').read_text()
source='\n'.join(line for line in source.splitlines() if not line.startswith('#include'))
fixture=Path(__file__).with_suffix('.c').read_text()
flags=['-O2','-std=gnu11','-Wall','-Wextra','-Werror','-I'+str(r)]
flags+=shlex.split(os.environ.get('DSP_DMA_STRIDE_CFLAGS','-fsanitize=undefined -fsanitize-undefined-trap-on-error'))
runner=shlex.split(os.environ.get('DSP_DMA_STRIDE_RUNNER',''))
mutations={
 'fragment-bypass':('run = dma_fragment_run;','(void)dma_fragment_run; run = t.convert;'),
 'msb-route':('if (format == 2) run = dma_msb_run;','if (format == 2) { (void)dma_msb_run; run = dma_run; }'),
 'msb-padding':('slot[0] = 0;','slot[0] = 0xff;'),
 'msb-unpack-padding':('uint32_t value = (uint32_t)slot[1] |','uint32_t value = (uint32_t)slot[0] |'),
 'msb-output-offset':('slot[1] = value;','slot[1] = value >> 8;'),
 'lent-output-mask':('UINT64_C(0xffffff00ffffff00)','UINT64_C(0xffffff00ffff0000)'),
 'lent-input-padding':('UINT64_C(0x00ffffff00ffffff)','UINT64_C(0x00ffffffffffffff)'),
 'lent-overlap':('if (a >= b ? a - b >= items * 4 : b - a >= items * 4) {','if (a != b) {'),
 'lent-resumed-channel':('uint32_t channel = t->interleave ? t->n % t->channels : 0;','uint32_t channel = 0;'),
 'lent-next-block':('index = at + ++first;','index = at + first;'),
 'lent-cursor':('t->n += items;\n    if (!t->interleave && t->step == 1) {\n        uint32_t *mem = t->mem + index;','if (!t->interleave && t->step == 1) {\n        uint32_t *mem = t->mem + index;'),
 'lent-step':('index += t->step;','index += 1;'),
 'pair-item-stride':('(uint32_t)(item * 2)','(uint32_t)item'),
 'pair-word-address':('addr = first + w, index','addr = first, index'),
 'pair-envelope':('high = (high - dsp_offset) * 2 + dsp_offset + 1;','high = (high - dsp_offset) * 2 + dsp_offset;'),
 'pair-pack':('slot[0] = words[0] >> 16;','slot[0] = words[1] >> 16;'),
 'pair-unpack':('words[0] = (uint32_t)slot[0] << 16;','words[0] = (uint32_t)slot[0];'),
 'pair-cursor':('uint32_t first = t->flat_addr + (uint32_t)(item * 2);','uint32_t first = t->flat_addr + (uint32_t)((item - item) * 2);'),
 'pair-input-tear':('for (unsigned w = 0; w < 2; w++) {','for (unsigned w = 0; w < 2; w++) {\n            if (!t->to_host && w == 1) words[1] = slot[1] | (uint32_t)slot[2] << 8 | (uint32_t)slot[3] << 16;'),
 'pair-output-tear':('uint32_t addr = first + w, index = addr - t->borrow_base;','if (t->to_host && w == 1) slot[0] = words[0] >> 16;\n            uint32_t addr = first + w, index = addr - t->borrow_base;'),
 'byte-rounding':('+ 0x8000) >> 16','+ 0) >> 16'),
 'byte-saturation':('return rounded > 255 ? 255 : rounded;','return rounded;'),
 'byte-output-bias':('^ 0x800000) + 0x8000','^ 0) + 0x8000'),
 'byte-input-bias':('(host[i] ^ 0x80) << 16','(host[i] ^ 0) << 16'),
 'byte-hole-route':('if (item_size == 1) run = dma_strided_run;','if (item_size == 1 && !zero_aperture) run = dma_strided_run;'),
 'sparse-P-scan':('bool borrow = run == dma_run || mem_space != DSP_SPACE_P;', 'bool borrow = true;'),
 'unsigned-step':('if (dsp_step & 0x200) dsp_step -= 0x400;','if (dsp_step & 0x200) dsp_step -= 0;'),
 'zero-as-one':('if (dsp_step & 0x200) dsp_step -= 0x400;','if (dsp_step & 0x200) dsp_step -= 0x400;\n        if (!dsp_step) dsp_step = 1;'),
 'block-count-stride':('(int64_t)(n % t->channels) * t->step','(int64_t)(n % t->channels) * t->blocks'),
 'lost-item-cursor':('uint32_t n = t->n++;','uint32_t n = 0; t->n++;'),
 'skip-input-interleave':('.interleave = dsp_interleave,','.interleave = direction && dsp_interleave,'),
 'wrong-envelope-base':('.borrow_base = (uint32_t)low,','.borrow_base = (uint32_t)low + 1,'),
 'unmapped-floats-high':('uint32_t value = 0;','uint32_t value = 0xffffff;'),
 'unsafe-zero-envelope':('bool zero_aperture = low >= 0x4000 && high < 0x8000;','bool zero_aperture = dsp_offset >= 0x4000 && dsp_offset < 0x8000;'),
}
with tempfile.TemporaryDirectory(prefix='dsp-stride-') as tmp:
 p=Path(tmp)
 for name in ['production',*mutations]:
  code=source
  if name in mutations:
   old,new=mutations[name];assert code.count(old)==(3 if name in ('block-count-stride','lost-item-cursor') else 1),(name,code.count(old));code=code.replace(old,new,1)
  c=p/'test.c';binary=p/'test.exe';c.write_text(fixture.replace('/* PRODUCTION */',code))
  subprocess.run(cc+flags+[str(c),'-o',str(binary)],check=True)
  result=subprocess.run(runner+[str(binary)],capture_output=True,timeout=120)
  if name=='production':
   sys.stdout.buffer.write(result.stdout)
   if result.returncode:sys.stderr.buffer.write(result.stderr)
   result.check_returncode()
  else:
   assert result.returncode and b'DMA stride line' in result.stderr,(name,result.stdout,result.stderr)
   print('Required negative control rejected:',name)
