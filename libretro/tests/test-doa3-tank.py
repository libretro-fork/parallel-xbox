#!/usr/bin/env python3
"""DOATEC tank source ownership and stage timer tests."""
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
with tempfile.TemporaryDirectory(prefix="doa3-tank-") as temporary:
    executable = Path(temporary) / ("test.exe" if os.name == "nt" else "test")
    command = shlex.split(os.environ.get("CC", "cc"))
    command += ["-std=c11", "-O2", "-Wall", "-Wextra", "-Werror", "-Wno-unused-function"]
    command += shlex.split(os.environ.get("CFLAGS", ""))
    subprocess.run(command + [str(source), "-o", str(executable)], check=True)
    subprocess.run(shlex.split(os.environ.get("DOA3_STAGE_RUNNER", "")) + [str(executable)] + ([str(args.xbe.resolve())] if args.xbe else []), check=True)
