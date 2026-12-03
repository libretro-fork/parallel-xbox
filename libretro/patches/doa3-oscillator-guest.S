/* SPDX-License-Identifier: GPL-2.0-or-later */
.text
.code32
.global oscillator_gate
oscillator_gate:
 pushfl
 pushal
 cmpb $1,0x480b70
 jne native
 cmpl $2,0x4a0474
 jne native
 cmpb $1,0x48e613
 jne native
 movzbl 0x48e611,%eax
 cmpl $1,%eax
 ja native
 cmpb $0x49,0x484d74(%eax)
 jne native
 movl $4,%ecx
 cmpb $90,0x2fd55c
 je rate90
 cmpb $120,0x2fd55c
 jne native
 cmpl $0x3f000000,0x2fd558
 jne native
 movl $3,%ecx
 jmp clock
rate90:
 cmpl $0x3f2aaaab,0x2fd558
 jne native
clock:
 movl 0x86cd50,%eax
 testl %eax,%eax
 jns legacy
 andl $0x7fffffff,%eax
 cmpl $128720592,%eax
 jae native
 xorl %edx,%edx
 movl $6,%ebx
 divl %ebx
 jmp phase
legacy:
 /* Existing installed producer seeds an unmarked native word as raw*6,
  * so its fraction is exactly zero, including the real zero reset. */
 xorl %edx,%edx
phase:
 addl %ecx,%edx
 cmpl $6,%edx
 jb held
native:
 popal
 popfl
 cmpl %ebx,0x86cf6c
 ret
held:
 popal
 popfl
 movl $0xebbb1,(%esp)
 ret
