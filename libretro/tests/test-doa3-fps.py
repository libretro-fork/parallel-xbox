#!/usr/bin/env python3
"""CPU timing-helper checks. Optional --xbe supplies a private original USA XBE."""
import argparse
import os
from pathlib import Path
import shlex
import subprocess
import sys
import tempfile

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("--xbe", type=Path)
args = parser.parse_args()
source = Path(__file__).with_suffix(".c")
with tempfile.TemporaryDirectory(prefix="doa3-fps-") as temporary:
    # Compile the actual small public wrapper too, with only its QEMU read and
    # shared-validation inputs replaced by bounded fixture stubs.
    runtime = (source.parents[2] / "xemu-xbe.c").read_text()
    wrappers = []
    for name in ("xemu_doa3_get_fmv_active", "xemu_doa3_get_round_transition", "xemu_doa3_get_native_scene"):
        start = runtime.index("bool " + name + "(bool *active)")
        body = runtime.index("{", start)
        depth, end = 1, body + 1
        while depth:
            depth += (runtime[end] == "{") - (runtime[end] == "}")
            end += 1
        wrappers.append(runtime[start:end])
    (Path(temporary) / "doa3-fmv-wrapper.inc").write_text("\n".join(wrappers))
    executable = Path(temporary) / ("test.exe" if os.name == "nt" else "test")
    command = shlex.split(os.environ.get("CC", "cc"))
    command += ["-DDOA3_FMV_WRAPPER_TEST", "-I" + temporary, "-std=c11", "-O2", "-Wall", "-Wextra", "-Werror"]
    command += shlex.split(os.environ.get("CFLAGS", ""))
    subprocess.run(command + [str(source), "-o", str(executable)], check=True)
    subprocess.run([str(executable)] + ([str(args.xbe.resolve())] if args.xbe else []), check=True)

subprocess.run([sys.executable, str(source.with_name("test-doa3-wave-owner.py"))], check=True)
subprocess.run([sys.executable, str(source.with_name("test-doa3-wave-dynamics.py"))], check=True)
subprocess.run([sys.executable, str(source.with_name("test-doa3-follow.py"))] +
               (["--xbe", str(args.xbe.resolve())] if args.xbe else []), check=True)
subprocess.run([sys.executable, str(source.with_name("test-doa3-select.py"))] +
               (["--xbe", str(args.xbe.resolve())] if args.xbe else []), check=True)
