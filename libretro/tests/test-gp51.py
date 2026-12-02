# SPDX-License-Identifier: GPL-2.0-or-later
"""Real C/JIT GP six-plane program into final native/folded monitor storage."""

from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
import os
import re
import shlex
import subprocess
import sys
import tempfile

root = Path(sys.argv[1]).resolve()
compiler_text = sys.argv[2] if len(sys.argv) > 2 else "cc"
compiler = shlex.split(compiler_text)
arch = os.environ.get(
    "GP51_ARCH", "aarch64" if "aarch64" in compiler_text else ""
)
runner = shlex.split(os.environ.get("GP51_RUNNER", ""))
# PE/COFF retains unrelated reference sections without whole-program pruning.
# LTO discards unused settings/GLib paths while retaining the real tested code.
portable_link = ["-flto"] if os.name == "nt" else []
sanitizers = shlex.split(
    os.environ.get(
        "GP51_CFLAGS",
        "-fsanitize=undefined -fsanitize-undefined-trap-on-error",
    )
)
# The production test target supplies the core's supported includes/CPU flags.
dry = subprocess.check_output(
    [
        "make",
        "-Bn",
        "CC=" + compiler_text,
        *(["ARCH=" + arch] if arch else []),
        "dspdmaspans",
    ],
    cwd=root,
    text=True,
)
commands = [
    shlex.split(line)
    for line in dry.splitlines()
    if " -o " in line and "test-dsp-dma-spans.c" in line
]
assert len(commands) == 1
command = commands[0]
assert command[: len(compiler)] == compiler
output = command.index("-o")
flags = [
    part
    for index, part in enumerate(command[len(compiler) :], len(compiler))
    if part != "-o" and index != output + 1 and not part.endswith(".c")
]
sources = [
    part
    for part in command[len(compiler) :]
    if part.endswith(".c") and not part.endswith("test-dsp-dma-spans.c")
]
sources += [
    "hw/xbox/mcpx/apu/dsp/dsp.c",
    "util/error.c",
    "libretro/glib/gcore.c",
    "libretro-common/queues/retro_spsc.c",
]

harness = (root / "libretro/tests/dspdiff.c").read_text()
a=harness.index("void *g_malloc(size_t n)");b=harness.index("/* The memory around a DSP",a)
harness=harness[:a]+harness[b:]
for name in ('read_peripheral','write_peripheral','dsp_start_frame_impl'):
    match=re.search(r'^(?:uint32_t|void) '+name+r'\(',harness,re.M)
    assert match,name
    end=harness.index('{',match.start())+1;depth=1
    while depth:depth+=(harness[end]=='{')-(harness[end]=='}');end+=1
    harness=harness[:match.start()]+harness[end:]
caller=(root/'hw/xbox/mcpx/apu/dsp/gp_ep.c').read_text()
match=re.search(r'^static void dsp_run_gp\([^;{]*\)\s*\{',caller,re.M)
end=caller.index('{',match.start())+1;depth=1
while depth:depth+=(caller[end]=='{')-(caller[end]=='}');end+=1
caller=caller[match.start():end]
monitor=(root/'hw/xbox/mcpx/apu/monitor.c').read_text()
monitor=re.sub(r'^#include "(?:apu_int.h|dsp/gp_ep.h)"\n','',monitor,flags=re.M).replace('#include "monitor.h"','#include "hw/xbox/mcpx/apu/monitor.h"')
words=re.findall(r'dd 0x([0-9a-fA-F]+)',(root/'libretro/tests/rom/gp51.inc').read_text())
program='static const uint32_t program[] = {'+','.join('0x'+w for w in words)+'};'
fixture=Path(__file__).with_suffix('.c').read_text().replace('/* CALLER */',caller).replace('/* MONITOR */',monitor).replace('/* PROGRAM */',program)
with tempfile.TemporaryDirectory(prefix='gp51-') as directory:
    tmp=Path(directory);(tmp/'dsp-harness.inc').write_text(harness)
    test=tmp/'test.c';test.write_text(fixture);exe=tmp/'test'
    common=flags+['-ffunction-sections','-fdata-sections','-I'+str(tmp),*portable_link,*sanitizers]
    objects=[]
    for i,source in enumerate(sources):
        obj=tmp/('source-'+str(i)+'.o')
        subprocess.run(compiler+common+['-c',str(root/source),'-o',str(obj)],cwd=root,check=True)
        objects.append(str(obj))
    mutations={
        'wrong-channel':('int16_t sample = (int16_t)(planes[channel * NUM_SAMPLES_PER_FRAME + i] >> 8);','int16_t sample = (int16_t)(planes[((channel+1)%6) * NUM_SAMPLES_PER_FRAME + i] >> 8);','p[i*6+ch]==expected(i,ch)'),
        'missing-center-fold':('((int64_t)center + back) * 23170','(int64_t)back * 23170','p[i*2]==fold(expected(i,0),expected(i,2),expected(i,4))'),
        'missing-GP-route':('if (d->monitor.point == MCPX_APU_DEBUG_MON_GP_SURROUND) {','if (d->monitor.point == MCPX_APU_DEBUG_MON_GP) {','p[i*2]==fold(expected(i,0),expected(i,2),expected(i,4))'),
        'competing-EP-producer':('    if (gp51_requested) return NULL;','    /* wrong EP producer admission */','!mcpx_apu_monitor_begin_ahead(32)'),
        'missing-host-gain':('out[i * 6 + channel] = mcpx_apu_monitor_scale_s16(sample, gain);','out[i * 6 + channel] = sample;','p[i]==(native?16384:32767)'),
    }
    for name in ['production',*mutations]:
        code=fixture
        if name in mutations:
            old,new,marker=mutations[name];assert code.count(old)==1,(name,code.count(old));code=code.replace(old,new,1)
        test.write_text(code)
        subprocess.run(compiler+common+[str(test),*objects,'-pthread','-lm','-Wl,--gc-sections','-o',str(exe)],cwd=root,check=True)
        result=subprocess.run(runner+[str(exe)],capture_output=True,timeout=60)
        if name=='production':sys.stdout.buffer.write(result.stdout);sys.stderr.buffer.write(result.stderr);result.check_returncode()
        else:
            assert result.returncode==1 and re.sub(rb'\s+',b'',marker.encode()) in re.sub(rb'\s+',b'',result.stderr),(name,result.returncode,result.stderr)
            print('GP51 real guest fault rejected:',name,result.stderr.decode().strip(),flush=True)
