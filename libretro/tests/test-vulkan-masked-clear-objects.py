#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Actual production SO masked clears versus the768-case classic/scalar oracle.

Core and synchronization validation are mandatory. --compile-only never opens a
Vulkan device. Unsupported shader-object hardware is explicitly unqualified.
"""
import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import shlex
import subprocess
import tempfile


def function(source, name):
    match = re.search(r'^(?:static )?(?:void|bool|VkRenderPass) ' + name +
                      r'\([^;{]*\)\s*\{', source, re.M)
    assert match, name
    end = source.index('{', match.start()) + 1
    depth = 1
    while depth:
        depth += (source[end] == '{') - (source[end] == '}')
        end += 1
    return source[match.start():end]


FEATURES = r'''
    VkPhysicalDeviceVertexInputDynamicStateFeaturesEXT input = {
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VERTEX_INPUT_DYNAMIC_STATE_FEATURES_EXT };
    VkPhysicalDeviceExtendedDynamicState3FeaturesEXT dynamic3 = {
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_EXTENDED_DYNAMIC_STATE_3_FEATURES_EXT,
        .pNext = &input };
    VkPhysicalDeviceExtendedDynamicState2FeaturesEXT dynamic2 = {
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_EXTENDED_DYNAMIC_STATE_2_FEATURES_EXT,
        .pNext = &dynamic3 };
    VkPhysicalDeviceExtendedDynamicStateFeaturesEXT dynamic1 = {
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_EXTENDED_DYNAMIC_STATE_FEATURES_EXT,
        .pNext = &dynamic2 };
    VkPhysicalDeviceShaderObjectFeaturesEXT objects = {
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_OBJECT_FEATURES_EXT,
        .pNext = &dynamic1 };
    VkPhysicalDeviceVulkan13Features vulkan13 = {
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES,
        .pNext = &objects };
    VkPhysicalDeviceFeatures2 available = {
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, .pNext = &vulkan13 };
    vkGetPhysicalDeviceFeatures2(gpu, &available);
    if (!objects.shaderObject || !vulkan13.dynamicRendering ||
        !dynamic1.extendedDynamicState || !dynamic2.extendedDynamicState2 ||
        !input.vertexInputDynamicState ||
        !dynamic3.extendedDynamicState3PolygonMode ||
        !dynamic3.extendedDynamicState3RasterizationSamples ||
        !dynamic3.extendedDynamicState3SampleMask ||
        !dynamic3.extendedDynamicState3AlphaToCoverageEnable ||
        !dynamic3.extendedDynamicState3ColorBlendEnable ||
        !dynamic3.extendedDynamicState3ColorBlendEquation ||
        !dynamic3.extendedDynamicState3ColorWriteMask) {
        fprintf(stderr, "UNQUALIFIED: required shader-object/dynamic-state features unavailable\n");
        return 77;
    }
    VkPhysicalDeviceFeatures enabled_features = {
        .geometryShader = available.features.geometryShader,
        .tessellationShader = available.features.tessellationShader,
        .depthBounds = available.features.depthBounds,
        .depthClamp = available.features.depthClamp && dynamic3.extendedDynamicState3DepthClampEnable,
        .alphaToOne = available.features.alphaToOne && dynamic3.extendedDynamicState3AlphaToOneEnable,
        .logicOp = available.features.logicOp && dynamic2.extendedDynamicState2LogicOp &&
                   dynamic3.extendedDynamicState3LogicOpEnable,
    };
    input.vertexInputDynamicState = VK_TRUE;
    dynamic3 = (VkPhysicalDeviceExtendedDynamicState3FeaturesEXT) {
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_EXTENDED_DYNAMIC_STATE_3_FEATURES_EXT,
        .pNext = &input,
        .extendedDynamicState3PolygonMode = VK_TRUE,
        .extendedDynamicState3RasterizationSamples = VK_TRUE,
        .extendedDynamicState3SampleMask = VK_TRUE,
        .extendedDynamicState3AlphaToCoverageEnable = VK_TRUE,
        .extendedDynamicState3ColorBlendEnable = VK_TRUE,
        .extendedDynamicState3ColorBlendEquation = VK_TRUE,
        .extendedDynamicState3ColorWriteMask = VK_TRUE,
        .extendedDynamicState3DepthClampEnable = enabled_features.depthClamp,
        .extendedDynamicState3AlphaToOneEnable = enabled_features.alphaToOne,
        .extendedDynamicState3LogicOpEnable = enabled_features.logicOp,
    };
    dynamic2 = (VkPhysicalDeviceExtendedDynamicState2FeaturesEXT) {
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_EXTENDED_DYNAMIC_STATE_2_FEATURES_EXT,
        .pNext = &dynamic3, .extendedDynamicState2 = VK_TRUE,
        .extendedDynamicState2LogicOp = enabled_features.logicOp };
    vulkan13 = (VkPhysicalDeviceVulkan13Features) {
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES,
        .pNext = &objects, .dynamicRendering = VK_TRUE };
    const char *device_extensions[] = {
        VK_EXT_SHADER_OBJECT_EXTENSION_NAME,
        VK_EXT_VERTEX_INPUT_DYNAMIC_STATE_EXTENSION_NAME,
        VK_EXT_EXTENDED_DYNAMIC_STATE_EXTENSION_NAME,
        VK_EXT_EXTENDED_DYNAMIC_STATE_2_EXTENSION_NAME,
        VK_EXT_EXTENDED_DYNAMIC_STATE_3_EXTENSION_NAME,
    };
    VkDeviceCreateInfo di = { .sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO,
        .pNext = &vulkan13, .pEnabledFeatures = &enabled_features,
        .queueCreateInfoCount = 1, .pQueueCreateInfos = &qi,
        .enabledExtensionCount = ARRAY_SIZE(device_extensions),
        .ppEnabledExtensionNames = device_extensions };
    VK_CHECK(vkCreateDevice(gpu, &di, NULL, &device));
    /* DEVICE_FUNCTION_LOAD */
'''


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('checkout', type=Path)
    parser.add_argument('cc', nargs='?', default='gcc')
    parser.add_argument('--keep', type=Path, required=True)
    parser.add_argument('--compile-only', action='store_true')
    parser.add_argument('--d24', action='store_true')
    parser.add_argument('--faults', action='store_true')
    args = parser.parse_args()
    repo = args.checkout.resolve()
    source = (repo / 'hw/xbox/nv2a/pgraph/vk/draw.c').read_text()
    objects = (repo / 'hw/xbox/nv2a/pgraph/vk/shader-object.inc').read_text()
    clear = (repo / 'hw/xbox/nv2a/pgraph/vk/clear-shader-object.inc').read_text()
    parts = [clear]
    parts += [function(objects, name) for name in (
        'shader_objects_unbind', 'shader_objects_begin_rendering')]
    parts += [function(source, name) for name in (
        'create_render_pass', 'create_frame_buffer', 'begin_render_pass',
        'end_render_pass', 'create_clear_pipeline', 'clear_needs_color_draw',
        'begin_pre_draw', 'begin_draw', 'end_draw', 'pgraph_vk_clear_surface')]
    production = '\n'.join(parts)
    names = sorted(set(re.findall(r'\b(vk\w+EXT)\(', production)))
    declarations = []
    loads = []
    for name in names:
        declarations.append('static PFN_' + name + ' loaded_' + name + ';')
        if name not in ('vkCreateShadersEXT', 'vkDestroyShaderEXT'):
            declarations.append('#define ' + name + ' loaded_' + name)
        loads.append(f'loaded_{name} = (PFN_{name})vkGetDeviceProcAddr(device, "{name}");')
        loads.append(f'assert(loaded_{name});')
    fixture = Path(__file__).with_suffix('.c').read_text()
    code = fixture.replace('/* PRODUCTION */', production)
    code = code.replace('/* DEVICE_FUNCTION_DECLARATIONS */', '\n'.join(declarations))
    code = code.replace('/* DEVICE_FEATURES_AND_CREATE */', FEATURES)
    code = code.replace('/* DEVICE_FUNCTION_LOAD */', '\n'.join(loads))
    args.keep.mkdir(parents=True, exist_ok=True)
    c_source = args.keep / 'production.c'
    binary = args.keep / ('production.exe' if os.name == 'nt' else 'production')
    c_source.write_text(code)
    command = shlex.split(args.cc) + [
        '-O2', '-std=gnu11', '-Wall', '-Wextra', '-Werror',
        '-Wno-unused-parameter', '-Wno-sign-compare', '-Wno-type-limits',
        '-I' + str(repo), '-I' + str(repo / 'deps/vulkan-headers'),
        '-I' + str(repo / 'deps/spirv-headers/include'), str(c_source),
        str(repo / 'hw/xbox/nv2a/pgraph/spv/clear.c'), '-o', str(binary),
    ]
    command += (['-LC:/Windows/System32', '-l:vulkan-1.dll', '-static']
                if os.name == 'nt' else ['-lvulkan'])
    subprocess.run(command, check=True)
    if args.compile_only:
        print('PASS compile-only; no Vulkan device opened')
        return
    env = os.environ.copy()
    if args.d24:
        env["VK_CLEAR_D24"] = "1"
    else:
        env.pop("VK_CLEAR_D24", None)
    result = subprocess.run([str(binary)], capture_output=True, timeout=180, env=env)
    (args.keep / 'production.stdout').write_bytes(result.stdout)
    (args.keep / 'production.stderr').write_bytes(result.stderr)
    print(result.stdout.decode(), end='')
    if result.returncode:
        print(result.stderr.decode(), end='')
    assert result.returncode != 77, 'UNQUALIFIED: required features unavailable'
    result.check_returncode()
    assert b'validation=1' in result.stdout
    match = re.search(rb'masked clear objects: (\d+) workloads, (\d+) exact '
                      rb'channel/depth/stencil comparisons;[^\n]*classic_PSOs=(\d+); '
                      rb'validation_errors=(\d+)', result.stdout)
    assert match and tuple(map(int, match.groups())) == (1536, 3096576, 336, 0)
    (args.keep / 'results.json').write_text(json.dumps({
        'depth_format': 'D24S8' if args.d24 else 'D32S8',
        'reference_workloads': 768, 'shader_object_workloads': 768,
        'exact_channel_depth_stencil_comparisons': 3096576,
        'raw_reference_bytes': 2322432,
        'defined_reference_bytes': 2064384 if args.d24 else 2322432,
        'D24_unused_X8_padding_canonicalized': args.d24, 'classic_PSOs': 336,
        'shader_object_clear_PSOs': 0, 'startup_objects': 2,
        'core_and_sync_validation': True, 'validation_errors': 0,
        'actual_production_scope_binder_begin_end_clear_commands': True,
        'production_extracted_sha256': hashlib.sha256(production.encode()).hexdigest(),
        'source_sha256': {str(path): hashlib.sha256((repo / path).read_bytes()).hexdigest()
                          for path in (
                              'hw/xbox/nv2a/pgraph/vk/draw.c',
                              'hw/xbox/nv2a/pgraph/vk/shader-object.inc',
                              'hw/xbox/nv2a/pgraph/vk/clear-shader-object.inc',
                              'hw/xbox/nv2a/pgraph/spv/clear.c')},
        'same_recording_cached_classic_PSO_bind_then_SO': True,
        'classic_binds': 2016, 'additional_PSO_creations_on_SO_route': 0,
        'limits': 'Standalone numerical/validation fixture; no retail latency qualification',
    }, indent=2) + '\n')
    if args.faults:
        faults = [
            ('write-mask-widened',
             'vkCmdSetColorWriteMaskEXT(cmd, 0, 1, &mask);',
             'mask |= 15; vkCmdSetColorWriteMaskEXT(cmd, 0, 1, &mask);'),
            ('destination-blend-added',
             '.dstColorBlendFactor = VK_BLEND_FACTOR_ZERO,',
             '.dstColorBlendFactor = VK_BLEND_FACTOR_ONE,'),
            ('depth-test-never',
             'vkCmdSetDepthCompareOpEXT(cmd, VK_COMPARE_OP_ALWAYS);',
             'vkCmdSetDepthCompareOpEXT(cmd, VK_COMPARE_OP_NEVER);'),
            ('rectangle-not-applied',
             'vkCmdSetScissorWithCountEXT(r->command_buffer, 1, &clear_rect.rect);',
             '(void)clear_rect;'),
            ('viewport-half-width',
             'VkViewport viewport = { .width = width, .height = height,',
             'VkViewport viewport = { .width = width / 2.0f, .height = height,'),
            ('blend-constant-ignored',
             '.srcColorBlendFactor = VK_BLEND_FACTOR_CONSTANT_COLOR,',
             '.srcColorBlendFactor = VK_BLEND_FACTOR_ONE,'),
            ('SO-route-disabled',
             'if (pg->clearing) r->shader_objects.draw = r->shader_objects.clear_draw;',
             'r->shader_objects.clear_draw = false; '
             'if (pg->clearing) r->shader_objects.draw = r->shader_objects.clear_draw;'),
        ]
        runs = []
        for name, old, new in faults:
            assert old in production, (name, 'production mutation target missing')
            # Only production code is mutated; both oracles and the complete
            # workload stay unchanged. These remain legal Vulkan states.
            broken = code.replace(old, new, 1)
            fault_source = args.keep / (name + '.c')
            fault_binary = args.keep / (name + ('.exe' if os.name == 'nt' else ''))
            fault_source.write_text(broken)
            fault_command = [str(fault_source) if part == str(c_source) else
                             str(fault_binary) if part == str(binary) else part
                             for part in command]
            subprocess.run(fault_command, check=True)
            rejected = subprocess.run([str(fault_binary)], capture_output=True,
                                      timeout=120, env=env)
            (args.keep / (name + '.stdout')).write_bytes(rejected.stdout)
            (args.keep / (name + '.stderr')).write_bytes(rejected.stderr)
            assert rejected.returncode and b'FAIL masked-clear' in rejected.stderr, (
                name, rejected.returncode, rejected.stderr)
            assert b'Validation Error' not in rejected.stderr, (
                name, 'API-invalid fault is not a numerical control', rejected.stderr)
            marker = (b'r.shader_objects.clear_draw ==' if name == 'SO-route-disabled' else
                      b'memcmp(reference + reference_position')
            compact = re.sub(rb'\s+', b'', rejected.stderr)
            assert re.sub(rb'\s+', b'', marker) in compact, (name, rejected.stderr)
            runs.append({'name': name, 'rejected': True, 'validation_errors': 0})
            print('Required legal numerical/route fault rejected:', name, flush=True)
        (args.keep / 'faults.json').write_text(json.dumps(runs, indent=2) + '\n')


if __name__ == '__main__':
    main()
