#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""The map of where a page has code (test-tb-code-map.c).

  test-tb-code-map.py CHECKOUT [CC] [--faults]

--faults: with the production code broken in one way each, it fails.
"""
import os, pathlib, re, shlex, subprocess, sys, tempfile

here = pathlib.Path(__file__).resolve()
args = [a for a in sys.argv[1:] if not a.startswith('--')]
root = pathlib.Path(args[0] if args else '.').resolve()
cc = shlex.split(args[1] if len(args) > 1 else os.environ.get('CC', 'cc'))
source = (root / 'accel/tcg/tb-maint.c').read_text()


def function(name):
    m = re.search(r'^static [^\n;]*\b%s\(' % name, source, re.M)
    return source[m.start():source.index('\n}\n', m.start()) + 3]


def run(code, d):
    (d / 'test.c').write_text(here.with_suffix('.c').read_text().replace(
        '/* PRODUCTION */', code))
    subprocess.check_call(
        cc + ['-O2', '-std=gnu11', '-Wall', '-Wextra', '-Werror',
              '-Wno-sign-compare'] +
        shlex.split(os.environ.get('CODE_MAP_CFLAGS', '')) +
        [str(d / 'test.c'), '-o', str(d / 'test.exe')])
    return subprocess.run([str(d / 'test.exe')], stdout=subprocess.PIPE,
                          text=True)


struct = source.index('#define CODE_MAP_WORDS')
each = source.index('#define PAGE_FOR_EACH_TB(')
tagged = re.search(r'^#define TB_FOR_EACH_TAGGED\(.*?(?<!\\)\n', source,
                   re.M | re.S).group(0)
code = '\n'.join(
    [source[struct:source.index('\n};\n', struct) + 4], tagged,
     source[each:source.index('\n\n', each) + 1],
     '\n'.join(re.findall(r'^#define EMPTIED_\w+ .*$', source, re.M))] +
    [function(n) for n in ('tb_range_on_page', 'tb_page_add',
                           'tb_page_remove', 'page_store_is_data')])
with tempfile.TemporaryDirectory(prefix='tb-code-map-') as tmp:
    d = pathlib.Path(tmp)
    r = run(code, d)
    print(r.stdout, end='')
    if r.returncode:
        sys.exit(1)
    if '--faults' in sys.argv:
        for old, new in (
                ('start <= last; start++', 'start < last; start++'),
                ('if (!page_already_protected) {\n        memset', 'if (0) {\n        memset'),
                ('*start = tb_page_addr1(tb);', '*start = tb_page_addr0(tb);'),
                ('if (!retaddr || ', 'if ('),
                (' || !p->first_tb ||', ' ||'),
                ('(p->code_map[b >> 6] >> (b & 63) & 1)', '(b > 255)'),
                ('p->credit > EMPTIED_KEEP', 'p->credit >= EMPTIED_KEEP'),
                ('        p->credit--;\n        return true;', '        return true;'),
                ('tb_page_addr0(tb) & TARGET_PAGE_MASK) == page ||', 'tb_page_addr0(tb) & TARGET_PAGE_MASK) != page ||')):
            assert code.count(old) == 1, old
            r = run(code.replace(old, new), d)
            if not r.returncode:
                sys.exit('FAIL: not noticed: ' + new)
            print('noticed: %s' % new.strip().split('\n')[0])
