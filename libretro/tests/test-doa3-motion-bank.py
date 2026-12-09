#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Pure plan refusals and original i386 bank loop. Requires private DOA3_XBE."""
import os,shlex,struct,subprocess,tempfile
from pathlib import Path
here=Path(__file__).resolve().parent
xbe=os.environ.get('DOA3_XBE')
if not xbe:raise SystemExit('Set DOA3_XBE to the original USA executable')
b=Path(xbe).read_bytes();u=lambda o:struct.unpack_from('<I',b,o)[0]
secs=[struct.unpack_from('<6I',b,u(0x120)-u(0x104)+i*56)for i in range(u(0x11c))]
def get(a,n):
 for _,v,vs,r,sz,_ in secs:
  if v<=a and a+n<=v+sz:return b[r+a-v:r+a-v+n]
 raise ValueError(hex(a))
cc=shlex.split(os.environ.get('MOTION_CC','cc'))
guestcc=shlex.split(os.environ.get('MOTION_GUEST_CC','cc'))
with tempfile.TemporaryDirectory()as t:
 p=Path(t);host=p/'host';guest=p/'guest';packet=p/'helper.bin';fixture=p/'fixture.h'
 subprocess.run(cc+['-O2','-Wall','-Wextra','-Werror',str(here/'test-doa3-motion-bank.c'),'-o',str(host)],check=True)
 subprocess.run([str(host),xbe,str(packet)],check=True)
 fixture.write_text('\n'.join('static const unsigned char '+name+'[]={'+','.join(hex(x)for x in data)+'};'for name,data in [('bank_loop',get(0x81c9e,0x58)),('helper',packet.read_bytes())]))
 subprocess.run(guestcc+['-m32','-O2','-Wall','-Wextra','-Werror','-nostdlib','-static','-fno-pie','-no-pie','-fno-builtin','-fno-stack-protector','-DDOA3_MOTION_FIXTURE="'+str(fixture)+'"',str(here/'test-doa3-motion-bank-guest.c'),'-o',str(guest)],check=True)
 subprocess.run(shlex.split(os.environ.get('MOTION_GUEST_RUNNER',''))+[str(guest)],check=True)
 print('PASS original i386 four-bank loop: allocation reduction, unchanged lower partitions, four distinct upper arenas')
