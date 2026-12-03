.text
.code32
.global debris_entry
/* ECX1 executes the original complete native recurrence, ECX0 holds it. */
debris_phase:
 xorl %eax,%eax
 xorl %edx,%edx
 movl $1,%ecx
 movb 0x47e795,%bl
 cmpb $0,%bl
 je debris_guard_continue_1
 ret
debris_guard_continue_1:
 movb 0x480b70,%bl
 cmpb $1,%bl
 je debris_guard_continue_2
 ret
debris_guard_continue_2:
 movl 0x4a0474,%ebx
 cmpl $1,%ebx
 je debris_guard_continue_3
 ret
debris_guard_continue_3:
 movb 0x47e727,%bl
 cmpb $1,%bl
 jbe debris_guard_continue_4
 ret
debris_guard_continue_4:
 movl 0x8688f8,%ebx
 cmpl $0,%ebx
 je debris_guard_continue_6
 ret
debris_guard_continue_6:
 movb 0x48e613,%bl
 cmpb $1,%bl
 je debris_guard_continue_7
 ret
debris_guard_continue_7:
 movl 0x892c74,%ebx
 cmpl $0x47eb90,%ebx
 je debris_bank0
 cmpl $0x47f590,%ebx
 je debris_bank_guard_101
 ret
debris_bank_guard_101:
 movl $2,%ebx
 jmp debris_bank_marker
debris_bank0:
 xorl %ebx,%ebx
debris_bank_marker:
 addl $0x36aff8,%ebx
 movw (%ebx),%bx
 cmpw $0x35,%bx
 je debris_bank_guard_102
 ret
debris_bank_guard_102:
 movl 0x1c3390,%ebx
 cmpl $0x1c0800,%ebx
 je debris_guard_continue_10
 ret
debris_guard_continue_10:
 movl 0x2fd55c,%ebx
 cmpl $120,%ebx
 je debris_phase_120
 movl 0x2fd55c,%ebx
 cmpl $90,%ebx
 je debris_guard_continue_11
 ret
debris_guard_continue_11:
 movl 0x2fd558,%ebx
 cmpl $0x3f2aaaab,%ebx
 je debris_guard_continue_12
 ret
debris_guard_continue_12:
 movl 0x1c3360,%eax
 xorl %edx,%edx
 movl $3,%ebx
 divl %ebx
 testl %edx,%edx
 jz debris_guard_continue_13
 ret
debris_guard_continue_13:
 xorl %ecx,%ecx
 ret
 debris_phase_120:
 movl 0x2fd558,%ebx
 cmpl $0x3f000000,%ebx
 je debris_guard_continue_14
 ret
debris_guard_continue_14:
 movb 0x1c3360,%bl
 testb $1,%bl
 jnz debris_guard_continue_15
 ret
debris_guard_continue_15:
 xorl %ecx,%ecx
 debris_phase_ret:
 ret
debris_entry:
 pushfl
 pushal
 call debris_phase
 testl %ecx,%ecx
 jz debris_skip
 popal
 popfl
 movl $0xe10,%esi
 ret
debris_skip:
 popal
 popfl
 leal 4(%esp),%esp
 jmp 0x111e55
