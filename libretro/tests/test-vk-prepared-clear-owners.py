# SPDX-License-Identifier: GPL-2.0-or-later
"""CPU capture of actual clear startup, pre-draw routing, binding and retirement.
No Vulkan driver is loaded. Native numerical/validation qualification is separate.
"""
from pathlib import Path
import os,re,shlex,subprocess,sys,tempfile
root=Path(sys.argv[1]).resolve();compiler=shlex.split(sys.argv[2]if len(sys.argv)>2 else 'cc')
def function(source,name):
    match=re.search(r'^(?:static )?(?:void|bool|ShaderModuleInfo \*)\s*'+name+r'\([^;{]*\)\s*\{',source,re.M)
    assert match,name
    end=source.index('{',match.start())+1;depth=1
    while depth:depth+=(source[end]=='{')-(source[end]=='}');end+=1
    return source[match.start():end]
draw=(root/'hw/xbox/nv2a/pgraph/vk/draw.c').read_text()
objects=(root/'hw/xbox/nv2a/pgraph/vk/shader-object.inc').read_text()
owners=(root/'hw/xbox/nv2a/pgraph/vk/glsl.c').read_text()
production='\n'.join([*(function(owners,n)for n in ['pgraph_vk_ref_shader_module','pgraph_vk_unref_shader_module','pgraph_vk_destroy_shader_module','pgraph_vk_shader_object_use','pgraph_vk_shader_objects_retire']),*(function(draw,n)for n in ['create_clear_object','init_clear_shaders','finalize_clear_shaders','clear_needs_color_draw']),*(function(objects,n)for n in ['shader_objects_unbind','shader_objects_bind_clear']),function(draw,'begin_pre_draw')])
fixture=Path(__file__).with_suffix('.c').read_text().replace('/* PRODUCTION */',production)
faults={
 'partial-publication':('if (!vsh || !psh) {','if (false) {','!r.shader_objects.clear_ready && !r.shader_objects.live_objects'),
 'draw-critical-clear-fallback':('r->shader_objects.clear_ready && clear_needs_color_draw(r)','false && clear_needs_color_draw(r)','r.shader_objects.draw'),
 'lost-GPU-retention':('pgraph_vk_shader_object_use(r, r->shader_objects.clear_fragment);','(void)r;','r.shader_objects.clear_fragment->refcnt==2'),
 'utility-mask-widened':('vkCmdSetColorWriteMaskEXT(cmd, 0, 1, &write_mask);','write_mask=15; vkCmdSetColorWriteMaskEXT(cmd,0,1,&write_mask);','captured_mask==mask'),
 'utility-stage-leak':('objects[n++] = r->shader_objects.clear_fragment->shader_object;','objects[n++] = VK_NULL_HANDLE;','last_objects[last_n-1]==r.shader_objects.clear_fragment->shader_object'),
 'stale-ordinary-state':('r->shader_bindings_changed = true;','r->shader_bindings_changed = false;','r.shader_bindings_changed && !r.dyn_last.valid && !r.vi_last.valid'),
 'early-retirement':('(int32_t)(module->object_retire_after - r->settled_submit) <= 0','true','r.shader_objects.live_objects==2'),
}
flags=shlex.split(os.environ.get('VK_CLEAR_OWNER_CFLAGS','-fsanitize=undefined -fsanitize-undefined-trap-on-error'))
runner=shlex.split(os.environ.get('VK_CLEAR_OWNER_RUNNER',''))
with tempfile.TemporaryDirectory(prefix='vk-clear-owner-')as directory:
    path=Path(directory);source=path/'test.c';exe=path/'test'
    for name in ['production',*faults]:
        code=fixture
        if name in faults:
            old,new,marker=faults[name];assert code.count(old)==1,(name,code.count(old));code=code.replace(old,new,1)
        source.write_text(code)
        subprocess.run(compiler+['-std=gnu11','-O2','-Wall','-Wextra','-Werror','-Wno-unused-parameter','-Wno-unused-function','-I'+str(root),'-I'+str(root/'deps/vulkan-headers'),'-I'+str(root/'deps/spirv-headers/include'),str(source),str(root/'hw/xbox/nv2a/pgraph/spv/clear.c'),*flags,'-o',str(exe)],check=True)
        result=subprocess.run(runner+[str(exe)],capture_output=True,timeout=60)
        if name=='production':sys.stdout.buffer.write(result.stdout);sys.stderr.buffer.write(result.stderr);result.check_returncode()
        else:
            assert result.returncode==1 and re.sub(rb'\s+',b'',marker.encode()) in re.sub(rb'\s+',b'',result.stderr),(name,result.returncode,result.stderr)
            print('Prepared clear owner fault rejected:',name,result.stderr.decode().strip(),flush=True)
