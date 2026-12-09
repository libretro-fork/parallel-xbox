#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""CPU-only actual clear SO API/state/lifetime checks; no graphics driver."""
from pathlib import Path
import hashlib,json,os,re,shlex,subprocess,sys,tempfile
repo=Path(sys.argv[1]).resolve();cc=shlex.split(sys.argv[2] if len(sys.argv)>2 else 'gcc')
here=Path(__file__).resolve().parent
try:
    import resource
    resource.setrlimit(resource.RLIMIT_CORE,(0,0))
except ImportError:
    pass

def function(text,name):
    m=re.search(r'^(?:static\s+)?(?:inline\s+)?[A-Za-z_]\w*(?:\s*\*)?\s*\b'+name+r'\([^;{]*\)\s*\{',text,re.M)
    assert m,name
    i=text.index('{',m.start())+1;depth=1
    while depth:depth+=(text[i]=='{')-(text[i]=='}');i+=1
    return text[m.start():i]

draw=(repo/'hw/xbox/nv2a/pgraph/vk/draw.c').read_text()
objects=(repo/'hw/xbox/nv2a/pgraph/vk/shader-object.inc').read_text()
clear=(repo/'hw/xbox/nv2a/pgraph/vk/clear-shader-object.inc').read_text()
renderer=(repo/'hw/xbox/nv2a/pgraph/vk/renderer.c').read_text()
boundary=re.search(r'    r->dyn_last.valid = false;\s*    r->vi_last.valid = false;',function(draw,'pgraph_vk_begin_command_buffer'))[0]
parts={
 'clear':clear,
 'ordinary':function(objects,'shader_objects_unbind')+'\n'+function(objects,'shader_objects_bind_draw'),
 'modules':function(draw,'init_clear_shaders')+'\n'+function(draw,'finalize_clear_shaders'),
 'finalize':function(renderer,'pgraph_vk_finalize'),
 'command':'static void new_command_state_boundary(PGRAPHVkState*r){'+boundary+'\n}',
}
# The executed finalizer uses the real clear-module destructor through a narrow
# pipeline-owner adapter. Pin the complete sole production call chain too.
finalize_pipelines=function(draw,'pgraph_vk_finalize_pipelines')
assert finalize_pipelines.index('pump_quiesce(pg);')<finalize_pipelines.index('finalize_clear_shaders(pg);')
assert function(draw,'finalize_clear_shaders').index('shader_objects_clear_finish(r);')<function(draw,'finalize_clear_shaders').index('vkDestroyShaderModule(')
assert renderer.count('pgraph_vk_finalize_pipelines(pg);')==1

template=(here/'test-vk-clear-shader-object.c').read_text()
runner=shlex.split(os.environ.get('CLEAR_SO_RUNNER',''))
flags=shlex.split(os.environ.get('CLEAR_SO_CFLAGS','-O2'))
logs=[];results=[]
with tempfile.TemporaryDirectory(prefix='clear-so-cpu-') as temporary:
    work=Path(temporary);source=work/'fixture.c';exe=work/('fixture.exe' if os.name=='nt' else 'fixture')
    command=cc+flags+['-std=gnu11','-Wall','-Wextra','-Werror','-Wno-unused-parameter','-Wno-unused-function','-I'+str(repo),'-I'+str(repo/'deps/vulkan-headers'),str(source),str(repo/'hw/xbox/nv2a/pgraph/spv/clear.c'),'-o',str(exe)]
    def run(label,changed,negative=False):
        source.write_text(template.replace('/* PRODUCTION */','\n'.join(changed.values())))
        subprocess.run(command,check=True)
        result=subprocess.run(runner+[str(exe)],capture_output=True,text=True,timeout=60)
        logs.append(label+'\n$ '+shlex.join(command)+'\n'+result.stdout+result.stderr)
        if negative:
            assert result.returncode and 'assert' in result.stderr.lower(),(label,result.returncode,result.stdout,result.stderr)
        else:
            assert result.returncode==0,(label,result.stdout,result.stderr)
            print(result.stdout,end='',flush=True)
        results.append({'name':label,'compiled':True,'returncode':result.returncode,'negative':negative,'rejected':negative})
    run('production',parts)
    if not os.environ.get('CLEAR_SO_SKIP_MUTANTS'):
        calls={
          'vkCmdBindShadersEXT':'(void)n;(void)stages;(void)objects;',
          'vkCmdSetViewportWithCountEXT':'(void)viewport;',
          'vkCmdSetScissorWithCountEXT':'(void)scissor;',
          'vkCmdSetSampleMaskEXT':'(void)sample_mask;',
          'vkCmdSetColorWriteMaskEXT':'(void)mask;',
          'vkCmdSetColorBlendEnableEXT':'(void)blend;',
          'vkCmdSetColorBlendEquationEXT':'(void)equation;',
        }
        for name in ['vkCmdSetVertexInputEXT','vkCmdSetPrimitiveTopologyEXT','vkCmdSetPrimitiveRestartEnableEXT','vkCmdSetRasterizerDiscardEnableEXT','vkCmdSetPolygonModeEXT','vkCmdSetCullModeEXT','vkCmdSetFrontFaceEXT','vkCmdSetLineWidth','vkCmdSetDepthBiasEnableEXT','vkCmdSetDepthBias','vkCmdSetDepthClampEnableEXT','vkCmdSetRasterizationSamplesEXT','vkCmdSetAlphaToCoverageEnableEXT','vkCmdSetAlphaToOneEnableEXT','vkCmdSetLogicOpEnableEXT','vkCmdSetLogicOpEXT','vkCmdSetDepthTestEnableEXT','vkCmdSetDepthWriteEnableEXT','vkCmdSetDepthCompareOpEXT','vkCmdSetDepthBoundsTestEnableEXT','vkCmdSetDepthBounds','vkCmdSetStencilTestEnableEXT','vkCmdSetStencilOpEXT','vkCmdSetStencilCompareMask','vkCmdSetStencilWriteMask','vkCmdSetStencilReference']:
            calls[name]='(void)'+name+';'
        calls['vkCmdSetStencilTestEnableEXT']='(void)stencil;'
        for name,replacement in calls.items():
            target=re.search(r'\b'+name+r'\([^;]*\);',parts['clear'])
            assert target,name
            changed=dict(parts);changed['clear']=parts['clear'][:target.start()]+replacement+parts['clear'][target.end():]
            run('omit-'+name,changed,True)
        mutations=[
          ('optional-failure-leaks-stages','clear','            shader_objects_clear_finish(r);','            (void)r;'),
          ('optional-disabled-still-creates','clear','!r->shader_objects.enabled ||','false ||'),
          ('late-native-creation-in-draw','clear','    vkCmdBindShadersEXT(cmd, n, stages, objects);','    shader_objects_clear_init(r);\n    vkCmdBindShadersEXT(cmd, n, stages, objects);'),
          ('geometry-stage-retained','clear','stages[n] = VK_SHADER_STAGE_GEOMETRY_BIT;\n        objects[n++] = VK_NULL_HANDLE;','stages[n] = VK_SHADER_STAGE_GEOMETRY_BIT;\n        objects[n++] = r->shader_objects.clear_vertex;'),
          ('wrong-source-blend','clear','.srcColorBlendFactor = VK_BLEND_FACTOR_CONSTANT_COLOR,','.srcColorBlendFactor = VK_BLEND_FACTOR_ONE,'),
          ('clear-retains-dynamic-snapshot','clear','r->dyn_last.valid = r->vi_last.valid = false;','r->dyn_last.valid = r->vi_last.valid = true;'),
          ('clear-use-not-owned','clear','r->shader_objects.clear_used = true;','r->shader_objects.clear_used = false;'),
          ('new-command-keeps-dynamic','command','r->dyn_last.valid = false;','r->dyn_last.valid = true;'),
          ('new-command-keeps-vertex','command','r->vi_last.valid = false;','r->vi_last.valid = true;'),
          ('clear-only-teardown-skips-drain','finalize',' ||\n        pg->vk_renderer_state->shader_objects.clear_used',''),
          ('destroy-before-renderer-drain','finalize','pgraph_vk_finish(pg, VK_FINISH_REASON_FLUSH);','(void)pg;'),
        ]
        for label,part,before,after in mutations:
            assert parts[part].count(before)==1,(label,parts[part].count(before))
            changed=dict(parts);changed[part]=parts[part].replace(before,after,1)
            run(label,changed,True)
report={'checkout':str(repo),'gpu_used':False,'native_api_executed':False,'clear_source_sha256':hashlib.sha256(clear.encode()).hexdigest(),'renderer_source_sha256':hashlib.sha256(renderer.encode()).hexdigest(),'results':results,'scope':'Actual clear/ordinary binders, init/finalize and full renderer finalizer with captured Vulkan calls; no image or performance claim.'}
if os.environ.get('TEST_OUTPUT'):
    out=Path(os.environ['TEST_OUTPUT']);out.mkdir(parents=True,exist_ok=True)
    (out/'clear-so-cpu.json').write_text(json.dumps(report,indent=2)+'\n');(out/'clear-so-cpu.log').write_text('\n'.join(logs))
print(f'Clear SO CPU: {len(results)-1} compiled semantic faults rejected',flush=True)
