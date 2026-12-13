"""Compile the actual BIN binder with the shared synthetic source seam."""
from pathlib import Path
import os, shlex, subprocess, tempfile
from doa3_file_test import headers

here = Path(__file__).resolve().parent
base = headers()['xemu-doa3-file-assets.h']
changes = {
    'actual-esi': ('c->worker_item!=0x4a104a+bank*6', 'false'),
    'full-raw-id': ('doa3_file_asset(c->raw_id,c->caller)', 'doa3_file_asset(c->raw_id&65535u,c->caller)'),
    'item-character': ('item[1]!=p->character', 'false'),
    'frame-copy': ('v[4]!=c->raw_id', 'false'),
    'destination': ('dest!=c->destination', 'false'),
    'source': ('if(h!=doa3_file_bin_asset_guards[i].hash)return false;', 'if(false)return false;'),
}
for cc in shlex.split(os.environ.get('CCS', os.environ.get('CC', 'gcc clang'))):
    with tempfile.TemporaryDirectory(prefix='doa3-bin-assets-') as name:
        folder = Path(name)
        source = folder/'test.c'
        source.write_bytes((here/'test-doa3-file-bin-assets.c').read_bytes())
        variants = [('actual', base)]
        for label, (old, new) in changes.items():
            assert old in base, label
            altered = base.replace(old, new)
            if label == 'full-raw-id':
                altered = altered.replace('v[1]!=c->raw_id', '(v[1]&65535u)!=(c->raw_id&65535u)')
                altered = altered.replace('v[4]!=c->raw_id', '(v[4]&65535u)!=(c->raw_id&65535u)')
                altered = altered.replace('!=c->raw_id||', '!=(c->raw_id&65535u)||')
            variants.append((label, altered))
        for label, header in variants:
            (folder/'xemu-doa3-file-assets.h').write_text(header)
            exe = folder/'test'
            subprocess.run([cc, '-std=c11', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                            '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                            str(source), '-o', str(exe)], check=True)
            result = subprocess.run([str(exe)], capture_output=True, text=True, timeout=30)
            assert (result.returncode == 0) == (label == 'actual'), (cc, label, result.stdout, result.stderr)
            if label == 'actual':
                print(cc, result.stdout.strip(), flush=True)
        print(cc, 'six BIN binding mutants killed', flush=True)
