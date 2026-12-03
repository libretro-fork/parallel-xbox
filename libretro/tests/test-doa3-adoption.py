#!/usr/bin/env python3
"""Atomic all-owner adoption, mapping refusal and optional private-RAM controls."""
import argparse
import os
from pathlib import Path
import shlex
import subprocess
import tempfile
parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("--ram", type=Path, help="optional private128MiB RAM capture; never modified")
args = parser.parse_args()
source = Path(__file__).with_suffix(".c")
with tempfile.TemporaryDirectory(prefix="doa3-adoption-") as temporary:
    executable = Path(temporary) / ("test.exe" if os.name == "nt" else "test")
    command = shlex.split(os.environ.get("CC", "cc"))
    command += ["-std=c11", "-O2", "-Wall", "-Wextra", "-Werror", "-Wno-unused-function"]
    command += shlex.split(os.environ.get("CFLAGS", ""))
    subprocess.run(command + [str(source), "-o", str(executable)], check=True)
    subprocess.run(shlex.split(os.environ.get("DOA3_STAGE_RUNNER", "")) + [str(executable)] + ([str(args.ram.resolve())] if args.ram else []), check=True)

    if args.ram:
        negative=Path(temporary)/("negative.exe" if os.name=="nt" else "negative")
        subprocess.run(command+["-DDOA3_MODE4_UNCANONICAL_NEGATIVE",str(source),"-o",str(negative)],check=True)
        subprocess.run(shlex.split(os.environ.get("DOA3_STAGE_RUNNER",""))+[str(negative),str(args.ram.resolve())],check=True)

    if args.ram:
        period_negative=Path(temporary)/("period-negative.exe" if os.name=="nt" else "period-negative")
        subprocess.run(command+["-DDOA3_PERIOD_UNCANONICAL_NEGATIVE",str(source),"-o",str(period_negative)],check=True)
        subprocess.run(shlex.split(os.environ.get("DOA3_STAGE_RUNNER",""))+[str(period_negative),str(args.ram.resolve())],check=True)
