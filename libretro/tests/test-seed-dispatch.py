#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Bound the actual word-only pending hook, ready ownership and caller prefix."""
from pathlib import Path
import os,re,shlex,subprocess,sys,tempfile
root=Path(sys.argv[1]).resolve();cc=sys.argv[2] if len(sys.argv)>2 else 'cc'
fixtures=('test-seed-dispatch.py','test-seed-dispatch.c')
present=[name for name in fixtures if (root/'libretro/tests'/name).is_file()]
files=sorted((root/'hw/xbox/nv2a/pgraph/vk').rglob('*'))
advertised=[p for p in files if p.suffix in('.c','.h','.inc') and
            re.search(r'\bvoid\s+pgraph_vk_service_seed_words\s*\(',p.read_text(encoding='utf-8'))]
if not present and not advertised:
    history=subprocess.run(['git','log','-1','--format=%H','--','libretro/tests/test-seed-dispatch.py'],cwd=root,capture_output=True,text=True,check=True)
    assert not history.stdout.strip(),'previously introduced pending-word coverage removed'
    print('Historical revision: bounded pending-word service not introduced');raise SystemExit(0)
assert len(present)==2 and advertised,'incomplete pending-word implementation/contract'
source=(root/'hw/xbox/nv2a/pgraph/vk/shaders.c').read_text(encoding='utf-8')
for path in advertised:
    if path.name!='shaders.c':source+='\n'+path.read_text(encoding='utf-8')
if '--scope-only' in sys.argv:
    print('Pending-word implementation and fixtures present');raise SystemExit(0)
header=(root/'hw/xbox/nv2a/pgraph/vk/renderer.h').read_text(encoding='utf-8')
glsl=(root/'hw/xbox/nv2a/pgraph/vk/glsl.h').read_text(encoding='utf-8')
renderer=(root/'hw/xbox/nv2a/pgraph/vk/renderer.c').read_text(encoding='utf-8')
def function(text,name):
    match=re.search(r'^(?:static )?(?:inline )?[^\n]*\b'+name+r'\([^;{]*\)\s*\{',text,re.M);assert match,name
    end=text.index('{',match.start())+1;depth=1
    while depth:depth+=(text[end]=='{')-(text[end]=='}');end+=1
    return text[match.start():end]
types='\n'.join([
    re.search(r'typedef struct ShaderModuleCacheKey \{.*?\} ShaderModuleCacheKey;',header,re.S)[0],
    'typedef struct ShaderLayouts ShaderLayouts;',
    re.search(r'typedef struct ShaderSource \{.*?\} ShaderSource;',glsl,re.S)[0],
    re.search(r'typedef struct VkSpecDone \{.*?\} VkSpecDone;',source,re.S)[0],
    'typedef struct PGRAPHVkState {struct {bool enabled;} shader_objects;} PGRAPHVkState;',
    'struct PGRAPHState {PGRAPHVkState *vk_renderer_state;};',
    'typedef struct NV2AState {PGRAPHState pgraph;} NV2AState;',
    'static bool dispatcher_scope; static unsigned phase_probes;',
    '#ifndef MIN\n#define MIN(a,b) ((a)<(b)?(a):(b))\n#endif'])
constants='\n'.join(re.findall(r'^#define VK_SPEC_PENDING_\w+ .*$',source,re.M))
assert re.search(r'^#define VK_SPEC_PENDING_WORDS 12$',constants,re.M)
assert re.search(r'^#define VK_SPEC_PENDING_STATES 4$',constants,re.M)
assert re.search(r'vk_spec_track\[1024\];',source),'production phase tracker size changed'
globals_code=source[source.index('static VkSpecDone vk_spec_ready['):source.index('static void vk_spec_ready_remove_order(')]
names=('vk_spec_find','vk_spec_ready_remove_order','vk_spec_ready_clear','vk_spec_ready_push',
       'vk_spec_ready_take_at','vk_spec_take_ready','vk_spec_finish_word_state','vk_spec_accept_word','vk_spec_drain_words',
       'pgraph_vk_service_seed_words','vk_spec_drain','vk_seed_step')
parts=[function(source,name) for name in names]
find=parts[0]
assert '        if (vk_spec_track[i].phase' in find
parts[0]=find.replace('        if (vk_spec_track[i].phase','        phase_probes++;\n        if (vk_spec_track[i].phase',1)
prefix=function(renderer,'pgraph_vk_process_pending')
prefix=prefix[:prefix.index('    bool scanout =')]
assert 'pgraph_vk_service_seed_words(&d->pgraph);' in prefix,'word service must precede pending work'
prefix=prefix.replace('pgraph_vk_process_pending','pending_prefix',1)+'    (void)r;\n}'
# Native metadata completion is independently exercised by its actual-owner
# suite. Keep that adjacent caller in the prefix, with its boundary mocked.
native_boundary = ('static void pgraph_vk_service_native_fragments(PGRAPHState *pg) {(void)pg;}\n'
                   if 'pgraph_vk_service_native_fragments(' in prefix else '')
functions='\n'.join(parts)+'\n'+native_boundary+prefix
worker=function(source,'vk_spec_compile_state')
start=worker.index('        if (reserved) {\n            retro_spsc_write_end')
publication=worker[start:worker.rindex('\n    }\n}')]
assert 'retro_spsc_write_pair(&vk_spec_out, &fallback,' in publication
fallback='static void publication_fallback(ShaderSource *spv)\n{\n    bool reserved = false;\n    VkSpecDone fallback = {0};\n    fallback.spirv = spv;\n'+publication+'\n}'
functions+='\n'+fallback
base=Path(__file__).with_name('test-seed-completion.c').read_text(encoding='utf-8')
base=base.replace('int main(void)','static void seed_completion_fixture(void)',1)
base=base.replace('static ShaderSource sources[VK_SPEC_RING];','static ShaderSource sources[VK_SPEC_READY + VK_SPEC_RING];')
base=base.replace('vk_spec_track[VK_SPEC_RING]','vk_spec_track[1024]')
base=base.replace('    CHECK(retro_atomic_fetch_sub_int(&source->refs, 1)',
                  '    CHECK(!dispatcher_scope, "no ready owner retired under dispatcher");\n    CHECK(retro_atomic_fetch_sub_int(&source->refs, 1)',1)
base=base.replace('/* TYPES */',types+'\n'+constants).replace('/* GLOBALS */',globals_code)
fixture=Path(__file__).with_suffix('.c').read_text(encoding='utf-8')
start=fixture.index('/* OBSERVERS BEGIN */');end=fixture.index('/* OBSERVERS END */')+len('/* OBSERVERS END */')
observer=fixture[start:end]
fixture=fixture[:start]+fixture[end:]
base=base.replace('#define retro_spsc_read counted_read',observer+'\n#define retro_spsc_read counted_read')
base=base.replace('#undef retro_spsc_read','#undef retro_spsc_read\n#undef retro_spsc_read_begin_pair\n#undef retro_spsc_read_end\n#undef memcpy',1)
fixture=fixture.replace('/* BASE FIXTURE */',base)
hook=function(source,'pgraph_vk_service_seed_words')
room='MIN(VK_SPEC_PENDING_WORDS,\n                           VK_SPEC_READY - vk_spec_ready_n)'
assert room in hook
controls=[
    ('missing-caller',functions.replace(prefix,prefix.replace('pgraph_vk_service_seed_words(&d->pgraph);','(void)d;')),'FIFO progress for one-to-three-stage states'),
    ('record-cap',functions.replace(hook,hook.replace('MIN(VK_SPEC_PENDING_WORDS,','MIN(VK_SPEC_PENDING_WORDS + 1,')),'per-invocation module cap'),
    ('state-cap',functions.replace(hook,hook.replace('unsigned states = VK_SPEC_PENDING_STATES;','unsigned states = VK_SPEC_PENDING_STATES + 1;')),'per-invocation state cap'),
    ('free-slot-budget',functions.replace(hook,hook.replace(room,'VK_SPEC_PENDING_WORDS')),'free ready slot before queue lend'),
    ('native-service',functions.replace(hook,hook.replace('    unsigned states =','    vk_pre_service(pg);\n    unsigned states =')),'no native prewarm in dispatcher'),
    ('lost-adoption',functions.replace(hook,hook.replace('vk_spec_finish_word_state(done);','(void)done;')),'FIFO progress for one-to-three-stage states'),
    ('idle-read',functions.replace(hook,hook.replace('!vk_spec_undrained || ','')),'zero idle queue reads'),
    ('classic-route',functions.replace(hook,hook.replace('!r->shader_objects.enabled || ','')),'classic route stays untouched'),
    ('duplicate-copy',functions.replace(hook,hook.replace('        memcpy(done, first, first_bytes);','        memcpy(done, first, first_bytes);\n        memcpy(done, first, first_bytes);')),'one final record copy'),
    ('late-ready-publication',functions.replace(hook,hook.replace('        vk_spec_ready_n++;\n        retro_spsc_read_end(&vk_spec_out, bytes);','        retro_spsc_read_end(&vk_spec_out, bytes);\n        vk_spec_ready_n++;')),'final slot published before queue release'),
    ('unreleased-short-lend',functions.replace(hook,hook.replace('                retro_spsc_read_end(&vk_spec_out, 0);','                (void)0;')),'no queue lend escapes dispatcher'),
    ('consumed-short-lend',functions.replace(hook,hook.replace('                retro_spsc_read_end(&vk_spec_out, 0);','                retro_spsc_read_end(&vk_spec_out, bytes);')),'only complete queue lends released'),
    ('partial-producer-publication',functions.replace(publication,publication.replace('retro_spsc_write_pair(&vk_spec_out, &fallback,\n                                         sizeof(fallback), NULL, 0)','retro_spsc_write(&vk_spec_out, &fallback, sizeof(fallback))')),'fallback publication is all or zero')]
assert all(body!=functions for _,body,_ in controls),'negative control failed to modify production body'
# MinGW ships the UBSan trap pass, but no ASan/UBSan runtime libraries.
# Linux keeps both sanitizers; an explicit architecture override is retained.
default_sanitizers = ('-fsanitize=undefined -fsanitize-undefined-trap-on-error'
                      if os.name == 'nt' else
                      '-fsanitize=address,undefined -fno-omit-frame-pointer')
flags=shlex.split(os.environ.get('SEED_DISPATCH_CFLAGS',default_sanitizers))+['-fno-sanitize-recover=all']
runner=shlex.split(os.environ.get('SEED_DISPATCH_RUNNER',''))
with tempfile.TemporaryDirectory(prefix='seed-dispatch-') as folder:
    out=Path(folder);(out/'qemu').mkdir()
    (out/'qemu/osdep.h').write_text('#include <stdint.h>\n#include <stdbool.h>\n#include <stddef.h>\n')
    (out/'qemu/mstring.h').write_text('typedef struct MString MString;\n')
    for name,body,marker in [('production',functions,None)]+controls:
        path=out/(name+'.c');path.write_text(fixture.replace('/* PRODUCTION */',body),encoding='utf-8')
        exe=out/(name+('.exe' if os.name=='nt' else ''))
        command=shlex.split(cc)+['-O2','-g','-std=gnu11','-Wall','-Wextra','-Werror']+flags+[
            '-I'+str(out),'-I'+str(root),'-I'+str(root/'include'),'-I'+str(root/'libretro-common/include'),
            '-I'+str(root/'deps/vulkan-headers'),str(path),str(root/'libretro-common/queues/retro_spsc.c'),'-o',str(exe)]
        subprocess.run(command,check=True)
        result=subprocess.run(runner+[str(exe)],capture_output=True,text=True,timeout=60)
        if marker is None:
            assert result.returncode==0 and not result.stderr,result.stdout+result.stderr
            print(result.stdout.strip())
        else:
            assert result.returncode==1 and 'FAIL seed-completion: '+marker in result.stderr,(name,result.returncode,result.stdout,result.stderr)
            print('PASS exact fault:',name,marker)
