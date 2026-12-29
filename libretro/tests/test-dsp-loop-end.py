# SPDX-License-Identifier: GPL-2.0-or-later
"""DO loops that end in the middle of code the DSP JIT made for another loop.

A block looks once, at its entry, whether a loop ends before its last
instruction, and is made again up to there if so. Random programs run one
routine under loops that end at each of its instructions, in random order,
on the JIT and on the interpreter (dspdiff.c)."""

from pathlib import Path
import os
import random
import shlex
import subprocess
import sys
import tempfile

root = Path(sys.argv[1]).resolve()
compiler = sys.argv[2] if len(sys.argv) > 2 else "cc"
runner = shlex.split(os.environ.get("DSP_PROGRAM_RUNNER", ""))
JIT = "hw/xbox/mcpx/apu/dsp/jit/dspjit.c"

# clr a, add x0,a, mac, move x:(r0),x0, move a,x:(r0)+, add b,a, move #,y0
WORDS = [[0x200013], [0x200040], [0x2000D2], [0x44E000], [0x565800],
         [0x200010], [0x46F400, None]]


def program(seed):
    rng = random.Random(seed)
    routine, ends, inner = [], [], []
    for _ in range(rng.randint(8, 60)):
        words = [rng.getrandbits(24) if w is None else w
                 for w in rng.choice(WORDS)]
        if len(words) == 2:
            inner.append(len(routine))  # no loop ends at a first word
        routine += words
        ends.append(len(routine) - 1)
    routine.append(0x00000C)  # rts
    base = 0x300
    main = [0x0A8581, 0x000000, 0x08F485, 0x000002,  # the ROM's frame wait
            0x60F400, 0x000100, 0x46F400, 0x020000]
    at = 0x200
    code = []
    for _ in range(24):
        # do #n,<in the routine>; jmp routine: it returns once the loop ends
        code.append((at, [0x060080 | rng.randint(1, 5) << 8,
                          base + rng.choice(ends), 0x0C0000 | base]))
        # and with a loop around that ends elsewhere, or nowhere
        far = rng.choice([0x7FF] + [base + i for i in inner])
        main += [0x060280, far, 0x0D0000 | base, 0x00008C]  # do; jsr; enddo
        main += [0x0D0000 | at]
        if rng.random() < 0.5:
            main += [0x060280, far, 0x0D0000 | at, 0x00008C]
        at += 3
    main += [0x08F484, 0x000001, 0x0AF080, 0x000000]  # halt; jmp 0
    assert len(main) < 0x200
    memory = [0] * 0x400
    memory[:len(main)] = main
    for address, words in code:
        memory[address:address + 3] = words
    memory[base:base + len(routine)] = routine
    return memory[:base + len(routine) + 2]


def build(directory, name, source):
    """dspdiff with this text for the JIT's source"""
    line = next(l for l in subprocess.check_output(
        ["make", "-Bn", "CC=" + compiler,
         *(["ARCH=aarch64"] if "aarch64" in compiler else []), "dspdiff"],
        cwd=root, text=True).replace("\\\n", " ").splitlines()
        if " -o " in l and "dspdiff.c" in l)
    command = shlex.split(line)
    exe = directory / (name + (".exe" if os.name == "nt" else ""))
    command[command.index("-o") + 1] = str(exe)
    text = directory / (name + ".c")
    text.write_text(source.replace('#include "../interp/', '#include "interp/')
                    .replace('#include "dspjit.h"', '#include "jit/dspjit.h"')
                    .replace('#include "host.h"', '#include "jit/host.h"'))
    command = [str(text) if part.endswith("/jit/dspjit.c") else part
               for part in command]
    subprocess.run(command, cwd=root, check=True)
    return exe


def run(exe, listing, seed):
    return subprocess.run(
        [*runner, str(exe), "--frames", "4", "--seed", str(seed),
         "--max-cycles", "2000000", str(listing)],
        capture_output=True, text=True, timeout=120)


with tempfile.TemporaryDirectory(prefix="dsp-loop-end-") as temporary:
    tmp = Path(temporary)
    source = (root / JIT).read_text()
    listings = []
    for seed in range(1, 41):
        listing = tmp / f"{seed}.inc"
        listing.write_text("".join(f"        dd 0x{w:06X}\n"
                                   for w in program(seed)))
        listings.append((listing, seed))
    exe = build(tmp, "actual", source)
    for listing, seed in listings:
        result = run(exe, listing, seed)
        if result.returncode == 2:
            print("no JIT on this host")
            sys.exit(0)
        assert result.returncode == 0, (seed, result.stdout, result.stderr)
    print(f"PASS: {len(listings)} programs of DO loops ending inside each "
          "other's code")
    mutations = {
        "no look at the loop's end": (
            "h_cmp_ri12(e, 0, T0, t->last_at - pc);",
            "h_cmp_ri12(e, 0, T0, 0);"),
        "the look one instruction short": (
            "h_cmp_ri12(e, 0, T0, t->last_at - pc);",
            "h_cmp_ri12(e, 0, T0, t->last_at > pc ? t->last_at - pc - 1 : 0);"),
        "no check at the block's end": (
            "    if (t->loop_active) {\n        h_cmp_mem32_imm(e, REG_CORE, "
            "REGOFF(DSP_REG_LA), in->next - 1);",
            "    if (false) {\n        h_cmp_mem32_imm(e, REG_CORE, "
            "REGOFF(DSP_REG_LA), in->next - 1);"),
    }
    for number, (label, (old, new)) in enumerate(mutations.items()):
        assert source.count(old) == 1, label
        exe = build(tmp, f"mutant{number}", source.replace(old, new))
        rejected = False
        for listing, seed in listings:
            try:
                rejected = run(exe, listing, seed).returncode == 1
            except subprocess.TimeoutExpired:
                rejected = True
            if rejected:
                break
        assert rejected, label
        print("Negative control rejected:", label)
