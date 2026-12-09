#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Pure admission tests; optional original DOA3_XBE/DOA3_ISO asset proofs.

No source or asset bytes are embedded. DOA3_ISO is the original USA XDVDFS
image whose AFS starts at sector311129 (override DOA3_AFS_OFFSET in bytes).
"""
import os
import re
import shlex
import struct
import subprocess
import tempfile
from pathlib import Path

here = Path(__file__).resolve().parent
root = here.parent.parent
cc = shlex.split(os.environ.get("CC", "cc"))
runner = shlex.split(os.environ.get("TEST_RUNNER", ""))
flags = shlex.split(os.environ.get("CFLAGS", "-O2"))
with tempfile.TemporaryDirectory() as temporary:
    exe = Path(temporary) / "retain-profiles"
    subprocess.run(cc + flags + ["-Wall", "-Wextra", "-Werror",
                   str(here / "test-doa3-retain-profiles.c"), "-o", str(exe)],
                   check=True)
    args = [os.environ["DOA3_XBE"]] if os.environ.get("DOA3_XBE") else []
    subprocess.run(runner + [str(exe)] + args, check=True)

header = (root / "patches/doa3/xemu-doa3-retain-profiles.h").read_text()
profiles = [tuple(int(x, 16 if i == 3 else 10) for i, x in enumerate(row))
            for row in re.findall(
                r"\{(\d+), (\d+), (\d+), UINT64_C\(0x([0-9a-f]+)\)\}",
                header)]
assert len(profiles) == 60
assert max(p[1] for p in profiles) == 1773780
assert max(p[2] for p in profiles) == 4404
assert not set(range(1032, 1046)) & {p[0] for p in profiles}


def fnv64(data):
    value = 14695981039346656037
    for byte in data:
        value = ((value ^ byte) * 1099511628211) & 0xffffffffffffffff
    return value


if os.environ.get("DOA3_ISO"):
    afs_base = int(os.environ.get("DOA3_AFS_OFFSET", str(311129 * 2048)), 0)
    with open(os.environ["DOA3_ISO"], "rb") as disc:
        disc.seek(afs_base)
        afs = disc.read(8 + 1102 * 8)
        assert afs[:4] == b"AFS\0" and struct.unpack_from("<I", afs, 4)[0] == 1102
        records = pointers = 0
        for aid, size, index_size, expected_hash in profiles:
            offset, actual_size = struct.unpack_from("<II", afs, 8 + aid * 8)
            assert actual_size == size
            disc.seek(afs_base + offset)
            data = disc.read(size)
            assert len(data) == size and fnv64(data) == expected_hash
            outer = struct.unpack_from("<" + "I" * (index_size // 4), data)
            assert outer[-1] == 0 and all(outer[:-1])
            for record in outer[:-1]:
                assert index_size <= record and record + 44 * 4 <= size
                keys = struct.unpack_from("<44I", data, record)
                assert all(key < size for key in keys)
                records += 1
                pointers += 44
            corrupted = bytearray(data)
            corrupted[len(corrupted) // 2] ^= 1
            assert fnv64(corrupted) != expected_hash
        for aid in range(1032, 1046):
            offset, size = struct.unpack_from("<II", afs, 8 + aid * 8)
            assert size == 16
            disc.seek(afs_base + offset)
            assert all(struct.unpack("<4I", disc.read(16)))
        print(f"PASS original USA60 payload hashes, {records} records/"
              f"{pointers} pointer bounds;14 unterminated stubs excluded")
else:
    print("SKIP private ISO payload/hash proof (DOA3_ISO unset)")
