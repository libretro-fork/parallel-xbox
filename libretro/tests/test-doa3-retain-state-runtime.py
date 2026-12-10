#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Compile actual state coordinator with bounded migration/device adapters."""
from pathlib import Path
import os,re,shlex,subprocess,tempfile
try:
    import resource
    resource.setrlimit(resource.RLIMIT_CORE,(0,0))
except ImportError:
    pass
root=Path(__file__).resolve().parents[2]
cc=shlex.split(os.environ.get('CC','cc'))
flags=shlex.split(os.environ.get('CFLAGS','-fsanitize=address,undefined -fno-sanitize-recover=all'))
source=(root/'ui/libretro-state.c').read_text()
with tempfile.TemporaryDirectory() as work:
    work=Path(work)
    (work/'libretro-state-actual.inc').write_text(re.sub(r'^#include [^\n]+\n','',source,flags=re.M))
    exe=work/'retain-state'
    subprocess.run(cc+['-std=gnu11','-O2','-Wall','-Wextra','-Werror','-I'+str(root),'-I'+str(work),*flags,
        str(root/'libretro/tests/test-doa3-retain-state-runtime.c'),'-o',str(exe)],check=True)
    subprocess.run([str(exe)],check=True,timeout=60)

    if os.environ.get('DOA3_STATE_MUTANTS')=='1':
        mutants={
            'omit-ready-save-pending':source.replace('if (xemu_doa3_ready_motion_pending()) {','if (false) {',1),
            'omit-ready-load-pending':source[:source.index('bool lr_state_load(')]+source[source.index('bool lr_state_load('):].replace('if (xemu_doa3_ready_motion_pending()) {','if (false) {',1),
            'omit-pending':source.replace(' || xemu_doa3_retain_pending()',''),
            'omit-save-validation':source.replace('if (!xemu_doa3_retain_save_validate())','if (false)'),
            'omit-restore-validation':source.replace('else if (!xemu_doa3_retain_restore_validate())','else if (false)'),
            'wrong-v4-typed-restore':source.replace('retained_layout ? xemu_doa3_motion_restore_retained(&motion)',
                                                  'retained_layout ? xemu_doa3_motion_restore(&motion)'),
            'wrong-v3-typed-restore':source.replace('motion_layout ? xemu_doa3_motion_restore(&motion)',
                                                  'motion_layout ? xemu_doa3_motion_restore_retained(&motion)'),
            'resume-invalid-payload':source.replace('ret=-EINVAL;post_load_valid=false;\n        } else if ((motion_layout || configured)',
                                                   'ret=-EINVAL;post_load_valid=true;\n        } else if ((motion_layout || configured)')}
        for name,mutant in mutants.items():
            assert mutant!=source,name
            (work/'libretro-state-actual.inc').write_text(re.sub(r'^#include [^\n]+\n','',mutant,flags=re.M))
            subprocess.run(cc+['-std=gnu11','-O2','-Wall','-Wextra','-Werror','-I'+str(root),'-I'+str(work),*flags,
                str(root/'libretro/tests/test-doa3-retain-state-runtime.c'),'-o',str(exe)],check=True)
            result=subprocess.run([str(exe)],stdout=subprocess.PIPE,stderr=subprocess.STDOUT)
            assert result.returncode!=0,name
            print('PASS rejected state transport mutant:',name)
