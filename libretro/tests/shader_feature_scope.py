# SPDX-License-Identifier: GPL-2.0-or-later
"""Select introduced feature contracts without forgiving broken advertised coverage."""
from pathlib import Path
import subprocess
import sys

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

def prepared_clear_scope(root):
    root = Path(root)
    tests = root / 'libretro/tests'
    introduced = [tests / name for name in (
        'test-vk-prepared-clear-owners.py', 'test-vk-prepared-clear-owners.c',
        'test-vulkan-prepared-clear.py', 'test-vulkan-prepared-clear.h')]
    runtime = root / 'hw/xbox/nv2a/pgraph/vk'
    # Scope is not tied to draw.c: moving a selector cannot turn coverage off.
    advertised = any(any(token in path.read_text(encoding='utf-8') for token in (
        'clear_ready', 'create_clear_object', 'shader_objects_bind_clear'))
        for path in runtime.rglob('*') if path.suffix in ('.c', '.h', '.inc'))
    if not advertised and not any(path.is_file() for path in introduced):
        if (root/'.git').exists():
            previous = subprocess.check_output(
                ['git', 'log', '-1', '--format=%H', '--',
                 'libretro/tests/test-vulkan-prepared-clear.py'], cwd=root, text=True)
            if previous.strip():
                raise ValueError('Introduced prepared-clear coverage was removed')
        return 'historical'
    if not advertised:
        raise ValueError('Prepared-clear fixtures remain without their runtime contract')
    for path in [*introduced, tests/'test-vulkan-masked-clear.py',
                 tests/'test-vulkan-masked-clear.c']:
        if not path.is_file():
            raise ValueError('Selected prepared-clear revision has no fixture: '+path.name)
    return 'present'

if __name__=='__main__':
    root = Path(sys.argv[1]).resolve()
    feature = sys.argv[2] if len(sys.argv) > 2 else 'ready-ff'
    if feature == 'ready-ff':
        print(ready_ff_scope(root))
    elif feature == 'prepared-clear':
        print(prepared_clear_scope(root))
    else:
        raise ValueError('Unknown shader feature scope: '+feature)
