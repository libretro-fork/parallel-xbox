#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Prepare/run the asset-free full-QEMU crossing-instruction ROM.

Preparation is CPU-only. Running requires an already built core and harness
and a graphics context (the ordinary harness creates one even for this CPU
ROM). It is deliberately explicit: --run is never implied by --core.
No proprietary BIOS, game, EEPROM or HDD image is used.
"""
import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import shlex
import subprocess


def sha(path):
    return hashlib.sha256(Path(path).read_bytes()).hexdigest()


def ledger(text):
    return dict(re.findall(r'^(audio_hash|ram_size|peek_0x[0-9a-f]+)=(\S+)',
                           text, re.M))


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('checkout', type=Path)
    p.add_argument('--output', type=Path, required=True)
    p.add_argument('--nasm', default='nasm')
    p.add_argument('--core', type=Path)
    p.add_argument('--parent-core', type=Path)
    p.add_argument('--harness', type=Path)
    p.add_argument('--runner', default='', help='e.g. wine, split with shlex')
    p.add_argument('--vulkan', action='store_true')
    p.add_argument('--run', action='store_true', help='requires a GPU/context lease')
    p.add_argument('--timeout', type=int, default=120)
    a = p.parse_args()
    root = a.checkout.resolve()
    out = a.output.resolve()
    rom = root / 'libretro/tests/rom'
    system = out / 'system'
    xemu = system / 'parallel-xbox'
    xemu.mkdir(parents=True, exist_ok=True)
    bios = xemu / 'Complex_4627v1.03.bin'
    boot = xemu / 'mcpx_1.0.bin'
    listing = out / 'direct-crosspage.lst'
    subprocess.run([a.nasm, '-f', 'bin', '-o', str(boot),
                    str(rom / 'bootrom.asm')], check=True)
    subprocess.run([a.nasm, '-f', 'bin', '-I' + str(rom) + os.sep,
                    '-l', str(listing), '-o', str(bios),
                    str(rom / 'direct-crosspage.asm')], check=True)
    assert boot.stat().st_size == 512
    assert bios.stat().st_size == 0x100000
    # Check assembled boundary placement independently from source labels.
    assembly = listing.read_text()
    labels = {}
    lines = assembly.splitlines()
    for i, line in enumerate(lines):
        for name in ('mov_image', 'fp_image', 'branch_image', 'rep_image'):
            if re.search(r'\b' + name + r':\s*$', line):
                m = re.search(r'^\s*\d+\s+([0-9A-F]{8})\s', lines[i+1])
                assert m, (name, lines[i+1])
                labels[name] = int(m[1], 16)
    data = bios.read_bytes()
    assert data[labels['mov_image']+0xffe:labels['mov_image']+0x1001] == b'\x8b\x46\x10'
    assert data[labels['fp_image']+0xffa:labels['fp_image']+0x1001] == b'\x2e\xd8\x0d\x00\x00\x3e\x00'
    assert data[labels['branch_image']+0xffc:labels['branch_image']+0xffe] == b'\x0f\x84'
    assert data[labels['rep_image']+0xfff:labels['rep_image']+0x1001] == b'\xf3\xa5'
    result = {
        'bios_sha256': sha(bios), 'boot_sha256': sha(boot),
        'source_sha256': sha(rom / 'direct-crosspage.asm'),
        'runner_sha256': sha(__file__), 'assembled_boundary_offsets': labels,
        'prepared': True, 'executed': False,
        'guest_cases': 11,
        'limits': [
            'No NX test: Xbox non-PAE page tables have no executable-disable bit.',
            'No MMIO/subpage exactly-once fetch claim: no instrumented device observer.',
            'Guest success alone does not prove a specific Direct TB was admitted.',
            'Single-vCPU ROM cannot force host page-lock contention/-3 restart.',
        ],
    }
    if a.run:
        if not a.core or not a.harness:
            p.error('--run requires --core and --harness')
        cores = [('candidate', a.core.resolve())]
        if a.parent_core:
            cores.insert(0, ('parent', a.parent_core.resolve()))
        results = []
        for label, core in cores:
            for boost in ('disabled', 'enabled'):
                reference = None
                for cpu in ('recompiler', 'direct'):
                    tag = f'{label}-{boost}-{cpu}'
                    cmd = shlex.split(a.runner) + [str(a.harness.resolve()),
                        str(core), str(system), '--frames', '60', '--strict',
                        '--opt', 'xemu_use_dsp=disabled',
                        '--opt', 'xemu_hard_fpu=disabled',
                        '--opt', 'xemu_cpu_core=' + cpu,
                        '--opt', 'xemu_cpu_boost=' + boost]
                    if a.vulkan:
                        cmd += ['--vulkan', '--opt', 'xemu_renderer=vulkan']
                    for address in (0x300000, 0x300004, 0x300028, 0x30002c, 0x300030):
                        cmd += ['--peek', hex(address)]
                    env = dict(os.environ, XEMU_XD_STATS='1')
                    proc = subprocess.run(cmd, env=env, stdout=subprocess.PIPE,
                        stderr=subprocess.STDOUT, text=True, timeout=a.timeout)
                    (out / (tag + '.log')).write_text(proc.stdout)
                    assert proc.returncode == 0, (tag, proc.returncode)
                    values = ledger(proc.stdout)
                    assert values.get('peek_0x300000') == '0x4b4f5058', (tag, values)
                    assert values.get('peek_0x300004') == '0x00000000', (tag, values)
                    assert int(values['peek_0x300028'], 16) == 3, (tag, values)
                    if reference is None:
                        reference = values
                    else:
                        assert values == reference, (tag, values, reference)
                    # The count is available on Linux; never silently qualify
                    # a non-Direct host or Windows build lacking this log.
                    direct_observed = bool(re.search(r'Direct x86: [1-9][0-9]* blocks', proc.stdout))
                    results.append({'tag': tag, 'core_sha256': sha(core),
                        'ledger': values, 'direct_blocks_observed': direct_observed,
                        'command': cmd})
        # Cross-version comparison is semantic, not all RAM: JIT-independent
        # paging accessed/dirty bookkeeping need not form a memory hash oracle.
        all_ledgers = [r['ledger'] for r in results]
        assert all(x == all_ledgers[0] for x in all_ledgers)
        result.update(executed=True, runs=results)
    (out / 'summary.json').write_text(json.dumps(result, indent=2) + '\n')
    print(json.dumps(result, indent=2))


if __name__ == '__main__':
    main()
