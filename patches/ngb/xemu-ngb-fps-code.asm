; SPDX-License-Identifier: GPL-2.0-or-later
; Ninja Gaiden Black (USA): the code xemu-ngb-fps.h puts in the unused rest
; of the XBE header's page (from 0x10b00), as xemu-ngb-fps-code.h has it.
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
org 0x10b00
; The page's zeros before the code, taken when the code after it had filled
; the rest: routines only.
shot:                           ; 0x152a9e: the way an arrow (or what else
        call 0x1598d0           ; is shot or thrown) flies in a run, which
        mov eax,[0xdb5e30]      ; the game takes as a sixtieth's from its
        jmp shot_placed         ; motion: from where it was (the caller's
        nop                     ; three floats) the speed's part of it
shot_axis:
        movss xmm0,[eax+ecx*4+0x8c0]
        subss xmm0,[esp+ecx*4+0x18]
        mulss xmm0,[speed]
        addss xmm0,[esp+ecx*4+0x18]
        movss [eax+ecx*4+0x8c0],xmm0
        dec ecx
        jns shot_axis
        pop ecx
        ret


; A cutscene is played as the game plays it: every run a sixtieth at the
; game's own speed, and the frames between waited out (the picture stays).
; So is what the events' task draws as it runs when there is no play (a
; game over, the title) or the play stands still (a menu, the map, a
; message): held to 60 runs a second with the frames between shown, every
; other frame was black; run every frame, it went at the rate.
; Its code has things happen on the frame its count is at, in parts that
; run every frame: with the count held between two sixtieths they happened
; twice, and one of them (a scene that takes 400 of a pool of 511 at its
; frame 0xf1) stopped the game.
cut:    push ecx
        push edx
        call owed
        xor ecx,ecx
.more:  inc ecx                 ; the blanks this run is worth: 2 at 120,
        add eax,60              ; 2 and 1 in turn at 90
        cmp eax,[fps]
        jb .more
        sub eax,[fps]
        mov [acc],eax
        call DYING              ; (twice as many through his death and
        call MOVIE              ; through a movie, which the game shows a
        nop                     ; frame of every other blank: two routines
.live:                          ; in the padding after functions)
        cmp byte [incut],0
        jne .wait
        call first              ; the first run of a cutscene
        mov [due],edx
        nop
.wait:  mov edx,[VBLANKS]       ; counted by the game's own interrupt
        call CUTWAIT            ; (sub edx,[due], and where that is before
        js .wait                ; the blank it is due at the thread sleeps a
        nop                     ; millisecond: see CUTWAIT)
        cmp edx,2
        jb cutnext
        mov edx,[VBLANKS]       ; late (a load): from here
        mov [due],edx
        jmp cutnext
going:                          ; 0x199efd: one that flies to a place (a boss
        movss xmm0,[speed]      ; across the hall) gains speed a run up to
        movss xmm1,[esp+0x2c]   ; its fastest and slows as it comes there
        mulss xmm1,xmm0         ; (0x199df0; 0x3bb60 gives the fastest and
        movss [esp+0x2c],xmm1   ; the gain). A run's fastest is the speed's
        mulss xmm0,xmm0         ; part, what a run gains its square's: as
        mulss xmm0,[esp+0x30]   ; they were she crossed the hall in half
        movss [esp+0x30],xmm0   ; the time at 120
        test eax,eax
        ret 8
first:                          ; (cut: its first run is due as long after the
        mov edx,[VBLANKS]       ; last run as it is worth, which was a blank
        lea edx,[edx+ecx-1]     ; ago: a hit's stop of the play was a
        ret                     ; sixtieth short at 120)
        times 0xe0-($-$$) db 0xcc
fade:                           ; 0x312d05: how far a fade of the screen is
        addss xmm0,xmm1         ; (0xc06000), which the game steps by the
        mulss xmm0,[speed]      ; frame: the speed's part of the step
        addss xmm0,[0xc06000]
        ret

timed:                          ; 0xf82a7: how long each of the twenty timed
        add ax,[whole]          ; things at 0x5b67a0 (a hit's stop of the
        cmp cx,bx               ; play is one) has been going, as an effect's
        ret
        times 0x100-($-$$) db 0xcc
code:
RUNS    equ 0xdb9ada            ; the game's runs a second, a byte
acc:    dd 0                    ; sixtieths of a run owed, times fps
whole:  dd 1
fps:    dd 60
speed:  dd 0x3f800000           ; 60/fps, a float
fall:   dd 0, 0, 0              ; what a fall adds to a step (the game's
        dd 0                    ; 0.006, 0.03, 0.012), times speed squared

        times 0x20-($-code) db 0xcc
pads:                           ; 0x30e1e1, 0x30ca04: before each run of the
        jmp pads3               ; tasks, where the pads are read

HALF    equ 0x4148c0            ; the game's 0.5
fastest:                        ; 0x1965c0, 0x1965d0: a fall's step is kept
        fld dword [HALF]        ; no longer than 0.5; a step being the
        fmul dword [speed]      ; speed's part of a sixtieth's, that is the
        ret                     ; speed's part of 0.5 (twice as fast a
fastest_x:                      ; fall at 120, left as it was)
        movss xmm0,[HALF]
        mulss xmm0,[speed]
        ret
waits:                          ; 0x2930c: what a character has counted of
        cmp byte [whole],0      ; frames since it was last aimed at (words
        jne 0x2a950             ; at 0x1f8 to 0x1fe of its object, which
        ret                     ; what it does next waits on): whole runs
modes:                          ; 0x32121: which way the play takes the pads
        cmp byte [whole],0      ; (0x32ec0): how long it has (0xdb9cbc,
        jne 0x32ec0             ; which enemies wait on) and a count down
        ret                     ; of 30 (0xdb9cbe) are stepped in it

        times 0x60-($-code) db 0xcc
action:                         ; 0x32192: a character's action - the ticks
        cmp byte [whole],0      ; of its state and the events they set off
        jne 0x29d30
        ret

        times 0x70-($-code) db 0xcc
motion_eax:                     ; 0x188ad7: a character's ticks in its motion
        cmp byte [whole],0
        je .frozen
        inc word [eax+0x14]
.frozen:
        cmp word [eax+0x2644],0
        ret

        times 0x88-($-code) db 0xcc
motion_esi:                     ; 0x191667, 0x191866
        cmp byte [whole],0
        je .frozen
        inc word [esi+0x14]
.frozen:
        cmp word [esi+0x2644],0
        ret

        times 0xa0-($-code) db 0xcc
stop_eax:                       ; 0x18e8e3: the ticks left of a hit's stop
        cmp byte [whole],0
        je .held
        dec ecx
        mov [eax+0x2644],cx
.held:  ret

        times 0xb4-($-code) db 0xcc
stop_esi:                       ; 0x191717, 0x191916
        cmp byte [whole],0
        je .held
        dec eax
        mov [esi+0x2644],ax
.held:  ret

        times 0xc8-($-code) db 0xcc
task:                           ; 0x30ca49: is this task run now? (ZF: yes)
        mov eax,[esi]
        test al,1               ; as the game asks: in use, not suspended
        jz .no
        test al,0x20
        jnz .no
        cmp byte [whole],0
        jne .yes
        mov eax,[esi+0xc]       ; what the task is, by where it starts
        jmp held
.yes:   cmp eax,eax
        ret
.no:    test esp,esp
        ret

tick:                           ; 0xf0a79: how long an effect has been going
        push eax                ; (the word at 0x15c of each of the forty at
        mov eax,[whole]         ; 0x5b6930, which the draw task counts up a
        add [esi+0x15c],ax      ; run and all they do is timed by): counted
        pop eax                 ; in sixtieths
        ret
        times 0xf8-($-code) db 0xcc
place:                          ; 0x29680: where a character was a run ago,
        mov eax,[edx+0x8c0]     ; as the game notes it before each run
        mov [esi+0xc40],eax
        ret
ease:                           ; 0x3fff0: an angle the camera turns
        divss xmm0,[speed]      ; after (its ease made the speed's part of
        cvtsi2ss xmm1,edx       ; a sixtieth's, its most a turn in a run
        mulss xmm1,[speed]      ; too); then as the game begins
        cvttss2si edx,xmm1
        xorps xmm1,xmm1
        ucomiss xmm1,xmm0
        ret

        times 0x124-($-code) db 0xcc
camera:                         ; 0x46765: the camera on a path laid out for
        cmp byte [whole],0      ; it (a level's opening), a step a sixtieth
        jne 0x435a0
        ret

        times 0x134-($-code) db 0xcc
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

        times 0x154-($-code) db 0xcc
prompt:                         ; 0x23171f: a prompt (what a button does
        cmp byte [whole],0      ; here) is taken down on a run nothing asked
        je .skip                ; for it; what asks runs a sixtieth apart
        cmp [0xbce04c],ebx      ; asked for since the last look?
        ret
.skip:  mov dword [esp],0x2319d6 ; between two: neither looked at nor
        ret                     ; forgotten

        times 0x16c-($-code) db 0xcc
text:                           ; 0x1ebe1a: how far a piece of the screen's
        mov eax,[esi+0x24]      ; text is into its fade or move, in runs
        cmp byte [whole],0
        je .held
        lea ecx,[eax+1]
        mov [esi+0x24],ecx
.held:  ret

        times 0x180-($-code) db 0xcc
PLAY    equ 0xd21c80            ; the task of what the characters decide:
                                ; its flags, 0x20 while the play stands
                                ; still for a menu, a map or a message
                                ; (the rest of pads was here)
OBJECT  equ 0xdb9e9c            ; the character's object: +0x600 what hit it (2 and up: a hit),
                                ; +0x606 not used by the game: 1, the hit waits for a whole run
TAKEN   equ 0x252841            ; a hit that waits is kept, and waits no more; or the game's read
WAITING equ 0x252ab1            ; between: a hit read this run waits (with 0x255041); not hit
HELD3   equ 0x25ea21            ; the third of the tasks run on whole runs: (ZF: run now)
CUTWAIT equ 0xf7e01             ; cut's wait for the blank a run is due at: asleep, not turning
DYING   equ 0xd3e61             ; doubles ecx through his death
MOVIE   equ 0xd5741             ; and while the task at 0xd21de0 is held (a movie)
OVER    equ 0x424050            ; how far his death is: the game counts the
                                ; frames it draws of it (the screen fades
                                ; from 60, the game is over at 180)
count:                          ; 0xfe070: one more, on whole runs
        cmp byte [whole],0
        je .no
        lea edx,[eax+esi+1]
        mov [OVER],edx
.no:    ret
sixty:                          ; 0xfdf88: is it at 60? (ZF: yes) What is
        cmp dword [OVER],0x3c   ; done then is done once, though the count
        jne .no                 ; stands there for more than a run
        cmp byte [whole],1
.no:    ret

held_more:                      ; (held: there is more of it in the padding
        jmp HELD3               ; after a function)

        times 0x1ac-($-code) db 0xcc
react:                          ; 0x32152: what is done for each character
        jmp 0x298f0             ; before its action, every run (it sets up
                                ; the pose that is drawn); see hits

struck:                         ; 0x29307: who hit the character is read
        mov eax,[OBJECT]        ; from the hits found, a run after they were
        jmp TAKEN               ; found: not over one that waits (see hits)

        times 0x1bc-($-code) db 0xcc
held:                           ; the rest of task: the tasks run on whole
        cmp eax,0x2df590        ; runs. The game's events: who comes in when
        je .no
        cmp eax,0x1dbee0        ; a cutscene: its steps, cuts and voices
        je .no
        jmp short held_more     ; what a level has happen (0x297250): each
.no:    test esp,esp            ; thing's count of frames and what it does
        ret                     ; at them
        int3

shot_placed:                    ; (shot: but not the run its script goes on
        push ecx                ; to its next part in - the word at 0x277c
        mov cx,[eax+0x277c]     ; of the character no longer the one at
        cmp cx,[eax+0x277e]     ; 0x277e - which is the run it is put where
        mov ecx,2               ; it starts from: a fireball put half the
        je shot_axis            ; way up from the hand flew in under what
        pop ecx                 ; it was aimed at)
        ret
owed:                           ; (cut: what is owed of a sixtieth when its
        mov eax,[acc]           ; first run comes is dropped. That run is a
        cmp byte [incut],0      ; whole sixtieth from where the last run
        jne .in                 ; left off, as each after it)
        xor eax,eax
.in:    ret
        times 0x200-($-code) db 0xcc
turn:                           ; 0x47b2e: what the right stick turns the
        mulss xmm4,[0x4152ac]   ; camera round the player by in a run: the
        mulss xmm4,[speed]      ; game's own, times the speed
        ret

        times 0x214-($-code) db 0xcc
tilt:                           ; 0x47b36: the same, up and down
        mulss xmm5,[0x41492c]
        mulss xmm5,[speed]
        ret

        times 0x228-($-code) db 0xcc
look:                           ; 0x4fa3c: the same through his eyes, the
        addss xmm0,[0x414a5c]   ; factor of both ways
        mulss xmm0,[speed]
        ret

        times 0x23c-($-code) db 0xcc
fly:                            ; 0x1949df: the way one that flies (a bat)
        movss xmm0,[speed]      ; goes forward in a run, which the game
        movss xmm1,[esp+0x10]   ; takes from its speed as it stands: the
        mulss xmm1,xmm0         ; part of it a run is worth
        movss [esp+0x10],xmm1
        movss xmm1,[esp+0x14]
        mulss xmm1,xmm0
        movss [esp+0x14],xmm1
        movss xmm1,[esp+0x18]
        mulss xmm1,xmm0
        movss [esp+0x18],xmm1
        jmp 0x195f75

        times 0x27c-($-code) db 0xcc
hits:                           ; 0x2af77: is the character hit? Looked
        cmp byte [whole],0      ; for on the runs the one who hit decides
        jne 0x15fb0             ; on, so that what a hit or a grab puts it
        jmp WAITING             ; in begins in step with the other's motion;
                                ; between: not hit (0xffff), and a hit read
                                ; this run waits for the next: it was lost,
                                ; half the hits at 120 and a third at 90

        times 0x290-($-code) db 0xcc
SCENE   equ 0xd21c40            ; the flags of the cutscene's task: 1, one plays
SPEED   equ 0xdb988c            ; the game's speed
VBLANKS equ 0xd21738            ; the game's count of vertical blanks
incut:  dd 0                    ; the last run was a cutscene's
rspeed: dd 0x3f800000           ; the rate's speed and what a fall adds at
rfall:  dd 0, 0, 0              ; it, to come back to (xemu-ngb-fps.h)
due:    dd 0                    ; the blank a cutscene's next run is due at

pads3:
        pushfd
        push eax
        test byte [SCENE],1     ; a cutscene,
        jnz cut
        test byte [PLAY],1      ; no play at all (a game over, the title),
        jz cut
        test byte [PLAY],0x20   ; or the play standing still for a menu, a
        jnz cut                 ; map or a message: see cut
        test byte [OVER+3],0x80 ; or his death (the frames of it counted, not
        jz cut                  ; -1): what is written over it is drawn by
                                ; the events, held between sixtieths
        cmp byte [incut],0
        je .rate
        mov byte [incut],0      ; the first run after a cutscene: the
        mov eax,[rspeed]        ; rate's speed again
        mov [speed],eax
        mov [SPEED],eax
        mov al,[fps]
        mov [RUNS],al
        mov eax,[rfall]
        mov [fall],eax
        mov eax,[rfall+4]
        mov [fall+4],eax
        mov eax,[rfall+8]
        mov [fall+8],eax
.rate:  mov eax,[acc]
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

cutnext:                        ; (the rest of cut, for which there is no
        add [due],ecx           ; room before fade)
        pop edx
        pop ecx
        mov byte [whole],1
        mov eax,0x3f800000
        mov [speed],eax
        mov [SPEED],eax
        mov byte [RUNS],60
        mov dword [fall],0x3bc49ba6    ; 0.006, 0.03, 0.012: the game's
        mov dword [fall+4],0x3cf5c28f
        mov dword [fall+8],0x3c449ba6
        mov byte [incut],1
        pop eax
        popfd
        jmp 0x30d990




going_1:                        ; 0x199f5d, 0x199f8a: the fastest is also
        movss xmm1,[esp+0x24]   ; what a run slows by; that once more
        mulss xmm1,[speed]
        ret
going_2:
        fld dword [esp+0x24]
        fmul dword [speed]
        fmul dword [esp+0x18]
        ret
        times 0x3c8-($-code) db 0xcc
objects:                        ; 0x2cb1a1: the step of what a level has that
        cmp byte [whole],0      ; moves by itself (a swinging ball, a door),
        jne 0x29c9f0            ; one of the calls its task at 0x2cb080 makes
        ret                     ; for each; the rest (how the room is lit
                                ; and drawn among it) runs every run
ended:                          ; 0x2af5c: a character whose motion is over
        cmp byte [whole],0      ; is put in the one it waits in, before
        jne 0x2b770             ; the next is asked for (see hits): on
        ret                     ; whole runs too, or it is drawn waiting
                                ; for the frame between
inputs:                         ; 0x32117: what the play keeps of the pads -
        cmp byte [whole],0      ; where the stick was the last 30 runs, how
        je .no                  ; long a button is held, how long ago the
        call 0x32770            ; presses before were, how long a press is
        jmp 0x32a50             ; still taken: in the runs the pads are read
.no:    ret                     ; in, or all of it is half as long at 120
        align 4, db 0xcc
end:
