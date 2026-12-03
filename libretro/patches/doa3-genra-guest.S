.section .text
.code32
.global genra_read,genra_advance
genra_read:
 pushfl
 pushl %ecx
 pushl %edx
 movl 0x86cd50,%eax
 testl %eax,%eax
 jns read_done
 andl $0x7fffffff,%eax
 xorl %edx,%edx
 movl $6,%ecx
 divl %ecx
read_done:
 popl %edx
 popl %ecx
 popfl
 ret
genra_advance:
 pushfl
 pushal
 movl 0x86cd50,%eax
 movl %eax,%ebx
 testl %eax,%eax
 js owned
 xorl %edx,%edx
 movl $21453432,%ecx
 divl %ecx
 imull $6,%edx,%eax
 jmp ready
owned:
 andl $0x7fffffff,%eax
ready:
 movl $6,%edx
 movb 0x2fd55c,%cl
 cmpb $90,%cl
 jne not90
 movl $4,%edx
 jmp add
not90:
 cmpb $120,%cl
 jne add
 movl $3,%edx
add:
 addl %edx,%eax
 cmpl $128720592,%eax
 jb store
 subl $128720592,%eax
store:
 orl $0x80000000,%eax
 movl %eax,0x86cd50
 btl $0,32(%esp)
 incl %ebx
 pushfl
 popl %edx
 movl %edx,32(%esp)
 popal
 popfl
 ret
