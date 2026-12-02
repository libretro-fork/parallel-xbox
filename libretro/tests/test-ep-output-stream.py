# SPDX-License-Identifier: GPL-2.0-or-later
"""Production EP FIFO publication and real mirrored SPSC burst ownership."""
from pathlib import Path
import os
import re
import shlex
import subprocess
import sys
import tempfile

root = Path(sys.argv[1]).resolve()
compiler = shlex.split(sys.argv[2] if len(sys.argv) > 2 else "cc")
runner = shlex.split(os.environ.get("EP_OUTPUT_STREAM_RUNNER", ""))
flags = shlex.split(os.environ.get("EP_OUTPUT_STREAM_CFLAGS", "-fsanitize=undefined -fsanitize-undefined-trap-on-error"))
source = (root / "hw/xbox/mcpx/apu/dsp/gp_ep.c").read_text()

def function(name):
    match = re.search(r"^static (?:void|bool|uint32_t) " + name + r"\([^;{]*\)\s*\{", source, re.M)
    assert match, name
    end = source.index("{", match.start()) + 1
    depth = 1
    while depth:
        depth += (source[end] == "{") - (source[end] == "}")
        end += 1
    return source[match.start():end]

fifo = re.search(r"^#define FIFO_BOUND_MASK [^\n]+", source, re.M).group(0) + "\n" + "\n".join(function(name) for name in ("circular_scatter_gather_walk", "fifo_configuration", "ep_silence_run", "ep_fifo_walk"))
monitor = (root / "hw/xbox/mcpx/apu/monitor.c").read_text()
monitor = re.sub(r'^#include "(?:apu_int.h|dsp/gp_ep.h)"\n', "", monitor, flags=re.M).replace('#include "monitor.h"', '#include "hw/xbox/mcpx/apu/monitor.h"')
fixture = Path(__file__).with_suffix(".c").read_text().replace("/* MONITOR */", monitor).replace("/* FIFO */", fifo)
faults = {
    "outstanding-credit-drops-block": ("int16_t *mcpx_apu_monitor_begin_ahead(size_t frames)\n{\n    if (gp51_requested) return NULL;\n    if (mcpx_apu_monitor_aci_active()) return NULL;\n    return monitor_room(frames);\n}", "int16_t *mcpx_apu_monitor_begin_ahead(size_t frames)\n{\n    return apu_ahead ? NULL : monitor_room(frames);\n}"),
    "lost-block-credit": ("    apu_ahead++;", "    /* lost block credit */"),
    "queue-full-stalls-guest": ("d->dsp_state.ep_monitor_drops++;", "d->dsp_state.ep_monitor_drops++; return;"),
}
with tempfile.TemporaryDirectory(prefix="ep-output-stream-") as temporary:
    directory = Path(temporary)
    for name in ("production", *faults):
        code = fixture
        if name in faults:
            old, new = faults[name]
            assert code.count(old) == 1, (name, code.count(old))
            code = code.replace(old, new)
        c = directory / "test.c"
        exe = directory / "test"
        c.write_text(code)
        subprocess.run(compiler + ["-O2", "-std=gnu11", "-Wall", "-Wextra", "-Werror", "-Wno-unused-parameter", "-I" + str(root), "-I" + str(root / "libretro-common/include"), str(c), str(root / "libretro-common/queues/retro_spsc.c"), "-lm", *flags, "-o", str(exe)], check=True)
        result = subprocess.run(runner + [str(exe)], capture_output=True, timeout=60)
        if name == "production":
            sys.stdout.buffer.write(result.stdout)
            if result.returncode:
                sys.stderr.buffer.write(result.stderr)
            result.check_returncode()
        else:
            assert result.returncode and b"Assertion" in result.stderr, (name, result.returncode, result.stderr)
            print("Executable EP output fault rejected:", name, flush=True)
