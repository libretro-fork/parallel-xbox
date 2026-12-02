# SPDX-License-Identifier: GPL-2.0-or-later
"""Real decoder/fetch/resampler/voice-frame regression, with bounded guest RAM.
Usage: python test-voice-tail.py CHECKOUT [GCC]
Optional TAIL_TEST_CFLAGS for sanitizers; functions are read from CHECKOUT.
"""
from pathlib import Path
import os
import re
import shlex
import subprocess
import sys
import tempfile

repo=Path(sys.argv[1]).resolve()
cc=sys.argv[2] if len(sys.argv)>2 else 'gcc'
source=Path(os.environ.get('TAIL_TEST_SOURCE',repo/'hw/xbox/mcpx/apu/vp/vp.c')).read_text(encoding='utf-8')
header=(repo/'hw/xbox/mcpx/apu/vp/vp.h').read_text(encoding='utf-8')
def function(name):
    match=re.search(r'^(?:static\s+)?(?:inline\s+)?(?:void|bool|float|int|unsigned int|unsigned|int32_t|uint32_t|hwaddr|VoicePitchRamp|uint64_t)\s+(?:__attribute__\(\(noinline\)\)\s*)?'+name+r'\([^;]*?\)\s*\{',source,re.M)
    assert match,name
    start=source.index('{',match.start())
    depth,end=1,start+1
    while depth:
        depth+=(source[end]=='{')-(source[end]=='}');end+=1
    return source[match.start():end]+'\n'
types=header[header.index('typedef struct MCPXAPUVPSSLData'):header.index('typedef struct VoiceWorkItem')]
pitch=source[source.index('typedef struct VoicePitchRamp'):source.index('/* Keep exact log-pitch')]
table=source[source.index('static const uint16_t attenuation_nodes'):source.index('static uint32_t attenuation_gain')]
fixture=Path(__file__).with_suffix('.c').read_text(encoding='utf-8')
before,after=fixture.split('/* INSERT PRODUCTION FUNCTIONS */')
before=before.replace('/* TYPES */',types+pitch)
# The serial decoder fixture supplies only the dispatch fields used by frame
# traversal; real parallel scheduling is covered by test-vp-threads.py.
before=before.replace('        uint64_t voice_locked[4];',
    '        uint64_t voice_locked[4];\n        VoiceWorkDispatch voice_work_dispatch;')
before=before.replace('struct MCPXAPUState {',
    'typedef struct {int queue[256];int queue_len;} VoiceWorkDispatch;\nstruct MCPXAPUState {')
after=after.replace('d->queue[d->queued++]=v;',
    'd->queue[d->queued++]=v;d->vp.voice_work_dispatch.queue_len=d->queued;')
after=after.replace('d->queued=0;}', 'd->queued=0;d->vp.voice_work_dispatch.queue_len=0;}')

functions=['set_notify_status','voice_get_mask','voice_set_mask','voice_off',
    'voice_lock','is_voice_locked',
    'voice_resample_reset','voice_reset_filters','filter_coefficient','attenuation_gain',
    'get_data_ptr','envelope_level','voice_step_envelope','voice_step_lfos',
    'voice_jingle_hash','voice_pcm_sge_frame','voice_get_samples','voice_resample_fetch','voice_pitch_ramp',
    'voice_pitch_step','voice_resample','voice_process','mcpx_apu_vp_reset']
dma=(repo/'hw/xbox/mcpx/apu/dsp/dsp_dma.c').read_text(encoding='utf-8')
dma='\n'.join(line for line in dma.splitlines() if not line.startswith('#include'))
before=before.replace('/* INSERT PRODUCTION DMA */', '#include "hw/xbox/mcpx/apu/dsp/dsp_dma.h"\n#include "hw/xbox/mcpx/apu/dsp/dsp_dma_regs.h"\nenum { DSP_SPACE_X, DSP_SPACE_Y, DSP_SPACE_P };\n'+dma)
generated=before+table+''.join(function(n) for n in functions)
generated+=after.replace('/* VOICE FRAME */',
    'static void voice_work_run_serial(MCPXAPUState*d,int64_t mix[][32]){voice_work_dispatch(d,mix); }\n'+function('mcpx_apu_vp_frame'))
runner=shlex.split(os.environ.get('TAIL_TEST_RUNNER',''))
env=os.environ.copy();env['PATH']=str(Path(cc).resolve().parent)+os.pathsep+env.get('PATH','')
with tempfile.TemporaryDirectory(prefix='voice-tail-',dir=repo.parent) as directory:
    tmp=Path(directory);c=tmp/'test.c';c.write_text(generated,encoding='utf-8')
    exe=Path(os.environ.get('TAIL_TEST_BINARY',str(tmp/('test.exe' if os.name=='nt' else 'test'))))
    args=[cc,'-O2','-g','-fwrapv','-fno-strict-aliasing','-std=gnu11','-Wall','-Wextra','-Werror',
          '-Wno-unused-parameter','-Wno-unused-function','-Wno-sign-compare','-Wno-error=maybe-uninitialized','-I'+str(repo),str(c),'-o',str(exe)]
    args+=shlex.split(os.environ.get('TAIL_TEST_CFLAGS',''))
    if os.name!='nt':args+=['-lm']
    subprocess.run(args,env=env,check=True)
    if not os.environ.get('TAIL_TEST_SKIP_RUN'):
        subprocess.run(runner+[str(exe),*sys.argv[3:]],env=env,check=True,timeout=60)
        if os.environ.get('TAIL_PENDING_NEGATIVE'):
            needle='''        if (!seg_len) {'''
            assert needle in generated
            controls=[('pending entry consumed',generated.replace(needle,'        if (false) {',1)),
                      ('valid RAM address zero rejected',generated.replace(needle,'        if (!segment_offset || !seg_len) {',1)),
                      ('pending entry ends source',generated.replace(needle,needle+'\n            d->vp.filters[v].source_ended = true;',1))]
            for name,mutant in controls:
                c.write_text(mutant,encoding='utf-8');subprocess.run(args,env=env,check=True)
                result=subprocess.run(runner+[str(exe),'pending'],env=env,stdout=subprocess.PIPE,stderr=subprocess.STDOUT,timeout=60)
                assert result.returncode and b'Assertion' in result.stdout,(name,result.stdout)
                print('Required negative control rejected:',name,flush=True)

        if os.environ.get('TAIL_S24_NEGATIVE'):
            sample=(repo/'hw/xbox/mcpx/apu/sample.h').read_text(encoding='utf-8')
            needle='return vp_sample_s32(value);'
            assert sample.count(needle)==1
            controls=[('low24 interpretation','return (int32_t)(value << 8) >> 8;'),
                      ('unsigned high24','return (int32_t)(value >> 8);'),
                      ('padding participates','return vp_sample_s32(value) + (value & 255);')]
            for name,replacement in controls:
                mutant=generated.replace('#include "hw/xbox/mcpx/apu/sample.h"',sample.replace(needle,replacement))
                c.write_text(mutant,encoding='utf-8');subprocess.run(args,env=env,check=True)
                result=subprocess.run(runner+[str(exe),'s24'],env=env,stdout=subprocess.PIPE,stderr=subprocess.STDOUT,timeout=60)
                assert result.returncode and b'Assertion' in result.stdout,(name,result.stdout)
                print('Required negative control rejected:',name,flush=True)
