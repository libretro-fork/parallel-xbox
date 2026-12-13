#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Compile actual NGB disc eligibility code with sparse metadata fixtures.

Optional NGB_LOAD_IMG names the tester's exact private 37,596-byte load_img.bin.
It is never bundled, modified, or replaced by a test-only hash bypass.
"""
import os
from pathlib import Path
import subprocess
import sys
import tempfile

root = Path(sys.argv[1]).resolve() if len(sys.argv) > 1 else Path(__file__).resolve().parents[2]
cc = sys.argv[2] if len(sys.argv) > 2 else os.environ.get("CC", "cc")
with tempfile.TemporaryDirectory(prefix="ngb-disc-") as temp:
    exe = Path(temp) / ("disc.exe" if os.name == "nt" else "disc")
    cmd = [cc, "-std=c11", "-O2", "-Wall", "-Wextra", "-Werror", "-I", str(root / "patches/ngb"),
           str(root / "libretro/tests/test-ngb-fast-io-disc.c"), "-o", str(exe)]
    if os.environ.get("NGB_SANITIZE"):
        cmd[1:1] = ["-fsanitize=address,undefined", "-fno-omit-frame-pointer"]
    subprocess.run(cmd, check=True)
    args = [str(exe)]
    if os.environ.get("NGB_LOAD_IMG"):
        args.append(str(Path(os.environ["NGB_LOAD_IMG"]).resolve()))
    subprocess.run(args, check=True)
