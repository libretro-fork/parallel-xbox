/* SPDX-License-Identifier: GPL-2.0-or-later */
/* GNU as --32. Loaded at84011800, after the upper-MM image at84011000.
 * Entered by CALL5 replacing MOV EAX,03FF0067 at8001E90E. The BIOS's
 * 840..87F PSE mappings remain in force here; lower native MM is initialized.
 * No kernel data/PFN/PDE bytes are written by the host. */
.intel_syntax noprefix
.text
.global doa3_kernel_boot_guest
doa3_kernel_boot_guest:
    pushfd
    cli
    pushad
    cld

    /* Build all new PT contents while the original PSE alias is still live.
     * Do NOT replace its PDE before this executing code page has a valid PTE. */
    xor eax,eax
    mov edi,0x84000000
    mov ecx,0x4000
    rep stosd
    mov edi,0x84000000
    mov eax,0x04000463
    mov ecx,18
1:
    stosd
    add eax,0x1000
    loop 1b

    /* Private region metadata, never the ordinary kernel's free lists. */
    xor eax,eax
    mov edi,0x84010000
    mov ecx,0x400
    rep stosd

    /* Replace only the16 upper PSEs. The original loop subsequently installs
     * all32 ordinary mappings and performs its original whole-TLB flush. */
    mov edi,0xc0300840
    mov eax,0x04000067
    mov edx,0x84000000
    mov ecx,16
2:
    stosd
    invlpg [edx]
    add eax,0x1000
    add edx,0x400000
    loop 2b

    mov eax,0x84011600
    call eax

    /* Code is immutable after guest initialization. Metadata remains RW. */
    and dword ptr [0x84000044],0xfffffffd
    mov eax,0x84011000
    invlpg [eax]
    popad
    popfd
    mov eax,0x03ff0067
    ret
