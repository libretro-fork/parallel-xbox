#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""The words a texture is found by, against all that is made from the
console's state for it. Usage: test-texture-words.py CHECKOUT [CC] [--faults]"""
from pathlib import Path
import re, subprocess, sys, tempfile

faults = '--faults' in sys.argv
args = [a for a in sys.argv[1:] if a != '--faults']
root = Path(args[0] if args else '.').resolve()
cc = args[1] if len(args) > 1 else 'cc'
here = Path(__file__).resolve().parent
pgraph = root / 'hw/xbox/nv2a/pgraph'
source = (pgraph / 'texture.c').read_text()
direct = (pgraph / 'd3d11/texture.c').read_text()
if 'void pgraph_texture_words(' not in source:
    sys.exit('FAIL: each draw works its textures out again')


def function(text, start):
    return re.search(r'^' + re.escape(start) + r'[^;{]*\n\{.*?^\}', text,
                     re.M | re.S).group()


# the sampler is made in the renderer: from no register that is not a word
words = function(source, 'void pgraph_texture_words(')
sampler = function(direct, 'static D3D11StateObject *sampler_for(')
missing = set(re.findall(r'pgraph_reg_r\(pg, (\w+)', sampler)) - \
    set(re.findall(r'pgraph_reg_r\(pg, (\w+)', words))
if missing:
    sys.exit('FAIL: a sampler is made from %s, no word' % sorted(missing))

# the flags test-uniform-inputs.py builds the same files with
text = (here / 'test-uniform-inputs.py').read_text()
space = {'root': root}
exec(text[text.index('flags = ['):text.index('source = ')], space)
flags = space['flags']

with tempfile.TemporaryDirectory(prefix='texture-words-') as tmp:
    tmp = Path(tmp)
    test = str(tmp / 'test.o')
    subprocess.run([cc, *flags, '-c', str(here / 'test-texture-words.c'),
                    '-o', test], check=True)

    def run(source):
        (tmp / 'texture.c').write_text(source)
        subprocess.run([cc, *flags, '-I' + str(pgraph), '-c',
                        str(tmp / 'texture.c'), '-o', str(tmp / 'texture.o')],
                       check=True)
        subprocess.run([cc, test, str(tmp / 'texture.o'), '-Wl,--gc-sections',
                        '-Wl,--unresolved-symbols=ignore-all',
                        '-Wl,-z,muldefs', '-no-pie', '-lm', '-o',
                        str(tmp / 'test')], check=True,
                       stderr=subprocess.DEVNULL)
        return subprocess.run([str(tmp / 'test')], capture_output=True,
                              text=True, timeout=300)

    done = run(source)
    print(done.stdout, end='')
    if done.returncode:
        sys.exit(done.stderr[-2000:] or 'exit %d' % done.returncode)
    if faults:
        for k in range(12):
            old = '    words[%d] = ' % k
            assert words.count(old) == 1, old
            bad = words.replace(old, old + '0 & ')
            done = run(source.replace(words, bad))
            assert done.returncode == 1 and 'FAIL' in done.stderr, \
                (old, done.returncode, done.stderr[-500:])
            print('noticed without', old.strip(), done.stderr.strip()[:80])
