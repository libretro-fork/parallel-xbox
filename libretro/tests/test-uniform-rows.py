#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""The vertex constants each stage's block gets at a draw, through the
production source and setter: what it reads, and no more than was written.
Usage: test-uniform-rows.py CHECKOUT [CC] [--faults]"""
from pathlib import Path
import re, subprocess, sys, tempfile

faults = '--faults' in sys.argv
args = [a for a in sys.argv[1:] if a != '--faults']
root = Path(args[0]).resolve()
cc = args[1] if len(args) > 1 else 'cc'
here = Path(__file__).resolve().parent
glsl = root/'hw/xbox/nv2a/pgraph/glsl'
header = (glsl/'uniform-cache.h').read_text()
source = (glsl/'uniform-cache.c').read_text()
if 'vsh_rows_write' not in header:
    sys.exit('FAIL: a draw that writes one constant has all 192 compared')

# the flags test-uniform-inputs.py builds the same files with
text = (here/'test-uniform-inputs.py').read_text()
space = {'root': root}
exec(text[text.index('flags = ['):text.index('source = ')], space)
flags = space['flags']

with tempfile.TemporaryDirectory(prefix='uniform-rows-') as tmp:
    tmp = Path(tmp)
    objects = []
    for f in (glsl/'psh.c', glsl/'vsh.c', glsl/'common.c', root/'hw/xbox/nv2a/pgraph/vertex.c'):
        objects.append(str(tmp/(f.stem+'.o')))
        subprocess.run([cc, *flags, '-c', str(f), '-o', objects[-1]], check=True)

    def run(header, source):
        (tmp/'uniform-cache.h').write_text(header)
        inc = '#include "hw/xbox/nv2a/pgraph/glsl/uniform-cache.h"'
        test = (here/'test-uniform-rows.c').read_text()
        assert inc in test
        (tmp/'test.c').write_text(test.replace(inc, f'#include "{tmp}/uniform-cache.h"'))
        source, n = re.subn(r'#include "uniform-cache.h"', f'#include "{tmp}/uniform-cache.h"', source)
        assert n == 1
        (tmp/'cache.c').write_text(source)
        for c in ('test', 'cache'):
            subprocess.run([cc, *flags, '-c', str(tmp/(c+'.c')), '-o', str(tmp/(c+'_.o'))], check=True)
        subprocess.run([cc, str(tmp/'test_.o'), str(tmp/'cache_.o'), *objects, '-Wl,--gc-sections',
                        '-Wl,--unresolved-symbols=ignore-all', '-no-pie', '-lm', '-o', str(tmp/'run')],
                       check=True, stderr=subprocess.DEVNULL)
        return subprocess.run([str(tmp/'run')], capture_output=True, text=True, timeout=300)

    # its own directory first: "vsh.h" and "psh.h" are the checkout's
    flags += ['-I'+str(glsl)]
    done = run(header, source)
    print(done.stdout, end='')
    if done.returncode:
        sys.exit(done.stderr or f'exit {done.returncode}')
    if not faults:
        sys.exit(0)
    for name, which, old, new in (
            ('from longer ago than is kept', 0, 'had = had && now - gen <= VSH_ROWS_KEPT;', ''),
            ('the last generation alone', 0, 'for (at = gen; had', 'for (at = now - 1; had'),
            ('a generation short', 0, 'src->rows[(at + 1) %', 'src->rows[at %'),
            ('all, read or not', 0, 'left &= reads->m[i]; left; left', 'left &= ~0ull; left; left'),
            ('the block starts with them', 0, 'at + k * 16 < to', 'k * 16 < to'),
            ('another word of the row', 0, '| (a[1] ^ b[1])', ''),
            ('never told', 0, 'changed = true;', ''),
            ('a loaded state is not all', 1, '% VSH_ROWS_KEPT], 0xff,', '% VSH_ROWS_KEPT], 0,'),
            ('marks stay', 1, 'memset(&pg->vsh_constants_dirty[i], 0, sizeof(some));', ''),
            ('the material is not looked at', 1, '(ff && !src->ff_valid) || material_differs(pg, &src->values, ff);', 'false;'),
            ('nor the back of it', 1, 'diff |= float_diff(v->specularParamsBack[0][i],\n                           pg->specular_params_back[i]);', ''),
            ('a light is not enough', 1, '!dirty[UNISEC_LTCTX] && !dirty[UNISEC_LIGHT]) {', '!dirty[UNISEC_LTCTX]) {'),
            ('nor points', 1, '!dirty[UNISEC_PP] &&', '')):
        texts = [header, source]
        assert texts[which].count(old) == 1, (name, texts[which].count(old))
        texts[which] = texts[which].replace(old, new)
        done = run(*texts)
        assert done.returncode == 1 and 'FAIL' in done.stderr, (name, done.returncode, done.stdout, done.stderr)
        print('fault noticed:', name, '-', done.stderr.strip()[:90])
