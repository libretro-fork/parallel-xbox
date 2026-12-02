# SPDX-License-Identifier: GPL-2.0-or-later
from pathlib import Path
import importlib.util,tempfile,subprocess
spec=importlib.util.spec_from_file_location('scope',Path(__file__).with_name('shader_feature_scope.py'))
scope=importlib.util.module_from_spec(spec);spec.loader.exec_module(scope)
with tempfile.TemporaryDirectory(prefix='shader-feature-scope-') as tmp:
 root=Path(tmp)
 for path in ['hw/xbox/nv2a/pgraph/gl/renderer.h','hw/xbox/nv2a/pgraph/gl/shaders.c']:
  p=root/path;p.parent.mkdir(parents=True,exist_ok=True);p.write_text('')
 gl=root/'hw/xbox/nv2a/pgraph/gl';tests=root/'libretro/tests';tests.mkdir(parents=True)
 files=[gl/'ready-ff.inc',gl/'ready-ff-state.h',*[tests/x for x in [
  'test-gl-ready-ff-owners.py','test-gl-ready-ff-owners.c','test-gl-ready-ff-source.py','test-gl-ready-ff-source.c','test-gl-ready-ff-unlit.py']]]
 cases=0
 for advertised in [False,True]:
  (gl/'renderer.h').write_text('ready_ff' if advertised else '')
  for mask in range(1<<len(files)):
   for bit,path in enumerate(files):
    if mask&(1<<bit):path.write_text('GL_READY_FF_STAGE_COUNT')
    elif path.exists():path.unlink()
   expected='historical' if not advertised and not(mask&3) else 'present' if mask==(1<<len(files))-1 else 'error'
   try:actual=scope.ready_ff_scope(root)
   except ValueError:actual='error'
   assert actual==expected,(advertised,mask,actual,expected)
   cases+=1
 (gl/'ready-ff-state.h').write_text('')
 try:scope.ready_ff_scope(root)
 except ValueError:cases+=1
 else:raise AssertionError('Missing advertised stage contract accepted')
 for path in files:path.unlink()
 (gl/'renderer.h').write_text('');(gl/'shaders.c').write_text('ready_ff')
 try:scope.ready_ff_scope(root)
 except ValueError:cases+=1
 else:raise AssertionError('Shader-side advertisement accepted without implementation')
 print('Feature scope:',cases,'historical/present/partial/advertised/missing-fixture cases PASS')

with tempfile.TemporaryDirectory(prefix='prepared-clear-scope-') as tmp:
 root=Path(tmp);vk=root/'hw/xbox/nv2a/pgraph/vk';tests=root/'libretro/tests'
 vk.mkdir(parents=True);tests.mkdir(parents=True)
 files=[tests/name for name in (
  'test-vk-prepared-clear-owners.py','test-vk-prepared-clear-owners.c',
  'test-vulkan-prepared-clear.py','test-vulkan-prepared-clear.h',
  'test-vulkan-masked-clear.py','test-vulkan-masked-clear.c')]
 sources=[vk/'draw.c',vk/'ready-clear.inc',vk/'utility/clear.c']
 cases=0
 for selected in sources:
  selected.parent.mkdir(parents=True,exist_ok=True)
  for advertised in (False,True):
   for source in sources:
    if source.exists():source.unlink()
   selected.write_text('clear_ready' if advertised else '')
   for mask in range(1<<len(files)):
    for bit,path in enumerate(files):
     if mask&(1<<bit):path.write_text('fixture')
     elif path.exists():path.unlink()
    expected='historical' if not advertised and not(mask&15) else 'present' if advertised and mask==63 else 'error'
    try:actual=scope.prepared_clear_scope(root)
    except ValueError:actual='error'
    assert actual==expected,(selected,advertised,mask,actual,expected)
    cases+=1
 print('Prepared clear scope:',cases,'historical/relocated/partial/missing-fixture cases PASS')

with tempfile.TemporaryDirectory(prefix='prepared-clear-history-') as tmp:
 root=Path(tmp)
 subprocess.run(['git','init','-q',str(root)],check=True)
 fixture=root/'libretro/tests/test-vulkan-prepared-clear.py'
 fixture.parent.mkdir(parents=True);fixture.write_text('introduced fixture')
 subprocess.run(['git','add','.'],cwd=root,check=True)
 subprocess.run(['git','-c','user.name=Scope test','-c','user.email=scope@example.invalid','commit','-qm','Introduce prepared clear fixture'],cwd=root,check=True)
 fixture.unlink()
 try:scope.prepared_clear_scope(root)
 except ValueError:pass
 else:raise AssertionError('Previously introduced feature silently classified historical')
 print('Prepared clear scope: removed introduced coverage rejected PASS')
