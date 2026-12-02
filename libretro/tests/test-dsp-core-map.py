# SPDX-License-Identifier: GPL-2.0-or-later
"""Exercise the actual interpreter/JIT data map and required fault controls."""
from pathlib import Path
import os
import shlex
import subprocess
import sys
import tempfile

root = Path(sys.argv[1]).resolve()
compiler = sys.argv[2] if len(sys.argv) > 2 else "cc"
options = ["CC=" + compiler]
if "aarch64" in compiler:
    options.append("ARCH=aarch64")
dry_run = subprocess.check_output(
    ["make", "-Bn", *options, "dspymemory"], cwd=root, text=True
)
commands = [
    shlex.split(line)
    for line in dry_run.splitlines()
    if " -o " in line and "test-dsp-y-memory.c" in line
]
assert len(commands) == 1
fixture = str(Path(__file__).with_suffix(".c").resolve())
command = [
    fixture if argument.endswith("test-dsp-y-memory.c") else argument
    for argument in commands[0]
]
default_flags = (
    "-fsanitize=undefined -fsanitize-undefined-trap-on-error"
    if os.name == "nt"
    else "-fsanitize=address,undefined -fno-omit-frame-pointer"
)
command += shlex.split(os.environ.get("DSP_CORE_MAP_CFLAGS", default_flags))
runner = shlex.split(os.environ.get("DSP_CORE_MAP_RUNNER", ""))

# Each fault recompiles its changed production translation unit only. Shared
# objects retain the same architecture and sanitizer flags as the positive.
with tempfile.TemporaryDirectory(prefix="dsp-core-map-") as temporary:
    directory = Path(temporary)
    sources = [argument for argument in command if argument.endswith(".c")]
    common = [argument for argument in command if not argument.endswith(".c")]
    output_index = common.index("-o")
    del common[output_index : output_index + 2]
    common.append("-I" + str(root / "hw/xbox/mcpx/apu/dsp/jit"))
    objects = []
    for index, source in enumerate(sources):
        obj = directory / f"source-{index}.o"
        subprocess.run(
            common + ["-c", source, "-o", str(obj)], cwd=root, check=True
        )
        objects.append(str(obj))

    def link_and_run(inputs, name, negative=False):
        executable = directory / name
        subprocess.run(
            common + inputs + ["-o", str(executable)], cwd=root, check=True
        )
        result = subprocess.run(
            runner + [str(executable)], capture_output=True, timeout=120
        )
        if negative:
            assert result.returncode and b"Core map line" in result.stderr, (
                name, result.stdout, result.stderr
            )
            print("Required core-map fault rejected:", name, flush=True)
        else:
            sys.stdout.buffer.write(result.stdout)
            sys.stderr.buffer.write(result.stderr)
            result.check_returncode()

    link_and_run(objects, "production")
    if not os.environ.get("DSP_CORE_MAP_SKIP_FAULTS"):
        mutations = [
            (
                "constructor-core-identity", "dsp_c.c",
                "core->is_gp = dsp->is_gp;", "/* omitted core identity */",
            ),
            (
                "EP-read-limit", "interp/dsp_cpu.c",
                "if (address < (dsp->is_gp ? DSP_GP_YRAM_SIZE : DSP_EP_YRAM_SIZE)) return dsp->yram[address];",
                "if (address < DSP_GP_YRAM_SIZE) return dsp->yram[address];",
            ),
            (
                "EP-write-limit", "interp/dsp_cpu.c",
                "if (address < (dsp->is_gp ? DSP_GP_YRAM_SIZE : DSP_EP_YRAM_SIZE)) {",
                "if (address < DSP_GP_YRAM_SIZE) {",
            ),
            (
                "EP-lend-limit", "interp/dsp_cpu.c",
                "return end <= (dsp->is_gp ? DSP_GP_YRAM_SIZE : DSP_EP_YRAM_SIZE) ?",
                "return end <= DSP_GP_YRAM_SIZE ?",
            ),
            (
                "ROM-index", "interp/dsp_cpu.c",
                "ep_yrom[address - DSP_YROM_BASE]",
                "ep_yrom[(address - DSP_YROM_BASE + 1) % DSP_YROM_SIZE]",
            ),
            (
                "EP-scalar-mix", "interp/dsp_cpu.c",
                "dsp->is_gp && address >= DSP_MIXBUFFER_BASE",
                "address >= DSP_MIXBUFFER_BASE",
            ),
            (
                "Y-variable-fast", "jit/dspjit.c",
                "addr, t->core->is_gp ? DSP_GP_YRAM_SIZE : DSP_EP_YRAM_SIZE",
                "addr, DSP_GP_YRAM_SIZE",
            ),
            (
                "Y-absolute-fast", "jit/dspjit.c",
                "single_ram_address(t->core->is_gp,",
                "single_ram_address(true,",
            ),
            (
                "XY-absolute-fast", "jit/dspjit.c",
                "paired_ram_address(t->core->is_gp,",
                "paired_ram_address(true,",
            ),
            (
                "EP-native-mix", "jit/dspjit.c",
                "if (t->core->is_gp) {", "if (true) {",
            ),
        ]
        for name, suffix, old, new in mutations:
            index = next(
                i for i, source in enumerate(sources) if source.endswith(suffix)
            )
            original = (root / sources[index]).read_text()
            assert old in original, name
            mutant = directory / (name + ".c")
            mutant.write_text(original.replace(old, new))
            obj = directory / (name + ".o")
            subprocess.run(
                common + ["-c", str(mutant), "-o", str(obj)],
                cwd=root, check=True
            )
            changed_objects = objects.copy()
            changed_objects[index] = str(obj)
            link_and_run(changed_objects, name, negative=True)
