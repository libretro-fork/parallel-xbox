#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Actual ACI walker/clock, monitor source selection and final mirrored SPSC."""
from pathlib import Path
import hashlib,os,re,shlex,subprocess,sys,tempfile
root=Path(sys.argv[1]).resolve();cc=shlex.split(sys.argv[2] if len(sys.argv)>2 else 'cc')
def function(source,name):
 match=re.search(r'^(?:static )?(?:void|bool|uint16_t|uint32_t|int|int16_t \*)\s*'+name+r'\([^;{]*\)\s*\{',source,re.M)
 assert match,name
 end=source.index('{',match.start())+1;depth=1
 while depth:depth+=(source[end]=='{')-(source[end]=='}');end+=1
 return source[match.start():end]
aci=Path(os.environ.get('ACI_PCM_SOURCE',root/'hw/xbox/mcpx/aci.c')).read_text();monitor=(root/'hw/xbox/mcpx/apu/monitor.c').read_text();gp=(root/'hw/xbox/mcpx/apu/dsp/gp_ep.c').read_text()
monitor=re.sub(r'^#include "(?:apu_int.h|dsp/gp_ep.h)"\n','',monitor,flags=re.M).replace('#include "monitor.h"','#include "hw/xbox/mcpx/apu/monitor.h"')
constants=aci[aci.index('#define SR_FIFOE'):aci.index('/* codec registers */')]
registers=aci[aci.index('/* codec registers */'):aci.index('/* PCM out pacing:')]
pacing=aci[aci.index('#define PO_PERIOD_NS'):aci.index('typedef struct BD {')]
types=aci[aci.index('typedef struct BD {'):aci.index('#define MCPX_ACI_DEVICE')]
names=['aci_sound_engine_active','po_open','po_set_active','po_earn','po_take','so_set_active','so_earn','so_take','advance_bd','fetch_bd','update_sr','voice_set_active','reset_bm_regs','reset_bus_masters','playback_payload','transfer_playback','transfer_po','transfer_so','aci_service_po','aci_service_so','mcpx_aci_service','po_tick','so_tick','nabm_writeb','nabm_writew','nabm_writel']
names=['mixer_store','mixer_load']+names+['set_volume','record_select','mixer_reset','nam_writew','mcpx_aci_reset_hold']
production='\n'.join(function(aci,n)for n in names)
selection='\n'.join(re.findall(r'^static int last_known_\w+ = -1;',gp,re.M))+'\n'+function(gp,'mcpx_apu_update_dsp_preference')
fixture=Path(__file__).with_suffix('.c').read_text()
for token,value in [('MONITOR',monitor),('SELECTION',selection),('CONSTANTS',constants),('REGISTERS',registers),('PACING',pacing),('TYPES',types),('PRODUCTION',production)]:fixture=fixture.replace('/* '+token+' */',value)
flags=shlex.split(os.environ.get('ACI_PCM_CFLAGS','-fsanitize=undefined -fsanitize-undefined-trap-on-error'));runner=shlex.split(os.environ.get('ACI_PCM_RUNNER',''))
faults = {
 "odd-word-stall": ("got -= got % sizeof(uint16_t);", "got -= got % PO_FRAME_BYTES;", "r->civ == 1 && r->picb == 5 && s.po_left_pending"),
 "carry-lost": ("out[0] = (int16_t)prev_left;", "out[0] = (int16_t)(prev_left & 0);", "(uint16_t)out[i] == 0xab60 + i"),
 "analog-bypass": ("if (source == MCPX_AUDIO_AC97_ANALOG) {\n        uint16_t master", "if (source == MCPX_AUDIO_APU) {\n        uint16_t master", "p[i * 2 + ch] == analog_expected(sample(i, ch), master, pcm, ch)"),
 "analog-channel-swap": ("out[i] = aci_apply_gain(out[i], left);", "out[i] = aci_apply_gain(out[i], right);", "p[i * 2 + ch] == analog_expected(sample(i, ch), master, pcm, ch)"),
 "raw-through-codec": ("if (source == MCPX_AUDIO_AC97_ANALOG) {\n        uint16_t master", "if (source != MCPX_AUDIO_APU) {\n        uint16_t master", "p[i * 2 + ch] == expected"),
 "SO-as-PCM": ("if (index != PO_INDEX) {", "if (false) {", "p[i*2+ch]==expected"),
 "unsupported-rate": ("s->po_freq != 48000 ||", "false ||", "!memory.payloads"),
 "wrong-payload-address": ("playback_payload(s, index, r->bd.addr, temp);", "playback_payload(s, index, r->bd.addr + temp, temp);", "p[i*2+ch]==expected"),
 "queue-full-stalls-guest": ("if (frames && !out) {", "if (frames && !out) { s->bm_regs[index].picb += bytes / 2;", "!memory.payloads&&s.bm_regs[PO_INDEX].picb==2752"),
 "second-producer": ("int16_t *mcpx_apu_monitor_begin(size_t frames)\n{\n    if (mcpx_apu_monitor_aci_active()) return NULL;", "int16_t *mcpx_apu_monitor_begin(size_t frames)\n{", "!mcpx_apu_monitor_begin(32)&&!mcpx_apu_monitor_begin_ahead(256)"),
 "unfenced-handoff": ("    lr_dsp_ownership_quiesce();", "    (void)lr_dsp_ownership_quiesce;", "!old_lend&&mcpx_apu_monitor_aci_active()"),
 "retained-old-source": ("if (apu_queue_ready) apu_queue_reset();", "/* omitted source reset */", "libretro_audio_read_begin(&fresh)==64"),
 "missing-host-gain": ("samples[i] = mcpx_apu_monitor_scale_s16(samples[i], gain);", "samples[i] = samples[i];", "!p[i]"),
 "DSP-credit-on-ACI": ("    /* ACI has its own source clock; it must not earn DSP engine-frame credit. */", "    apu_ahead += frames / NUM_SAMPLES_PER_FRAME;", "!apu_ahead"),
}
# The actual option is default-APU and reaches an atomic request; commitment
# occurs only in the quiesced production source-selection function above.
options=(root/'ui/libretro_core_options.h').read_text()
assert '"xemu_audio_source"' in options and '{ "apu", "APU (Default)" }' in options
assert 'libretro_audio_request_aci(opt_audio_source);' in (root/'ui/libretro.c').read_text()
assert 'lr_dsp_register_guarded_timer(po_tick);' in aci
assert 'mcpx_apu_update_dsp_preference(d);' in function((root/'hw/xbox/mcpx/apu/apu.c').read_text(),'apu_step')
print('ACI_PCM_SOURCE_SHA256='+hashlib.sha256(aci.encode()).hexdigest(),flush=True)
with tempfile.TemporaryDirectory(prefix='aci-pcm-')as directory:
 p=Path(directory);source=p/'test.c';exe=p/'test'
 for name in ['production',*faults]:
  code=fixture
  if name in faults:
   old,new,marker=faults[name];assert code.count(old)==1,(name,code.count(old));code=code.replace(old,new,1)
  source.write_text(code)
  subprocess.run(cc+['-O2','-std=gnu11','-Wall','-Wextra','-Werror','-Wno-unused-parameter','-I'+str(root),'-I'+str(root/'libretro-common/include'),str(source),str(root/'libretro-common/queues/retro_spsc.c'),'-lm',*flags,'-o',str(exe)],check=True)
  result=subprocess.run(runner+[str(exe)],capture_output=True,timeout=60)
  if name=='production':
   sys.stdout.buffer.write(result.stdout);sys.stderr.buffer.write(result.stderr);result.check_returncode()
  else:
   assert result.returncode==1 and re.sub(rb'\s+',b'',marker.encode()) in re.sub(rb'\s+',b'',result.stderr),(name,result.returncode,result.stderr)
   print("ACI PCM fault rejected:",name,result.stderr.decode().strip(),flush=True)
