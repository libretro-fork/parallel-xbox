#!/usr/bin/env python3
"""Read-only completed-frame validator and optional private original USA guards."""
import argparse,os,re,shlex,subprocess,tempfile
from pathlib import Path
p=argparse.ArgumentParser(description=__doc__);p.add_argument('--xbe',type=Path);args=p.parse_args()
root=Path(__file__).resolve().parents[2];runtime=(root/'xemu-xbe.c').read_text()
def function(name):
 m=re.search(r'^(?:static )?(?:bool|void) '+name+r'\([^;{]*\)\s*\{',runtime,re.M);assert m,name
 end=runtime.index('{',m.start())+1;depth=1
 while depth:depth+=(runtime[end]=='{')-(runtime[end]=='}');end+=1
 return runtime[m.start():end]
a=runtime.index('static bool doa3_fps_validated;');b=runtime.index('void xemu_doa3_fps_invalidate(',a)
body='\n'.join(function(n)for n in['xemu_doa3_fps_invalidate','doa3_read_ram','doa3_checkpoint_read','doa3_checkpoint_sources','xemu_doa3_checkpoint_valid'])
body=body.replace('!doa3_checkpoint_sources()', '!fixture_checkpoint_sources()')
source=Path(__file__).with_suffix('.c').read_text().replace('/* GLOBALS */',runtime[a:b]).replace('/* PRODUCTION */',body)
cc=shlex.split(os.environ.get('CC','cc'));flags=shlex.split(os.environ.get('CFLAGS',''));runner=shlex.split(os.environ.get('DOA3_CHECKPOINT_RUNNER',''))
with tempfile.TemporaryDirectory(prefix='doa3-checkpoint-')as d:
 code=Path(d)/'test.c';exe=Path(d)/'test';code.write_text(source)
 subprocess.run(cc+['-I',str(root),'-I',str(root/'patches/doa3'),'-std=c11','-O2','-Wall','-Wextra','-Werror','-Wno-unused-function','-Wno-unused-parameter',*flags,str(code),'-o',str(exe)],check=True)
 subprocess.run(runner+[str(exe)]+([str(args.xbe.resolve())]if args.xbe else[]),check=True,timeout=180)
