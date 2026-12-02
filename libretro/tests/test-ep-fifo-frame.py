# SPDX-License-Identifier: GPL-2.0-or-later
"""Exercise production EP FIFO and circular walkers using fragmented SGE lends."""

from pathlib import Path
import os, re, shlex, subprocess, sys, tempfile

r = Path(sys.argv[1]).resolve()
cc = shlex.split(sys.argv[2] if len(sys.argv) > 2 else "cc")
s = (r / "hw/xbox/mcpx/apu/dsp/gp_ep.c").read_text()


def function(name):
    m = re.search(r"^static (?:void|bool|uint32_t) " + name + r"\([^;{]*\)\s*\{", s, re.M)
    assert m, name
    end = s.index("{", m.start()) + 1
    depth = 1
    while depth:
        depth += (s[end] == "{") - (s[end] == "}")
        end += 1
    return s[m.start() : end]


bound_mask = re.search(r"^#define FIFO_BOUND_MASK [^\n]+", s, re.M).group(0)
code = bound_mask + "\n" + "\n".join(
    function(n)
    for n in ("circular_scatter_gather_walk", "fifo_configuration", "ep_silence_run", "ep_fifo_walk")
)
fixture = Path(__file__).with_suffix(".c").read_text()
faults = {
    "short-write-sunk": ("len == sizeof(d->dsp_state.ep_spare)", "true"),
    "multiple-frames-sunk": (
        "len == sizeof(d->dsp_state.ep_spare)",
        "len % sizeof(d->dsp_state.ep_spare) == 0",
    ),
    "input-sunk": ("if (dir && index == 0 &&", "if (index == 0 &&"),
    "other-port-sunk": ("if (dir && index == 0 &&", "if (dir &&"),
    "missing-publish": (
        "mcpx_apu_monitor_end_stream(q, 256);",
        "(void)mcpx_apu_monitor_end_stream;",
    ),
    "spare-counted-as-published": (
        "d->dsp_state.ep_monitor_drops++;",
        "mcpx_apu_monitor_end_stream((int16_t *)d->dsp_state.ep_spare, 256); d->dsp_state.ep_monitor_drops++;",
    ),
    "missing-silence": ("fn = ep_silence_run;", "(void)ep_silence_run;"),
    "sink-ac97": ("d->monitor.point != MCPX_APU_DEBUG_MON_AC97", "true"),
}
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
        "EP_FIFO_FRAME_CFLAGS",
        "-fsanitize=undefined -fsanitize-undefined-trap-on-error",
    )
)
runner = shlex.split(os.environ.get("EP_FIFO_FRAME_RUNNER", ""))
with tempfile.TemporaryDirectory(prefix="ep-fifo-frame-") as tmp:
    p = Path(tmp)
    for name in ["production", *faults]:
        source = code
        if name in faults:
            old, new = faults[name]
            assert source.count(old) == 1, (name, source.count(old))
            source = source.replace(old, new, 1)
        c = p / "test.c"
        binary = p / "test.exe"
        c.write_text(fixture.replace("/* PRODUCTION */", source))
        subprocess.run(cc + flags + [str(c), "-o", str(binary)], check=True)
        result = subprocess.run(
            runner + [str(binary)] + (["--focused"] if name != "production" else []),
            capture_output=True,
            timeout=120,
        )
        if name == "production":
            sys.stdout.buffer.write(result.stdout)
            if result.returncode:
                sys.stderr.buffer.write(result.stderr)
            result.check_returncode()
        else:
            assert result.returncode and b"EP FIFO frame line" in result.stderr, (
                name,
                result.stdout,
                result.stderr,
            )
            print("Required EP FIFO frame fault rejected:", name)
