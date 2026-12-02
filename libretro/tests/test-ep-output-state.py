# SPDX-License-Identifier: GPL-2.0-or-later
"""Actual output VMState/QEMUFile compatibility and complete queue tails."""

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
    "EP_OUTPUT_STATE_ARCH", "aarch64" if "aarch64" in compiler_text else ""
)
runner = shlex.split(os.environ.get("EP_OUTPUT_STATE_RUNNER", ""))
# PE/COFF retains unrelated reference sections without whole-program pruning.
# LTO discards unused settings/GLib paths while retaining the real tested code.
portable_link = ["-flto"] if os.name == "nt" else []
sanitizers = shlex.split(
    os.environ.get(
        "EP_OUTPUT_STATE_CFLAGS",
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
    "migration/vmstate.c",
    "migration/vmstate-types.c",
    "migration/qemu-file.c",
    "util/error.c",
    "libretro/glib/gcore.c",
    "hw/xbox/mcpx/apu/monitor.c",
    "libretro-common/queues/retro_spsc.c",
]
# Descriptor extraction keeps the actual VMState interpreter, scalar serializers,
# bounded QEMUFile implementation and real monitor queue intact.
apu = (root / "hw/xbox/mcpx/apu/apu.c").read_text()
schema = apu[apu.index("static int mcpx_apu_pre_load("):apu.index("/* Fixed-point values in place")]
# Retain the actual final post-load source selection; only outer timing/DSP
# service is modeled by the fixture.
schema += apu[apu.index("static void vp_fixed_from_float_bits("):apu.index("static void mcpx_apu_realize(")]
fixture = Path(__file__).with_suffix(".c").read_text()
mutations = {
    "clipped-surround-tail": (".num = MCPX_APU_MONITOR_STATE_FRAMES * 4,", ".num = MCPX_APU_MONITOR_STATE_FRAMES * 3,"),
    "missing-GP51-tag": ("        &vmstate_mcpx_apu_output_gp51,\n", ""),
    "missing-surround-tail": ("        &vmstate_mcpx_apu_output_surround,\n", ""),
    "wrong-surround-stride": ("d->saved_output.channels == libretro_audio_channels()", "true"),
    "missing-analog-source": ("        &vmstate_mcpx_apu_output_analog,\n", ""),
    "stale-analog-source": ("    d->saved_output.analog = false;", "    d->saved_output.analog = true;"),
    "analog-preference-ignored": ("d->saved_output.analog == (mcpx_apu_monitor_aci_active() == MCPX_AUDIO_AC97_ANALOG)", "true"),
    "missing-ACI-source": ("        &vmstate_mcpx_apu_output_aci,\n", ""),
    "stale-ACI-source": ("    d->saved_output.aci = false;", "    d->saved_output.aci = true;"),
    "source-preference-ignored": ("d->saved_output.aci == (mcpx_apu_monitor_aci_active() == MCPX_AUDIO_AC97_PCM)", "true"),

    "missing-tail-subsection": ("        &vmstate_mcpx_apu_output_tail,\n", ""),
    "clipped-save": ("d->saved_output.samples, MCPX_APU_MONITOR_STATE_FRAMES,", "d->saved_output.samples, MCPX_APU_MONITOR_LEGACY_STATE_FRAMES,"),
    "stale-tail-presence": ("d->saved_output.tail_loaded = false;", "d->saved_output.tail_loaded = true;"),
    "accept-missing-tail": ("(!d->saved_output.tail_loaded && d->saved_output.frames > MCPX_APU_MONITOR_LEGACY_STATE_FRAMES)", "false"),
}
source_fault_markers = {
    "clipped-surround-tail": "available==frames && !memcmp(p,samples,frames*formats[f][1]*2)",
    "missing-GP51-tag": "target.saved_output.gp51==formats[f][0]",
    "missing-surround-tail": "read_output(&vmstate_mcpx_apu_output,n,4)",
    "wrong-surround-stride": "available==64",
    "missing-analog-source": "target.saved_output.analog == (saved_aci == MCPX_AUDIO_AC97_ANALOG)",
    "stale-analog-source": "target.saved_output.analog == (saved_aci == MCPX_AUDIO_AC97_ANALOG)",
    "analog-preference-ignored": "available==64",
    "missing-ACI-source": "target.saved_output.aci == (saved_aci == MCPX_AUDIO_AC97_PCM)",
    "stale-ACI-source": "target.saved_output.aci == (saved_aci == MCPX_AUDIO_AC97_PCM)",
    "source-preference-ignored": "available==64",
}
with tempfile.TemporaryDirectory(prefix="ep-output-state-") as directory:
    tmp = Path(directory)
    generated = tmp / "ep-output-schema.inc"
    test = tmp / "test.c"
    test.write_text(fixture)
    exe = tmp / ("test.exe" if os.name == "nt" else "test")
    common = flags + [
        "-I" + str(root / "target/i386"),
        "-DCOMPILING_PER_TARGET",
        '-DCONFIG_TARGET="i386-softmmu-config-target.h"',
        '-DCONFIG_DEVICES="i386-softmmu-config-devices.h"',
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

    with ThreadPoolExecutor(max_workers=int(os.environ.get("EP_OUTPUT_STATE_JOBS", "1"))) as pool:
        objects = list(pool.map(compile_source, enumerate(sources)))
    for name in ("production", *mutations):
        modified = schema
        if name in mutations:
            old, new = mutations[name]
            assert schema.count(old) == 1, (name, schema.count(old))
            modified = schema.replace(old, new)
        generated.write_text(modified)
        obj = tmp / 'fixture.o'
        subprocess.run(compiler + common + ['-c', str(test), '-o', str(obj)], cwd=root, check=True)
        subprocess.run(compiler + objects + [str(obj), '-pthread', '-lm', '-Wl,--gc-sections', *portable_link, *sanitizers, '-o', str(exe)], cwd=root, check=True)
        result = subprocess.run(runner + [str(exe)], capture_output=True, timeout=60)
        if name == 'production':
            sys.stdout.buffer.write(result.stdout)
            if result.returncode:
                sys.stderr.buffer.write(result.stderr)
            result.check_returncode()
        else:
            assert result.returncode == 1 and b'EP output state line' in result.stderr, (name, result.returncode, result.stderr)
            if name in source_fault_markers:
                expected = re.sub(rb"\s+", b"", source_fault_markers[name].encode())
                assert expected in re.sub(rb"\s+", b"", result.stderr), (name, result.stderr)
            print('Executable output state fault rejected:', name, result.stderr.decode().strip(), flush=True)
