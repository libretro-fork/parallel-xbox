# SPDX-License-Identifier: GPL-2.0-or-later
"""Use a separately linked native Windows core to check actual ACI wire states.

Requires an already built checkout and its ordinary production objects. Builds
only one test-only replacement ACI object, a separate DLL and a harness. The
clean core/object stay intact. The saved files are device sections, not complete
retro_serialize containers. Requires a native OpenGL context for machine startup.
"""
import argparse
import json
import os
from pathlib import Path
import subprocess


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('checkout', type=Path)
    parser.add_argument('output', type=Path)
    args = parser.parse_args()
    assert os.name == 'nt', 'native Windows core fixture'
    repo = args.checkout.resolve()
    output = args.output.resolve()
    output.mkdir(parents=True, exist_ok=False)
    assert (repo / 'parallel_xbox_libretro.dll').is_file(), 'build clean core first'
    env = dict(os.environ)
    env['PATH'] = 'C:/msys64/mingw64/bin;C:/msys64/usr/bin;' + env['PATH']
    make = 'C:/msys64/usr/bin/make.exe'
    shell = 'C:/msys64/usr/bin/sh.exe'
    wrapper = output / 'aci-wire.c'
    wrapper.write_text(
        '#include "hw/xbox/mcpx/aci.c"\n'
        '#include "libretro/tests/test-aci-state-wire.inc"\n')
    object_name = (output / 'aci-wire.o').as_posix()
    dll = output / 'aci-wire.dll'
    lines = subprocess.check_output(
        [make, '-n', '-W', 'hw/xbox/mcpx/aci.c', 'hw/xbox/mcpx/aci.o'],
        cwd=repo, env=env, text=True).splitlines()
    compile_line = next(line for line in lines if ' -c -o ' in line)
    compile_line = compile_line.replace(
        '-c -o hw/xbox/mcpx/aci.o hw/xbox/mcpx/aci.c',
        '-c -o ' + object_name + ' ' + wrapper.as_posix())
    assert object_name in compile_line
    lines = subprocess.check_output(
        [make, '-n', 'TARGET=' + dll.as_posix(), 'all'],
        cwd=repo, env=env, text=True).splitlines()
    index = next(i for i, line in enumerate(lines) if line.startswith('gcc -o '))
    link = '\n'.join(lines[index:])
    assert link.count('./hw/xbox/mcpx/aci.o') == 1
    link = link.replace('./hw/xbox/mcpx/aci.o', object_name)
    script = output / 'build.sh'
    script.write_bytes(('set -e\n' + compile_line + '\n' + link + '\n').encode())
    with (output / 'build.log').open('wb') as log:
        subprocess.run([shell, script.as_posix()], cwd=repo, env=env,
                       stdout=log, stderr=subprocess.STDOUT, check=True)

    harness = (repo / 'libretro/tests/harness.c').read_text()
    harness = harness.replace('   void (*p_run)(void);',
                              '   void (*p_run)(void);\n   int (*p_aci_wire)(void);', 1)
    harness = harness.replace('   SYM(p_run, "retro_run");',
                              '   SYM(p_run, "retro_run");\n'
                              '   SYM(p_aci_wire, "aci_state_wire_probe");\n'
                              '   if (!p_aci_wire) return 91;', 1)
    assert harness.count('      p_run();\n      d = now_us() - a;') == 1
    harness = harness.replace('      p_run();\n      d = now_us() - a;',
                              '      p_run();\n'
                              '      if (run_no == 0 && p_aci_wire()) return 92;\n'
                              '      d = now_us() - a;', 1)
    harness_source = output / 'harness.c'
    harness_source.write_text(harness)
    executable = output / 'harness.exe'
    subprocess.run([
        'C:/msys64/mingw64/bin/gcc.exe', '-O2', '-std=gnu99', '-Wall',
        '-I' + str(repo / 'deps/vulkan-headers'),
        '-I' + str(repo / 'libretro-common/include'),
        str(harness_source), '-o', str(executable),
        '-lopengl32', '-lgdi32', '-static',
    ], cwd=repo, env=env, check=True)
    system = output / 'system'
    roms = system / 'parallel-xbox'
    roms.mkdir(parents=True)
    subprocess.run(['C:/msys64/usr/bin/nasm.exe', '-f', 'bin', '-o', str(roms / 'mcpx_1.0.bin'),
                    str(repo / 'libretro/tests/rom/bootrom.asm')],
                   env=env, check=True)
    subprocess.run(['C:/msys64/usr/bin/nasm.exe', '-f', 'bin',
                    '-I' + str(repo / 'libretro/tests/rom') + '/',
                    '-o', str(roms / 'Complex_4627v1.03.bin'),
                    str(repo / 'libretro/tests/rom/rep.asm')],
                   env=env, check=True)
    command = [str(executable), str(dll), str(system), '--frames', '2',
               '--opt', 'xemu_use_dsp=disabled']
    result = subprocess.run(command, cwd=output, env=env,
                            capture_output=True, timeout=120)
    (output / 'stdout.log').write_bytes(result.stdout)
    (output / 'stderr.log').write_bytes(result.stderr)
    print(result.stdout.decode(errors='replace'), end='')
    print(result.stderr.decode(errors='replace'), end='')
    result.check_returncode()
    assert b'ACI actual VMState/QEMUFile disk sections PASS' in result.stdout
    (output / 'results.json').write_text(json.dumps({
        'checkout': str(repo),
        'full_clean_core': str(repo / 'parallel_xbox_libretro.dll'),
        'actual_vmstate_and_qemufile': True,
        'real_pci_and_timer_descriptions': True,
        'device_section_files': {
            str(v): (output / ('aci-v%d.section' % v)).stat().st_size
            for v in (1, 2, 3)
        },
        'whole_retro_serialize_container': False,
    }, indent=2) + '\n')


if __name__ == '__main__':
    main()
