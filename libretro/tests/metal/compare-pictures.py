#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Two renderers' pictures of the same frames, compared.

   compare-pictures.py <harness command ...> --a "<flags>" --b "<flags>" [--from N] [--to N] [--step N] [--keep DIR]

Runs the harness command twice, once with each renderer's flags, for the
picture of every STEPth frame by the frontend's count, and says of each
frame that is not the same how many pixels differ and by how much at most, in
steps of 255. The exit code is 1 where one differs by more than one step."""
import argparse
import os
import shlex
import subprocess
import sys
import tempfile

parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
parser.add_argument("--a", required=True)
parser.add_argument("--b", required=True)
parser.add_argument("--from", dest="first", type=int, default=10)
parser.add_argument("--to", type=int, default=5870)
parser.add_argument("--step", type=int, default=20)
parser.add_argument("--keep")
parser.add_argument("command", nargs="+")
args, extra = parser.parse_known_args()
command = args.command + extra
frames = list(range(args.first, args.to + 1, args.step))


def pictures(flags, folder):
    os.makedirs(folder, exist_ok=True)
    shots = []
    for n in frames:
        shots += ["--shot", str(n), os.path.join(folder, "%05d.ppm" % n)]
    run = subprocess.run(command + shlex.split(flags) + ["--strict", "--shots-shown", "--frames",
                                                          str(args.to + 10)] + shots,
                         stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    if run.returncode:
        sys.stdout.buffer.write(run.stdout[-3000:])
        sys.exit("compare-pictures.py: the run with %s exited %d" % (flags, run.returncode))


def load(path):
    with open(path, "rb") as f:
        data = f.read()
    head = data.split(b"\n", 3)
    return head[1], head[3]


with tempfile.TemporaryDirectory() as tmp:
    where = args.keep or tmp
    one, two = os.path.join(where, "a"), os.path.join(where, "b")
    pictures(args.a, one)
    pictures(args.b, two)
    same = near = 0
    far = []
    for n in frames:
        name = "%05d.ppm" % n
        if not os.path.exists(os.path.join(one, name)) or not os.path.exists(os.path.join(two, name)):
            far.append((n, "no picture"))
            continue
        a, b = load(os.path.join(one, name)), load(os.path.join(two, name))
        if a == b:
            same += 1
            continue
        if a[0] != b[0]:
            far.append((n, "%s and %s" % (a[0].decode(), b[0].decode())))
            continue
        by = [abs(x - y) for x, y in zip(a[1], b[1])]
        pixels = sum(1 for i in range(0, len(by), 3) if by[i] or by[i + 1] or by[i + 2])
        if max(by) > 1:
            far.append((n, "%d pixels, by up to %d" % (pixels, max(by))))
        else:
            near += 1
    for n, what in far:
        print("frame %d: %s" % (n, what))
    print("%d pictures: %d the same, %d with pixels one step of 255 apart, %d with more"
          % (len(frames), same, near, len(far)))
    sys.exit(bool(far))
