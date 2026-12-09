#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Asset-free v4 retained-motion codec and unchanged legacy v1/v2 regression tests."""
import os
import shlex
import subprocess
import tempfile
from pathlib import Path
here = Path(__file__).resolve().parent
root = here.parent.parent
cc = shlex.split(os.environ.get('CC', 'cc'))
runner = shlex.split(os.environ.get('TEST_RUNNER', ''))
with tempfile.TemporaryDirectory() as temporary:
    for name in ('test-doa3-retain-state', 'test-doa3-motion-state', 'test-doa3-expansion-state'):
        exe = Path(temporary) / name
        subprocess.run(cc + ['-O2', '-Wall', '-Wextra', '-Werror', '-I', str(root),
                            str(here / (name + '.c')), '-o', str(exe)], check=True)
        subprocess.run(runner + [str(exe)], check=True)
