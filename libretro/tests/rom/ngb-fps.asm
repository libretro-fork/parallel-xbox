; SPDX-License-Identifier: GPL-2.0-or-later
; The code Patch Manager > Ninja Gaiden Black - Unlocked FPS puts into the
; game (patches/ngb/xemu-ngb-fps-code.asm, assembled by run.sh and taken in
; here as it is), run where the patch puts it and called as the game's
; patched places call it.
;
; A run of the game's tasks is 60/fps of a sixtieth of a second; what the
; game counts in whole runs must count 60 a second all the same. Over 360
; runs that is 180 at 120 and 240 at 90: the times the pads are read and a
; character's action is run (the game's own routines, two counting stubs
; here), the runs the task of the game's events is let run, a character's
; ticks in its motion and the ticks left of a hit's stop; a run that does not count leaves them alone.
;
; Results at 0x300000: R+0 "NGOK" when every case passed, R+4 the number
; of the case that did not (EBP).
bits 32
org 0xfff00000
%include "rep-common.inc"

%define CODE    0x10c00
%define ACC     (CODE+0)
%define WHOLE   (CODE+4)
%define RATE    (CODE+8)
%define PADS    (CODE+0x20)
%define ACTION  (CODE+0x60)
%define M_EAX   (CODE+0x70)
%define M_ESI   (CODE+0x88)
%define S_EAX   (CODE+0xa0)
%define S_ESI   (CODE+0xb4)
%define TASK    (CODE+0xc8)
%define SLOT    0x430000        ; a task's slot: flags, wait, fiber, where it starts
%define N_EV    0x420008        ; the runs the events' task was let run
%define N_OTHER 0x42000c        ; and another task
%define G_PADS  0x30d990        ; the game's: its pads
%define G_ACT   0x29d30         ; a character's action
%define N_PADS  0x420000        ; how often each was called
%define N_ACT   0x420004
%define A       0x400000        ; a character (eax)
%define B       0x410000        ; another (esi)

start:
    rep_test_init
    mov esi,code
    mov edi,CODE
    mov ecx,code_end-code
    rep movsb
    mov dword [G_PADS],0x000005ff       ; inc dword [N_PADS] / ret
    mov dword [G_PADS+4],0x00c30042
    mov dword [G_ACT],0x000405ff        ; inc dword [N_ACT] / ret
    mov dword [G_ACT+4],0x00c30042

    mov ebx,120
    mov edx,180
    call rate                   ; 1, then 2..9 inside
    mov ebp,10
    mov ebx,90
    mov edx,240
    call rate                   ; 10..18
    mov dword [R],0x4b4f474e
.halt:
    cli
    hlt
    jmp .halt

; ebx the rate, edx the counts 360 runs are
rate:
    mov dword [ACC],0
    mov dword [WHOLE],1
    mov [RATE],ebx
    mov word [A+0x14],0
    mov word [B+0x14],0
    mov word [A+0x2644],1000
    mov word [B+0x2644],0
    mov dword [N_PADS],0
    mov dword [N_ACT],0
    mov dword [N_EV],0
    mov dword [N_OTHER],0
    mov edi,0
.run:
    mov eax,0x12345678
    mov ecx,PADS
    call ecx
    check eax,0x12345678        ; eax is the caller's
    mov ecx,ACTION
    call ecx
    mov esi,SLOT
    mov dword [esi],1
    mov dword [esi+0xc],0x2df590    ; the game's events: on whole runs
    mov ecx,TASK
    call ecx
    jnz .not
    inc dword [N_EV]
.not:
    mov dword [esi+0xc],0x320e0     ; any other task: every run
    mov ecx,TASK
    call ecx
    jnz .other
    inc dword [N_OTHER]
.other:
    mov dword [esi],0x21            ; suspended: never
    mov ecx,TASK
    call ecx
    jz fail
    mov dword [esi],0               ; not in use: never
    mov ecx,TASK
    call ecx
    jz fail
    mov eax,A
    mov ecx,M_EAX
    call ecx
    jz fail                     ; its stop is not over: [eax+0x2644] is 1000..
    mov esi,B
    mov ecx,M_ESI
    call ecx
    jnz fail                    ; and this one has none
    mov eax,A
    movzx ecx,word [eax+0x2644]
    mov ebx,S_EAX
    call ebx
    mov esi,B
    mov eax,5
    mov ebx,S_ESI
    call ebx                    ; counts 5 down to 4 into [esi+0x2644], or not
    cmp byte [WHOLE],0
    je .held
    check word [B+0x2644],4
    mov word [B+0x2644],0
.held:
    check word [B+0x2644],0
    inc edi
    cmp edi,360
    jb .run
    inc ebp                     ; 2, 11
    movzx eax,word [A+0x14]
    check eax,edx
    inc ebp                     ; 3, 12
    movzx eax,word [B+0x14]
    check eax,edx
    inc ebp                     ; 4, 13
    movzx eax,word [A+0x2644]
    add eax,edx
    check eax,1000
    inc ebp                     ; 5, 14
    check [N_PADS],edx
    inc ebp                     ; 6, 15
    check [N_ACT],edx
    inc ebp                     ; 7, 16
    check [N_EV],edx
    inc ebp                     ; 8, 17
    check dword [N_OTHER],360
    inc ebp                     ; 9, 18
    check dword [ACC],0         ; 360 runs are a whole number of sixtieths
    ret

code:
    incbin "ngb-fps-code.bin"
code_end:
    rep_test_handlers
times 0x100000-($-$$) db 0xff
