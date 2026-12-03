#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Portable locomotion plan and ownership fixture."""
import os
import shlex
import subprocess
import tempfile
from pathlib import Path
root=Path(__file__).resolve().parents[2]
with tempfile.TemporaryDirectory(prefix='doa3-locomotion-plan-') as td:
    exe=Path(td)/'test'
    subprocess.run(shlex.split(os.environ.get('CC','cc'))+shlex.split(os.environ.get('CFLAGS',''))+
                   ['-std=c11','-O1','-Wall','-Wextra','-Werror','-Wno-unused-function','-I',str(root),'-I',str(root/'patches/doa3'),str(Path(__file__).with_suffix('.c')),'-lm','-o',str(exe)],check=True)
    subprocess.run(shlex.split(os.environ.get('TEST_RUNNER',''))+[str(exe)],check=True)
