/* SPDX-License-Identifier: GPL-2.0-or-later */
.text
.code32
.global type5_gate
type5_gate:
 pushfl
 pushal
 jle skip
 cmpb $1,0x48e613
 jne update
 cmpb $90,0x2fd55c
 je rate90
 cmpb $120,0x2fd55c
 jne update
 testl $1,0x1c3360
 jnz skip
 jmp update
rate90:
 movl 0x1c3360,%eax
 xorl %edx,%edx
 movl $3,%ecx
 divl %ecx
 testl %edx,%edx
 jz skip
update:
 popal
 popfl
 ret
skip:
 movl $0x42cdf,36(%esp)
 popal
 popfl
 ret
