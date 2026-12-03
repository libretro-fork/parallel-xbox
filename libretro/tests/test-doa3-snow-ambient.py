#!/usr/bin/env python3
"""Snow ambient disturbance cadence and velocity-threshold guards."""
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
with tempfile.TemporaryDirectory(prefix="doa3-snow-ambient-") as temporary:
    executable = Path(temporary) / ("test.exe" if os.name == "nt" else "test")
    command = shlex.split(os.environ.get("CC", "cc"))
    command += ["-std=c11", "-O2", "-Wall", "-Wextra", "-Werror", "-Wno-unused-function"]
    command += shlex.split(os.environ.get("CFLAGS", ""))
    subprocess.run(command + [str(source), "-o", str(executable)], check=True)
    subprocess.run(shlex.split(os.environ.get("DOA3_STAGE_RUNNER", "")) + [str(executable)] + ([str(args.xbe.resolve())] if args.xbe else []), check=True)

# Execute the exact generated helper bytes on a native i386 path.
import re, platform
runner=shlex.split(os.environ.get("DOA3_STAGE_RUNNER",""))
if os.name=="posix" and platform.machine().lower() in ("x86_64","i386","i686") and not runner:
    header=(source.parents[2] / "patches/doa3/xemu-doa3-snow-ambient.h").read_text()
    helpers=[]
    for match in re.finditer(r"\{\s*(0x[0-9a-f]+),\s*(\d+),\s*\{\s*\{([^}]+)\},\s*\{([^}]+)\}\s*\}\s*\}",header):
        bodies=[bytes(int(v.strip(),16) for v in match[i].split(",")) for i in (3,4)]
        assert all(len(b)==int(match[2]) for b in bodies)
        helpers.append((int(match[1],16),bodies))
    assert len(helpers)==6
    def values(b): return ",".join(hex(v) for v in b)
    rows=["{0x%x,%d,{{%s},{%s}}}"%(a,len(b[0]),values(b[0]),values(b[1])) for a,b in helpers]
    declarations="static const struct {U address,n;B code[2][15];} helpers[]={"+",".join(rows)+"};"
    def source_values(name):
        match=re.search(name+r"\[2\]\[\d+\]\s*=\s*\{\s*\{[^}]+\},\s*\{([^}]+)\}",header)
        return bytes(int(v.strip(),16) for v in match[1].split(","))
    template=source.with_name("test-doa3-snow-ambient-guest.c").read_text().replace("/* HELPERS */",declarations)
    template=template.replace("/* SOURCE */","static const B source[5]={"+values(source_values("doa3_snow_ambient_call"))+"};static const B threshold[6]={"+values(source_values("doa3_snow_ambient_threshold"))+"};")
    with tempfile.TemporaryDirectory(prefix="doa3-snow-guest-") as temporary:
        temporary=Path(temporary); guest=temporary/"guest.c"; guest.write_text(template); exe=temporary/"guest"
        command=shlex.split(os.environ.get("CC","cc"))+["-m32","-static","-nostdlib","-fno-pie","-no-pie","-fno-stack-protector","-fno-builtin","-ffloat-store","-O2",str(guest),"-o",str(exe)]
        subprocess.run(command,check=True);subprocess.run([str(exe)],check=True)
else:
    print("Guest i386 execution requires native Linux x86; this host did not execute it")
