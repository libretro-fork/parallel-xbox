#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Prove missing cloth checkpoint canonicalization refuses the complete image."""
import argparse,os,shlex,subprocess,tempfile
from pathlib import Path
p=argparse.ArgumentParser(description=__doc__);p.add_argument('--ram',type=Path,nargs='+',required=True);a=p.parse_args()
source=Path(__file__).with_name('test-doa3-adoption.c');cc=shlex.split(os.environ.get('CC','cc'));flags=shlex.split(os.environ.get('CFLAGS',''))
with tempfile.TemporaryDirectory(prefix='doa3-adoption-cloth-')as d:
 exe=Path(d)/('negative.exe'if os.name=='nt'else'negative')
 subprocess.run(cc+['-std=c11','-O2','-Wall','-Wextra','-Werror','-Wno-unused-function',*flags,'-DDOA3_CLOTH_UNCANONICAL_NEGATIVE',str(source),'-o',str(exe)],check=True)
 for ram in a.ram:subprocess.run(shlex.split(os.environ.get('DOA3_STAGE_RUNNER',''))+[str(exe),str(ram.resolve())],check=True)
