#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""What the shaders translated to AIR compute, against their SPIR-V on Vulkan.

   test-spv-air-gpu.py <root> <corpus> [--every N] [--first K] [--rounds R] [--only F,...]

The corpus is what  seedshaders data/shader_seeds.bin <corpus> air  writes:
every stage of every state in the seed dictionary as the Metal renderer has
it, and the libraries they become. metal/air_native.py takes each library
apart, holds the AIR to LLVM's rules and Metal's, and makes this machine's
code of it; test-spv-air-gpu.c runs that and the SPIR-V on the first Vulkan
device (VK_ICD_FILENAMES: Mesa's lavapipe will do) with the same random
values. --every N takes every Nth function, from the Kth, for a test that has
to be short: all of them take some two core hours.

Needs clang, opt and llvm-dis (14 to 18), a C compiler, the Vulkan loader.
AIR_OPT35, the opt of LLVM 3.5, has that read each library too.
"""
import argparse
import os
from pathlib import Path
import subprocess
import sys
import tempfile

HERE = Path(__file__).resolve().parent
CHUNK = 64

parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
parser.add_argument("root", type=Path)
parser.add_argument("corpus", type=Path)
parser.add_argument("--cc", default=os.environ.get("CC", "cc"))
parser.add_argument("--every", type=int, default=1)
parser.add_argument("--first", type=int, default=0)
parser.add_argument("--only", help="these functions alone, as their libraries are called, with commas between")
parser.add_argument("--rounds", type=int, default=2)
args = parser.parse_args()
root, corpus = args.root.resolve(), args.corpus.resolve()

# each function once, with the modules it is from
work, seen = [], set()
for line in sorted((corpus / "states.txt").read_text().splitlines()):
    vertex, geometry, pixel, points = line.split()
    name = vertex + "_" + (geometry if geometry != "-" else "p" if points == "1" else "-")
    if name not in seen:
        seen.add(name)
        work.append((name, "%s %s - %s 0 -1" % (vertex, geometry, points)))
    if pixel not in seen:
        seen.add(pixel)
        work.append((pixel, "- - %s 0 -1 0" % pixel))
if not work:
    sys.exit("no functions in " + str(corpus))
total, work = len(work), work[args.first % args.every::args.every]
if args.only:
    work = [w for w in work if w[0] in args.only.split(",")]

failed = 0
with tempfile.TemporaryDirectory(prefix="spv-air-") as tmp:
    tmp = Path(tmp)
    common = root / "libretro-common"
    pgraph = root / "hw/xbox/nv2a/pgraph"
    subprocess.run([args.cc, "-O1", "-std=gnu11", "-Wall", "-ffunction-sections", "-Wl,--gc-sections",
                    "-Wl,--export-dynamic-symbol=mtlsim_*", "-I", root, "-I", HERE, "-I", root / "deps/vulkan-headers",
                    "-isystem", root / "deps/spirv-headers/include", "-I", common / "include",
                    HERE / "test-spv-air-gpu.c", pgraph / "d3d/spv-air.c", pgraph / "spv/glslc.c",
                    pgraph / "spv/glslc_lex.c", common / "hash/lrc_hash.c", common / "features/features_cpu.c",
                    common / "compat/compat_strl.c", "-o", tmp / "test", "-ldl", "-lm", "-l:libvulkan.so.1"], check=True)
    for at in range(0, len(work), CHUNK):
        part = work[at:at + CHUNK]
        (tmp / "list").write_text("".join(
            "%s\n" % (what.rsplit(" ", 2)[0] + (" %d -1" % n if what.endswith("-1") else " -1 %d" % n))
            for n, (name, what) in enumerate(part)))
        made = subprocess.run([sys.executable, HERE / "metal/air_native.py", tmp / "native.so"]
                              + [corpus / (name + ".metallib") for name, what in part])
        done = made.returncode or subprocess.run(
            [tmp / "test", tmp / "native.so", corpus, tmp / "list", str(args.rounds)]).returncode
        if done == 77:
            sys.exit("UNQUALIFIED: no Vulkan device")
        failed += done != 0
        print("%d of %d functions%s" % (at + len(part), len(work), ": FAILED" if done else ""), flush=True)
print("%d of the corpus's %d functions, %d parts failed: %s"
      % (len(work), total, failed, "FAIL" if failed else "PASS"))
sys.exit(failed != 0)
