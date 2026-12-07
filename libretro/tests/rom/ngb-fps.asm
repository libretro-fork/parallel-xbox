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

%define BASE    0x10b00         ; where the code begins: 0x100 before
%define CODE    (BASE+0x100)    ; what the offsets are from
%define SHOT    (BASE+0)
%define G_SHOT  0x1598d0        ; the game's: an arrow's way of a sixtieth, by its motion
%define ARROW   0x460000        ; an arrow (the game keeps which at 0xdb5e30)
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
%define PROMPT  (CODE+0x154)
%define TEXT    (CODE+0x16c)
%define ASKED   0xbce04c        ; the game's: a prompt was asked for
%define REACT   (CODE+0x1ac)
%define G_REACT 0x298f0         ; the game's: what a hit does to the one hit
%define N_REACT 0x420014
%define HITS    (CODE+0x27c)
%define OBJECTS (CODE+0x3c8)
%define FADE    (BASE+0xe0)
%define COUNT   (CODE+0x180)
%define SIXTY   (CODE+0x194)
%define OVER    0x424050        ; the game's: the frames drawn of his death
%define FADED   0xc06000        ; and how far the screen's fade is, a float
%define N_SIXTY 0x420024
%define ENDED   (CODE+0x3d6)
%define G_ENDED 0x2b770         ; the game's: a character put in the motion it waits in
%define N_ENDED 0x420028
%define FASTEST (CODE+0x25)
%define FASTEST_X (CODE+0x32)
%define G_HALF  0x4148c0        ; the game's 0.5
%define WAITS   (CODE+0x43)
%define G_WAITS 0x2a950         ; the game's: a character's counts of frames since it was aimed at
%define N_WAITS 0x42002c
%define INPUTS  (CODE+0x3e4)
%define G_HIST  0x32770         ; the game's: the pads' history of a run
%define G_HELD  0x32a50         ; and how long each button is held
%define N_HIST  0x420030
%define N_HELD  0x420034
%define MODES   (CODE+0x51)
%define G_MODES 0x32ec0         ; the game's: which way the play takes the pads
%define N_MODES 0x420038
%define PULSE   0x1fa2e2        ; the two routines in the padding after
%define PULSE_X 0x1fa982        ; a function (xemu-ngb-fps-code.h has their bytes)
%define G_HUD   0x438ab0        ; the game's: what the first place loads with it
%define N_PULSE 0x42003c
%define N_PULSE_X 0x420040
%define N_OVER  0x420044
%define N_FX    0x420048
%define TIMED   (BASE+0xf5)     ; a timed thing's count (0xf82a7)
%define TICK    (BASE+0x1e9)    ; an effect's (0xf0a79)
%define FIRST   (BASE+0xd0)     ; when a cutscene's first run is due
%define OWED    (BASE+0x2ec)    ; and what it has of a sixtieth then
%define GOING   (BASE+0xa3)
%define GOING_1 (BASE+0x4a8)
%define GOING_2 (BASE+0x4b7)
%define PUSH    0x15fa1         ; a third in padding: a push's length, the speed's part
%define MODW    0xeb872         ; a fourth: an effect's picture stepped on
%define DROPT   0xf3791         ; a fifth: a dropped thing's time
%define DROPP   0xf45b2         ; a sixth: its picture stepped on
%define N_DROPS 0x4235cc        ; (the game's: the dropped things' time goes)
%define ESS_W1    0xdd661         ; in padding: essence in the air: the wait before the next piece is let go
%define ESS_W2    0xdff71         ; in padding: a second wait
%define ESS_CNT   0xe3ce1         ; in padding: a piece's two counts
%define ESS_BOB   0xe57e1         ; in padding: what it bobs by
%define ESS_GO    0xe78b1         ; in padding: where it goes, on a whole run
%define ESS_TRAIL 0xe6951         ; in padding: its trail moved on
%define DYING     0xd3e61         ; in padding: a cutscene's run worth twice the blanks through his death
%define MOVIE     0xd5741         ; in padding: and through a movie
%define MOVIE_N   0xd5ab1         ; in padding: which is three blanks at 90, four at 120
%define CUTWAIT 0xf7e01         ; in padding: cut's wait for the blank a run is due at
%define NAP     0xd8f81         ; in padding: its sleep
%define SLEEPEX 0x32b013        ; (the game's SleepEx: here it counts its calls and a blank each)
%define N_SLEEPS 0x42004c
%define N_MOVIE 0xd21de0        ; (the game's: the task a movie holds)
%define N_WAIT1 0x5a212c        ; (the game's two waits,
%define N_WAIT2 0x5a8fe8
%define N_BOB   0x414afc        ; what a piece bobs by
%define N_GO    0xdde70         ; and its routine for where one goes)
%define G_STEP  0x29c9f0        ; the game's: the step of what moves by itself
%define N_STEP  0x42001c
%define G_HITS  0x15fb0         ; the game's: is the character hit, and by what
%define SCRIPT  0x2634d1        ; in padding: what a motion's script has for the time reached, looked at on whole runs
%define G_SCRIPT 0x188e70       ; (the game's)
%define N_SCRIPT 0x420074
%define LINKED  0x265081        ; in padding: how long a motion has stood where it may be left, counted on whole runs
%define DOWN_A  0x265491        ; in padding: three counts down a character has, in sixtieths
%define DOWN_B  0x26a0f1
%define DOWN_C  0x26c931
%define N_DOWN  0x494b32        ; (the game's: the third of them)
%define CAMEASE 0x272271        ; in padding: the camera's eye and aim, a step the speed's part of a sixtieth's
%define EASE    (CODE+0x105)    ; the angles the camera turns after: their ease over the speed, their most times it
%define CTURN   0x438000        ; a character's turn (the game's 0x1996e0, as patched: its call, here
                                ; where the stack is not): taken on whole runs
%define G_CHTURN 0x1996e5
%define G_CHTURNED 0x199737
%define N_CHTURN 0x420078
%define MARK    0x283711        ; in padding: a turn towards a mark, the speed's part of a sixtieth's
%define RECS 0x286c91        ; in padding: the records of what a character touched, moved on whole runs
%define G_RECS 0x1ffa0       ; (the game's)
%define N_RECS 0x42007c
%define GOAL4   0x28f901        ; in padding: what the follow camera is after, its eighth (xmm4) times the speed
%define GOAL1   0x290841        ; its 128th (xmm1) times the speed
%define GOAL0   0x2924a1        ; xmm0 times its eighth and the speed
%define G_K8    0x414a2c        ; the game's 0.125
%define LOOK3   0x2941f1        ; in padding: through his eyes, the look stick's eighth (xmm3) times the speed
%define VIEW0   0x295b21        ; xmm0 times the quarter the width of the view goes by (0x4149c0) and the speed
%define G_K4    0x4149c0        ; the game's 0.25
%define G_K128  0x414aa4        ; the game's 1/128
%define HELD3   0x25ea21        ; in padding: the third of the tasks run on whole runs
%define FXRUN   0x260481        ; in padding: an effect that is a routine of its own goes on, on whole runs
%define G_FXRUN 0x327b10        ; (the game's)
%define N_FXRUN 0x42006c
%define N_EV3   0x420070
%define SHAKE   0x25e571        ; in padding: the camera's shakes, stepped on whole runs
%define G_SHAKE 0x429b0         ; (the game's)
%define N_SHAKE 0x420068
%define TOUCH   0x25a0a1        ; in padding: how long a shape has touched the same thing, counted on whole runs
%define TOUCHED 0x420060        ; (the thing, and the count after it)
%define NEXT    0x258991        ; in padding: the motion a character goes on in, asked on whole runs
%define G_NEXT  0x2b280         ; (the game's)
%define N_NEXT  0x420058
%define DECIDE  0x257a71        ; in padding: what a character that is not his decides, on whole runs
%define G_DECIDE 0x112f0        ; (the game's)
%define N_DECIDE 0x420054
%define STRUCK  (CODE+0x1b1)    ; who hit a character: the read of it
%define TAKEN   0x252841        ; in padding: a hit that waits is kept; or the game's read
%define WAITING 0x252ab1        ; in padding: between whole runs a hit just read waits
%define WAITING2 0x255041       ; in padding: the rest of it
%define OBJECT  0xdb9e9c        ; (the game's: the character's object)
%define G_READ  0x2a750         ; the game's: who hit the character, read and forgotten every run
%define N_READ  0x420050
%define N_HITS  0x420018
%define SPEED   (CODE+12)
%define TURN    (CODE+0x200)
%define TILT    (CODE+0x214)
%define LOOK    (CODE+0x228)
%define G_TURN  0x4152ac        ; the game's: a turn of the camera for the
%define G_TILT  0x41492c        ; stick right over, a tilt, and what is
%define G_LOOK  0x414a5c        ; added to the factor of both in the eyes' view
%define FLY     (CODE+0x23c)
%define G_FLOWN 0x195f75        ; the game's: where it goes on with the way gone
%define F       0x420020        ; a float, to load and to look at
%define INCUT   (CODE+0x290)
%define RSPEED  (CODE+0x294)
%define RFALL   (CODE+0x298)
%define DUE     (CODE+0x2a4)
%define SCENE   0xd21c40        ; the flags of the cutscene's task: 1, one plays
%define G_SPEED 0xdb988c        ; the game's speed
%define VBLANKS 0xd21738        ; its count of vertical blanks
%define PLAY    0xd21c80        ; the flags of the play's task: 0x20, it stands still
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
    mov eax,cr0                 ; SSE, as the game has it
    and eax,~0xc                ; (no EM, no TS)
    or eax,2
    mov cr0,eax
    mov eax,cr4
    or eax,0x600                ; OSFXSR, OSXMMEXCPT
    mov cr4,eax
    mov esi,code
    mov edi,BASE
    mov ecx,code_end-code
    rep movsb
    mov dword [G_PADS],0x000005ff       ; inc dword [N_PADS] / ret
    mov dword [G_PADS+4],0x00c30042
    mov dword [G_ACT],0x000405ff        ; inc dword [N_ACT] / ret
    mov dword [G_ACT+4],0x00c30042
    mov dword [G_CAM],0x001005ff        ; inc dword [N_CAM] / ret
    mov dword [G_CAM+4],0x00c30042
    mov dword [G_REACT],0x001405ff      ; inc dword [N_REACT] / ret
    mov dword [G_REACT+4],0x00c30042
    mov edi,G_SHOT                      ; the game's: the arrow goes on by
    mov esi,shot_stub                   ; 3, 6 and -3 (below)
    mov ecx,shot_stub_end-shot_stub
    rep movsb
    mov dword [G_STEP],0x001c05ff       ; inc dword [N_STEP] / ret
    mov dword [G_STEP+4],0x00c30042
    mov dword [G_ENDED],0x002805ff      ; inc dword [N_ENDED] / ret
    mov dword [G_ENDED+4],0x00c30042
    mov dword [G_HALF],0x3f000000
    mov dword [G_WAITS],0x002c05ff      ; inc dword [N_WAITS] / ret
    mov dword [G_WAITS+4],0x00c30042
    mov dword [G_HIST],0x003005ff       ; inc dword [N_HIST] / ret
    mov dword [G_HIST+4],0x00c30042
    mov dword [G_HELD],0x003405ff       ; inc dword [N_HELD] / ret
    mov dword [G_HELD+4],0x00c30042
    mov dword [G_MODES],0x003805ff      ; inc dword [N_MODES] / ret
    mov dword [G_MODES+4],0x00c30042
    mov dword [PULSE],0x438ab0a1        ; mov eax,[G_HUD] / add ecx,[WHOLE] / ret
    mov dword [PULSE+4],0x040d0300
    mov dword [PULSE+8],0xc300010c
    mov dword [PULSE_X],0x0503018b      ; mov eax,[ecx] / add eax,[WHOLE] /
    mov dword [PULSE_X+4],0x00010c04    ; mov [ecx],eax / ret
    mov dword [PULSE_X+8],0x00c30189
    mov dword [G_HUD],0x1234
    mov dword [PUSH],0x0d590ff3         ; mulss xmm1,[SPEED] / movd edx,xmm1 / ret
    mov dword [PUSH+4],0x00010c0c
    mov dword [PUSH+8],0xca7e0f66
    mov byte [PUSH+12],0xc3
    mov dword [MODW],0x80fdf799         ; cdq / idiv ebp / cmp byte [WHOLE],1 /
    mov dword [MODW+4],0x010c043d       ; adc edx,0 / ret
    mov dword [MODW+8],0xd2830100
    mov word [MODW+12],0xc300
                                        ; cmp [N_DROPS],edi / je +6 / cmp [WHOLE],edi / ret
    mov dword [DROPT+0],0x35cc3d39
    mov dword [DROPT+4],0x06740042
    mov dword [DROPT+8],0x0c043d39
    mov byte [DROPT+12],0x01
    mov byte [DROPT+13],0x00
    mov byte [DROPT+14],0xc3
                                        ; and ecx,3 / cmp dword [WHOLE],1 / adc ecx,0 / ret
    mov dword [DROPP+0],0x8303e183
    mov dword [DROPP+4],0x010c043d
    mov dword [DROPP+8],0xd1830100
    mov byte [DROPP+12],0x00
    mov byte [DROPP+13],0xc3
                                        ; essence in the air: the wait before the next piece is let go
    mov dword [ESS_W1+0],0x04052b66
    mov dword [ESS_W1+4],0x6600010c
    mov dword [ESS_W1+8],0x5a212ca3
    mov byte [ESS_W1+12],0x00
    mov byte [ESS_W1+13],0xc3
                                        ; a second wait
    mov dword [ESS_W2+0],0x0c04a150
    mov dword [ESS_W2+4],0x29660001
    mov dword [ESS_W2+8],0x5a8fe805
    mov byte [ESS_W2+12],0x00
    mov byte [ESS_W2+13],0x58
    mov byte [ESS_W2+14],0xc3
                                        ; a piece's two counts
    mov dword [ESS_CNT+0],0x0c04158b
    mov dword [ESS_CNT+4],0xd0010001
    mov dword [ESS_CNT+8],0xc3785603
                                        ; what it bobs by
    mov dword [ESS_BOB+0],0x4afc0dd8
    mov dword [ESS_BOB+4],0x0dda0041
    mov dword [ESS_BOB+8],0x00010c04
    mov byte [ESS_BOB+12],0xc3
                                        ; where it goes, on a whole run
    mov dword [ESS_GO+0],0x0c043d80
    mov dword [ESS_GO+4],0x0f000001
    mov dword [ESS_GO+8],0xff65b285
    mov byte [ESS_GO+12],0xff
    mov byte [ESS_GO+13],0xc3
                                        ; its trail moved on
    mov dword [ESS_TRAIL+0],0x182474f7
    mov dword [ESS_TRAIL+4],0x0c043d83
    mov dword [ESS_TRAIL+8],0x83010001
    mov byte [ESS_TRAIL+12],0xd2
    mov byte [ESS_TRAIL+13],0x00
    mov byte [ESS_TRAIL+14],0xc3
                                        ; a cutscene's run worth twice the blanks through his death
    mov dword [DYING+0],0x405305f6
    mov dword [DYING+4],0x75800042
    mov dword [DYING+8],0xc3e1d102
                                        ; and through a movie
    mov dword [MOVIE+0],0x1de005f6
    mov dword [MOVIE+4],0x742000d2
    mov dword [MOVIE+8],0x0362e905
    mov byte [MOVIE+12],0x00
    mov byte [MOVIE+13],0x00
    mov byte [MOVIE+14],0xc3
                                        ; which is three blanks at 90, four at 120
    mov dword [MOVIE_N+0],0x0c080d8b
    mov dword [MOVIE_N+4],0xe9c10001
    mov byte [MOVIE_N+8],0x05
    mov byte [MOVIE_N+9],0x41
    mov byte [MOVIE_N+10],0xc3
                                        ; the wait and its sleep
    mov dword [CUTWAIT+0],0x0ea4152b
    mov dword [CUTWAIT+4],0x05790001
    mov dword [CUTWAIT+8],0xfe1173e8
    mov byte [CUTWAIT+12],0xff
    mov byte [CUTWAIT+13],0xc3
    mov dword [NAP+0],0x6a006a51
    mov dword [NAP+4],0x2088e801
    mov dword [NAP+8],0x83590025
    mov byte [NAP+12],0xca
    mov byte [NAP+13],0xff
    mov byte [NAP+14],0xc3
    mov dword [TAKEN+0],0x0606a8d0      ; shr byte [eax+0x606],1 / jnc G_READ / ret
    mov dword [TAKEN+4],0x830f0000
    mov dword [TAKEN+8],G_READ-(TAKEN+12)
    mov byte [TAKEN+12],0xc3
    mov byte [WAITING+0],0xa1           ; mov eax,[OBJECT] / add eax,0x600 / jmp WAITING2
    mov dword [WAITING+1],OBJECT
    mov dword [WAITING+5],0x00060005
    mov word [WAITING+9],0xe900
    mov dword [WAITING+11],WAITING2-(WAITING+15)
    mov dword [WAITING2+0],0x0f023880   ; cmp byte [eax],2 / setae [eax+6] / or eax,-1 / ret
    mov dword [WAITING2+4],0x83064093
    mov word [WAITING2+8],0xffc8
    mov byte [WAITING2+10],0xc3
    mov word [DECIDE+0],0x3d80          ; cmp byte [WHOLE],0 / jne G_DECIDE / ret
    mov dword [DECIDE+2],WHOLE
    mov byte [DECIDE+6],0
    mov word [DECIDE+7],0x850f
    mov dword [DECIDE+9],G_DECIDE-(DECIDE+13)
    mov byte [DECIDE+13],0xc3
    mov word [NEXT+0],0x3d80            ; cmp byte [WHOLE],0 / jne G_NEXT / ret
    mov dword [NEXT+2],WHOLE
    mov byte [NEXT+6],0
    mov word [NEXT+7],0x850f
    mov dword [NEXT+9],G_NEXT-(NEXT+13)
    mov byte [NEXT+13],0xc3
    mov dword [TOUCH+0],0x80fc4689      ; mov [esi-4],eax / cmp byte [WHOLE],0 / je +2 / inc dword [esi] / ret
    mov byte [TOUCH+4],0x3d
    mov dword [TOUCH+5],WHOLE
    mov byte [TOUCH+9],0
    mov dword [TOUCH+10],0x06ff0274
    mov byte [TOUCH+14],0xc3
    mov word [SHAKE+0],0x3d80           ; cmp byte [WHOLE],0 / jne G_SHAKE / ret
    mov dword [SHAKE+2],WHOLE
    mov byte [SHAKE+6],0
    mov word [SHAKE+7],0x850f
    mov dword [SHAKE+9],G_SHAKE-(SHAKE+13)
    mov byte [SHAKE+13],0xc3
    mov word [G_SHAKE],0x05ff           ; inc dword [N_SHAKE] / ret
    mov dword [G_SHAKE+2],N_SHAKE
    mov byte [G_SHAKE+6],0xc3
    mov dword [HELD3+0],0x2972503d      ; cmp eax,0x297250 / je +3 / cmp eax,eax / ret / test esp,esp / ret
    mov dword [HELD3+4],0x39037400
    mov dword [HELD3+8],0xe485c3c0
    mov byte [HELD3+12],0xc3
    mov word [FXRUN+0],0x3d80           ; cmp byte [WHOLE],0 / jne G_FXRUN / ret
    mov dword [FXRUN+2],WHOLE
    mov byte [FXRUN+6],0
    mov word [FXRUN+7],0x850f
    mov dword [FXRUN+9],G_FXRUN-(FXRUN+13)
    mov byte [FXRUN+13],0xc3
    mov word [G_FXRUN],0x05ff           ; inc dword [N_FXRUN] / mov eax,2 / ret
    mov dword [G_FXRUN+2],N_FXRUN
    mov dword [G_FXRUN+6],0x000002b8
    mov word [G_FXRUN+10],0xc300
    mov word [SCRIPT+0],0x3d80          ; cmp byte [WHOLE],0 / jne G_SCRIPT / ret
    mov dword [SCRIPT+2],WHOLE
    mov byte [SCRIPT+6],0
    mov word [SCRIPT+7],0x850f
    mov dword [SCRIPT+9],G_SCRIPT-(SCRIPT+13)
    mov byte [SCRIPT+13],0xc3
    mov word [G_SCRIPT],0x05ff          ; inc dword [N_SCRIPT] / ret
    mov dword [G_SCRIPT+2],N_SCRIPT
    mov byte [G_SCRIPT+6],0xc3
    ; mov eax,[WHOLE] / add [esi+0x1e6],ax / ret
    mov dword [LINKED+0],0x010c04a1
    mov dword [LINKED+4],0x86016600
    mov dword [LINKED+8],0x000001e6
    mov byte [LINKED+12],0xc3
    ; mov al,[WHOLE] / neg al / and al,[esi+0x654] / ret
    mov dword [DOWN_A+0],0x010c04a0
    mov dword [DOWN_A+4],0x22d8f600
    mov dword [DOWN_A+8],0x00065486
    mov byte [DOWN_A+12],0x00
    mov byte [DOWN_A+13],0xc3
    ; mov eax,[WHOLE] / sub [esi+0x182],ax / ret
    mov dword [DOWN_B+0],0x010c04a1
    mov dword [DOWN_B+4],0x86296600
    mov dword [DOWN_B+8],0x00000182
    mov byte [DOWN_B+12],0xc3
    ; mov eax,[WHOLE] / sub [N_DOWN],ax / ret
    mov dword [DOWN_C+0],0x010c04a1
    mov dword [DOWN_C+4],0x05296600
    mov dword [DOWN_C+8],0x00494b32
    mov byte [DOWN_C+12],0xc3
    ; (CAMEASE: its bytes as the patch puts them)
    mov dword [0x272271],0x05590ff3
    mov dword [0x272275],0x00010c0c
    mov dword [0x272279],0x01580ff3
    mov byte [0x27227d],0xc3
    ; (the turn, whole runs: its bytes as the patch puts them)
    mov dword [0x274b91],0x840ff685
    mov dword [0x274b95],0xfff24b9e
    mov dword [0x274b99],0x007b43e9
    mov byte [0x274b9d],0x00
    ; (and its other half: its bytes as the patch puts them)
    mov dword [0x27c6e1],0x0c043d80
    mov dword [0x27c6e5],0x0f000001
    mov dword [0x27c6e9],0xf1cff785
    mov byte [0x27c6ed],0xff
    mov byte [0x27c6ee],0x59
    mov byte [0x27c6ef],0xc3
    ; (MARK: its bytes as the patch puts them)
    mov dword [0x283711],0x445e0ff3
    mov dword [0x283715],0x0ff32424
    mov dword [0x283719],0x0c0c0559
    mov byte [0x28371d],0x01
    mov byte [0x28371e],0x00
    mov byte [0x28371f],0xc3
    mov byte [CTURN],0xe8                ; call 0x274b91 (the site as patched)
    mov dword [CTURN+1],0x274b91-(CTURN+5)
    mov word [G_CHTURN],0x05ff           ; inc dword [N_CHTURN] / pop ecx / ret
    mov dword [G_CHTURN+2],N_CHTURN
    mov word [G_CHTURN+6],0xc359
    mov word [G_CHTURNED],0xc359         ; pop ecx / ret
    mov word [RECS+0],0x3d80          ; cmp byte [WHOLE],0 / jne G_RECS / ret
    mov dword [RECS+2],WHOLE
    mov byte [RECS+6],0
    mov word [RECS+7],0x850f
    mov dword [RECS+9],G_RECS-(RECS+13)
    mov byte [RECS+13],0xc3
    mov word [G_RECS],0x05ff          ; inc dword [N_RECS] / ret
    mov dword [G_RECS+2],N_RECS
    mov byte [G_RECS+6],0xc3
    ; (GOAL4: its bytes as the patch puts them)
    mov dword [0x28f901],0x25100ff3
    mov dword [0x28f905],0x00414a2c
    mov dword [0x28f909],0x000693e9
    mov byte [0x28f90d],0x00
    ; (GOAL4, and on: its bytes as the patch puts them)
    mov dword [0x28ffa1],0x25590ff3
    mov dword [0x28ffa5],0x00010c0c
    mov byte [0x28ffa9],0xc3
    ; (GOAL1: its bytes as the patch puts them)
    mov dword [0x290841],0x0d100ff3
    mov dword [0x290845],0x00414aa4
    mov dword [0x290849],0x001333e9
    mov byte [0x29084d],0x00
    ; (GOAL1, and on: its bytes as the patch puts them)
    mov dword [0x291b81],0x0d590ff3
    mov dword [0x291b85],0x00010c0c
    mov byte [0x291b89],0xc3
    ; (GOAL0: its bytes as the patch puts them)
    mov dword [0x2924a1],0x05590ff3
    mov dword [0x2924a5],0x00414a2c
    mov dword [0x2924a9],0x001153e9
    mov byte [0x2924ad],0x00
    ; (GOAL0, and on: its bytes as the patch puts them)
    mov dword [0x293601],0x05590ff3
    mov dword [0x293605],0x00010c0c
    mov byte [0x293609],0xc3
    ; (LOOK3: its bytes as the patch puts them)
    mov dword [0x2941f1],0x1d100ff3
    mov dword [0x2941f5],0x00414a2c
    mov dword [0x2941f9],0x0012c3e9
    mov byte [0x2941fd],0x00
    ; (LOOK3, and on: its bytes as the patch puts them)
    mov dword [0x2954c1],0x1d590ff3
    mov dword [0x2954c5],0x00010c0c
    mov byte [0x2954c9],0xc3
    ; (VIEW0: its bytes as the patch puts them)
    mov dword [0x295b21],0x05590ff3
    mov dword [0x295b25],0x004149c0
    mov dword [0x295b29],0x002323e9
    mov byte [0x295b2d],0x00
    ; (VIEW0, and on: its bytes as the patch puts them)
    mov dword [0x297e51],0x05590ff3
    mov dword [0x297e55],0x00010c0c
    mov byte [0x297e59],0xc3
    mov dword [G_K4],0x3e800000
    mov dword [G_K8],0x3e000000
    mov dword [G_K128],0x3c000000
    mov word [G_NEXT],0x05ff            ; inc dword [N_NEXT] / ret
    mov dword [G_NEXT+2],N_NEXT
    mov byte [G_NEXT+6],0xc3
    mov word [G_DECIDE],0x05ff          ; inc dword [N_DECIDE] / ret
    mov dword [G_DECIDE+2],N_DECIDE
    mov byte [G_DECIDE+6],0xc3
    mov word [G_READ],0x05ff            ; inc dword [N_READ] / ret
    mov dword [G_READ+2],N_READ
    mov byte [G_READ+6],0xc3
    mov dword [OBJECT],OBJ
    mov word [SLEEPEX],0x05ff           ; inc dword [N_SLEEPS] / inc dword [VBLANKS] / ret 8
    mov dword [SLEEPEX+2],N_SLEEPS
    mov word [SLEEPEX+6],0x05ff
    mov dword [SLEEPEX+8],VBLANKS
    mov byte [SLEEPEX+12],0xc2
    mov word [SLEEPEX+13],8
    mov dword [N_GO],0x001234b8         ; (mov eax,0x1234 / ret)
    mov word [N_GO+4],0xc300
    mov dword [N_BOB],0x40000000        ; (2.0)
    mov dword [G_HITS],0x001805ff       ; inc dword [N_HITS] / mov ax,5 / ret
    mov dword [G_HITS+4],0xb8660042
    mov dword [G_HITS+8],0x00c30005
    mov byte [G_FLOWN],0x68             ; the same past the way one that
    mov dword [G_FLOWN+1],rate.flown    ; flies goes
    mov byte [G_FLOWN+5],0xc3
    mov byte [0x2319d6],0x68            ; the same where it goes on past a
    mov dword [0x2319d7],rate.unasked   ; prompt it did not look at
    mov byte [0x2319db],0xc3

    mov ebx,120
    mov edx,180
    call rate                   ; 1, then 2..10 inside
    mov ebp,11
    mov ebx,90
    mov edx,240
    call rate                   ; 11..19
    mov ebp,20                  ; a hit read between whole runs waits for
    mov dword [N_READ],0        ; the next: the game reads who hit a
    mov byte [OBJ+0x600],0      ; character every run and forgets it by the
    mov byte [OBJ+0x606],0      ; next, and what it does about one is done
    mov dword [N_HITS],0        ; on whole runs. Between: read,
    mov byte [WHOLE],0
    mov ecx,STRUCK
    call ecx
    check dword [N_READ],1
    mov byte [OBJ+0x600],2      ; and a hit was found: not hit yet, and it
    mov ecx,HITS                ; waits
    call ecx
    cmp ax,0xffff
    jne fail
    check dword [N_HITS],0
    cmp byte [OBJ+0x606],1
    jne fail
    inc ebp                     ; 21: the whole run after: not read over,
    mov byte [WHOLE],1          ; and asked about
    mov ecx,STRUCK
    call ecx
    check dword [N_READ],1
    cmp byte [OBJ+0x600],2
    jne fail
    cmp byte [OBJ+0x606],0
    jne fail
    mov ecx,HITS
    call ecx
    cmp ax,5
    jne fail
    check dword [N_HITS],1
    inc ebp                     ; 22: a whole run after a whole run (at 90):
    mov ecx,STRUCK              ; read again, the hit was decided on
    call ecx
    check dword [N_READ],2
    inc ebp                     ; 23: between, and nothing hit it, or one
    mov byte [WHOLE],0          ; holds it (1): nothing waits
    mov byte [OBJ+0x600],1
    mov ecx,STRUCK
    call ecx
    check dword [N_READ],3
    mov ecx,HITS
    call ecx
    cmp ax,0xffff
    jne fail
    cmp byte [OBJ+0x606],0
    jne fail
    mov byte [OBJ+0x600],0
    mov byte [WHOLE],1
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
    ; the camera by the right stick: 3 times the game's 8 and 4, and 1 with
    ; the game's 2 added, are 24, 12 and 3 a sixtieth; a run is the speed
    ; of that (half at 120, two thirds at 90)
    mov dword [G_TURN],0x41000000
    mov dword [G_TILT],0x40800000
    mov dword [G_LOOK],0x40000000
    mov dword [SPEED],0x3f000000
    cmp ebx,120
    je .speed
    mov dword [SPEED],0x3f2aaaab
.speed:
    mov dword [F],0x40400000
    movss xmm4,[F]
    movss xmm5,[F]
    mov dword [F],0x3f800000
    movss xmm0,[F]
    cmp ebx,ebx                 ; the flags are the caller's (ZF)
    mov eax,TURN
    call eax
    jne fail
    mov eax,TILT
    call eax
    jne fail
    mov eax,LOOK
    call eax
    jne fail
    movss [F],xmm4
    mov eax,0x41400000          ; 12
    cmp ebx,120
    je .turn
    mov eax,0x41800000          ; 16
.turn:
    check [F],eax
    movss [F],xmm5
    sub eax,0x00800000          ; 6, 8: half of it
    check [F],eax
    movss [F],xmm0
    sub eax,0x01000000          ; 1.5, 2: a quarter of that
    check [F],eax
    ; an arrow: from where it was (three floats the caller has at
    ; esp+0x10, as the game does) the speed's part of what its motion
    ; moves it by a sixtieth
    mov dword [0xdb5e30],ARROW
    mov dword [ARROW+0x8c0],0x41200000  ; at 10, 20, 30
    mov dword [ARROW+0x8c4],0x41a00000
    mov dword [ARROW+0x8c8],0x41f00000
    mov dword [ARROW+0x277c],0x00020002 ; (its script in the same part as before)
    sub esp,0x1c
    mov dword [esp+0x10],0x41200000
    mov dword [esp+0x14],0x41a00000
    mov dword [esp+0x18],0x41f00000
    mov eax,SHOT
    call eax
    add esp,0x1c
    mov eax,0x41380000          ; 11.5, 23, 28.5
    mov ecx,0x41b80000
    mov esi,0x41e40000
    cmp ebx,120
    je .shot
    mov eax,0x41400000          ; 12, 24, 28
    mov ecx,0x41c00000
    mov esi,0x41e00000
.shot:
    cmp [ARROW+0x8c0],eax
    jne fail
    cmp [ARROW+0x8c4],ecx
    jne fail
    cmp [ARROW+0x8c8],esi
    jne fail
    ; but all of it in the run its script goes on to its next part: that
    ; is where it is put to start from (a fireball, up from the hand)
    mov dword [ARROW+0x8c0],0x41200000
    mov dword [ARROW+0x8c4],0x41a00000
    mov dword [ARROW+0x8c8],0x41f00000
    mov dword [ARROW+0x277c],0x000c0002
    sub esp,0x1c
    mov dword [esp+0x10],0x41200000
    mov dword [esp+0x14],0x41a00000
    mov dword [esp+0x18],0x41f00000
    mov eax,SHOT
    call eax
    add esp,0x1c
    cmp dword [ARROW+0x8c0],0x41500000
    jne fail
    cmp dword [ARROW+0x8c4],0x41d00000
    jne fail
    cmp dword [ARROW+0x8c8],0x41d80000
    jne fail
    ; one that flies: the way it goes in a run (at esp+0x10, as the game
    ; has it) is the speed's part of 3, 3 and 6
    sub esp,0x1c
    mov dword [esp+0x10],0x40400000
    mov dword [esp+0x14],0x40400000
    mov dword [esp+0x18],0x40c00000
    mov eax,FLY
    jmp eax
.flown:
    mov eax,0x3fc00000          ; 1.5
    mov ecx,0x40400000          ; 3
    cmp ebx,120
    je .way
    mov eax,0x40000000          ; 2
    mov ecx,0x40800000          ; 4
.way:
    cmp [esp+0x10],eax
    jne fail
    cmp [esp+0x14],eax
    jne fail
    cmp [esp+0x18],ecx
    jne fail
    add esp,0x1c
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
    ; a piece of the screen's text: a run further into its fade on a run
    ; that completes a sixtieth, where it was between two
    mov dword [esi+0x24],7
    mov eax,TEXT
    call eax
    cmp eax,7
    jne fail
    cmp dword [esi+0x24],8
    jne fail
    mov byte [WHOLE],0
    mov eax,TEXT
    call eax
    cmp eax,8
    jne fail
    cmp dword [esi+0x24],8
    jne fail
    ; a prompt: looked at (asked for or not, as the game goes on to jump
    ; by) on a run that completes a sixtieth, passed by between two
    push ebx
    xor ebx,ebx
    mov byte [WHOLE],1
    mov dword [ASKED],1
    mov eax,PROMPT
    call eax
    je fail
    mov dword [ASKED],0
    mov eax,PROMPT
    call eax
    jne fail
    mov byte [WHOLE],0
    mov dword [ASKED],1
    mov eax,PROMPT
    call eax                    ; comes back through 0x2319d6
    jmp fail
.unasked:
    cmp dword [ASKED],1         ; and it is not forgotten
    jne fail
    mov byte [WHOLE],1
    pop ebx
    mov byte [PLAY],1
    mov dword [ACC],0
    mov dword [WHOLE],1
    ; a cutscene: every run a whole sixtieth at the game's own speed, the
    ; pads read, and due the blanks later that a sixtieth is worth (three
    ; runs: 6 at 120, 2 + 1 + 2 at 90)
    mov dword [OVER],-1
    mov byte [SCENE],1
    xor edi,edi                 ; and the same with no play at all (a game
.as_cut:                        ; over, the title) and with the play
    mov dword [VBLANKS],100     ; standing still (a menu, a map, a message)
    mov dword [N_PADS],0
    mov byte [WHOLE],0
    mov dword [ACC],45          ; its first run: nothing owed of a sixtieth,
    mov eax,OWED                ; and due as many blanks after the last run
    call eax                    ; (one ago) as it is worth
    test eax,eax
    jnz fail
    mov ecx,2
    mov eax,FIRST
    call eax
    cmp edx,101
    jne fail
    cmp dword [ACC],45
    jne fail
    mov byte [INCUT],1
    mov eax,OWED
    call eax
    cmp eax,45
    jne fail
    mov byte [INCUT],0          ; three runs of it. The blanks are counted by
    mov dword [N_SLEEPS],0      ; the game's interrupt while the thread is
    mov ecx,3                   ; asleep (SleepEx, which lets the game's other
.scene:                         ; threads run: its loader starved and the game
    mov eax,PADS                ; stopped after a movie when the wait turned
    call eax                    ; on the spot). Here SleepEx counts a blank a
    dec ecx                     ; call, so a wait that does not sleep never
    jnz .scene                  ; ends and the test with it
    cmp dword [N_PADS],3
    jne fail
    cmp byte [WHOLE],1
    jne fail
    cmp dword [SPEED],0x3f800000
    jne fail
    cmp dword [G_SPEED],0x3f800000
    jne fail
    cmp byte [RUNS],60
    jne fail
    cmp dword [CODE+16],0x3bc49ba6      ; a fall's 0.006
    jne fail
    cmp byte [INCUT],1
    jne fail
    push edx
    mov eax,107                 ; due 101, 103, 105 and next 107, slept 1, 2
    mov edx,5                   ; and 2 blanks (at 90: 101, 103, 104, 106 and
    xor ecx,ecx                 ; 1, 2, 1, half a blank owed)
    cmp ebx,120
    je .due
    mov eax,106
    mov edx,4
    mov ecx,30
.due:
    cmp edi,3                   ; (through his death twice the blanks, the
    jne .once                   ; game showing a frame of it every other:
    mov eax,115                 ; 103, 107, 111 and 3, 4, 4; at 90 103, 107,
    mov edx,11                  ; 109 and 3, 4, 2)
    cmp ebx,120
    je .once
    mov eax,113
    mov edx,9
.once:
    cmp [DUE],eax
    jne fail
    cmp [ACC],ecx
    jne fail
    cmp [N_SLEEPS],edx
    jne fail
    add edx,100
    cmp [VBLANKS],edx
    jne fail
    pop edx
    ; and after it the rate's speed, runs a second and fall again
    mov dword [OVER],-1
    mov byte [SCENE],0
    mov byte [PLAY],1
    mov dword [RSPEED],0x3f000000
    mov dword [RFALL],0x11111111
    mov dword [RFALL+4],0x22222222
    mov dword [RFALL+8],0x33333333
    mov eax,PADS
    call eax
    cmp byte [INCUT],0
    jne fail
    cmp dword [SPEED],0x3f000000
    jne fail
    cmp dword [G_SPEED],0x3f000000
    jne fail
    cmp [RUNS],bl
    jne fail
    cmp dword [CODE+16],0x11111111
    jne fail
    cmp dword [CODE+24],0x33333333
    jne fail
    mov dword [ACC],0
    inc edi
    cmp edi,1
    jne .still
    mov byte [PLAY],0           ; no play
    jmp .as_cut
.still:
    cmp edi,2
    jne .played
    mov byte [PLAY],0x21        ; the play standing still
    jmp .as_cut
.played:
    cmp edi,3
    jne .lived
    mov dword [OVER],0          ; his death, the play going on
    jmp .as_cut
.lived:
    xor edi,edi
    mov dword [WHOLE],1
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
    mov dword [N_REACT],0
    mov dword [N_HITS],0
    mov dword [N_DECIDE],0
    mov dword [N_NEXT],0
    mov dword [N_RECS],0
    mov dword [N_CHTURN],0
    mov word [OBJ+0x1e6],0
    mov word [OBJ+0x182],1000
    mov word [N_DOWN],1000
    mov byte [OBJ+0x654],7
    mov dword [N_SCRIPT],0
    mov dword [N_FXRUN],0
    mov dword [N_EV3],0
    mov dword [N_SHAKE],0
    mov dword [TOUCHED],0
    mov dword [TOUCHED+4],0
    mov dword [N_STEP],0
    mov dword [N_SIXTY],0
    mov dword [N_ENDED],0
    mov dword [N_WAITS],0
    mov dword [N_HIST],0
    mov dword [N_HELD],0
    mov dword [N_MODES],0
    mov dword [N_PULSE],0
    mov dword [N_PULSE_X],0
    mov dword [N_OVER],0
    mov dword [FADED],0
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
    mov ecx,REACT
    call ecx
    push esi                    ; a shape still touches the same thing
    mov esi,TOUCHED+4
    mov eax,0x7e57
    mov ecx,TOUCH
    call ecx
    pop esi
    check dword [TOUCHED],0x7e57
    mov eax,0x5a4e              ; the camera's shakes (eax is the camera,
    mov ecx,SHAKE               ; and the game's own to keep)
    call ecx
    check eax,0x5a4e
    mov eax,0x5ba540            ; an effect that is a routine of its own:
    mov ecx,FXRUN               ; between whole runs it does not go on, and
    call ecx                    ; is not taken for one that ended (2)
    cmp byte [WHOLE],0
    jne .fxran
    cmp eax,2
    je fail
.fxran:
    mov ecx,NEXT                ; the motion it goes on in
    call ecx
    mov ecx,RECS
    call ecx
    push esi
    xor esi,esi                 ; a turn of none: never taken
    mov ecx,CTURN
    call ecx
    mov esi,5                   ; a turn: on whole runs
    mov ecx,CTURN
    call ecx
    pop esi
    push esi
    mov esi,OBJ
    mov ecx,LINKED              ; how long it has stood where it may be left
    call ecx
    mov ecx,DOWN_A              ; the byte: read on whole runs, as none
    call ecx                    ; between
    cmp byte [WHOLE],0
    jne .down_whole
    test al,al
    jnz fail
    jmp .down_read
.down_whole:
    cmp al,7
    jne fail
.down_read:
    mov ecx,DOWN_B
    call ecx
    mov ecx,DOWN_C              ; (not at its end: not zero)
    call ecx
    jz fail
    pop esi
    mov ecx,SCRIPT              ; what its script has for the time reached
    call ecx
    mov ecx,DECIDE              ; what one that is not his decides
    call ecx
    mov ecx,HITS                ; hit? asked on whole runs, and not hit
    call ecx                    ; (0xffff) between
    cmp byte [WHOLE],0
    jne .hit
    cmp ax,0xffff
    jne fail
    jmp .asked
.hit:
    cmp ax,5
    jne fail
.asked:
    mov eax,[N_OVER]            ; (the count kept aside: his death itself
    mov [OVER],eax              ; is run as a cutscene, see above)
    mov ecx,SIXTY               ; his death: what is done at its sixtieth
    call ecx                    ; frame is done once, the frames counted
    jnz .early                  ; on whole runs, and the screen's fade
    inc dword [N_SIXTY]         ; goes on by the speed's part of a step
.early:
    mov eax,[OVER]
    xor esi,esi
    mov ecx,COUNT
    call ecx
    mov eax,[OVER]
    mov [N_OVER],eax
    mov dword [OVER],-1
    mov dword [F],0x3e800000    ; 0.25 and 0.25: the step of a frame
    movss xmm0,[F]
    movss xmm1,[F]
    mov ecx,FADE
    call ecx
    movss [FADED],xmm0
    mov esi,SLOT
    mov dword [esi],1
    mov dword [esi+0xc],0x2df590    ; the game's events: on whole runs
    mov ecx,TASK
    call ecx
    jnz .not
    inc dword [N_EV]
.not:
    mov dword [esi+0xc],0x297250    ; what a level has happen: on whole runs
    mov ecx,TASK
    call ecx
    jnz .not3
    inc dword [N_EV3]
.not3:
    mov dword [esi+0xc],0x2cb080    ; the task of what a level has that
    mov ecx,TASK                    ; moves by itself: every run (it sets
    call ecx                        ; up how the room is drawn); its step
    jnz fail                        ; alone is held
    mov ecx,OBJECTS
    call ecx
    mov ecx,ENDED               ; a motion over: on whole runs
    call ecx
    mov ecx,WAITS               ; the frames it counts: whole runs
    call ecx
    mov ecx,INPUTS              ; what is kept of the pads: whole runs
    call ecx
    mov ecx,MODES
    call ecx
    sub esp,0x40                ; one that flies to a place: its fastest
    mov dword [esp+0x20],0x40000000     ; (2.0) the speed's part, what it
    mov dword [esp+0x24],0x40800000     ; gains a run (4.0) its square's,
    mov dword [esp+0x14],0x41000000     ; and what it slows by the part of
    push 0                      ; the fastest again
    push 0
    mov eax,1
    mov ecx,GOING
    call ecx
    jz fail
    cmp dword [esp+0x20],0x3f800000
    jne fail
    cmp dword [esp+0x24],0x3f800000
    jne fail
    mov ecx,GOING_1
    call ecx
    movss [F],xmm1
    cmp dword [F],0x3f000000
    jne fail
    mov ecx,GOING_2
    call ecx
    fstp dword [F]
    cmp dword [F],0x40800000
    jne fail
    add esp,0x40
    push dword [WHOLE]          ; how long an effect has been going, and a
    push esi                    ; timed thing: a sixtieth more on a run that
    push ebx                    ; completes one, none between two
    push edx
    mov esi,N_FX-0x15c
    mov word [N_FX],5
    mov dword [WHOLE],1
    mov eax,0x77
    mov ecx,TICK
    call ecx
    cmp eax,0x77
    jne fail
    cmp word [N_FX],6
    jne fail
    mov eax,5
    xor ebx,ebx
    mov ecx,3
    mov edx,TIMED
    call edx
    jle fail                    ; (the game's own compare still made)
    cmp ax,6
    jne fail
    mov dword [WHOLE],0
    mov ecx,TICK
    call ecx
    cmp word [N_FX],6
    jne fail
    mov eax,5
    mov ecx,3
    mov edx,TIMED
    call edx
    jle fail
    cmp ax,5
    jne fail
    push ebp                    ; an effect's picture is stepped on when its
    mov ebp,8                   ; time comes to one of every so many: on
    mov dword [WHOLE],1         ; the run that brought it there, not on one
    mov eax,24                  ; between two that finds it there still
    mov ecx,MODW
    call ecx
    jnz fail
    cmp eax,3
    jne fail
    mov eax,25
    mov ecx,MODW
    call ecx
    jz fail
    mov dword [WHOLE],0
    mov eax,24
    mov ecx,MODW
    call ecx
    jz fail
    push edi                    ; a thing dropped: its time goes on (the
    xor edi,edi                 ; game's own word for it set) on a whole run,
    mov dword [N_DROPS],1       ; and its picture is stepped on every fourth
    mov dword [WHOLE],1         ; of it on the run that brought it there
    mov eax,DROPT
    call eax
    jz fail
    mov ecx,8
    mov eax,DROPP
    call eax
    jnz fail
    mov ecx,7
    mov eax,DROPP
    call eax
    jz fail
    cmp ecx,3
    jne fail
    mov dword [N_DROPS],0
    mov eax,DROPT
    call eax
    jnz fail
    mov dword [N_DROPS],1
    mov dword [WHOLE],0
    mov eax,DROPT
    call eax
    jnz fail
    mov ecx,8
    mov eax,DROPP
    call eax
    jz fail
    mov byte [N_MOVIE],0x20     ; a movie (its task held): a frame of it every
    mov ecx,1                   ; other blank of the game's sixty, which is 2,
    mov eax,MOVIE               ; 3 and 4 of the rate's
    call eax
    mov eax,[RATE]
    shr eax,5
    inc eax
    cmp ecx,eax
    jne fail
    mov byte [N_MOVIE],1
    mov ecx,1
    mov eax,MOVIE
    call eax
    cmp ecx,1
    jne fail
    mov ebx,1                   ; the essence in the air: its waits, a piece's
.ess:   mov [WHOLE],ebx             ; counts, bob, trail and way are a sixtieth's
    mov word [N_WAIT1],9        ; on a whole run (ebx 1) and none between two
    mov eax,5
    mov ecx,ESS_W1
    call ecx
    mov ecx,5
    sub ecx,ebx
    cmp ax,cx
    jne fail
    cmp [N_WAIT1],cx
    jne fail
    mov word [N_WAIT2],5
    mov eax,0x77
    mov edx,ESS_W2
    call edx
    cmp eax,0x77
    jne fail
    cmp [N_WAIT2],cx
    jne fail
    push esi
    mov esi,N_FX-0x78
    mov dword [N_FX],10
    mov eax,7
    mov ecx,ESS_CNT
    call ecx
    pop esi
    sub eax,ebx
    cmp eax,7
    jne fail
    sub edx,ebx
    cmp edx,10
    jne fail
    fld1
    mov ecx,ESS_BOB
    call ecx
    fistp dword [N_FX]
    mov eax,ebx
    add eax,eax
    cmp [N_FX],eax
    jne fail
    xor eax,eax
    mov ecx,ESS_GO
    call ecx
    imul ecx,ebx,0x1234
    cmp eax,ecx
    jne fail
    sub esp,0x18
    mov dword [esp+0x14],5
    mov eax,10
    xor edx,edx
    mov ecx,ESS_TRAIL
    call ecx
    lea esp,[esp+0x18]
    setz al
    cmp al,bl
    jne fail
    sub esp,0x18
    mov dword [esp+0x14],5
    mov eax,11
    xor edx,edx
    mov ecx,ESS_TRAIL
    call ecx
    lea esp,[esp+0x18]
    jz fail
    dec ebx
    jz .ess
    pop edi
    pop ebp
    pop edx
    pop ebx
    pop esi
    pop dword [WHOLE]
    mov dword [F],0x40000000    ; a push of 2.0 out of what a character
    movss xmm1,[F]              ; is in: 1.0 a run at the speed here
    push edx
    mov eax,PUSH
    call eax
    mov eax,edx
    pop edx
    cmp eax,0x3f800000
    jne fail
    mov ecx,[N_PULSE]           ; what pulses in the HUD goes on in whole
    mov eax,PULSE               ; runs, in both places
    call eax
    cmp eax,0x1234
    jne fail
    mov [N_PULSE],ecx
    mov ecx,N_PULSE_X
    mov eax,PULSE_X
    call eax
    cmp eax,[N_PULSE_X]
    jne fail
    mov ecx,FASTEST             ; the longest step of a fall: the
    call ecx                    ; speed's part of 0.5 (the speed is a
    fstp dword [F]              ; half here)
    cmp dword [F],0x3e800000
    jne fail
    mov ecx,FASTEST_X
    call ecx
    movss [F],xmm0
    cmp dword [F],0x3e800000
    jne fail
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
    ; where a character was: noted every run, whatever its state (one on a
    ; laid-out path, 0xff, was once noted on whole runs only: it then went
    ; a shorter way)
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
    mov dword [edx+0x8c0],0x1000
    mov ecx,PLACE
    call ecx
    cmp dword [esi+0xc40],0x1000
    jne fail
    ; the camera's eye and aim: a step the speed's part of a sixtieth's
    ; (cur 1, step 3: 1 + 3 * speed); the angles it turns after: the ease
    ; over the speed, the most (291) times it, the flags of the ease against
    ; none; a turn towards a mark: the angle left over the time left, times
    ; the speed
    push ebx
    push ecx
    push edx
    sub esp,0x30
    mov dword [esp+0x28],0x3f800000
    lea ecx,[esp+0x28]
    mov eax,0x40400000
    movd xmm0,eax
    mov eax,CAMEASE
    call eax
    mov eax,0x40400000
    movd xmm1,eax
    mulss xmm1,[SPEED]
    addss xmm1,[esp+0x28]
    ucomiss xmm0,xmm1
    jne fail
    jp fail
    mov eax,0x41000000          ; ease 8, most 291
    movd xmm0,eax
    mov edx,291
    mov eax,EASE
    call eax
    jz fail                     ; (not none)
    mov eax,0x41000000
    movd xmm1,eax
    divss xmm1,[SPEED]
    ucomiss xmm0,xmm1
    jne fail
    jp fail
    mov eax,291
    cvtsi2ss xmm1,eax
    mulss xmm1,[SPEED]
    cvttss2si eax,xmm1
    cmp edx,eax
    jne fail
    mov dword [esp+0x20],0x41000000     ; 8 sixtieths left, 4 to turn
    mov eax,0x40800000
    movd xmm0,eax
    mov eax,MARK
    call eax
    mov eax,0x3f000000
    movd xmm1,eax
    mulss xmm1,[SPEED]
    ucomiss xmm0,xmm1
    jne fail
    jp fail
    ; what the follow camera is after: its eases (an eighth, a 128th, an
    ; eighth multiplied in) times the speed
    mov eax,GOAL4
    call eax
    mov eax,0x3e000000
    movd xmm1,eax
    mulss xmm1,[SPEED]
    ucomiss xmm4,xmm1
    jne fail
    jp fail
    mov eax,GOAL1
    call eax
    mov eax,0x3c000000
    movd xmm2,eax
    mulss xmm2,[SPEED]
    ucomiss xmm1,xmm2
    jne fail
    jp fail
    mov eax,0x40400000          ; 3
    movd xmm0,eax
    mov eax,GOAL0
    call eax
    mov eax,0x3ec00000          ; 3 / 8
    movd xmm1,eax
    mulss xmm1,[SPEED]
    ucomiss xmm0,xmm1
    jne fail
    jp fail
    ; through his eyes: the look stick's eighth and the width of the view's
    ; quarter, times the speed
    mov eax,LOOK3
    call eax
    mov eax,0x3e000000
    movd xmm1,eax
    mulss xmm1,[SPEED]
    ucomiss xmm3,xmm1
    jne fail
    jp fail
    mov eax,0x40000000          ; 2
    movd xmm0,eax
    mov eax,VIEW0
    call eax
    mov eax,0x3f000000          ; 2 / 4
    movd xmm1,eax
    mulss xmm1,[SPEED]
    ucomiss xmm0,xmm1
    jne fail
    jp fail
    add esp,0x30
    pop edx
    pop ecx
    pop ebx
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
    check dword [N_REACT],360   ; every run
    check [N_HITS],edx
    check [N_DECIDE],edx
    check [N_NEXT],edx
    check [N_RECS],edx
    check [N_CHTURN],edx
    movzx eax,word [OBJ+0x1e6]  ; up by the sixtieths
    check eax,edx
    movzx eax,word [OBJ+0x182]  ; and both down by them
    add eax,edx
    check eax,1000
    movzx eax,word [N_DOWN]
    add eax,edx
    check eax,1000
    check [N_SCRIPT],edx
    check [N_FXRUN],edx
    check [N_EV3],edx
    check [N_SHAKE],edx
    check [TOUCHED+4],edx
    check [N_STEP],edx
    check [N_OVER],edx
    check dword [N_SIXTY],1
    check [N_ENDED],edx
    check [N_WAITS],edx
    check [N_HIST],edx
    check [N_HELD],edx
    check [N_MODES],edx
    check [N_PULSE],edx
    check [N_PULSE_X],edx
    check dword [FADED],0x42b40000  ; 360 half steps at the speed here, a half
    inc ebp                     ; 10, 19
    check dword [ACC],0         ; 360 runs are a whole number of sixtieths
    ret

shot_stub:                              ; to 13, 26, 27
    mov dword [ARROW+0x8c0],0x41500000
    mov dword [ARROW+0x8c4],0x41d00000
    mov dword [ARROW+0x8c8],0x41d80000
    ret
shot_stub_end:
code:
    incbin "ngb-fps-code.bin"
code_end:
    rep_test_handlers
times 0x100000-($-$$) db 0xff
