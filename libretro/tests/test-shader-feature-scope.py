# SPDX-License-Identifier: GPL-2.0-or-later
from pathlib import Path
import importlib.util,subprocess,tempfile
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

with tempfile.TemporaryDirectory(prefix='native-fragment-feature-scope-') as tmp:
 root=Path(tmp);vk=root/'hw/xbox/nv2a/pgraph/vk';vk.mkdir(parents=True)
 tests=root/'libretro/tests';tests.mkdir(parents=True)
 (vk/'renderer.h').write_text('');(vk/'shaders.c').write_text('')
 fixtures=[tests/n for n in ['test-vk-native-fragment-worker.py','test-vk-native-fragment-worker.c']]
 cases=0
 for advertised in range(3):
  (vk/'renderer.h').write_text('waiting_fragment' if advertised==1 else '')
  (vk/'shaders.c').write_text('vk_fragment_service VK_FRAGMENT_DEMAND_DRAW vk_pre_fragment_lookup' if advertised==2 else '')
  for mask in range(4):
   for bit,p in enumerate(fixtures):
    if mask&(1<<bit):p.write_text('fixture')
    elif p.exists():p.unlink()
   expected='historical' if not advertised and not mask else 'present' if advertised==2 and mask==3 else 'error'
   try:actual=scope.native_fragment_scope(root,introduced=False)
   except ValueError:actual='error'
   assert actual==expected,(advertised,mask,actual,expected)
   cases+=1
 print('Native fragment feature scope:',cases,'historical/present/advertised/lost-fixture cases PASS')

with tempfile.TemporaryDirectory(prefix='native-fragment-scope-history-') as tmp:
 root=Path(tmp);tests=root/'libretro/tests';tests.mkdir(parents=True)
 def git(*args):return subprocess.run(['git',*args],cwd=root,check=True,capture_output=True)
 git('init','-q');git('config','user.name','Scope Test');git('config','user.email','scope@example.invalid')
 (root/'ordinary').write_text('legacy');git('add','.');git('commit','-qm','Historical source')
 assert scope.native_fragment_scope(root)=='historical'
 fixtures=[tests/n for n in ['test-vk-native-fragment-worker.py','test-vk-native-fragment-worker.c']]
 for p in fixtures:p.write_text('introduced fixture')
 relocated=root/'hw/xbox/nv2a/pgraph/other/native.inc';relocated.parent.mkdir(parents=True);relocated.write_text('vk_fragment_service VK_FRAGMENT_DEMAND_DRAW vk_pre_fragment_lookup')
 git('add','.');git('commit','-qm','Introduce native fragment contract')
 assert scope.native_fragment_scope(root)=='present'
 for p in fixtures:p.unlink()
 relocated.unlink()
 try:scope.native_fragment_scope(root)
 except ValueError:pass
 else:raise AssertionError('Complete removal after introduction classified historical')
 print('Native fragment scope: actual git ancestry + relocated marker + complete removal controls PASS')

with tempfile.TemporaryDirectory(prefix='native-retention-scope-history-') as tmp:
 root=Path(tmp);tests=root/'libretro/tests';tests.mkdir(parents=True)
 def git(*args):return subprocess.run(['git',*args],cwd=root,check=True,capture_output=True)
 git('init','-q');git('config','user.name','Scope Test');git('config','user.email','scope@example.invalid')
 (root/'ordinary').write_text('legacy');git('add','.');git('commit','-qm','Historical retention source')
 driver=Path(__file__).with_name('test-vk-native-fragment-seed.py').resolve()
 def check(present):
  result=subprocess.run([__import__('sys').executable,str(driver),str(root),'--scope-only'],capture_output=True,text=True)
  assert (result.returncode==0)==present,(present,result.stdout,result.stderr)
 check(True)
 fixtures=[tests/n for n in ['test-vk-native-fragment-seed.py','test-vk-native-fragment-seed.c']]
 for p in fixtures:p.write_text('fixture')
 check(False)
 relocated=root/'hw/xbox/nv2a/pgraph/other/native.inc';relocated.parent.mkdir(parents=True);relocated.write_text('static void vk_fragment_write(void) {}')
 check(True);git('add','.');git('commit','-qm','Introduce current-target retention')
 fixtures[0].unlink();check(False);fixtures[1].unlink();relocated.unlink();check(False)
 print('Native fragment retention scope: real ancestry, partial/relocated/missing implementation and complete removal controls PASS')

with tempfile.TemporaryDirectory(prefix='native-adoption-scope-history-') as tmp:
 root=Path(tmp);tests=root/'libretro/tests';tests.mkdir(parents=True)
 def git(*args):return subprocess.run(['git',*args],cwd=root,check=True,capture_output=True)
 git('init','-q');git('config','user.name','Scope Test');git('config','user.email','scope@example.invalid')
 (root/'ordinary').write_text('legacy');git('add','.');git('commit','-qm','Historical adoption source')
 assert scope.native_adoption_scope(root)=='historical'
 marker=tests/'test-vk-native-ready-adopt.py';marker.write_text('fixture')
 try:scope.native_adoption_scope(root)
 except ValueError:pass
 else:raise AssertionError('Adoption marker without runtime accepted')
 relocated=root/'hw/xbox/nv2a/pgraph/other/native.inc';relocated.parent.mkdir(parents=True)
 tokens=['vk_pre_take_prepared','pgraph_vk_prepare_shader_object_metadata','pgraph_vk_install_shader_object_metadata','pgraph_vk_discard_shader_object_metadata','pgraph_vk_service_native_fragments','vk_pre_fragment_for_key']
 relocated.write_text(' '.join(tokens));assert scope.native_adoption_scope(root)=='present'
 for missing in tokens:
  relocated.write_text(' '.join(t for t in tokens if t!=missing))
  try:scope.native_adoption_scope(root)
  except ValueError:pass
  else:raise AssertionError('Missing adoption runtime contract accepted: '+missing)
 relocated.write_text(' '.join(tokens));git('add','.');git('commit','-qm','Introduce native metadata adoption')
 marker.unlink();relocated.unlink()
 try:scope.native_adoption_scope(root)
 except ValueError:pass
 else:raise AssertionError('Complete post-introduction adoption removal accepted')
 print('Native prepared adoption scope: historical/partial/relocated/missing contracts and complete git-history removal controls PASS')
