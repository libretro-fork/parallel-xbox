#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Run source/refusal and actual i386 stage-clock controls.

DOA3_XBE optionally enables original-USA fingerprints using the tester's own
executable. No game bytes are distributed. DEBRIS_CC/DEBRIS_GUEST_CC and
DEBRIS_GUEST_RUNNER allow native and cross-architecture test configurations.
"""
import os
import shlex
import subprocess
import tempfile
import struct
from pathlib import Path

here = Path(__file__).resolve().parent
cc = shlex.split(os.environ.get("DEBRIS_CC", "cc"))
guest_cc = shlex.split(os.environ.get("DEBRIS_GUEST_CC", "cc"))
runner = shlex.split(os.environ.get("DEBRIS_GUEST_RUNNER", ""))
with tempfile.TemporaryDirectory() as temporary:
    host = Path(temporary) / "debris-host"
    guest = Path(temporary) / "debris-guest"
    subprocess.run(cc + ["-O2", "-Wall", "-Wextra", "-Werror",
                         str(here / "test-doa3-debris.c"), "-o", str(host)], check=True)
    xbe = os.environ.get("DOA3_XBE")
    subprocess.run([str(host)] + ([xbe] if xbe else []), check=True)
    fixture_flags = []
    if xbe:
        data = Path(xbe).read_bytes()
        base = struct.unpack_from("<I", data, 0x104)[0]
        count, table = struct.unpack_from("<II", data, 0x11c)
        image = bytearray(0x9f0000)
        for i in range(count):
            section = struct.unpack_from("<14I", data, table-base+56*i)
            address, offset, size = section[1], section[3], section[4]
            if 0x10000 <= address and address+size <= 0xa00000:
                image[address-0x10000:address-0x10000+size] = data[offset:offset+size]
        ram_path = os.environ.get("DOA3_RAM")
        if ram_path:
            ram = Path(ram_path).read_bytes()
            assert len(ram) == 128*1024*1024
            def u32(address):
                return struct.unpack_from("<I", ram, address)[0]
            for address in range(0x10000, 0xa00000, 4096):
                pde = u32(0xf000+4*(address>>22))
                if not pde&1:
                    continue
                if pde&128:
                    physical = (pde&0xffc00000)+(address&0x3fffff)
                else:
                    pte = u32((pde&0xfffff000)+4*((address>>12)&1023))
                    if not pte&1:
                        continue
                    physical = pte&0xfffff000
                if physical+4096 <= len(ram):
                    image[address-0x10000:address-0x10000+4096] = ram[physical:physical+4096]
        fixture = Path(temporary)/"private-source.bin"
        fixture.write_bytes(image)
        fixture_flags = ['-DDEBRIS_PRIVATE_FIXTURE="'+str(fixture)+'"']
        if ram_path:
            fixture_flags += ["-DDEBRIS_REAL_RAM"]
    subprocess.run(guest_cc + fixture_flags + ["-m32", "-nostdlib", "-static", "-ffreestanding",
                              "-fno-pie", "-no-pie", "-fno-stack-protector",
                              "-fno-builtin", "-O2", "-Wl,-e,_start",
                              str(here / "test-doa3-debris-guest.c"),
                              "-o", str(guest)], check=True)
    subprocess.run(runner + [str(guest)], check=True, timeout=30)
