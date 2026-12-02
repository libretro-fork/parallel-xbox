# SPDX-License-Identifier: GPL-2.0-or-later
"""Run incoming FIFO items through both actual DSP engines and code caches."""

from pathlib import Path
import os, re, shlex, subprocess, sys, tempfile

r = Path(sys.argv[1]).resolve()
cc = sys.argv[2] if len(sys.argv) > 2 else "cc"
gp = (r / "hw/xbox/mcpx/apu/dsp/gp_ep.c").read_text()


def function(name):
    m = re.search(
        r"^static (?:void|bool|uint32_t) " + name + r"\([^;{]*\)\s*\{", gp, re.M
    )
    assert m, name
    end = gp.index("{", m.start()) + 1
    depth = 1
    while depth:
        depth += (gp[end] == "{") - (gp[end] == "}")
        end += 1
    return gp[m.start() : end]


bound_mask = re.search(r"^#define FIFO_BOUND_MASK [^\n]+", gp, re.M).group(0)
fifo = (
    bound_mask
    + "\n"
    + "\n".join(
        function(n)
        for n in (
            "scatter_gather_walk",
            "circular_scatter_gather_walk",
            "fifo_configuration",
            "gp_fifo_valid",
            "ep_fifo_valid",
            "gp_fifo_walk",
            "ep_silence_run",
            "ep_fifo_walk",
        )
    )
)
code = (
    Path(__file__).with_suffix(".c").read_text().replace("/* PRODUCTION FIFO */", fifo)
)
with tempfile.TemporaryDirectory(prefix="fifo-backends-") as tmp:
    p = Path(tmp)
    src = p / "test.c"
    binary = p / ("test.exe" if os.name == "nt" else "test")
    src.write_text(code)
    options = ["CC=" + cc] + (["ARCH=aarch64"] if "aarch64" in cc else [])
    dry = subprocess.check_output(
        ["make", "-Bn", *options, "dspdmaspans"], cwd=r, text=True
    )
    commands = [
        shlex.split(x)
        for x in dry.splitlines()
        if " -o " in x and "test-dsp-dma-spans.c" in x
    ]
    assert len(commands) == 1
    command = commands[0]
    command[command.index("-o") + 1] = str(binary)
    command = [str(src) if x.endswith("test-dsp-dma-spans.c") else x for x in command]
    command += ["-I" + str(r / "libretro/tests")] + shlex.split(
        os.environ.get(
            "DSP_FIFO_BACKENDS_CFLAGS",
            "-fsanitize=undefined -fsanitize-undefined-trap-on-error",
        )
    )
    subprocess.run(command, cwd=r, check=True)
    subprocess.run(
        shlex.split(os.environ.get("DSP_FIFO_BACKENDS_RUNNER", "")) + [str(binary)],
        check=True,
        timeout=60,
    )
