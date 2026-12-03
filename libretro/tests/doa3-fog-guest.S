.text
.code32
.global fog_entry,fog_contact
/* ECX1 executes the original complete native recurrence, ECX0 holds it. */
fog_phase:
 xorl %eax,%eax
 xorl %edx,%edx
 movl $1,%ecx
 movb 0x47e795,%bl
 cmpb $0,%bl
 je fog_guard_continue_1
 ret
fog_guard_continue_1:
 movb 0x480b70,%bl
 cmpb $1,%bl
 je fog_guard_continue_2
 ret
fog_guard_continue_2:
 movl 0x4a0474,%ebx
 cmpl $1,%ebx
 je fog_guard_continue_3
 ret
fog_guard_continue_3:
 movb 0x47e727,%bl
 cmpb $1,%bl
 jbe fog_guard_continue_4
 ret
fog_guard_continue_4:
 movb 0x479cd0,%bl
 testb %bl,%bl
 jnz fog_guard_continue_5
 ret
fog_guard_continue_5:
 movl 0x8688f8,%ebx
 cmpl $0,%ebx
 je fog_guard_continue_6
 ret
fog_guard_continue_6:
 movb 0x48e613,%bl
 cmpb $1,%bl
 je fog_guard_continue_7
 ret
fog_guard_continue_7:
 movl 0x892c74,%ebx
 cmpl $0x47eb90,%ebx
 je fog_bank0
 cmpl $0x47f590,%ebx
 je fog_bank_guard_101
 ret
fog_bank_guard_101:
 movl $2,%ebx
 jmp fog_bank_marker
fog_bank0:
 xorl %ebx,%ebx
fog_bank_marker:
 addl $0x36aff8,%ebx
 movw (%ebx),%bx
 cmpw $0x35,%bx
 je fog_bank_guard_102
 ret
fog_bank_guard_102:
 movl 0x1c3390,%ebx
 cmpl $0x1c0800,%ebx
 je fog_guard_continue_10
 ret
fog_guard_continue_10:
 movl 0x2fd55c,%ebx
 cmpl $120,%ebx
 je fog_phase_120
 movl 0x2fd55c,%ebx
 cmpl $90,%ebx
 je fog_guard_continue_11
 ret
fog_guard_continue_11:
 movl 0x2fd558,%ebx
 cmpl $0x3f2aaaab,%ebx
 je fog_guard_continue_12
 ret
fog_guard_continue_12:
 movl 0x1c3360,%eax
 xorl %edx,%edx
 movl $3,%ebx
 divl %ebx
 testl %edx,%edx
 jz fog_guard_continue_13
 ret
fog_guard_continue_13:
 xorl %ecx,%ecx
 ret
 fog_phase_120:
 movl 0x2fd558,%ebx
 cmpl $0x3f000000,%ebx
 je fog_guard_continue_14
 ret
fog_guard_continue_14:
 movb 0x1c3360,%bl
 testb $1,%bl
 jnz fog_guard_continue_15
 ret
fog_guard_continue_15:
 xorl %ecx,%ecx
 fog_phase_ret:
 ret
fog_entry:
 pushfl
 pushal
 call fog_phase
 testl %ecx,%ecx
 jz fog_skip
 popal
 popfl
 movl $0x8a5898,%esi
 ret
fog_skip:
 popal
 popfl
 leal 4(%esp),%esp
 jmp 0x1153d3
fog_contact:
 pushfl
 pushal
 call fog_phase
 testl %ecx,%ecx
 jz fog_contact_skip
 popal
 popfl
 movl $0x8a58b0,%esi
 ret
fog_contact_skip:
 popal
 popfl
 leal 4(%esp),%esp
 jmp 0x11574a
