# SPDX-License-Identifier: GPL-2.0-or-later
"""Validate direct binary geometry against the production GLSL generator.
--gpu additionally captures every geometry output using test-only Vulkan storage writes.
"""
from pathlib import Path

vk_loader_root = Path(__file__).resolve().parents[2]
import argparse,os,re,shutil,subprocess,tempfile,time

def function(source,signature):
 a=source.index(signature);i=source.index('{',a)+1;depth=1
 while depth:depth+=(source[i]=='{')-(source[i]=='}');i+=1
 return source[a:i]

def test_source(r):
 h=(r/'hw/xbox/nv2a/pgraph/glsl/geom.h').read_text()
 enums=(r/'hw/xbox/nv2a/pgraph/vsh_regs.h').read_text()
 types='\n'.join(re.search(r'enum '+n+r' \{[^}]*\};',enums)[0] for n in ['ShaderPrimitiveMode','ShaderPolygonMode'])
 types+='\n'+'\n'.join(re.search(r'typedef struct (?:\w+ )?\{[^{}]*\} '+n+r';',h)[0] for n in ['GeomState','GenGeomGlslOptions'])
 g=(r/'hw/xbox/nv2a/pgraph/glsl/geom.c').read_text();c=(r/'hw/xbox/nv2a/pgraph/glsl/common.c').read_text()
 source=Path(__file__).with_suffix('.c').read_text().replace('/* TYPES */',types)
 renderer=(r/'hw/xbox/nv2a/pgraph/vk/renderer.h').read_text()
 key=re.search(r'struct\s*\{\s*GeomState state;\s*GenGeomGlslOptions glsl_opts;[^{}]*\}\s*geom;',renderer)
 assert key,'missing production geometry key member'
 source=source.replace('/* GEOMETRY KEY */',key[0])
 source='#define GEOM_READY_KEY %d\n' % ('ready_kind' in key[0])+source
 ui_helpers=(function(g,'static void append_ui_prepare_impl(')+'\n'+function(g,'static void append_ui_prepare(')+'\n'+function(g,'static void append_ui_prepare_dynamic(')) if 'static void append_ui_prepare_impl(' in g else function(g,'static void append_ui_prepare(')
 helper=(function(g,'static void geom_rewrite_inputs(')+'\n'+function(g,'static MString *pgraph_glsl_gen_geom_impl(')+'\n') if 'static MString *pgraph_glsl_gen_geom_impl(' in g else ''
 source=source.replace('/* GENERATORS */',function(c,'MString *pgraph_glsl_get_vtx_header(')+'\n'+function(g,'static const char *get_vertex_order(')+'\n'+(function(g,'static void gen_cylwrap(')+'\n' if 'static void gen_cylwrap(' in g else '')+ui_helpers+'\n'+helper+function(g,'MString *pgraph_glsl_gen_geom('))
 s=(r/'hw/xbox/nv2a/pgraph/vk/shaders.c').read_text()
 return source.replace('/* SELECTOR */',function(s,'static bool vk_module_line_options(')+'\n'+function(s,'static bool vk_module_triangle_options(')+'\n'+function(s,'static bool vk_module_quad_options('))

def run(r,cc,folder,gpu):
 if os.name=='nt':
  # Inherited by compiler/test children; never change AeDebug or system policy.
  import ctypes
  kernel=ctypes.WinDLL('kernel32',use_last_error=True)
  kernel.GetErrorMode.restype=ctypes.c_uint
  kernel.SetErrorMode.argtypes=[ctypes.c_uint]
  kernel.SetErrorMode(kernel.GetErrorMode()|0x0001|0x0002|0x8000)
 env=os.environ.copy();env['PATH']=str(Path(cc).resolve().parent)+os.pathsep+env.get('PATH','')
 (folder/'test.c').write_text(test_source(r));exe=folder/('test.exe' if os.name=='nt' else 'test')
 sources=[str(folder/'test.c')]+[str(r/'hw/xbox/nv2a/pgraph/spv'/n) for n in ['geom.c','glslc.c','glslc_lex.c']]
 command=[cc,'-O2','-std=gnu11','-Wall','-Wextra','-Werror','-Wno-misleading-indentation','-Wno-sign-compare','-Wno-missing-field-initializers','-I'+str(r),'-I'+str(vk_loader_root/'libretro/tests'),'-I'+str(r/'deps/spirv-headers/include'),'-I'+str(r/'deps/vulkan-headers'),'-I'+str(vk_loader_root/'libretro'),'-fsanitize=undefined','-fsanitize-undefined-trap-on-error']
 if gpu:
  command+=['-DTEST_VULKAN'];sources.extend([str(vk_loader_root/'libretro/vk_dispatch.c'),str(vk_loader_root/'libretro/tests/vk-test-loader.c')])
 command+=sources+['-Wl,--wrap=malloc,--wrap=calloc,--wrap=realloc','-lm']
 if gpu and os.name!='nt':command+=['-ldl']
 build_command=command+['-o',str(exe)]
 subprocess.run(build_command,check=True,env=env)
 # Software Vulkan compiles and executes hundreds of pipeline pairs.
 # Keep the shorter bound for the CPU-only generator checks.
 if gpu and not env.get('GEOM_UI_ONLY'):
  # Independent module owners execute every base and UI case once. Share
  # the original watchdog instead of granting each process a fresh timeout.
  children=[];deadline=time.monotonic()+600
  try:
   for name,flag in [('base','GEOM_SKIP_UI'),('ui','GEOM_UI_ONLY')]:
    target=folder/name;target.mkdir(exist_ok=True)
    child_env=dict(env);child_env.pop('GEOM_SKIP_UI',None);child_env.pop('GEOM_UI_ONLY',None)
    child_env[flag]='1';child_env['LP_NUM_THREADS']='1'
    command=[str(exe),str(target)]
    children.append((command,subprocess.Popen(command,env=child_env)))
   for command,child in children:
    result=child.wait(timeout=max(0,deadline-time.monotonic()))
    if result:raise subprocess.CalledProcessError(result,command)
  finally:
   for command,child in children:
    if child.poll() is None:child.kill()
   for command,child in children:child.wait()
 else:subprocess.run([str(exe),str(folder)],check=True,timeout=600 if gpu else 120,env=env)
 code=test_source(r)
 if 'key->geom.ready_kind' in code:
  for selector in ('vk_module_line_options','vk_module_triangle_options','vk_module_quad_options'):
   body=function(code,'static bool '+selector+'(')
   old='|| key->geom.ready_kind ||';assert body.count(old)==1
   fault_source=folder/(selector+'-fault.c');fault_exe=folder/(selector+('-fault.exe' if os.name=='nt' else '-fault'))
   fault_source.write_text(code.replace(body,body.replace(old,'|| false ||',1),1))
   fault_build=list(build_command);fault_build[fault_build.index(str(folder/'test.c'))]=str(fault_source);fault_build[-1]=str(fault_exe)
   subprocess.run(fault_build,check=True,env=env)
   result=subprocess.run([str(fault_exe),str(folder)],env=env,capture_output=True,timeout=30)
   assert result.returncode and b'assert' in result.stderr.lower(),(selector,result.stderr)
   print('Required negative control rejected: prepared key accepted by',selector,flush=True)
 validator=shutil.which('spirv-val',path=env['PATH'])
 if validator:
  files=list(folder.rglob('*.spv'))
  for file in files:
   import struct
   version=struct.unpack_from('<I',file.read_bytes(),4)[0]
   subprocess.run([validator,'--target-env','vulkan1.3' if version>=0x10600 else 'vulkan1.2',str(file)],check=True,env=env)
  print(f'spirv-val: {len(files)} production/direct/capture modules passed',flush=True)
 else:print('SKIP: spirv-val not installed',flush=True)

if __name__=='__main__':
 p=argparse.ArgumentParser(description=__doc__);p.add_argument('checkout',type=Path);p.add_argument('cc',nargs='?',default='gcc');p.add_argument('--gpu',action='store_true');p.add_argument('--keep',type=Path);a=p.parse_args();r=a.checkout.resolve()
 if a.keep:a.keep.mkdir(parents=True,exist_ok=True);run(r,a.cc,a.keep.resolve(),a.gpu)
 else:
  with tempfile.TemporaryDirectory(prefix='direct-spv-geom-') as d:run(r,a.cc,Path(d),a.gpu)
