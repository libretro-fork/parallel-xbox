# SPDX-License-Identifier: GPL-2.0-or-later
"""Actual DSP VMState streams, including old streams restored over live GP/EP."""

from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
import os
import re
import shlex
import subprocess
import sys
import tempfile

root = Path(sys.argv[1]).resolve()
compiler_text = sys.argv[2] if len(sys.argv) > 2 else "cc"
compiler = shlex.split(compiler_text)
arch = os.environ.get(
    "DSP_EXEC_MIGRATION_ARCH", "aarch64" if "aarch64" in compiler_text else ""
)
runner = shlex.split(os.environ.get("DSP_EXEC_MIGRATION_RUNNER", ""))
# PE/COFF retains unrelated reference sections without whole-program pruning.
# LTO discards unused settings/GLib paths while retaining the real tested code.
portable_link = ["-flto"] if os.name == "nt" else []
sanitizers = shlex.split(
    os.environ.get(
        "DSP_EXEC_MIGRATION_CFLAGS",
        "-fsanitize=undefined -fsanitize-undefined-trap-on-error",
    )
)
# The production test target supplies the core's supported includes/CPU flags.
dry = subprocess.check_output(
    [
        "make",
        "-Bn",
        "CC=" + compiler_text,
        *(["ARCH=" + arch] if arch else []),
        "dspdmaspans",
    ],
    cwd=root,
    text=True,
)
commands = [
    shlex.split(line)
    for line in dry.splitlines()
    if " -o " in line and "test-dsp-dma-spans.c" in line
]
assert len(commands) == 1
command = commands[0]
assert command[: len(compiler)] == compiler
output = command.index("-o")
flags = [
    part
    for index, part in enumerate(command[len(compiler) :], len(compiler))
    if part != "-o" and index != output + 1 and not part.endswith(".c")
]
sources = [
    part
    for part in command[len(compiler) :]
    if part.endswith(".c") and not part.endswith("test-dsp-dma-spans.c")
]
sources += [
    "hw/xbox/mcpx/apu/dsp/dsp.c",
    "migration/vmstate.c",
    "migration/vmstate-types.c",
    "migration/qemu-file.c",
    "util/error.c",
    "libretro/glib/gcore.c",
]
# Descriptor extraction keeps the actual VMState interpreter, scalar serializers,
# bounded QEMUFile implementation and both DSP engines intact.
apu = (root / "hw/xbox/mcpx/apu/apu.c").read_text()
schema = apu[
    apu.index("static bool vp_dsp_dma_read_count_needed(") : apu.index(
        "const VMStateDescription vmstate_vp_ssl_data"
    )
]
# Remove only the test harness allocator definitions: the linked production GLib
# implementation supplies them along with migration's real error allocation.
harness = (root / "libretro/tests/dspdiff.c").read_text()
a = harness.index("void *g_malloc(size_t n)")
b = harness.index("/* The memory around a DSP", a)
harness = harness[:a] + harness[b:]
fixture = Path(__file__).with_suffix(".c").read_text()
mutations = {
    "missing-cycle-counter": (
        "        VMSTATE_UINT32(core.cycle_count, DSPState),\n",
        "",
    ),
    "missing-halt-phase": (
        "        VMSTATE_BOOL(core.halt_requested, DSPState),\n",
        "",
    ),
    "retained-live-phase": ("    .pre_load = vp_dsp_execution_pre_load,\n", ""),
    "EP-restored-as-GP": ("dsp->core.is_gp = dsp->is_gp;", "dsp->core.is_gp = true;"),
    "unconditional-subsection": (
        "return dsp->core.cycle_count || dsp->core.halt_requested;",
        "return true;",
    ),
}
with tempfile.TemporaryDirectory(prefix="dsp-execution-migration-") as directory:
    tmp = Path(directory)
    (tmp / "dsp-execution-dspdiff.inc").write_text(harness)
    generated = tmp / "dsp-execution-schema.inc"
    test = tmp / "test.c"
    test.write_text(fixture)
    exe = tmp / ("test.exe" if os.name == "nt" else "test")
    common = flags + [
        "-ffunction-sections",
        "-fdata-sections",
        "-Werror=implicit-function-declaration",
        "-I" + str(root / "libretro/tests"),
        "-I" + str(tmp),
        *portable_link,
        *sanitizers,
    ]

    def compile_source(item):
        index, source = item
        obj = tmp / ("source-" + str(index) + ".o")
        subprocess.run(
            compiler + common + ["-c", str(root / source), "-o", str(obj)],
            cwd=root,
            check=True,
        )
        return str(obj)

    with ThreadPoolExecutor(max_workers=4) as pool:
        objects = list(pool.map(compile_source, enumerate(sources)))
    for name in ("production", *mutations):
        modified = schema
        if name in mutations:
            old, new = mutations[name]
            assert modified.count(old) == 1, name
            modified = modified.replace(old, new, 1)
        generated.write_text(modified)
        obj = tmp / "fixture.o"
        subprocess.run(
            compiler + common + ["-c", str(test), "-o", str(obj)], cwd=root, check=True
        )
        subprocess.run(
            compiler
            + objects
            + [
                str(obj),
                "-pthread",
                "-Wl,--gc-sections",
                *portable_link,
                *sanitizers,
                "-o",
                str(exe),
            ],
            cwd=root,
            check=True,
        )
        result = subprocess.run(
            runner
            + [str(exe)]
            + (["--legacy-only"] if name == "retained-live-phase" else []),
            capture_output=True,
            timeout=60,
        )
        if name == "production":
            sys.stdout.buffer.write(result.stdout)
            if result.returncode:
                sys.stderr.buffer.write(result.stderr)
            result.check_returncode()
        else:
            assert (
                result.returncode == 1
                and b"DSP execution migration line" in result.stderr
            ), (name, result.returncode, result.stderr)
            print("Negative control rejected:", name, flush=True)
