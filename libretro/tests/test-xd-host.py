#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""The x86 direct CPU core's mirror of guest memory (test-xd-host.c).

  test-xd-host.py CHECKOUT [CC]

x86-64 Linux; elsewhere it says so and passes. XD_CFLAGS adds compiler
flags (sanitizers).
"""
import os, platform, subprocess, sys, tempfile


def main():
    root = os.path.abspath(sys.argv[1]) if len(sys.argv) > 1 else os.getcwd()
    cc = sys.argv[2] if len(sys.argv) > 2 else os.environ.get('CC', 'cc')
    if platform.system() != 'Linux' or platform.machine() != 'x86_64':
        print('test-xd-host: needs x86-64 Linux, skipped')
        return 0
    here = os.path.join(root, 'libretro', 'tests')
    src = os.path.join(root, 'target', 'i386', 'direct')
    with tempfile.TemporaryDirectory() as tmp:
        exe = os.path.join(tmp, 'xd-host-test')
        flags = os.environ.get('XD_CFLAGS', '').split()
        subprocess.check_call([cc, '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                               '-pthread', '-I' + src] + flags +
                              ['-o', exe, os.path.join(here, 'test-xd-host.c'),
                               os.path.join(src, 'xd-host.c')])
        return subprocess.call([exe])


if __name__ == '__main__':
    sys.exit(main())
