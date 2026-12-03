#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Execute owned hair gate instructions; Linux i386 kernel or explicit runner.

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
header = (root / "patches/doa3/xemu-doa3-hair.h").read_text()
helpers = re.search(r"doa3_hair_helpers\[\] = \{(.*?)\n\};", header, re.S).group(1)
blocks = re.findall(r"\{(0x[0-9a-f]+), (\d+), \{([^}]+)\}\}", helpers)
assert len(blocks) == 7
arrays, install = [], []
for i, (address, size, data) in enumerate(blocks):
    assert len(data.split(",")) == int(size)
    arrays.append(f"static const unsigned char helper{i}[] = {{{data}}};")
    install.append(f"copy({address}, helper{i}, sizeof(helper{i}));")
caller = re.search(r"doa3_hair_caller\[2\]\[6\] = \{\s*\{[^}]+\},\s*\{([^}]+)\}", header).group(1)
arrays.append(f"static const unsigned char caller[] = {{{caller}}};")
install.append("copy(0x42595, caller, sizeof(caller));")
source = Path(__file__).with_suffix(".c").read_text()
source = source.replace("/* HELPERS */", "\n".join(arrays))
source = source.replace("/* INSTALL */", "\n".join(install))
compiler = shlex.split(os.environ.get("HAIR_EXEC_CC", "cc"))
runner = shlex.split(os.environ.get("HAIR_EXEC_RUNNER", ""))
def execute(source, label, expected):
    with tempfile.TemporaryDirectory(prefix="doa3-hair-execution-") as temporary:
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
            print("Negative hair execution control rejected:", label)


execute(source, "production", True)
mutations = {
    "inverted-pause-branch": source.replace("helper0[] = {0x75", "helper0[] = {0x74"),
    "wrong-120-phase": source.replace("0x83, 0xe0, 0x01", "0x83, 0xe0, 0x00"),
    "lost-native-flag": source.replace("= rate != 60;", "= 1;"),
}
for label, mutation in mutations.items():
    assert mutation != source, label
    execute(mutation, label, False)
