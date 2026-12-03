.section .text
.global tank_store,tank_tick
.code32
tank_store:
 pushfl
 pushl %eax
 imulw $6,%ax,%ax
 orw $0x8000,%ax
 movw %ax,0x890bc4
 popl %eax
 popfl
 ret
tank_tick:
 pushfl
 pushl %eax
 movw 0x890bc4,%ax
 testw $0x8000,%ax
 jnz owned
 popl %eax
 popfl
 decw 0x890bc4
 ret
owned:
 popl %eax
 pushal
 movzwl 0x890bc4,%eax
 andl $0x7fff,%eax
 movl $6,%edx
 cmpb $90,0x2fd55c
 jne not90
 movl $4,%edx
 jmp subtract
not90:
 cmpb $120,0x2fd55c
 jne subtract
 movl $3,%edx
subtract:
 subl %edx,%eax
 jbe expired
 orl $0x8000,%eax
 jmp finish
expired:
 xorl %eax,%eax
finish:
 movw %ax,0x890bc4
 btl $0,32(%esp)
 incw %ax
 decw %ax
 pushfl
 popl %edx
 movl %edx,32(%esp)
 popal
 popfl
 ret
