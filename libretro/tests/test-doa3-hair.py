#!/usr/bin/env python3
"""Strand fixed-tick plans, production RAM/code writes and optional private XBE."""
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
                 ("doa3_guest_write", "doa3_read_ram", "xemu_doa3_fps_invalidate", "xemu_doa3_set_hair_rate"))
# Identity is independently exercised against the optional private executable.
# Ordinary wrapper tests supply that precondition through this narrow adapter.
body = body.replace("!doa3_hair_supported(doa3_read_ram, NULL)",
                    "!fixture_hair_supported(doa3_read_ram, NULL)")
source = Path(__file__).with_suffix(".c").read_text()
source = source.replace("/* DECLARATIONS */", runtime[a:b]).replace("/* PRODUCTION */", body)
cc = shlex.split(os.environ.get("CC", "cc"))
flags = shlex.split(os.environ.get("CFLAGS", ""))
runner = shlex.split(os.environ.get("DOA3_HAIR_RUNNER", ""))
with tempfile.TemporaryDirectory(prefix="doa3-hair-") as temporary:
    temporary = Path(temporary)
    test = temporary / "test.c"
    test.write_text(source)
    executable = temporary / "test.exe"
    subprocess.run(cc + ["-I", str(root), "-I", str(root / "patches/doa3"), "-std=c11", "-O2", "-Wall", "-Wextra", "-Werror",
                        "-Wno-unused-function", "-Wno-unused-parameter", *flags,
                        str(test), "-o", str(executable)], check=True)
    subprocess.run(runner + [str(executable)] + ([str(args.xbe.resolve())] if args.xbe else []),
                   check=True, timeout=60)
