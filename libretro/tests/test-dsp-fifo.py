# SPDX-License-Identifier: GPL-2.0-or-later
"""Run production DMA, GP/EP FIFO, SGE and peripheral paths together."""

from pathlib import Path
import os, re, shlex, subprocess, sys, tempfile

r = Path(sys.argv[1]).resolve()
cc = shlex.split(sys.argv[2] if len(sys.argv) > 2 else "cc")
gp = (r / "hw/xbox/mcpx/apu/dsp/gp_ep.c").read_text()
dsp = (r / "hw/xbox/mcpx/apu/dsp/dsp.c").read_text()
dma = (r / "hw/xbox/mcpx/apu/dsp/dsp_dma.c").read_text()
dma = "\n".join(x for x in dma.splitlines() if not x.startswith("#include"))


def function(source, name):
    m = re.search(
        r"^(?:static )?(?:void|bool|uint32_t|uint64_t) " + name + r"\([^;{]*\)\s*\{",
        source,
        re.M,
    )
    assert m, name
    end = source.index("{", m.start()) + 1
    depth = 1
    while depth:
        depth += (source[end] == "{") - (source[end] == "}")
        end += 1
    return source[m.start() : end]


bound_mask = re.search(r"^#define FIFO_BOUND_MASK [^\n]+", gp, re.M).group(0)
fifo = (
    bound_mask
    + "\n"
    + "\n".join(
        function(gp, n)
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
timer = function(dsp, "dsp_timer_cycles") + "\n"
peripheral = timer + dsp[
    dsp.index("uint32_t read_peripheral(") : dsp.index("void dsp_start_frame_impl(")
]
fixture = Path(__file__).with_suffix(".c").read_text()
code = (
    fixture.replace("/* PRODUCTION DMA */", dma)
    .replace("/* PRODUCTION FIFO */", fifo)
    .replace("/* PRODUCTION PERIPHERALS */", peripheral)
)
assert (
    "d->gp.dsp->dma.fifo_valid = gp_fifo_valid;" in gp
    and "d->ep.dsp->dma.fifo_valid = ep_fifo_valid;" in gp
)
flags = [
    "-O2",
    "-std=gnu11",
    "-Wall",
    "-Wextra",
    "-Werror",
    "-Wno-unused-parameter",
    "-I" + str(r),
] + shlex.split(
    os.environ.get(
        "DSP_FIFO_CFLAGS", "-fsanitize=undefined -fsanitize-undefined-trap-on-error"
    )
)
runner = shlex.split(os.environ.get("DSP_FIFO_RUNNER", ""))
faults = {
    "bound-mask": (
        "#define FIFO_BOUND_MASK 0x00ffff00u",
        "#define FIFO_BOUND_MASK 0x00ffffffu",
    ),
    "below-base-clamp": (
        "assert(base < end && cur < end);",
        "assert(base < end && cur < end);\n    if (cur < base) cur = base;",
    ),
    "cursor-bits": (
        "return *base < *end && *cur < *end;",
        "*cur &= FIFO_BOUND_MASK; return *base < *end && *cur < *end;",
    ),
    "missing-preflight": (
        "!s->fifo_valid(s->rw_opaque, buf_id, transfer_size, direction)",
        "false && !s->fifo_valid(s->rw_opaque, buf_id, transfer_size, direction)",
    ),
    "lost-raw-next": ("s->next_block = current_block;", "s->next_block = addr;"),
    "lost-old-eol": ("s->eol = previous_eol;", "s->eol = false; (void)previous_eol;"),
    "false-idle": (
        "s->eol = previous_eol;\n            return;",
        "s->eol = previous_eol;\n            s->control &= ~DMA_CONTROL_RUNNING; return;",
    ),
    "replay-first-node": (
        "s->next_block = current_block;",
        "s->next_block = s->start_block;",
    ),
    "missing-input-route": (
        "if (buf_id <= 3) {\n                s->fifo_walk",
        "if (false && buf_id <= 3) {\n                s->fifo_walk",
    ),
}
with tempfile.TemporaryDirectory(prefix="dsp-fifo-") as tmp:
    p = Path(tmp)
    src = p / "test.c"
    binary = p / "test.exe"
    for name in ["production", *faults]:
        source = code
        if name in faults:
            old, new = faults[name]
            assert source.count(old) == 1, (name, source.count(old))
            source = source.replace(old, new, 1)
        src.write_text(source)
        subprocess.run(cc + flags + [str(src), "-o", str(binary)], check=True)
        result = subprocess.run(runner + [str(binary)], capture_output=True, timeout=60)
        if name == "production":
            sys.stdout.buffer.write(result.stdout)
            if result.returncode:
                sys.stderr.buffer.write(result.stderr)
            result.check_returncode()
        else:
            assert result.returncode and b"DSP FIFO line" in result.stderr, (
                name,
                result.stdout,
                result.stderr,
            )
            print("Required FIFO fault rejected:", name)
