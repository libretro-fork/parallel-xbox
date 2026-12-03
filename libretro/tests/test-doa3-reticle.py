#!/usr/bin/env python3
"""Bounded authored-frame clock, replay and saved-domain controls."""
import argparse
import os
from pathlib import Path
import shlex
import subprocess
import tempfile

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("--xbe", type=Path)
args = parser.parse_args()
source = Path(__file__).with_suffix(".c")
with tempfile.TemporaryDirectory(prefix="doa3-reticle-") as temporary:
    executable = Path(temporary) / ("test.exe" if os.name == "nt" else "test")
    command = shlex.split(os.environ.get("CC", "cc"))
    command += ["-std=c11", "-O2", "-Wall", "-Wextra", "-Werror", "-Wno-unused-function"]
    command += shlex.split(os.environ.get("CFLAGS", ""))
    subprocess.run(command + [str(source), "-o", str(executable)], check=True)
    subprocess.run(shlex.split(os.environ.get("DOA3_STAGE_RUNNER", "")) + [str(executable)] + ([str(args.xbe.resolve())] if args.xbe else []), check=True)

import re,platform,struct
runner=shlex.split(os.environ.get("DOA3_STAGE_RUNNER",""))
if os.name=="posix" and platform.machine().lower() in ("x86_64","i386","i686") and not runner:
    header=(source.parents[2] / "patches/doa3/xemu-doa3-reticle.h").read_text();helpers=[]
    for match in re.finditer(r"\{\s*(0x[0-9a-f]+),\s*(\d+),\s*\{([^}]+)\}\s*\}",header):
        data=bytes(int(v.strip(),16) for v in match[3].split(","));assert len(data)==int(match[2]);helpers.append((int(match[1],16),data))
    assert len(helpers)==2
    native=bytes.fromhex("b92a000000f7f1dfe083c410f6c444668956060fb7d2")
    code=bytearray(native)
    for case,offset in ((2,0),(3,4)):
        match=re.search(r"case %d:\s*return UINT32_C\((0x[0-9a-f]+)\);"%case,header)
        code[offset:offset+4]=struct.pack("<I",int(match[1],16))
    assert code[5:]==native[5:],"a downstream native instruction boundary changed"
    def values(b):return ",".join(hex(v) for v in b)
    rows=["{0x%x,%d,{%s}}"%(a,len(b),values(b)) for a,b in helpers]
    declarations="static const struct {U address,n;B code[15];} helpers[]={"+",".join(rows)+"};"
    template=source.with_name("test-doa3-reticle-guest.c").read_text().replace("/* HELPERS */",declarations).replace("/* SOURCE */","static const B source[22]={"+values(code)+"};static const B native[22]={"+values(native)+"};")
    with tempfile.TemporaryDirectory(prefix="doa3-reticle-guest-") as temporary:
        temporary=Path(temporary);guest=temporary/"guest.c";guest.write_text(template);exe=temporary/"guest"
        command=shlex.split(os.environ.get("CC","cc"))+["-m32","-static","-nostdlib","-fno-pie","-no-pie","-fno-stack-protector","-fno-builtin","-ffloat-store","-O2",str(guest),"-o",str(exe)]
        subprocess.run(command,check=True);subprocess.run([str(exe)],check=True)
else:print("Guest i386 execution requires native Linux x86; this host did not execute it")
