.text
.code32
.global bubble_entry,bubble_run,bubble_skip
/* Shared phase is immutable and independent of the debris break mode. */
bubble_entry:
 pushfl
 pushal
 call 0xc8e59
 movl $bubble_run,%eax
 movl $bubble_skip,%edx
 testl %ecx,%ecx
 cmovzl %edx,%eax
 movl %eax,36(%esp)
 popal
 popfl
 ret
bubble_run:
 movl $0x890be0,%edi
 jmp 0x114f1d
bubble_skip:
 jmp 0x114fc9
