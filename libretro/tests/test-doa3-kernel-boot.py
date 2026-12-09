#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Asset-free upper-MM ownership parser and exact guest-stub reproduction."""
from pathlib import Path
import os, platform, re, shlex, subprocess, tempfile
root=Path(__file__).resolve().parents[2]
cc=shlex.split(os.environ.get('CC','cc'))
flags=shlex.split(os.environ.get('CFLAGS','-fsanitize=address,undefined -fno-sanitize-recover=all'))
runner=shlex.split(os.environ.get('DOA3_STAGE_RUNNER',''))
with tempfile.TemporaryDirectory() as work:
    work=Path(work)
    exe=work/'boot-test'
    subprocess.run(cc+['-std=c11','-O2','-Wall','-Wextra','-Werror','-I'+str(root),
                   *flags,str(root/'libretro/tests/test-doa3-kernel-boot.c'),'-o',str(exe)],check=True)
    subprocess.run(runner+[str(exe)],check=True,timeout=60)
    if platform.machine().lower() in ('x86_64','amd64','i386','i686'):
        assembler=shlex.split(os.environ.get('DOA3_X86_AS','as'))
        objcopy=shlex.split(os.environ.get('OBJCOPY','objcopy'))
        subprocess.run(assembler+['--32',str(root/'patches/doa3/xemu-doa3-kernel-boot.asm'),
                                  '-o',str(work/'boot.o')],check=True)
        subprocess.run(objcopy+['-O','binary','-j','.text',str(work/'boot.o'),str(work/'boot.bin')],check=True)
        h=(root/'patches/doa3/xemu-doa3-kernel-boot.h').read_text()
        body=h.split('doa3_kernel_boot_guest[]={',1)[1].split('};',1)[0]
        expected=bytes(int(v,16) for v in re.findall(r'0x([0-9a-fA-F]{2})\b',body))
        assert (work/'boot.bin').read_bytes()==expected
        print(f'PASS exact GNU-as guest bootstrap reproduction: {len(expected)} bytes')
    else:
        print('SKIP x86 assembler reproduction on this host; portable parser controls passed')
