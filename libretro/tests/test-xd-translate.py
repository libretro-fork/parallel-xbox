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
                 'pushfd', 'repe cmpsb', 'repne scasb', 'rep lodsd',
                 'fs movsd', 'cli', 'int3', 'cpuid',
                 'rdtsc', 'enter 8, 0',
                 'push word 5', 'xlatb', 'pusha', 'in al, dx', 'daa'):
        refused = text.split()[0] in ('pushfd', 'repe', 'repne', 'rep',
                                      'fs', 'cli', 'int3',
                                      'cpuid', 'rdtsc',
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
    fp_cases(add)
    return c


FMEM = ['[ebx]', '[ebp-8]', '[edi+eax]', '[esp+12]', '[ebx+ecx*4+8]',
        '[0x%x]' % (DATA + 0x400), '[esi+ebx-0x%x]' % (DATA + 0x700)]
# on 16-byte boundaries under profile 'a'
AMEM = ['[ebx]', '[ebp+0x20]', '[edi+eax]', '[esp]', '[esp+0x30]',
        '[ebx+ecx*4+0x10]', '[0x%x]' % (DATA + 0x440)]
FARITH = ['fadd', 'fmul', 'fcom', 'fcomp', 'fsub', 'fsubr', 'fdiv', 'fdivr']
MMX = ['punpcklbw', 'punpcklwd', 'punpckldq', 'packsswb', 'pcmpgtb',
       'pcmpgtw', 'pcmpgtd', 'packuswb', 'punpckhbw', 'punpckhwd',
       'punpckhdq', 'packssdw', 'movq', 'pcmpeqb', 'pcmpeqw', 'pcmpeqd',
       'psrlw', 'psrld', 'psrlq', 'pmullw', 'psubusb', 'psubusw', 'pminub',
       'pand', 'paddusb', 'paddusw', 'pmaxub', 'pandn', 'pavgb', 'psraw',
       'psrad', 'pavgw', 'pmulhuw', 'pmulhw', 'psubsb', 'psubsw', 'pminsw',
       'por', 'paddsb', 'paddsw', 'pmaxsw', 'pxor', 'psllw', 'pslld',
       'psllq', 'pmaddwd', 'psadbw', 'psubb', 'psubw', 'psubd', 'paddb',
       'paddw', 'paddd']
SSEP = ['addps', 'mulps', 'subps', 'divps', 'minps', 'maxps', 'sqrtps',
        'andps', 'andnps', 'orps', 'xorps', 'unpcklps', 'unpckhps', 'movaps']
SSES = ['addss', 'mulss', 'subss', 'divss', 'minss', 'maxss', 'sqrtss',
        'movss']


def fp_cases(add):
    """x87, MMX and SSE as a Pentium III has them, and DIV."""
    # x87 with memory
    for m in FMEM:
        for op in FARITH:
            add('f', '%s dword %s' % (op, m))
            add('f', '%s qword %s' % (op, m))
            add('f', 'fi%s dword %s' % (op[1:], m))
            add('f', 'fi%s word %s' % (op[1:], m))
        for text in ('fld dword', 'fld qword', 'fld tword', 'fst dword',
                     'fst qword', 'fstp dword', 'fstp qword', 'fstp tword',
                     'fild word', 'fild dword', 'fild qword', 'fist word',
                     'fist dword', 'fistp word', 'fistp dword',
                     'fistp qword', 'fnstcw', 'fnstsw', 'stmxcsr'):
            add('f', '%s %s' % (text, m))
        add('f', 'fldcw %s' % m)
        add('f', 'fld1;fldcw %s;fld1' % m)
        add('f', 'fld dword %s;fmul dword %s;fstp dword %s' % (m, m, m))
    # between registers of the stack
    for i in range(8):
        for op in ('fadd', 'fmul', 'fsub', 'fsubr', 'fdiv', 'fdivr'):
            add('f', '%s st0, st%d' % (op, i))
            add('f', '%s st%d, st0' % (op, i))
            add('f', '%sp st%d, st0' % (op, i))
        for op in ('fcom', 'fcomp', 'fucom', 'fucomp', 'fxch', 'fld', 'fst',
                   'fstp', 'ffree'):
            add('f', '%s st%d' % (op, i))
        for op in ('fcomi', 'fcomip', 'fucomi', 'fucomip', 'fcmovb',
                   'fcmove', 'fcmovbe', 'fcmovu', 'fcmovnb', 'fcmovne',
                   'fcmovnbe', 'fcmovnu'):
            add('f', '%s st0, st%d' % (op, i))
    for op in ('fcompp', 'fucompp', 'fchs', 'fabs', 'ftst', 'fxam', 'fld1',
               'fldl2t', 'fldl2e', 'fldpi', 'fldlg2', 'fldln2', 'fldz',
               'fprem', 'fprem1', 'fsqrt', 'frndint', 'fscale', 'fdecstp',
               'fincstp', 'fnclex', 'fnstsw ax', 'fwait', 'sfence'):
        add('f', op)
    # (with the FWAIT before them)
    add('f', 'fstsw ax', 2)
    add('f', 'fclex', 2)
    add('f', 'fstcw [ebx]', 2)
    # the other translator's
    for op in ('fsin', 'fcos', 'fsincos', 'fptan', 'fpatan', 'fyl2x',
               'fyl2xp1', 'f2xm1', 'fxtract', 'fninit', 'fnop',
               'fnstenv [ebx]', 'fldenv [ebx]', 'fnsave [ebx]',
               'frstor [ebx]', 'fbld tword [ebx]', 'fbstp tword [ebx]',
               'fisttp dword [ebx]', 'fisttp word [ebx]',
               'fisttp qword [ebx]', 'db 0xDF, 0xC1', 'db 0xD9, 0xD9',
               'db 0xDC, 0xD1', 'db 0xDD, 0xC9', 'db 0xDB, 0xE0',
               'fxsave [ebx]', 'fxrstor [ebx]', 'ldmxcsr [ebx]',
               'lock fadd dword [ebx]', 'o16 fadd dword [ebx]',
               'rsqrtps xmm0, xmm1', 'rcpps xmm0, xmm1',
               'rsqrtss xmm0, xmm1', 'rcpss xmm0, [ebx]',
               'movdqa xmm0, xmm1', 'movdqu xmm0, [ebx]', 'addpd xmm0, xmm1',
               'addsd xmm0, xmm1', 'cvtsi2sd xmm0, eax',
               'movq xmm0, xmm1', 'paddq mm0, mm1', 'psubq mm0, [ebx]',
               'pmuludq mm0, mm1', 'maskmovq mm0, mm1', 'lfence', 'mfence',
               'clflush [ebx]', 'movnti [ebx], eax', 'pshufd xmm0, xmm1, 1',
               'cvtps2pd xmm0, xmm1', 'cvtdq2ps xmm0, xmm1',
               'db 0x0F, 0x13, 0xC1',
               'db 0x0F, 0x2B, 0xC1', 'db 0x0F, 0xE7, 0xC1',
               'psrldq xmm0, 1', 'db 0x0F, 0x73, 0xD9, 0x01',
               'femms', 'pavgusb mm0, mm1', 'popcnt eax, ecx'):
        add('f', op, 0)
    # EMMS: the tags empty, the top of the stack zero
    for op in ('emms', 'fld1;fldz;emms', 'fld1;emms;fld1',
               'movq mm0, [ebx];emms;fldz;fld1;faddp st1, st0',
               'pxor mm0, mm0;emms;fild dword [ebx];fnstsw ax'):
        add('f', op)
    # what compilers make of it
    add('f', 'fld dword [ebx];fmul dword [ebx+4];fld dword [ebx+8];'
             'fmul dword [ebx+12];faddp st1, st0;fstp dword [esi]')
    add('f', 'fld qword [ebx];fsqrt;fld st0;fmul st0, st1;fsubp st1, st0;'
             'fstp qword [esi+8]')
    add('f', 'fnstcw [esi];mov ax, [esi];or ah, 0x0C;mov [esi+2], ax;'
             'fldcw [esi+2];fistp qword [edi];fldcw [esi]')
    add('f', 'fnstcw [esi];mov eax, [esi];xor eax, 0x0400;mov [esi+4], eax;'
             'fld dword [ebx];fldcw [esi+4];frndint;fistp dword [edi];'
             'fldcw [esi]')
    add('f', 'fnstcw [esi];fldcw [esi];fld1')
    add('f', 'fld dword [ebx];fcomp dword [ebx+4];fnstsw ax;test ah, 0x41;'
             'jnz 0x%x' % PAD)
    add('f', 'fld dword [ebx];fld dword [ebx+4];fucompp;fnstsw ax;sahf;'
             'jbe 0x%x' % PAD)
    add('f', 'fld dword [ebx];fld dword [ebx+4];fcomip st0, st1;'
             'fstp st0;ja 0x%x' % PAD)
    add('f', 'fild dword [ebx];fild dword [ebx+4];fucomi st0, st1;'
             'cmovbe eax, ecx;setp dl;fcmovnbe st0, st1;fstp tword [esi]')
    add('f', 'cmp eax, ecx;fld1;fldz;fcmovb st0, st1;fcmovne st0, st1;'
             'adc edx, 0')
    add('f', 'fldpi;fld st0;fld st0;fld st0;fld st0;fld st0;fld st0;'
             'fld st0;fld st0;fstp tword [esi]')
    add('f', 'fstp st0;fstp st0;fstp st0;fadd st0, st1;fnstsw ax')
    add('f', 'fld tword [ebx];fxam;fnstsw [esi];fabs;fchs;fstp tword [edi]')
    add('f', 'fild qword [ebx];fild word [ebx+8];fprem;fnstsw ax;'
             'fstp st1;fistp qword [esi]')
    add('f', 'fld dword [ebx];fld st0;fscale;fstp qword [esi];'
             'frndint;fist word [edi]')
    add('f', 'push eax;fild dword [esp];pop eax;fstp dword [esi]')
    add('f', 'sub esp, 8;fst qword [esp];fld qword [esp];add esp, 8;'
             'faddp st1, st0')
    add('f', 'inc eax;fld1;dec ecx;faddp st1, st0;jnz 0x%x' % PAD)
    add('f', 'fld1;call 0x%x' % PAD)
    add('t', 'fld1;fstp st0;ret')
    # MMX, with and after x87
    for op in MMX:
        add('f', '%s mm1, mm2' % op)
        add('f', '%s mm3, [ebx]' % op)
        add('f', '%s mm7, [esp+edx*2+4]' % op)
        add('f', '%s mm0, mm0' % op)
    for op in ('psrlw', 'psrld', 'psrlq', 'psraw', 'psrad', 'psllw',
               'pslld', 'psllq'):
        add('f', '%s mm5, 3' % op)
        add('f', '%s mm2, 70' % op)
    for r in R32:
        add('f', 'movd mm1, %s' % r)
        add('f', 'movd %s, mm6' % r)
        add('f', 'pinsrw mm2, %s, 2' % r)
        add('f', 'pextrw %s, mm3, 1' % r)
        add('f', 'pmovmskb %s, mm4' % r)
    for m in FMEM:
        add('f', 'movd mm0, %s' % m)
        add('f', 'movd %s, mm7' % m)
        add('f', 'movq mm4, %s' % m)
        add('f', 'movq %s, mm5' % m)
        add('f', 'movntq %s, mm2' % m)
        add('f', 'pinsrw mm1, word %s, 3' % m)
        add('f', 'pshufw mm3, %s, 0x1B' % m)
    add('f', 'pshufw mm1, mm2, 0xE4')
    add('f', 'fld1;movq mm0, [ebx];paddb mm0, mm1;movq [esi], mm0')
    add('f', 'movq mm2, [ebx];fld dword [ebx+8];fstp tword [esi]')
    add('f', 'movq mm0, [esi];movq mm1, [esi+8];movq [edi], mm0;'
             'movq [edi+8], mm1;prefetchnta [esi+64];add esi, 16;'
             'add edi, 16;dec ecx;jnz 0x%x' % PAD)
    # SSE
    for op in SSEP:
        add('a', '%s xmm1, xmm2' % op)
        add('a', '%s xmm0, xmm7' % op)
        for m in AMEM:
            add('a', '%s xmm3, %s' % (op, m))
    for m in AMEM:
        add('a', 'movaps %s, xmm4' % m)
        add('a', 'movntps %s, xmm5' % m)
        add('a', 'cmpps xmm1, %s, 2' % m)
        add('a', 'shufps xmm6, %s, 0x4E' % m)
    for m in FMEM:
        add('f', 'movups xmm2, %s' % m)
        add('f', 'movups %s, xmm3' % m)
        add('f', 'movlps xmm1, %s' % m)
        add('f', 'movlps %s, xmm1' % m)
        add('f', 'movhps xmm6, %s' % m)
        add('f', 'movhps %s, xmm7' % m)
        for op in SSES:
            add('f', '%s xmm5, dword %s' % (op, m))
        add('f', 'movss dword %s, xmm0' % m)
        add('f', 'cmpss xmm2, dword %s, 1' % m)
        add('f', 'comiss xmm1, dword %s' % m)
        add('f', 'ucomiss xmm4, dword %s' % m)
        add('f', 'cvtsi2ss xmm3, dword %s' % m)
        add('f', 'cvtss2si edx, dword %s' % m)
        add('f', 'cvttss2si esi, dword %s' % m)
        add('f', 'cvtpi2ps xmm1, qword %s' % m)
        add('f', 'cvtps2pi mm2, qword %s' % m)
        add('f', 'cvttps2pi mm3, qword %s' % m)
        add('f', 'prefetcht0 %s' % m)
    for op in SSES:
        add('f', '%s xmm1, xmm6' % op)
    for i in range(8):
        add('f', 'cmpps xmm0, xmm1, %d' % i)
        add('f', 'cmpss xmm7, xmm2, %d' % i)
    for r in R32:
        add('f', 'movmskps %s, xmm3' % r)
        add('f', 'cvtsi2ss xmm2, %s' % r)
        add('f', 'cvtss2si %s, xmm1' % r)
        add('f', 'cvttss2si %s, xmm6' % r)
    for text in ('movhlps xmm1, xmm2', 'movlhps xmm3, xmm4',
                 'shufps xmm0, xmm0, 0', 'shufps xmm1, xmm5, 0x93',
                 'movups xmm1, xmm2', 'cvtpi2ps xmm0, mm1',
                 'cvtps2pi mm0, xmm1', 'cvttps2pi mm7, xmm7',
                 'comiss xmm0, xmm1', 'ucomiss xmm3, xmm3',
                 'comiss xmm0, xmm1;ja 0x%x' % PAD,
                 'ucomiss xmm2, xmm5;setp al;cmovb ecx, edx;jbe 0x%x' % PAD,
                 'xorps xmm0, xmm0;cvtsi2ss xmm0, eax;mulss xmm0, [ebx];'
                 'cvttss2si eax, xmm0',
                 'fld1;movss xmm0, [ebx];fstp dword [esi];addss xmm0, [esi];'
                 'movss [edi], xmm0',
                 'movq mm0, [ebx];cvtpi2ps xmm1, mm0;fld1;'
                 'stmxcsr [esi]'):
        add('f', text)
    add('a', 'movaps xmm0, [ebx];movaps xmm1, [ebx+16];mulps xmm0, [esi];'
             'mulps xmm1, [esi+16];addps xmm0, xmm1;movaps [edi], xmm0')
    add('a', 'movaps xmm2, [esp+0x10];shufps xmm2, xmm2, 0x55;'
             'mulps xmm2, [ebx];movaps [esp+0x20], xmm2')
    # the string instructions, forwards and backwards (ESI and EDI are
    # pointers under profile 'm', ECX a small count)
    for op in ('movsb', 'movsw', 'movsd', 'stosb', 'stosw', 'stosd',
               'lodsb', 'lodsw', 'lodsd', 'cmpsb', 'cmpsw', 'cmpsd',
               'scasb', 'scasw', 'scasd'):
        add('m', op)
        add('m', 'std;%s;%s' % (op, op))
        add('m', '%s;%s;%s;adc edx, 0' % (op, op, op))
    for op in ('movsb', 'movsw', 'movsd', 'stosb', 'stosw', 'stosd'):
        add('m', 'rep %s' % op)
        add('m', 'rep %s;adc eax, 0;mov [ebx], ecx' % op)
        add('m', 'std;rep %s' % op)
    add('m', 'es movsd;ds lodsb;cs movsw')
    add('m', 'xor ecx, ecx;rep movsd;rep stosb', 3)
    add('m', 'mov edi, esi;add edi, 4;rep movsd')
    add('m', 'mov edi, esi;inc edi;rep movsb')
    add('m', 'lea esi, [edi+1];rep movsb')
    add('m', 'cmp eax, ecx;rep movsd;jb 0x%x' % PAD)
    # DIV and IDIV of what does not make a divide error
    add('m', 'mov ecx, 7;xor edx, edx;div ecx')
    add('m', 'and ebx, 0xFFFF;or ebx, 1;cdq;idiv ebx')
    add('m', 'xor edx, edx;or dword [ebx], 1;div dword [ebx]')
    add('m', 'and eax, 0xFF;or cl, 1;div cl')
    add('m', 'or cx, 0x100;and cx, 0x7FFF;cwd;idiv cx')
    add('m', 'mov edx, 3;or dword [esi+4], 0x10;div dword [esi+4];jz 0x%x'
             % PAD)
    add('m', 'movsx eax, al;or byte [edi], 0x40;and byte [edi], 0x7F;'
             'idiv byte [edi]')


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
               'unsigned char insns, len, leaves, rep; '
               'unsigned flags_mask; unsigned char code[48]; } XDCase;',
               'static const XDCase xd_cases[] = {']
        pos = 0
        for i, (profile, text, n) in enumerate(cs):
            ln = tab[2 * i] | (tab[2 * i + 1] << 8)
            code = blob[pos:pos + ln]
            pos += ln
            assert 0 < ln <= 48, text
            out.append('    { "%s", \'%s\', %d, %d, %d, %d, 0x%x, { %s } },' % (
                text.replace('\n', '; '), profile, n, ln,
                # may leave at an FLDCW, or at a REP going backwards
                1 if 'fldcw' in text or ('std' in text and 'rep' in text)
                else 0,
                # a REP MOVS or REP STOS of the ECX the case starts with
                1 if 'rep' in text and n and 'xor ecx' not in text else 0,
                # IMUL defines CF/OF only (Intel SDM); every current IMUL
                # case is a single instruction. No other case is relaxed.
                0x801 if text.startswith('imul ') and '\n' not in text else 0x8d5,
                ', '.join('0x%02x' % b for b in code)))
        assert pos == len(blob) - 2 * len(cs)
        out.append('};')
        with open(os.path.join(tmp, 'xd-cases.h'), 'w') as f:
            f.write('\n'.join(out) + '\n')
        # what the glue has the light thunks call, as it has it
        glue = open(os.path.join(root, 'accel', 'tcg', 'xd-glue.c')).read()
        a = glue.index('static double xd_fp_double(')
        with open(os.path.join(tmp, 'xd-light.h'), 'w') as f:
            f.write('#include "x87-trig.h"\n'
                    'static uint64_t ldq_le_p(const void *p)\n'
                    '{ uint64_t v; memcpy(&v, p, 8); return v; }\n'
                    'static unsigned lduw_le_p(const void *p)\n'
                    '{ uint16_t v; memcpy(&v, p, 2); return v; }\n' +
                    glue[a:glue.index('/* The same from where a block', a)])
        if os.environ.get('XD_KEEP'):
            import shutil
            shutil.copy(os.path.join(tmp, 'xd-cases.h'), os.environ['XD_KEEP'])
        exe = os.path.join(tmp, 'xd-translate-test')
        flags = os.environ.get('XD_CFLAGS', '').split()
        subprocess.check_call([cc, '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                               '-DXD_LIGHT',
                               '-I' + src, '-I' + tmp,
                               '-I' + os.path.join(root, 'target', 'i386',
                                                   'tcg')] + flags +
                              ['-o', exe,
                               os.path.join(here, 'test-xd-translate.c'),
                               os.path.join(src, 'xd-translate.c'), '-lm'])
        iters = os.environ.get('XD_ITERS', '48')
        return subprocess.call([exe, iters])


if __name__ == '__main__':
    sys.exit(main())
