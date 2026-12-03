.text
.code32
.global contact_entry
contact_entry:
 pushfl
 pushal
 movl 36(%esp),%eax
 cmpl $0x93307,%eax
 jne original
 cmpb $0,0x47e795
 jne original
 cmpb $0,0x4b838a
 je cinematic_ok
 cmpb $0,0x4b8432
 je original
cinematic_ok:
 cmpb $1,0x48e613
 jne original
 cmpb $1,0x480b70
 jne original
 movl 0x4a0474,%eax
 cmpl $1,%eax
 jne original
 movl 0x4bcf80,%eax
 cmpl $0,%eax
 jne original
 cmpb $0,0x48e60e
 jne original
 cmpb $0,0x48e60c
 jne original
 cmpb $3,0x47e727
 je original
 movzbl 0x2fd55c,%eax
 cmpl $120,%eax
 je rate120
 cmpl $90,%eax
 jne original
 movl 0x2fd558,%eax
 cmpl $0x3f2aaaab,%eax
 jne original
 jmp pair
rate120:
 movl 0x2fd558,%eax
 cmpl $0x3f000000,%eax
 jne original
pair:
 movzbl 0x484c7b,%eax
 movzbl 0x484ce3,%edx
 cmpl $6,%eax
 jne swap
 cmpl $11,%edx
 jne original
 jmp units
swap:
 cmpl $11,%eax
 jne original
 cmpl $6,%edx
 jne original
units:
 xorl %ecx,%ecx
 xorl %edi,%edi
 movl $0x4bb8cc,%esi
check_actor:
 cmpw $0,0x4bb820(,%ecx,2)
 jne original
 cmpw $0,0x4bc2f0(,%ecx,2)
 jne original
 movl 12(%esi),%eax
 cmpl $0,%eax
 jne original
 movl 0x484c58(%edi),%eax
 cmpl $0x3f800000,%eax
 jne original
 movl 0x4badf8(,%ecx,4),%eax
 cmpl $0x3f800000,%eax
 jne original
 movl 4(%esi),%eax
 cmpl $0x3f800000,%eax
 jne original
 movl (%esi),%eax
 cmpl $0x3f000000,%eax
 jb original
 cmpl $0x45800000,%eax
 ja original
 incl %ecx
 addl $0x68,%edi
 addl $0x34,%esi
 cmpl $2,%ecx
 jne check_actor
 movl 0x4bb8cc,%eax
 call crossing
 movl %eax,%ebx
 movl 0x4bb900,%eax
 call crossing
 cmpl %eax,%ebx
 jne original
 testl %eax,%eax
 jne original
 movb $0,0x4bb7f8
 movb $0,0x4bb7f9
 movb $0,0x4bb7fa
 xorl %eax,%eax
 movl %eax,0x4bb858
 movl %eax,0x4bb85c
 movl %eax,0x4ba880
 movl %eax,0x4ba884
 movb $0,0x85bd5c
 movb $0,0x85bd5d
 movb $0,0x484c88
 movb $0,0x484cf0
 popal
 popfl
 jmp 0xa40e0
original:
 popal
 popfl
 jmp 0x8d180

crossing:
 movl %eax,%edx
 shrl $23,%edx
 subl $126,%edx
 andl $0x7fffff,%eax
 testl %edx,%edx
 jne crossing_normal
 orl $0x800000,%eax
crossing_normal:
 movl %edx,%ecx
 shll %cl,%eax
 andl $0xffffff,%eax
 movl 0x2fd558,%edx
 andl $0x7fffff,%edx
 orl $0x800000,%edx
 cmpl %edx,%eax
 setb %al
 movzbl %al,%eax
 ret
