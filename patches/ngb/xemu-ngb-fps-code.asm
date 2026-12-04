; SPDX-License-Identifier: GPL-2.0-or-later
; Ninja Gaiden Black (USA): the code xemu-ngb-fps.h puts in the unused end
; of the XBE header's page (0x10c00), as xemu-ngb-fps-code.h has it.
;
;   nasm -f bin -o code.bin xemu-ngb-fps-code.asm
;
; The game runs its tasks a whole number of times a frame, each run a
; sixtieth of a second scaled by its speed (a float, 1.0) - except for the
; counters it keeps in ticks. With the speed at 60/fps a tick is that part
; of a sixtieth; `whole` is set on the ticks that complete one, 60 of them
; a second, and the counters patched to call here count on those alone.
bits 32
org 0x10c00
acc:    dd 0                    ; sixtieths of a tick owed, times fps
whole:  dd 1
fps:    dd 60
        dd 0
tick:                           ; 0x30ca19, once before each run of the tasks
        mov [0xd21e4c],edi
        pushfd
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
        ret
        align 4, db 0xcc
motion_eax:                     ; 0x188ad7: a character's ticks in its motion
        cmp byte [whole],0
        je .frozen
        inc word [eax+0x14]
.frozen:
        cmp word [eax+0x2644],0
        ret
        align 4, db 0xcc
motion_esi:                     ; 0x191667, 0x191866
        cmp byte [whole],0
        je .frozen
        inc word [esi+0x14]
.frozen:
        cmp word [esi+0x2644],0
        ret
        align 4, db 0xcc
stop_eax:                       ; 0x18e8e3: the ticks left of a hit's stop
        cmp byte [whole],0
        je .held
        dec ecx
        mov [eax+0x2644],cx
.held:  ret
        align 4, db 0xcc
stop_esi:                       ; 0x191717, 0x191916
        cmp byte [whole],0
        je .held
        dec eax
        mov [esi+0x2644],ax
.held:  ret
        align 4, db 0xcc
end:
