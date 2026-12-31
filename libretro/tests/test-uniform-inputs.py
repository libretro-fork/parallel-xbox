#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""The words a shader stage's uniform values are worked out from are all named:
the production setters against the production list, each bit of the GPU's state
changed in turn. Each input left out in turn must be missed.
Usage: test-uniform-inputs.py CHECKOUT [CC]"""
from pathlib import Path
import re, subprocess, sys, tempfile

root = Path(sys.argv[1]).resolve()
cc = sys.argv[2] if len(sys.argv) > 2 else 'cc'
glsl = root/'hw/xbox/nv2a/pgraph/glsl'
flags = ['-O2', '-std=gnu11', '-fwrapv', '-fno-strict-aliasing', '-ffunction-sections', '-fdata-sections',
         '-D_GNU_SOURCE', '-DHAVE_THREAD_STORAGE', '-DVK_NO_PROTOTYPES', '-DCOMPILING_PER_TARGET', '-msse2', '-mcx16', '-w',
         '-DCONFIG_TARGET="i386-softmmu-config-target.h"', '-DCONFIG_DEVICES="i386-softmmu-config-devices.h"']
for d in ('libretro/gen', '.', 'libretro/glib', 'libretro-common/include', 'libretro/gen/qapi', 'libretro/gen/trace',
          'libretro/gen/data', 'include', 'host/include/x86_64', 'host/include/generic', 'tcg/i386', 'linux-headers',
          'deps/vulkan-headers', 'target/i386', 'libretro', 'deps/nv2a_vsh_cpu/src',
          'hw/xbox/nv2a/pgraph/thirdparty/gloffscreen', 'hw/xbox/nv2a/pgraph/glsl'):
    flags += ['-iquote' if d in ('include', '.', 'libretro/gen') else '-I', str(root/d)]
flags += ['-I'+str(root), '-I'+str(root/'include'), '-I'+str(root/'libretro/gen')]
source = (glsl/'uniform-cache.c').read_text()

with tempfile.TemporaryDirectory(prefix='uniform-inputs-') as tmp:
    tmp = Path(tmp)
    objects = []
    for f in (glsl/'psh.c', glsl/'vsh.c', glsl/'common.c', root/'hw/xbox/nv2a/pgraph/vertex.c',
              Path(__file__).with_suffix('.c')):
        objects.append(str(tmp/(f.stem+'.o')))
        subprocess.run([cc, *flags, '-c', str(f), '-o', objects[-1]], check=True)

    def run(text):
        (tmp/'cache.c').write_text(text)
        subprocess.run([cc, *flags, '-c', str(tmp/'cache.c'), '-o', str(tmp/'cache.o')], check=True)
        # the setters need little of what else is in their files
        subprocess.run([cc, *objects, str(tmp/'cache.o'), '-Wl,--gc-sections', '-Wl,--unresolved-symbols=ignore-all',
                        '-no-pie', '-lm', '-o', str(tmp/'test')], check=True, stderr=subprocess.DEVNULL)
        return subprocess.run([str(tmp/'test')], capture_output=True, text=True, timeout=300)

    done = run(source)
    assert not done.returncode, done.stderr or done.returncode
    print(done.stdout, end='')
    first = source.index('void pgraph_vsh_uniform_inputs(')
    body = source[first:source.index('/* Open addressing over 8 slots')]
    inputs = re.findall(r'(?:uniform_input|uniform_input_float|input_regs)\((?:[^;]|\n)*?\);', body)
    assert len(inputs) > 35, len(inputs)
    at = 0
    for text in inputs:
        at = body.index(text, at)
        fault = source[:first]+body[:at]+'(void)pg;'+body[at+len(text):]+source[first+len(body):]
        at += len(text)
        done = run(fault)
        name = ' '.join(text.split())
        assert done.returncode == 1 and 'no input does' in done.stderr, (name, done.returncode, done.stdout, done.stderr)
        print('Required omission noticed:', name[:100])
