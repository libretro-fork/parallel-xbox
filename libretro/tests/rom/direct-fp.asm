; SPDX-License-Identifier: GPL-2.0-or-later
; What the direct CPU core (target/i386/direct) must get right about x87,
; MMX, SSE, the string instructions and DIV, which it runs as the host's
; own with the guest's floating-point state in the host's. Every case
; holds for the recompiler too: run.sh runs the ROM under both CPU cores
; and compares their RAM.
;
;  1  x87 arithmetic through a loop and a call
;  2  FLDCW: the rounding mode (two FLDCWs around FISTP, as compilers
;     convert to an integer) and the precision
;  3  FCOMI, FCMOV, FCOMP and FNSTSW AX with the jumps on their flags
;  4  SSE: packed and scalar arithmetic, a shuffle, conversions, UCOMISS
;  5  MMX, EMMS, then x87 again
;  6  #PF on the memory operand of an x87 load and of an x87 store, with
;     values on the stack: the handler maps the page, the instruction
;     runs again, the stack is as it was
;  7  REP MOVSD into a page that is not present: ECX, ESI and EDI at the
;     fault are the iteration's, and the copy goes on; REP MOVSB
;     backwards
;  8  DIV by zero and IDIV overflow: #DE at the instruction, registers
;     untouched
;  9  MOVAPS of an address off its 16-byte boundary: #GP
; 10  an x87 exception unmasked: arithmetic still right, also by code
;     that ran before with every exception masked
; 11  CR0.TS set: #NM at the x87 instruction
; 12  FSIN, FCOS, FSINCOS, FPTAN, FPATAN, FYL2X
; 13  FNSTENV after x87 instructions: the last one's address and its
;     operand's
; 14  a device register read between x87 instructions
;
; Results at 0x300000: R+0 "FPOK" when every case passed, R+4 the number
; of the case that failed, R+40 the #PFs taken, R+80 the #DEs, R+88 the
; #GPs, R+92 the #NMs.
bits 32
org 0xfff00000
%include "rep-common.inc"
%define PD      0x500000
%define PT      0x501000
%define PTE(va) (PT + ((va) >> 12) * 4)
%define FIX     (R + 0x100)     ; PTE address, value, address to INVLPG
%define A1      0x3f0000        ; addresses the cases map
%define A2      0x3f1000
%define P1      0x380000        ; pages of RAM they map them to
%define P2      0x381000
%define S       0x6000          ; scratch

%macro split 0                  ; ends a block
    jmp %%next
%%next:
%endmacro

%macro stale 0                  ; 2.75 where the next FLD's register is
    fld dword [c_2_75]
    split
    fstp st0
    split
%endmacro
%macro fix 3                    ; what the #PF handler does
    mov dword [FIX],%1
    mov dword [FIX+4],%2
    mov dword [FIX+8],%3
%endmacro

start:
    rep_test_init
    mov edi,0x7070
    mov eax,page_fault
    call gate
    mov edi,0x7000
    mov eax,divide_error
    call gate
    mov edi,0x7038
    mov eax,no_fpu
    call gate
    mov edi,0x7068
    mov eax,protection
    call gate
    ; every 4 MiB at its own address, the first through a page table
    mov edi,PD
    mov eax,0x83
    mov ecx,1024
.directory:
    stosd
    add eax,0x400000
    loop .directory
    mov edi,PT
    mov eax,3
    mov ecx,1024
.table:
    stosd
    add eax,0x1000
    loop .table
    mov dword [PD],PT+3
    mov eax,cr4
    or eax,0x210                ; PSE, OSFXSR
    mov cr4,eax
    split
    mov eax,PD
    mov cr3,eax
    split
    mov eax,cr0
    and eax,~0x0c               ; EM, TS
    or eax,0x80010000           ; PG, WP
    mov cr0,eax
    mov esp,0x00090000
    fninit

    ; 1
    fldz
    mov ecx,100
.sum:
    mov [S],ecx
    fild dword [S]
    call half
    faddp st1,st0
    dec ecx
    jnz .sum
    fst dword [S+4]
    fstp qword [S+8]
    check dword [S+4],0x451dd000        ; 2525.0
    check dword [S+8],0
    check dword [S+12],0x40a3ba00
    inc ebp

    ; 2
    fnstcw [S]
    mov ax,[S]
    or ah,0x0c
    mov [S+2],ax
    fld dword [c_2_75]
    fldcw [S+2]
    fistp dword [S+4]
    fldcw [S]
    fld dword [c_2_75]
    fistp dword [S+8]
    fld dword [c_m2_5]
    fistp dword [S+12]
    check dword [S+4],2
    check dword [S+8],3
    check dword [S+12],-2
    mov word [S+16],0x007f      ; 24 bits
    mov word [S+18],0x027f      ; 53 bits
    fldcw [S+16]
    fld1
    fdiv dword [c_3]
    fstp qword [S+24]
    fldcw [S+18]
    fld1
    fdiv dword [c_3]
    fstp qword [S+32]
    fldcw [S]
    check dword [S+24],0x60000000
    check dword [S+28],0x3fd55555
    check dword [S+32],0x55555555
    check dword [S+36],0x3fd55555
    inc ebp

    ; 3
    fld dword [c_2_75]
    fld dword [c_half]
    xor eax,eax
    fcomi st0,st1
    jnb fail
    fcmovb st0,st1
    fcomip st0,st1
    jne fail
    fld dword [c_half]
    fcomp dword [c_2_75]
    fnstsw ax
    sahf
    jae fail
    fstp st0
    fnstsw ax
    and eax,0x3800
    check eax,0
    inc ebp

    ; 4
    movaps xmm0,[v1]
    movaps xmm1,[v2]
    mulps xmm0,xmm1
    addps xmm0,[v1]
    shufps xmm0,xmm0,0x1b
    movaps [S+0x40],xmm0
    cvtsi2ss xmm2,[c_int7]
    mulss xmm2,[c_half]
    cvttss2si eax,xmm2
    check eax,3
    ucomiss xmm2,[c_half]
    jbe fail
    movss [S+0x50],xmm2
    check dword [S+0x50],0x40600000
    check dword [S+0x40],0x41400000
    check dword [S+0x44],0x41100000
    check dword [S+0x48],0x40c00000
    check dword [S+0x4c],0x40400000
    inc ebp

    ; 5
    movq mm0,[q1]
    movq mm1,[q2]
    paddb mm0,mm1
    pshufw mm2,mm0,0x1b
    movq [S+0x60],mm0
    movq [S+0x68],mm2
    movd eax,mm0
    emms
    check eax,0x15161718
    check dword [S+0x68],0x13141112
    check dword [S+0x6c],0x17181516
    fld1
    fstp dword [S+0x70]
    check dword [S+0x70],0x3f800000
    inc ebp

    ; 6
    mov dword [PTE(A1)],P1+3
    invlpg [A1]
    split
    mov dword [A1+0x10],0x40490fdb
    mov dword [PTE(A1)],0
    invlpg [A1]
    split
    fix PTE(A1),P1+3,A1
    fld1
    fldpi
    fld dword [c_half]
    fadd dword [A1+0x10]
    check dword [R+40],1
    fstp dword [S]
    fstp tword [S+0x10]
    fstp dword [S+4]
    check dword [S],0x40690fdb
    check dword [S+4],0x3f800000
    check dword [S+0x10],0x2168c235
    check dword [S+0x14],0xc90fdaa2
    check word [S+0x18],0x4000
    mov dword [PTE(A1)],0
    invlpg [A1]
    split
    fix PTE(A1),P1+3,A1
    fld dword [c_2_75]
    fstp qword [A1+0x20]
    check dword [R+40],2
    check dword [P1+0x20],0
    check dword [P1+0x24],0x40060000
    fnstsw ax
    and eax,0x3800
    check eax,0
    inc ebp

    ; 7
    mov dword [PTE(A2)],0
    invlpg [A2]
    split
    fix PTE(A2),P2+3,A2
    mov edi,S+0x100
    mov eax,0x1000
    mov ecx,32
.fill:
    stosd
    inc eax
    dec ecx
    jnz .fill
    mov esi,S+0x100
    mov edi,A1+0xfc0
    mov ecx,32
    fldpi
    rep movsd
    check dword [R+40],3
    check dword [R+68],16
    check dword [R+72],A2
    check dword [R+76],S+0x140
    check ecx,0
    check edi,A2+0x40
    check esi,S+0x180
    check dword [P2+0x3c],0x101f
    check dword [P1+0xffc],0x100f
    fstp tword [S+0x20]
    check dword [S+0x24],0xc90fdaa2
    std
    mov esi,S+0x107
    mov edi,S+0x187
    mov ecx,8
    rep movsb
    cld
    check dword [S+0x180],0x1000
    check dword [S+0x184],0x1001
    check esi,S+0xff
    inc ebp

    ; 8
    mov eax,100
    xor edx,edx
    xor ecx,ecx
    fld1
.de_insn:
    div ecx
    check dword [R+80],1
    check dword [R+84],.de_insn
    check eax,14
    check edx,2
    mov eax,0x80000000
    cdq
    mov ecx,-1
    idiv ecx
    check dword [R+80],2
    check eax,0xedb6db6e
    check edx,0xfffffffe
    fstp dword [S+0x74]
    check dword [S+0x74],0x3f800000
    inc ebp

    ; 9
    mov ebx,S+0x41
    movaps xmm3,[ebx]
    check dword [R+88],1
    check ebx,S+0x40
    movaps [S+0x80],xmm3
    check dword [S+0x80],0x41400000
    inc ebp

    ; 10
    mov word [S],0x037e
    fldcw [S]
    fld dword [c_2_75]
    call half                   ; (a block made when none was unmasked)
    fstp dword [S+4]
    mov word [S],0x037f
    fldcw [S]
    check dword [S+4],0x3fb00000
    inc ebp

    ; 11
    mov eax,cr0
    or eax,8
    mov cr0,eax
    split
    fld1
    fstp dword [S+8]
    check dword [R+92],1
    check dword [S+8],0x3f800000
    inc ebp

    ; 12
    fldz
    fsin
    fstp dword [S+0x90]
    check dword [S+0x90],0
    fld1
    fld1
    fpatan
    fstp dword [S+0x94]
    check dword [S+0x94],0x3f490fdb
    fld dword [c_half]
    fcos
    fstp qword [S+0x98]
    fld dword [c_half]
    fsincos
    fstp qword [S+0xa0]
    fstp qword [S+0xa8]
    fld dword [c_half]
    fptan
    fstp st0
    fstp qword [S+0xb0]
    fld1
    fld dword [c_2_75]
    fyl2x
    fstp qword [S+0xb8]
    fnstsw ax
    and eax,0x3800
    check eax,0
    inc ebp

    ; 13
    ; (the recompiler's Hard FPU does not keep the inexact flag: the status
    ; word in the image below starts without the earlier cases' flags and
    ; this case's product is exact)
    fnclex
    mov dword [S+4],0x40000000
    fld dword [c_half]
.fip_insn:
    fmul dword [S+4]
    jmp .env
.env:
    fnstenv [S+0xc0]
    fldcw [S+0xc0]
    fstp dword [S+0xdc]
    check dword [S+0xcc],.fip_insn
    check dword [S+0xd4],S+4
    check dword [S+0xdc],0x3f800000
    inc ebp

    ; 14
    fld1
    fldpi
    mov eax,[0xfd000000]
    mov [S+0xe0],eax
    faddp st1,st0
    fstp qword [S+0xe8]
    check dword [S+0xec],0x401090fd
    fnstsw ax
    and eax,0x3800
    check eax,0

    inc ebp

    ; 15: a block left in its middle has the x87 registers it changed.
    ; The first read of a device at a place in the code ends the block
    ; there (it is made again to end at the read); the second time it
    ; does not.
    mov esi,S+0x100
    call device_dirty
    mov esi,S+0x104
    call device_dirty
    check dword [S+0x100],0x3f000000
    check dword [S+0x104],0x3f000000
    inc ebp

    ; 16: ... and when an instruction that is not floating point faults
    mov dword [PTE(A1)],0
    invlpg [A1]
    split
    fix PTE(A1),P1+3,A1
    stale
    fld dword [c_half]
    mov eax,[A1]
    fstp dword [S+0x108]
    check dword [S+0x108],0x3f000000
    inc ebp

    ; 17: ... and when the store of a value the block computed faults
    mov dword [PTE(A1)],0
    invlpg [A1]
    split
    fix PTE(A1),P1+3,A1
    stale
    fld dword [c_half]
    fadd dword [c_2_75]
    fstp dword [A1+0x20]
    check dword [P1+0x20],0x40500000
    inc ebp

    ; 18: ... and when the block writes over its own code
    mov esi,own_code
    mov edi,0x9000
    mov ecx,own_code_end-own_code
    rep movsb
    split
    stale
    mov esi,S+0x10c
    mov eax,0x9000
    call eax
    stale
    mov esi,S+0x110
    mov eax,0x9000
    call eax
    check dword [S+0x10c],0x3f000000
    check dword [S+0x110],0x3f000000

    mov dword [R],0x4b4f5046    ; FPOK
.halt:
    cli
    hlt
    jmp .halt

half:
    fmul dword [c_half]
    ret

device_dirty:
    stale
    fld dword [c_half]
    mov eax,[0xfd000000]
    fstp dword [esi]
    ret

own_code:
    fld dword [c_half]
    mov byte [0x9000+(.patch-own_code)],0x90
.patch:
    nop
    fstp dword [esi]
    ret
own_code_end:

page_fault:                     ; error code, EIP, CS, EFLAGS
    inc dword [R+40]
    mov [R+68],ecx
    mov [R+72],edi
    mov [R+76],esi
    push eax
    push ebx
    mov eax,cr2
    mov [R+44],eax
    mov eax,[esp+12]
    mov [R+48],eax
    mov eax,[FIX]
    mov ebx,[FIX+4]
    mov [eax],ebx
    mov eax,[FIX+8]
    invlpg [eax]
    pop ebx
    pop eax
    add esp,4
    iretd
divide_error:                   ; EIP, CS, EFLAGS
    inc dword [R+80]
    push eax
    mov eax,[esp+4]
    mov [R+84],eax
    pop eax
    mov ecx,7
    iretd
no_fpu:
    inc dword [R+92]
    clts
    iretd
protection:                     ; error code, EIP, CS, EFLAGS
    inc dword [R+88]
    and ebx,~15
    add esp,4
    iretd

    align 16
v1: dd 1.0,2.0,3.0,4.0
v2: dd 2.0,2.0,2.0,2.0
q1: dq 0x0102030405060708
q2: dq 0x1010101010101010
c_half: dd 0.5
c_2_75: dd 2.75
c_m2_5: dd -2.5
c_3: dd 3.0
c_int7: dd 7
    rep_test_handlers
times 0x100000-($-$$) db 0xff
