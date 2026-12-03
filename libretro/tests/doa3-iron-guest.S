.text
.code32
.global iron_phase,iron_clock,iron_height,iron_sfx,iron_shake_random,iron_shake,iron_flicker,iron_flicker_first,iron_flicker_next
/* EAX fractional native phase, EDX high-domain, ECX native opportunity. */
iron_phase:
 xorl %eax,%eax
 xorl %edx,%edx
 movl $1,%ecx
 movb 0x47e795,%bl
 cmpb $0,%bl
 je iron_bank_guard_101
 ret
iron_bank_guard_101:
 movb 0x480b70,%bl
 cmpb $1,%bl
 je iron_bank_guard_102
 ret
iron_bank_guard_102:
 movl 0x4a0474,%ebx
 cmpl $1,%ebx
 je iron_bank_guard_103
 ret
iron_bank_guard_103:
 movb 0x47e727,%bl
 cmpb $1,%bl
 jbe iron_bank_guard_104
 ret
iron_bank_guard_104:
 movl 0x8688f8,%ebx
 cmpl $0,%ebx
 je iron_bank_guard_105
 ret
iron_bank_guard_105:
 movb 0x48e613,%bl
 cmpb $1,%bl
 je iron_bank_guard_106
 ret
iron_bank_guard_106:
 movl 0x8ec220,%ebx
 cmpl $0x868860,%ebx
 je iron_bank_guard_107
 ret
iron_bank_guard_107:
 xorl %ebx,%ebx
 movb 0x8688f4,%bl
 cmpl $1,%ebx
 jbe iron_bank_guard_108
 ret
iron_bank_guard_108:
 shll $1,%ebx
 addl $0x36aff8,%ebx
 movw (%ebx),%bx
 cmpw $0x3b,%bx
 je iron_bank_guard_109
 ret
iron_bank_guard_109:
 movl 0x1c3390,%ebx
 cmpl $0x1c0800,%ebx
 je iron_bank_guard_110
 ret
iron_bank_guard_110:
 movl 0x2fd55c,%ebx
 cmpl $120,%ebx
 je phase_120
 movl 0x2fd55c,%ebx
 cmpl $90,%ebx
 je iron_bank_guard_111
 ret
iron_bank_guard_111:
 movl 0x2fd558,%ebx
 cmpl $0x3f2aaaab,%ebx
 je iron_bank_guard_112
 ret
iron_bank_guard_112:
 movl 0x1c3360,%eax
 xorl %edx,%edx
 movl $3,%ebx
 divl %ebx
 testl %edx,%edx
 jz phase_90_held
 cmpl $1,%edx
 je phase_90_third
 xorl %eax,%eax
 jmp phase_high
phase_90_third:
 movl $0x3eaaaaab,%eax
 jmp phase_high
phase_90_held:
 movl $0x3f2aaaab,%eax
 xorl %ecx,%ecx
 jmp phase_high
phase_120:
 movl 0x2fd558,%ebx
 cmpl $0x3f000000,%ebx
 je iron_bank_guard_113
 ret
iron_bank_guard_113:
 testb $1,0x1c3360
 jz phase_high
 movl $0x3f000000,%eax
 xorl %ecx,%ecx
phase_high:
 movl $1,%edx
phase_ret:
 ret
iron_clock:
 pushfl
 pushal
 call iron_phase
 movl 0x8eafac(%esi),%ebx
 testl %ecx,%ecx
 jnz clock_out
 decl %ebx
clock_out:
 movl %ebx,28(%esp)
 popal
 popfl
 ret
iron_height:
 /* Skip the consumed following 7B FADD even after native caller restore. */
 pushfl
 addl $7,4(%esp)
 pushal
 call iron_phase
 testl %edx,%edx
 jz height_native
 movb 0x47e795,%bl
 cmpb $0,%bl
 jne height_paused
 pushl %eax
 movl %edi,%ebx
 shll $2,%ebx
 fsubs 0x39c8c0(%ebx)
 fmuls (%esp)
 movl %edi,%ebx
 shll $2,%ebx
 fadds 0x39c8c0(%ebx)
 leal 4(%esp),%esp
 jmp height_done
height_paused:
 fstp %st(0)
 flds 0x8eb1c4(%esi)
 jmp height_done
height_native:
 fmuls 0x1ed528
 movl %edi,%ebx
 shll $2,%ebx
 fadds 0x39c8c0(%ebx)
height_done:
 popal
 popfl
 ret
iron_sfx:
 pushfl
 pushal
 call iron_phase
 testl %ecx,%ecx
 jz sfx_skip
 popal
 popfl
 jmp 0xde3d0
sfx_skip:
 popal
 popfl
 ret
iron_shake_random:
 pushfl
 pushal
 call iron_phase
 testl %ecx,%ecx
 jz random_skip
 popal
 popfl
 jmp 0x25600
random_skip:
 xorl %ebx,%ebx
 movl %ebx,28(%esp)
 popal
 popfl
 ret
iron_shake:
 pushfl
 pushal
 call iron_phase
 testl %ecx,%ecx
 jz shake_skip
 popal
 popfl
 jmp 0x25860
shake_skip:
 popal
 popfl
 ret
iron_flicker:
 pushfl
 pushal
 call iron_phase
 testl %ecx,%ecx
 jz flicker_skip
 popal
 popfl
 jmp 0x12a7f0
flicker_skip:
 popal
 popfl
 ret
/* Consume the original FILD at A2; leave its A5 boundary unchanged. */
iron_flicker_first:
 movl $51,%edi
 pushfl
 addl $3,4(%esp)
 pushal
 call iron_phase
 fildl -4(%esi)
 testl %edx,%edx
 jz flicker_first_done
 movb 0x47e795,%bl
 cmpb $0,%bl
 jne flicker_first_done
 pushl %eax
 fadds (%esp)
 leal 4(%esp),%esp
flicker_first_done:
 popal
 popfl
 ret
/* The replaced JNE6 leaves its original condition flags and exit stack. */
iron_flicker_next:
 jz flicker_next_done
 pushfl
 pushal
 call iron_phase
 fildl -4(%esi)
 testl %edx,%edx
 jz flicker_next_filled
 movb 0x47e795,%bl
 cmpb $0,%bl
 jne flicker_next_filled
 pushl %eax
 fadds (%esp)
 leal 4(%esp),%esp
flicker_next_filled:
 popal
 popfl
 leal 4(%esp),%esp
 jmp 0x12c0a5
flicker_next_done:
 ret
