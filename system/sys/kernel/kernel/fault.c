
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

#include <kernel/irq.h>
#include <kernel/kdebug.h>
#include <kernel/image.h>
#include <kernel/stdlib.h>
#include <kernel/schedule.h>
#include <posix/errno.h>
#include <macros.h>

#include <inc/scheduler.h>
#include <inc/areas.h>
#include <inc/sysbase.h>
#include <inc/mman.h>
#include <inc/smp.h>
#include <inc/ptrace.h>
#include <kernel/kasan.h>
#include <kernel/debugcheck.h>


/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

static void format_eflags( uint32 nFlags, char *pzBuffer )
{
	pzBuffer[0] = '\0';

	if ( nFlags & EFLG_CARRY )
		strcat( pzBuffer, "CF " );
	if ( nFlags & EFLG_PARITY )
		strcat( pzBuffer, "PF " );
	if ( nFlags & EFLG_AUX_CARRY )
		strcat( pzBuffer, "AF " );
	if ( nFlags & EFLG_ZERO )
		strcat( pzBuffer, "ZF " );
	if ( nFlags & EFLG_SIGN )
		strcat( pzBuffer, "SF " );
	if ( nFlags & EFLG_TRAP )
		strcat( pzBuffer, "TF " );
	if ( nFlags & EFLG_IF )
		strcat( pzBuffer, "IF " );
	if ( nFlags & EFLG_DF )
		strcat( pzBuffer, "DF " );
	if ( nFlags & EFLG_OF )
		strcat( pzBuffer, "OF " );
	if ( nFlags & EFLG_NT )
		strcat( pzBuffer, "NT " );
	if ( nFlags & EFLG_RESUME )
		strcat( pzBuffer, "RF " );
	if ( nFlags & EFLG_VM )
		strcat( pzBuffer, "VM " );
	if ( nFlags & EFLG_AC )
		strcat( pzBuffer, "AC " );
	if ( nFlags & EFLG_VIF )
		strcat( pzBuffer, "VIF " );
	if ( nFlags & EFLG_VIP )
		strcat( pzBuffer, "VIP " );
	if ( nFlags & EFLG_ID )
		strcat( pzBuffer, "ID " );

/*	if ( nFlags & EFLG_IOPL )				strcat( pzBuffer, " " ); */

}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

static void do_print_symbol( int nIndex, uint32 nAddress )
{
	int nModule;
	char zSymName[256];
	char zModuleName[64];
	void *pSymAddr = NULL;
	uint32 nTxtAddr = 0;

	printk( "%d -> %08x\n", nIndex, nAddress );

	nModule = find_module_by_address( ( void * )nAddress );
	if ( nModule >= 0 )
	{
		image_info sInfo;

		if ( get_image_info( nAddress < AREA_FIRST_USER_ADDRESS, nModule, -1, &sInfo ) >= 0 )
		{
			strncpy( zModuleName, sInfo.ii_name, 64 );
			zModuleName[63] = '\0';
			nTxtAddr = ( uint32 )sInfo.ii_text_addr;
		}
		else
		{			
			strcpy( zModuleName, "*unknown*" );
		}
		if ( get_symbol_by_address( nModule, ( const char * )nAddress, zSymName, 256, &pSymAddr ) < 0 )
		{
			strcpy( zSymName, "*unknown*" );
		}
	}
	else
	{
		strcpy( zModuleName, "*unknown*" );
		strcpy( zSymName, "*unknown*" );
	}
	
	printk( "   %s + %08x -> %s + %08x\n", zModuleName, nAddress - nTxtAddr, zSymName, nAddress - ( uint32 )pSymAddr );
}

/* A line of a report: the module list it reads takes locks, with
   interrupts off in a fault (debug_report_begin()) */
void print_symbol( int nIndex, uint32 nAddress )
{
	debug_report_begin();
	do_print_symbol( nIndex, nAddress );
	debug_report_end();
}

/* Reads the frames it follows whatever they are: not checked (KASAN).
   Names come from the module list, which takes the area table's lock: when
   this thread holds it (as an assertion in get_area_info() reports), the
   addresses are printed alone. */
void __no_kasan trace_stack( uint32 nEIP, uint32 *pStack )
{
	bool bNames = g_hAreaTableSema < 0 || !is_semaphore_locked( g_hAreaTableSema );
	int i;

	if ( pStack == NULL )
	{
	      __asm__( "movl %%ebp,%0":"=r"( pStack ) );
	}
	else if ( bNames )
	{
		print_symbol( 0, nEIP );
	}
	else
	{
		printk( "%d -> %08x\n", 0, nEIP );
	}
	for ( i = 0; i < 100; ++i )
	{
		MemArea_s *psArea;

		/* a frame pointer near the end of the address space must not wrap */
		if ( ( ( uint32 )pStack ) >= 1024 * 1024 && ( ( uint32 )pStack ) < ( g_sSysBase.ex_nTotalPageCount * PAGE_SIZE ) - 8 )
		{
			psArea = NULL;
		}
		else
		{
			psArea = verify_area( pStack, 8, false );
			if ( psArea == NULL )
			{
				return;
			}
		}
		if ( bNames )
			print_symbol( i + 1, pStack[1] );
		else
			printk( "%d -> %08x\n", i + 1, pStack[1] );
		pStack = ( uint32 * )pStack[0];
		if ( psArea != NULL )
		{
			put_area( psArea );
		}
	}
}


/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

/* The registers alone: this takes no lock, so an NMI may call it */
void print_register_values( SysCallRegs_s * psRegs )
{
	char zBuffer[128];
	int nFlg = cli();

	format_eflags( psRegs->eflags, zBuffer );

	printk( "EAX = %08lx : EBX = %08lx : ECX = %08lx : EDX = %08lx\n", psRegs->eax, psRegs->ebx, psRegs->ecx, psRegs->edx );
	printk( "ESI = %08lx : EDI = %08lx : EBP = %08lx\n", psRegs->esi, psRegs->edi, psRegs->ebp );
	if ( ( psRegs->cs & 3 ) == 0 && ( psRegs->eflags & EFLG_VM ) == 0 )
	{
		/* From the kernel the processor saves no stack: it is the kernel's,
		 * and it went on where the registers end. */
		printk( "SS::ESP = %04x::%08lx\n", DS_KERNEL, ( unsigned long )&psRegs->oldesp );
	}
	else
	{
		printk( "SS::ESP = %04x::%08lx\n", psRegs->oldss, psRegs->oldesp );
	}
	printk( "CS::EIP = %04x::%08lx\n", psRegs->cs, psRegs->eip );
	printk( "DS = %04x : ES = %04x : FS = %04x : GS = %04x\n", psRegs->ds, psRegs->es, psRegs->fs, psRegs->gs );
	printk( "EFLAGS = %08lx (%s)\n", psRegs->eflags, zBuffer );
	/* no thread yet early in the boot */
	printk( "CPU ID = %d : kernel stack = %08x\n", get_processor_id(), CURRENT_THREAD != NULL ? ( uint32 )CURRENT_THREAD->tc_plKStack : 0 );
	put_cpu_flags( nFlg );
}

void print_registers( SysCallRegs_s * psRegs )
{
	int nFlg = cli();

	print_register_values( psRegs );
	trace_stack( psRegs->eip, ( uint32 * )psRegs->ebp );

	put_cpu_flags( nFlg );
}

/* A fault in kernel code, after its report: the thread that made it is
 * ended, as Linux's oops ends its task, and the rest goes on. Where no
 * thread can be ended the kernel stops: before the first thread, in an
 * interrupt handler (whichever thread it came in), in an idle thread, and
 * with interrupts off, which may mean a spinlock that nothing would let
 * go. Does not return. */
void kernel_fault( SysCallRegs_s * psRegs, const char *pzFault )
{
	Thread_s *psThread = CURRENT_THREAD;

	if ( psThread == NULL )
	{
		panic( "%s in the kernel, before the first thread\n", pzFault );
	}
	if ( psThread->tr_nIrqDepth > 0 )
	{
		panic( "%s in the kernel, in an interrupt handler\n", pzFault );
	}
	if ( psThread == get_idle_thread() )
	{
		panic( "%s in the kernel, in the idle thread\n", pzFault );
	}
	if ( ( psRegs->eflags & EFLG_IF ) == 0 )
	{
		panic( "%s in the kernel, with interrupts off\n", pzFault );
	}
	printk( "%s in the kernel: the thread %d (%s) is ended\n", pzFault, psThread->tr_hThreadID, psThread->tr_zName );
	/* The faulting code had interrupts on (above), and do_exit() waits
	   for locks: the exception's gate turned them off */
	sti();
	do_exit( SIGSEGV );
}

static bool from_kernel( SysCallRegs_s * psRegs )
{
	return ( ( psRegs->cs & 3 ) == 0 && ( psRegs->eflags & EFLG_VM ) == 0 );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

void handle_general_protection( SysCallRegs_s * psRegs, int nErrorCode )
{
	Thread_s *psThread = CURRENT_THREAD;
	if ( psRegs->eflags & EFLG_VM )
	{
		handle_v86_fault( ( Virtual86Regs_s * ) psRegs, nErrorCode );
		return;
	}

	printk( "**general protection fault**\n" );
	printk( "ERROR CODE = %08x\n", nErrorCode );
	print_registers( psRegs );
	printk( "\n" );
	
	printk( "Areas :\n" );
	list_areas( CURRENT_PROC->tc_psMemSeg );

	if ( from_kernel( psRegs ) )
	{
		kernel_fault( psRegs, "General protection fault" );
	}
	else
	{
		force_signal( SIGSEGV, SI_KERNEL, 0 );
	}
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

void handle_divide_exception( SysCallRegs_s * psRegs, int nErrorCode )
{
	Thread_s *psThread = CURRENT_THREAD;
	if ( psRegs->eflags & EFLG_VM )
	{
		handle_v86_divide_exception( ( Virtual86Regs_s * ) psRegs, nErrorCode );
		return;
	}

	printk( "**Divide error**\n" );
	printk( "ERROR CODE = %08x\n", nErrorCode );
	print_registers( psRegs );
	printk( "\n" );

//  printk( "Areas :\n" );
//  list_areas( CURRENT_PROC->tc_psMemSeg );

	if ( from_kernel( psRegs ) )
	{
		kernel_fault( psRegs, "Divide error" );
	}
	else
	{
		force_signal( SIGFPE, SI_KERNEL, 0 );
	}
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

void handle_fpu_exception( SysCallRegs_s * psRegs, int nErrorCode )
{
	Thread_s *psThread = CURRENT_THREAD;
	printk( "**Floating-point error**\n" );
	printk( "ERROR CODE = %08x\n", nErrorCode );
	print_registers( psRegs );
	printk( "\n" );

//  printk( "Areas :\n" );
//  list_areas( CURRENT_PROC->tc_psMemSeg );

	if ( from_kernel( psRegs ) )
	{
		kernel_fault( psRegs, "Floating-point error" );
	}
	else
	{
		force_signal( SIGFPE, SI_KERNEL, 0 );
	}
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

void math_state_restore( SysCallRegs_s * psRegs, int nErrorCode )
{
	Thread_s *psThread = CURRENT_THREAD;
	uint32 nFlags = cli();
	clts();		// Allow math ops (or we recurse)
	if ( ( psThread->tr_nFlags & TF_FPU_USED ) == 0 )
	{
		// Initialize the FPU state
		if ( g_asProcessorDescs[g_nBootCPU].pi_bHaveFXSR )
		{
			memset( &psThread->tc_FPUState.fpu_sFXSave, 0, sizeof( struct i3FXSave_t ) );
			psThread->tc_FPUState.fpu_sFXSave.cwd = 0x37f;
			if ( g_asProcessorDescs[g_nBootCPU].pi_bHaveXMM )
			{
				psThread->tc_FPUState.fpu_sFXSave.mxcsr = 0x1f80;
			}
		}
		else
		{
			memset( &psThread->tc_FPUState.fpu_sFSave, 0, sizeof( struct i3FSave_t ) );
			psThread->tc_FPUState.fpu_sFSave.cwd = 0xffff037fu;
			psThread->tc_FPUState.fpu_sFSave.swd = 0xffff0000u;
			psThread->tc_FPUState.fpu_sFSave.twd = 0xffffffffu;
			psThread->tc_FPUState.fpu_sFSave.fos = 0xffff0000u;
		}
		psThread->tr_nFlags |= TF_FPU_USED;
	}
	load_fpu_state( &psThread->tc_FPUState );
	psThread->tr_nFlags |= TF_FPU_DIRTY;
	put_cpu_flags( nFlags );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

void handle_sse_exception( SysCallRegs_s * psRegs, int nErrorCode )
{
	Thread_s *psThread = CURRENT_THREAD;
	printk( "**SSE floating-point error**\n" );
	printk( "ERROR CODE = %08x\n", nErrorCode );
	print_registers( psRegs );
	printk( "\n" );

//  printk( "Areas :\n" );
//  list_areas( CURRENT_PROC->tc_psMemSeg );

	if ( from_kernel( psRegs ) )
	{
		kernel_fault( psRegs, "SSE floating-point error" );
	}
	else
	{
		force_signal( SIGFPE, SI_KERNEL, 0 );
	}
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

void handle_illegal_inst_exception( SysCallRegs_s * psRegs, int nErrorCode )
{
	Thread_s *psThread = CURRENT_THREAD;

#ifdef SYLLABLE_UBSAN
	/* A failed undefined-behaviour check in the kernel is a ud2: log it
	 * with the trace, and go on after it, as Linux's UBSan does. */
	if( ( psRegs->cs & 3 ) == 0 && ( ( uint8 * )psRegs->eip )[0] == 0x0f && ( ( uint8 * )psRegs->eip )[1] == 0x0b )
	{
		/* a check that fails while one is reported is only named, so that
		 * a fault in the report cannot repeat itself without end */
		static atomic_t nReporting = ATOMIC_INIT( 0 );

		if( atomic_inc_and_read( &nReporting ) == 0 )
		{
			printk( "**UBSan: undefined behaviour**\n" );
			print_registers( psRegs );
			printk( "\n" );
		}
		else
		{
			printk( "**UBSan: undefined behaviour while reporting, at %08lx**\n", psRegs->eip );
		}
		atomic_dec( &nReporting );
		psRegs->eip += 2;
		return;
	}
#endif
	printk( "**Illegal instruction**\n" );
	printk( "ERROR CODE = %08x\n", nErrorCode );
	print_registers( psRegs );
	printk( "\n" );

//	printk( "Areas :\n" );
//	list_areas( CURRENT_PROC->tc_psMemSeg );

	if ( from_kernel( psRegs ) )
	{
		kernel_fault( psRegs, "Illegal instruction" );
	}
	else
	{
		force_signal( SIGILL, SI_KERNEL, 0 );
	}
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

uint32 handle_exec_ptrace( SysCallRegs_s *psRegs )
{
	Thread_s *psThread = CURRENT_THREAD;

	if ( atomic_read( &psThread->tr_nPTraceFlags ) & PT_PTRACED )
	{
		psThread->tr_nExitCode = SIGTRAP;
		psThread->tr_psPTraceRegs = psRegs;

		printk( "ptraced thread called exec, stopping...\n" );
		stop_thread( true );
	}

	return psRegs->orig_eax;
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

void handle_debug_exception( SysCallRegs_s *psRegs, int nType )
{
	Thread_s *psThread = CURRENT_THREAD;

	if ( nType == 1 )
		psThread->tr_nDebugReg[6] = read_debug_status();

	if ( atomic_read( &psThread->tr_nPTraceFlags ) & PT_PTRACED )
	{
		psThread->tr_psPTraceRegs = psRegs;
		psThread->tr_nExitCode = SIGTRAP;
		stop_thread( true );
	}
	else
	{
		printk( "caught unexpected debug exception %d!\n", nType );
		force_signal( SIGSEGV, SI_KERNEL, 0 );
	}
}


/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

void TrackStack( uint32 *esp )
{
	int32 i, j;

	for ( i = 0, j = 0; i < 4096 && j < 20; i++ )
	{

/*		if ( ((esp[i] + 4096) > CUL(&esp[i]) ) && ((esp[i] - 4096) < CUL(&esp[i]) ) )	*/
		if ( ( esp[i] & 0xfff00000 ) == 0x00100000 )
		{

/*			printk( "%d -> %.8x  (%d)\n", j, esp[i-1], i-1 );	*/
			printk( "%d -> %.8x  (%d)\n", j, esp[i + 0], i );

/*			printk( "%d -> %.8x  (%d)\n", j, esp[i+1], i+1 );	*/

/*			printk( "\n" );	*/
			j++;
		}
	}
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

#ifdef SYLLABLE_DEBUG_CHECKS
bool debug_watchdog_nmi( SysCallRegs_s * psRegs );
#endif

void ExceptionHand( SysCallRegs_s * psRegs, int nException, int nErrorCode )
{
	if ( nException == 0x02 && g_bPanicStop )
		smp_stopped_by_panic();
#ifdef SYLLABLE_DEBUG_CHECKS
	if ( nException == 0x02 && debug_watchdog_nmi( psRegs ) )
		return;
#endif
	printk( "Error: Exception %x (%08x,%04x:%08lx)\n", nException, nErrorCode, psRegs->cs, psRegs->eip );
	print_registers( psRegs );
	printk( "\n" );
//	list_areas( CURRENT_PROC->tc_psMemSeg );

	/* The code's own faults: not an NMI, a double fault, a machine check
	   or an unexpected interrupt */
	if ( from_kernel( psRegs ) && nException != 0x02 && nException != 0x08 && nException != 0x12 && nException != 0xff )
	{
		char zFault[32];

		sprintf( zFault, "Exception %x", nException );
		kernel_fault( psRegs, zFault );
	}
	if ( CURRENT_THREAD != NULL )
	{
		force_signal( SIGSEGV, SI_KERNEL, 0 );
//		do_exit( 1 );
	}
	else
	{
		Schedule();
	}
	return;
}
