#!/usr/bin/env python3
"""Bounded exact-sixth camera planner; optional private original USA executable."""
import argparse,os,shlex,subprocess,tempfile
from pathlib import Path
p=argparse.ArgumentParser();p.add_argument('--xbe',type=Path);a=p.parse_args()
root=Path(__file__).resolve().parents[2]
with tempfile.TemporaryDirectory() as td:
 exe=Path(td)/'test'
 subprocess.run(shlex.split(os.environ.get('MODE4_CC','cc'))+['-std=c11','-O1','-g','-Wall','-Wextra','-Werror','-Wno-unused-function',str(Path(__file__).with_suffix('.c')),'-o',str(exe)],check=True)
 subprocess.run(shlex.split(os.environ.get('MODE4_RUNNER',''))+[str(exe)]+([str(a.xbe)]if a.xbe else []),check=True)
