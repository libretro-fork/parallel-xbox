; SPDX-License-Identifier: GPL-2.0-or-later
; Patch Manager > Skip Redundant Render State (hw/xbox/xbe-runtime.c,
; patches/d3d8/xemu-d3d8-state.h).
;
; The ROM makes what the core looks for: an XBE header at 0x10000 with a
; section named "D3D", and in the section the four function heads the
; XDK's Direct3D 8 library has for SetMaterial and SetTransform (its two
; generations of them), each with a device of its own. It waits a few
; frames, jumps to the header's entry point as the kernel does, and then
; calls the functions with values that are new and with values the device
; already has.
;
; With the option off or on: what the device holds after each call, the
; dirty bits after each call with a new value, the projection's own work
; at every call for it, and the registers a function must keep.
; R+0 "D8OK" when all of that held, R+4 the case that did not (EBP).
; R+0x30: one bit for each call with the value the device already had
; that set its dirty bit all the same - all ten with the option off,
; none with it on.
bits 32
org 0xfff00000
%include "rep-common.inc"

%define XBE     0x10000
%define SECT    0x20000         ; the "D3D" section
%define ENTRY   0x30000
%define DEVA    0x41000         ; the device of the first generation
%define GDEVA   0x40000         ; the pointer to it
%define TBLA    0x40100         ; a transform's dirty bits
%define PROJA   0x40200         ; times the projection's own work ran
%define DEVB    0x51000
%define GDEVB   0x50000
%define TBLB    0x50100
%define PROJB   0x50200
%define FLAGSB  0x50300         ; the second generation's dirty bits
%define MASK    (R + 0x30)

start:
    rep_test_init
    mov eax,cr0
    and eax,~0x0c
    mov cr0,eax
    fninit
    mov esp,0x00090000
    ; zeroed devices and tables; a transform's dirty bit is 0x100 << state
    mov edi,GDEVA
    xor eax,eax
    mov ecx,(0x60000-GDEVA)/4
    rep stosd
    mov dword [GDEVA],DEVA
    mov dword [GDEVB],DEVB
    xor ecx,ecx
.bits:
    mov eax,0x100
    shl eax,cl
    mov [TBLA+ecx*4],eax
    mov [TBLB+ecx*4],eax
    inc ecx
    cmp ecx,16
    jb .bits
    ; the image: header, section, entry
    mov esi,header
    mov edi,XBE
    mov ecx,header_end-header
    rep movsb
    mov esi,d3d_code
    mov edi,SECT
    mov ecx,d3d_code_end-d3d_code
    rep movsb
    mov esi,entry
    mov edi,ENTRY
    mov ecx,entry_end-entry
    rep movsb
    ; a few frames, for the core to see the header
    mov ecx,40000000
.frames:
    dec ecx
    jnz .frames
    mov eax,ENTRY
    jmp eax
.halt:
    cli
    hlt
    jmp .halt

loaded:
    ; the first generation, then the second
    mov dword [R+0x34],SECT+(mat_a-d3d_code)
    mov dword [R+0x38],SECT+(xform_a-d3d_code)
    mov dword [R+0x3c],DEVA+0xb18           ; where the material is
    mov dword [R+0x40],DEVA+0x880           ; ... and transform 0
    mov dword [R+0x44],DEVA+8               ; ... and the dirty bits
    mov dword [R+0x48],PROJA
    call generation
    mov dword [R+0x34],SECT+(mat_b-d3d_code)
    mov dword [R+0x38],SECT+(xform_b-d3d_code)
    mov dword [R+0x3c],DEVB+0xab0
    mov dword [R+0x40],DEVB+0x810
    mov dword [R+0x44],FLAGSB
    mov dword [R+0x48],PROJB
    call generation
    mov dword [R],0x4b4f3844    ; D8OK
    jmp start.halt

; one call: ESI the value, EDI where the device keeps it, ECX its dwords,
; EAX the dirty bits a new value sets; DL nonzero for a value the device
; has already (its dirty bit, if set, goes into MASK instead of failing).
; The transform's state is at [R+0x4c], -1 for the material.
one:
    pushad
    mov ebx,[R+0x44]
    mov dword [ebx],0x80000000  ; a bit of something else's, to be kept
    mov ebx,0x11111111
    mov ebp,0x22222222
    push esi
    push edi
    cmp dword [R+0x4c],-1
    je .material
    push esi
    push dword [R+0x4c]
    mov esi,0x33333333
    mov edi,0x44444444
    call [R+0x38]
    jmp .called
.material:
    push esi
    mov esi,0x33333333
    mov edi,0x44444444
    call [R+0x34]
.called:
    cmp ebx,0x11111111
    jne .bad
    cmp ebp,0x22222222
    jne .bad
    cmp esi,0x33333333
    jne .bad
    cmp edi,0x44444444
    jne .bad
    pop edi
    pop esi
    lea eax,[esp+32]
    cmp eax,[esp+12]            ; (PUSHAD's ESP: nothing left on the stack)
    jne .bad2
    mov ecx,[esp+24]
    repe cmpsd
    jne .bad2
    mov ebx,[R+0x44]
    mov eax,[ebx]
    xor eax,0x80000000
    mov edx,[esp+20]
    test dl,dl
    jnz .same
    cmp eax,[esp+28]
    jne .bad2
    popad
    ret
.same:
    shl dword [MASK],1
    test eax,eax
    jz .clean
    cmp eax,[esp+28]            ; set at all: the bits a new value sets
    jne .bad2
    or dword [MASK],1
.clean:
    popad
    ret
.bad:
    add esp,8
.bad2:
    popad
    jmp fail

generation:
    ; 1: a material, the same again, one that differs in its last dword,
    ; one that differs in its first, and that one again
    mov dword [R+0x4c],-1
    mov edi,[R+0x3c]
    mov ecx,17
    mov eax,0x20
    cmp dword [R+0x44],FLAGSB
    jne .bit
    mov eax,0x1000
.bit:
    mov esi,m1
    xor edx,edx
    call one
    mov dl,1
    call one
    mov esi,m2
    xor edx,edx
    call one
    mov esi,m3
    call one
    mov dl,1
    call one
    inc ebp
    ; 2: the world transform (state 6) the same way, a dword in its
    ; middle changed
    mov dword [R+0x4c],6
    mov edi,[R+0x40]
    add edi,6*64
    mov ecx,16
    mov eax,0x100 << 6
    mov esi,t1
    xor edx,edx
    call one
    mov dl,1
    call one
    mov esi,t2
    xor edx,edx
    call one
    mov dl,1
    call one
    inc ebp
    ; 3: the projection (state 1) does its own work at every call, new
    ; value or not
    mov dword [R+0x4c],1
    mov edi,[R+0x40]
    add edi,64
    mov eax,0x100 << 1
    mov esi,t1
    xor edx,edx
    call one
    mov dl,1
    call one
    mov esi,t2
    xor edx,edx
    call one
    mov ebx,[R+0x48]
    check dword [ebx],3
    inc ebp
    ; 4: state 0, and its neighbours are untouched
    mov dword [R+0x4c],0
    mov edi,[R+0x40]
    mov eax,0x100
    mov esi,t2
    xor edx,edx
    call one
    mov ebx,[R+0x40]
    check dword [ebx+64],0x3f800000+7       ; t2's first, state 1's
    check dword [ebx+2*64],0
    inc ebp
    ret

    align 4
m1: dd 0x11,0x12,0x13,0x14,0x15,0x16,0x17,0x18,0x19,0x1a,0x1b,0x1c,0x1d,0x1e,0x1f,0x20,0x21
m2: dd 0x11,0x12,0x13,0x14,0x15,0x16,0x17,0x18,0x19,0x1a,0x1b,0x1c,0x1d,0x1e,0x1f,0x20,0x99
m3: dd 0x77,0x12,0x13,0x14,0x15,0x16,0x17,0x18,0x19,0x1a,0x1b,0x1c,0x1d,0x1e,0x1f,0x20,0x99
t1: dd 0x3f800000,2,3,4,5,6,7,8,9,10,0x3f800000,12,13,14,15,16
t2: dd 0x3f800000+7,2,3,4,5,6,7,0x88,9,10,0x3f800000,12,13,14,15,16

; --- what is copied into RAM ---

header:
    dd 0x48454258               ; "XBEH"
    times 0x100 db 0
    dd XBE                      ; 0x104: base
    dd 0x1000                   ; 0x108: size of headers
    dd 0x100000                 ; 0x10c: size of image
    dd 0, 0, 0                  ; 0x110
    dd 1                        ; 0x11c: sections
    dd XBE+0x180                ; 0x120: their headers
    dd 0
    dd ENTRY                    ; 0x128: entry point, as the kernel leaves it
    times 0x180-($-header) db 0
    dd 0                        ; the section: flags
    dd SECT                     ; virtual address
    dd d3d_code_end-d3d_code      ; virtual size
    dd 0x1000                   ; raw address
    dd d3d_code_end-d3d_code      ; raw size
    dd XBE+0x1c0                ; name
    times 0x1c0-($-header) db 0
    db "D3D",0
header_end:

entry:
    mov eax,loaded
    jmp eax
entry_end:

; The heads, byte for byte as the library has them (the second form of
; each has the device's dirty bits in a global), and after a transform's
; head a stand-in for the projection's own work.
d3d_code:
    times 16 db 0xcc
mat_a:
    db 0xa1
    dd GDEVA
    db 0x56,0x8b,0x74,0x24,0x08,0x57,0x8d,0xb8
    dd 0xb18
    db 0xb9,0x11,0,0,0,0xf3,0xa5,0x8b,0x48,0x08,0x83,0xc9,0x20,0x5f
    db 0x89,0x48,0x08,0x5e,0xc2,0x04,0x00
    times 10 db 0x90
xform_a:
    db 0x8b,0x44,0x24,0x04,0x8b,0x54,0x24,0x08,0x53,0x8b,0x1d
    dd GDEVA
    db 0x56,0x57,0x8d,0x78,0x22,0xc1,0xe7,0x06,0x03,0xfb
    db 0xb9,0x10,0,0,0,0x8b,0xf2,0xf3,0xa5,0x8b,0x0c,0x85
    dd TBLA
    db 0x8b,0x73,0x08,0x0b,0xf1,0x83,0xf8,0x01,0x89,0x73,0x08,0x0f,0x85
    dd .end-$-4
    db 0xd9,0x42,0x28,0xbe,0x00,0x00,0x80,0x3f  ; fld [edx+0x28]; mov esi,1.0
    fstp st0
    cmp dword [edx+0x28],esi    ; (t1 and t2 have 1.0 there)
    jne .end
    inc dword [PROJA]
.end:
    db 0x5f,0x5e,0x5b,0xc2,0x08,0x00
    times 6 db 0x90
mat_b:
    db 0x56,0x8b,0x74,0x24,0x08,0x57,0x8b,0x3d
    dd GDEVB
    db 0x81,0xc7
    dd 0xab0
    db 0xb9,0x11,0,0,0,0xf3,0xa5,0x8b,0x0d
    dd FLAGSB
    db 0x81,0xc9
    dd 0x1000
    db 0x5f,0x89,0x0d
    dd FLAGSB
    db 0x5e,0xc2,0x04,0x00
xform_b:
    db 0x8b,0x44,0x24,0x04,0x8b,0x54,0x24,0x08,0x53,0x8b,0x1d
    dd GDEVB
    db 0x56,0x8b,0xc8,0xc1,0xe1,0x06,0x57,0x8d,0xbc,0x19
    dd 0x810
    db 0xb9,0x10,0,0,0,0x8b,0xf2,0xf3,0xa5,0x8b,0x35
    dd FLAGSB
    db 0x8b,0x0c,0x85
    dd TBLB
    db 0x0b,0xf1,0x83,0xf8,0x01,0x89,0x35
    dd FLAGSB
    db 0x0f,0x85
    dd .end-$-4
    db 0xd9,0x42,0x28,0xbe,0x00,0x00,0x80,0x3f
    fstp st0
    cmp dword [edx+0x28],esi
    jne .end
    inc dword [PROJB]
.end:
    db 0x5f,0x5e,0x5b,0xc2,0x08,0x00
d3d_code_end:

    rep_test_handlers
times 0x100000-($-$$) db 0xff
