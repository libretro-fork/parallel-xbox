# SPDX-License-Identifier: GPL-2.0-or-later
"""Production camera plans and mapped code writes; optional private original XBE."""
from pathlib import Path
import os, re, shlex, subprocess, sys, tempfile
root = Path(sys.argv[1]).resolve()
cc = shlex.split(sys.argv[2] if len(sys.argv) > 2 else 'cc')
runner = shlex.split(os.environ.get('DOA3_CAMERA_RUNNER', ''))
flags = shlex.split(os.environ.get('DOA3_CAMERA_CFLAGS', '-fsanitize=undefined -fsanitize-undefined-trap-on-error'))
s = (root / 'xemu-xbe.c').read_text()
a = s.index('enum { DOA3_FPS_RANGES')
b = s.index('static bool doa3_guest_read', a)
decl = s[a:b]

def function(name):
    m = re.search('^(?:static )?(?:void|bool) ' + name + '\\([^;{]*\\)\\s*\\{', s, re.M)
    assert m, name
    end = s.index('{', m.start()) + 1
    depth = 1
    while depth:
        depth += (s[end] == '{') - (s[end] == '}')
        end += 1
    return s[m.start():end]
header = (root / 'patches/doa3/xemu-doa3-camera.h').read_text()
extras=s[s.index('#define DOA3_WAVE_PAGES'):s.index('bool xemu_doa3_apply_fps')]
fixture = Path(__file__).with_suffix('.c').read_text().replace('/* DECLARATIONS */', decl).replace('/* PRODUCTION */', function('doa3_guest_write')+'\n'+extras+'\n'+function('doa3_read_ram')+'\n'+function('xemu_doa3_apply_fps')+'\n'+function('xemu_doa3_get_timed_camera'))
with tempfile.TemporaryDirectory(prefix='doa3-camera-') as tmp:
    tmp = Path(tmp)
    test = tmp / 'test.c'
    exe = tmp / 'test.exe'
    test.write_text(fixture)
    (tmp / 'xemu-doa3-fps.h').write_text((root / 'patches/doa3/xemu-doa3-fps.h').read_text())
    (tmp / 'xemu-doa3-camera.h').write_text(header)
    command = cc + ['-I', str(root), '-I', str(root / 'patches/doa3'), '-std=c11', '-O2', '-Wall', '-Wextra', '-Werror', '-Wno-unused-parameter', '-Wno-unused-function', *flags, str(test), '-o', str(exe)]
    subprocess.run(command, check=True)
    subprocess.run(runner + [str(exe)] + sys.argv[3:], check=True, timeout=60)
    mutations = {'wrong-title-profile': ('header', 'if (state != 1) {', 'if (state != 1 && state != 2) {'),
     'wrong-intro-profile': ('header', 'script == 0x24f6e4', 'script == 0x24f6e0'),
     'wrong-mode3-contract': ('header', 'flags[3] != 3', 'flags[3] != 4'),
     'cross-scene-profile': ('header', '*active = script == 0x24f6e4;', '*active = script == 0x24f6e4 || script == 0x259eb0;'),
     'lost-code-invalidation': ('wrapper', 'if (memory->code[i]) {', 'if (false) {'),
     'lost-restore': ('header',
                      'uint32_t next = enable ? DOA3_CAMERA_HALF : DOA3_CAMERA_ORIGINAL;',
                      'uint32_t next = DOA3_CAMERA_HALF;'),
     'lost-period-rebase': ('header',
                            'unsigned next = value ? (enable ? 2 : 1) : 0;',
                            'unsigned next = value ? 1 : 0;'),
     'lost-battle-script-profile': ('header', '    *active = true;', '    *active = false;'),
     'premature-endpoint': ('header',
                            'uint8_t target = enable ? 0xeb : 0x7e;',
                            'uint8_t target = 0x7e;'),
     'partial-operand-adoption': ('header', '(i && value != current)', 'false')}
    for name, (where, old, new) in mutations.items():
        text = header if where == 'header' else fixture
        assert text.count(old) == 1, (name, old)
        (tmp / 'xemu-doa3-camera.h').write_text(header.replace(old, new) if where == 'header' else header)
        test.write_text(fixture.replace(old, new) if where == 'wrapper' else fixture)
        subprocess.run(command, check=True)
        result = subprocess.run(runner + [str(exe)], capture_output=True, timeout=60)
        assert result.returncode and b'assert' in result.stderr.lower(), (name, result.stdout, result.stderr)
        print('Negative camera control rejected:', name)
