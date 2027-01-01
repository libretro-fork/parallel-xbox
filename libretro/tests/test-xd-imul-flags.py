#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Inject comparison-side IMUL flag errors; actual translator corpus must fail."""
import os, pathlib, platform, subprocess, sys, tempfile


def main():
    if platform.system() != 'Linux' or platform.machine() != 'x86_64':
        print('test-xd-imul-flags: needs x86-64 Linux, skipped')
        return 0
    root = pathlib.Path(sys.argv[1] if len(sys.argv) > 1 else '.').resolve()
    cc = sys.argv[2] if len(sys.argv) > 2 else 'cc'
    tests = root / 'libretro/tests'
    source = (tests / 'test-xd-translate.c').read_text()
    seam = 'if (!flags_equal(s->eflags, env.cc_src, c->flags_mask)) {'
    assert source.count(seam) == 1
    for flag, name in ((1, 'CF'), (0x800, 'OF'), (0x200, 'outside-FLAGS'),
                       (0x80000000, 'high-bit')):
        with tempfile.TemporaryDirectory() as tmp:
            checkout = pathlib.Path(tmp)
            target = checkout / 'target/i386'
            target.mkdir(parents=True)
            (target / 'direct').symlink_to(root / 'target/i386/direct')
            (target / 'tcg').symlink_to(root / 'target/i386/tcg')
            (checkout / 'accel').symlink_to(root / 'accel')
            copied = checkout / 'libretro/tests'
            copied.mkdir(parents=True)
            (copied / 'test-xd-translate.py').write_text(
                (tests / 'test-xd-translate.py').read_text())
            (copied / 'test-xd-translate.c').write_text(source.replace(
                seam, 'if (c->flags_mask == 0x801) env.cc_src ^= %du;\n                ' % flag + seam))
            run = subprocess.run([sys.executable, str(copied / 'test-xd-translate.py'),
                                  str(checkout), cc], env=dict(os.environ, XD_ITERS='1'),
                                 text=True, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
            assert run.returncode != 0 and 'flags' in run.stdout and 'FAIL' in run.stdout, run.stdout
            print('IMUL %s corruption correctly rejected' % name)
    return 0


if __name__ == '__main__':
    sys.exit(main())
