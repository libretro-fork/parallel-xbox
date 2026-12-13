#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Original i386 common/gallery movie skip and native teardown source execution.

Uses the privately owned qualified USA executable. Decoder/OS/D3D calls are
stubbed; this is not physical playback, frame presentation or AV qualification.
"""
import hashlib
import mmap
import os
from pathlib import Path
import shlex
import shutil
import struct
import subprocess
import tempfile
try:
    import resource
    resource.setrlimit(resource.RLIMIT_CORE, (0, 0))
except ImportError:
    pass
here = Path(__file__).resolve().parent
helper_a = bytes.fromhex('0f b6 15 2e 93 db 00 83 fa 03 77 3d eb 12')
helper_b = bytes.fromhex('6b d2 78 f6 82 a8 19 d2 00 10 74 1d eb 15')
helper_c = bytes.fromhex('b8 07 00 00 00 c3 e9')+struct.pack('<i',0x17cde0-0x3347c0)
script_call = b'\xe8'+struct.pack('<i',0x334772-0x18839c)
independent=helper_a+helper_b+helper_c+bytes((0x0f,0x30))+script_call
with tempfile.TemporaryDirectory() as temporary:
    p=Path(temporary); emitter=p/'sites.c'; exe=p/'sites'
    emitter.write_text('#include <stdio.h>\n#include "'+str(here.parent.parent/'patches/ngb/xemu-ngb-fast-io.h')+'"\n'
        'int main(void){ const unsigned a[]={0x334772,0x334792,0x3347b5,0x16b013,0x17b3ff,0x188397};'
        'for(unsigned j=0;j<6;j++){unsigned found=0;for(unsigned i=0;i<NGB_FAST_IO_SITES;i++)'
        'if(ngb_fast_io_sites[i].address==a[j]){if(fwrite(ngb_fast_io_sites[i].owned,1,ngb_fast_io_sites[i].size,stdout)!=ngb_fast_io_sites[i].size)return 2;found++;}'
        'if(found!=1)return 3;}return 0;}')
    subprocess.run(shlex.split(os.environ.get('NGB_HOST_CC','cc'))+shlex.split(os.environ.get('NGB_HOST_CFLAGS','-O2'))+
        ['-Wall','-Wextra','-Werror',str(emitter),'-o',str(exe)],check=True)
    if subprocess.check_output([str(exe)])!=independent:
        raise AssertionError('Public production movie sites differ from independent recipe')
    print('PASS public NGB movie production site bytes against independent recipe')
    if shutil.which('nasm'):
        packed=p/'helpers.bin'
        subprocess.run(['nasm','-f','bin','-o',str(packed),str(here.parent.parent/'patches/ngb/xemu-ngb-movie-skip.asm')],check=True)
        if packed.read_bytes()!=helper_a+helper_b+helper_c:
            raise AssertionError('Reviewable NASM helpers differ from independent recipe')
        print('PASS public NGB movie NASM helper bytes')
    else:
        print('UNQUALIFIED NGB movie NASM assembly check: nasm unavailable')
path = os.environ.get('NGB_XBE')
if not path:
    print('UNQUALIFIED private NGB movie source execution: set NGB_XBE')
    raise SystemExit(0)
with Path(path).open('rb') as source, mmap.mmap(source.fileno(),0,access=mmap.ACCESS_READ) as b:
    if hashlib.sha256(b).hexdigest() != '5fa3997b0d518a9db3867ca6ae2942c99e5349fd138f536ff56772e1a0202200':
        raise SystemExit('UNQUALIFIED NGB movie source revision')
    u = lambda o: struct.unpack_from('<I',b,o)[0]
    sections = [struct.unpack_from('<6I',b,u(0x120)-u(0x104)+i*56) for i in range(u(0x11c))]
    def get(a,n):
        for _,va,_,raw,size,_ in sections:
            if va<=a and a+n<=va+size:return b[raw+a-va:raw+a-va+n]
        raise ValueError(hex(a))
    helper_a = bytes.fromhex('0f b6 15 2e 93 db 00 83 fa 03 77 3d eb 12')
    helper_b = bytes.fromhex('6b d2 78 f6 82 a8 19 d2 00 10 74 1d eb 15')
    helper_c = bytes.fromhex('b8 07 00 00 00 c3 e9')+struct.pack('<i',0x17cde0-0x3347c0)
    script_call = b'\xe8'+struct.pack('<i',0x334772-0x18839c)
    arrays = [('helper_a',helper_a),('helper_b',helper_b),('helper_c',helper_c),('script_call',script_call),
              ('script_loop',get(0x188370,0x3f)),('event_parser',get(0x17cde0,0x984)),
              ('event_table',get(0x42a354,24)),('event_pointer',get(0x42a5a4,4)),
              ('main_loop',get(0x16afbe,0x1a6)),('context_gate',get(0x16ad40,0x32)),
              ('context_return',get(0x16b204,8)),('frame_wrapper',get(0x19a7d0,0xe0)),
              ('finish_wrapper',get(0x19a8b0,0x98)),('frame_status',get(0x31da50,0x183)),
              ('teardown',get(0x31dc50,0x181)),('edge_code',get(0x30dd80,0x17)),
              ('gallery',get(0x17b3e0,0x37)),('gallery_return',get(0x17b506,5))]
with tempfile.TemporaryDirectory() as temporary:
    p=Path(temporary);fixture=p/'fixture.h';exe=p/'guest'
    published=p/'production-plan.bin';host=p/'planner'
    host_cc=shlex.split(os.environ.get('NGB_HOST_CC','cc'))
    host_flags=shlex.split(os.environ.get('NGB_HOST_CFLAGS','-O2'))
    subprocess.run(host_cc+host_flags+['-Wall','-Wextra','-Werror',
        str(here/'test-ngb-fast-io.c'),'-o',str(host)],check=True)
    subprocess.run([str(host),path,str(published)],check=True,timeout=60)
    independent=helper_a+helper_b+helper_c+bytes((0x0f,0x30))+script_call
    if published.read_bytes()[28:]!=independent:
        raise AssertionError('Production movie plan differs from independently assembled source fixture')
    fixture.write_text('\n'.join('static const unsigned char '+name+'[]={'+','.join(hex(x) for x in data)+'};' for name,data in arrays))
    subprocess.run(shlex.split(os.environ.get('NGB_GUEST_CC','cc'))+[
        '-m32','-O2','-Wall','-Wextra','-Werror','-nostdlib','-static','-fno-pie','-no-pie',
        '-fno-builtin','-fno-stack-protector','-DNGB_MOVIE_FIXTURE="'+str(fixture)+'"',
        str(here/'test-ngb-movie-skip-guest.c'),'-o',str(exe)],check=True)
    subprocess.run(shlex.split(os.environ.get('NGB_GUEST_RUNNER',''))+[str(exe)],check=True,timeout=30)
    print('PASS original i386 NGB common/gallery/scripted: first-watch Start edge, four ports, held/launch input, native 90/180 gates, EOF/error, pending owners and native ordered teardown; OFF controls')
    print('UNQUALIFIED: effect-object FMV Start extension (native behavior retained); full playback/AV/physical-GPU qualification')
