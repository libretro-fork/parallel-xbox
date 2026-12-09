# SPDX-License-Identifier: GPL-2.0-or-later
"""Check real classic masked clears and modeled shader-object transitions.

Production pre-draw selection, clear pipelines, static SPIR-V, render passes,
framebuffers and clear commands execute against Vulkan. Object drawing and the
ordinary begin/end-draw callers are modeled; native object drawing is not claimed.
"""
import argparse
from contextlib import nullcontext
import json
import os
from pathlib import Path
import re
import subprocess
import tempfile


def function(source, name):
    match = re.search(
        r'^(?:static )?(?:void|bool|VkRenderPass) ' + name +
        r'\([^;{]*\)\s*\{', source, re.M)
    assert match, name
    end = source.index('{', match.start()) + 1
    depth = 1
    while depth:
        depth += (source[end] == '{') - (source[end] == '}')
        end += 1
    return source[match.start():end]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('checkout', type=Path)
    parser.add_argument('cc', nargs='?', default='gcc')
    parser.add_argument('--keep', type=Path)
    parser.add_argument('--compile-only', action='store_true',
                        help='Compile all unchanged numeric/fault workloads without using Vulkan')
    args = parser.parse_args()
    repo = args.checkout.resolve()
    source = (repo / 'hw/xbox/nv2a/pgraph/vk/draw.c').read_text()
    parts = [function(source, name) for name in (
        'create_render_pass', 'create_frame_buffer', 'begin_render_pass',
        'create_clear_pipeline', 'clear_needs_color_draw', 'begin_pre_draw',
        'pgraph_vk_clear_surface')]
    objects = 'r->shader_objects.draw' in parts[2]
    clear_objects = 'shader_objects.clear_draw' in parts[5]
    if (repo / 'hw/xbox/nv2a/pgraph/vk/shader-object.inc').exists():
        assert objects, 'advertised object route lost its scope consumer'
    fixture = Path(__file__).with_suffix('.c').read_text()
    code = ('#define VK_CLEAR_SHADER_OBJECT_ROUTE %d\n' % objects +
            '#define VK_CLEAR_OPTIONAL_OBJECTS %d\n' % clear_objects +
            fixture.replace('/* PRODUCTION */', '\n'.join(parts)))
    faults = [
        ('write mask widened', '.colorWriteMask = write_mask,',
         '.colorWriteMask = write_mask | 15,', b'pixel[channel]==expected'),
        ('wrong clear color', 'c[0] = 1;', 'c[0] = 0;',
         b'pixel[channel]==expected'),
        ('clear rectangle moved', '.x = xmin, .y = ymin', '.x = 0, .y = 0',
         b'depth_value=='),
        ('pipeline cache hit ignored',
         'if (snode->pipeline != VK_NULL_HANDLE) {', 'if (false) {',
         b'pipeline_creations==native_before'),
        ('masked clear lost pre-draw route',
         'return r->color_binding && color && color != NV097_CLEAR_SURFACE_COLOR;',
         '(void)r; (void)color; return false;', b'r->pipeline_binding'),
    ]
    if objects:
        faults.extend([
            ('clear entered object route',
             ('r->shader_objects.enabled && r->shader_objects.clear_vertex &&\n        r->shader_objects.clear_fragment' if clear_objects else 'r->shader_objects.draw && !pg->clearing'),
             ('r->shader_objects.enabled' if clear_objects else 'r->shader_objects.draw'),
             (b'!r->shader_objects.draw' if clear_objects else b'clear entered dynamic draw rendering')),
            ('clear retained object bindings', 'shader_objects_unbind(r);',
             '(void)shader_objects_unbind;', b'!r->shader_objects.bound'),
            ('pre-draw omitted clear route',
             ('if (pg->clearing) r->shader_objects.draw = r->shader_objects.clear_draw;' if clear_objects else 'if (pg->clearing) r->shader_objects.draw = false;'), '(void)pg;',
             (b'clear entered dynamic draw rendering' if clear_objects else b'!r->shader_objects.draw')),
        ])
    if args.keep:
        args.keep.mkdir(parents=True, exist_ok=False)
    context = (nullcontext(str(args.keep.resolve())) if args.keep else
               tempfile.TemporaryDirectory(prefix='vulkan-masked-clear-'))
    with context as temporary:
        folder = Path(temporary)
        results = []
        for name, before, after, marker in [('production', '', '', b''), *faults]:
            text = code
            if before:
                # The direct render-pass guard precedes pre-draw's scope check.
                expected = 2 if name == 'clear entered object route' and not clear_objects else 1
                assert text.count(before) == expected, (name, text.count(before))
                text = text.replace(before, after, 1)
            stem = name.replace(' ', '-')
            c_source = folder / (stem + '.c')
            binary = folder / (stem + ('.exe' if os.name == 'nt' else ''))
            c_source.write_text(text)
            command = [
                args.cc, '-O2', '-std=gnu11', '-Wall', '-Wextra', '-Werror',
                '-Wno-unused-parameter', '-Wno-sign-compare', '-Wno-type-limits',
                '-I' + str(repo), '-I' + str(repo / 'deps/vulkan-headers'),
                '-I' + str(repo / 'deps/spirv-headers/include'), str(c_source),
                str(repo / 'hw/xbox/nv2a/pgraph/spv/clear.c'), '-o', str(binary),
            ]
            command += (['-LC:/Windows/System32', '-l:vulkan-1.dll', '-static']
                        if os.name == 'nt' else ['-lvulkan'])
            subprocess.run(command, check=True)
            if args.compile_only:
                results.append({'name': name, 'compiled': True, 'executed': False})
                continue
            result = subprocess.run([str(binary)], capture_output=True, timeout=120)
            (folder / (stem + '.stdout')).write_bytes(result.stdout)
            (folder / (stem + '.stderr')).write_bytes(result.stderr)
            if before:
                compact = re.sub(rb'\s+', b'', result.stderr)
                assert (result.returncode and b'FAIL masked-clear' in result.stderr
                        and re.sub(rb'\s+', b'', marker) in compact), (
                            name, result.returncode, result.stderr)
                print('Required masked-clear fault rejected:', name, flush=True)
            else:
                print(result.stdout.decode(), end='', flush=True)
                if result.returncode:
                    print(result.stderr.decode(), end='', flush=True)
                result.check_returncode()
                measured = re.search(
                    rb'masked clear: (\d+) workloads, (\d+) exact channel/depth/stencil '
                    rb'comparisons;[^\n]*classic_PSOs=(\d+); validation_errors=(\d+)',
                    result.stdout,
                )
                assert measured, result.stdout
                workloads, comparisons, pipelines, errors = map(int, measured.groups())
                assert (workloads, comparisons, pipelines, errors) == (768, 1548288, 336, 0)

            results.append({'name': name, 'returncode': result.returncode})
        (folder / 'results.json').write_text(json.dumps({
            'checkout': str(repo), 'shader_object_metadata': objects,
            'optional_clear_objects_present_in_source': clear_objects,
            'fixture_clear_objects_allocated': False,
            'coverage': 'Classic fallback numeric oracle; object bindings modeled, clear objects intentionally absent.',
            'workloads': None if args.compile_only else workloads,
            'exact_comparisons': None if args.compile_only else comparisons,
            'classic_graphics_pipeline_creations': None if args.compile_only else pipelines,
            'execution_requested': not args.compile_only,
            'expected_classic_baseline': [768,1548288,336,0],
            'validation_requested': 'VK_CLEAR_NO_VALIDATION' not in os.environ,
            'native_shader_objects_executed': False, 'runs': results,
        }, indent=2) + '\n')


if __name__ == '__main__':
    main()
