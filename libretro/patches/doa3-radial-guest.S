.section .text
.code32
/* Draft original-source wrapper; packet allocation follows source/ABI tests.
 * OWNED clock: bit31, elapsed sixths bits0..4, phase bits5..7, past bit8.
 * Every constructor/reset clears the original elapsed field and this epoch.
 */
.global radial_curve
radial_curve:
 pushfl
 pushal
 movl 0x492338,%ebx
 testl %ebx,%ebx
 js curve_owned
 /* Only the frozen Genra linear feedback scope can start a new epoch. */
 movzbl 0x2fd55c,%eax
 cmpl $90,%eax
 je curve_admit
 cmpl $120,%eax
 jne curve_original
curve_admit:
 cmpl $1,0x480b70
 jne curve_original
 cmpl $2,0x4a0474
 jne curve_original
 movzbl 0x48e611,%eax
 cmpl $1,%eax
 ja curve_original
 cmpb $0x49,0x484d74(%eax)
 jne curve_original
 cmpl $0,0x492328
 jne curve_original
 cmpl $0,0x492388
 jne curve_original
 cmpl $0,0x492374
 jne curve_original
 movl 0x492370,%eax
 incl %eax
 cmpl $1,%eax
 ja curve_original
 cmpl $0,0x492334
 jne curve_original
 cmpl $3,0x49233c
 jne curve_original
 cmpl $0,0x492340
 jne curve_original
 movl 0x492344,%eax
 cmpl $0x3f800000,%eax
 jne curve_original
 cmpb $220,0x49238c
 ja curve_original
 movl 0x49235c,%eax
 cmpl $0x3f828f5c,%eax
 je curve_zoom_match
 cmpl $0x3f8147ae,%eax
 jne curve_original
curve_zoom_match:
 cmpl 0x492360,%eax
 jne curve_original
 cmpl $4,%ebx
 ja curve_original
 /* Stage/phase and complete source identity are additionally pinned by plan;
  * runtime admission will include exact current stage before publication. */
 cmpl $3,%ebx
 jbe curve_seed
 movl $0x112,%ebx
 jmp curve_owned
curve_seed:
 imull $6,%ebx,%ebx
curve_owned:
 movl %ebx,%ebp
 andl $0x100,%ebp
 movl %ebx,%esi
 andl $31,%esi
 movl %esi,0x492338
 testl $0x100,%ebx
 jz curve_expose
 pushl $19
 popl 0x492338
curve_expose:
 pushl $18
 popl 0x49233c
 pushl $7
 pushl $0x67400
 movl $0x492334,%ecx
 call 0x6b400
 /* Preserve original volatile outputs as well as all nonvolatile registers. */
 movl %eax,28(%esp)
 movl %ecx,24(%esp)
 movl %edx,20(%esp)
 pushl $3
 popl 0x49233c
 movl $6,%edi
 cmpb $90,0x2fd55c
 jne curve_not90
 movl $4,%edi
 jmp curve_step
curve_not90:
 cmpb $120,0x2fd55c
 jne curve_step
 movl $3,%edi
curve_step:
 cmpb $0,0x47e795
 jne curve_phase
 addl %edi,%esi
 cmpl $18,%esi
 jbe curve_phase
 movl $18,%esi
 orl $0x100,%ebp
curve_phase:
 shrl $5,%ebx
 andl $7,%ebx
 addl %edi,%ebx
 cmpl $6,%ebx
 jb curve_pack
 subl $6,%ebx
curve_pack:
 shll $5,%ebx
 orl %esi,%ebx
 orl %ebp,%ebx
curve_store:
 orl $0x80000000,%ebx
 movl %ebx,0x492338
 popal
 popfl
 ret $8
curve_original:
 popal
 popfl
 jmp 0x6b400

.global radial_fade
radial_fade:
 pushfl
 pushl %edx
 movl 0x492338,%edx
 testl %edx,%edx
 popl %edx
 js fade_owned
 popfl
 movb %al,0x49238c
 ret
fade_owned:
 popfl
 pushal
 movl $6,%edi
 cmpb $90,0x2fd55c
 jne fade_not90
 movl $4,%edi
 jmp fade_phase
fade_not90:
 cmpb $120,0x2fd55c
 jne fade_phase
 movl $3,%edi
fade_phase:
 movl 0x492338,%eax
 shrl $5,%eax
 andl $7,%eax
 addl $6,%eax
 subl %edi,%eax
 cmpl $6,%eax
 jb fade_old
 subl $6,%eax
fade_old:
 leal (,%eax,4),%ebx
 addl %edi,%eax
 shll $2,%eax
 xorl %edx,%edx
 movl $6,%ecx
 divl %ecx
 movl %eax,%esi
 movl %ebx,%eax
 xorl %edx,%edx
 divl %ecx
 subl %eax,%esi
 movzbl 0x49238c,%eax
 subl %esi,%eax
 jnc fade_result
 xorl %eax,%eax
fade_result:
 movb %al,0x49238c
 movl %eax,28(%esp)
 popal
 testb %al,%al
 ret

/* EAX: source float bits (zoom) or alpha byte; EDX:0 zoom /1 alpha.
 * Restore the entire x87 environment, including tags and pending flags.
 */
radial_power:
 subl $128,%esp
 movl %eax,112(%esp)
 movl %edx,116(%esp)
 fnsave (%esp)
 fldcw radial_nearest
 testl %edx,%edx
 jz power_float
 fildl 112(%esp)
 fdivs radial_255
 jmp power_root
power_float:
 flds 112(%esp)
power_root:
 cmpb $120,0x2fd55c
 jne power_90
 fsqrt
 jmp power_finish
power_90:
 fildl radial_two
 fidivl radial_three
 fxch %st(1)
 fyl2x
 fld %st(0)
 frndint
 fxch %st(1)
 fsub %st(1),%st(0)
 f2xm1
 fld1
 faddp
 fscale
 fstp %st(1)
power_finish:
 cmpl $0,116(%esp)
 je power_float_out
 fmuls radial_255
 fistpl 112(%esp)
 jmp power_restore
power_float_out:
 fstps 112(%esp)
power_restore:
 frstor (%esp)
 movl 112(%esp),%eax
 addl $128,%esp
 ret

.global radial_composite
radial_composite:
 pushfl
 pushal
 cmpl $0,0x492338
 jns composite_original
 cmpb $90,0x2fd55c
 je composite_high
 cmpb $120,0x2fd55c
 jne composite_original
composite_high:
 movl 40(%esp),%eax
 shrl $24,%eax
 testl %eax,%eax
 jz composite_original
 cmpl $220,%eax
 ja composite_original
 movl $1,%edx
 call radial_power
 shll $24,%eax
 orl $0xffffff,%eax
 movl %eax,40(%esp)
composite_original:
 popal
 popfl
 jmp 0x67c10

.global radial_zoom
radial_zoom:
 pushfl
 pushal
 cmpl $0,0x492338
 jns zoom_original
 cmpb $90,0x2fd55c
 je zoom_high
 cmpb $120,0x2fd55c
 jne zoom_original
zoom_high:
 movl 0x492364,%eax
 testl %eax,%eax
 jle zoom_original
 cmpl $0x7f800000,%eax
 jae zoom_original
 movl 0x492368,%eax
 testl %eax,%eax
 jle zoom_original
 cmpl $0x7f800000,%eax
 jae zoom_original
 subl $8,%esp
 movl 0x492364,%eax
 xorl %edx,%edx
 call radial_power
 movl %eax,(%esp)
 movl 0x492368,%eax
 xorl %edx,%edx
 call radial_power
 movl %eax,4(%esp)
 pushl 60(%esp)
 pushl 60(%esp)
 leal 8(%esp),%eax
 pushl %eax
 pushl 60(%esp)
 movl $0x4921b8,%ecx
 call 0x675e0
 movl %eax,36(%esp)
 movl %edx,28(%esp)
 addl $8,%esp
 popal
 popfl
 ret $16
zoom_original:
 popal
 popfl
 jmp 0x675e0

.section .rodata
.balign 4
radial_nearest: .long 0x037f
radial_255: .float 255.0
radial_two: .long 2
radial_three: .long 3
