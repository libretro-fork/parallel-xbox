/* SPDX-License-Identifier: GPL-2.0-or-later */
.text
.code32
.global blink_init,blink_forward,blink_reverse,blink_draw
/* A real constructor establishes the native counter epoch. No host migration. */
blink_init:
 pushl %esi
 pushl %edi
 movl $0x39cc98,%esi
 movl $8,%edi
init_loop:
 call 0x159d10
 andl $0x80000001,%eax
 jns init_state
 decl %eax
 orl $0xfffffffe,%eax
 incl %eax
init_state:
 movl %eax,4(%esi)
 testl %eax,%eax
 jz init_visible
 call 0x159d10
 cltd
 movl $120,%ecx
 idivl %ecx
 jmp init_store
init_visible:
 call 0x159d10
 xorl %edx,%edx
 movl $81,%ecx
 divl %ecx
init_store:
 movl %edx,(%esi)
 orl $0x80000000,(%esi)
 addl $24,%esi
 decl %edi
 jnz init_loop
 popl %edi
 popl %esi
 ret
blink_forward:
 pushl $0
 call blink_update
 leal 4(%esp),%esp
 ret
blink_reverse:
 pushl $1
 call blink_update
 leal 4(%esp),%esp
 ret
/* Low16 counter, bits16..18 sixth-phase, highbit ownership. Legacy records
 * finish their existing per-call partial cycle; only a transition types them. */
blink_update:
 pushl %ebx
 pushl %ebp
 pushl %esi
 pushl %edi
 movl $0x39cc98,%esi
 movl $8,%edi
update_loop:
 movl (%esi),%eax
 xorl %ebx,%ebx
 xorl %ebp,%ebp
 testl %eax,%eax
 jns due
 movl $0x80000000,%ebx
 movl %eax,%ebp
 shrl $16,%ebp
 andl $7,%ebp
 andl $0xffff,%eax
 movl $6,%ecx
 cmpb $90,0x2fd55c
 jne step120
 movl $4,%ecx
 jmp phase
step120:
 cmpb $120,0x2fd55c
 jne phase
 movl $3,%ecx
phase:
 addl %ecx,%ebp
 cmpl $6,%ebp
 jb held
 subl $6,%ebp
 shll $16,%ebp
 jmp due
held:
 shll $16,%ebp
 jmp store
 due:
 cmpl $0,20(%esp)
 jne reverse_due
 decl %eax
 jns store
 cmpl $0,4(%esi)
 je hidden
 movl $0,4(%esi)
 movl $80,%eax
 jmp born
reverse_due:
 addl $2,%eax
 cmpl $0,4(%esi)
 je reverse_visible
 movl $120,%ecx
 testl %ebx,%ebx
 jnz reverse_bound
 movzbl 0x2fd55c,%ecx
 shll $1,%ecx
reverse_bound:
 cmpl %ecx,%eax
 jle store
 movl $0,4(%esi)
 movl $80,%eax
 jmp born
reverse_visible:
 cmpl $80,%eax
 jbe store
hidden:
 movl $1,4(%esi)
 call 0x159d10
 cltd
 movl $120,%ecx
 idivl %ecx
 movl %edx,%eax
born:
 movl $0x80000000,%ebx
store:
 orl %ebx,%eax
 orl %ebp,%eax
 movl %eax,(%esi)
 addl $24,%esi
 decl %edi
 jnz update_loop
 popl %edi
 popl %esi
 popl %ebp
 popl %ebx
 ret
/* Original MOV ECX,[ESI] has run; preserve its flags and all other GPRs. */
blink_draw:
 pushfl
 testl %ecx,%ecx
 jns draw_native
 andl $0xffff,%ecx
draw_native:
 movl $0x55555556,%eax
 popfl
 ret
.global blink_init_entry,blink_forward_entry,blink_reverse_entry
/* Replace one original5B MOVESI after the native callee saves. Preserve those
 * saves and finish at the unmodified original epilogue, never inside an insn. */
blink_init_entry:
 call blink_init
 movl $0x12a575,(%esp)
 ret
blink_forward_entry:
 call blink_forward
 movl $0x12a5ce,(%esp)
 ret
blink_reverse_entry:
 call blink_reverse
 movl $0x12a644,(%esp)
 ret
