.text
.code32
.global period_entry
.global period_dispatch
period_entry:
 pushfl
 pushal
 movl 36(%esp),%eax
 cmpl $0x34a96,%eax
 jne original
 call scope
 testl %eax,%eax
 je original
 movl 0x84(%ebx),%eax
 cmpl $0,%eax
 jne original
 movl 0x88(%ebx),%eax
 cmpl $2,%eax
 jne original
 movl 0x6c(%ebx),%eax
 decl %eax
 cmpl $5,%eax
 ja original
 decl 0x88(%ebx)
 popal
 popfl
 movl $1,%ecx
 ret
original:
 popal
 popfl
 movl 0x84(%ebx),%ecx
 ret
period_dispatch:
 # Keep the original opcode while passing exactly the original formal arg.
 pushl 0x88(%ebx)
 pushl %ecx
 pushfl
 pushal
 movl 44(%esp),%eax
 cmpl $0x34aa5,%eax
 jne before_done
 call scope
 testl %eax,%eax
 je before_done
 movl 40(%esp),%eax
 cmpl $1,%eax
 jne before_done
 movl 36(%esp),%eax
 cmpl $5,%eax
 je before_seed
 cmpl $7,%eax
 jne before_done
before_seed:
 call seed_previous_native
before_done:
 popal
 popfl
 pushl %ebx
 call *0x2e8cb0(,%ecx,4)
 leal 4(%esp),%esp
 pushfl
 pushal
 movl 44(%esp),%eax
 cmpl $0x34aa5,%eax
 jne dispatch_done
 call scope
 testl %eax,%eax
 je dispatch_done
 movl 36(%esp),%eax
 cmpl $9,%eax
 je wait_command
 movl 0x84(%ebx),%eax
 cmpl $0,%eax
 jne dispatch_done
 movl 36(%esp),%eax
 subl $2,%eax
 cmpl $5,%eax
 ja dispatch_done
 movl 40(%esp),%eax
 cmpl $1,%eax
 jne dispatch_done
 movl 0x80(%ebx),%eax
 cmpl $0,%eax
 jne dispatch_done
 movl 0x7c(%ebx),%eax
 cmpl $1,%eax
 ja dispatch_done
 movl $1,%eax
 movl %eax,0x80(%ebx)
 jmp dispatch_done
wait_command:
 movl 0x88(%ebx),%eax
 cmpl $2,%eax
 jne dispatch_done
 movl 40(%esp),%eax
 cmpl $1,%eax
 je preserve_wait_phase
 movl 0x84(%ebx),%eax
 cmpl $0,%eax
 jne dispatch_done
preserve_wait_phase:
 movl 40(%esp),%eax
 movl %eax,0x88(%ebx)
dispatch_done:
 popal
 popfl
 leal 8(%esp),%esp
 ret
scope:
 cmpb $120,0x2fd55c
 jne no_scope
 movl 0x2fd558,%eax
 cmpl $0x3f000000,%eax
 jne no_scope
 cmpb $1,0x48e613
 jne no_scope
 cmpb $1,0x480b70
 jne no_scope
 movl 0x4a0474,%eax
 cmpl $1,%eax
 jne no_scope
 cmpb $0,0x47e795
 jne no_scope
 movl 0x4a0d94,%eax
 cmpl $0,%eax
 jne no_scope
 movl 0x34ae1,%eax
 cmpl $0x203560,%eax
 jne no_scope
 movl $0x3c29c0,%edx
 movl $5,%ecx
find_camera:
 leal 0x3e0(%edx),%eax
 cmpl %eax,%ebx
 je found
 leal 0x4ac(%edx),%eax
 cmpl %eax,%ebx
 je found
 addl $0xcc0,%edx
 decl %ecx
 jne find_camera
 jmp no_scope
found:
 movl $5,%eax
 subl %ecx,%eax
 cmpl 0x3c7ed8,%eax
 jne no_scope
 cmpb $1,0xaf4(%edx)
 jne no_scope
 cmpb $3,0xaf7(%edx)
 jne no_scope
 cmpb $0,0xb02(%edx)
 jne no_scope
 movl $1,%eax
 ret
no_scope:
 xorl %eax,%eax
 ret

# Reconstruct the prior native curve sample only for the verified default
# frame owner. The visible intermediate half-frame is never overwritten.
seed_previous_native:
 movl 0x6c(%ebx),%eax
 cmpl $2,%eax
 jne seed_done
 movl 0x80(%ebx),%eax
 cmpl $1,%eax
 jne seed_done
 movl 0x78(%ebx),%eax
 testl %eax,%eax
 jle seed_done
 cmpl $4096,%eax
 ja seed_done
 movl 0x7c(%ebx),%ecx
 testl %ecx,%ecx
 jle seed_done
 cmpl %eax,%ecx
 ja seed_done
 movl 0x74(%ebx),%eax
 cmpl $3,%eax
 ja seed_done
 cmpl %ebx,0x54(%ebx)
 jne seed_done
 leal 0x30(%ebx),%eax
 cmpl %eax,0x58(%ebx)
 jne seed_done
 leal 0x630(%edx),%eax
 cmpl %eax,0x50(%ebx)
 jne seed_done
 cmpl %edx,0x98(%ebx)
 jne seed_done
 cmpb $1,0x740(%edx)
 ja seed_done
 movl %edx,%eax
 leal 0x4ac(%edx),%ecx
 cmpl %ecx,%ebx
 je seed_world_pointer
 addl $0x10,%eax
seed_world_pointer:
 cmpl %eax,0x64(%ebx)
 jne seed_done
 subl $64,%esp
 movl %edx,32(%esp)
 movl %ebx,36(%esp)
 movl %eax,40(%esp)
 movl $0x3f800000,%eax
 movl %eax,12(%esp)
 movl 0x7c(%ebx),%eax
 decl %eax
 pushl $1
 pushl $0
 pushl 0x78(%ebx)
 pushl %eax
 movl 0x74(%ebx),%edi
 call 0x32a70
 leal 12(%esp),%esp
 fstps (%esp)
 movl %ebx,%eax
 leal 4(%esp),%ecx
 call 0x32b50
 leal 4(%esp),%esp
 movl 32(%esp),%eax
 cmpb $0,0x740(%eax)
 je seed_matrix
 flds (%esp)
 fchs
 fstps (%esp)
seed_matrix:
 xorl %ecx,%ecx
 call 0x154610
 movl 32(%esp),%eax
 leal 0x6f0(%eax),%ecx
 call 0x154680
 leal (%esp),%ecx
 leal 16(%esp),%edx
 call 0x154750
 movl $1,%ecx
 call 0x154640
 movl 40(%esp),%edx
 movl 16(%esp),%eax
 movl %eax,(%edx)
 movl 20(%esp),%eax
 movl %eax,4(%edx)
 movl 24(%esp),%eax
 movl %eax,8(%edx)
 leal 64(%esp),%esp
seed_done:
 ret
