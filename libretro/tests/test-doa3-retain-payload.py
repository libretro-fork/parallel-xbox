#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Pure validator checks; optional private original-native-fixup fixture.

DOA3_FIXED_RYU points to the original 7E030-fixed Ryu262 image at VA86800000.
No asset or native code bytes are embedded. The private 60-asset original-callee
execution proof is retained separately; source reconstruction never uses a
Python mirror of the fixup as its acceptance reference.
"""
import os
import shlex
import subprocess
import tempfile
from pathlib import Path
here = Path(__file__).resolve().parent
root = here.parent.parent
with tempfile.TemporaryDirectory() as temporary:
    exe = Path(temporary) / 'retain-payload'
    command = shlex.split(os.environ.get('CC', 'cc'))
    command += shlex.split(os.environ.get('CFLAGS', '-O2'))
    command += ['-Wall', '-Wextra', '-Werror', '-I', str(root),
                str(here / 'test-doa3-retain-payload.c'), '-o', str(exe)]
    subprocess.run(command, check=True)
    runner = shlex.split(os.environ.get('TEST_RUNNER', ''))
    subprocess.run(runner + [str(exe)], check=True)
    if os.environ.get('DOA3_FIXED_RYU'):
        subprocess.run(runner + [str(exe), os.environ['DOA3_FIXED_RYU']], check=True)
    else:
        print('SKIP private native-fixed payload (DOA3_FIXED_RYU unset)')
