#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Validate guarded startup planning and execute the tester's original i386 body.

DOA3_XBE must name a privately owned original USA executable. Game bytes are
created only in a temporary fixture; none are distributed with these tests.
"""
import os,shlex,struct,subprocess,tempfile
from pathlib import Path
here=Path(__file__).resolve().parent
xbe=os.environ.get('DOA3_XBE')
if not xbe:
    raise SystemExit('Set DOA3_XBE to the original USA executable for this source test')
b=Path(xbe).read_bytes();u=lambda o:struct.unpack_from('<I',b,o)[0]
secs=[struct.unpack_from('<6I',b,u(0x120)-u(0x104)+i*56)for i in range(u(0x11c))]
def get(a,n):
    for _,v,vs,r,sz,_ in secs:
        if v<=a and a+n<=v+sz:return b[r+a-v:r+a-v+n]
    raise ValueError(hex(a))
cc=shlex.split(os.environ.get('STARTUP_CC','cc'))
guestcc=shlex.split(os.environ.get('STARTUP_GUEST_CC','cc'))
with tempfile.TemporaryDirectory()as t:
    p=Path(t);host=p/'host';guest=p/'guest';fixture=p/'fixture.h'
    subprocess.run(cc+['-O2','-Wall','-Wextra','-Werror',str(here/'test-doa3-startup-dvd.c'),'-o',str(host)],check=True)
    subprocess.run([str(host),xbe],check=True)
    fixture.write_text('\n'.join('static const unsigned char '+name+'[]={'+','.join(hex(x)for x in data)+'};'for name,data in [('launch',get(0x843d6,14)),('startup',get(0x9c840,0x235)),('checker',get(0x9d940,0x1f6)),('getter',get(0x9db30,6)),('helper',bytes.fromhex('6a0058a3a0565e00c3'))]))
    subprocess.run(guestcc+['-m32','-O2','-Wall','-Wextra','-Werror','-nostdlib','-static','-fno-pie','-no-pie','-fno-builtin','-fno-stack-protector','-DDOA3_STARTUP_FIXTURE="'+str(fixture)+'"',str(here/'test-doa3-startup-dvd-guest.c'),'-o',str(guest)],check=True)
    subprocess.run(shlex.split(os.environ.get('STARTUP_GUEST_RUNNER',''))+[str(guest)],check=True)
    print('PASS original i386 startup+checker: missing/present cache metadata,3DVDmounts,no worker or deletes')
