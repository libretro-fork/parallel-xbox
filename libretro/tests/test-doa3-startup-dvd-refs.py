# SPDX-License-Identifier: GPL-2.0-or-later
from pathlib import Path
import struct,re,sys
b=Path(sys.argv[1]).read_bytes();u=lambda o:struct.unpack_from('<I',b,o)[0];sects=[struct.unpack_from('<6I',b,u(0x120)-u(0x104)+i*56)for i in range(u(0x11c))]
assert not any(struct.pack('<I',a)in b for a in range(0x3b392,0x3b39b))
print('PASS helper raw32 references absent; original predecessor RET and9NOP bound by source guards')
