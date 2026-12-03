#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Whole-profile test; --xbe adds every original source/payload fault and bank controls."""
import argparse,os,shlex,subprocess,tempfile
from pathlib import Path
p=argparse.ArgumentParser(description=__doc__);p.add_argument('--xbe',type=Path);args=p.parse_args()
with tempfile.TemporaryDirectory(prefix='doa3-oscillator-')as d:
 exe=Path(d)/('test.exe'if os.name=='nt'else'test')
 cc=shlex.split(os.environ.get('CC','cc'))+['-std=c11','-O1','-Wall','-Wextra','-Werror','-Wno-unused-function']+shlex.split(os.environ.get('CFLAGS',''))
 subprocess.run(cc+[str(Path(__file__).with_suffix('.c')),'-o',str(exe)],check=True)
 subprocess.run(shlex.split(os.environ.get('DOA3_STAGE_RUNNER',''))+[str(exe)]+([str(args.xbe.resolve())]if args.xbe else[]),check=True)
