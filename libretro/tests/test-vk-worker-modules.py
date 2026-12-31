# SPDX-License-Identifier: GPL-2.0-or-later
"""Exercise the production worker memo and shader source/layout refcounts with bounded oracles.
Usage: python test-vk-worker-modules.py CHECKOUT [GCC]
"""
from pathlib import Path
import os,re,shlex,subprocess,sys,tempfile
repo=Path(sys.argv[1]).resolve();cc=sys.argv[2] if len(sys.argv)>2 else 'gcc'
s=(repo/'hw/xbox/nv2a/pgraph/vk/shaders.c').read_text();g=(repo/'hw/xbox/nv2a/pgraph/vk/glsl.c').read_text()
h=(repo/'hw/xbox/nv2a/pgraph/vk/glsl.h').read_text()
def function(source,name):
 m=re.search(r'^(?:static )?(?:void|ShaderSource \*|ShaderModuleInfo \*)\s*(?:__attribute__\(\(noinline\)\)\s*)?'+name+r'\([^;]*?\)\s*\{',source,re.M);assert m,name
 a=source.index('{',m.start());b=a+1;depth=1
 while depth:depth+=(source[b]=='{')-(source[b]=='}');b+=1
 return source[m.start():b]
record=re.search(r'typedef struct VkSpecDone \{.*?\} VkSpecDone;',s,re.S)[0]
state=s[s.index('#define VK_SPEC_MODULE_SLOTS'):s.index('static void vk_spec_module_evict')]
code=Path(__file__).with_suffix('.c').read_text().replace('/* RECORD */',record)
ready=s[s.index('static VkSpecDone vk_spec_ready['):s.index('static void vk_spec_ready_remove_order(')]
code=code.replace('/* READY STATE */',ready)
code=code.replace('/* PRODUCTION */','\n'.join([state]+[function(s,n) for n in ['vk_spec_module_evict','vk_spec_modules_clear','vk_spec_compile_module','vk_spec_compile_state','vk_spec_ready_remove_order','vk_spec_ready_clear','vk_spec_ready_push','vk_spec_ready_take_at','vk_spec_take_ready']]))
types='\n'.join(re.search(r'typedef struct '+name+r' \{.*?\} '+name+r';',h,re.S)[0] for name in ['ShaderLayouts','ShaderSource'])
code=code.replace('/* SOURCE TYPES */',types).replace('/* SOURCE FUNCTIONS */','\n'.join(function(g,n) for n in ['pgraph_vk_shader_source_new','pgraph_vk_shader_source_take','pgraph_vk_shader_source_ref','pgraph_vk_shader_layouts_unref','pgraph_vk_shader_source_unref']))
module_types=re.search(r'typedef struct ShaderUniformLayout \{.*?\} ShaderUniformLayout;',h,re.S)[0]
code=code.replace('/* MODULE TYPES */',module_types).replace('/* MODULE FUNCTIONS */','\n'.join(function(g,n) for n in ['init_uniform_layout','alloc_shader_module_info','pgraph_vk_create_shader_module_from_spirv','pgraph_vk_destroy_shader_module']))
if 'unsigned native_kind' in function(s,'vk_spec_compile_state'):
 code=code.replace('/* TYPED NATIVE */', '#define FIXTURE_NATIVE_TARGET 1')
 code=code.replace('static void vk_spec_compile_state(', 'static void typed_compile_state(',1)
 code=code.replace('static ShaderSource *take_ready_for_test(', 'static void vk_spec_compile_state(const ShaderState *st){typed_compile_state(st,0); }\nstatic ShaderSource *take_ready_for_test(',1)
if 'info->shader_object' in function(g,'pgraph_vk_destroy_shader_module'):
 code='#define FIXTURE_NATIVE_OBJECTS 1\n'+code
env=os.environ.copy();env['PATH']=str(Path(cc).resolve().parent)+os.pathsep+env.get('PATH','')
with tempfile.TemporaryDirectory(prefix='vk-worker-modules-',dir=repo.parent) as directory:
 p=Path(directory);(p/'test.c').write_text(code);exe=p/('test.exe' if os.name=='nt' else 'test')
 subprocess.run([cc,'-O2','-std=gnu11','-Wall','-Wextra','-Werror','-Wno-sign-compare','-Wno-misleading-indentation','-I'+str(repo),'-I'+str(repo/'libretro-common/include'),'-pthread','-fsanitize=undefined','-fsanitize-undefined-trap-on-error',*shlex.split(os.environ.get('VK_WORKER_MODULE_CFLAGS','')),str(p/'test.c'),str(repo/'hw/xbox/nv2a/pgraph/spv/reads.c'),'-o',str(exe)],check=True,env=env)
 subprocess.run([str(exe)],check=True,env=env,timeout=120)
