; SPDX-License-Identifier: GPL-2.0-or-later
; What the direct CPU core (target/i386/direct) must get right about guest
; memory and control flow, with paging on. Every case holds for the
; recompiler too: run.sh runs the ROM under both CPU cores and compares.
;
;  1  a page of RAM at two addresses: a store through one is read
;     through the other
;  2  a page table entry changed, INVLPG: the address shows the new page
;  3  a load from a page not present: #PF with the address, the error
;     code and the instruction's address; registers and flags as before
;     the instruction; the instruction runs again
;  4  a store to a read-only page with CR0.WP: #PF, error code 3
;  5  code rewritten after it ran (called by CALL, by CALL through
;     memory and by a computed jump): the new code runs
;  6  code at two addresses: it finds its own address at each
;  7  addresses that wrap at 4 GiB, up and down
;  8  a push across a page boundary
;  9  a store across a page boundary whose second page is not present:
;     #PF at the second page, nothing stored before it
; 10  returns to many addresses through one RET, then code at one of
;     them rewritten
; 11  a page table entry changed, CR3 loaded (no INVLPG): the address
;     shows the new page, to loads and to stores
; 12  an entry made not present, CR4.PGE changed: #PF
; 13  an entry made read-only, CR3 loaded: a store takes #PF, error code 3
; 14  a page directory entry changed, CR3 loaded: its 4 MiB show the new
;     pages
; 15  CR3 loaded 2000 times between stores to 64 pages: every store lands
;     (and run.sh has the direct core map those pages once, not each time)
; 16  a #PF in a block before the block sets the flags: the flags pushed
;     are the ones the block was entered with
; 17  REP MOVS and REP STOS longer than the instructions the block may
;     still run: the flags they were entered with are the flags after
; 18  a jump to an address with nothing behind it: what is read there is
;     run (zeroes: ADD [EAX],AL, and its #PF), not the end of the core
;
; Results at 0x300000: R+0 "XDOK" when every case passed, R+4 the number
; of the case that failed, R+40 the #PFs taken.
bits 32
org 0xfff00000
%include "rep-common.inc"
%define PD      0x500000
%define PT      0x501000
%define PTE(va) (PT + ((va) >> 12) * 4)
%define FIX     (R + 0x100)     ; PTE address, value, address to INVLPG
%define A1      0x3f0000        ; addresses the cases map
%define A2      0x3f1000
%define A3      0x3f2000
%define A4      0x3f3000
%define A5      0x3f4000
%define P1      0x380000        ; pages of RAM they map them to
%define P2      0x381000
%define P3      0x382000
%define CODE    0x210000        ; where the cases' code is copied to

%macro split 0                  ; ends a block: the recompiler has the
    jmp %%next                  ; privileged instruction's, the direct
%%next:                         ; core the one that follows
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
    or eax,0x10
    mov cr4,eax
    split
    mov eax,PD
    mov cr3,eax
    split
    mov eax,cr0
    or eax,0x80010000           ; PG, WP
    mov cr0,eax
    mov esp,0x00090000
    mov esi,funcs
    mov edi,CODE
    mov ecx,funcs_end-funcs
    rep movsb

    ; 1
    mov dword [PTE(A1)],P1+3
    invlpg [A1]
    split
    mov dword [P1+0x10],0x11111111
    mov eax,[A1+0x10]
    check eax,0x11111111
    mov dword [A1+0x14],0x22222222
    mov ebx,P1
    mov eax,[ebx+0x14]
    check eax,0x22222222
    add dword [A1+0x14],1
    check dword [P1+0x14],0x22222223
    inc ebp

    ; 2
    mov dword [P2+0x10],0x33333333
    mov eax,[A1+0x10]           ; (the address is in use)
    mov dword [PTE(A1)],P2+3
    invlpg [A1]
    split
    mov eax,[A1+0x10]
    check eax,0x33333333
    mov dword [A1+0x18],0x44444444
    check dword [P2+0x18],0x44444444
    check dword [P1+0x18],0
    inc ebp

    ; 3
    mov dword [PTE(A2)],0
    invlpg [A2]
    split
    mov dword [P3+8],0x55555555
    fix PTE(A2),P3+3,A2
    mov dword [R+40],0
    mov ebx,0x12345678
    mov ecx,A2
    mov edx,0x9abcdef0
    stc
.load:
    mov eax,[ecx+8]
    jnc fail
    check eax,0x55555555
    check ebx,0x12345678
    check edx,0x9abcdef0
    check dword [R+40],1
    check dword [R+44],A2+8
    check dword [R+48],0
    check dword [R+52],.load
    check dword [R+56],0x12345678
    inc ebp

    ; 4
    mov dword [PTE(A3)],P1+1    ; present, read-only
    invlpg [A3]
    split
    mov eax,[A3+0x20]           ; reading it is fine
    fix PTE(A3),P1+3,A3
    mov dword [R+40],0
    mov eax,0x66666666
.store:
    mov [A3+0x20],eax
    check dword [R+40],1
    check dword [R+44],A3+0x20
    check dword [R+48],3
    check dword [R+52],.store
    check dword [P1+0x20],0x66666666
    inc ebp

    ; 5
    mov eax,CODE+(value-funcs)
    call eax
    check eax,0x1001
    call eax_through_memory
    check eax,0x1001
    mov dword [CODE+(value-funcs)+1],0x2002
    mov eax,CODE+(value-funcs)
    call eax
    check eax,0x2002
    call eax_through_memory
    check eax,0x2002
    mov byte [CODE+(value-funcs)+1],0x03
    mov eax,CODE+(value-funcs)
    mov ebx,.back
    push ebx
    jmp eax
.back:
    check eax,0x2003
    inc ebp

    ; 6
    mov eax,CODE+(whereami-funcs)
    call eax
    check eax,CODE+(whereami.here-funcs)
    mov dword [PTE(A4)],CODE+3
    invlpg [A4]
    split
    mov eax,A4+(whereami-funcs)
    call eax
    check eax,A4+(whereami.here-funcs)
    mov eax,CODE+(whereami-funcs)
    call eax
    check eax,CODE+(whereami.here-funcs)
    mov eax,A4+(whereami-funcs)
    call eax
    check eax,A4+(whereami.here-funcs)
    inc ebp

    ; 7
    mov dword [4],0x77777777
    mov ebx,0xfffffffc
    mov eax,[ebx+8]
    check eax,0x77777777
    mov ecx,2
    mov eax,[ebx+ecx*4]
    check eax,0x77777777
    mov eax,[0xfffffff0]
    mov ebx,8
    mov edx,[ebx-0x18]
    check edx,eax
    inc ebp

    ; 8
    mov dword [0x391ffc],0
    mov dword [0x392000],0
    mov edx,esp
    mov esp,0x392002
    mov eax,0x88776655
    push eax
    check esp,0x391ffe
    pop ebx
    mov esp,edx
    check ebx,0x88776655
    check dword [0x391ffc],0x66550000
    check dword [0x392000],0x00008877
    inc ebp

    ; 9
    mov dword [PTE(A1)],P1+3
    invlpg [A1]
    split
    mov dword [PTE(A2)],0
    invlpg [A2]
    split
    mov dword [A1+0xffc],0
    mov dword [P3],0
    fix PTE(A2),P3+3,A2
    mov dword [R+40],0
    mov eax,0x99aabbcc
    mov ebx,A1+0xffe
.cross:
    mov [ebx],eax
    check dword [R+40],1
    check dword [R+44],A2
    check dword [R+48],2
    check dword [R+52],.cross
    check dword [R+60],0        ; nothing stored when the #PF was taken
    check dword [A1+0xffc],0xbbcc0000
    check dword [P3],0x000099aa
    inc ebp

    ; 10
    xor esi,esi
    mov ecx,64
.returns:
    mov eax,ecx
    and eax,7
    mov eax,[CODE+(landings-funcs)+eax*4]
    add eax,CODE-funcs
    call eax
    add esi,eax
    loop .returns
    check esi,8*(1+2+3+4+5+6+7+8)
    mov byte [CODE+(land3-funcs)+1],0x40
    mov ecx,64
    xor esi,esi
.again:
    mov eax,ecx
    and eax,7
    mov eax,[CODE+(landings-funcs)+eax*4]
    add eax,CODE-funcs
    call eax
    add esi,eax
    loop .again
    check esi,8*(1+2+0x40+4+5+6+7+8)

    inc ebp

    ; 11
    mov dword [PTE(A1)],P1+3
    mov eax,cr3
    mov cr3,eax
    split
    mov dword [P1+0x30],0x0b0b0b0b
    mov dword [P2+0x30],0x1b1b1b1b
    mov eax,[A1+0x30]
    check eax,0x0b0b0b0b
    mov dword [A1+0x34],0x2b2b2b2b
    mov dword [PTE(A1)],P2+3
    mov eax,cr3
    mov cr3,eax
    split
    mov eax,[A1+0x30]
    check eax,0x1b1b1b1b
    mov dword [A1+0x34],0x3b3b3b3b
    check dword [P2+0x34],0x3b3b3b3b
    check dword [P1+0x34],0x2b2b2b2b
    inc ebp

    ; 12
    mov dword [PTE(A1)],P1+3
    mov eax,cr3
    mov cr3,eax
    split
    mov eax,[A1+0x30]           ; (the address is in use)
    mov dword [PTE(A1)],0
    mov eax,cr4
    xor eax,0x80
    mov cr4,eax
    split
    fix PTE(A1),P1+3,A1
    mov dword [R+40],0
.gone:
    mov eax,[A1+0x30]
    check eax,0x0b0b0b0b
    check dword [R+40],1
    check dword [R+44],A1+0x30
    check dword [R+48],0
    check dword [R+52],.gone
    inc ebp

    ; 13
    mov dword [A1+0x38],0x0d0d0d0d ; (in use, for stores)
    mov dword [PTE(A1)],P1+1
    mov eax,cr3
    mov cr3,eax
    split
    fix PTE(A1),P1+3,A1
    mov dword [R+40],0
    mov eax,0x1d1d1d1d
.readonly:
    mov [A1+0x38],eax
    check dword [R+40],1
    check dword [R+44],A1+0x38
    check dword [R+48],3
    check dword [R+52],.readonly
    check dword [P1+0x38],0x1d1d1d1d
    inc ebp

    ; 16
    mov esi,3                   ; (the block is jumped to from the second)
.entered:
    mov dword [PTE(A1)],P1+1
    mov eax,cr3
    mov cr3,eax
    split
    fix PTE(A1),P1+3,A1
    mov dword [R+64],0
    mov eax,0x80000000
    add eax,eax                 ; CF, ZF, PF, OF; no SF
    jmp .flags
.flags:
    mov dword [R+68],0          ; (the block's own flags come after these)
    mov dword [R+72],0
    mov [A1+0x3c],eax
    cmp eax,1
    jnc fail
    mov eax,[R+64]
    and eax,0x8c5
    check eax,0x845
    dec esi
    jnz .entered
    inc ebp

    ; 14
    mov dword [0x400040],0x0e0e0e0e
    mov dword [0x800040],0x1e1e1e1e
    mov dword [PD+8],0x400083
    mov eax,cr3
    mov cr3,eax
    split
    check dword [0x800040],0x0e0e0e0e
    mov dword [0x800044],0x2e2e2e2e
    mov dword [PD+8],0x800083
    mov eax,cr3
    mov cr3,eax
    split
    check dword [0x800040],0x1e1e1e1e
    check dword [0x400044],0x2e2e2e2e
    check dword [0x800044],0
    inc ebp

    ; 15
    mov ecx,2000
.flushes:
    mov ebx,0x600000
    mov edx,64
.touch:
    add dword [ebx],1
    add ebx,0x1000
    dec edx
    jnz .touch
    mov eax,cr3
    mov cr3,eax
    split
    dec ecx
    jnz .flushes
    check dword [0x600000],2000
    check dword [0x63f000],2000
    inc ebp

    ; 17
    mov edx,40
.strings:
    mov esi,0x600000
    mov edi,0x700000
    mov ecx,0x20000
    cmp edx,edx                 ; ZF, PF; no CF, SF, OF
    stc
    rep movsd
    jnz fail
    jnc fail
    jnp fail
    js fail
    jo fail
    mov edi,0x700000
    mov ecx,0x20000
    mov eax,0x80000000
    add eax,eax                 ; CF, ZF, PF, OF; no SF
    rep stosd
    jnz fail
    jnc fail
    jno fail
    js fail
    dec edx
    jnz .strings
    check dword [0x77fffc],0
    inc ebp

    ; 18
    mov edi,0x7070
    mov eax,.nothing
    call gate
    mov dword [PTE(A5)],0
    mov eax,cr3
    mov cr3,eax
    split
    mov [R+0x90],esp
    mov dword [R+0x94],0x0c000001
    mov eax,A5
    jmp dword [R+0x94]
.nothing:
    mov eax,[esp+4]
    mov esp,[R+0x90]
    check eax,0x0c000001
    mov eax,cr2
    check eax,A5
    mov edi,0x7070
    mov eax,page_fault
    call gate

    mov dword [R],0x4b4f4458    ; XDOK
.halt:
    cli
    hlt
    jmp .halt

eax_through_memory:
    mov dword [R+0x80],CODE+(value-funcs)
    call [R+0x80]
    ret

page_fault:                     ; error code, EIP, CS, EFLAGS
    inc dword [R+40]
    push eax
    push ebx
    mov eax,cr2
    mov [R+44],eax
    mov eax,[esp+8]
    mov [R+48],eax
    mov eax,[esp+12]
    mov [R+52],eax
    mov eax,[esp]
    mov [R+56],eax              ; EBX at the fault
    mov eax,[P1+0xffc]
    mov [R+60],eax
    mov eax,[esp+20]
    mov [R+64],eax              ; EFLAGS at the fault
    mov eax,[FIX]
    mov ebx,[FIX+4]
    mov [eax],ebx
    mov eax,[FIX+8]
    invlpg [eax]
    pop ebx
    pop eax
    add esp,4
    iretd

; copied to CODE: position-independent but for what it finds out
funcs:
value:
    mov eax,0x1001
    ret
    align 16
whereami:
    call .here
.here:
    pop eax
    ret
    align 16
landings:
    dd land1,land2,land3,land4,land5,land6,land7,land8
%macro landing 2
    align 16
%1: mov eax,%2
    ret
%endmacro
    landing land1,1
    landing land2,2
    landing land3,3
    landing land4,4
    landing land5,5
    landing land6,6
    landing land7,7
    landing land8,8
funcs_end:
    rep_test_handlers
times 0x100000-($-$$) db 0xff
