#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""What Vulkan's draws bind and push is there, and not bound twice over.
Usage: test-vk-draw-binds.py CHECKOUT [CC]"""
from pathlib import Path
import re, subprocess, sys, tempfile

root = Path(sys.argv[1]).resolve()
cc = sys.argv[2] if len(sys.argv) > 2 else 'cc'
draw = (root/'hw/xbox/nv2a/pgraph/vk/draw.c').read_text()
state = (root/'hw/xbox/nv2a/pgraph/vk/renderer.h').read_text()


def function(name):
    m = re.search(r'^(?:static )?\w+ \*?'+name+r'\([^;{]*\)\s*\{', draw, re.M)
    assert m, name
    end = draw.index('{', m.start())+1
    depth = 1
    while depth:
        depth += (draw[end] == '{')-(draw[end] == '}')
        end += 1
    return draw[m.start():end]


# the places that say the command buffer has nothing, or not all
assert 'memset(&r->bound, 0, sizeof(r->bound));' in function('pgraph_vk_begin_command_buffer')
assert 'r->bound.push_layout = VK_NULL_HANDLE;' in function('pgraph_vk_begin_nondraw_commands')
end = state.index('    } bound;')
bound = state[state.rindex('    struct {', 0, end):end]+'    } bound;'
parts = '\n'.join(function(n) for n in (
    'bind_descriptor_sets', 'push_vertex_attr_values', 'bind_vertex_buffer', 'bind_index_buffer'))
fixture = Path(__file__).with_suffix('.c').read_text().replace('/* BOUND */', bound)
faults = [
    ('offsets-not-looked-at', '!memcmp(r->bound.offsets, offsets, sizeof(offsets))', 'true'),
    ('layout-not-looked-at', 'r->bound.sets_layout == layout && ', ''),
    ('push-by-count', '!memcmp(r->bound.push, values,\n                    num_uniform_attrs * sizeof(values[0]))', 'true'),
    ('push-of-another-layout', 'r->bound.push_layout == layout &&', ''),
    ('vertices-by-count', '!memcmp(r->bound.vertex_at, offsets, n * sizeof(offsets[0]))', 'true'),
    ('vertex-buffer-not-looked-at', '!memcmp(r->bound.vertex, buffers, n * sizeof(buffers[0]))', 'true'),
    ('constants-over-the-first', 'r->bound.vertex_n = 0;', ''),
    ('index-type-not-looked-at', ' || r->bound.index_type != type', ''),
    ('index-buffer-not-looked-at', 'r->bound.index != buffer || ', ''),
    ('always-bound', 'if (r->bound.vertex_n == n &&', 'if (false &&'),
]
with tempfile.TemporaryDirectory(prefix='vk-draw-binds-') as tmp:
    src, exe = Path(tmp)/'test.c', Path(tmp)/'test'

    def run(text, fault=None):
        src.write_text(fixture.replace('/* PRODUCTION */', text))
        subprocess.run([cc, '-O2', '-std=gnu11', '-Wall', '-Wextra', '-Werror', '-Wno-sign-compare',
                        '-fsanitize=undefined', '-fno-sanitize-recover=all',
                        '-I'+str(root/'deps/vulkan-headers'), str(src), '-o', str(exe)], check=True)
        done = subprocess.run([str(exe)], capture_output=True, text=True, timeout=60)
        if fault:
            assert done.returncode and 'ssertion' in done.stderr, (fault, done.stdout, done.stderr)
            print('Required fault rejected:', fault)
        else:
            assert not done.returncode, done.stderr
            print(done.stdout, end='')

    run(parts)
    for label, before, after in faults:
        assert before in parts, label
        run(parts.replace(before, after, 1), label)
