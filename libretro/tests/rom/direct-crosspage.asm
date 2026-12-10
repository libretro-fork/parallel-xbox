; SPDX-License-Identifier: GPL-2.0-or-later
; Asset-free, full-machine cross-page instruction/fault regression.
; Invoked by test-direct-crosspage-rom.py; results are guest assertions,
; not a substitute for proving that the candidate admitted a Direct TB.
bits 32
org 0xfff00000
%include "rep-common.inc"
%define PD 0x500000
%define PT 0x501000
%define PTE(x) (PT+((x)>>12)*4)
%define A 0x3f0000
%define P0 0x390000
%define P1 0x380000
%define P2 0x3a0000
%define DATA 0x3e0000
%define FIX (R+0x100)

%macro expect_fault 5
    mov dword [FIX],%1       ; expected instruction start
    mov dword [FIX+4],%2     ; CR2
    mov dword [FIX+8],%3     ; error code
    mov dword [FIX+12],%4    ; PTE to repair
    mov dword [FIX+16],%5    ; replacement
%endmacro

start:
    rep_test_init
    mov edi,0x7070
    mov eax,page_fault
    call gate
    mov edi,PD
    mov eax,0x83
    mov ecx,1024
.pd:
    stosd
    add eax,0x400000
    loop .pd
    mov edi,PT
    mov eax,3
    mov ecx,1024
.pt:
    stosd
    add eax,0x1000
    loop .pt
    mov dword [PD],PT+3
    mov eax,cr4
    or eax,0x210
    mov cr4,eax
    mov eax,PD
    mov cr3,eax
    mov eax,cr0
    and eax,~0xc
    or eax,0x80010000        ; paging and WP; executable read-only RAM
    mov cr0,eax
    finit
    mov dword [0x6010],0x11111111
    mov dword [0x6014],0x22222222
    mov dword [0x6018],0x33333333
    mov dword [0x370000],0x3fc00000
    mov dword [0x370010],0x44444444

    ; 1: the actual three-byte MOV shape, inverse/noncontiguous PFNs.
    mov esi,mov_image
    call install
    mov esi,0x6000
    mov edx,0x11111111
    call warm_mov
    ; 2: modify only the second physical code page.
    inc ebp
    mov byte [P1],0x14
    mov edx,0x22222222
    call warm_mov
    ; 3: modify only the first physical code page (MOV -> ADD).
    inc ebp
    mov byte [P0+0xffe],0x03
    mov edx,0x22222229
    call warm_mov
    ; 4: remap page2 without changing page1 or its virtual address.
    inc ebp
    mov byte [P2],0x18
    mov byte [P2+1],0xc3
    mov dword [PTE(A+0x1000)],P2+3
    invlpg [A+0x1000]
    mov edx,0x3333333a
    call warm_mov
    ; 5: real instruction-fetch #PF, then retry from the original EIP.
    inc ebp
    expect_fault A+0xffe,A+0x1000,0,PTE(A+0x1000),P2+3
    mov dword [PTE(A+0x1000)],0
    invlpg [A+0x1000]
    call warm_mov
    check dword [R+40],1
    ; 6: execution from read-only RAM remains legal (CR0.WP is on).
    inc ebp
    mov dword [PTE(A)],P0+1
    mov dword [PTE(A+0x1000)],P2+1
    invlpg [A]
    invlpg [A+0x1000]
    call warm_mov
    ; 7: data-operand #PF must rewind EIP and preserve the input GPR.
    inc ebp
    mov esi,mov_image
    call install
    expect_fault A+0xffe,DATA+0x10,0,PTE(DATA),0x370003
    mov dword [PTE(DATA)],0
    invlpg [DATA]
    mov esi,DATA
    mov eax,7
    mov ebx,A+0xffe
    call ebx
    check eax,0x44444444
    check dword [R+40],2
    ; 8: seven-byte prefixed FMUL, not just integer decoder coverage.
    inc ebp
    mov esi,fp_image
    call install
    mov dword [PTE(DATA)],0x370003
    invlpg [DATA]
    mov ecx,256
.fp:
    fld1
    mov ebx,A+0xffa
    call ebx
    fstp dword [0x6020]
    check dword [0x6020],0x3fc00000
    loop .fp
    ; 9: a faulting crossing FMUL must not consume/duplicate ST(0).
    inc ebp
    expect_fault A+0xffa,DATA,0,PTE(DATA),0x370003
    mov dword [PTE(DATA)],0
    invlpg [DATA]
    fld1
    mov ebx,A+0xffa
    call ebx
    fstp dword [0x6020]
    check dword [0x6020],0x3fc00000
    fnstsw ax
    and eax,0x3800
    check eax,0
    check dword [R+40],3
    ; 10: crossing relative conditional branch, both outcomes.
    inc ebp
    mov esi,branch_image
    call install
    xor eax,eax
    mov ebx,A+0xffc
    call ebx
    check eax,0x12345678
    or eax,1
    call ebx
    check eax,0x87654321
    ; 11: crossing REP MOVSD, with architectural iteration registers.
    inc ebp
    mov esi,rep_image
    call install
    mov esi,0x6000
    mov edi,0x6100
    mov ecx,8
    mov ebx,A+0xfff
    call ebx
    check ecx,0
    check esi,0x6020
    check edi,0x6120
    mov esi,0x6000
    mov edi,0x6100
    mov ecx,8
    repe cmpsd
    jne fail
    mov dword [R],0x4b4f5058 ; XPOK
.halt:
    cli
    hlt
    jmp .halt

; Copy one 2-page template without requiring adjacent host/physical pages.
install:
    mov edi,P0
    mov ecx,4096
    rep movsb
    mov edi,P1
    mov ecx,128
    rep movsb
    mov dword [PTE(A)],P0+3
    mov dword [PTE(A+0x1000)],P1+3
    invlpg [A]
    invlpg [A+0x1000]
    ret
warm_mov:
    mov ecx,256
.again:
    mov eax,7
    mov ebx,A+0xffe
    call ebx
    cmp eax,edx
    jne fail
    loop .again
    ret
page_fault:
    pushad
    mov eax,cr2
    mov [R+44],eax
    cmp eax,[FIX+4]
    jne fail
    mov eax,[esp+36]
    mov [R+48],eax
    cmp eax,[FIX]
    jne fail
    mov eax,[esp+32]
    cmp eax,[FIX+8]
    jne fail
    cmp ebp,7
    jne .repair
    cmp dword [esp+28],7
    jne fail
.repair:
    inc dword [R+40]
    mov eax,[FIX+12]
    mov edx,[FIX+16]
    mov [eax],edx
    mov eax,[FIX+4]
    invlpg [eax]
    popad
    add esp,4
    iretd

mov_image:
    times 0xffe-($-mov_image) db 0x90
    db 0x8b,0x46,0x10        ; MOV EAX,[ESI+10h], three bytes
    ret
    times 4224-($-mov_image) db 0x90
fp_image:
    times 0xffa-($-fp_image) db 0x90
    db 0x2e,0xd8,0x0d       ; CS: FMUL dword [absolute], seven bytes
    dd DATA
    ret
    times 4224-($-fp_image) db 0x90
branch_image:
    times 0xffc-($-branch_image) db 0x90
    db 0x0f,0x84
    dd (A+0x1020)-(A+0x1002)
    mov eax,0x87654321
    ret
    times 0x1020-($-branch_image) db 0x90
    mov eax,0x12345678
    ret
    times 4224-($-branch_image) db 0x90
rep_image:
    times 0xfff-($-rep_image) db 0x90
    rep movsd
    ret
    times 4224-($-rep_image) db 0x90
    rep_test_handlers
times 0x100000-($-$$) db 0xff
