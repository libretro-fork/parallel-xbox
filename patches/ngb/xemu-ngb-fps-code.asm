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
; decided on them, and the counters patched to call here count on them
; alone. Every routine starts where xemu-ngb-fps-code.h says it does.
bits 32
org 0x10c00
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
        align 4, db 0xcc
end:
