# SPDX-License-Identifier: GPL-2.0-or-later
"""Select introduced feature contracts without forgiving broken advertised coverage."""
from pathlib import Path
import subprocess,sys

def ready_ff_scope(root):
    root=Path(root)
    runtime=[root/'hw/xbox/nv2a/pgraph/gl'/name for name in ['ready-ff.inc','ready-ff-state.h']]
    advertised=any('ready_ff' in (root/path).read_text() for path in [
        'hw/xbox/nv2a/pgraph/gl/renderer.h','hw/xbox/nv2a/pgraph/gl/shaders.c'])
    present=[p.is_file() for p in runtime]
    if not any(present) and not advertised:
        return 'historical'
    if not all(present):
        raise ValueError('Advertised ready-FF implementation is incomplete')
    if 'GL_READY_FF_STAGE_COUNT' not in runtime[1].read_text():
        raise ValueError('Ready-FF stage contract is missing')
    fixtures=['test-gl-ready-ff-owners.py','test-gl-ready-ff-owners.c',
              'test-gl-ready-ff-source.py','test-gl-ready-ff-source.c',
              'test-gl-ready-ff-unlit.py']
    for name in fixtures:
        if not (root/'libretro/tests'/name).is_file():
            raise ValueError('Selected ready-FF revision has no fixture: '+name)
    return 'present'

def native_fragment_scope(root, introduced=None):
    root=Path(root)
    files=sorted(p for p in (root/'hw/xbox/nv2a/pgraph').rglob('*') if p.suffix in ('.c','.h','.inc'))
    sources=[p.read_text(encoding='utf-8') for p in files]
    advertised=any('vk_fragment_' in text or 'waiting_fragment' in text for text in sources)
    fixtures=[root/'libretro/tests'/name for name in ['test-vk-native-fragment-worker.py','test-vk-native-fragment-worker.c']]
    present=[p.is_file() for p in fixtures]
    if not advertised and not any(present):
        if introduced is None:
            history=subprocess.run(['git','log','-1','--format=%H','--','libretro/tests/test-vk-native-fragment-worker.py','libretro/tests/test-vk-native-fragment-worker.c'],cwd=root,capture_output=True,text=True)
            if history.returncode:
                raise ValueError('Cannot establish historical native fragment scope')
            introduced=bool(history.stdout.strip())
        if introduced:
            raise ValueError('Previously introduced native fragment implementation/coverage removed')
        return 'historical'
    if not advertised or not all(present):
        raise ValueError('Native fragment implementation or introduced fixtures are incomplete')
    source='\n'.join(sources)
    if not all(token in source for token in ['vk_fragment_service','VK_FRAGMENT_DEMAND_DRAW','vk_pre_fragment_lookup']):
        raise ValueError('Native fragment runtime contract is incomplete')
    return 'present'

def native_adoption_scope(root, introduced=None):
    root=Path(root)
    files=sorted(p for p in (root/'hw/xbox/nv2a/pgraph').rglob('*') if p.suffix in ('.c','.h','.inc'))
    source='\n'.join(p.read_text(encoding='utf-8') for p in files)
    advertised=any(token in source for token in ['vk_pre_take_prepared','pgraph_vk_prepare_shader_object_metadata','pgraph_vk_service_native_fragments'])
    marker=root/'libretro/tests/test-vk-native-ready-adopt.py'
    if not advertised and not marker.exists():
        if introduced is None:
            history=subprocess.run(['git','log','-1','--format=%H','--','libretro/tests/test-vk-native-ready-adopt.py'],cwd=root,capture_output=True,text=True)
            if history.returncode:raise ValueError('Cannot establish historical native adoption scope')
            introduced=bool(history.stdout.strip())
        if introduced:raise ValueError('Previously introduced native adoption implementation/coverage removed')
        return 'historical'
    if not advertised or not marker.is_file():raise ValueError('Native adoption implementation/fixture incomplete')
    for token in ['vk_pre_take_prepared','pgraph_vk_prepare_shader_object_metadata','pgraph_vk_install_shader_object_metadata','pgraph_vk_discard_shader_object_metadata','pgraph_vk_service_native_fragments','vk_pre_fragment_for_key']:
        if token not in source:raise ValueError('Native adoption runtime contract missing: '+token)
    return 'present'

if __name__=='__main__':
    select=native_fragment_scope if len(sys.argv)>2 and sys.argv[2]=='native-fragment' else ready_ff_scope
    print(select(Path(sys.argv[1]).resolve()))
