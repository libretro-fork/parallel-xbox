#!/usr/bin/env python3
"""Character-select plans, production RAM/code writes and optional private XBE."""
import argparse
import os
from pathlib import Path
import re
import shlex
import subprocess
import tempfile

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("--xbe", type=Path)
args = parser.parse_args()
root = Path(__file__).resolve().parents[2]
runtime = (root / "xemu-xbe.c").read_text()


def function(name):
    match = re.search(r"^(?:static )?(?:bool|void) " + name + r"\([^;{]*\)\s*\{", runtime, re.M)
    assert match, name
    end = runtime.index("{", match.start()) + 1
    depth = 1
    while depth:
        depth += (runtime[end] == "{") - (runtime[end] == "}")
        end += 1
    return runtime[match.start():end]


a = runtime.index("enum { DOA3_FPS_RANGES")
b = runtime.index("static bool doa3_guest_read", a)
body = "\n".join(function(n) for n in
                 ("doa3_guest_write", "doa3_read_ram", "xemu_doa3_set_select_rate"))
# Identity is independently exercised against the optional private executable.
# Ordinary wrapper tests supply that precondition through this narrow adapter.
body = body.replace("!doa3_select_supported(doa3_read_ram, NULL)",
                    "!fixture_select_supported(doa3_read_ram, NULL)")
source = Path(__file__).with_suffix(".c").read_text()
source = source.replace("/* DECLARATIONS */", runtime[a:b]).replace("/* PRODUCTION */", body)
cc = shlex.split(os.environ.get("CC", "cc"))
flags = shlex.split(os.environ.get("CFLAGS", ""))
runner = shlex.split(os.environ.get("DOA3_SELECT_RUNNER", ""))
with tempfile.TemporaryDirectory(prefix="doa3-select-") as temporary:
    temporary = Path(temporary)
    test = temporary / "test.c"
    test.write_text(source)
    executable = temporary / "test.exe"
    subprocess.run(cc + ["-I", str(root), "-I", str(root / "patches/doa3"), "-std=c11", "-O2", "-Wall", "-Wextra", "-Werror",
                        "-Wno-unused-function", "-Wno-unused-parameter", *flags,
                        str(test), "-o", str(executable)], check=True)
    subprocess.run(runner + [str(executable)] + ([str(args.xbe.resolve())] if args.xbe else []),
                   check=True, timeout=60)

# Decode both public encodings independently. A native JE and the replacement
# must have the same suspension points; two one-byte NOPs deliberately fail.
objdump = shlex.split(os.environ.get("DOA3_SELECT_OBJDUMP", "objdump"))
with tempfile.TemporaryDirectory(prefix="doa3-select-boundaries-") as temporary:
    binary = Path(temporary) / "code.bin"

    def boundaries(code):
        binary.write_bytes(code)
        output = subprocess.check_output(objdump +
                    ["-D", "-b", "binary", "-m", "i386", str(binary)], text=True)
        starts = {int(address, 16) for address in
                  re.findall(r"^\s*([0-9a-f]+):\s", output, re.M)}
        return starts | {len(code)}

    header = (root / "patches/doa3/xemu-doa3-select.h").read_text()
    native, enabled = bytes.fromhex("74 53"), bytes.fromhex("66 90")
    assert "{{0x74, 0x53}, {0x66, 0x90}}" in header
    assert boundaries(native) == boundaries(enabled) == {0, 2}
    assert boundaries(bytes.fromhex("90 90")) != boundaries(native)
    # OFF preserves every possible saved instruction PC from enabled code.
    for saved_pc in boundaries(enabled):
        restored = native
        assert saved_pc in boundaries(restored)
    callers = re.search(r"doa3_blend_caller\[2\]\[6\] = \{(.*?)\n\};", header, re.S).group(1)
    code = [bytes(int(v, 16) for v in re.findall(r"0x[0-9a-f]+", row))
            for row in re.findall(r"\{([^}]+)\}", callers)]
    assert len(code) == 2 and boundaries(code[0]) == boundaries(code[1]) == {0, 6}
print("Joint blend native/high saved-PC boundaries and OFF restoration PASS; unsafe two-NOP control rejected")
