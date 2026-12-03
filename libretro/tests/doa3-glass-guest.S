.text
.code32
.global glass_entry,glass_fade
/* ECX1 executes the original complete native recurrence, ECX0 holds it. */
glass_phase:
 xorl %eax,%eax
 xorl %edx,%edx
 movl $1,%ecx
 movb 0x47e795,%bl
 cmpb $0,%bl
 je glass_bank_guard_101
 ret
glass_bank_guard_101:
 movb 0x480b70,%bl
 cmpb $1,%bl
 je glass_bank_guard_102
 ret
glass_bank_guard_102:
 movl 0x4a0474,%ebx
 cmpl $1,%ebx
 je glass_bank_guard_103
 ret
glass_bank_guard_103:
 movb 0x47e727,%bl
 cmpb $1,%bl
 jbe glass_bank_guard_104
 ret
glass_bank_guard_104:
 movl 0x8688f8,%ebx
 cmpl $0,%ebx
 je glass_bank_guard_105
 ret
glass_bank_guard_105:
 movb 0x48e613,%bl
 cmpb $1,%bl
 je glass_bank_guard_106
 ret
glass_bank_guard_106:
 movl 0x892c74,%ebx
 cmpl $0x47eb90,%ebx
 je glass_bank0
 cmpl $0x47f590,%ebx
 je glass_bank_guard_107
 ret
glass_bank_guard_107:
 movl $2,%ebx
 jmp glass_bank_marker
glass_bank0:
 xorl %ebx,%ebx
glass_bank_marker:
 addl $0x36aff8,%ebx
 movw (%ebx),%bx
 cmpw $0x35,%bx
 je glass_bank_guard_108
 ret
glass_bank_guard_108:
 movl 0x1c3390,%ebx
 cmpl $0x1c0800,%ebx
 je glass_bank_guard_109
 ret
glass_bank_guard_109:
 movl 0x2fd55c,%ebx
 cmpl $120,%ebx
 je glass_phase_120
 movl 0x2fd55c,%ebx
 cmpl $90,%ebx
 je glass_bank_guard_110
 ret
glass_bank_guard_110:
 movl 0x2fd558,%ebx
 cmpl $0x3f2aaaab,%ebx
 je glass_bank_guard_111
 ret
glass_bank_guard_111:
 movl 0x1c3360,%eax
 xorl %edx,%edx
 movl $3,%ebx
 divl %ebx
 testl %edx,%edx
 jz glass_bank_guard_112
 ret
glass_bank_guard_112:
 xorl %ecx,%ecx
 ret
 glass_phase_120:
 movl 0x2fd558,%ebx
 cmpl $0x3f000000,%ebx
 je glass_bank_guard_113
 ret
glass_bank_guard_113:
 testb $1,0x1c3360
 jnz glass_bank_guard_114
 ret
glass_bank_guard_114:
 xorl %ecx,%ecx
 glass_phase_ret:
 ret
glass_entry:
 pushfl
 pushal
 call glass_phase
 testl %ecx,%ecx
 jz glass_skip
 popal
 popfl
 flds 0x207780
 ret
 glass_skip:
 popal
 popfl
 flds 0x207780
 leal 4(%esp),%esp
 jmp 0x110bdb

glass_fade:
 pushfl
 pushal
 call glass_phase
 movl 0x892c7c,%ebx
 testl %ecx,%ecx
 jnz glass_fade_done
 cmpl $0,%ebx
 jle glass_fade_done
 cmpl $180,%ebx
 jg glass_fade_done
 incl %ebx
glass_fade_done:
 movl %ebx,28(%esp)
 popal
 popfl
 ret
