#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Asset-free retained-slot metadata layout/context controls."""
import os, shlex, subprocess, tempfile
from pathlib import Path
here=Path(__file__).resolve().parent
root=here.parent.parent
with tempfile.TemporaryDirectory() as temporary:
    exe=Path(temporary)/'retain-meta'
    subprocess.run(shlex.split(os.environ.get('CC','cc'))+['-O2','-Wall','-Wextra','-Werror','-I',str(root),str(here/'test-doa3-retain-meta.c'),'-o',str(exe)],check=True)
    subprocess.run(shlex.split(os.environ.get('TEST_RUNNER',''))+[str(exe)],check=True)
