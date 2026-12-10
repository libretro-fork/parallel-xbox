# SPDX-License-Identifier: GPL-2.0-or-later
"""Compile the production TB-exit path against active and proven-idle guests."""
from pathlib import Path
import os
import re
import subprocess
import sys
import tempfile

repo = Path(sys.argv[1]).resolve()
cc = sys.argv[2] if len(sys.argv) > 2 else 'cc'
s = (repo / 'accel/tcg/cpu-exec.c').read_text()
a = s.index('static inline void cpu_loop_exec_tb(')
b = s.index('/* main execution loop */', a)
code = Path(__file__).with_suffix('.c').read_text().replace('/* PRODUCTION */', s[a:b])
tb=(repo/'include/exec/translation-block.h').read_text()
flags='\n'.join(re.search(r'^#define '+name+r'\s+0x[0-9a-fA-F]+',tb,re.M)[0] for name in ['CF_COUNT_MASK','CF_INVALID'])
a=tb.index('static inline uint32_t tb_cflags(');b=tb.index('\n}',a)+2
code=code.replace('/* TB FLAGS */',flags).replace('/* TB ACCESSOR */',tb[a:b])
env = os.environ.copy()
env['PATH'] = str(Path(cc).resolve().parent) + os.pathsep + env.get('PATH', '')
with tempfile.TemporaryDirectory(prefix='quiet-progress-') as directory:
    tmp = Path(directory)
    (tmp / 'test.c').write_text(code)
    binary = tmp / ('test.exe' if os.name == 'nt' else 'test')
    subprocess.run([cc, '-std=gnu11', '-O2', '-Wall', '-Wextra', '-Werror',
                    '-fsanitize=address,undefined', '-fsanitize-undefined-trap-on-error',
                    str(tmp / 'test.c'), '-o', str(binary)], env=env, check=True)
    subprocess.run([str(binary)], env=env, check=True, timeout=30)
    mutants={
        'invalid-flag-propagated':code.replace('CF_COUNT_MASK | CF_INVALID','CF_COUNT_MASK'),
        'wrong-count-field':code.replace('#define CF_COUNT_MASK    0x000001ff','#define CF_COUNT_MASK    0x0000ffff'),
    }
    for name,text in mutants.items():
        assert text!=code,name;(tmp/'test.c').write_text(text)
        subprocess.run([cc,'-std=gnu11','-O2','-Wall','-Wextra','-Werror',
                        '-fsanitize=address,undefined','-fsanitize-undefined-trap-on-error',
                        str(tmp/'test.c'),'-o',str(binary)],env=env,check=True)
        result=subprocess.run([str(binary)],env=env,capture_output=True,timeout=30)
        assert result.returncode!=0,name
        print('Rejected quiet-progress adapter control:',name,flush=True)
