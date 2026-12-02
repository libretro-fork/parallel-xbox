# SPDX-License-Identifier: GPL-2.0-or-later
"""Run actual prepared utility objects with the shared classic image oracle.

Utility owners, binding, dynamic scope and retirement execute production code.
The ordinary draw caller is modeled explicitly; this is not gameplay qualification.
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
        r'^(?:static )?(?:void|bool|VkRenderPass|ShaderModuleInfo \*)\s*' +
        name + r'\([^;{]*\)\s*\{', source, re.M)
    assert match, name
    end = source.index('{', match.start()) + 1
    depth = 1
    while depth:
        depth += (source[end] == '{') - (source[end] == '}')
        end += 1
    return source[match.start():end]


def replace(source, old, new):
    assert source.count(old) == 1, (old[:90], source.count(old))
    return source.replace(old, new, 1)


def build(repo):
    draw = (repo / 'hw/xbox/nv2a/pgraph/vk/draw.c').read_text()
    objects = (repo / 'hw/xbox/nv2a/pgraph/vk/shader-object.inc').read_text()
    owners = (repo / 'hw/xbox/nv2a/pgraph/vk/glsl.c').read_text()
    classic = Path(__file__).with_name('test-vulkan-masked-clear.c').read_text()
    support = Path(__file__).with_suffix('.h').read_text()
    types, methods = support.split('/* METHODS */')
    classic = replace(classic, '#undef assert', types + '\n#undef assert')
    classic = replace(classic, 'VkShaderModule quad_vert_module, solid_frag_module;',
                      'VkShaderModule quad_vert_module, solid_frag_module;\n'
                      'uint64_t next_shader_module_identity;\n'
                      'uint32_t submit_count, settled_submit;\n'
                      'bool shader_bindings_changed;\n'
                      'struct { bool valid; } vi_last;\n'
                      'ShaderBinding *shader_binding;')
    classic = replace(classic, 'bool draw, bound, rendering, enabled, clear_ready;',
                      'bool draw, bound, rendering, enabled, clear_ready;\n'
                      'VkPhysicalDeviceFeatures features;\n'
                      'unsigned live_objects;\n'
                      'ShaderModuleInfo *clear_vertex, *clear_fragment, *gpu_owners;')
    classic = replace(classic, 'unsigned scale, draw_time;',
                      'unsigned scale, draw_time;\n'
                      'bool fixture_after; float line_width, surface_scale_factor;\n'
                      'struct {unsigned clip_x, clip_y, clip_width, clip_height;} surface_shape;')
    start = classic.index('static void begin_draw(')
    end = classic.index('static void init_render_pass_state(', start)
    classic = classic[:start] + methods + classic[end:]
    classic = replace(classic,
                      '        assert(!r->shader_objects.rendering);\n'
                      '        vkCmdEndRenderPass(r->command_buffer);',
                      '        if (r->shader_objects.rendering) {\n'
                      '            vkCmdEndRendering(r->command_buffer);\n'
                      '            r->shader_objects.rendering = false;\n'
                      '        } else vkCmdEndRenderPass(r->command_buffer);')
    start = classic.index('#if VK_CLEAR_PREPARED_UTILITY')
    end = classic.index('/* PRODUCTION */', start)
    classic = classic[:start] + classic[end:]
    code = [function(owners, name) for name in (
        'pgraph_vk_ref_shader_module', 'pgraph_vk_unref_shader_module',
        'pgraph_vk_destroy_shader_module', 'pgraph_vk_shader_object_use',
        'pgraph_vk_shader_objects_retire')]
    code += [function(draw, name) for name in (
        'create_clear_object', 'init_clear_shaders', 'finalize_clear_shaders')]
    code += [function(objects, name) for name in (
        'shader_objects_unbind', 'shader_objects_begin_rendering',
        'shader_objects_bind_clear', 'shader_objects_bind_draw')]
    code += [function(draw, name) for name in (
        'create_render_pass', 'create_frame_buffer', 'begin_render_pass',
        'create_clear_pipeline', 'clear_needs_color_draw', 'begin_pre_draw',
        'pgraph_vk_clear_surface')]
    classic = replace(classic, '/* PRODUCTION */', '\n'.join(code))
    classic = replace(classic, 'VK_API_VERSION_1_1', 'VK_API_VERSION_1_3')
    classic = replace(classic, '    VK_CHECK(vkCreateDevice(gpu, &di, NULL, &device));',
                      """
    VkPhysicalDeviceShaderObjectFeaturesEXT so = {
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_OBJECT_FEATURES_EXT };
    VkPhysicalDeviceDynamicRenderingFeatures dr = {
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DYNAMIC_RENDERING_FEATURES,
        .pNext = &so };
    VkPhysicalDeviceFeatures2 features = {
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, .pNext = &dr };
    vkGetPhysicalDeviceFeatures2(gpu, &features);
    assert(so.shaderObject && dr.dynamicRendering);
    const char *device_extension = VK_EXT_SHADER_OBJECT_EXTENSION_NAME;
    di.pNext = &dr;
    di.pEnabledFeatures = &features.features;
    di.enabledExtensionCount = 1;
    di.ppEnabledExtensionNames = &device_extension;
    VK_CHECK(vkCreateDevice(gpu, &di, NULL, &device));
    load_dispatch(device);
""")
    start = classic.index('            SpvStaticModule modules[]')
    end = classic.index('            VkBuffer buffer;', start)
    classic = classic[:start] + """
            r.shader_objects.enabled = true;
            r.shader_objects.features = features.features;
            for (unsigned failure = 1; failure <= 2; failure++) {
                fail_native = failure;
                native_attempts = 0;
                init_clear_shaders(&d.pgraph);
                assert(!r.shader_objects.clear_ready && !r.shader_objects.live_objects);
                finalize_clear_shaders(&d.pgraph);
            }
            fail_native = 0;
            native_attempts = 0;
            init_clear_shaders(&d.pgraph);
            assert(r.shader_objects.clear_ready && r.shader_objects.live_objects == 2);
            ShaderModuleInfo *ordinary_vertex = create_clear_object(
                &r, VK_SHADER_STAGE_VERTEX_BIT, pgraph_spv_fullscreen_vertex());
            ShaderModuleInfo *ordinary_fragment = create_clear_object(
                &r, VK_SHADER_STAGE_FRAGMENT_BIT, pgraph_spv_solid_fragment());
            assert(ordinary_vertex && ordinary_fragment);
            ShaderBinding ordinary = {.shader_object_route = true};
            ordinary.vsh.module_info = ordinary_vertex;
            ordinary.psh.module_info = ordinary_fragment;
            r.shader_binding = &ordinary;
            unsigned startup_creations = native_creations;
""" + classic[end:]
    start = classic.index('                        /* Exercise begin_render_pass')
    end = classic.index('                        barrier(\n                            cmd, depth, ds,', start)
    classic = classic[:start] + """
                        r.shader_objects.bound = false; r.dyn_last.valid = false;
                        fixture_ordinary(&d.pgraph, false);
                        unsigned before = pipeline_creations;
                        pgraph_vk_clear_surface(&d, parameter);
                        assert(!r.in_render_pass && !r.shader_objects.rendering);
                        pgraph_vk_clear_surface(&d, parameter);
                        assert(pipeline_creations == before);
                        assert(native_creations == startup_creations);
                        fixture_ordinary(&d.pgraph, true);
                        pgraph_vk_shader_objects_retire(&r);
                        assert(r.shader_objects.clear_vertex->object_gpu_ref == (mask > 0 && mask < 15));
                        assert(r.shader_objects.clear_fragment->object_gpu_ref == (mask > 0 && mask < 15));
                        if (mask == 15 && flags == 3 && rectangle == 1)
                            fixture_release_inflight_clear(&d.pgraph);
""" + classic[end:]
    classic = replace(classic, 'VkClearColorValue original = { { 0, 1, 1, 0 } };',
                      'VkClearColorValue original = { { 0, 0, 0, 0 } };')
    classic = replace(classic, '                                    assert(pixel[channel] == expected);',
                      """
                                    if (gx == 0 && gy == 0) expected = 255;
                                    assert(pixel[channel] == expected);""")
    classic = replace(classic, '                        uint8_t *mapped;', """
                        r.submit_count++;
                        r.settled_submit = r.submit_count;
                        pgraph_vk_shader_objects_retire(&r);
                        assert(!r.shader_objects.gpu_owners);
                        uint8_t *mapped;""")
    classic = replace(classic, '            assert(r.pipeline_cache.n == 56);',
                      '            assert(r.pipeline_cache.n == 0);')
    classic = replace(classic, '            vkDestroyShaderModule(device, r.quad_vert_module, NULL);\n'
                      '            vkDestroyShaderModule(device, r.solid_frag_module, NULL);',
                      '            finalize_clear_shaders(&d.pgraph);\n'
                      '            pgraph_vk_unref_shader_module(&r, ordinary_vertex);\n'
                      '            pgraph_vk_unref_shader_module(&r, ordinary_fragment);\n'
                      '            assert(!r.shader_objects.live_objects);')
    classic = replace(classic, '    assert(pipeline_creations == 336);',
                      '    assert(pipeline_creations == 0);')
    classic = classic.replace('exact pipeline reuse and modeled SO unbind',
                              'native ordinary/clear/ordinary and intrusive retirement')
    classic = classic.replace('VkRenderPass render_pass;', 'VkRenderPass render_pass, fixture_render_pass;')
    classic = replace(classic, '    return r->render_pass;', '    return r->fixture_render_pass;')
    classic = replace(classic, '            r.render_pass = create_render_pass(&r, &state);',
                      '            r.render_pass = r.fixture_render_pass = create_render_pass(&r, &state);')
    classic = replace(classic, '            vkDestroyRenderPass(device, r.render_pass, NULL);',
                      '            vkDestroyRenderPass(device, r.fixture_render_pass, NULL);')
    return '#define VK_CLEAR_SHADER_OBJECT_ROUTE 1\n' + classic


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('checkout', type=Path)
    parser.add_argument('cc', nargs='?', default='gcc')
    parser.add_argument('--keep', type=Path)
    args = parser.parse_args()
    repo = args.checkout.resolve()
    code = build(repo)
    if args.keep:
        args.keep.mkdir(parents=True, exist_ok=False)
    context = nullcontext(str(args.keep.resolve())) if args.keep else tempfile.TemporaryDirectory()
    with context as temporary:
        folder = Path(temporary)
        faults = [
            ('write mask widened',
             'vkCmdSetColorWriteMaskEXT(cmd, 0, 1, &write_mask);',
             'write_mask = 15; vkCmdSetColorWriteMaskEXT(cmd, 0, 1, &write_mask);',
             b'pixel[channel]==expected'),
            ('wrong clear color', 'c[0] = 1;', 'c[0] = 0;',
             b'pixel[channel]==expected'),
            ('lost ready selection', 'if (!r->shader_objects.draw) create_clear_pipeline(pg);',
             'create_clear_pipeline(pg);', b'pipeline_creations==before'),
            ('lost GPU owner retention',
             'module->object_retire_after = r->submit_count + 1;',
             'module->object_retire_after = r->submit_count;',
             b'r.shader_objects.clear_vertex->object_gpu_ref=='),
            ('lost complete clear stage binding',
             'vkCmdBindShadersEXT(r->command_buffer, n, stages, objects);',
             '(void)stages; (void)objects; (void)n;',
             b'last_bound_vertex==r->shader_objects.clear_vertex->shader_object'),
            ('failed startup published ready', 'if (!vsh || !psh) {',
             'if (!vsh || !psh) { r->shader_objects.clear_ready = true;',
             b'!r.shader_objects.clear_ready&&!r.shader_objects.live_objects'),
        ]
        runs = []
        for name, old, new, marker in [('production', '', '', b''), *faults]:
            source = code
            if old:
                if name == 'lost complete clear stage binding':
                    # Target the imported clear binder, independently of unbind
                    # and the ordinary binder's identical dispatch call.
                    start = source.index('static void shader_objects_bind_clear(PGRAPHState *pg)\n{')
                    end = source.index('static void shader_objects_bind_draw(PGRAPHState *pg)\n{', start)
                    source = source[:start] + replace(source[start:end], old, new) + source[end:]
                else:
                    source = replace(source, old, new)
            stem = name.replace(' ', '-')
            c = folder / (stem + '.c')
            binary = folder / (stem + ('.exe' if os.name == 'nt' else ''))
            c.write_text(source)
            cmd = [args.cc, '-O2', '-std=gnu11', '-Wall', '-Wextra', '-Werror',
                   '-Wno-unused-parameter', '-Wno-unused-function', '-Wno-unused-variable',
                   '-Wno-sign-compare', '-Wno-type-limits',
                   '-I' + str(repo), '-I' + str(repo/'deps/vulkan-headers'),
                   '-I' + str(repo/'deps/spirv-headers/include'), str(c),
                   str(repo/'hw/xbox/nv2a/pgraph/spv/clear.c'), '-o', str(binary)]
            cmd += ['-LC:/Windows/System32', '-l:vulkan-1.dll', '-static'] if os.name == 'nt' else ['-lvulkan']
            subprocess.run(cmd, check=True)
            try:
                result = subprocess.run([str(binary)], capture_output=True, timeout=180)
            except subprocess.TimeoutExpired as error:
                (folder/(stem + '.stdout')).write_bytes(error.stdout or b'')
                (folder/(stem + '.stderr')).write_bytes(error.stderr or b'')
                (folder/(stem + '.timeout')).write_text('Unqualified: native fixture timed out\n')
                raise
            (folder/(stem + '.stdout')).write_bytes(result.stdout)
            (folder/(stem + '.stderr')).write_bytes(result.stderr)
            if old:
                compact = re.sub(rb'\s+', b'', result.stderr)
                assert (result.returncode == 1 and b'FAIL masked-clear' in result.stderr
                        and marker in compact), (name, result.returncode, result.stderr)
                print('Required prepared-clear fault rejected:', name, flush=True)
            else:
                print(result.stdout.decode(), end='', flush=True)
                print(result.stderr.decode(), end='', flush=True)
                result.check_returncode()
                assert b'classic_PSOs=0; validation_errors=0' in result.stdout
            runs.append({'name': name, 'returncode': result.returncode})
        (folder/'results.json').write_text(json.dumps({
            'checkout': str(repo), 'native_shader_objects_executed': True,
            'workloads': 768, 'exact_comparisons': 1548288,
            'classic_graphics_pipeline_creations': 0,
            'validation_requested': 'VK_CLEAR_NO_VALIDATION' not in os.environ,
            'runs': runs,
        }, indent=2)+'\n')


if __name__ == '__main__':
    main()
