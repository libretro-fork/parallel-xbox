; SPDX-License-Identifier: GPL-2.0-or-later
; EMMS empties tags and zeroes TOP without modifying payloads, control or EFLAGS.
bits 32
org 0xfff00000
%include "rep-common.inc"
%macro snapshot_case 2
    inc ebp
    fninit
    mov word [0x6000],%1
    fldcw [0x6000]
    fld1
    fld qword [two]
    fadd st0,st1
%rep %2
    fincstp
%endrep
    fxsave [0x4000]
    push dword 0x8d7
    popfd
    emms
    pushfd
    pop eax
    and eax,0x8d5
    check eax,0x8d5
    fxsave [0x5000]
    check byte [0x5004],0
    ; A processor's EMMS makes TOP zero: the registers stay where they are
    ; and the image, which is in stack order, turns by the old TOP.
    movzx eax,word [0x5002]
    and eax,0x3800
    check eax,0
    mov ax,[0x4002]
    xor ax,[0x5002]
    and ax,0xc7ff
    check ax,0
%assign pretop (6+%2)&7
%assign i 0
%rep 8
    mov eax,[0x5020+16*i]
    check eax,[0x4020+16*((i-pretop)&7)]
    mov eax,[0x5024+16*i]
    check eax,[0x4024+16*((i-pretop)&7)]
    mov ax,[0x5028+16*i]
    check ax,[0x4028+16*((i-pretop)&7)]
%assign i i+1
%endrep
    ; Control word, FIP/FDP, MXCSR and the XMM registers are untouched.
    check word [0x5000],%1
    mov esi,0x4008
    mov edi,0x5008
    mov ecx,6
    repe cmpsd
    jne fail
    mov esi,0x40a0
    mov edi,0x50a0
    mov ecx,88
    repe cmpsd
    jne fail
    ; Repeated EMMS remains empty and permits a new x87 push.
    emms
    fld1
    fstp qword [0x6100]
    check dword [0x6100],0
    check dword [0x6104],0x3ff00000
%endmacro
start:
    rep_test_init
    mov eax,cr0
    and eax,~0x0c
    mov cr0,eax
    mov eax,cr4
    or eax,0x200
    mov cr4,eax
    mov edi,0x4000
    xor eax,eax
    mov ecx,2048
    rep stosd
%assign top 0
%rep 8
    snapshot_case 0x7f,top
    snapshot_case 0x37f,top
%assign top top+1
%endrep
    ; Live arithmetic immediately before EMMS must be published even
    ; without FXSAVE first forcing the pending x87 registers to memory.
    inc ebp
    fninit
    fld1
    fld qword [two]
    fadd st0,st1
    emms
    fxsave [0x5000]
    check byte [0x5004],0
    movzx eax,word [0x5002]
    and eax,0x3800
    check eax,0
    check word [0x5088],0x4000 ; physical register 6, now ST(6)
    check dword [0x5084],0xc0000000
    ; Enter MMX after an empty stack, checking all payloads and full tags.
    inc ebp
    movq mm0,[payload]
    movq mm1,[payload]
    movq mm2,[payload]
    movq mm3,[payload]
    movq mm4,[payload]
    movq mm5,[payload]
    movq mm6,[payload]
    movq mm7,[payload]
    fxsave [0x4000]
    check byte [0x4004],0xff
    check word [0x4002],0
    ; A register written as MMX has all ones above its 64 bits.
%assign i 0
%rep 8
    check word [0x4028+16*i],0xffff
    check dword [0x4020+16*i],0x89abcdef
%assign i i+1
%endrep
    emms
    fxsave [0x5000]
    check byte [0x5004],0
    mov byte [0x4004],0
    mov esi,0x4000
    mov edi,0x5000
    mov ecx,128
    repe cmpsd
    jne fail
    ; Restore and x87 transitions between MMX operations must re-enter,
    ; even when an earlier MMX instruction already set the same TB flag.
%assign top 0
%rep 8
    inc ebp
    fninit
%rep top
    fincstp
%endrep
    fxsave [0x4000]
    movq mm0,[payload]
    fxrstor [0x4000]
    movq mm1,[payload]
    fxsave [0x5000]
    check byte [0x5004],0xff
    movzx eax,word [0x5002]
    and eax,0x3800
    check eax,0
    inc ebp
    movq mm0,[payload]
    fincstp
    movq mm1,[payload]
    fxsave [0x5000]
    check byte [0x5004],0xff
    movzx eax,word [0x5002]
    and eax,0x3800
    check eax,0
    inc ebp
    movq mm0,[payload]
    ffree st3
    movq mm1,[payload]
    fxsave [0x5000]
    check byte [0x5004],0xff
    inc ebp
    movq mm0,[payload]
    emms
    movq mm1,[payload]
    fxsave [0x5000]
    check byte [0x5004],0xff
%assign top top+1
%endrep
    ; Pending hard-FPU values must land before TOP is replaced by MMX.
    inc ebp
    fninit
    fld1
    fld qword [two]
    fadd st0,st1
    movq mm0,[payload]
    fxsave [0x5000]
    check word [0x5088],0x4000 ; physical register 6 still holds 3.0
    check dword [0x5084],0xc0000000
    check word [0x5028],0xffff
    ; Reading an MMX register leaves its exponent; writing sets it.
    inc ebp
    fninit
    fld1
    fld1
    movq [0x6200],mm7
    movd eax,mm6
    fxsave [0x5000]
    check byte [0x5004],0xff
    check word [0x5098],0x3fff
    check word [0x5088],0x3fff
    paddb mm6,mm7
    fxsave [0x5000]
    check word [0x5098],0x3fff
    check word [0x5088],0xffff
    fninit
    fld tword [0x5080]
    fstp tword [0x6300]
    check word [0x6308],0xffff
    check ebp,53
    mov dword [R],0x4b4f4d4d ; MMOK
.halt:
    cli
    hlt
    jmp .halt
align 8
two: dq 2.0
payload: dq 0x0123456789abcdef
    rep_test_handlers
times 0x100000-($-$$) db 0xff
