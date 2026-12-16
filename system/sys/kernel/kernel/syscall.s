/*
 *  The AtheOS kernel
 *  Copyright (C) 1999 - 2001 Kurt Skauen
 *
 *  This program is free software; you can redistribute it and/or
 *  modify it under the terms of version 2 of the GNU Library
 *  General Public License as published by the Free Software
 *  Foundation.
 *
 *  This program is distributed in the hope that it will be useful,
 *  but WITHOUT ANY WARRANTY; without even the implied warranty of
 *  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *  GNU General Public License for more details.
 *
 *  You should have received a copy of the GNU General Public License
 *  along with this program; if not, write to the Free Software
 *  Foundation, Inc., 59 Temple Place, Suite 330, Boston, MA  02111-1307  USA
 */

	
	
	.text


#define _C_SYM( sym ) sym	
	
	.global _C_SYM( SysCallEntry )
	.global	_C_SYM( ret_from_sys_call )
	.global	_C_SYM( exit_from_sys_call )
	.global _C_SYM( Schedule )

	.global	_C_SYM( irq1 )
	.global	_C_SYM( irq2 )
	.global	_C_SYM( irq3 )
	.global	_C_SYM( irq4 )
	.global	_C_SYM( irq5 )
	.global	_C_SYM( irq6 )
	.global	_C_SYM( irq7 )
	.global	_C_SYM( irq8 )
	.global	_C_SYM( irq9 )
	.global	_C_SYM( irqa )
	.global	_C_SYM( irqb )
	.global	_C_SYM( irqc )
	.global	_C_SYM( irqd )
	.global	_C_SYM( irqe )
	.global	_C_SYM( irqf )
	.global	_C_SYM( irq10 )
	.global	_C_SYM( irq11 )
	.global	_C_SYM( irq12 )
	.global	_C_SYM( irq13 )
	.global	_C_SYM( irq14 )
	.global	_C_SYM( irq15 )
	.global	_C_SYM( irq16 )
	.global	_C_SYM( irq17 )
	.global _C_SYM( smp_invalidate_pgt )
	.global _C_SYM( smp_preempt )
	.global _C_SYM( smp_spurious_irq )
	.global _C_SYM( vector0 )
	.global _C_SYM( vector1 )
	.global _C_SYM( vector2 )
	.global _C_SYM( vector3 )

	.global	_C_SYM( TSIHand )
	.global	_C_SYM( exc0 )
	.global	_C_SYM( exc1 )
	.global	_C_SYM( exc2 )
	.global	_C_SYM( exc3 )
	.global	_C_SYM( exc4 )
	.global	_C_SYM( exc5 )
	.global	_C_SYM( exc6 )
	.global	_C_SYM( exc7 )
	.global	_C_SYM( exc8 )
	.global	_C_SYM( exc9 )
	.global	_C_SYM( exca )
	.global	_C_SYM( excb )
	.global	_C_SYM( excc )
	.global	_C_SYM( excd )
	.global	_C_SYM( exce )
	.global	_C_SYM( exc10 )
	.global	_C_SYM( exc11 )
	.global	_C_SYM( exc12 )
	.global	_C_SYM( exc13 )


#define	USER_DS		0x23
#define	USER_CS		0x13
#define	KERNEL_CS	0x08
#define	KERNEL_DS	0x18
#define	FS_PROCESSOR	0x38	/* inc/intel.h */


CF_MASK		= 0x00000001
IF_MASK		= 0x00000200
NT_MASK		= 0x00004000
VM_MASK		= 0x00020000




		
/*
 *	 0(%esp) - %ebx
 *	 4(%esp) - %ecx
 *	 8(%esp) - %edx
 *       C(%esp) - %esi
 *	10(%esp) - %edi
 *	14(%esp) - %ebp
 *	18(%esp) - %eax
 *	1C(%esp) - %ds
 *	20(%esp) - %es
 *      24(%esp) - %fs
 *	28(%esp) - %gs
 *	2C(%esp) - orig_eax
 *	30(%esp) - %eip
 *	34(%esp) - %cs
 *	38(%esp) - %eflags
 *	3C(%esp) - %oldesp
 *	40(%esp) - %oldss
*/



#define	ENTER_SYSCALL		\
	cld;			\
	push  %gs;		\
	push  %fs;		\
	push  %es;		\
	push  %ds;		\
	pushl %eax;		\
	pushl %ebp;		\
	pushl %edi;		\
	pushl %esi;		\
	pushl %edx;		\
	pushl %ecx;		\
	pushl %ebx;		\
	movl  $0x23,%edx;	\
	mov   %ds,%cx;		\
	cmpw  %dx,%cx;		\
	je    1f;		\
	mov   %dx,%ds;		\
1:				\
	mov   %es,%cx;		\
	cmpw  %dx,%cx;		\
	je    2f;		\
	mov   %dx,%es;		\
2:				\
	movl  $FS_PROCESSOR,%edx;	\
	mov   %dx,%fs;

#define EXIT_SYSCALL	\
	popl %ebx;	\
	popl %ecx;	\
	popl %edx;	\
	popl %esi;	\
	popl %edi;	\
	popl %ebp;	\
	popl %eax;	\
	cmpw $0x23,(%esp); \
	je   1f;	\
	pop  %ds;	\
	jmp  2f;	\
1:			\
	addl $4,%esp;	\
2:			\
	cmpw $0x23,(%esp); \
	je   3f;	\
	pop  %es;	\
	jmp  4f;	\
3:			\
	addl $4,%esp;	\
4:			\
	pop  %fs;	\
	addl $8,%esp;	/* %gs and orig_eax */	\
	iret




EBX		= 0x00
ECX		= 0x04
EDX		= 0x08
ESI		= 0x0c
EDI		= 0x10
EBP		= 0x14
EAX		= 0x18
DS		= 0x1c
ES		= 0x20
FS		= 0x24
GS		= 0x28
ORIG_EAX	= 0x2c
EIP		= 0x30
CS		= 0x34
EFLAGS		= 0x38
OLDESP		= 0x3c
OLDSS		= 0x40


	.global _C_SYM( get_cs )
_get_cs:
	pushw	%cs
	popw	%ax
	andl	$0xffff, %eax
	ret
	
_C_SYM( smp_invalidate_pgt ):	
	cli
	pushl	$-1 /* %eax */
	ENTER_SYSCALL
	call	_C_SYM( do_smp_invalidate_pgt )
	EXIT_SYSCALL

_C_SYM( smp_spurious_irq ):	
	cli
	pushl	$-1 /* %eax */
	ENTER_SYSCALL
	call	_C_SYM( do_smp_spurious_irq )
	EXIT_SYSCALL

# The vectors for drivers, request_vector()
_C_SYM( vector0 ):
	pushl	%eax
	movl	$0x00,%eax
	jmp	vector
_C_SYM( vector1 ):
	pushl	%eax
	movl	$0x01,%eax
	jmp	vector
_C_SYM( vector2 ):
	pushl	%eax
	movl	$0x02,%eax
	jmp	vector
_C_SYM( vector3 ):
	pushl	%eax
	movl	$0x03,%eax
	jmp	vector

vector:
	cli
	ENTER_SYSCALL

	movl	ORIG_EAX(%esp),%ebx
	movl	%ebx,EAX(%esp)

	movl	%esp,%edx
	pushl	%eax		# push the number
	pushl	%edx		# push pointer to stack frame

	call	_C_SYM( handle_vector )

	addl	$8,%esp

	EXIT_SYSCALL
	
_C_SYM( smp_preempt ):
	cli
	pushl	$-1 /* %eax */
	ENTER_SYSCALL

	movl	%esp,%edx
	pushl	%edx		# push pointer to stack frame
	
	call	_C_SYM( do_smp_preempt )

	addl	$4,%esp

	jmp	ret_from_sys_call1
			
_C_SYM( TSIHand ):
	cli
	pushl	$-1 /* %eax */
	ENTER_SYSCALL

	movl	%esp,%edx
	pushl	%edx		# push pointer to stack frame

	call	_C_SYM( TimerInterrupt )

	addl	$4,%esp

	jmp	ret_from_sys_call1


	
_C_SYM( SysCallEntry ):
	pushl	%eax
	ENTER_SYSCALL

	pushl	EAX(%esp)
	call	_C_SYM( get_system_call )
	addl	$4,%esp

	call	*%eax			/* Call the actual function	*/
	movl	%eax,EAX(%esp)		/* Save the return value	*/

_C_SYM( exit_from_sys_call ):
ret_from_sys_call1:
	cmpw	$USER_CS, CS(%esp)
	jne	no_sig_check
	movl	%esp,%edx
	pushl	%edx		# push pointer to stack frame
	call	_C_SYM( handle_signals )
	addl	$4,%esp
no_sig_check:
	EXIT_SYSCALL


_C_SYM( ret_from_sys_call ):
	EXIT_SYSCALL

_C_SYM( Schedule ):
	movl 0(%esp), %eax;
	addl $4,%esp;
	pushfl
	pushl $KERNEL_CS
	pushl %eax
	pushl %eax;
	ENTER_SYSCALL

	movl	%esp,%edx
	pushl	%edx		# push pointer to stack frame
	call	_C_SYM( DoSchedule )
	addl	$4,%esp
	EXIT_SYSCALL
	



# IRQ 16 to 23, from the I/O APIC
_C_SYM( irq10 ):
	pushl	%eax
	movl	$0x10,%eax
	jmp	irq
_C_SYM( irq11 ):
	pushl	%eax
	movl	$0x11,%eax
	jmp	irq
_C_SYM( irq12 ):
	pushl	%eax
	movl	$0x12,%eax
	jmp	irq
_C_SYM( irq13 ):
	pushl	%eax
	movl	$0x13,%eax
	jmp	irq
_C_SYM( irq14 ):
	pushl	%eax
	movl	$0x14,%eax
	jmp	irq
_C_SYM( irq15 ):
	pushl	%eax
	movl	$0x15,%eax
	jmp	irq
_C_SYM( irq16 ):
	pushl	%eax
	movl	$0x16,%eax
	jmp	irq
_C_SYM( irq17 ):
	pushl	%eax
	movl	$0x17,%eax
	jmp	irq

_C_SYM( irq1 ):
	pushl	%eax
	movl	$0x01,%eax
	jmp	irq
_C_SYM( irq2 ):
	pushl	%eax
	movl	$0x02,%eax
	jmp	irq
_C_SYM( irq3 ):
	pushl	%eax
	movl	$0x03,%eax
	jmp	irq
_C_SYM( irq4 ):
	pushl	%eax
	movl	$0x04,%eax
	jmp	irq
_C_SYM( irq5 ):
	pushl	%eax
	movl	$0x05,%eax
	jmp	irq
_C_SYM( irq6 ):
	pushl	%eax
	movl	$0x06,%eax
	jmp	irq
_C_SYM( irq7 ):
	pushl	%eax
	movl	$0x07,%eax
	jmp	irq
_C_SYM( irq8 ):
	pushl	%eax
	movl	$0x08,%eax
	jmp	irq
_C_SYM( irq9 ):
	pushl 	%eax
	movl	$0x09,%eax
	jmp	irq
_C_SYM( irqa ):
	pushl	%eax
	movl	$0x0a,%eax
	jmp	irq
_C_SYM( irqb ):
	pushl	%eax
	movl	$0x0b,%eax
	jmp	irq
_C_SYM( irqc ):
	pushl	%eax
	movl	$0x0c,%eax
	jmp	irq
_C_SYM( irqd ):
	pushl	%eax
	movl	$0x0d,%eax
	jmp	irq
_C_SYM( irqe ):
	pushl	%eax
	movl	$0x0e,%eax
	jmp	irq
_C_SYM( irqf ):
	pushl	%eax
	movl	$0x0f,%eax
	
	
irq:
	cli
	ENTER_SYSCALL

	movl	ORIG_EAX(%esp),%ebx
	movl	%ebx,EAX(%esp)

	movl	%esp,%edx
	pushl	%eax		# push the irq number
	pushl	%edx		# push pointer to stack frame
		
	call	_C_SYM( handle_irq )

	addl	$8,%esp
	
	EXIT_SYSCALL
/*	
_C_SYM( smp_schedule ):
	pushl	%eax
	movl	$0x10,%eax
	ENTER_SYSCALL

	movl	ORIG_EAX(%esp),%ebx
	movl	%ebx,EAX(%esp)

	movl	%esp,%edx
	pushl	%eax		# push the irq number
	pushl	%edx		# push pointer to stack frame
		
	call	_C_SYM( do_smp_schedule )

	addl	$8,%esp
	
	EXIT_SYSCALL
*/		
	
		
_C_SYM( exc0 ):
	pushl	$0	/* Fake error code */
	pushl	$_C_SYM( handle_divide_exception )
	jmp	error_code
_C_SYM( exc1 ):
	pushl	$1	/* Fake error code */
	pushl	$_C_SYM( handle_debug_exception )
	jmp	error_code
_C_SYM( exc3 ):
	pushl	$3	/* Fake error code */
	pushl	$_C_SYM( handle_debug_exception )
	jmp	error_code
_C_SYM( exc6 ):
	pushl	$0	/* Fake error code */
	pushl	$_C_SYM( handle_illegal_inst_exception )
	jmp	error_code
_C_SYM( exc7 ):
	pushl	$0	/* Fake error code */
	pushl	$_C_SYM( math_state_restore )
	jmp	error_code
		
_C_SYM( excd ):
	pushl	$_C_SYM( handle_general_protection )
	jmp	error_code
_C_SYM( exce ):
	pushl	$_C_SYM( handle_page_fault )
	jmp	error_code
	
_C_SYM( exc10 ):
	pushl	$0	/* Fake error code */
	pushl	$_C_SYM( handle_fpu_exception )
	jmp	error_code
_C_SYM( exc13 ):
	pushl	$0	/* Fake error code */
	pushl	$_C_SYM( handle_sse_exception )
	jmp	error_code

error_code:
	push	%fs
	push	%es
	push	%ds
	pushl	%eax
	xorl	%eax,%eax
	pushl	%ebp
	pushl	%edi
	pushl	%esi
	pushl	%edx
	decl	%eax			# eax = -1
	pushl	%ecx
	pushl	%ebx
	cld
	xorl	%ebx,%ebx		# zero ebx
	xchgl	%eax, ORIG_EAX(%esp)	# orig_eax (get the error code. )
	mov	%gs,%bx			# get the lower order bits of gs
	
	movl	%esp,%edx
	xchgl	%ebx, GS(%esp)		# get the address and save gs.
	pushl	%eax			# push the error code
	pushl	%edx			# push pointer to stack frame

	movl	$0x23,%edx
	mov	%dx,%ds
	mov	%dx,%es
	movl	$FS_PROCESSOR,%edx
	mov	%dx,%fs
	
#	movl	%db6,%edx
#	movl	%edx,dbgreg6(%eax)  # save current hardware debugging status
	call	*%ebx
	addl	$8,%esp
	jmp	ret_from_sys_call1


_C_SYM( exc2 ):            # Exceptions
	pushl	$0	# pseudo error code
	pushl	$0x02
	jmp	exc
_C_SYM( exc4 ):
	pushl	$0	# pseudo error code
	pushl	$0x04
	jmp	exc
_C_SYM( exc5 ):
	pushl	$0	# pseudo error code
	pushl	$0x05
	jmp	exc
_C_SYM( exc8 ):
	pushl	$0x08
	jmp	exc
_C_SYM( exc9 ):
	pushl	$0	# pseudo error code
	pushl	$0x09
	jmp	exc
_C_SYM( exca ):
	pushl	$0x0a
	jmp	exc
_C_SYM( excb ):
	pushl	$0x0b
	jmp	exc
_C_SYM( excc ):
	pushl	$0x0c
	jmp	exc
_C_SYM( exc11 ):
	pushl	$0x11
	jmp	exc
_C_SYM( exc12 ):
	pushl	$0	# pseudo error code
	pushl	$0x12
	jmp	exc
_C_SYM( unexp ):                                  # Unexpected interrupt
	push	$0	# pseudo error code
        pushl	$0xff
exc:
	push	%fs
	push	%es
	push	%ds
	pushl	%eax
	xorl	%eax,%eax
	pushl	%ebp
	pushl	%edi
	pushl	%esi
	pushl	%edx
	decl	%eax			# eax = -1
	pushl	%ecx
	pushl	%ebx
	cld
	xorl	%ebx,%ebx		# zero ebx
	xchgl	%eax, ORIG_EAX(%esp)	# orig_eax (get the error code. )
	mov	%gs,%bx			# get the lower order bits of gs
	
	movl	%esp,%edx
	xchgl	%ebx, GS(%esp)		# get the exception number and save gs.
	pushl	%eax			# push the error code
	pushl	%ebx			# push the exception number
	pushl	%edx			# push pointer to stack frame

	movl	$0x23,%edx
	mov	%dx,%ds
	mov	%dx,%es
	movl	$FS_PROCESSOR,%edx
	mov	%dx,%fs
	
#	movl	%db6,%edx
#	movl	%edx,dbgreg6(%eax)  # save current hardware debugging status
	call	_C_SYM( ExceptionHand )
	addl	$12,%esp
	jmp	ret_from_sys_call1


/*
 * System calls that read or change the saved registers get a pointer to
 * the stack frame. Inside the call from SysCallEntry the frame lies just
 * above the return address.
 */
#define	SYSCALL_WITH_REGS( name, func )	\
name:				\
	leal	4(%esp),%eax;	\
	pushl	%eax;		\
	call	_C_SYM( func );	\
	addl	$4,%esp;	\
	ret

/*
 * Calls that the kernel makes itself and that need the saved registers as
 * a system call has them. FRAME_CALL() in <inc/frame_call.h> makes them.
 */
#define	FRAME_CALL_ENTRY( name, func )	\
	.global	name;		\
name:				\
	pushl	$-1 /* orig_eax */;	\
	ENTER_SYSCALL		\
	movl	%esp,%edx;	\
	pushl	%edx;		\
	call	_C_SYM( func );	\
	addl	$4,%esp;	\
	movl	%eax,EAX(%esp);	\
	jmp	ret_from_sys_call1

FRAME_CALL_ENTRY( _frame_fork, kernel_fork )
FRAME_CALL_ENTRY( _frame_execve, sys_execve )
FRAME_CALL_ENTRY( _frame_call_v86, sys_call_v86 )

	.global	_sys_execve	/* these are in the table of linux_calls.c */
	.global	_sys_Fork
SYSCALL_WITH_REGS( _sys_execve, sys_execve )
SYSCALL_WITH_REGS( _sys_Fork, sys_Fork )
	.global	_sys_linux_sigreturn
	.global	_sys_linux_rt_sigreturn
SYSCALL_WITH_REGS( _sys_linux_sigreturn, sys_linux_sigreturn )
SYSCALL_WITH_REGS( _sys_linux_rt_sigreturn, sys_linux_rt_sigreturn )
	.global	_sys_linux_sigaltstack
SYSCALL_WITH_REGS( _sys_linux_sigaltstack, sys_linux_sigaltstack )
	.global	_sys_linux_clone
SYSCALL_WITH_REGS( _sys_linux_clone, sys_linux_clone )
	.global	_sys_linux_vfork
SYSCALL_WITH_REGS( _sys_linux_vfork, sys_linux_vfork )
