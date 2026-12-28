#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""The Windows core's zeroed memory is not stored in the DLL.

    check-dll-zeros.py DLL

With -fdata-sections GCC for Windows puts a zeroed variable in .data, where
it is stored as zeros, and not in .bss, which has a size only.
"""
import re
import struct
import sys

LIMIT = 64 * 1024  # the longest run of zeros .data may hold

d = open(sys.argv[1], 'rb').read()
pe = struct.unpack_from('<I', d, 0x3c)[0]
if d[:2] != b'MZ' or d[pe:pe + 4] != b'PE\0\0':
    sys.exit('FAIL: not a DLL')
count, header = struct.unpack_from('<H12xH', d, pe + 6)
bad = False
for i in range(count):
    name, size, at = struct.unpack_from('<8s8xII', d, pe + 24 + header + 40 * i)
    if not name.startswith(b'.data'):
        continue
    data = d[at:at + size]
    run = max((len(m.group()) for m in re.finditer(rb'\0{4096,}', data)), default=0)
    if run > LIMIT:
        bad = True
        print('FAIL: %s holds %d zeros in a row' % (name.rstrip(b'\0').decode(), run))
if bad:
    sys.exit(1)
print('ok: %d bytes, its data has no more than %d zeros in a row' % (len(d), LIMIT))
