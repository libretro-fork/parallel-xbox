; SPDX-License-Identifier: GPL-2.0-or-later
; Packed fragments for three separately guarded thunk-tail padding bodies.
; nasm -f bin -o helpers.bin xemu-ngb-movie-skip.asm
; The output is A(14), B(14), C(11) with no original thunk bytes in between.
; EAX is the native event-table argument. EDX is native caller-clobbered.
; A new active-port Start edge requests existing event7; no Start/invalid port
; tail-calls the original parser with the original argument and return stack.
bits 32
section .a vstart=0x334772 align=1
helper_a:
    movzx edx, byte [0xdb932e]
    cmp edx, 3
    ja short native
    jmp short helper_b
section .b vstart=0x334792 align=1
helper_b:
    imul edx, edx, byte 0x78
    test byte [edx+0xd219a8], 0x10
    jz short native
    jmp short start_exit
section .c vstart=0x3347b5 align=1
start_exit:
    mov eax, 7
    ret
native:
    jmp 0x17cde0
