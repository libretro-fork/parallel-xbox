; SPDX-License-Identifier: GPL-2.0-or-later
; A breakpoint set on an address that code returns to is met at the next
; return there, however often the return was made before it was set.
;
; A breakpoint is found where the next block is looked up. The direct CPU
; core remembers the blocks its returns and other computed jumps go to and
; enters them without the lookup; one remembered from before the breakpoint
; was set ran past it (the core's own breakpoint for Dead or Alive 3's
; patch transaction, at an address the game returns to once a frame, was
; missed for hundreds of frames, and the game ran at twice its speed).
;
; Results at 0x300000: R+0 "BPOK" when every case passed, R+4 the number
; of the case that did not (EBP); R+12 the hardware breakpoints taken.
bits 32
org 0xfff00000
%include "rep-common.inc"

%define PD      0x500000
%define PT      0x501000

%macro split 0                  ; ends a block
    jmp %%next
%%next:
%endmacro

start:
    rep_test_init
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
    or eax,0x10                 ; PSE
    mov cr4,eax
    split
    mov eax,PD
    mov cr3,eax
    split
    mov eax,cr0
    or eax,0x80010000           ; PG, WP
    mov cr0,eax
    mov esp,0x00090000

    ; 1: the return, many times; then the breakpoint on where it goes
    xor edx,edx
    mov ecx,20000
    call returns
    check edx,20000
    check dword [R+12],0
    mov eax,returns.back
    mov dr0,eax
    mov eax,1                   ; L0: execution, one byte
    mov dr7,eax
    split
    mov ecx,3
    call returns
    check edx,20003
    check dword [R+12],1        ; (the handler takes the breakpoint out)
    inc ebp

    ; 2: the same through a jump table
    xor edx,edx
    mov ecx,20000
    call jumps
    check edx,20000
    mov eax,jumps.target
    mov dr0,eax
    mov eax,1
    mov dr7,eax
    split
    mov ecx,3
    call jumps
    check edx,20003
    check dword [R+12],2

    mov dword [R],0x4b4f5042    ; BPOK
.halt:
    cli
    hlt
    jmp .halt

returns:
.again:
    call leaf
.back:
    dec ecx
    jnz .again
    ret

leaf:
    inc edx
    ret

jumps:
.again:
    mov eax,.target
    jmp eax
.target:
    inc edx
    dec ecx
    jnz .again
    ret

    rep_test_handlers
times 0x100000-($-$$) db 0xff
