; SPDX-License-Identifier: GPL-2.0-or-later
; Ninja Gaiden Black (USA): the code xemu-ngb-fps.h puts in the unused end
; of the XBE header's page (0x10c00), as xemu-ngb-fps-code.h has it.
;
;   nasm -f bin -o code.bin xemu-ngb-fps-code.asm
;
; The game runs its tasks a whole number of times a frame, each run a
; sixtieth of a second scaled by its speed (a float, 1.0) - except for
; what it counts in runs. With the speed at 60/fps a run is that part of a
; sixtieth; `whole` is set on the runs that complete one, 60 of them a
; second. The pads are read on those runs, what a character decides is
; decided on them, the tasks of its events and cutscenes run on them, and the counters
; patched to call here count on them alone. Every routine starts where xemu-ngb-fps-code.h says it does.
bits 32
org 0x10c00
RUNS    equ 0xdb9ada            ; the game's runs a second, a byte
acc:    dd 0                    ; sixtieths of a run owed, times fps
whole:  dd 1
fps:    dd 60
speed:  dd 0x3f800000           ; 60/fps, a float
fall:   dd 0, 0, 0              ; what a fall adds to a step (the game's
        dd 0                    ; 0.006, 0.03, 0.012), times speed squared

        times 0x20-($-$$) db 0xcc
pads:                           ; 0x30e1e1, 0x30ca04: before each run of the
        pushfd                  ; tasks, where the pads are read
        push eax
        mov eax,[acc]
        add eax,60
        cmp eax,[fps]
        setae byte [whole]
        jb .keep
        sub eax,[fps]
.keep:  mov [acc],eax
        pop eax
        popfd
        cmp byte [whole],0
        jne 0x30d990            ; the pads, as the game reads them
        ret                     ; not this run: what was read stays, no
                                ; button is newly pressed twice

        times 0x60-($-$$) db 0xcc
action:                         ; 0x32192: a character's action - the ticks
        cmp byte [whole],0      ; of its state and the events they set off
        jne 0x29d30
        ret

        times 0x70-($-$$) db 0xcc
motion_eax:                     ; 0x188ad7: a character's ticks in its motion
        cmp byte [whole],0
        je .frozen
        inc word [eax+0x14]
.frozen:
        cmp word [eax+0x2644],0
        ret

        times 0x88-($-$$) db 0xcc
motion_esi:                     ; 0x191667, 0x191866
        cmp byte [whole],0
        je .frozen
        inc word [esi+0x14]
.frozen:
        cmp word [esi+0x2644],0
        ret

        times 0xa0-($-$$) db 0xcc
stop_eax:                       ; 0x18e8e3: the ticks left of a hit's stop
        cmp byte [whole],0
        je .held
        dec ecx
        mov [eax+0x2644],cx
.held:  ret

        times 0xb4-($-$$) db 0xcc
stop_esi:                       ; 0x191717, 0x191916
        cmp byte [whole],0
        je .held
        dec eax
        mov [esi+0x2644],ax
.held:  ret

        times 0xc8-($-$$) db 0xcc
task:                           ; 0x30ca49: is this task run now? (ZF: yes)
        mov eax,[esi]
        test al,1               ; as the game asks: in use, not suspended
        jz .no
        test al,0x20
        jnz .no
        cmp byte [whole],0
        jne .yes
        mov eax,[esi+0xc]       ; what the task is, by where it starts
        cmp eax,0x2df590        ; the game's events: who comes in when
        je .no
        cmp eax,0x1dbee0        ; a cutscene: its steps, cuts and voices
        je .no
.yes:   cmp eax,eax
        ret
.no:    test esp,esp
        ret

        times 0xf8-($-$$) db 0xcc
place:                          ; 0x29680: where a character was a run ago,
        cmp byte [whole],0      ; as the game notes it before each run
        jne .note
        cmp byte [esi+4],0xff   ; one on a path laid out for it (a rider
        je .keep                ; coming in): where it was a sixtieth ago
.note:  mov eax,[edx+0x8c0]
        mov [esi+0xc40],eax
        ret
.keep:  mov eax,[esi+0xc48]     ; the two after it too
        mov dword [esp],0x2969e
        ret

        times 0x124-($-$$) db 0xcc
camera:                         ; 0x46765: the camera on a path laid out for
        cmp byte [whole],0      ; it (a level's opening), a step a sixtieth
        jne 0x435a0
        ret

        times 0x134-($-$$) db 0xcc
essence:                        ; 0x1fdfe2: how long the essence counter's
        push edx                ; flash has lasted, which the game takes as
        push ecx                ; 120 less what is left of its two seconds:
        movzx ecx,byte [RUNS]   ; the two seconds are 2 * runs a second
        lea eax,[ecx+ecx]
        movzx edx,word [esi+0xce]
        sub eax,edx             ; runs since it began
        imul eax,eax,60
        cdq
        idiv ecx                ; sixtieths, as the game goes on to compare
        pop ecx
        pop edx
        ret
        align 4, db 0xcc
end:
