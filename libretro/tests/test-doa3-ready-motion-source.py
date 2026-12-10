#!/usr/bin/env python3
"""Pure motion metadata contract; no game payloads or Vulkan dependency."""
import os, shlex, subprocess, tempfile
from pathlib import Path
root = Path(__file__).resolve().parents[2]
cc = shlex.split(os.environ.get('CC', 'gcc'))
flags = shlex.split(os.environ.get('CFLAGS', '-O1 -g'))
runner = shlex.split(os.environ.get('TEST_RUNNER', ''))
files = ['libretro/tests/test-doa3-ready-motion-source.c',
         'libretro/tests/test-doa3-ready-source-common-fixture.h',
         'patches/doa3/xemu-doa3-ready-motion-source.h',
         'patches/doa3/xemu-doa3-ready-source-common.h',
         'patches/doa3/xemu-doa3-retain-profiles.h',
         'patches/doa3/xemu-doa3-ready-read.h']
texts = {f: (root / f).read_text() for f in files}
motion = 'patches/doa3/xemu-doa3-ready-motion-source.h'
source = 'patches/doa3/xemu-doa3-ready-source-common.h'
mutants = [
    ('omit-guard', motion, '!DOA3_READY_SOURCE_GUARDS(read, opaque)', 'false'),
    ('omit-member-size', motion, 'count != rounded / 2048u', '(count != rounded / 2048u && false)'),
    ('omit-preceding-sectors', motion, 'sector += n;', '(void)n;'),
    ('wrong-base-sector', motion, 'sector = 256', 'sector = 257'),
    ('rounded-logical', motion, 'value.file_bytes = profile->bytes;', 'value.file_bytes = rounded;'),
    ('omit-source-fnv', motion, 'value.source_fnv64 = profile->source_fnv64;', 'value.source_fnv64 = 0;'),
    ('cached-handle', source, 'if(same&&drs32(e))return false;', '(void)same;'),
    ('namespace-mismatch', source, 'fast!=target', 'false'),
]
with tempfile.TemporaryDirectory(prefix='doa3-motion-source-') as name:
    temp = Path(name)
    for path, text in texts.items():
        dest = temp / path; dest.parent.mkdir(parents=True, exist_ok=True)
        dest.write_text(text)
    def run(label, negative=False):
        exe = temp / (label + ('.exe' if os.name == 'nt' else ''))
        subprocess.run(cc + ['-std=c11', '-Wall', '-Wextra', '-Werror'] + flags +
            [str(temp / files[0]), '-o', str(exe)], check=True)
        result = subprocess.run(runner + [str(exe)], capture_output=True,
                                text=True, timeout=60)
        if negative:
            assert result.returncode != 0 and ('assert' in result.stderr.lower()), (
                label, result.returncode, result.stdout, result.stderr)
            print('rejected ' + label)
        else:
            assert result.returncode == 0, (result.returncode, result.stdout, result.stderr)
            print(result.stdout.strip())
    run('positive')
    if not os.environ.get('READY_MOTION_SOURCE_SKIP_MUTANTS'):
        for label, file, old, new in mutants:
            assert texts[file].count(old) == 1, (label, old)
            (temp / file).write_text(texts[file].replace(old, new))
            run(label, True)
            (temp / file).write_text(texts[file])
print('ready-motion-source driver PASS')
