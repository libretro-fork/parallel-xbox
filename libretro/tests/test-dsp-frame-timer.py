# SPDX-License-Identifier: GPL-2.0-or-later
"""Actual GP timer instructions, callback positions, source clock and saved state."""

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
    "DSP_GP_TIMER_ARCH", "aarch64" if "aarch64" in compiler_text else ""
)
runner = shlex.split(os.environ.get("DSP_GP_TIMER_RUNNER", ""))
# PE/COFF retains unrelated reference sections without whole-program pruning.
# LTO discards unused settings/GLib paths while retaining the real tested code.
portable_link = ["-flto"] if os.name == "nt" else []
sanitizers = shlex.split(
    os.environ.get(
        "DSP_GP_TIMER_CFLAGS",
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
# Use the actual common peripheral/start-frame functions, including callbacks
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
    'frame-rate': ('hw/xbox/mcpx/apu/dsp/dsp.c', 'dsp->timer_frame_cycles += DSP_GP_TIMER_FRAME_CYCLES;', 'dsp->timer_frame_cycles += DSP_GP_TIMER_FRAME_CYCLES - 1;', 1),
    'EP-watchdog-enabled': ('hw/xbox/mcpx/apu/dsp/dsp.c', 'v = dsp->is_gp && (dsp->timer_ctl & 1) ?', 'v = (dsp->timer_ctl & 1) ?', 1),
    'restart-ignored': ('hw/xbox/mcpx/apu/dsp/dsp.c', 'dsp->timer_restart = dsp_timer_cycles(dsp);', 'dsp->timer_restart = 0;', 1),
    'backwards-frame-clock': ('hw/xbox/mcpx/apu/dsp/dsp.c', 'MAX(previous, dsp->timer_frame_cycles)', 'dsp->timer_frame_cycles', 1),
    'counter-reset-restarts-clock': ('hw/xbox/mcpx/apu/dsp/dsp.c', 'dsp->timer_cycles_origin = current;', '(void)current;', 1),
    'stale-native-cycle-view': ('hw/xbox/mcpx/apu/dsp/dsp_c.c', 'return core->cycle_count + core->jit_io_cycles;', 'return core->cycle_count;', 1),
    'frozen-native-REP-view': ('hw/xbox/mcpx/apu/dsp/jit/dspjit.c', 'h_mul_rri(e, 0, T0, T0, t->rep_cycles);', 'h_mov_ri(e, T0, 0);', 1),
    'leaked-native-callback-position': ('hw/xbox/mcpx/apu/dsp/jit/dspjit.c', 'h_st32_imm(e, REG_CORE, OFF(jit_io_cycles), 0);', '/* omitted transient cleanup */', 2),
    'missing-timer-state': (None, '        &vmstate_vp_dsp_timer,\n', '', 1),
    'stale-legacy-registers': (None, '    dsp->timer_ctl = dsp->timer_period = dsp->timer_cycle_origin = 0;\n', '', 1),
}
# The production source timeline is advanced on the GP owner immediately before
# its existing counter reset, without touching EP cadence or execution budgets.
def wiring(text):
    call = '        dsp_timer_frame_tick(d->gp.dsp);'
    reset = '        dsp_set_cycle_count(d->gp.dsp, 0);'
    assert text.count(call) == 1 and text.index(call) < text.index(reset)
    assert 'dsp_timer_frame_tick(d->ep.dsp)' not in text
caller = (root / 'hw/xbox/mcpx/apu/dsp/gp_ep.c').read_text()
wiring(caller)
try:
    wiring(caller.replace('dsp_timer_frame_tick(d->gp.dsp);', '/* omitted timer tick */'))
except AssertionError:
    print('Negative wiring control rejected: missing GP source tick', flush=True)
else:
    raise AssertionError('missing GP source-tick control escaped')

with tempfile.TemporaryDirectory(prefix="dsp-gp-timer-") as directory:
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
        result = subprocess.run(runner + [str(exe)], capture_output=True, timeout=60)
        if name == 'production':
            sys.stdout.buffer.write(result.stdout)
            if result.returncode:
                sys.stderr.buffer.write(result.stderr)
            result.check_returncode()
        else:
            assert result.returncode == 1 and b'DSP GP timer line' in result.stderr, (name, result.returncode, result.stderr)
            print('Negative control rejected:', name, flush=True)
