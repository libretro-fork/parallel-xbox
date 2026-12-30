; SPDX-License-Identifier: GPL-2.0-or-later
; RF in the EFLAGS image that each kind of event pushes. A fault sets it. A
; hardware interrupt pushes what the guest has: clear between instructions,
; set after an IRETD that set it and between a REP's iterations. INT n
; pushes it clear. Results at 0x300000: R+0 "RFOK" when every case passed,
; R+4 the number of the case that failed, R+8 the hardware interrupts taken.
bits 32
org 0xfff00000
%include "rep-common.inc"
%define COUNT 0x300008
%define IMAGE 0x300040
start:
    rep_test_init
    mov edi,0x7100
    mov eax,irq
    call gate
    mov edi,0x7030                  ; #UD
    mov eax,undefined
    call gate
    mov edi,0x7180                  ; INT 0x30
    mov eax,software
    call gate
    mov al,0x11
    out 0x20,al
    out 0xa0,al
    mov al,0x20
    out 0x21,al
    mov al,0x28
    out 0xa1,al
    mov al,4
    out 0x21,al
    mov al,2
    out 0xa1,al
    mov al,1
    out 0x21,al
    out 0xa1,al
    mov al,0xfe
    out 0x21,al
    mov al,0xff
    out 0xa1,al
    mov al,0x34
    out 0x43,al
    mov al,0x54                     ; divisor 596, about half a millisecond
    out 0x40,al
    mov al,2
    out 0x40,al
    ; 1: between instructions, RF clear in every image
    sti
.spin:
    cmp dword [COUNT],16
    jb .spin
    cli
    check dword [IMAGE],0
    ; 2: RF set by an IRETD, with the interrupt due before the instruction
    inc ebp
    call pending
    mov dword [IMAGE],0
    pushfd
    or dword [esp],0x10200          ; RF and IF
    push dword 8
    push dword .resumed
    iretd
.resumed:
    nop
    cli
    check dword [IMAGE],0x10000
    ; 3: between the iterations of a REP
    inc ebp
    mov dword [IMAGE],0
    call pending
    mov esi,0x800000
    mov edi,0xa00000
    mov ecx,0x1000
    sti
    rep movsb
    cli
    check dword [IMAGE],0x10000
    ; 4: a fault
    inc ebp
    mov dword [IMAGE],0
    ud2
    check dword [IMAGE],0x10000
    ; 5: INT n
    inc ebp
    mov dword [IMAGE],0x10000
    int 0x30
    check dword [IMAGE],0
    mov dword [R],0x4b4f4652
.halt:
    cli
    hlt
    jmp .halt
; an interrupt request waits, not taken
pending:
    mov al,0x0a
    out 0x20,al
.wait:
    in al,0x20
    test al,1
    jz .wait
    ret
irq:
    push eax
    mov eax,[esp+12]
    and eax,0x10000
    or [IMAGE],eax
    inc dword [COUNT]
    mov al,0x20
    out 0x20,al
    pop eax
    iretd
undefined:
    push eax
    mov eax,[esp+12]
    and eax,0x10000
    mov [IMAGE],eax
    add dword [esp+4],2
    pop eax
    iretd
software:
    push eax
    mov eax,[esp+12]
    and eax,0x10000
    mov [IMAGE],eax
    pop eax
    iretd
    rep_test_handlers
times 0x100000-($-$$) db 0xff
