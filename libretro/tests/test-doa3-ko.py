#!/usr/bin/env python3
import argparse,os,shlex,subprocess,tempfile
from pathlib import Path
p=argparse.ArgumentParser();p.add_argument('--xbe',type=Path);a=p.parse_args()
with tempfile.TemporaryDirectory()as d:
 exe=Path(d)/'test';subprocess.run(shlex.split(os.environ.get('KO_CC','cc'))+['-std=c11','-O1','-Wall','-Wextra','-Werror','-Wno-unused-function',str(Path(__file__).with_suffix('.c')),'-o',str(exe)],check=True);subprocess.run(shlex.split(os.environ.get('KO_RUNNER',''))+[str(exe)]+([str(a.xbe)]if a.xbe else[]),check=True)
