#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""CPU-only actual learned fragment queue, provenance and owner bodies."""
from pathlib import Path
import os,re,shlex,subprocess,sys,tempfile
root=Path(sys.argv[1]).resolve();cc=sys.argv[2] if len(sys.argv)>2 else 'cc'
s=(root/'hw/xbox/nv2a/pgraph/vk/shaders.c').read_text();h=(root/'hw/xbox/nv2a/pgraph/vk/renderer.h').read_text()
def fn(name):
 m=re.search(r'^(?:static )?(?:inline )?(?:bool|void|int|VkShaderEXT|ShaderSource \*) *'+name+r'\([^;{]*\)\s*\{',s,re.M);assert m,name
 end=s.index('{',m.start())+1;depth=1
 while depth:depth+=(s[end]=='{')-(s[end]=='}');end+=1
 return s[m.start():end]
types='\n'.join(re.search(r'typedef struct '+n+r' \{.*?\} '+n+r';',h,re.S)[0] for n in ('VkShaderObjectCreateContext','ShaderModuleCacheKey','ShaderModuleCacheEntry','RenderPassState','VkPrewarmState'))
globals=s[s.index('#define VK_PRE_REQUESTS'):s.index('static ShaderSource *vk_pre_take_ready(',s.index('#define VK_PRE_REQUESTS'))].replace('static bool vk_pre_ref_resident_modules(PGRAPHVkState *r, VkPreRequest *request);','')
fragment=s[s.index('#define VK_FRAGMENT_DEMAND_VERSION'):s.index('static GArray *vk_pump_states;')].replace('static uint64_t vk_fragment_device_generation;', '')
if 'static void vk_fragment_write(' in fragment:
 fragment=fragment.replace(fn('vk_fragment_write'),'')
parts='\n'.join(fn(n) for n in ('vk_pre_take_ready','vk_pre_take_object','shader_module_cache_entry_init_pre','vk_pre_fragment_lookup','vk_pre_process_input','vk_pre_service','vk_pre_clear','vk_spec_quiesce','pgraph_vk_bind_shaders'))
code=Path(__file__).with_suffix('.c').read_text().replace('/* TYPES */',types).replace('/* GLOBALS */',globals).replace('/* FRAGMENT */',fragment).replace('/* PRODUCTION */',parts)
env=os.environ.copy();env['PATH']=str(Path(cc).resolve().parent)+os.pathsep+env.get('PATH','')
with tempfile.TemporaryDirectory(prefix='native-fragment-worker-') as d:
 p=Path(d);(p/'qemu').mkdir();(p/'qemu/osdep.h').write_text('#include <stdint.h>\n#include <stdbool.h>\n#include <stddef.h>\n');(p/'qemu/mstring.h').write_text('typedef struct MString MString;\n')
 runner=shlex.split(os.environ.get('NATIVE_FRAGMENT_RUNNER',''));extra=shlex.split(os.environ.get('NATIVE_FRAGMENT_CFLAGS',''))
 src=p/'test.c';exe=p/('test.exe' if os.name=='nt' else 'test')
 cmd=[cc,'-O2','-std=gnu11','-Wall','-Wextra','-Werror','-pthread','-fsanitize=undefined','-fsanitize-undefined-trap-on-error','-I'+str(p),'-I'+str(root),'-I'+str(root/'include'),'-I'+str(root/'libretro-common/include'),'-I'+str(root/'deps/vulkan-headers'),str(src),'-o',str(exe)]+extra
 src.write_text(code);subprocess.run(cmd,env=env,check=True);subprocess.run(runner+[str(exe)],env=env,check=True,timeout=60)
 controls=[
 ('optional LRU eviction walk', 'continue; /* optional work never walks the global LRU */', 'lru_try_evict_one(&r->shader_module_cache); continue;'),
 ('provenance', 'memcmp(&current, &items[i], sizeof(current)) ||', 'false ||'),
 ('prepared draw provenance', 'binding->ready_fragment_route ||', 'false ||'),
 ('prepared module provenance', 'binding->psh.module_info->ready_fragment_index) return;', 'false) return;'),
 ('duplicate owner pin', 'pgraph_vk_ref_shader_module(entry->module_info);', '(void)entry->module_info;'),
 ('negative cache global poison', 'if (!entry->module_info || !entry->module_info->shader_object) return -1;', 'if (entry->module_info && !entry->module_info->shader_object) return -1;'),
 ('device epoch', 'request->context.generation == r->shader_objects.generation &&', 'true &&'),
 ('descriptor layout', 'request->context.layout == r->descriptor_set_layout &&', 'true &&'),
 ('device identity', 'request->context.device == r->device &&', 'true &&'),
 ('partial handle cleanup', 'vkDestroyShaderEXT(request->context.device, request->object, NULL);', '(void)request->object;'),
 ('render-only adoption', 'pgraph_vk_adopt_shader_object_from_spirv(r, module->key.kind, spv, object)', '(false ? pgraph_vk_adopt_shader_object_from_spirv(r, module->key.kind, spv, object) : pgraph_vk_create_shader_object_from_spirv(r, module->key.kind, spv, false))'),
 ('cancellation', 'if (retro_atomic_load_acquire_int(&vk_spec_cancel)) {', 'if (false) {'),
 ('native clean draw scan', 'if (dirty && !fragment_route && vk_fragment_ordinary_needed', 'if (!fragment_route && vk_fragment_ordinary_needed'),
 ('pending repeat captures', 'if (waiting && waiting <= vk_fragment_count &&', 'if (false && waiting && waiting <= vk_fragment_count &&'),
 ('exact classic route', '!r->shader_objects.ordinary_lookup && unlikely(!vk_seen_contains(h))', 'unlikely(!vk_seen_contains(h))'),
 ]
 for name,old,new in controls:
  assert old in code,name
  src.write_text(code.replace(old,new));subprocess.run(cmd,env=env,check=True)
  bad=subprocess.run(runner+[str(exe)],env=env,capture_output=True,timeout=60)
  assert bad.returncode==1 and b'FAIL ' in bad.stderr,name
  print('Required native fragment control rejected:',name)
