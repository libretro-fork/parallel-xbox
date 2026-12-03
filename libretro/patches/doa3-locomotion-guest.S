/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Owned FTOL and repeat wrappers for verified unit-speed locomotion loops. */
.code32
.global locomotion_entry
locomotion_entry:
 lea -16(%esp),%esp
 pushfl
 pushal
 cmpl $0x930bd,52(%esp)
 jne maybe_command_actor
 mov 56(%esp),%edi
 jmp actor_ready
maybe_command_actor:
 cmpl $0x92f90,52(%esp)
 jne actor_ready
 mov %esi,%edi
actor_ready:
 cmpb $1,0x480b70
 jne original
 cmp $1,%edi
 ja original
 imul $104,%edi,%ebp
 cmpb $0,0x484c7b(%ebp)
 jne original
 /* Typed primary/subaction pairs: 0/0, 2/1, 6/2, 330/23, 336/22. */
 movzwl 0x484c74(%ebp),%eax
 movzwl 0x484c76(%ebp),%edx
 shl $16,%eax
 or %edx,%eax
 test %eax,%eax
 je typed_actor
 cmp $0x00020001,%eax
 je typed_actor
 cmp $0x00060002,%eax
 je typed_actor
 cmp $0x014a0017,%eax
 je typed_actor
 cmp $0x01500016,%eax
 jne original
typed_actor:
 cmpl $0x3f800000,0x484c58(%ebp)
 jne original
 mov 0x4badf8(,%edi,4),%eax
 cmp $0x3f800000,%eax
 jne original
 imul $52,%edi,%ecx
 cmpl $0x3f800000,0x4bb8d0(%ecx)
 jne original
 cmpl $0,0x4bb8d8(%ecx)
 jne original
 cmpw $0,0x4bb820(,%edi,2)
 jne original
 cmpw $0,0x4bc2f0(,%edi,2)
 jne original
 cmpw $0,0x4ba8d0(,%edi,2)
 jne original
 cmpw $-1,0x4badec(,%edi,2)
 jne original
 mov 0x4bb8cc(%ecx),%eax
 cmp $0x7f800000,%eax
 jae original
 cmpl $0x92f90,52(%esp)
 je actor_clock_ready
 cmp 0x4bb8ec(%ecx),%eax
 jne original
actor_clock_ready:
 cmpb $1,0x48e613
 jne original
 movzbl 0x2fd55c,%eax
 cmp $120,%eax
 je rate120
 cmp $90,%eax
 jne original
 cmpl $0x3f2aaaab,0x2fd558
 jne original
 jmp typed_loop
rate120:
 cmpl $0x3f000000,0x2fd558
 jne original
typed_loop:
 imul $420,%edi,%esi
 cmpw $1,0x4bbb48(%esi)
 ja original
 movswl 0x4bb844(,%edi,2),%eax
 test %eax,%eax
 jl original
 movswl 0x4bbb4c(%esi),%edx
 cmp %edx,%eax
 jg original
 cmpl $0x92f90,52(%esp)
 je command_phase
 cmpl $0x930bd,52(%esp)
 je repeat_init
 cmpl $0x91082,52(%esp)
 je sampler
 cmpl $0x910be,52(%esp)
 jne original
terminal:
 /* Keep the native final sample for its complete one-tick interval. */
 fstp %st(0)
 flds 0x4bb8cc(%ecx)
 fadds 0x2fd558
 fsubs 0x1ed554
 jmp original
sampler:
 /* Only the zero-duration final curve segment is a terminal clamp.
  * Ordinary intermediate segment starts must not stop interpolation. */
 cmpw $0,0x4bbb48(%esi)
 jne original
 movswl 0x4bbb4a(%esi),%eax
 cmp %edx,%eax
 jne original
 cmpw $0,0x4bbb4e(%esi)
 jne original
 sub $4,%esp
 mov %eax,(%esp)
 fildl (%esp)
 fld %st(1)
 fcomip %st(1),%st
 jb unclamped
 fstp %st(1)
 fstp %st(1)
 fld %st(0)
 jmp sample_done
unclamped:
 fstp %st(0)
sample_done:
 add $4,%esp
 jmp original
repeat_init:
 /* A new action or a fresh first step must use native initialization. */
 mov 60(%esp),%eax
 cmpw 0x4ba898(,%edi,2),%ax
 jne original
 cmpw 0x4ba7cc(,%edi,2),%ax
 jne original
 cmpw $0,0x4bbb48(%esi)
 jne original
 cmpw 0x4bbb4a(%esi),%dx
 jne original
 cmpw $0,0x4bbb4e(%esi)
 jne original
 cmpw $-2,0x4badf4(,%edi,2)
 je ordinary_repeat
 /* Scripted backward restart: the command observer preserved phase in2+r. */
 cmpw $1,0x4badf4(,%edi,2)
 jne original
 cmpw $6,0x484c74(%ebp)
 jne original
 cmpw $2,0x484c76(%ebp)
 jne original
 cmpw $0,0x4bb844(,%edi,2)
 jne original
 cmpb $90,0x2fd55c
 jne original
 movl $2,36(%esp)
 flds 0x4bb8cc(%ecx)
 fisubl 36(%esp)
 jmp validate_residue
ordinary_repeat:
 /* Only the finite fractional remainder after the complete final tick. */
 mov %edx,36(%esp)
 flds 0x4bb8cc(%ecx)
 fisubl 36(%esp)
 fsubs 0x1ed554
validate_residue:
 fldz
 fcomip %st(1),%st
 ja reject_residue
 flds 0x2fd558
 fadds 0x1ed8b0
 fcomip %st(1),%st
 jbe reject_residue
 fstps 36(%esp)
 mov %edi,40(%esp)
 mov 56(%esp),%eax
 mov %eax,44(%esp)
 mov 60(%esp),%eax
 mov %eax,48(%esp)
 popal
 popfl
 /* Duplicate the two native cdecl args; retain the source return PC. */
 push 12(%esp)
 push 12(%esp)
 call original_init
 lea 8(%esp),%esp
 pushfl
 pushal
 mov 40(%esp),%edi
 imul $52,%edi,%ecx
 flds 36(%esp)
 fadds 0x4bb8cc(%ecx)
 fstps 0x4bb8cc(%ecx)
 flds 36(%esp)
 fadds 0x4bb8ec(%ecx)
 fstps 0x4bb8ec(%ecx)
 flds 36(%esp)
 fadds 0x4bae30(,%edi,4)
 fstps 0x4bae30(,%edi,4)
 popal
 popfl
 lea 16(%esp),%esp
 ret
reject_residue:
 fstp %st(0)
command_phase:
 cmpl $0x92f90,52(%esp)
 jne original
 cmpb $90,0x2fd55c
 jne original
 cmpw $6,0x484c74(%ebp)
 jne original
 cmpw $2,0x484c76(%ebp)
 jne original
 cmpw $0,0x4bb844(,%edi,2)
 jne original
 cmpw $1,0x4badf4(,%edi,2)
 jne original
 cmpl $0x40000000,0x4bb8cc(%ecx)
 jne original
 movzwl 0x4ba7cc(,%edi,2),%eax
 cmpw 0x4ba898(,%edi,2),%ax
 jne original
 cmpw $0,0x4bbb48(%esi)
 jne original
 cmpw 0x4bbb4a(%esi),%dx
 jne original
 cmpw $0,0x4bbb4e(%esi)
 jne original
 mov 0x4bb8ec(%ecx),%eax
 cmp $0x7f800000,%eax
 jae original
 mov %edx,36(%esp)
 flds 0x4bb8ec(%ecx)
 fadds 0x2fd558
 fadds 0x1ed8b0
 fisubl 36(%esp)
 fsubs 0x1ed554
 fldz
 fcomip %st(1),%st
 ja reject_command_residue
 flds 0x2fd558
 fadds 0x1ed8b0
 fcomip %st(1),%st
 jbe reject_command_residue
 fadds 0x4bb8cc(%ecx)
 fsts 0x4bb8cc(%ecx)
 /* Replace only the original FTOL argument, retaining lower x87 entries. */
 fstp %st(1)
 jmp native_ftol
reject_command_residue:
 fstp %st(0)

original:
 cmpl $0x930bd,52(%esp)
 je native_init
 cmpl $0x92f90,52(%esp)
 je legacy_command
native_ftol:
 popal
 popfl
 lea 16(%esp),%esp
 jmp original_ftol
native_init:
 popal
 popfl
 lea 16(%esp),%esp
 jmp original_init
legacy_command:
 popal
 popfl
 lea 16(%esp),%esp
 jmp original_command
.set original_command,0x68931
.set original_ftol,0x18db30
.set original_init,0x90eb0
