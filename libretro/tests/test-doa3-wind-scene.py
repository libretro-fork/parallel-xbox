#!/usr/bin/env python3
"""Fractional storm visual clock, owned code and phase controls."""
import argparse
import os
import platform
import re
from pathlib import Path
import shlex
import subprocess
import tempfile

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("--xbe", type=Path)
args = parser.parse_args()
source = Path(__file__).with_suffix(".c")
with tempfile.TemporaryDirectory(prefix="doa3-wind-scene-") as temporary:
    executable = Path(temporary) / ("test.exe" if os.name == "nt" else "test")
    command = shlex.split(os.environ.get("CC", "cc"))
    command += ["-std=c11", "-O2", "-Wall", "-Wextra", "-Werror", "-Wno-unused-function"]
    command += shlex.split(os.environ.get("CFLAGS", ""))
    subprocess.run(command + [str(source), "-o", str(executable)], check=True)
    subprocess.run(shlex.split(os.environ.get("DOA3_STAGE_RUNNER", "")) + [str(executable)] + ([str(args.xbe.resolve())] if args.xbe else []), check=True)

# The Linux native fixture executes the exact generated x86 bytes. The target
# header is parsed here, so a changed helper cannot silently use a stale probe.
runner = shlex.split(os.environ.get("DOA3_STAGE_RUNNER", ""))
if os.name == "posix" and platform.machine().lower() in ("x86_64", "i386", "i686") and not runner:
    header = (source.parents[2] / "patches/doa3/xemu-doa3-wind-scene.h").read_text()
    helpers = []
    for match in re.finditer(r"\{\s*(0x[0-9a-f]+),\s*(\d+),\s*\{([^}]+)\}\s*\}", header):
        data = bytes(int(value.strip(), 16) for value in match[3].split(","))
        assert len(data) == int(match[2])
        helpers.append((int(match[1], 16), data))
    assert len(helpers) == 5
    match = re.search(r"doa3_wind_scene_source\[2\]\[17\] = \{\s*\{[^}]+\},\s*\{([^}]+)\}", header)
    code = bytes(int(value.strip(), 16) for value in match[1].split(","))
    assert len(code) == 17
    rows = ["{0x%x,%d,{%s}}" % (address, len(data), ",".join(hex(v) for v in data))
            for address, data in helpers]
    declarations = "static const struct {U address,n;B code[17];} helpers[]={" + ",".join(rows) + "};"
    template = source.with_name("test-doa3-wind-scene-guest.c").read_text()
    template = template.replace("/* HELPERS */", declarations)
    native_match=re.search(r"doa3_wind_scene_source\[2\]\[17\]\s*=\s*\{\s*\{([^}]+)\}",header)
    native=bytes(int(v.strip(),16) for v in native_match[1].split(","));assert len(native)==17
    template = template.replace("/* SOURCE */", "static const B source[17]={" + ",".join(hex(v) for v in code) + "};static const B native[17]={"+",".join(hex(v) for v in native)+"};")
    with tempfile.TemporaryDirectory(prefix="doa3-wind-scene-guest-") as temporary:
        temporary = Path(temporary)
        guest_source = temporary / "guest.c"
        guest_source.write_text(template)
        executable = temporary / "guest"
        command = shlex.split(os.environ.get("CC", "cc"))
        command += ["-m32", "-static", "-nostdlib", "-fno-pie", "-no-pie", "-fno-stack-protector",
                    "-fno-builtin", "-ffloat-store", "-O2", str(guest_source), "-o", str(executable)]
        subprocess.run(command, check=True)
        subprocess.run([str(executable)], check=True)
        # The former source/tail layout passed nominal counts but could not
        # resume a helper frame after restoring the native source boundary.
        old_helpers=[(a,bytes.fromhex("d91da46087005ec3") if a==0xf5bf3 else b) for a,b in helpers]
        old_rows=["{0x%x,%d,{%s}}"%(a,len(b),",".join(hex(v) for v in b)) for a,b in old_helpers]
        old_declarations="static const struct {U address,n;B code[17];} helpers[]={"+",".join(old_rows)+"};"
        old_code=bytes.fromhex("d905a4608700d80558d52f00e92957ffff")
        mutant=template.replace(declarations,old_declarations).replace("static const B source[17]={"+",".join(hex(v) for v in code)+"};","static const B source[17]={"+",".join(hex(v) for v in old_code)+"};")
        guest_source.write_text(mutant);subprocess.run(command,check=True)
        result=subprocess.run([str(executable)],capture_output=True,text=True)
        assert "PASS nominal storm i386 clock" in result.stdout,result.stdout
        assert result.returncode!=0,"old storm helper/source return escaped in-flight control"
        print("PASS old storm source-boundary/return negative control rejected")
else:
    print("Guest i386 execution requires a native Linux x86 compiler and runner; this host did not execute it")
