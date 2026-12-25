#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""A Windows process ends though a thread of the core's had the big lock:
the threads are gone before the library's exit handlers run, and the RCU
thread takes that lock for its callbacks."""
from pathlib import Path
import re, shlex, subprocess, sys, tempfile

root = Path(sys.argv[1]).resolve()
cc = shlex.split(sys.argv[2])
wine = sys.argv[3:]
source = (root / 'system/runstate.c').read_text()


def function(start):
    found = re.search(r'^' + re.escape(start) + r'.*?^\}', source,
                      re.M | re.S)
    return found.group() if found else ''


library = r"""
#include <windows.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
typedef struct { int unused; } NotifierList;
static NotifierList exit_notifiers;
static SRWLOCK bql = SRWLOCK_INIT; /* as util/qemu-lock-win32.c */
static __thread bool locked;
static HANDLE taken;
static bool bql_locked(void) { return locked; }
static __attribute__((unused)) void bql_update_status(bool on)
{ locked = on; }
static void bql_lock(void) { AcquireSRWLockExclusive(&bql); locked = true; }
#define BQL_LOCK_GUARD() bql_lock()
static void notifier_list_notify(NotifierList *list, void *data)
{
    (void)list; (void)data;
    if (bql_locked()) {
        DWORD n;

        WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), "notified", 8, &n, NULL);
    }
}
/* PRODUCTION */
static DWORD WINAPI worker(void *unused)
{
    (void)unused;
    bql_lock();
    SetEvent(taken);
    Sleep(INFINITE);
    return 0;
}
__declspec(dllexport) void start(int hold)
{
    atexit(qemu_run_exit_notifiers);
    taken = CreateEventA(NULL, TRUE, FALSE, NULL);
    if (hold) {
        CloseHandle(CreateThread(NULL, 0, worker, NULL, 0, NULL));
        WaitForSingleObject(taken, INFINITE);
    }
}
"""
program = r"""
__declspec(dllimport) void start(int hold);
int main(int argc, char **argv) { (void)argv; start(argc > 1); return 0; }
"""
production = '\n'.join(function(name) for name in (
    'bool qemu_threads_gone(void)\n{',
    'static void qemu_run_exit_notifiers(void)\n{'))
with tempfile.TemporaryDirectory(prefix='win32-exit-lock-') as t:
    t = Path(t)
    (t / 'l.c').write_text(library.replace('/* PRODUCTION */', production))
    (t / 'p.c').write_text(program)
    flags = ['-O2', '-std=gnu11', '-Wall', '-Wextra', '-Werror',
             '-Wno-cast-function-type', '-static']
    subprocess.run(cc + flags + ['-shared', 'l.c', '-o', 'l.dll'], cwd=t,
                   check=True)
    subprocess.run(cc + flags + ['p.c', 'l.dll', '-o', 'p.exe'], cwd=t,
                   check=True)
    for arguments in [], ['hold']:
        run = subprocess.Popen(wine + [str(t / 'p.exe')] + arguments,
                               stdout=subprocess.PIPE, text=True)
        try:
            out = run.communicate(timeout=60)[0]
        except subprocess.TimeoutExpired:
            run.kill()
            print('FAIL: the process never ends when a thread had the lock')
            sys.exit(1)
        if run.returncode or 'notified' not in out:
            print('FAIL: exit handlers were not run', arguments, run.returncode, out)
            sys.exit(1)
print('PASS: the process ends, whoever had the lock')
