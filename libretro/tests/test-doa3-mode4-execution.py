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
header = (root / 'patches/doa3/xemu-doa3-mode4-code.h').read_text()
blocks = re.findall(r'\{(0x[0-9a-f]+), (\d+), \{([^}]+)\}\}',
                    header.split('doa3_mode4_helpers[] = {')[1].split('\n};')[0])
assert len(blocks) == 24
reset_header = (root / 'patches/doa3/xemu-doa3-mode4-reset-code.h').read_text()
blocks += re.findall(r'\{(0x[0-9a-f]+), (\d+), \{([^}]+)\}\}',
                     reset_header.split('doa3_mode4_reset_helpers[] = {')[1].split('\n};')[0])
assert len(blocks) == 31
arrays, installs = [], []
for i, (address, size, data) in enumerate(blocks):
    assert len(data.split(",")) == int(size)
    arrays.append(f'static const unsigned char helper{i}[]={{{data}}};')
    installs.append(f'copy({address},helper{i},sizeof(helper{i}));')
source = Path(__file__).with_suffix('.c').read_text()
source = source.replace('/* HELPERS */', '\n'.join(arrays))
source = source.replace('/* INSTALL */', '\n'.join(installs))
source=source.replace('MARKER','0x73451').replace('PRODUCER','0x886a1').replace('COUNTER','0x7cf81')
source=source.replace('RESET',blocks[24][0])
compiler = shlex.split(os.environ.get('MODE4_EXEC_CC', 'cc'))
runner = shlex.split(os.environ.get('MODE4_EXEC_RUNNER', ''))

def execute(code, label, expected):
    with tempfile.TemporaryDirectory(prefix='doa3-mode4-') as td:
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
            print('Negative mode4 execution control rejected:', label)

execute(source, 'production', True)

for label,before,after in [
    ('wrong120increment','0x83, 0xc2, 0x02','0x83, 0xc2, 0x05'),
    ('wrongdurationunits','0x6b, 0xc9, 0x06','0x6b, 0xc9, 0x03'),
    ('lostmaskscope','0x0f, 0x92, 0xc0','0x0f, 0x93, 0xc0'),
    ('wrongresetunits','0xc7, 0x85, 0xfc, 0x07, 0x00, 0x00, 0x06','0xc7, 0x85, 0xfc, 0x07, 0x00, 0x00, 0x01'),
]:
    mutated=source.replace(before,after)
    assert mutated!=source,label
    execute(mutated,label,False)
