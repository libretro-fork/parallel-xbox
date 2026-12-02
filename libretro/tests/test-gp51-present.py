# SPDX-License-Identifier: GPL-2.0-or-later
"""Actual monitor queue and frontend presentation with short-return controls."""
from pathlib import Path
import os,re,shlex,subprocess,sys,tempfile
root=Path(sys.argv[1]).resolve();compiler=shlex.split(sys.argv[2]if len(sys.argv)>2 else 'cc')
def function(source,name):
    match=re.search(r'^static (?:void|int) '+name+r'\([^;{]*\)\s*\{',source,re.M);assert match,name
    end=source.index('{',match.start())+1;depth=1
    while depth:depth+=(source[end]=='{')-(source[end]=='}');end+=1
    return source[match.start():end]
ui=(root/'ui/libretro.c').read_text(encoding='utf-8')
present='\n'.join(function(ui,n)for n in ['lr_audio_frames_this_run','lr_present_audio'])
monitor=(root/'hw/xbox/mcpx/apu/monitor.c').read_text()
monitor=re.sub(r'^#include "(?:apu_int.h|dsp/gp_ep.h)"\n','',monitor,flags=re.M).replace('#include "monitor.h"','#include "hw/xbox/mcpx/apu/monitor.h"')
fixture=Path(__file__).with_suffix('.c').read_text().replace('/* MONITOR */',monitor).replace('/* PRESENT */',present)
faults={
 'failed-prepare-not-retried':(' || apu_queue_prepare_failed','', 'libretro_audio_read_begin(&retry) == 64'),
 'wrong-queue-stride':('#define FRAME_BYTES (apu_channels * sizeof(int16_t))','#define FRAME_BYTES (2 * sizeof(int16_t))','samples[frame*channels+ch]==expected'),
 'physical-padding-admitted':('retro_spsc_read_avail(&apu_queue) >\n            (LIBRETRO_APU_QUEUE_FRAMES - frames) * FRAME_BYTES ||','false ||','!mcpx_apu_monitor_begin(32)'),
 'direct-tail-loss':('libretro_audio_read_end(MIN(consumed, (size_t)want));','libretro_audio_read_end(want);','libretro_audio_read_begin(&p)==717'),
 'padded-tail-loss':('libretro_audio_read_end(MIN(got, MIN(consumed, (size_t)want)));','libretro_audio_read_end(got);','accepted_real==17 && libretro_audio_read_begin(&p)==13'),
 'wrong-wide-layout':('channels, RETRO_AUDIO_LAYOUT_5_1','channels, RETRO_AUDIO_LAYOUT_5_1_SIDE','channels==6 && layout==RETRO_AUDIO_LAYOUT_5_1'),
}
flags=shlex.split(os.environ.get('GP51_PRESENT_CFLAGS','-fsanitize=undefined -fsanitize-undefined-trap-on-error'))
runner=shlex.split(os.environ.get('GP51_PRESENT_RUNNER',''))
with tempfile.TemporaryDirectory(prefix='gp51-present-')as directory:
    path=Path(directory);source=path/'test.c';exe=path/'test'
    for name in ['production',*faults]:
        code=fixture
        if name in faults:
            old,new,marker=faults[name];expected_count=2 if name=='wrong-wide-layout'else 1
            assert code.count(old)==expected_count,(name,code.count(old));code=code.replace(old,new)
        source.write_text(code)
        subprocess.run(compiler+['-std=gnu11','-O2','-Wall','-Wextra','-Werror','-Wno-unused-variable','-Wno-unused-parameter','-I'+str(root),'-I'+str(root/'libretro-common/include'),str(source),str(root/'libretro-common/queues/retro_spsc.c'),'-lm',*flags,'-o',str(exe)],check=True)
        result=subprocess.run(runner+[str(exe)],capture_output=True,timeout=60)
        if name=='production':sys.stdout.buffer.write(result.stdout);sys.stderr.buffer.write(result.stderr);result.check_returncode()
        else:
            assert result.returncode==1 and re.sub(rb'\s+',b'',marker.encode()) in re.sub(rb'\s+',b'',result.stderr),(name,result.returncode,result.stderr)
            print('GP51 presentation fault rejected:',name,result.stderr.decode().strip(),flush=True)
