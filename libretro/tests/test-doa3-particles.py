#!/usr/bin/env python3
"""Snow particle ownership and actual i386 integration/ABI controls."""
import argparse
import os
from pathlib import Path
import platform
import re
import runpy
import shlex
import struct
import subprocess
import tempfile
parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("--xbe", type=Path)
args = parser.parse_args()
source = Path(__file__).with_suffix(".c")
cc = shlex.split(os.environ.get("CC", "cc"))
with tempfile.TemporaryDirectory(prefix="doa3-particles-") as temporary:
    executable = Path(temporary) / ("test.exe" if os.name == "nt" else "test")
    flags = ["-std=c11", "-O2", "-Wall", "-Wextra", "-Werror", "-Wno-unused-function"]
    flags += shlex.split(os.environ.get("CFLAGS", ""))
    subprocess.run(cc + flags + [str(source), "-o", str(executable)], check=True)
    runner = shlex.split(os.environ.get("DOA3_STAGE_RUNNER", ""))
    subprocess.run(runner + [str(executable)] + ([str(args.xbe.resolve())] if args.xbe else []), check=True)
if os.name == "posix" and platform.machine().lower() in ("x86_64", "i386", "i686") and not runner:
    header = (source.parents[2] / "patches/doa3/xemu-doa3-particles.h").read_text()
    helpers = []
    for match in re.finditer(r"\{\s*(0x[0-9a-f]+),\s*(\d+),\s*\{([^}]+)\}\s*\}", header):
        data = bytes(int(v.strip(), 16) for v in match[3].split(",") if v.strip())
        assert len(data) == int(match[2])
        helpers.append((int(match[1], 16), data))
    callers = []
    for match in re.finditer(r"\{\s*(0x[0-9a-f]+),\s*(0x[0-9a-f]+),\s*(0x[0-9a-f]+)\s*\}", header):
        address, native, patched = (int(match[i], 16) for i in (1, 2, 3))
        callers.append((address - 1, (address + 4 + native) & 0xffffffff, (address + 4 + patched) & 0xffffffff))
    assert len(callers) == 5 and len(helpers) > 100
    private_history = "static void private_history(void){}"
    if args.xbe:
        image = args.xbe.read_bytes()
        u32 = lambda offset: struct.unpack_from("<I", image, offset)[0]
        sections = []
        for i in range(u32(0x11c)):
            h = u32(0x120) - u32(0x104) + i * 56
            sections.append((u32(h+4), u32(h+12), u32(h+16)))
        def original(a, n):
            for va, raw, size in sections:
                if va <= a and a+n <= va+size:
                    return image[raw+a-va:raw+a-va+n]
            raise ValueError(hex(a))
        values = lambda data: ",".join(hex(b) for b in data)
        definitions = "static const B original_writer[]={" + values(original(0xdcf90,0xdd291-0xdcf90)) + "};"
        definitions += "static const B original_maximum[]={" + values(original(0xdcdc0,0xdceb5-0xdcdc0)) + "};"
        definitions += "static const B original_bones[]={" + values(original(0x36ad78,6)) + "};"
        private_history = source.with_name("test-doa3-particle-history-guest.c").read_text().replace("/* ORIGINAL */", definitions)
    def generate(rows):
        values = lambda data: ",".join(hex(b) for b in data)
        definitions = "static const struct{U a,n;B bytes[15];}helpers[]={" + ",".join("{0x%x,%d,{%s}}" % (a,len(data),values(data)) for a,data in rows) + "};"
        seams = "static const struct{U a,native,target;}sources[]={" + ",".join("{0x%x,0x%x,0x%x}" % row for row in callers) + "};"
        return source.with_name("test-doa3-particles-guest.c").read_text().replace("/* HELPERS */", definitions).replace("/* SOURCES */", seams).replace("/* PRIVATE_HISTORY */", private_history)
    def execute(rows, name, passed):
        with tempfile.TemporaryDirectory(prefix="doa3-particle-guest-") as temporary:
            temporary = Path(temporary)
            guest = temporary / "guest.c"
            guest.write_text(generate(rows))
            executable = temporary / "guest"
            command = cc + ["-m32", "-static", "-nostdlib", "-fno-pie", "-no-pie", "-fno-stack-protector", "-fno-builtin", "-mno-sse", "-mfpmath=387", "-mpreferred-stack-boundary=2", "-mincoming-stack-boundary=2", "-O2", str(guest), "-o", str(executable)]
            subprocess.run(command, check=True)
            result = subprocess.run([str(executable)], capture_output=True, text=True)
            if passed:
                assert result.returncode == 0, result.stdout + result.stderr
                print(result.stdout.strip())
            else:
                assert result.returncode != 0, "negative particle control passed: " + name
                print("Negative particle control rejected:", name)
    execute(helpers, "qualified helper", True)
    bad = list(helpers)
    changed = 0
    for i, (a, b) in enumerate(bad):
        if b == bytes.fromhex("0000003f"):
            bad[i] = a, bytes(4)
            changed += 1
    assert changed == 1
    execute(bad, "missing native Euler embedding", False)
    # Corrupt only the horizontal launch wrapper: scaling Y instead of Z
    # must fail the vertical-authoring and X/Z native-unit controls.
    start = next(i for i,(a,b) in enumerate(helpers) if a <= callers[4][2] < a+len(b))
    end = next(i for i,(a,b) in enumerate(helpers) if a <= callers[0][2] < a+len(b))
    bad = list(helpers)
    changed = 0
    for i in range(start, end):
        a, b = bad[i]
        for pattern in (bytes.fromhex("d94108"), bytes.fromhex("d95908")):
            if pattern in b:
                b = b.replace(pattern, pattern[:2] + b"\x04")
                changed += 1
        bad[i] = a,b
    assert changed == 2
    execute(bad, "vertical launch incorrectly scaled", False)
    # Alter the live120 sampler divisor2 to3 without changing its gate.
    bad = list(helpers)
    changed = 0
    for i in range(end, len(bad)):
        a,b = bad[i]
        if bytes.fromhex("b902000000") in b:
            b = b.replace(bytes.fromhex("b902000000"), bytes.fromhex("b903000000"))
            changed += 1
        bad[i] = a,b
    assert changed == 1
    execute(bad, "wrong native history/ripple sampling", False)
else:
    print("Actual guest i386 execution requires native Linux x86; this host did not execute it")

runpy.run_path(str(source.with_name("test-doa3-particle-history.py")), run_name="__main__")
