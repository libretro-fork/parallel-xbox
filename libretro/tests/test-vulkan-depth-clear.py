# SPDX-License-Identifier: GPL-2.0-or-later
"""Production Vulkan framebuffers/passes/clears with a larger depth image."""
from pathlib import Path
import os
import re
import subprocess
import sys
import tempfile

repo = Path(sys.argv[1]).resolve()
source = (repo / 'hw/xbox/nv2a/pgraph/vk/draw.c').read_text()
parts = []
for name in ('create_render_pass', 'create_frame_buffer', 'begin_render_pass', 'pgraph_vk_clear_surface'):
    match = re.search(r'^(?:static )?(?:void|VkRenderPass) ' + name + r'\(', source, re.M)
    assert match, name
    end = source.index('{', match.start()) + 1
    depth = 1
    while depth:
        depth += (source[end] == '{') - (source[end] == '}')
        end += 1
    parts.append(source[match.start():end])
code = Path(__file__).with_suffix('.c').read_text().replace('/* PRODUCTION */', '\n'.join(parts))
objects = 'r->shader_objects.draw' in parts[2]
code = '#define VK_CLEAR_SHADER_OBJECT_ROUTE %d\n' % objects + code
with tempfile.TemporaryDirectory(prefix='vulkan-depth-clear-') as directory:
    folder = Path(directory)
    (folder / 'test.c').write_text(code)
    exe = folder / ('test.exe' if os.name == 'nt' else 'test')
    command=[sys.argv[2] if len(sys.argv)>2 else 'gcc', '-O2', '-std=gnu11',
                    '-Wall', '-Wextra', '-Werror', '-Wno-unused-parameter',
                    '-Wno-sign-compare', '-Wno-type-limits', '-I' + str(repo), '-I'+str(repo/'deps/vulkan-headers'),str(folder / 'test.c'),'-o',str(exe)]
    command+=['-LC:/Windows/System32','-l:vulkan-1.dll','-static'] if os.name=='nt' else ['-lvulkan']
    subprocess.run(command,check=True)
    subprocess.run([str(exe)], check=True, timeout=30)
    if objects:
        for name, old, new in (
            ('clear enters dynamic draw route', 'if (r->shader_objects.draw) {', 'if (r->shader_objects.draw || pg->clearing) {'),
            ('clear keeps object bindings', 'shader_objects_unbind(r);', '(void)shader_objects_unbind;'),
        ):
            assert code.count(old) == 1, name
            (folder / 'test.c').write_text(code.replace(old, new, 1))
            subprocess.run(command, check=True)
            result = subprocess.run([str(exe)], capture_output=True, timeout=30)
            assert result.returncode and b'assert' in result.stderr.lower(), (name, result.stderr)
            print('Required negative control rejected:', name)
