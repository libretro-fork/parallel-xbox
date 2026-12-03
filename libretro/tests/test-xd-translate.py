#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""The x86 direct CPU core's translator against the processor
(test-xd-translate.c): assembles the cases with nasm and runs them.

  test-xd-translate.py CHECKOUT [CC]

x86-64 Linux with nasm; elsewhere it says so and passes. XD_CFLAGS adds
compiler flags (sanitizers), XD_ITERS sets the runs of each case.
"""
import os, platform, subprocess, sys, tempfile

CODE_PC = 0x20001000
PAD = 0x20001800
DATA = 0x20010000
HIGH = 0xC0000000

R32 = ['eax', 'ecx', 'edx', 'ebx', 'esp', 'ebp', 'esi', 'edi']
R16 = ['ax', 'cx', 'dx', 'bx', 'sp', 'bp', 'si', 'di']
R8 = ['al', 'cl', 'dl', 'bl', 'ah', 'ch', 'dh', 'bh']
ALU = ['add', 'or', 'adc', 'sbb', 'and', 'sub', 'xor', 'cmp']
SH = ['rol', 'ror', 'rcl', 'rcr', 'shl', 'shr', 'sar']
CC = ['o', 'no', 'b', 'ae', 'e', 'ne', 'be', 'a', 's', 'ns', 'p', 'np',
      'l', 'ge', 'le', 'g']
MEM = ['[ebx]', '[ebx+4]', '[ebp]', '[ebp-8]', '[esi+0x40]', '[edi+eax]',
       '[ebx+ecx*4+8]', '[esp]', '[esp+12]', '[esp+edx*2+4]',
       '[0x%x]' % (DATA + 0x400), '[eax*4+0x%x]' % (DATA + 0x500),
       '[ebp+edx*8-0x20]', '[esi+ebx-0x%x]' % (DATA + 0x700)]


def cases():
    c = []  # (profile, asm text, instructions taken; 0: refused)

    def add(p, text, n=None):
        lines = [l for l in text.split(';') if l.strip()]
        c.append((p, '\n'.join(lines), len(lines) if n is None else n))

    for op in ALU:
        for a, b in (('eax', 'ecx'), ('edx', 'edx'), ('esp', 'ebx'),
                     ('esi', 'esp'), ('bx', 'di'), ('sp', 'ax'),
                     ('al', 'bl'), ('ah', 'dh'), ('ch', 'al'), ('bl', 'bh')):
            add('r', '%s %s, %s' % (op, a, b))
        for a in ('eax', 'ebx', 'esp', 'ax', 'di', 'al', 'cl', 'ah', 'bh'):
            add('r', '%s %s, 0x12' % (op, a))
            add('r', '%s %s, -3' % (op, a))
        add('r', '%s eax, 0x12345678' % op)
        add('r', '%s ebp, 0x87654321' % op)
        add('r', '%s cx, 0x8001' % op)
        for m in MEM:
            add('m', '%s dword %s, edx' % (op, m))
            add('m', '%s esi, dword %s' % (op, m))
            add('m', '%s byte %s, cl' % (op, m))
            add('m', '%s dl, byte %s' % (op, m))
            add('m', '%s word %s, 0x1234' % (op, m))
            add('m', '%s dword %s, 0x7f' % (op, m))
            add('m', '%s byte %s, 0x80' % (op, m))
            add('m', '%s esp, dword %s' % (op, m))
        # AH and its like beside a memory operand: refused
        add('m', '%s byte [ebx], ah' % op, 0)
        add('m', '%s ch, byte [esi+4]' % op, 0)
    for r in R32:
        for op in ('inc', 'dec', 'push', 'pop', 'bswap', 'not', 'neg'):
            add('m', '%s %s' % (op, r))
        add('r', 'mov %s, 0xdeadbeef' % r)
        add('r', 'xchg eax, %s' % r)
        add('r', 'xchg %s, ebx' % r)
        add('m', 'mov %s, [ebx+8]' % r)
        add('m', 'mov [esi+8], %s' % r)
        add('m', 'lea %s, [ebx+ecx*2+0x10]' % r)
        add('m', 'lea %s, [esp+eax*4-0x30]' % r)
        add('m', 'lea %s, [0x12345678]' % r)
        add('m', 'lea %s, [ebp]' % r)
        add('m', 'movzx %s, byte [edi+1]' % r)
        add('m', 'movsx %s, word [edi+1]' % r)
        add('r', 'movzx %s, cx' % r)
        add('r', 'movsx %s, sp' % r)
        add('r', 'test %s, %s' % (r, r))
        add('r', 'imul %s, edx' % r)
        add('r', 'imul %s, esi, 0x1001' % r)
        add('r', 'imul %s, esp, -7' % r)
        add('r', 'cmovb %s, edi' % r)
        add('m', 'cmovne %s, [ebx]' % r)
        add('r', 'bt %s, 5' % r)
        add('r', 'bts %s, ecx' % r)
        add('r', 'bsf %s, edx' % r)
        add('r', 'bsr %s, esi' % r)
        add('r', 'shld %s, edx, 7' % r)
        add('r', 'shrd %s, edx, cl' % r)
        add('r', 'xadd %s, edx' % r)
        add('r', 'cmpxchg %s, edx' % r)
        add('m', 'push dword [ebx+4];pop %s' % r)
    for r in R16:
        for op in ('inc', 'dec', 'not', 'neg'):
            add('r', '%s %s' % (op, r))
        add('r', 'mov %s, 0xbeef' % r)
        add('m', 'mov %s, [ebx+2]' % r)
        add('m', 'mov [esi+2], %s' % r)
        add('m', 'lea %s, [ebx+ecx*2+0x10]' % r)
        add('m', 'lea %s, [0x12345678]' % r)
        add('r', 'imul %s, dx' % r)
        add('r', 'xchg ax, %s' % r)
    for r in R8:
        for op in ('inc', 'dec', 'not', 'neg'):
            add('r', '%s %s' % (op, r))
        add('r', 'mov %s, 0x5a' % r)
        add('r', 'test %s, 0x41' % r)
        add('r', 'movzx edx, %s' % r)
        add('r', 'movsx bx, %s' % r)
        for cc in ('e', 'b', 'l', 'o', 'p', 'a'):
            add('r', 'set%s %s' % (cc, r))
    add('r', 'movzx esp, bh', 0)
    for r in ('al', 'cl', 'dl', 'bl'):
        add('m', 'mov %s, [ebx+1]' % r)
        add('m', 'mov [edi+1], %s' % r)
        add('m', 'xchg %s, [esi]' % r)
        add('m', 'cmpxchg [ebx], %s' % r)
        add('m', 'xadd [ebx], %s' % r)
    for op in SH:
        for a in ('eax', 'esp', 'bx', 'cl', 'dh', 'dword [ebx]',
                  'word [esi+2]', 'byte [edi]'):
            add('m', '%s %s, 1' % (op, a))
            add('m', '%s %s, 5' % (op, a))
            add('m', '%s %s, cl' % (op, a))
            add('m', '%s %s, 0' % (op, a))
            add('m', '%s %s, 33' % (op, a))
    for m in MEM:
        add('m', 'mov eax, %s' % m)
        add('m', 'mov %s, ecx' % m)
        add('m', 'mov dword %s, 0xcafef00d' % m)
        add('m', 'mov byte %s, 0x77' % m)
        add('m', 'inc dword %s' % m)
        add('m', 'dec byte %s' % m)
        add('m', 'not dword %s' % m)
        add('m', 'neg word %s' % m)
        add('m', 'test dword %s, 0x80000001' % m)
        add('m', 'test byte %s, bl' % m)
        add('m', 'xchg edx, %s' % m)
        add('m', 'push dword %s' % m)
        add('m', 'movzx ecx, word %s' % m)
        add('m', 'movsx edx, byte %s' % m)
        add('m', 'imul esi, dword %s' % m)
        add('m', 'imul edi, dword %s, 100' % m)
        add('m', 'mul dword %s' % m)
        add('m', 'imul byte %s' % m)
        add('m', 'bts dword %s, 3' % m)
        add('m', 'btr dword %s, 31' % m)
        add('m', 'btc dword %s, 17' % m)
        add('m', 'bt dword %s, 9' % m)
        add('m', 'lock add dword %s, edx' % m)
        add('m', 'lock xadd %s, eax' % m)
        add('m', 'cmpxchg %s, ecx' % m)
        add('m', 'shld dword %s, edx, 3' % m)
        add('m', 'shrd dword %s, edx, cl' % m)
        add('m', 'setne byte %s' % m)
        add('m', 'cmova ebx, dword %s' % m)
    add('m', 'bts dword [ebx], edx')
    add('m', 'bt dword [esi], ecx')
    # addresses above 2 GiB, absolute and behind an index
    add('h', 'mov eax, [0x%x]' % (HIGH + 0x100))
    add('h', 'mov [0x%x], ecx' % (HIGH + 0x104))
    add('h', 'add dword [eax*4+0x%x], 5' % (HIGH + 0x200))
    add('h', 'mov edx, [ebx+8]')
    add('h', 'mov [ebx-4], esi')
    add('h', 'mov cl, [eax+0x%x]' % (HIGH + 0x300))
    add('h', 'push dword [ebx];pop dword edx')
    for text in ('mul ecx', 'mul bl', 'imul edx', 'imul bh', 'mul si',
                 'cdq', 'cwde', 'cbw', 'cwd', 'sahf', 'lahf', 'cmc', 'clc',
                 'stc', 'cld', 'std', 'nop', 'pause', 'test al, 0x80',
                 'test eax, 0x40000000', 'test ax, 0x4000',
                 'push 0x12345678', 'push -2', 'leave',
                 'nop dword [eax+eax]', 'prefetchnta [ebx]',
                 'mov al, [0x%x]' % (DATA + 0x480),
                 'mov [0x%x], eax' % (DATA + 0x484),
                 'mov ax, [0x%x]' % (DATA + 0x488),
                 'pushfd', 'div ecx', 'rep movsd', 'cli', 'int3', 'cpuid',
                 'rdtsc', 'fld1', 'movaps xmm0, xmm1', 'enter 8, 0',
                 'push word 5', 'xlatb', 'pusha', 'in al, dx', 'daa'):
        refused = text.split()[0] in ('pushfd', 'div', 'rep', 'cli', 'int3',
                                      'cpuid', 'rdtsc', 'fld1', 'movaps',
                                      'enter', 'xlatb', 'pusha', 'in', 'daa')
        refused = refused or text == 'push word 5'
        add('m', text, 0 if refused else None)
    # blocks: flags across instructions, what ends a block
    for cc in CC:
        add('r', 'cmp eax, ecx;j%s 0x%x' % (cc, PAD))
        add('r', 'j%s near 0x%x' % (cc, PAD))
        add('r', 'inc edx;j%s 0x%x' % (cc, PAD))
        add('r', 'set%s al;cmov%s ebx, ecx;adc edx, 0' % (cc, cc))
    add('m', 'mov eax, [ebx];add eax, ecx;mov [ebx], eax;dec ecx;jnz 0x%x' % PAD)
    add('m', 'push ebp;mov ebp, esp;sub esp, 0x20;mov [ebp-4], eax;leave')
    add('m', 'adc eax, ebx;adc edx, ecx;sbb esi, edi')
    add('m', 'inc eax;adc ebx, 0;dec ecx;sbb edx, edx')
    add('m', 'shl eax, cl;rcl edx, 1;jc 0x%x' % PAD)
    add('m', 'xor eax, eax;stc;rcr eax, 1;lahf;sahf;cmc;setc bl')
    add('m', 'mov ecx, esp;push eax;push ecx;pop edx;pop esi')
    add('m', 'push esp;pop eax')
    add('m', 'pop esp')
    add('m', 'call 0x%x' % PAD)
    add('m', 'jmp 0x%x' % PAD)
    add('m', 'jmp short $+2')
    add('m', 'sub esp, 8;call 0x%x' % PAD)
    add('t', 'ret')
    add('t', 'ret 12')
    add('t', 'jmp eax')
    add('t', 'jmp [ebx]')
    add('t', 'call eax')
    add('t', 'call [ebx]')
    add('t', 'add esp, 0;ret')
    add('t', 'cmp eax, eax;jmp eax')
    add('t', 'push eax;ret')
    add('t', 'mov ecx, [ebx];jmp ecx')
    return c


def main():
    root = os.path.abspath(sys.argv[1]) if len(sys.argv) > 1 else os.getcwd()
    cc = sys.argv[2] if len(sys.argv) > 2 else os.environ.get('CC', 'cc')
    if platform.system() != 'Linux' or platform.machine() != 'x86_64':
        print('test-xd-translate: needs x86-64 Linux, skipped')
        return 0
    here = os.path.join(root, 'libretro', 'tests')
    src = os.path.join(root, 'target', 'i386', 'direct')
    with tempfile.TemporaryDirectory() as tmp:
        cs = cases()
        asm = ['bits 32']
        for i, (_, text, _) in enumerate(cs):
            # every case at CODE_PC: its branches' targets are absolute
            asm.append('section s%d vstart=0x%x align=1' % (i, CODE_PC))
            asm.append('ca%d:' % i)
            asm.append(text)
            asm.append('cb%d:' % i)
        asm.append('section tab align=1')
        for i in range(len(cs)):
            asm.append('dw cb%d - ca%d' % (i, i))
        with open(os.path.join(tmp, 'cases.asm'), 'w') as f:
            f.write('\n'.join(asm) + '\n')
        subprocess.check_call(['nasm', '-f', 'bin', '-O0', '-o',
                               os.path.join(tmp, 'cases.bin'),
                               os.path.join(tmp, 'cases.asm')])
        blob = open(os.path.join(tmp, 'cases.bin'), 'rb').read()
        tab = blob[len(blob) - 2 * len(cs):]
        out = ['typedef struct XDCase { const char *name; char profile; '
               'unsigned char insns, len; unsigned char code[48]; } XDCase;',
               'static const XDCase xd_cases[] = {']
        pos = 0
        for i, (profile, text, n) in enumerate(cs):
            ln = tab[2 * i] | (tab[2 * i + 1] << 8)
            code = blob[pos:pos + ln]
            pos += ln
            assert 0 < ln <= 48, text
            out.append('    { "%s", \'%s\', %d, %d, { %s } },' % (
                text.replace('\n', '; '), profile, n, ln,
                ', '.join('0x%02x' % b for b in code)))
        assert pos == len(blob) - 2 * len(cs)
        out.append('};')
        with open(os.path.join(tmp, 'xd-cases.h'), 'w') as f:
            f.write('\n'.join(out) + '\n')
        if os.environ.get('XD_KEEP'):
            import shutil
            shutil.copy(os.path.join(tmp, 'xd-cases.h'), os.environ['XD_KEEP'])
        exe = os.path.join(tmp, 'xd-translate-test')
        flags = os.environ.get('XD_CFLAGS', '').split()
        subprocess.check_call([cc, '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                               '-I' + src, '-I' + tmp] + flags +
                              ['-o', exe,
                               os.path.join(here, 'test-xd-translate.c'),
                               os.path.join(src, 'xd-translate.c')])
        iters = os.environ.get('XD_ITERS', '48')
        return subprocess.call([exe, iters])


if __name__ == '__main__':
    sys.exit(main())
