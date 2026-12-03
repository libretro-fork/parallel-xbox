#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Run source/refusal and actual i386 collision-opportunity controls.

DOA3_XBE optionally enables original-USA fingerprints using the tester's own
executable. No game bytes are distributed. CAMERA_PERIOD_CC/CAMERA_PERIOD_GUEST_CC and
CAMERA_PERIOD_GUEST_RUNNER allow native and cross-architecture test configurations.
"""
import os
import shlex
import subprocess
import tempfile
from pathlib import Path

here = Path(__file__).resolve().parent
cc = shlex.split(os.environ.get("CAMERA_PERIOD_CC", "cc"))
guest_cc = shlex.split(os.environ.get("CAMERA_PERIOD_GUEST_CC", "cc"))
runner = shlex.split(os.environ.get("CAMERA_PERIOD_GUEST_RUNNER", ""))
with tempfile.TemporaryDirectory() as temporary:
    host = Path(temporary) / "period-host"
    guest = Path(temporary) / "period-guest"
    subprocess.run(cc + ["-O2", "-Wall", "-Wextra", "-Werror",
                         str(here / "test-doa3-camera-period.c"), "-o", str(host)], check=True)
    xbe = os.environ.get("DOA3_XBE")
    subprocess.run([str(host)] + ([xbe] if xbe else []), check=True)
    subprocess.run(guest_cc + ["-m32", "-nostdlib", "-static", "-ffreestanding",
                              "-fno-pie", "-no-pie", "-fno-stack-protector",
                              "-fno-builtin", "-O2", "-Wl,-e,_start",
                              str(here / "test-doa3-camera-period-guest.c"),
                              "-o", str(guest)], check=True)
    subprocess.run(runner + [str(guest)], check=True, timeout=30)
