#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Execute owned locomotion x86 helpers without game bytes or a 32-bit runtime."""
import os
import re
import shlex
import subprocess
import tempfile
from pathlib import Path
root = Path(__file__).resolve().parents[2]
header = (root / 'patches/doa3/xemu-doa3-locomotion-code.h').read_text()
blocks = re.findall(r'\{(0x[0-9a-f]+), (\d+), \{([^}]+)\}\}',
                    header.split('doa3_locomotion_helpers[] = {')[1].split('\n};')[0])
assert len(blocks) == 169
arrays, installs = [], []
for i, (address, size, data) in enumerate(blocks):
    assert len(data.split(",")) == int(size)
    arrays.append(f'static const unsigned char helper{i}[]={{{data}}};')
    installs.append(f'copy({address},helper{i},sizeof(helper{i}));')
source = Path(__file__).with_suffix('.c').read_text()
source = source.replace('/* HELPERS */', '\n'.join(arrays))
source = source.replace('/* INSTALL */', '\n'.join(installs))
compiler = shlex.split(os.environ.get('LOCOMOTION_EXEC_CC', 'cc'))
runner = shlex.split(os.environ.get('LOCOMOTION_EXEC_RUNNER', ''))

def execute(code, label, expected):
    with tempfile.TemporaryDirectory(prefix='doa3-locomotion-') as td:
        c, executable = Path(td)/'test.c', Path(td)/'test'
        c.write_text(code)
        subprocess.run(compiler + ['-m32', '-nostdlib', '-ffreestanding', '-fno-builtin',
                        '-fno-stack-protector', '-fno-pie', '-no-pie', '-O1', '-Wall',
                        '-Wextra', '-Werror', '-Wl,-e,_start', str(c), '-o', str(executable)], check=True)
        result = subprocess.run(runner + [str(executable)], capture_output=True, text=True, timeout=30)
        if expected:
            assert result.returncode == 0, result.stdout + result.stderr
            print(result.stdout.strip())
        else:
            assert result.returncode != 0, 'Negative control survived: ' + label
            print('Negative locomotion execution control rejected:', label)

execute(source, 'production', True)
for label, before, after in [
    ('wrong-terminal-bias', '0xd8, 0x25, 0x54, 0xd5, 0x1e', '0xd8, 0x05, 0x54, 0xd5, 0x1e'),
    ('lost-sampler-copy', '0xdd, 0xd9, 0xdd, 0xd9', '0xdd, 0xd9, 0x90, 0x90'),
    ('wrong-repeat-carry', '0xd8, 0x81, 0xcc, 0xb8, 0x4b', '0xd8, 0xa1, 0xcc, 0xb8, 0x4b'),
    ('lost-repeat-provenance', '0xf4, 0xad, 0x4b, 0x00, 0xfe', '0xf4, 0xad, 0x4b, 0x00, 0x00'),
    ('lost-scene-guard', '0x70, 0x0b, 0x48, 0x00, 0x01', '0x70, 0x0b, 0x48, 0x00, 0x00'),
]:
    mutation = source.replace(before, after)
    assert mutation != source, label
    execute(mutation, label, False)
