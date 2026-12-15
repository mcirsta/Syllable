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

#include <kernel/types.h>
#include <kernel/threads.h>
#include <kernel/kdebug.h>
#include <kernel/time.h>
#include <kernel/strace.h>
#include <kernel/spinlock.h>
#include <kernel/pgroups.h>
#include <kernel/stdlib.h>
#include <kernel/malloc.h>
#include <kernel/schedule.h>
#include <atheos/syscall.h>
#include <atheos/sigcontext.h>
#include <posix/errno.h>
#include <posix/wait.h>
#include <macros.h>

#include <inc/scheduler.h>
#include <inc/ptrace.h>
#include <inc/sysbase.h>
#include <inc/areas.h>

static const unsigned long _BLOCKABLE = ~( (1L << (SIGKILL - 1)) | (1L << (SIGSTOP - 1)) );

/* POSIX timers */
typedef struct _TimerNode TimerNode_s;
struct _TimerNode
{
	TimerNode_s *psNext;
	TimerNode_s *psPrev;
	uint64 nTimeOut;
	thread_id hThread;
	int nWhich;
	struct kernel_itimerval sValue;
};

static TimerNode_s *g_psFirstTimerNode = NULL;

SPIN_LOCK( g_sTimerListSpinLock, "timer_list_slock" );


extern int save_i387( struct _fpstate *buf );
extern void restore_i387( struct _fpstate *buf );

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/
#if 0
void signal_parent( Thread_s *psThread )
{
	if ( -1 != psThread->tr_hParent )
	{
		sys_kill( psThread->tr_hParent, SIGCHLD );
	}
}
#endif

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/
#if 0
void EnterSyscall( int dummy )
{
	Thread_s *psThread = CURRENT_THREAD;
	SysCallRegs_s *psRegs = ( SysCallRegs_s * ) & dummy;

	if ( NULL != psThread )
	{
//    psThread->tr_nSysCallCount++;
		psThread->tr_nLastCS = psRegs->cs;
		psThread->tr_pLastEIP = ( void * )psRegs->eip;
	}
}
#endif

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/
#if 0
void ExitSyscall( int dummy )
{
	Thread_s *psThread = CURRENT_THREAD;
	SysCallRegs_s *psRegs = ( SysCallRegs_s * ) & dummy;

	if ( psRegs->cs == 0x13 && ( psRegs->eflags & EFLG_IF ) == 0 && psRegs->orig_eax >= 0 )
	{
		printk( "PANIC : return from syscall with interrupts disabled!! I turn them on again.\n" );
		psRegs->eflags |= EFLG_IF;
		psThread->tr_nSysTraceMask = SYSC_GROUP_ALL;	/* Temporary strace (this function only) */
	}
}
#endif

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

int is_signal_pending( void )
{
	Thread_s *psThread = CURRENT_THREAD;

	if ( psThread->tr_sSigPend.__val[0] & ~psThread->tr_sSigBlock.__val[0] ||
	     psThread->tr_sSigPend.__val[1] & ~psThread->tr_sSigBlock.__val[1] )
	{
		return ( 1 );
	}
	else
	{
		return ( 0 );
	}
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

int get_signal_mode( int nSigNum )
{
	Thread_s *psThread = CURRENT_THREAD;

	if ( nSigNum < 1 || nSigNum > _NSIG )
	{
		return ( -EINVAL );
	}

	if ( sigismember( &psThread->tr_sSigBlock, nSigNum ) )
	{
		return ( SIG_BLOCKED );
	}
	else
	{
		SigAction_s *psHandler = &psThread->tr_apsSigHandlers[nSigNum - 1];

		if ( SIG_DFL == psHandler->sa_handler )
		{
			return ( SIG_DEFAULT );
		}
		else if ( SIG_IGN == psHandler->sa_handler )
		{
			return ( SIG_IGNORED );
		}
		else
		{
			return ( SIG_HANDLED );
		}
	}
}

/*
 * Signal frames of the Linux-shaped calls. They are those of Linux for i386:
 * the handler finds the return address, the signal number and, with
 * SA_SIGINFO, pointers to a siginfo_t and a ucontext_t. The return address
 * is the restorer of the C library, which calls sigreturn() or
 * rt_sigreturn().
 */
enum
{
	SIG_CONTEXT_WORDS = 22,		/* struct sigcontext of Linux */
	SIG_FPU_WORDS = 156,		/* FPUState_s */
	SIG_INFO_WORDS = 32,		/* siginfo_t */
	SIG_FRAME_CONTEXT = 2,		/* frame without SA_SIGINFO: return address, signal number, context, */
	SIG_FRAME_MASK2 = 24,		/* second word of the mask */
	SIG_FRAME_WORDS = 25,
	SIG_RT_FRAME_INFO = 4,		/* with SA_SIGINFO: return address, signal number, two pointers, siginfo_t, */
	SIG_RT_FRAME_UCONTEXT = 36,	/* ucontext_t: flags, link, stack (3 words), */
	SIG_RT_FRAME_CONTEXT = 41,	/* context, */
	SIG_RT_FRAME_MASK = 63,		/* mask (2 words) */
	SIG_RT_FRAME_WORDS = 65,
	LINUX_SA_RESTORER = 0x04000000,
	LINUX_SS_ONSTACK = 1,
	LINUX_SS_DISABLE = 2,
	LINUX_MINSIGSTKSZ = 2048
};

/** The stack that sigaltstack() set, as Linux passes it */
struct linux_stack
{
	uint32 ss_sp;
	int ss_flags;
	uint32 ss_size;
};

static bool on_alt_stack( Thread_s *psThread, uint32 nStackPointer )
{
	return ( nStackPointer > psThread->tr_nAltStack && nStackPointer - psThread->tr_nAltStack <= psThread->tr_nAltStackSize );
}

/** Where the frame of a handler goes: below the stack pointer, or on the alternate stack. */
static uint32 signal_stack( Thread_s *psThread, SysCallRegs_s *psRegs, SigAction_s *psHandler )
{
	if ( ( psHandler->sa_flags & SA_STACK ) && psThread->tr_nAltStackSize != 0 && on_alt_stack( psThread, psRegs->oldesp ) == false )
	{
		return ( psThread->tr_nAltStack + psThread->tr_nAltStackSize );
	}
	return ( psRegs->oldesp );
}

/** sigaltstack() of the Linux-shaped calls. */
int sys_linux_sigaltstack( SysCallRegs_s *psRegs )
{
	Thread_s *psThread = CURRENT_THREAD;
	const struct linux_stack *psUserNew = ( const struct linux_stack * )psRegs->ebx;
	struct linux_stack *psUserOld = ( struct linux_stack * )psRegs->ecx;
	bool bOnStack = on_alt_stack( psThread, psRegs->oldesp );
	struct linux_stack sNew;
	struct linux_stack sOld;

	sOld.ss_sp = psThread->tr_nAltStack;
	sOld.ss_size = psThread->tr_nAltStackSize;
	sOld.ss_flags = ( sOld.ss_size == 0 ) ? LINUX_SS_DISABLE : ( bOnStack ? LINUX_SS_ONSTACK : 0 );

	if ( psUserNew != NULL )
	{
		if ( memcpy_from_user( &sNew, psUserNew, sizeof( sNew ) ) < 0 )
		{
			return ( -EFAULT );
		}
		if ( bOnStack )
		{
			return ( -EPERM );
		}
		if ( sNew.ss_flags == LINUX_SS_DISABLE )
		{
			sNew.ss_sp = 0;
			sNew.ss_size = 0;
		}
		else if ( sNew.ss_flags != 0 )
		{
			return ( -EINVAL );
		}
		else if ( sNew.ss_size < LINUX_MINSIGSTKSZ )
		{
			return ( -ENOMEM );
		}
	}
	if ( psUserOld != NULL && memcpy_to_user( psUserOld, &sOld, sizeof( sOld ) ) < 0 )
	{
		return ( -EFAULT );
	}
	if ( psUserNew != NULL )
	{
		psThread->tr_nAltStack = sNew.ss_sp;
		psThread->tr_nAltStackSize = sNew.ss_size;
	}
	return ( 0 );
}

/* The flags that a program may change itself */
#define EFLG_USER	( EFLG_CARRY | EFLG_PARITY | EFLG_AUX_CARRY | EFLG_ZERO | EFLG_SIGN | EFLG_TRAP | EFLG_DF | EFLG_OF | EFLG_AC )

static void add_linux_sig_frame( SysCallRegs_s *psRegs, SigAction_s *psHandler, int nSigNum, sigset_t sOldBlockMask )
{
	Thread_s *psThread = CURRENT_THREAD;
	uint32 nStackTop = signal_stack( psThread, psRegs, psHandler );
	uint32 nStack = nStackTop;
	uint32 *pFpuState;
	uint32 *pFrame;
	uint32 *pContext;
	bool bInfo = ( psHandler->sa_flags & SA_SIGINFO ) != 0;

	nStack -= SIG_FPU_WORDS * 4;
	pFpuState = ( uint32 * )nStack;
	nStack -= ( bInfo ? SIG_RT_FRAME_WORDS : SIG_FRAME_WORDS ) * 4;
	nStack = ( ( nStack + 4 ) & ~15 ) - 4;	/* the stack is aligned to 16 bytes where the handler is called */
	pFrame = ( uint32 * )nStack;

	if ( ( psHandler->sa_flags & LINUX_SA_RESTORER ) == 0 || psHandler->sa_restorer == NULL
	     || verify_mem_area( pFrame, nStackTop - nStack, true ) < 0 )
	{
		printk( "Signal %d: no room for the signal frame at %08x, or no restorer\n", nSigNum, nStack );
		do_exit( SIGSEGV );
	}
	memset( pFrame, 0, nStackTop - nStack );

	pFrame[0] = ( uint32 )psHandler->sa_restorer;
	pFrame[1] = nSigNum;
	if ( bInfo )
	{
		pFrame[2] = ( uint32 )&pFrame[SIG_RT_FRAME_INFO];
		pFrame[3] = ( uint32 )&pFrame[SIG_RT_FRAME_UCONTEXT];
		pFrame[SIG_RT_FRAME_INFO] = nSigNum;	/* si_signo; si_errno is 0 */
		if ( nSigNum <= SIGINFO_COUNT )
		{
			SigInfo_s *psInfo = &psThread->tr_asSigInfo[nSigNum - 1];

			pFrame[SIG_RT_FRAME_INFO + 2] = psInfo->si_nCode;
			if ( nSigNum == SIGCHLD || psInfo->si_nCode == SI_USER )
			{
				pFrame[SIG_RT_FRAME_INFO + 3] = psInfo->si_hSender;	/* si_pid */
				pFrame[SIG_RT_FRAME_INFO + 4] = psInfo->si_nUid;	/* si_uid */
				pFrame[SIG_RT_FRAME_INFO + 5] = psInfo->si_nValue;	/* si_status */
			}
			else
			{
				pFrame[SIG_RT_FRAME_INFO + 3] = psInfo->si_nValue;	/* si_addr */
			}
		}
		pFrame[SIG_RT_FRAME_UCONTEXT + 2] = psThread->tr_nAltStack;
		pFrame[SIG_RT_FRAME_UCONTEXT + 3] = ( psThread->tr_nAltStackSize == 0 ) ? LINUX_SS_DISABLE : ( on_alt_stack( psThread, psRegs->oldesp ) ? LINUX_SS_ONSTACK : 0 );
		pFrame[SIG_RT_FRAME_UCONTEXT + 4] = psThread->tr_nAltStackSize;
		pFrame[SIG_RT_FRAME_MASK] = sOldBlockMask.__val[0];
		pFrame[SIG_RT_FRAME_MASK + 1] = sOldBlockMask.__val[1];
		pContext = &pFrame[SIG_RT_FRAME_CONTEXT];
	}
	else
	{
		pFrame[SIG_FRAME_MASK2] = sOldBlockMask.__val[1];
		pContext = &pFrame[SIG_FRAME_CONTEXT];
	}
	pContext[0] = psRegs->gs;
	pContext[1] = psRegs->fs;
	pContext[2] = psRegs->es;
	pContext[3] = psRegs->ds;
	pContext[4] = psRegs->edi;
	pContext[5] = psRegs->esi;
	pContext[6] = psRegs->ebp;
	pContext[7] = psRegs->oldesp;
	pContext[8] = psRegs->ebx;
	pContext[9] = psRegs->edx;
	pContext[10] = psRegs->ecx;
	pContext[11] = psRegs->eax;
	pContext[12] = 0;		/* trap number */
	pContext[13] = 0;		/* error code */
	pContext[14] = psRegs->eip;
	pContext[15] = psRegs->cs;
	pContext[16] = psRegs->eflags;
	pContext[17] = psRegs->oldesp;
	pContext[18] = psRegs->oldss;
	pContext[19] = ( save_i387( ( struct _fpstate * )pFpuState ) != 0 ) ? ( uint32 )pFpuState : 0;
	pContext[20] = sOldBlockMask.__val[0];
	pContext[21] = psThread->tr_nCR2;

	psRegs->oldesp = nStack;
	psRegs->eip = ( uint32 )psHandler->sa_handler;
	psRegs->eflags &= ~( EFLG_DF | EFLG_TRAP );
}

/*
 * Returns from a handler to the context at pUserContext with the signal
 * mask sMask. The segment registers and the flags that belong to the kernel
 * are not taken from the frame, which the program can write.
 */
static int restore_linux_context( SysCallRegs_s *psRegs, const uint32 *pUserContext, sigset_t sMask )
{
	Thread_s *psThread = CURRENT_THREAD;
	uint32 anContext[SIG_CONTEXT_WORDS];

	if ( memcpy_from_user( anContext, pUserContext, sizeof( anContext ) ) < 0
	     || ( anContext[19] != 0 && verify_mem_area( ( void * )anContext[19], SIG_FPU_WORDS * 4, false ) < 0 ) )
	{
		printk( "Return from a signal handler: bad frame at %p\n", pUserContext );
		do_exit( SIGSEGV );
	}
	psThread->tr_sSigBlock.__val[0] = sMask.__val[0] & _BLOCKABLE;
	psThread->tr_sSigBlock.__val[1] = sMask.__val[1];
	psThread->tr_nCR2 = anContext[21];

	psRegs->edi = anContext[4];
	psRegs->esi = anContext[5];
	psRegs->ebp = anContext[6];
	psRegs->oldesp = anContext[7];
	psRegs->ebx = anContext[8];
	psRegs->edx = anContext[9];
	psRegs->ecx = anContext[10];
	psRegs->eip = anContext[14];
	psRegs->eflags = ( psRegs->eflags & ~EFLG_USER ) | ( anContext[16] & EFLG_USER );
	if ( anContext[19] != 0 )
	{
		restore_i387( ( struct _fpstate * )anContext[19] );
	}
	psRegs->orig_eax = -1;	/* Disable syscall checks */
	return ( anContext[11] );
}

/** sigreturn(): called by the restorer after it removed the return address and the signal number. */
int sys_linux_sigreturn( SysCallRegs_s *psRegs )
{
	uint32 *pFrame = ( uint32 * )( psRegs->oldesp - 8 );
	sigset_t sMask;

	if ( memcpy_from_user( &sMask.__val[0], &pFrame[SIG_FRAME_CONTEXT + 20], 4 ) < 0
	     || memcpy_from_user( &sMask.__val[1], &pFrame[SIG_FRAME_MASK2], 4 ) < 0 )
	{
		do_exit( SIGSEGV );
	}
	return ( restore_linux_context( psRegs, &pFrame[SIG_FRAME_CONTEXT], sMask ) );
}

/** rt_sigreturn(): called by the restorer after it removed the return address. */
int sys_linux_rt_sigreturn( SysCallRegs_s *psRegs )
{
	uint32 *pFrame = ( uint32 * )( psRegs->oldesp - 4 );
	sigset_t sMask;

	if ( memcpy_from_user( &sMask, &pFrame[SIG_RT_FRAME_MASK], sizeof( sMask ) ) < 0 )
	{
		do_exit( SIGSEGV );
	}
	return ( restore_linux_context( psRegs, &pFrame[SIG_RT_FRAME_CONTEXT], sMask ) );
}

/*
 * POSIX 3.3.1.3:
 *  "Setting a signal action to SIG_IGN for a signal that is pending
 *   shall cause the pending signal to be discarded, whether or not
 *   it is blocked."
 *
 *  "Setting a signal action to SIG_DFL for a signal that is pending
 *   and whose default action is to ignore the signal (for example,
 *   SIGCHLD), shall cause the pending signal to be discarded, whether
 *   or not it is blocked"
 *
 * Note the silly behaviour of SIGCHLD: SIG_IGN means that the signal
 * isn't actually ignored, but does automatic child reaping, while
 * SIG_DFL is explicitly said by POSIX to force the signal to be ignored..
 */

int sys_sig_return( SysCallRegs_s *psRegs )
{
	Thread_s *psThread = CURRENT_THREAD;
	SigContext_s sContext;

	memcpy( &sContext, ( void * )psRegs->oldesp, sizeof( sContext ) );

	psThread->tr_sSigBlock.__val[0]	= sContext.oldmask & _BLOCKABLE;
	psThread->tr_sSigBlock.__val[1]	= sContext.oldmask2;
	psThread->tr_nCR2 = sContext.cr2;

	/* The program can write the frame: the segment registers and the
	 * flags that belong to the kernel are not taken from it. */
	psRegs->eip = sContext.eip;
	psRegs->ecx = sContext.ecx;
	psRegs->edx = sContext.edx;
	psRegs->oldesp = sContext.esp;
	psRegs->ebp = sContext.ebp;
	psRegs->edi = sContext.edi;
	psRegs->esi = sContext.esi;

	if ( sContext.fpstate )
		restore_i387( sContext.fpstate );

	psRegs->eflags = ( psRegs->eflags & ~EFLG_USER ) | ( sContext.eflags & EFLG_USER );

	psRegs->orig_eax = -1;	/* Disable syscall checks */

	return ( sContext.eax );
}

/*****************************************************************************
 * NAME:
 * DESC:
 *	Set up a signal frame. Make the stack look the way iBCS2 expects
 *	it to look.
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

void AddSigHandlerFrame( Thread_s *psThread, SysCallRegs_s * psRegs, SigAction_s * psHandler, int nSigNum, sigset_t sOldBlockMask )
{
	uint32 *pStack = ( uint32 * )signal_stack( psThread, psRegs, psHandler );
	uint32 *pCode;
	uint32 *pFpuState;
	uint32 *pSigInfo;	// pointer to siginfo_t on stack
	uint32 *pStackTop;	// top of stack after parameters pushed

	if ( psThread->tr_psProcess->pr_bLinuxCalls )
	{
		add_linux_sig_frame( psRegs, psHandler, nSigNum, sOldBlockMask );
		return;
	}

	pStack -= (23 + 3 + 156);    // SigContext_s + trampoline + FPUState_s
	pStackTop = pStack - 2;		// return trampoline and signal number
	
	

	if ( psHandler->sa_flags & SA_SIGINFO )
	{
		pStack -= 32;			// size of siginfo_t struct
		pStackTop = pStack - 9;		// 2nd and 3rd arg and ucontext
		pCode = pStack + 22;
		pSigInfo = pStack + 181;	// siginfo_t struct
		verify_mem_area( pStackTop, PAGE_SIZE, true );
		pStackTop[0] = ( uint32 )pCode;	// return trampoline address
		pStackTop[1] = nSigNum;
		pStackTop[2] = ( uint32 )pSigInfo;
		pStackTop[3] = ( uint32 )(&pStackTop[4]);
		pStackTop[4] = 0x0;		// uc_flags
		pStackTop[5] = 0x0;		// uc_link
		pStackTop[6] = 0x0;		// stack_t.ss_sp
		pStackTop[7] = 0x0;		// stack_t.ss_size
		pStackTop[8] = 0x0;		// stack_t.ss_flags
		pSigInfo[0]  = nSigNum;		// si_signo
		pSigInfo[1]  = 0x0;		// si_errno
		pSigInfo[2]  = 0x0;		// si_code
		// TODO fill in the rest of siginfo for different signals
	}
	else
	{
		pStackTop = pStack - 2;		// return trampoline and signal
		verify_mem_area( pStackTop, PAGE_SIZE, true );
		pCode = pStack + 22;
		pStackTop[0] = ( uint32 )( &pCode[1] );	// only pop 1 arg
		pStackTop[1] = nSigNum;
	}

	pFpuState = pStack + 25;

	pStack[0] = psRegs->gs;
	pStack[1] = psRegs->fs;
	pStack[2] = psRegs->es;
	pStack[3] = psRegs->ds;
	pStack[4] = psRegs->edi;
	pStack[5] = psRegs->esi;
	pStack[6] = psRegs->ebp;
	pStack[7] = psRegs->oldesp;
	pStack[8] = psRegs->ebx;
	pStack[9] = psRegs->edx;
	pStack[10] = psRegs->ecx;
	pStack[11] = psRegs->eax;
	pStack[12] = nSigNum;
	pStack[13] = 0;			// error code
	pStack[14] = psRegs->eip;
	pStack[15] = psRegs->cs;
	pStack[16] = psRegs->eflags;
	pStack[17] = psRegs->oldesp;
	pStack[18] = psRegs->oldss;
	pStack[19] = ( uint32 )pFpuState;
	pStack[20] = sOldBlockMask.__val[0];
	pStack[21] = CURRENT_THREAD->tr_nCR2;
	pStack[22] = sOldBlockMask.__val[1];

	pCode[0] = 0x1cc48390;	/* add $0x1c,%esp */
	pCode[1] = 0x0000b858;	/* popl %eax ; movl $,%eax */
	pCode[2] = 0x80cd0000;	/* int $0x80 */
	( ( uint32 * )( ( ( uintptr_t )pCode ) + 6 ) )[0] = __NR_sig_return;

	if ( save_i387( (struct _fpstate * )pFpuState ) == 0 )
	{
		pStack[19] = 0;		// FPU hasn't been used
	}

	psRegs->oldesp = ( uint32 )pStackTop;
	psRegs->eip = ( uint32 )psHandler->sa_handler;
/*
  psRegs->cs = 0x10;
  psRegs->oldss = 0x20;
  psRegs->ds = 0x20;
  psRegs->es = 0x20;
  psRegs->fs = 0x20;
  psRegs->gs = 0x20;
  */
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

static void handle_signal( int nSigNum, SigAction_s * psHandler, SysCallRegs_s * psRegs, sigset_t sOldBlockMask )
{
	Thread_s *psThread = CURRENT_THREAD;

	/* are we from a system call? */
	if ( psRegs->orig_eax >= 0 )
	{
		/* If so, check system call restarting.. */
		switch ( psRegs->eax )
		{
		case -ERESTARTNOHAND:
			psRegs->eax = -EINTR;
			break;

		case -EINTR:
		case -ERESTARTSYS:
			if ( !( psHandler->sa_flags & SA_RESTART ) )
			{
				psRegs->eax = -EINTR;
				break;
			}
			/* fallthrough */
		case -ERESTARTNOINTR:

/*				printk( "handle_signal() : Restart syscall %d after sig %d\n", psRegs->orig_eax, nSigNum ); */
			psRegs->eax = psRegs->orig_eax;
			psRegs->eip -= 2;

			kassertw( 0x80cd == *( ( uint16 * )psRegs->eip ) );	/* int 0x80 */
			break;
		}
	}

	AddSigHandlerFrame( psThread, psRegs, psHandler, nSigNum, sOldBlockMask );

	if ( psHandler->sa_flags & SA_ONESHOT )
	{
		psHandler->sa_handler = SIG_DFL;
	}

	if ( !( psHandler->sa_flags & SA_NOMASK ) )
	{
		sigaddset( &psThread->tr_sSigBlock, nSigNum );
		sigorset( &psThread->tr_sSigBlock, &psThread->tr_sSigBlock, &psHandler->sa_mask );
		psThread->tr_sSigBlock.__val[0]	&= _BLOCKABLE;
	}
}

void handle_signal_ptrace( Thread_s *psThread, SysCallRegs_s *psRegs )
{
	uint64 nSignals;
	uint32 nSigNum = 0;

	if ( atomic_read( &psThread->tr_nPTraceFlags ) & PT_ALLOW_SIGNAL )
	{
		atomic_and( &psThread->tr_nPTraceFlags, ~PT_ALLOW_SIGNAL );
		return;
	}

	// copy signal mask into a single 64-bit variable
	nSignals = psThread->tr_sSigPend.__val[0] |
		( ( uint64_t ) psThread->tr_sSigPend.__val[1] << 32 );

	if ( nSignals & ( 1 << (SIGKILL - 1) ) )
		return;

	while ( !( nSignals & ( 1 << nSigNum ) ) )
		nSigNum++;
	sigemptyset( &psThread->tr_sSigPend );
	psThread->tr_nExitCode = nSigNum + 1;
	psThread->tr_psPTraceRegs = psRegs;

	printk( "ptraced thread received signal, stopping...\n" );
	stop_thread( true );  // does not return, will reschedule
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

/* psRegs is NULL when a kernel thread calls this itself. It has no
 * user-mode stack frame, so only the default actions apply to it.
 */
int handle_signals( SysCallRegs_s *psRegs )
{
	Thread_s *psThread = CURRENT_THREAD;
	Process_s *psProc = psThread->tr_psProcess;
	sigset_t sOldBlockMask = psThread->tr_sSigBlock;
	bool bRestoreMask = false;

	if ( psRegs != NULL && ( psRegs->eflags & EFLG_VM ) )
	{
		return ( -EBUSY );
	}

	if ( NULL == psThread )
	{
		return ( -EINVAL );
	}
	for( int i = 0; i < MAX_CPU_COUNT; i++ )
	{
		if( g_asProcessorDescs[i].pi_bIsRunning && g_asProcessorDescs[i].pi_psIdleThread->tr_hThreadID == psThread->tr_hThreadID )
			return ( -EINVAL );	/* Dont do anything silly with the idle thread */
	}
	if ( psThread->tr_bRestoreSigMask )
	{
		/* After sigsuspend(): a handler returns to the mask from before the call */
		sOldBlockMask = psThread->tr_sSigSaved;
		psThread->tr_bRestoreSigMask = false;
		bRestoreMask = true;
	}
	if ( is_signal_pending() )
	{
		// If the current thread is being ptraced, we might need to stop it.
		if ( psRegs != NULL && ( atomic_read( &psThread->tr_nPTraceFlags ) & PT_PTRACED ) )
			handle_signal_ptrace( psThread, psRegs );

		// copy signal mask into a 64-bit variable
		uint64_t nSigMask = ( psThread->tr_sSigPend.__val[0] & ( ~psThread->tr_sSigBlock.__val[0] ) ) |
			( ( uint64_t )( psThread->tr_sSigPend.__val[1] & ( ~psThread->tr_sSigBlock.__val[1] ) ) << 32 );
		for ( int i = 0; i < _NSIG; ++i )
		{
			if ( nSigMask & 0x01 )
			{
				int nSigNum = i + 1;
				SigAction_s *psHandler = &psThread->tr_apsSigHandlers[i];

				nSigMask >>= 1;

				sigdelset( &psThread->tr_sSigPend, nSigNum );

				if ( SIG_IGN == psHandler->sa_handler )
				{
					if ( nSigNum != SIGCHLD )
					{
						continue;
					}
					else
					{
						/* Ignoring SIGCHLD means that we should do automatic zombie cleaning */
						while ( sys_waitpid( -1, NULL, WNOHANG ) > 0 )
							/* EMPTY */ ;
						continue;
					}
				}

				if ( SIG_DFL == psHandler->sa_handler )
				{
					switch ( nSigNum )
					{
					case SIGCONT:
					case SIGCHLD:
					case SIGWINCH:
						continue;

					case SIGTSTP:
					case SIGTTIN:
					case SIGTTOU:
						if ( is_orphaned_pgrp( psProc->pr_hPGroupID ) )
						{
							printk( "handle_signals() reject signal %d. pgroup is orphaned\n", nSigNum );
							continue;
						}

/*		continue; */
					case SIGSTOP:
						printk( "Halted by signal %d\n", nSigNum );
						psThread->tr_nExitCode = nSigNum;
						{
							/* It sleeps: on the way back from an
							   interrupt, interrupts are off */
							uint32 nFlg = get_cpu_flags();

							sti();
							stop_thread( ( psThread->tr_apsSigHandlers[SIGCHLD - 1].sa_flags & SA_NOCLDSTOP ) == 0 );
							put_cpu_flags( nFlg );
						}
						/* Continued. Signals have come while the thread was stopped,
						 * so look at all of them again.
						 */
						nSigMask = ( psThread->tr_sSigPend.__val[0] & ( ~psThread->tr_sSigBlock.__val[0] ) ) |
							( ( uint64_t )( psThread->tr_sSigPend.__val[1] & ( ~psThread->tr_sSigBlock.__val[1] ) ) << 32 );
						i = -1;
						continue;

					case SIGQUIT:
					case SIGILL:
					case SIGTRAP:
					case SIGABRT:
					case SIGFPE:
					case SIGSEGV:
						/* Core dump */
						nSigNum |= 0x80;
						/* fall through */
						if ( psRegs != NULL )
						{
							trace_stack( psRegs->eip, ( uint32 * )psRegs->ebp );
						}
						printk( "Killed by signal %d\n", i + 1 );
					case SIGKILL:

					default:

/*		current->signal |= _S(signr & 0x7f);
		current->flags |= PF_SIGNALED;
		*/
//      psThread->tr_nExitCode = nSigNum;
						/* A signal that ends one thread of a Linux program ends
						 * the program, and is what its parent is told.
						 */
						if ( psThread->tr_psProcess->pr_bLinuxCalls && psThread->tr_psProcess->pr_bExitGroup == false &&
						     atomic_read( &psThread->tr_psProcess->pr_nLivingThreadCount ) > 1 )
						{
							psThread->tr_psProcess->pr_nExitGroupCode = nSigNum;
							psThread->tr_psProcess->pr_bExitGroup = true;
							sys_kill_proc( psThread->tr_psProcess->tc_hProcID, SIGKILL );
						}
						/* do_exit() waits for locks: on the way back
						   from an interrupt, interrupts are off, as
						   Linux has them on before it ends a task */
						sti();
						if ( psThread->tr_psProcess->pr_bLinuxCalls )
						{
							/* the others were sent SIGKILL, above or
							   by the thread that ended the program */
							wait_for_other_threads( true );
						}
						do_exit( nSigNum );
					}
				}
				if ( nSigNum == SIGCHLD && psHandler->sa_flags & SA_NOCLDWAIT )
				{
					while ( sys_waitpid( -1, NULL, WNOHANG ) > 0 )
						/* EMPTY */ ;
				}
				else if ( psRegs != NULL )
				{
					handle_signal( nSigNum, psHandler, psRegs, sOldBlockMask );
					return ( 1 );
				}
			}
			else
			{
				nSigMask >>= 1;
			}
		}
	}

	if ( bRestoreMask )
	{
		psThread->tr_sSigBlock = sOldBlockMask;	/* no handler was called */
	}

	/* are we from a system call? */
	if ( psRegs != NULL && psRegs->orig_eax >= 0 )
	{
		/* If so, check system call restarting.. */
		switch ( psRegs->eax )
		{
		case -ERESTARTNOHAND:
		case -EINTR:
		case -ERESTARTSYS:
		case -ERESTARTNOINTR:
			psRegs->eax = psRegs->orig_eax;
			psRegs->eip -= 2;
			kassertw( 0x80cd == *( ( uint16 * )psRegs->eip ) );	/* int 0x80 */
			break;
		}
	}
	return ( 0 );
}

/**
 * What a timer counts: ITIMER_REAL the time since the system started,
 * ITIMER_PROF the time its thread has run, ITIMER_VIRTUAL the part of that
 * outside the kernel.
 */
static bigtime_t timer_clock( int nWhich, Thread_s *psThread, bigtime_t nRealTime )
{
	if ( nWhich == ITIMER_REAL )
	{
		return ( nRealTime );
	}
	if ( nWhich == ITIMER_VIRTUAL )
	{
		return ( psThread->tr_nCPUTime - psThread->tr_nSysTime );
	}
	return ( psThread->tr_nCPUTime );
}

static bigtime_t timeval_to_micros( const struct kernel_timeval *psTime )
{
	return ( ( bigtime_t ) psTime->tv_sec * 1000000 + psTime->tv_usec );
}

/** Takes a timer off the list. The caller holds g_sTimerListSpinLock. */
static void unlink_timer( TimerNode_s *psNode )
{
	if ( psNode->psNext != NULL )
	{
		psNode->psNext->psPrev = psNode->psPrev;
	}
	if ( psNode->psPrev != NULL )
	{
		psNode->psPrev->psNext = psNode->psNext;
	}
	else
	{
		g_psFirstTimerNode = psNode->psNext;
	}
}

/**
 * Stops a timer of the calling thread.
 * \param psOld if the timer was running: the time that was left and its
 *     interval. Else zero.
 * \return true if the timer was running.
 */
static bool remove_timer( int nWhich, struct kernel_itimerval *psOld )
{
	Thread_s *psThread = CURRENT_THREAD;
	TimerNode_s *psNode;
	bigtime_t nLeft;
	int nOldFlags;

	memset( psOld, 0, sizeof( *psOld ) );

	nOldFlags = spinlock_disable( &g_sTimerListSpinLock );
	for ( psNode = g_psFirstTimerNode; psNode != NULL; psNode = psNode->psNext )
	{
		if ( psNode->hThread == psThread->tr_hThreadID && psNode->nWhich == nWhich )
		{
			unlink_timer( psNode );
			break;
		}
	}
	spinunlock_enable( &g_sTimerListSpinLock, nOldFlags );

	if ( psNode == NULL )
	{
		return ( false );
	}
	/* a timer that is due but has not been seen yet still has time left */
	nLeft = ( bigtime_t ) psNode->nTimeOut - timer_clock( nWhich, psThread, get_system_time() );
	if ( nLeft < 1 )
	{
		nLeft = 1;
	}
	psOld->it_value.tv_sec = nLeft / 1000000;
	psOld->it_value.tv_usec = nLeft % 1000000;
	psOld->it_interval = psNode->sValue.it_interval;
	kfree( psNode );
	return ( true );
}

/** Starts a timer of the calling thread, which has none of this kind. */
static status_t insert_timer( int nWhich, const struct kernel_itimerval *psValue )
{
	Thread_s *psThread = CURRENT_THREAD;
	TimerNode_s *psNode;
	int nOldFlags;

	psNode = kmalloc( sizeof( TimerNode_s ), MEMF_KERNEL | MEMF_OKTOFAIL );
	if ( psNode == NULL )
	{
		return ( -ENOMEM );
	}
	psNode->sValue = *psValue;
	psNode->nTimeOut = timer_clock( nWhich, psThread, get_system_time() ) + timeval_to_micros( &psValue->it_value );
	psNode->hThread = psThread->tr_hThreadID;
	psNode->nWhich = nWhich;
	psNode->psPrev = NULL;

	nOldFlags = spinlock_disable( &g_sTimerListSpinLock );
	psNode->psNext = g_psFirstTimerNode;
	if ( g_psFirstTimerNode != NULL )
	{
		g_psFirstTimerNode->psPrev = psNode;
	}
	g_psFirstTimerNode = psNode;
	spinunlock_enable( &g_sTimerListSpinLock, nOldFlags );
	return ( 0 );
}

/** Stops the timers of a thread that ends. */
void timer_thread_exit( thread_id hThread )
{
	TimerNode_s *psNode;
	int nOldFlags;

	for ( ;; )
	{
		nOldFlags = spinlock_disable( &g_sTimerListSpinLock );
		for ( psNode = g_psFirstTimerNode; psNode != NULL; psNode = psNode->psNext )
		{
			if ( psNode->hThread == hThread )
			{
				unlink_timer( psNode );
				break;
			}
		}
		spinunlock_enable( &g_sTimerListSpinLock, nOldFlags );
		if ( psNode == NULL )
		{
			break;
		}
		kfree( psNode );
	}
}

/**
 * Called by the timer interrupt: sends the signal of every timer that is
 * due, and starts it again if it has an interval.
 */
void send_timer_signals( bigtime_t nCurTime )
{
	TimerNode_s *psNode;
	TimerNode_s *psNext;
	int nOldFlags;

	nOldFlags = spinlock_disable( &g_sTimerListSpinLock );

	for ( psNode = g_psFirstTimerNode; psNode != NULL; psNode = psNext )
	{
		Thread_s *psThread = get_thread_by_handle( psNode->hThread );
		bigtime_t nInterval;
		bigtime_t nNow;

		psNext = psNode->psNext;
		if ( psThread == NULL )
		{
			continue;
		}
		nNow = timer_clock( psNode->nWhich, psThread, nCurTime );
		if ( ( bigtime_t ) psNode->nTimeOut > nNow )
		{
			continue;
		}
		sys_kill( psNode->hThread, ( psNode->nWhich == ITIMER_REAL ) ? SIGALRM : ( psNode->nWhich == ITIMER_VIRTUAL ) ? SIGVTALRM : SIGPROF );

		nInterval = timeval_to_micros( &psNode->sValue.it_interval );
		if ( nInterval > 0 )
		{
			psNode->nTimeOut += nInterval;
			if ( ( bigtime_t ) psNode->nTimeOut <= nNow )
			{
				psNode->nTimeOut = nNow + nInterval;
			}
		}
		else
		{
			unlink_timer( psNode );
			kfree( psNode );
		}
	}

	spinunlock_enable( &g_sTimerListSpinLock, nOldFlags );
}

static bool timeval_is_valid( const struct kernel_timeval *psTime )
{
	return ( psTime->tv_sec >= 0 && psTime->tv_usec >= 0 && psTime->tv_usec < 1000000 );
}

int sys_setitimer( int nWhich, struct kernel_itimerval *psNew, struct kernel_itimerval *psOld )
{
	struct kernel_itimerval sValue;
	struct kernel_itimerval sOldValue;
	int nError = 0;

	if ( nWhich < ITIMER_REAL || nWhich > ITIMER_PROF )
	{
		return ( -EINVAL );
	}
	if ( memcpy_from_user( &sValue, psNew, sizeof( sValue ) ) < 0 )
	{
		return ( -EFAULT );
	}
	if ( timeval_is_valid( &sValue.it_value ) == false || timeval_is_valid( &sValue.it_interval ) == false )
	{
		return ( -EINVAL );
	}
	remove_timer( nWhich, &sOldValue );
	if ( timeval_to_micros( &sValue.it_value ) > 0 )
	{
		nError = insert_timer( nWhich, &sValue );
	}
	if ( nError >= 0 && psOld != NULL && memcpy_to_user( psOld, &sOldValue, sizeof( sOldValue ) ) < 0 )
	{
		nError = -EFAULT;
	}
	return ( nError );
}

int sys_getitimer( int nWhich, struct kernel_itimerval *psValue )
{
	Thread_s *psThread = CURRENT_THREAD;
	struct kernel_itimerval sValue;
	TimerNode_s *psNode;
	bigtime_t nLeft = 0;
	int nOldFlags;

	if ( nWhich < ITIMER_REAL || nWhich > ITIMER_PROF )
	{
		return ( -EINVAL );
	}
	memset( &sValue, 0, sizeof( sValue ) );

	nOldFlags = spinlock_disable( &g_sTimerListSpinLock );
	for ( psNode = g_psFirstTimerNode; psNode != NULL; psNode = psNode->psNext )
	{
		if ( psNode->hThread == psThread->tr_hThreadID && psNode->nWhich == nWhich )
		{
			nLeft = ( bigtime_t ) psNode->nTimeOut - timer_clock( nWhich, psThread, get_system_time() );
			if ( nLeft < 1 )
			{
				nLeft = 1;
			}
			sValue.it_interval = psNode->sValue.it_interval;
			break;
		}
	}
	spinunlock_enable( &g_sTimerListSpinLock, nOldFlags );

	sValue.it_value.tv_sec = nLeft / 1000000;
	sValue.it_value.tv_usec = nLeft % 1000000;
	if ( memcpy_to_user( psValue, &sValue, sizeof( sValue ) ) < 0 )
	{
		return ( -EFAULT );
	}
	return ( 0 );
}

/**
 * alarm(): SIGALRM after nSeconds, or no alarm if that is 0.
 * \return the seconds that were left of the alarm before, rounded, but not
 *     to 0.
 */
unsigned int sys_alarm( const unsigned int nSeconds )
{
	struct kernel_itimerval sValue;
	struct kernel_itimerval sOldValue;
	unsigned int nLeft = 0;

	if ( remove_timer( ITIMER_REAL, &sOldValue ) )
	{
		nLeft = sOldValue.it_value.tv_sec + ( ( sOldValue.it_value.tv_usec >= 500000 ) ? 1 : 0 );
		if ( nLeft == 0 )
		{
			nLeft = 1;
		}
	}
	if ( nSeconds > 0 )
	{
		memset( &sValue, 0, sizeof( sValue ) );
		sValue.it_value.tv_sec = nSeconds;
		if ( insert_timer( ITIMER_REAL, &sValue ) < 0 )
		{
			printk( "alarm(): no memory for the timer\n" );
		}
	}
	return ( nLeft );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

/**
 * Records what a handler with SA_SIGINFO is told about nSigNum. Call it
 * after send_signal(), with the scheduler locked.
 */
void set_signal_info( Thread_s *psThread, int nSigNum, int nCode, pid_t hSender, uid_t nUid, uint32 nValue )
{
	if ( nSigNum >= 1 && nSigNum <= SIGINFO_COUNT )
	{
		SigInfo_s *psInfo = &psThread->tr_asSigInfo[nSigNum - 1];

		psInfo->si_nCode = nCode;
		psInfo->si_hSender = hSender;
		psInfo->si_nUid = nUid;
		psInfo->si_nValue = nValue;
	}
}

/**
 * Sends the calling thread the signal for a fault that it caused. The
 * thread cannot go on, so a signal that it blocks or ignores gets the
 * default action.
 */
void force_signal( int nSigNum, int nCode, uint32 nValue )
{
	Thread_s *psThread = CURRENT_THREAD;
	SigAction_s *psHandler = &psThread->tr_apsSigHandlers[nSigNum - 1];
	int nFlg = cli();

	sched_lock();
	if ( psHandler->sa_handler == SIG_IGN || sigismember( &psThread->tr_sSigBlock, nSigNum ) )
	{
		psHandler->sa_handler = SIG_DFL;
		sigdelset( &psThread->tr_sSigBlock, nSigNum );
	}
	send_signal( psThread, nSigNum, true );
	set_signal_info( psThread, nSigNum, nCode, 0, 0, nValue );
	sched_unlock();
	put_cpu_flags( nFlg );
}

int send_signal( Thread_s *psThread, int nSigNum, bool bBypassChecks )
{
	Process_s *psProc = CURRENT_PROC;
	Process_s *psDestProc = psThread->tr_psProcess;

	if ( psThread->tr_nState == TS_ZOMBIE )
	{
		return ( -ESRCH );
	}
	// The real or effective user ID of the calling process must match the
	// real or saved user ID of the receiving process, or the caller
	// must be root, or nSigNum is SIGCONT and the calling process has the
	// same session ID as the receiving process.
	if ( !( bBypassChecks ) &&
	     ( psProc->pr_nEUID != psDestProc->pr_nUID ) &&
	     ( psProc->pr_nUID != psDestProc->pr_nUID ) &&
	     ( psProc->pr_nEUID != psDestProc->pr_nSUID ) &&
	     ( psProc->pr_nUID != psDestProc->pr_nSUID ) &&
	    !( nSigNum == SIGCONT && psProc->pr_nSession == psDestProc->pr_nSession ) &&
	    !is_root( false ) )
	{
		return ( -EPERM );
	}
	// Signal 0 performs error checking only.
	if ( nSigNum == 0 )
	{
		return ( 0 );
	}

	// Signals to 'init' will only wake it up. We dont change the signal mask
	if ( 1 != psThread->tr_hThreadID )
	{
		sigaddset( &psThread->tr_sSigPend, nSigNum );
		/* A signal to continue takes back the stop signals that still wait,
		 * and a stop signal a waiting signal to continue.
		 */
		if ( nSigNum == SIGCONT )
		{
			sigdelset( &psThread->tr_sSigPend, SIGSTOP );
			sigdelset( &psThread->tr_sSigPend, SIGTSTP );
			sigdelset( &psThread->tr_sSigPend, SIGTTIN );
			sigdelset( &psThread->tr_sSigPend, SIGTTOU );
		}
		else if ( nSigNum == SIGSTOP || nSigNum == SIGTSTP || nSigNum == SIGTTIN || nSigNum == SIGTTOU )
		{
			sigdelset( &psThread->tr_sSigPend, SIGCONT );
		}
		if ( bBypassChecks )
		{
			set_signal_info( psThread, nSigNum, SI_KERNEL, 0, 0, 0 );
		}
		else
		{
			set_signal_info( psThread, nSigNum, SI_USER, CURRENT_THREAD->tr_hThreadID, psProc->pr_nUID, 0 );
		}

		if ( nSigNum == SIGCONT || nSigNum == SIGKILL )
		{
			do_wakeup_thread( psThread->tr_hThreadID, true );
		}
		else
		{
			if ( psThread->tr_sSigPend.__val[0] & ( ( ~psThread->tr_sSigBlock.__val[0] ) | ( 1L << ( SIGCHLD - 1 ) ) ) ||
			     psThread->tr_sSigPend.__val[1] & ( ~psThread->tr_sSigBlock.__val[1] ) )
			{
				do_wakeup_thread( psThread->tr_hThreadID, false );
			}
		}
	}
	else
	{
		do_wakeup_thread( psThread->tr_hThreadID, false );
	}
	return ( 0 );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

int sys_killpg( const pid_t nGrp, const int nSigNum )
{
	thread_id hThread = 0;
	Thread_s *psThread;
	bool bFound = false;
	bool bPermError = false;
	int nFlg;

	if ( nSigNum < 0 || nSigNum > _NSIG )
	{
		return ( -EINVAL );
	}
	nFlg = cli();

	sched_lock();
	FOR_EACH_THREAD( hThread, psThread )
	{
		if ( psThread->tr_psProcess->pr_hPGroupID == nGrp )
		{
			if ( send_signal( psThread, nSigNum, false ) == -EPERM )
			{
				bPermError = true;
			}
			bFound = true;
		}
	}
	sched_unlock();
	put_cpu_flags( nFlg );
	return ( ( bFound ) ? ( ( bPermError ) ? -EPERM : 0 ) : -ESRCH );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

int sys_kill_proc( proc_id hProcess, int nSigNum )
{
	thread_id hThread = 0;
	Thread_s *psThread;
	bool bFound = false;
	bool bPermError = false;
	int nFlg;

	if ( nSigNum < 0 || nSigNum > _NSIG )
	{
		return ( -EINVAL );
	}
	nFlg = cli();

	sched_lock();
	FOR_EACH_THREAD( hThread, psThread )
	{
		if ( psThread->tr_psProcess->tc_hProcID == hProcess )
		{
			if ( send_signal( psThread, nSigNum, false ) == -EPERM )
			{
				bPermError = true;
			}
			bFound = true;
		}
	}
	sched_unlock();
	put_cpu_flags( nFlg );
	return ( ( bFound ) ? ( ( bPermError ) ? -EPERM : 0 ) : -ESRCH );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

int sys_kill( const thread_id hThread, const int nSigNum )
{
	int nError = 0;

	if ( nSigNum < 0 || nSigNum > _NSIG )
	{
		return ( -EINVAL );
	}

	if ( hThread == 0 )
	{
		Thread_s *psThread = CURRENT_THREAD;

		nError = sys_killpg( psThread->tr_psProcess->pr_hPGroupID, nSigNum );
	}
	else if ( hThread > 0 )
	{
		int nFlg = cli();
		Thread_s *psThread;

		sched_lock();

		psThread = get_thread_by_handle( hThread );

		if ( NULL != psThread && psThread->tr_nState != TS_ZOMBIE )
		{
			nError = send_signal( psThread, nSigNum, false );
		}
		else
		{
			nError = -ESRCH;
		}
		sched_unlock();
		put_cpu_flags( nFlg );
	}
	else if ( hThread == -1 )
	{
		/* Every process but init, the kernel's and the caller's own */
		Process_s *psProc = CURRENT_PROC;
		thread_id hOther = 0;
		Thread_s *psOther;
		bool bFound = false;
		bool bSent = false;
		int nFlg = cli();

		sched_lock();
		FOR_EACH_THREAD( hOther, psOther )
		{
			Process_s *psDest = psOther->tr_psProcess;

			if ( hOther == 1 || psDest == psProc || psDest->tc_psMemSeg == g_psKernelSeg || psDest->pr_psFirstThread != psOther )
			{
				continue;
			}
			bFound = true;
			if ( send_signal( psOther, nSigNum, false ) == 0 )
			{
				bSent = true;
			}
		}
		sched_unlock();
		put_cpu_flags( nFlg );
		nError = bSent ? 0 : ( bFound ? -EPERM : -ESRCH );
	}
	else
	{
		nError = sys_killpg( -hThread, nSigNum );
	}
	return ( nError );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

/*** OBSOLETE ***/

int do_sigaction( int nSigNum, const SigAction_s *psAction, SigAction_s *psOldAct );

void ( *sys_signal( const int nSigNum, void ( *const pHandler ) ( int ) ) ) ( int )
{
	SigAction_s sNew;
	SigAction_s sOld;
	int nError;

	memset( &sNew, 0, sizeof( sNew ) );

	sNew.sa_handler = pHandler;
	sNew.sa_flags = SA_ONESHOT | SA_NOMASK;

	nError = do_sigaction( nSigNum, &sNew, &sOld );

	if ( 0 == nError )
	{
		return ( sOld.sa_handler );
	}
	else
	{
		return ( SIG_ERR );
	}
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

/**
 * Sets and returns the action for a signal. Both structures are in kernel
 * memory; either may be NULL.
 */
int do_sigaction( int nSigNum, const SigAction_s *psAction, SigAction_s *psOldAct )
{
	Thread_s *psThread = CURRENT_THREAD;
	SigAction_s *psHandler;

	if ( nSigNum < 1 || nSigNum > _NSIG )
	{
		return ( -EINVAL );
	}

	psHandler = &psThread->tr_apsSigHandlers[nSigNum - 1];

	if ( SIGKILL == nSigNum || SIGSTOP == nSigNum )
	{
		return ( -EINVAL );
	}

	if ( NULL != psOldAct )
	{
		*psOldAct = *psHandler;
	}

	if ( NULL != psAction )
	{
		*psHandler = *psAction;

		if ( SIG_IGN == psHandler->sa_handler )
		{
			sigdelset( &psThread->tr_sSigPend, nSigNum );
		}
		if ( SIG_DFL == psHandler->sa_handler )
		{
			if ( nSigNum != SIGCONT && nSigNum != SIGCHLD && nSigNum != SIGWINCH )
			{
				return ( 0 );
			}
			sigdelset( &psThread->tr_sSigPend, nSigNum );
			return ( 0 );
		}
	}
	return ( 0 );
}

int sys_sigaction( int nSigNum, const struct libc_sigaction *__restrict psAction,
		   struct libc_sigaction *__restrict psOldAct )
{
	struct libc_sigaction sUser;
	SigAction_s sNew;
	SigAction_s sOld;
	int nError;

	if ( NULL != psAction )
	{
		if ( memcpy_from_user( &sUser, psAction, sizeof( sUser ) ) < 0 )
		{
			return ( -EFAULT );
		}
		sNew.sa_handler = sUser.sa_handler;
		sNew.sa_mask.__val[0] = sUser.sa_mask.__val[0];
		sNew.sa_mask.__val[1] = sUser.sa_mask.__val[1];
		sNew.sa_flags = sUser.sa_flags;
		sNew.sa_restorer = sUser.sa_restorer;
	}
	nError = do_sigaction( nSigNum, ( NULL != psAction ) ? &sNew : NULL, &sOld );

	if ( nError >= 0 && NULL != psOldAct )
	{
		memset( &sUser, 0, sizeof( sUser ) );
		sUser.sa_handler = sOld.sa_handler;
		sUser.sa_mask.__val[0] = sOld.sa_mask.__val[0];
		sUser.sa_mask.__val[1] = sOld.sa_mask.__val[1];
		sUser.sa_flags = sOld.sa_flags;
		sUser.sa_restorer = sOld.sa_restorer;

		if ( memcpy_to_user( psOldAct, &sUser, sizeof( sUser ) ) < 0 )
		{
			return ( -EFAULT );
		}
	}
	return ( nError );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

int sys_sigaddset( sigset_t *const pSet, const int nSigNum )
{
	return sigaddset( pSet, nSigNum );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

int sys_sigdelset( sigset_t *const pSet, const int nSigNum )
{
	return sigdelset( pSet, nSigNum );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

int sys_sigemptyset( sigset_t *const pSet )
{
	return sigemptyset( pSet );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

int sys_sigfillset( sigset_t *const pSet )
{
	return sigfillset( pSet );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

int sys_sigismember( const sigset_t *pSet, int nSigNum )
{
	return sigismember( pSet, nSigNum );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

int sys_sigpending( libc_sigset_t *pSet )
{
	Thread_s *psThread = CURRENT_THREAD;
	sigset_t sSet;
       	sigandset( &sSet, &psThread->tr_sSigPend, &psThread->tr_sSigBlock );

	// Copies sigset_t into user's larger libc_sigset_t structure.
	if ( memcpy_to_user( pSet, &sSet, sizeof( sSet ) ) < 0 )
	{
		return ( -EFAULT );
	}

	return ( 0 );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

int sys_sigprocmask( int nHow, const libc_sigset_t *__restrict pSet,
		     libc_sigset_t *__restrict pOldSet )
{
	Thread_s *psThread = CURRENT_THREAD;

	sigset_t new_set;
	sigset_t old_set = psThread->tr_sSigBlock;

	if ( NULL != pSet )
	{
		if ( memcpy_from_user( &new_set, pSet, sizeof( new_set ) ) < 0 )
		{
			return ( -EFAULT );
		}
		new_set.__val[0] &= _BLOCKABLE;

		switch ( nHow )
		{
		case SIG_BLOCK:
			sigorset( &psThread->tr_sSigBlock, &psThread->tr_sSigBlock, &new_set );
			break;
		case SIG_UNBLOCK:
			sigandnotset( &psThread->tr_sSigBlock, &psThread->tr_sSigBlock, &new_set );
			break;
		case SIG_SETMASK:
			psThread->tr_sSigBlock = new_set;
			break;
		default:
			return ( -EINVAL );
		}
	}

	if ( NULL != pOldSet )
	{
		// Copies sigset_t into user's larger libc_sigset_t structure.
		if ( memcpy_to_user( pOldSet, &old_set, sizeof( old_set ) ) < 0 )
		{
			return ( -EFAULT );
		}
	}
	return 0;

}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

/**
 * Waits for a signal with the mask sMask. A handler runs with that mask and
 * returns to the mask from before the call: handle_signals() sees to it.
 */
/* For a call that waits with another signal mask (pselect, ppoll):
 * set_wait_sigmask() before the wait, restore_wait_sigmask() after it. When
 * a signal ended the wait, the old mask comes back only after its handler
 * has been set up, which handle_signals() does.
 */
void set_wait_sigmask( sigset_t sMask )
{
	Thread_s *psThread = CURRENT_THREAD;

	psThread->tr_sSigSaved = psThread->tr_sSigBlock;
	psThread->tr_sSigBlock.__val[0] = sMask.__val[0] & _BLOCKABLE;
	psThread->tr_sSigBlock.__val[1] = sMask.__val[1];
}

void restore_wait_sigmask( bool bInterrupted )
{
	Thread_s *psThread = CURRENT_THREAD;

	if ( bInterrupted )
	{
		psThread->tr_bRestoreSigMask = true;
	}
	else
	{
		psThread->tr_sSigBlock = psThread->tr_sSigSaved;
	}
}

int do_sigsuspend( sigset_t sMask )
{
	Thread_s *psThread = CURRENT_THREAD;

	psThread->tr_sSigSaved = psThread->tr_sSigBlock;
	psThread->tr_sSigBlock.__val[0] = sMask.__val[0] & _BLOCKABLE;
	psThread->tr_sSigBlock.__val[1] = sMask.__val[1];
	psThread->tr_bRestoreSigMask = true;

	while ( is_signal_pending() == false )
	{
		suspend();
	}
	return ( -ERESTARTNOHAND );
}

int sys_sigsuspend( unsigned long int nSetHigh, unsigned long int nSetMid,
		    unsigned long int nSetLow )
{
	sigset_t sMask;

	sMask.__val[0] = nSetLow;
	sMask.__val[1] = nSetMid;
	return ( do_sigsuspend( sMask ) );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

int sys_sigaltstack( const stack_t *__restrict ss, stack_t *__restrict oss )
{
	printk( "sys_sigaltstack( %p, %p ) stub called\n", ss, oss );
	return ( -ENOSYS );
}
