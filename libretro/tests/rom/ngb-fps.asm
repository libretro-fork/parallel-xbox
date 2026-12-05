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
%define PLACE   (CODE+0xf8)
%define CAMERA  (CODE+0x124)
%define ESSENCE (CODE+0x134)
%define RUNS    0xdb9ada        ; the game's runs a second
%define G_CAM   0x435a0         ; the game's: the camera's step on a path
%define N_CAM   0x420010
%define OBJ     0x440000        ; a character's object (esi), its state at +4
%define CHR     0x450000        ; the character (edx), where it is at +0x8c0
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
    mov dword [G_CAM],0x001005ff        ; inc dword [N_CAM] / ret
    mov dword [G_CAM+4],0x00c30042
    mov byte [0x2969e],0x68             ; push rate.kept / ret, where the game
    mov dword [0x2969f],rate.kept       ; goes on after the three stores
    mov byte [0x296a3],0xc3

    mov ebx,120
    mov edx,180
    call rate                   ; 1, then 2..10 inside
    mov ebp,11
    mov ebx,90
    mov edx,240
    call rate                   ; 11..19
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
    ; the essence counter's flash: what is left of its two seconds (2 * the
    ; rate, in runs) is told as the sixtieths it has lasted
    mov [RUNS],bl
    mov esi,OBJ
    lea eax,[ebx+ebx]
    mov [esi+0xce],ax           ; just begun: 0
    mov ecx,0x11111111
    push edx
    mov edx,0x22222222
    mov eax,ESSENCE
    call eax
    cmp ax,0
    jne fail
    cmp ecx,0x11111111          ; ecx and edx are the caller's
    jne fail
    cmp edx,0x22222222
    jne fail
    lea eax,[ebx+ebx]
    push eax
    mov eax,ebx
    xor edx,edx
    mov ecx,6
    div ecx                     ; a sixth of a second of runs
    mov ecx,eax
    pop eax
    sub eax,ecx
    mov [esi+0xce],ax
    mov eax,ESSENCE
    call eax
    cmp ax,10                   ; ten sixtieths at any rate
    jne fail
    mov word [esi+0xce],0
    mov eax,ESSENCE
    call eax
    cmp ax,120
    jne fail
    pop edx
    mov word [A+0x14],0
    mov word [B+0x14],0
    mov word [A+0x2644],1000
    mov word [B+0x2644],0
    mov dword [N_PADS],0
    mov dword [N_ACT],0
    mov dword [N_EV],0
    mov dword [N_OTHER],0
    mov dword [N_CAM],0
    mov edi,0
.run:
    mov eax,0x12345678
    mov ecx,PADS
    call ecx
    check eax,0x12345678        ; eax is the caller's
    mov ecx,ACTION
    call ecx
    mov ecx,CAMERA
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
    ; where a character was: noted every run, but on whole runs only for
    ; one on a laid-out path (state 0xff), whose run between goes on past
    ; the three stores (the return is moved to 0x2969e, left on the stack)
    push edx                    ; the counts expected, kept
    mov esi,OBJ
    mov edx,CHR
    mov dword [edx+0x8c0],edi
    mov byte [esi+4],0x30
    mov ecx,PLACE
    call ecx
    cmp [esi+0xc40],edi
    jne fail
    mov byte [esi+4],0xff
    mov dword [esi+0xc48],0x77
    mov dword [edx+0x8c0],0x1000
    push .back                  ; as the call from the game would
    mov ecx,PLACE
    jmp ecx
.back:
    cmp byte [WHOLE],0
    je fail                     ; a run between does not come back here
    cmp dword [esi+0xc40],0x1000
    jne fail
    jmp .placed
.kept:                          ; a run between, through 0x2969e
    cmp byte [WHOLE],0
    jne fail
    cmp eax,0x77                ; what the game stores next is in eax
    jne fail
    cmp [esi+0xc40],edi         ; and the note is the last whole run's
    jne fail
.placed:
    pop edx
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
    check [N_CAM],edx
    inc ebp                     ; 10, 19
    check dword [ACC],0         ; 360 runs are a whole number of sixtieths
    ret

code:
    incbin "ngb-fps-code.bin"
code_end:
    rep_test_handlers
times 0x100000-($-$$) db 0xff
