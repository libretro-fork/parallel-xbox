#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""The sine and cosine of the x87's FSIN and FCOS (test-x87-trig.c).

  test-x87-trig.py CHECKOUT [CC]

X87_TRIG_CFLAGS adds compiler flags (sanitizers), X87_TRIG_RUNNER runs the
program of a cross compiler (wine, qemu-aarch64 -L ...).
"""
import os, shlex, subprocess, sys, tempfile


def main():
    root = os.path.abspath(sys.argv[1]) if len(sys.argv) > 1 else os.getcwd()
    cc = sys.argv[2] if len(sys.argv) > 2 else os.environ.get('CC', 'cc')
    env = lambda n: shlex.split(os.environ.get('X87_TRIG_' + n, ''))
    with tempfile.TemporaryDirectory() as tmp:
        exe = os.path.join(tmp, 'x87-trig.exe')
        subprocess.check_call(
            shlex.split(cc) + ['-O2', '-std=gnu11', '-Wall', '-Wextra',
                               '-Werror',
                               '-I' + os.path.join(root, 'target', 'i386',
                                                   'tcg')] + env('CFLAGS') +
            ['-o', exe, os.path.join(root, 'libretro', 'tests',
                                     'test-x87-trig.c'), '-lm'])
        return subprocess.call(env('RUNNER') + [exe])


if __name__ == '__main__':
    sys.exit(main())
