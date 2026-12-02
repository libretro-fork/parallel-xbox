# SPDX-License-Identifier: GPL-2.0-or-later
"""Pure ALU source clocks, actual REP, timer callbacks and mid-REP streams."""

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
    "DSP_ALU_CLOCKS_ARCH", "aarch64" if "aarch64" in compiler_text else ""
)
runner = shlex.split(os.environ.get("DSP_ALU_CLOCKS_RUNNER", ""))
# PE/COFF retains unrelated reference sections without whole-program pruning.
# LTO discards unused settings/GLib paths while retaining the real tested code.
portable_link = ["-flto"] if os.name == "nt" else []
sanitizers = shlex.split(
    os.environ.get(
        "DSP_ALU_CLOCKS_CFLAGS",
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
# Use the actual common peripheral functions, including callbacks
# reached from real guest instructions; remove the comparison harness stubs.
for name in ('read_peripheral', 'write_peripheral', 'dsp_start_frame_impl'):
    match = re.search(r'^(?:uint32_t|void) ' + name + r'\(', harness, re.M)
    assert match, name
    start = harness.index('{', match.start())
    end, depth = start + 1, 1
    while depth:
        depth += (harness[end] == '{') - (harness[end] == '}')
        end += 1
    harness = harness[:match.start()] + harness[end:]

fixture = Path(__file__).with_suffix(".c").read_text()
mutations = {
 'NOP-native-old-clock': ('hw/xbox/mcpx/apu/dsp/jit/dspjit.c', 't->cyc += dsp56k_base_cycles(in->inst);', 't->cyc += in->inst == 0 ? 2 : dsp56k_base_cycles(in->inst);', 1),
 'NOP-old-clock': ('hw/xbox/mcpx/apu/dsp/interp/dsp_cpu.c', 'dsp->instr_cycle = dsp56k_base_cycles(dsp->cur_inst);', 'dsp->instr_cycle = dsp->cur_inst == 0 ? 2 : dsp56k_base_cycles(dsp->cur_inst);', 1),
 'fallback-old-clock': ('hw/xbox/mcpx/apu/dsp/jit/dspjit.c', 'h_st16_imm(e, REG_CORE, OFF(instr_cycle), dsp56k_base_cycles(in->inst));', 'h_st16_imm(e, REG_CORE, OFF(instr_cycle), 2);', 1),
 'interpreter-old-clock': ('hw/xbox/mcpx/apu/dsp/interp/dsp_cpu.c', 'dsp->instr_cycle = dsp56k_base_cycles(dsp->cur_inst);', 'dsp->instr_cycle = 2;', 1),
 'native-old-clock': ('hw/xbox/mcpx/apu/dsp/jit/dspjit.c', 't->cyc += dsp56k_base_cycles(in->inst);', 't->cyc += 2;', 1),
}

with tempfile.TemporaryDirectory(prefix="dsp-alu-clocks-") as directory:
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
        selected = list(objects)
        test.write_text(fixture)
        if name in mutations:
            source, old, new, count = mutations[name]
            original = (root / source).read_text() if source else schema
            assert original.count(old) == count, (name, original.count(old))
            changed = original.replace(old, new)
            if source:
                c = tmp / 'mutant.c'
                c.write_text(changed)
                mutation_obj = tmp / 'mutant.o'
                subprocess.run(compiler + common + ['-I' + str((root / source).parent), '-c', str(c), '-o', str(mutation_obj)], cwd=root, check=True)
                index = next(i for i, path in enumerate(sources) if (root / path).resolve() == (root / source).resolve())
                selected[index] = str(mutation_obj)
            else:
                modified = changed
        generated.write_text(modified)
        obj = tmp / 'fixture.o'
        subprocess.run(compiler + common + ['-c', str(test), '-o', str(obj)], cwd=root, check=True)
        subprocess.run(compiler + selected + [str(obj), '-pthread', '-Wl,--gc-sections', *portable_link, *sanitizers, '-o', str(exe)], cwd=root, check=True)
        result = subprocess.run(runner + [str(exe)], cwd=root, capture_output=True, timeout=60)
        if name == 'production':
            sys.stdout.buffer.write(result.stdout)
            if result.returncode:
                sys.stderr.buffer.write(result.stderr)
            result.check_returncode()
        else:
            assert result.returncode == 1 and b'DSP frame continuation line' in result.stderr, (name, result.returncode, result.stderr)
            print('Negative control rejected:', name, flush=True)
