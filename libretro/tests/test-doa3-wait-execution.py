#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Execute owned wait gate instructions; Linux i386 kernel or explicit runner.

No game executable, state, emulator package or 32-bit C runtime is required.
Set HAIR_EXEC_CC and HAIR_EXEC_RUNNER for a cross compiler and qemu-i386.
"""
import os
from pathlib import Path
import re
import shlex
import subprocess
import tempfile

root = Path(__file__).resolve().parents[2]
header = (root / "patches/doa3/xemu-doa3-wait.h").read_text()
helpers = re.search(r"doa3_wait_helpers\[\] = \{(.*?)\n\};", header, re.S).group(1)
blocks = re.findall(r"\{(0x[0-9a-f]+), \{([^}]+)\}\}", helpers)
assert len(blocks) == 34
arrays, install = [], []
for i, (address, data) in enumerate(blocks):
    arrays.append(f"static const unsigned char helper{i}[] = {{{data}}};")
    install.append(f"copy({address}, helper{i}, sizeof(helper{i}));")
callers=re.search(r"doa3_wait_callers\[\] = \{(.*?)\n\};",header,re.S).group(1)
for a,original,patched,ret in re.findall(r"\{(0x[0-9a-f]+), (0x[0-9a-f]+), (0x[0-9a-f]+), (0x[0-9a-f]+)\}",callers):
    install.append(f"*(volatile unsigned char*)({a}-1)=0xe8; *(volatile u32*){a}={patched};")
source = Path(__file__).with_suffix(".c").read_text()
source = source.replace("/* HELPERS */", "\n".join(arrays))
source = source.replace("/* INSTALL */", "\n".join(install))
compiler = shlex.split(os.environ.get("WAIT_EXEC_CC", "cc"))
runner = shlex.split(os.environ.get("WAIT_EXEC_RUNNER", ""))
def execute(source, label, expected):
    with tempfile.TemporaryDirectory(prefix="doa3-wait-execution-") as temporary:
        temporary = Path(temporary)
        code, executable = temporary / "test.c", temporary / "test"
        code.write_text(source)
        subprocess.run(compiler + ["-m32", "-nostdlib", "-ffreestanding", "-fno-builtin",
                                  "-fno-stack-protector", "-fno-pie", "-no-pie", "-O1",
                                  "-Wall", "-Wextra", "-Werror", "-Wl,-e,_start",
                                  str(code), "-o", str(executable)], check=True)
        result = subprocess.run(runner + [str(executable)], capture_output=True,
                                text=True, timeout=30)
        if expected:
            assert result.returncode == 0, result.stdout + result.stderr
            print(result.stdout.strip())
        else:
            assert result.returncode != 0, "Negative execution control survived: " + label
            print("Negative wait execution control rejected:", label)


execute(source, "production", True)
mutations={
 "wrong-tail-phase":source.replace("0x83, 0xfa, 0x02", "0x83, 0xfa, 0x01"),
 "lost-register-restore":source.replace("0x61, 0x9d, 0xe9", "0x90, 0x9d, 0xe9"),
 "excluded-final-two":source.replace("0x83, 0xe9, 0x01, 0xe9", "0x83, 0xe9, 0x03, 0xe9"),
}
for label,mutation in mutations.items():
 assert mutation!=source,label
 execute(mutation,label,False)
