#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
# Asset-free production provider replay: recorded metadata, synthetic bytes.
from pathlib import Path
import os,shlex,subprocess,tempfile
r=Path(__file__).resolve().parents[2]
cc=shlex.split(os.environ.get('CC','cc'));flags=shlex.split(os.environ.get('CFLAGS','-fsanitize=address,undefined -fno-sanitize-recover=all'))
fixture=(r/'libretro/tests/test-doa3-sector-provider.c').read_text().replace('int main(void)','int provider_fixture_main(void)')
fixture=fixture.replace('source[8][4096]','source[8][131072]').replace('assert(size<=4096)','assert(size<=131072)')
fixture=fixture.replace('(uint8_t)((off>>20)^n)','(uint8_t)((((uint64_t)off+n)>>20)^(off+n))')
fixture=fixture.replace('dirty_bytes,read_bytes,write_bytes;','dirty_bytes,read_bytes,write_bytes,replay_payload_bytes;')
fixture=fixture.replace('write_bytes+=len;','write_bytes+=len;if(off>=0x04010000)replay_payload_bytes+=len;')
actual=(r/'patches/doa3/xemu-doa3-sector-cache.inc').read_text().replace('#include "system/address-spaces.h"','').replace('#include "system/dma.h"','')
code=fixture.replace('/* PRODUCTION */',actual)+'\n'+(r/'libretro/tests/test-doa3-cache-map-replay.c').read_text()
with tempfile.TemporaryDirectory()as d:
 p=Path(d);src=p/'replay.c';src.write_text(code);exe=p/'replay'
 subprocess.run(cc+['-std=gnu11','-O1','-Wall','-Wextra','-Werror','-I'+str(r),'-I'+str(r/'patches/doa3'),'-I'+str(r/'libretro/tests'),*flags,str(src),'-o',str(exe)],check=True)
 subprocess.run([*shlex.split(os.environ.get('DOA3_STAGE_RUNNER','')),str(exe)],check=True)
