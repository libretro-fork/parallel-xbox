# SPDX-License-Identifier: GPL-2.0-or-later
"""Exercise production DMA, peripheral reads/writes and DSP reset together."""
from pathlib import Path
import os, shlex, subprocess, sys, tempfile
root=Path(sys.argv[1]).resolve();cc=shlex.split(sys.argv[2] if len(sys.argv)>2 else 'cc')
dma=(root/'hw/xbox/mcpx/apu/dsp/dsp_dma.c').read_text()
dma='\n'.join(line for line in dma.splitlines() if not line.startswith('#include'))
dsp=(root/'hw/xbox/mcpx/apu/dsp/dsp.c').read_text()
timer=dsp[dsp.index('static uint64_t dsp_timer_cycles('):dsp.index('void dsp_timer_frame_tick(')]
irq=dsp[dsp.index('static void dsp_dma_interrupt('):dsp.index('DSPState *dsp_init(')]
peripheral=irq+timer+dsp[dsp.index('uint32_t read_peripheral('):dsp.index('void dsp_start_frame_impl(')]
reset=dsp[dsp.index('void dsp_reset('):dsp.index('void dsp_step(')]
fixture=Path(__file__).with_suffix('.c').read_text()
source=fixture.replace('/* PRODUCTION DMA */',dma).replace('/* PRODUCTION PERIPHERALS */',peripheral).replace('/* PRODUCTION RESET */',reset)
apu=(root/'hw/xbox/mcpx/apu/apu.c').read_text()
migration=apu[apu.index('static bool vp_dsp_dma_read_count_needed('):apu.index('const VMStateDescription vmstate_vp_dsp_core_state =')]
source=source.replace('/* PRODUCTION MIGRATION */',migration)
mutations={
 'node-interrupt-lost':('if (intr_sel && s->interrupt)', 'if (false && s->interrupt)'),
 'node-interrupt-wrong-bit':('1u << (3 + intr_sel)', '1u << (2 + intr_sel)'),
 'node-interrupt-zero':('if (intr_sel && s->interrupt)', 'if (s->interrupt)'),
 'chain-budget':('nodes++ == 4096','nodes++ == 4095'),
 'lost-continuation':('dsp_dma_poll(s);\n        /* Preserve START credit','(void)s;\n        /* Preserve START credit'),
 'lost-status-continuation':('dsp_dma_poll(&dsp->dma);','(void)dsp;'),
 'stale-eol':('if (!(s->next_block & NODE_POINTER_EOL))','if (false)'),
 'invalid-format':('format == 4 || format == 5 || format == 7','false'),
 'invalid-buffer':('if (!buffer_valid ||','if ((buffer_valid && false) ||'),
 'partial-unit':('if (transfer_size & 3)','if (transfer_size & 0)'),
 'error-status':('v |= DMA_INTERRUPT_ERROR;','v |= 0;'),
 'error-w1c':('dsp->dma.error = false;','(void)dsp;'),
 'rejected-chain':('s->error = true;\n            continue;','s->error = true;\n            return;'),
 'synthetic-stop':('s->control &= ~(DMA_CONTROL_RUNNING | DMA_CONTROL_STOPPED);','s->control = DMA_CONTROL_STOPPED;'),
 'early-idle':('s->dma_read_count > 2','s->dma_read_count > 1'),
 'frozen-credit':(' &&\n            !(s->control & DMA_CONTROL_FROZEN)',''),
 'frozen-ack':('s->eol && !(s->control & DMA_CONTROL_FROZEN)','s->eol'),
 'missing-ack':('dsp_dma_completion_seen(&dsp->dma);','(void)dsp;'),
 'noop-replay':('return; /* No action may replay a synchronous transfer. */','break;'),
 'reset-control':('dsp->dma.control = 0;','(void)dsp;'),
 'reset-credit':('dsp->dma.dma_read_count = 0;','(void)dsp;'),
 'freeze-exposes-eol':('s->eol = false;','(void)s;'),
 'freeze-loses-eol':('s->eol_held = true;','s->eol_held = false;'),
 'freeze-invents-eol':('if (s->eol) {','if (true) {'),
 'unfreeze-loses-eol':('s->eol = true;\n            }\n            break;','s->eol = false;\n            }\n            break;'),
 'unfreeze-replays-eol':('s->eol_held = false;\n                s->eol = true;','s->eol_held = true;\n                s->eol = true;'),
 'reset-held':('dsp->dma.eol_held = false;','(void)dsp;'),
 'legacy-load-held':('s->eol_held = false;\n    return 0;','(void)s;\n    return 0;'),
 'missing-held-subsection':('&vmstate_vp_dsp_dma_eol_held,','NULL, /* no held subsection */'),
 'omitted-held-state':('return s->eol_held;','(void)s; return false;'),
 'wrong-held-field':('VMSTATE_BOOL(eol_held, DSPDMAState),','VMSTATE_BOOL(eol, DSPDMAState),'),
}
flags=['-O2','-std=gnu11','-Wall','-Wextra','-Werror','-I'+str(root)]
flags+=shlex.split(os.environ.get('DSP_DMA_CONTROL_CFLAGS','-fsanitize=undefined -fsanitize-undefined-trap-on-error'))
runner=shlex.split(os.environ.get('DSP_DMA_CONTROL_RUNNER',''))
with tempfile.TemporaryDirectory(prefix='dsp-control-') as tmp:
 p=Path(tmp)
 for name in ['production',*mutations]:
  code=source
  if name in mutations:
   old,new=mutations[name];assert code.count(old)==(2 if name=='rejected-chain' else 1),(name,code.count(old));code=code.replace(old,new,1)
  c=p/'test.c';binary=p/'test.exe';c.write_text(code)
  subprocess.run(cc+flags+[str(c),'-o',str(binary)],check=True)
  result=subprocess.run(runner+[str(binary)],capture_output=True,timeout=30)
  if name=='production':
   sys.stdout.buffer.write(result.stdout)
   if result.returncode: sys.stderr.buffer.write(result.stderr)
   result.check_returncode()
  else:
   assert result.returncode and b'DMA control line' in result.stderr,(name,result.stdout,result.stderr)
   print('Required negative control rejected:',name)
