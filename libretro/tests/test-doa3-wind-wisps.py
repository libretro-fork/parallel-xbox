#!/usr/bin/env python3
"""Forest intro wind wisp emission/integration cadence and executable guards."""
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
with tempfile.TemporaryDirectory(prefix="doa3-wind-wisps-") as temporary:
    executable = Path(temporary) / ("test.exe" if os.name == "nt" else "test")
    command = shlex.split(os.environ.get("CC", "cc"))
    command += ["-std=c11", "-O2", "-Wall", "-Wextra", "-Werror", "-Wno-unused-function"]
    command += shlex.split(os.environ.get("CFLAGS", ""))
    subprocess.run(command + [str(source), "-o", str(executable)], check=True)
    subprocess.run(shlex.split(os.environ.get("DOA3_STAGE_RUNNER", "")) + [str(executable)] + ([str(args.xbe.resolve())] if args.xbe else []), check=True)

import re,platform
runner=shlex.split(os.environ.get("DOA3_STAGE_RUNNER",""))
if os.name=="posix" and platform.machine().lower() in ("x86_64","i386","i686") and not runner:
    header=(source.parents[2] / "patches/doa3/xemu-doa3-wind-wisps.h").read_text();helpers=[]
    for match in re.finditer(r"\{\s*(0x[0-9a-f]+),\s*(\d+),\s*\{\s*\{([^}]+)\},\s*\{([^}]+)\}\s*\}\s*\}",header):
        bodies=[bytes(int(v.strip(),16) for v in match[i].split(",")) for i in (3,4)]
        assert all(len(b)==int(match[2]) for b in bodies);helpers.append((int(match[1],16),bodies))
    assert len(helpers)==3
    def values(b):return ",".join(hex(v) for v in b)
    rows=["{0x%x,%d,{{%s},{%s}}}"%(a,len(b[0]),values(b[0]),values(b[1])) for a,b in helpers]
    declarations="static const struct {U address,n;B code[2][15];} helpers[]={"+",".join(rows)+"};"
    match=re.search(r"doa3_wind_wisps_source\[2\]\[10\]\s*=\s*\{\s*\{[^}]+\},\s*\{([^}]+)\}",header)
    code=bytes(int(v.strip(),16) for v in match[1].split(","));assert len(code)==10
    native_match=re.search(r"doa3_wind_wisps_source\[2\]\[10\]\s*=\s*\{\s*\{([^}]+)\}",header)
    native=bytes(int(v.strip(),16) for v in native_match[1].split(","));assert len(native)==10
    template=source.with_name("test-doa3-wind-wisps-guest.c").read_text().replace("/* HELPERS */",declarations).replace("/* SOURCE */","static const B source[10]={"+values(code)+"};static const B native[10]={"+values(native)+"};")
    with tempfile.TemporaryDirectory(prefix="doa3-wisps-guest-") as temporary:
        temporary=Path(temporary);guest=temporary/"guest.c";guest.write_text(template);exe=temporary/"guest"
        command=shlex.split(os.environ.get("CC","cc"))+["-m32","-static","-nostdlib","-fno-pie","-no-pie","-fno-stack-protector","-fno-builtin","-ffloat-store","-O2",str(guest),"-o",str(exe)]
        subprocess.run(command,check=True);subprocess.run([str(exe)],check=True)
        # Recreate the old five-NOP second call plus unadjusted helper return.
        # Nominal phase counts still pass, but restoring while suspended must
        # fail: the second original updater would execute twice.
        old_helpers=[]
        for address,bodies in helpers:
            if address==0xf0e81:
                bodies=[b[:10]+bytes([0x90])*4+b[14:] for b in bodies]
            old_helpers.append((address,bodies))
        old_rows=["{0x%x,%d,{{%s},{%s}}}"%(a,len(b[0]),values(b[0]),values(b[1])) for a,b in old_helpers]
        old_declarations="static const struct {U address,n;B code[2][15];} helpers[]={"+",".join(old_rows)+"};"
        old_source=code[:5]+bytes([0x90])*5
        mutant=template.replace(declarations,old_declarations).replace("static const B source[10]={"+values(code)+"};","static const B source[10]={"+values(old_source)+"};")
        guest.write_text(mutant);subprocess.run(command,check=True)
        result=subprocess.run([str(exe)],capture_output=True,text=True)
        assert "PASS nominal i386 wisp phase counts" in result.stdout, result.stdout
        assert result.returncode!=0,"old suspended-helper double update escaped the real CPU control"
        print("PASS old return/restore double-update negative control rejected")
else:print("Guest i386 execution requires native Linux x86; this host did not execute it")
