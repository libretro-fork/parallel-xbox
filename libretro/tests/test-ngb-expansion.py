#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Actual NGB RAM guards and transport with explicit CPU/migration adapters.

Synthetic metadata only. This does not qualify original media, a kernel boot,
gameplay, reference hardware or loading performance. Private live evidence is
documented separately; missing private coverage is never a public test pass.
"""
import argparse
import hashlib
import json
import os
from pathlib import Path
import shlex
import shutil
import subprocess
import tempfile

try:
    import resource
    resource.setrlimit(resource.RLIMIT_CORE, (0, 0))
except ImportError:
    pass

here = Path(__file__).resolve().parent
parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('--root', type=Path, default=here.parents[1])
parser.add_argument('--cc', action='append')
parser.add_argument('--base-only', action='store_true')
parser.add_argument('--suite', action='append', help='Run only the named fixture suite (default: all)')
parser.add_argument('--temporary-root', type=Path)
parser.add_argument('--report', type=Path)
parser.add_argument('--sanitize', action=argparse.BooleanOptionalAction,
                    default=os.name != 'nt')
args = parser.parse_args()
root = args.root.resolve()
compilers = args.cc or shlex.split(os.environ.get('CCS', 'gcc clang'))

def function(source, name):
    """Extract this simple actual binder, refusing ambiguous source changes."""
    marker = 'static bool ' + name + '(bool finishing)'
    assert source.count(marker) == 1, name
    start = source.index(marker)
    end = source.index('\n}', start) + 2
    return source[start:end]

kernel = (root/'patches/doa3/xemu-doa3-kernel-runtime.inc').read_text()
cpu_binding = function(kernel, 'doa3_handoff_cpu_context')
state = (root/'ui/libretro-state.c').read_text()
state = '\n'.join(line for line in state.splitlines()
                  if not line.startswith('#include') or 'xemu-ngb-empty-mm-ui-flow.inc' in line) + '\n'

source_guard = 'patches/ngb/xemu-ngb-source-guard.h'
protocol = 'patches/ngb/xemu-ngb-handoff.h'
consumer = 'patches/ngb/xemu-ngb-common-consumer.inc'
doa_provider = 'patches/doa3/xemu-doa3-handoff-provider.inc'
ngb_provider = 'patches/ngb/xemu-ngb-handoff-provider.inc'
cpu = 'ngb-handoff-cpu-actual.inc'
envelope = 'ngb-handoff-envelope-actual.inc'
# Each mutant has an independent assertion that must reject its executable.
suites = [
    ('common-consumer', [
        (consumer, 'if(pc!=0x18ea10||!ngb_ram_reduced)return false;', 'if(pc!=0x18ea10)return false;'),
        (consumer, 'expected,sizeof(expected))', 'source,sizeof(expected))'),
        (consumer, 'if(found||start!=lo', 'if(start!=lo'),
        (consumer, 'ok=ngb_common_source_pointers(ngb_consumer_offset,&graph);', 'ok=((void)ngb_common_source_pointers(ngb_consumer_offset,&graph),true);'),
        (consumer, '!memcmp(&before,&after,sizeof(before))', '((void)memcmp(&before,&after,sizeof(before)),true)'),
        (consumer, 'generation==xemu_ngb_retire_generation()&&foreign==xemu_doa3_retire_generation()', '(generation!=0&&foreign!=0)'),
        (consumer, 'final_lo==lo&&final_hi==hi&&final_bank==bank&&final_end==end', '((void)final_lo,(void)final_hi,(void)final_bank,(void)final_end,true)'),
        (consumer, 'lduw_le_p(r+20)!=77', 'false'),
        (consumer, 'e->eip==pc', 'true'),
        (consumer, 'ngb_consumer_record(cpu,lo,final_record)==found&&!memcmp(final_record,record,sizeof(record))', '(memcpy(final_record,record,sizeof(record)),true)'),
    ]),
    ('source-guard', [
        (source_guard, 'return hash==span->hash;', 'return true;'),
        (source_guard, 'if(bytes[i])return false;', 'if(false)return false;'),
        (source_guard, 'at+=(uint32_t)n;', 'at+=(uint32_t)n+1;')]),
    ('lower-owner', []),
    ('expansion-state', []),
    ('common-role', []),
    ('handoff', [
        (protocol, 'clock->generation++;', 'clock->generation+=0;'),
        (protocol, 'return clock->armed?NGB_HANDOFF_REFUSED:NGB_HANDOFF_ABSENT;',
         'return NGB_HANDOFF_ABSENT;'),
        (protocol, 'ngb_handoff_equal(ticket,&current)',
         '((void)current,ngb_handoff_equal(ticket,ticket))'),
        (protocol, '!new_proof', '((void)new_proof,false)')]),
    ('handoff-providers', [
        (doa_provider, 'doa3_handoff_cpu_context(finishing)&&', 'true&&'),
        (doa_provider, 'reservation.state==UNTRIED', 'true'),
        (doa_provider, '!motion_runtime.retiring.motion_bytes', 'true'),
        (ngb_provider, '!ngb_ram_bank_stage', 'true'),
        (ngb_provider, 'quiet&&ngb_handoff_canonical(read,opaque)',
         'quiet&&((void)read,(void)opaque,true)'),
        (ngb_provider, 'return ngb_retire_clock.armed||ngb_retiring_valid;',
         'return ngb_retire_clock.armed;'),
        (ngb_provider, 'ngb_retiring_valid=false;', 'ngb_retiring_valid=true;')]),
    ('handoff-cpu', [
        (cpu, 'bql_locked()', 'true'),
        (cpu, 'current_cpu==first_cpu', 'true'),
        (cpu, 'xemu_doa3_mm_init_entry==expected', 'true'),
        (cpu, 'doa3_mm_context(&X86_CPU(first_cpu)->env)', 'true')]),
    ('expansion-envelope', [
        (envelope, 'xemu_ngb_retire_pending() ||', ''),
        (envelope, 'xemu_doa3_retire_pending() ||', ''),
        (envelope, 'xemu_ngb_retire_cancel();', ';'),
        (envelope, 'xemu_doa3_retire_cancel();', ';'),
        (envelope, 'was_running && post_load_valid',
         'was_running && ((void)post_load_valid,true)')])]

if args.suite:
    assert set(args.suite) <= {name for name, _ in suites}, args.suite
    suites = [(name, mutations) for name, mutations in suites if name in args.suite]

results = []
for compiler in compilers:
    for suite, mutations in suites:
        with tempfile.TemporaryDirectory(prefix='ngb-expansion-',
                                         dir=args.temporary_root) as temporary:
            directory = Path(temporary)
            for title in ('ngb', 'doa3'):
                target = directory/'patches'/title
                target.mkdir(parents=True)
                for header in (root/'patches'/title).iterdir():
                    if header.suffix in ('.h','.inc'):
                        shutil.copyfile(header, target/header.name)
            for relative in (doa_provider, ngb_provider):
                shutil.copyfile(root/relative, directory/relative)
            (directory/cpu).write_text(cpu_binding)
            (directory/envelope).write_text(state)
            shutil.copyfile(here/('test-ngb-'+suite+'.c'), directory/'test.c')
            originals = {relative: (directory/relative).read_text()
                         for relative, _, _ in mutations}
            for index in range(1 if args.base_only else len(mutations)+1):
                for relative, text in originals.items():
                    (directory/relative).write_text(text)
                if index:
                    relative, before, after = mutations[index-1]
                    original = originals[relative]
                    # save, load and lr_state_load_pending ask
                    expected = (3 if suite == 'expansion-envelope' and index <= 2 else
                                2 if suite == 'common-consumer' and index in (2, 8) else 1)
                    assert original.count(before) == expected, (suite, before)
                    (directory/relative).write_text(original.replace(before, after))
                executable = directory/'test'
                flags = ['-std=c11', '-O1', '-g', '-Wall', '-Wextra', '-Werror']
                if args.sanitize:
                    flags += ['-fsanitize=address,undefined', '-fno-sanitize-recover=all']
                # Removing an adapter's only call can make that fixture helper
                # unused; mutated executables must still reach an assertion.
                if index and suite != 'common-consumer':
                    flags.append('-Wno-unused-function')
                subprocess.run(shlex.split(compiler)+flags+['-I'+str(directory),
                               str(directory/'test.c'), '-o', str(executable)],
                               check=True, timeout=60)
                run = subprocess.run([str(executable)], capture_output=True,
                                     text=True, timeout=180)
                if index:
                    if suite == 'common-consumer':
                        assert run.returncode == 100 and not run.stderr, (
                            compiler, suite, index, run.returncode, run.stdout, run.stderr)
                    else:
                        assert run.returncode != 0 and 'Assertion' in run.stderr, (
                            compiler, suite, index, run.returncode, run.stdout, run.stderr)
                else:
                    assert run.returncode == 0, (compiler, suite, run.stdout, run.stderr)
                    assert not any(marker in run.stderr for marker in (
                        'runtime error:', 'ERROR: AddressSanitizer',
                        'UndefinedBehaviorSanitizer')), (compiler, suite, run.stderr)
                results.append(dict(compiler=compiler, suite=suite, mutation=index,
                                    returncode=run.returncode, stdout=run.stdout))
                print(compiler, suite, index,
                      'assertion rejected' if index else run.stdout.strip(), flush=True)

report = dict(status='PASS actual NGB helper/provider/state transport controls'+(' BASES ONLY' if args.base_only else ''),
              results=results,
              sanitizers=['ASan', 'UBSan'] if args.sanitize else [],
              binder_sha256=hashlib.sha256(cpu_binding.encode()).hexdigest(),
              state_source_sha256=hashlib.sha256(state.encode()).hexdigest(),
              limits=['Provider source/pool/canonical proofs and runtime globals are explicit adapters.',
                      'CPU struct/kernel-register checks and device migration are explicit adapters.',
                      'PFN fixture tests execute the real role-pool validator on synthetic metadata.',
                      'Original media, native kernel/lifecycle, full gameplay and performance require separate qualification.'])
if args.report:
    args.report.write_text(json.dumps(report, indent=2)+'\n')
print('UNQUALIFIED here: original-media/live-kernel/full-game/hardware/performance coverage')
if not args.sanitize:
    print('UNQUALIFIED here: sanitizer coverage (functional controls only)')
