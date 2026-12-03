#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Asset-free x86 gate checks; optional original private RAM ownership checks."""
import argparse,os,shlex,subprocess,sys,tempfile
from pathlib import Path
p=argparse.ArgumentParser(description=__doc__);p.add_argument('--ram',type=Path,nargs='*',default=[]);a=p.parse_args()
here=Path(__file__).resolve().parent
subprocess.run([sys.executable,str(here/'test-doa3-cloth-tick-execution.py')],check=True)
if a.ram:
 cc=shlex.split(os.environ.get('CC','cc'));flags=shlex.split(os.environ.get('CFLAGS',''))
 with tempfile.TemporaryDirectory()as d:
  exe=Path(d)/('host.exe'if os.name=='nt'else'host')
  subprocess.run(cc+['-std=c11','-O2','-Wall','-Wextra','-Werror','-Wno-unused-function',*flags,str(here/'test-doa3-cloth-tick.c'),'-o',str(exe)],check=True)
  subprocess.run([str(exe)]+[str(r.resolve())for r in a.ram],check=True)
else:print('Private model ownership/source checks not requested; supply --ram captures')
