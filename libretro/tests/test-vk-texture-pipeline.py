#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Actual dirty/key/select prefix and descriptor source, asset-free CPU only."""
from pathlib import Path
import re, subprocess, sys, tempfile
root = Path(sys.argv[1]).resolve()
cc = sys.argv[2] if len(sys.argv) > 2 else 'cc'
d = (root/'hw/xbox/nv2a/pgraph/vk/draw.c').read_text()
s = (root/'hw/xbox/nv2a/pgraph/vk/shaders.c').read_text()
h = (root/'hw/xbox/nv2a/pgraph/vk/renderer.h').read_text()
def fn(src, name):
    m = re.search(r'^.*\b'+name+r'\([^;]*?\)\s*\{', src, re.M)
    assert m, name
    end = src.index('{', m.start())+1
    level = 1
    while level:
        level += (src[end] == '{')-(src[end] == '}')
        end += 1
    return src[m.start():end]
types = '\n'.join(re.search(r'typedef struct '+n+r' \{.*?\} '+n+r';', h, re.S)[0] for n in ('RenderPassState', 'PipelineKey'))
regs = re.search(r'^static const unsigned pipeline_registers\[\] = \{.*?^\};', d, re.M|re.S)[0]
check = fn(d, 'check_pipeline_dirty')
key = fn(d, 'init_pipeline_key')
prefix = fn(d, 'create_pipeline').split('    PipelineKey key;')[0]+'    key_paths++;\n}\n'
parts = '\n'.join([fn(d, 'check_render_pass_dirty'), check, key, prefix, fn(s, 'vk_try_pending_binding')])
code = Path(__file__).with_suffix('.c').read_text().replace('/* TYPES */', types).replace('/* REGISTERS */', regs).replace('/* FUNCTIONS */', parts)
# Publication marks changes even when cache storage addresses are recycled.
for name in ('vk_try_pending_binding', 'pgraph_vk_use_ready_shader_binding'):
    assert 'r->shader_bindings_changed = true;' in fn(s, name), name
bind = fn(s, 'pgraph_vk_bind_shaders')
assert bind.count('r->shader_bindings_changed = true;') >= 2
assert 'memcmp(&r->shader_binding->state, &found->state,' in bind
pre = fn(d, 'begin_pre_draw')
assert pre.index('create_pipeline(pg)') < pre.index('pgraph_vk_update_descriptor_sets(pg)')
assert pre.count('pgraph_vk_ensure_command_buffer(pg)') == 2
assert 'pgraph_vk_reclaim_command_buffer(pg, true)' in pre
with tempfile.TemporaryDirectory(prefix='vk-texture-pipeline-') as tmp:
    p = Path(tmp)
    (p/'qemu').mkdir()
    (p/'qemu/osdep.h').write_text('#include <stdint.h>\n#include <stdbool.h>\n#include <stddef.h>\n')
    (p/'qemu/mstring.h').write_text('typedef struct MString MString;\n')
    src, exe = p/'test.c', p/'test'
    command = [cc, '-O2', '-std=gnu11', '-Wall', '-Wextra', '-Werror', '-Wno-sign-compare', '-Wno-unused-parameter', '-fsanitize=address,undefined', '-fno-sanitize-recover=all', '-I'+str(p), '-I'+str(root), '-I'+str(root/'include'), '-I'+str(root/'libretro-common/include'), '-I'+str(root/'deps/vulkan-headers'), str(src), '-o', str(exe)]
    def run(text, negative=False):
        src.write_text(text)
        subprocess.run(command, check=True)
        done = subprocess.run([str(exe)], capture_output=True, timeout=30)
        if negative:
            assert done.returncode and b'Assertion' in done.stderr, done.stderr.decode(errors='replace')
        else:
            assert not done.returncode, done.stderr.decode(errors='replace')
            print(done.stdout.decode(), end='')
    run(code)
    for label, before, after in [
        ('old-texture-only-rekey', 'r->shader_bindings_changed || check_render_pass_dirty(pg)', 'r->shader_bindings_changed || r->texture_bindings_changed || check_render_pass_dirty(pg)'),
        ('lost-shader-recycle', 'r->shader_bindings_changed || check_render_pass_dirty(pg)', 'check_render_pass_dirty(pg)'),
        ('lost-renderpass', 'check_render_pass_dirty(pg))', '(check_render_pass_dirty(pg) && false))'),
        ('lost-ahead', '!pipeline_dirty && !r->ahead_valid', '!pipeline_dirty'),
        ('skip-fresh-textures', '    pgraph_vk_bind_textures(d);', '    (void)d; (void)pgraph_vk_bind_textures;'),
        ('sticky-pipeline-change', '            r->pipeline_binding_changed = false;', '            r->pipeline_binding_changed = true;'),
        ('lost-hit-adoption', '            r->sibling_retry = false;', '            r->sibling_retry = true;'),
        ('lost-recency', 'if (QTAILQ_FIRST(&r->pipeline_cache.global) != bound ||', 'if (false && (QTAILQ_FIRST(&r->pipeline_cache.global) != bound ||'),
        ('lost-prepared-identity', 'pgraph_vk_ready_vertex_identity(\n        r->shader_binding->vsh.module_info)', '(pgraph_vk_ready_vertex_identity(r->shader_binding->vsh.module_info) * 0)')]:
        assert before in code, label
        mutant = code.replace(before, after, 1)
        if label == 'lost-recency':
            mutant = mutant.replace('QTAILQ_FIRST(&r->pipeline_cache.bins[bin]) != bound) {', 'QTAILQ_FIRST(&r->pipeline_cache.bins[bin]) != bound)) {', 1)
        run(mutant, True)
        print('Required negative rejected:', label)
    # Execute the entire actual command consumer, not a modeled bind decision.
    consume = '\n'.join(fn(d, n) for n in ('begin_draw', 'end_draw', 'pipeline_cache_entry_post_evict'))
    transport = Path(__file__).with_name('test-vk-texture-pipeline-bind.c').read_text().replace('/* PRODUCTION */', consume)
    command = [cc, '-O2', '-std=gnu11', '-Wall', '-Wextra', '-Werror', '-Wno-sign-compare', '-fsanitize=address,undefined', '-fno-sanitize-recover=all', '-I'+str(root), '-I'+str(root/'deps/vulkan-headers'), str(src), '-o', str(exe)]
    run(transport)
    for label, before, after in [
        ('lost-new-pass-look', 'must_bind_pipeline = true;', 'must_bind_pipeline = false;'),
        ('lost-reselection', 'bool must_bind_pipeline = r->pipeline_binding_changed;', 'bool must_bind_pipeline = false;'),
        ('same-pipeline-again', 'if (!known || r->dyn_last.pipeline != pipeline)', 'if (true)'),
        ('new-recording-has-pipeline', 'if (!known || r->dyn_last.pipeline != pipeline)', 'if (r->dyn_last.pipeline != pipeline)'),
        ('new-recording-has-viewport', 'if (!known || r->dyn_last.viewport.width', 'if (r->dyn_last.viewport.width'),
        ('new-recording-has-scissor', 'if (!known ||\n            memcmp(', 'if (memcmp('),
        ('width-kept-past-another-pipeline', 'if (!known || !r->pipeline_binding->has_dynamic_line_width)', 'if (!known)'),
        ('use-not-noted', 'r->pipeline_binding->draw_time = pg->draw_time;', '')]:
        assert before in transport
        run(transport.replace(before, after), True)
        print('Required negative rejected:', label)
    # Execute the complete descriptor updater with established Vulkan stubs.
    fixture = Path(__file__).with_name('test-vk-geometry-descriptors.c').read_text()
    needle = '  upload(&pg,optional?7:3);assert(r.descriptor_set_index==1&&r.copies[0]==1&&r.copies[1]==1&&r.copies[2]==optional);'
    assert needle in fixture
    extra = needle + '\n  { unsigned before=writes,copies0=r.copies[0],copies1=r.copies[1];r.uniforms_changed=0;r.shader_bindings_changed=false;r.texture_bindings_changed=true;textures[1].image_view=(VkImageView)(uintptr_t)55;pgraph_vk_update_descriptor_sets(&pg);assert(writes==before+1&&r.copies[0]==copies0&&r.copies[1]==copies1);r.texture_bindings_changed=false; }\n'
    fixture = fixture.replace(needle, extra)
    funcs = '\n'.join(fn(s, n) for n in ['create_descriptor_pool', 'create_descriptor_set_layout', 'uniform_snapshot_valid', 'descriptor_set_key', 'descriptor_set_hash', 'descriptor_set_find', 'pgraph_vk_update_descriptor_sets'])+'\n'+'\n'.join(fn(d, n) for n in ['bind_descriptor_sets', 'sync_staging_buffers'])
    text = fixture.replace('/* PRODUCTION */', funcs).replace('/* DESCRIPTOR KEY */', re.search(r'typedef struct DescriptorSetKey \{.*?\} DescriptorSetKey;',(root/'hw/xbox/nv2a/pgraph/vk/renderer.h').read_text(),re.S)[0])
    command = [cc, '-O2', '-std=gnu11', '-Wall', '-Wextra', '-Werror', '-Wno-sign-compare', '-fsanitize=address,undefined', '-fno-sanitize-recover=all', '-I'+str(root), '-I'+str(root/'deps/vulkan-headers'), str(src), '-o', str(exe)]
    run(text)
    mutated = text.replace('bool need_descriptor_write = r->texture_bindings_changed ||', 'bool need_descriptor_write = false ||', 1)
    assert mutated != text
    src.write_text(mutated)
    subprocess.run(command, check=True)
    done = subprocess.run([str(exe)], capture_output=True, timeout=30)
    assert done.returncode and b'FAIL GS transport' in done.stderr
    print('Required negative rejected: lost texture descriptor rewrite')
