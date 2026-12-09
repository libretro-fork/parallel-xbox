#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""CPU transport/lifecycle controls; real owner/source proof is separate."""
from pathlib import Path
import os,shlex,subprocess,tempfile
root=Path(__file__).resolve().parents[2]
cc=shlex.split(os.environ.get('CC','cc'))
flags=shlex.split(os.environ.get('CFLAGS','-fsanitize=address,undefined -fno-sanitize-recover=all'))
with tempfile.TemporaryDirectory() as work:
    exe=Path(work)/'motion'
    subprocess.run(cc+['-std=c11','-O2','-Wall','-Wextra','-Werror','-I'+str(root),*flags,
        str(root/'libretro/tests/test-doa3-motion-runtime.c'),'-o',str(exe)],check=True)
    subprocess.run([str(exe)],check=True,timeout=120)
