#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Exercise real final-seed service/drain/take with delayed actual-SPSC output."""
from pathlib import Path
import os, re, shlex, subprocess, sys, tempfile

root = Path(sys.argv[1]).resolve()
cc = sys.argv[2] if len(sys.argv) > 2 else 'cc'
fixtures = ('test-seed-completion.py', 'test-seed-completion.c')
introduced = [name for name in fixtures if (root / 'libretro/tests' / name).is_file()]
runtime_files = sorted((root / 'hw/xbox/nv2a/pgraph/vk').rglob('*'))
advertisements = [path for path in runtime_files if path.suffix in ('.c', '.h', '.inc') and
                  re.search(r'\bvoid\s+vk_spec_drain_words\s*\(', path.read_text(encoding='utf-8'))]
if not introduced and not advertisements:
    history = subprocess.run(['git', 'log', '-1', '--format=%H', '--', 'libretro/tests/test-seed-completion.py'],
                             cwd=root, capture_output=True, text=True, check=True)
    assert not history.stdout.strip(), 'previously introduced completion coverage removed'
    print('Historical revision: delayed-final completion contract not introduced')
    raise SystemExit(0)
assert len(introduced) == len(fixtures) and advertisements, 'incomplete completion contract/implementation'
source = (root / 'hw/xbox/nv2a/pgraph/vk/shaders.c').read_text(encoding='utf-8')
for path in advertisements:
    if path.name != 'shaders.c':
        source += '\n' + path.read_text(encoding='utf-8')
if '--scope-only' in sys.argv:
    print('Completion contract present; fixtures and implementation required')
    raise SystemExit(0)
header = (root / 'hw/xbox/nv2a/pgraph/vk/renderer.h').read_text(encoding='utf-8')
glsl = (root / 'hw/xbox/nv2a/pgraph/vk/glsl.h').read_text(encoding='utf-8')

def function(name):
    match = re.search(r'^static [^\n]*\b' + name + r'\([^;{]*\)\s*\{', source, re.M)
    assert match, name
    end = source.index('{', match.start()) + 1
    depth = 1
    while depth:
        depth += (source[end] == '{') - (source[end] == '}')
        end += 1
    return source[match.start():end]

types = '\n'.join([
    re.search(r'typedef struct ShaderModuleCacheKey \{.*?\} ShaderModuleCacheKey;', header, re.S)[0],
    'typedef struct ShaderLayouts ShaderLayouts;',
    re.search(r'typedef struct ShaderSource \{.*?\} ShaderSource;', glsl, re.S)[0],
    re.search(r'typedef struct VkSpecDone \{.*?\} VkSpecDone;', source, re.S)[0]])
globals_code = source[source.index('static VkSpecDone vk_spec_ready['):source.index('static void vk_spec_ready_remove_order(')]
names = ('vk_spec_find', 'vk_spec_ready_remove_order', 'vk_spec_ready_push',
         'vk_spec_ready_take_at', 'vk_spec_take_ready', 'vk_spec_drain_words', 'vk_spec_drain', 'vk_seed_step')
pieces = [function(name) for name in names]
if 'static inline void vk_spec_accept_word(' in source:
    pieces.insert(names.index('vk_spec_drain_words'), function('vk_spec_accept_word'))
if 'static inline void vk_spec_finish_word_state(' in source:
    pieces.insert(names.index('vk_spec_drain_words'), function('vk_spec_finish_word_state'))
functions = '\n'.join(pieces)
fixture = Path(__file__).with_suffix('.c').read_text(encoding='utf-8')
fixture = fixture.replace('/* TYPES */', types).replace('/* GLOBALS */', globals_code)

step = function('vk_seed_step')
assert '        vk_spec_drain_words();\n        return;' in step, 'late completion service survives exhausted producer'
old_gate = step.replace('        vk_spec_drain_words();\n', '', 1)
controls = [
    ('parent-final-gate', functions.replace(step, old_gate), 'delayed final publication adopted', ['-DNO_IDLE_ASSERT']),
    ('missing-ready-publication', functions.replace('vk_spec_ready[slot] = *done;', '(void)done;'), 'exact colliding key ownership transfer', []),
    ('missing-state-phase', functions.replace('vk_spec_track[t].phase = VK_SPEC_ADOPTED;', '(void)t;'), 'state completion phase', []),
    ('lost-last-reference', functions.replace('d->spirv = NULL;', 'pgraph_vk_shader_source_unref(spv);\n    d->spirv = NULL;'), 'last consumer reference retained', []),
    ('native-adoption-on-late-service', functions.replace(step, step.replace('        vk_spec_drain_words();', '        vk_spec_drain();')), 'no native preraster adoption for shader objects', []),
    ('unbounded-idle-poll', functions.replace('!vk_spec_started || vk_spec_undrained == 0', '!vk_spec_started'), 'zero queue reads after final completion', [])]
# MinGW ships the UBSan trap pass, but no ASan/UBSan runtime libraries.
# Linux keeps both sanitizers; an explicit architecture override is retained.
default_sanitizers = ('-fsanitize=undefined -fsanitize-undefined-trap-on-error'
                      if os.name == 'nt' else
                      '-fsanitize=address,undefined -fno-omit-frame-pointer')
flags = shlex.split(os.environ.get('SEED_COMPLETION_CFLAGS', default_sanitizers))
flags.append('-fno-sanitize-recover=all')
runner = shlex.split(os.environ.get('SEED_COMPLETION_RUNNER', ''))
with tempfile.TemporaryDirectory(prefix='seed-completion-') as folder:
    out = Path(folder)
    (out / 'qemu').mkdir()
    (out / 'qemu/osdep.h').write_text('#include <stdint.h>\n#include <stdbool.h>\n#include <stddef.h>\n')
    (out / 'qemu/mstring.h').write_text('typedef struct MString MString;\n')
    for name, body, marker, extra in [('production', functions, None, [])] + controls:
        path = out / (name + '.c')
        path.write_text(fixture.replace('/* PRODUCTION */', body), encoding='utf-8')
        exe = out / (name + ('.exe' if os.name == 'nt' else ''))
        command = shlex.split(cc) + ['-O2', '-g', '-std=gnu11', '-Wall', '-Wextra', '-Werror'] + flags + extra + [
            '-I' + str(out), '-I' + str(root), '-I' + str(root / 'include'),
            '-I' + str(root / 'libretro-common/include'), '-I' + str(root / 'deps/vulkan-headers'),
            str(path), str(root / 'libretro-common/queues/retro_spsc.c'), '-o', str(exe)]
        subprocess.run(command, check=True)
        result = subprocess.run(runner + [str(exe)], capture_output=True, text=True, timeout=60)
        if marker is None:
            assert result.returncode == 0 and not result.stderr, result.stdout + result.stderr
            print(result.stdout.strip())
        else:
            assert result.returncode == 1 and 'FAIL seed-completion: ' + marker in result.stderr, (name, result.returncode, result.stdout, result.stderr)
            print('PASS exact fault:', name, marker)
