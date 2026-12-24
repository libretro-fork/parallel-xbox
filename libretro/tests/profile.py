#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""profile.py <harness --profile file> <core.dll> [function in the thread]

Where a thread's time went, from the harness's stack samples: by function,
what it ran itself and with all it called, as a share of the wall time. The
core's functions by nm, other modules by name. The thread is the one that
has the named function in its stacks (pfifo_thread: the GPU's front)."""
import bisect, collections, re, subprocess, sys

path, core = sys.argv[1:3]
want = sys.argv[3] if len(sys.argv) > 3 else 'pfifo_thread'
modules, threads, ticks, cpus = [], collections.defaultdict(list), [], []
freq = 1e7
for line in open(path):
    f = line.split()
    if f[0] == 'M':
        modules.append((int(f[1], 16), int(f[2], 16), ' '.join(f[3:])))
    elif f[0] == 'T':
        ticks.append(int(f[1]))
        cpus.append(int(f[2]))
    elif f[0] == 'F':
        freq = float(f[1])
    elif f[0] == 'S':
        threads[f[1]].append((int(f[2]), [int(x, 16) for x in f[3:]]))
modules.sort()
base = int(re.search(r'ImageBase\s+(\w+)', subprocess.run(
    ['x86_64-w64-mingw32-objdump', '-p', core], capture_output=True,
    text=True).stdout).group(1), 16)
symbols = []
for line in subprocess.run(['x86_64-w64-mingw32-nm', '-n', core],
                           capture_output=True, text=True).stdout.split('\n'):
    f = line.split()
    if len(f) == 3 and f[1] in 'tT':
        symbols.append((int(f[0], 16) - base, f[2]))
starts = [s[0] for s in symbols]
names = {}


def name(pc):
    if pc not in names:
        i = bisect.bisect(modules, (pc, 1 << 62, '')) - 1
        n = '?'
        if i >= 0 and pc < modules[i][0] + modules[i][1]:
            n = modules[i][2]
            if n.lower() in core.lower():
                k = bisect.bisect(starts, pc - modules[i][0]) - 1
                n = symbols[k][1] if k >= 0 else n
        names[pc] = n
    return names[pc]


found = [t for t, s in threads.items()
         if any(want == name(pc) for _, pcs in s[:400] for pc in pcs)]
wall = (ticks[-1] - ticks[0]) / freq
print('%.1f s, %.1f s of CPU time in all threads' %
      (wall, (cpus[-1] - cpus[0]) / 1e7))
for t in found:
    samples = threads[t]
    own, total = collections.Counter(), collections.Counter()
    for _, pcs in samples:
        stack = [name(pc) for pc in pcs]
        # time in another module goes to it and to who called it
        k = next((i for i, n in enumerate(stack) if '.dll' not in n.lower()
                  and n != '?'), None)
        own[(stack[k] if k is not None else '?') +
            (' > ' + stack[k - 1] if k else '')] += 1
        for n in set(stack):
            total[n] += 1
    cpu = ((samples[-1][0] - samples[0][0]) & 0xffffffff) / 1e7
    n = len(samples)
    print('thread %s: %d samples in %.1f s, %.1f s of CPU time' %
          (t, n, wall, cpu))
    for title, c in (('itself', own), ('with what it calls', total)):
        print('  %s' % title)
        for k, v in c.most_common(45):
            print('    %5.1f%% %7.0f ms  %s' % (100 * v / n, 1000 * wall *
                                                v / n, k))
