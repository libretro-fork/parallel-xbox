#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Execute original NGB i386 cache branches with explicit kernel/CRI stubs.

Private source qualification requires NGB_XBE and NGB_LOAD_IMG. Public mode
uses synthetic identity/intents with the actual production runtime/mapper.
This CPU source test is not a fresh-boot gameplay or loading-time measurement.
"""
import hashlib
import mmap
import os
from pathlib import Path
import shlex
import struct
import subprocess
import tempfile
try:
    import resource
    resource.setrlimit(resource.RLIMIT_CORE, (0, 0))
except ImportError:
    pass

here = Path(__file__).resolve().parent
xbe = os.environ.get('NGB_XBE')
load = os.environ.get('NGB_LOAD_IMG')
# Public CI exercises the actual mapper/runtime with explicitly synthetic inputs.
# It must never promote missing private guards/source execution to a pass.
with tempfile.TemporaryDirectory() as public_temporary:
    public = Path(public_temporary)/'public-runtime'
    public_cc = shlex.split(os.environ.get('NGB_HOST_CC', 'cc'))
    public_flags = shlex.split(os.environ.get('NGB_HOST_CFLAGS', '-O2'))
    subprocess.run(public_cc+public_flags+['-I'+str(here.parent.parent),
                   '-DNGB_RUNTIME_PUBLIC_FIXTURE','-Wall','-Wextra','-Werror',
                   str(here/'test-ngb-fast-io-runtime.c'),'-o',str(public)], check=True)
    subprocess.run([str(public)], check=True, timeout=60)
if not xbe or not load:
    print('UNQUALIFIED private NGB source guards/i386 execution: set NGB_XBE and NGB_LOAD_IMG to original USA files')
    raise SystemExit(0)
source = Path(xbe).open('rb')
b = mmap.mmap(source.fileno(), 0, access=mmap.ACCESS_READ)
metadata = Path(load).read_bytes()
if hashlib.sha256(b).hexdigest() != '5fa3997b0d518a9db3867ca6ae2942c99e5349fd138f536ff56772e1a0202200':
    raise SystemExit('Unqualified NGB_XBE source revision')
if hashlib.sha256(metadata).hexdigest() != 'bad624e85c2673c41135ec2decd4a7c7d94fb500df7f9438e750c0a74c4589e2':
    raise SystemExit('Unqualified NGB_LOAD_IMG source revision')
u = lambda o: struct.unpack_from('<I', b, o)[0]
sections = [struct.unpack_from('<6I', b, u(0x120)-u(0x104)+i*56)
            for i in range(u(0x11c))]

def get(address, size):
    for _, va, _, raw, length, _ in sections:
        if va <= address and address+size <= va+length:
            return b[raw+address-va:raw+address-va+size]
    raise ValueError(hex(address))

# Independent complete recipe: retain HDD query/removal, omit installation work.
z_copy = get(0x414460,10)
z_pointer = struct.pack('<I',0x31fb05)
done = bytes.fromhex('33 c0 c3')
with tempfile.TemporaryDirectory() as temporary:
    p = Path(temporary)
    host = p/'host'
    published = p/'published.bin'
    host_cc = shlex.split(os.environ.get('NGB_HOST_CC', 'cc'))
    host_flags = shlex.split(os.environ.get('NGB_HOST_CFLAGS', '-O2'))
    subprocess.run(host_cc+host_flags+['-Wall','-Wextra','-Werror',
                   str(here/'test-ngb-fast-io.c'),'-o',str(host)], check=True)
    subprocess.run([str(host), xbe, str(published)], check=True, timeout=60)
    runtime = p/'runtime'
    subprocess.run(host_cc+host_flags+['-I'+str(here.parent.parent),
                   '-Wall','-Wextra','-Werror',
                   str(here/'test-ngb-fast-io-runtime.c'),'-o',str(runtime)], check=True)
    subprocess.run([str(runtime), xbe], check=True, timeout=60)
    independent = z_copy+z_pointer+z_pointer+done+done+done+b'd'
    if published.read_bytes()[:len(independent)] != independent:
        raise AssertionError('Production Fast I/O recipe differs from independently assembled guest fixture')
    assert get(0x16b58a,6) == bytes.fromhex('89 1d 60 af 8d 00')
    assert published.read_bytes()[-1:] == b'\x35', 'Boot warning must store ESI, not EBX'
    fixture = p/'fixture.h'
    arrays = [('done', done),('query', get(0x31d420,0x7a)),
              ('archive_name',get(0x31c4f0,0x18)),('register_path',get(0x31fab0,0x55)),
              ('reader',get(0x31fb10,0x28c)),('select_a',get(0x303430,0x15e)),
              ('select_b',get(0x303590,0x14e)),('remove_cache',get(0x31ca40,0x8a)),
              ('start_copy',get(0x31c9b0,0x40)),('prefix',get(0x327cf0,0x4b)),
              ('finish_mount',get(0x31c9f0,0x48)),('finish_bitmap',get(0x303790,0x2d)),
              ('copy_demo',get(0x303700,0x1a)),('current_room',get(0x3032f0,0x96)),
              ('demo_controller',get(0x302b20,0xb4)),('controller_a',get(0x302d60,0xb2)),
              ('controller_b',get(0x3031b0,0x140)),('lazy_read',get(0x31d010,0x2aa)),
              ('lazy_poll',get(0x31d2c0,0x155)),('direct_size',get(0x31cda0,0x16c)),('z_padding',get(0x31fb05,10)),
              ('warning_init',get(0x16b56f,0x3d)),
              ('warning_gate',get(0x1f60c0,0x23)),
              ('one_float',get(0x4148c8,4)),
              ('z_format',get(0x414460,11)),('root_format',get(0x414848,8)),
              ('z_file_format',get(0x414870,8)),('load_img',metadata)]
    fixture.write_text('\n'.join('static const unsigned char '+name+'[]={'+
                       ','.join(hex(x) for x in data)+'};'
                       for name, data in arrays))
    guest = p/'guest'
    cc = shlex.split(os.environ.get('NGB_GUEST_CC', 'cc'))
    subprocess.run(cc+['-m32','-msse2','-O2','-Wall','-Wextra','-Werror','-nostdlib',
                      '-static','-fno-pie','-no-pie','-fno-builtin',
                      '-fno-stack-protector',
                      '-DNGB_FAST_IO_FIXTURE="'+str(fixture)+'"',
                      str(here/'test-ngb-fast-io-guest.c'),'-o',str(guest)], check=True)
    subprocess.run(shlex.split(os.environ.get('NGB_GUEST_RUNNER', ''))+[str(guest)],
                   check=True, timeout=30)
    print('PASS original i386 NGB: native HDD queries/deletions, convergent controllers, '
          'shared-path mutant rejected, 206 lazy DVD readers/owners/completions, '
          'custom Z/T controls, OFF copy/ON no installation')
b.close()
source.close()
