/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Winner-only split native wait. No pad/history writes or persistent state. */
.code32
.global winner_wait
winner_wait:
 pushfl
 pushal
 cmpl $0x71cb7,36(%esp)
 jne fallback
 cmpl $1,40(%esp)
 jne fallback
 cmpb $1,0x480b70
 jne fallback
 cmpl $3,0x4a0474
 jne fallback
 cmpb $1,0x48e613
 jne fallback
 lea -1(%ebp),%eax
 cmp $299,%eax
 ja fallback
 movzbl 0x2fd55c,%eax
 cmp $120,%eax
 je rate120
 cmp $90,%eax
 jne fallback
 cmpl $0x3f2aaaab,0x2fd558
 jne fallback
 mov 0x1c3360,%eax
 xor %edx,%edx
 mov $3,%ecx
 div %ecx
 cmp $2,%edx
 jne fallback
 jmp split
rate120:
 cmpl $0x3f000000,0x2fd558
 jne fallback
 testb $1,0x1c3360
 je fallback
split:
 popal
 popfl
 push $1
 call native_yield
.global winner_first_resume
winner_first_resume:
 lea 4(%esp),%esp
 pushfl
 pushal
 /* If delivery switched OFF while suspended, no extra high-rate sleep. */
 movzbl 0x2fd55c,%eax
 cmp $90,%eax
 je current_high
 cmp $120,%eax
 jne done
current_high:
 cmpb $1,0x480b70
 jne done
 cmpl $3,0x4a0474
 jne done
 /* Original local[esp+14] selects the two source Start predicate paths. */
 mov 64(%esp),%eax
 cmp $1,%eax
 je start_poll
 test %eax,%eax
 jne wait_second
 call source_busy
 test %eax,%eax
 jne wait_second
start_poll:
 cmpb $1,0x484c48
 jne player1
 push $0
 call source_start
 lea 4(%esp),%esp
 test %al,%al
 jne done
player1:
 cmpb $1,0x484cb0
 jne wait_second
 push $1
 call source_start
 lea 4(%esp),%esp
 test %al,%al
 jne done
wait_second:
 popal
 popfl
 push $1
 call native_yield
.global winner_second_resume
winner_second_resume:
 lea 4(%esp),%esp
 ret
done:
 popal
 popfl
 ret
fallback:
 popal
 popfl
 jmp old_wait
.set native_yield,0x9e562
.set source_busy,0x7e4e0
.set source_start,0x705c0
.set old_wait,0x16e121
