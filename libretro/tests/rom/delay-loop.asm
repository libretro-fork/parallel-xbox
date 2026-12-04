; SPDX-License-Identifier: GPL-2.0-or-later
; The delay loop every game's Direct3D waits in,
;
;     mov eax,[esp+0] / dec eax / mov [esp+0],eax / jne (the mov)
;
; which both CPU cores run many iterations of at once (translate.c
; xemu_countdown_candidate, xd-translate.c xd_countdown). After it, for
; counts from 1 to a million and CF set or clear: EAX and the count are
; zero, the flags are the last DEC's with CF as it was, the other
; registers are untouched - and the time it took (RDTSC, which counts the
; guest's instructions) is at R+0x40 for each case: run.sh has it the same
; with CPU Boost on and off and under both CPU cores, so no iteration is
; skipped without being paid for.
;
; Results at 0x300000: R+0 "DLOK" when every case passed, R+4 the number
; of the case that failed.
bits 32
org 0xfff00000
%include "rep-common.inc"
%assign slot 0
%macro delay 3                  ; the count, stc or clc, the flags after
    mov esp,0x3ff000
    mov ebx,0x1234abcd
    mov esi,0x55aa55aa
    mov edi,0x0f0f0f0f
    rdtsc
    mov [R+0x40+slot*4],eax
    mov ecx,%1
    %2
    call spin
    pushfd
    pop edx
    and edx,0x8d5
    check edx,%3
    check eax,0
    check ecx,0                 ; (the count was in its place)
    check ebx,0x1234abcd
    check esi,0x55aa55aa
    check edi,0x0f0f0f0f
    check dword [0x3feff8],0
    check esp,0x3ff000
    rdtsc
    sub eax,[R+0x40+slot*4]
    mov [R+0x40+slot*4],eax
    inc ebp
%assign slot slot+1
%endmacro

start:
    rep_test_init
    delay 1,clc,0x44
    delay 1,stc,0x45
    delay 2,clc,0x44
    delay 3,stc,0x45
    delay 400,clc,0x44
    delay 400,stc,0x45
    delay 65537,clc,0x44
    delay 1000000,stc,0x45
    mov dword [R],0x4b4f4c44    ; DLOK
.halt:
    cli
    hlt
    jmp .halt

spin:
    push ecx
    mov dword [esp],ecx
    lea esp,[esp]
.next:
    db 0x8b,0x44,0x24,0x00      ; mov eax,[esp+0]
    db 0x48                     ; dec eax
    db 0x89,0x44,0x24,0x00      ; mov [esp+0],eax
    db 0x75,0xf5                ; jne .next
    pop ecx
    ret
    rep_test_handlers
times 0x100000-($-$$) db 0xff
