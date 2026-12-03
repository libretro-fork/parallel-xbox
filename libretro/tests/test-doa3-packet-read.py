#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Bounded predecessor/payload reads, fresh mappings and fault propagation."""
import os,shlex,subprocess,tempfile
from pathlib import Path
with tempfile.TemporaryDirectory() as d:
 exe=Path(d)/'test';cc=shlex.split(os.environ.get('CC','cc'))
 subprocess.run(cc+['-std=c11','-O2','-Wall','-Wextra','-Werror']+shlex.split(os.environ.get('CFLAGS',''))+[str(Path(__file__).with_suffix('.c')),'-o',str(exe)],check=True)
 subprocess.run(shlex.split(os.environ.get('DOA3_STAGE_RUNNER',''))+[str(exe)],check=True)
