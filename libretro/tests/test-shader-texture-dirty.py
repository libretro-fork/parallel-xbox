#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Which changes of a draw's textures have its shaders looked for again,
through the production check and setters.
Usage: test-shader-texture-dirty.py CHECKOUT [CC] [--faults]"""
from pathlib import Path
import subprocess, sys, tempfile

faults = '--faults' in sys.argv
args = [a for a in sys.argv[1:] if a != '--faults']
root = Path(args[0]).resolve()
cc = args[1] if len(args) > 1 else 'cc'
here = Path(__file__).resolve().parent
pgraph = root/'hw/xbox/nv2a/pgraph'
source = (pgraph/'glsl/shaders.c').read_text()
if 'texture_part' not in source:
    sys.exit('FAIL: every other texture has a draw look for its shaders again')

# the flags test-uniform-inputs.py builds the same files with
text = (here/'test-uniform-inputs.py').read_text()
space = {'root': root}
exec(text[text.index('flags = ['):text.index('source = ')], space)
flags = space['flags']
# the map's two users in pgraph.c, without the rest of it
whole = (pgraph/'pgraph.c').read_text()
at = whole.index('void pgraph_clear_dirty_reg_map(')
clear = whole[at:whole.index('\n}\n', at)+3]

with tempfile.TemporaryDirectory(prefix='shader-texture-') as tmp:
    tmp = Path(tmp)
    (tmp/'clear.c').write_text('#include "hw/xbox/nv2a/pgraph/pgraph.h"\n'
                               '#include "hw/xbox/nv2a/pgraph/glsl/shaders.h"\n'+clear)
    objects = []
    for f in (pgraph/'glsl/psh.c', pgraph/'glsl/vsh.c', pgraph/'glsl/geom.c', pgraph/'glsl/common.c',
              pgraph/'texture.c', tmp/'clear.c', here/'test-shader-texture-dirty.c'):
        objects.append(str(tmp/(f.stem+'.o')))
        subprocess.run([cc, *flags, '-c', str(f), '-o', objects[-1]], check=True)

    def run(source):
        (tmp/'shaders.c').write_text(source.replace('#include "shaders.h"',
                                                    '#include "hw/xbox/nv2a/pgraph/glsl/shaders.h"'))
        subprocess.run([cc, *flags, '-c', str(tmp/'shaders.c'), '-o', str(tmp/'shaders.o')], check=True)
        subprocess.run([cc, *objects, str(tmp/'shaders.o'), '-Wl,--gc-sections', '-Wl,--unresolved-symbols=ignore-all',
                        '-Wl,-z,muldefs', '-no-pie', '-lm', '-o', str(tmp/'test')], check=True, stderr=subprocess.DEVNULL)
        return subprocess.run([str(tmp/'test')], capture_output=True, text=True, timeout=300)

    done = run(source)
    print(done.stdout, end='')
    if done.returncode:
        sys.exit(done.stderr[-2000:] or f'exit {done.returncode}')
    if not faults:
        sys.exit(0)
    for name, old, new in (
            ('signed G8B8 as any other', '    case NV097_SET_TEXTURE_FORMAT_COLOR_SZ_G8B8:\n', ''),
            ('linear G8B8 as any other', '    case NV097_SET_TEXTURE_FORMAT_COLOR_LU_IMAGE_G8B8:\n', ''),
            ('the filter of a float depth', '    case NV097_SET_TEXTURE_FORMAT_COLOR_LU_IMAGE_DEPTH_Y16_FLOAT:\n', ''),
            ('a depth of 24 bits', 'kind = 1;', ''),
            ('a video texture', 'kind = 2;', ''),
            ('a linear texture', '(info.linear ? 4 : 0) | ', ''),
            ('a depth texture', ' | (info.depth ? 8 : 0)', ''),
            ('a convolution', 'kind |= 16 | GET_MASK(filter, NV_PGRAPH_TEXFILTER0_CONVOLUTION_KERNEL)\n'
             '                         << 5;', ''),
            ('which convolution', 'kind |= 16 | GET_MASK(filter, NV_PGRAPH_TEXFILTER0_CONVOLUTION_KERNEL)\n'
             '                         << 5;', 'kind |= 16;'),
            ('a cube', 'fmt & (NV_PGRAPH_TEXFMT0_CUBEMAPENABLE |', 'fmt & (0 |'),
            ('three dimensions', 'NV_PGRAPH_TEXFMT0_BORDER_SOURCE |\n                             '
             'NV_PGRAPH_TEXFMT0_DIMENSIONALITY)', 'NV_PGRAPH_TEXFMT0_BORDER_SOURCE)'),
            ('the interface at a larger scale', 'pg->surface_scale_factor > 1 &&\n         !(pgraph_reg_r', 'false &&\n         !(pgraph_reg_r'),
            ('every texture is another', 'return whole || texture_part(pg, fmt, filter) !=',
             'return true || texture_part(pg, fmt, filter) !='),
            ('a sibling', 'return whole || texture', 'return texture')):
        # (the words of a state, further on, are test-shader-words.py's)
        end = source.index('/* Every register field and every other value')
        assert source[:end].count(old) == 1, (name, source[:end].count(old))
        done = run(source[:end].replace(old, new)+source[end:])
        assert done.returncode == 1 and 'FAIL' in done.stderr, (name, done.returncode, done.stdout, done.stderr[-500:])
        print('fault noticed:', name, '-', done.stderr[done.stderr.rindex('FAIL'):].strip()[:90])
