/*
 *  The Syllable kernel
 *  System calls with the numbers and semantics of Linux on i386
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

/*
 * A program is given these calls instead of the old native ones when
 * sys_execve() finds that it is an ELF executable (ET_EXEC), which no
 * program built for the old interface is. docs/milestone-1.md has the plan:
 * this table grows until it is the only one.
 */

#include <kernel/types.h>
#include <kernel/irq.h>
#include <kernel/kdebug.h>
#include <kernel/smp.h>
#include <kernel/stdlib.h>
#include <kernel/syscall.h>
#include <kernel/threads.h>
#include <posix/errno.h>
#include <posix/uio.h>

#include <inc/scheduler.h>
#include <inc/intel.h>
#include <inc/smp.h>

ssize_t sys_writev( int nFile, const struct iovec *psVector, int nCount );
int sys_ioctl( int nFile, int nCmd, void *pBuffer );

/* The argument of set_thread_area() */
struct user_desc
{
	uint32 entry_number;
	uint32 base_addr;
	uint32 limit;
	uint32 flags;
};

/**
 * Sets the address that the calling thread reaches through %gs. Only the
 * base address of the descriptor is used. The entry number returned is that
 * of the descriptor of the current processor: Schedule() loads %gs again
 * whenever the thread is given a processor.
 */
static int sys_set_thread_area( struct user_desc *psUserDesc )
{
	Thread_s *psThread = CURRENT_THREAD;
	struct user_desc sDesc;
	uint32 nFlg;

	if ( memcpy_from_user( &sDesc, psUserDesc, sizeof( sDesc ) ) < 0 )
	{
		return ( -EFAULT );
	}
	nFlg = cli();
	sDesc.entry_number = g_asProcessorDescs[get_processor_id()].pi_nGS >> 3;
	psThread->tr_pThreadData = ( uint8 * )sDesc.base_addr;
	set_gdt_desc_base( sDesc.entry_number << 3, sDesc.base_addr );
	put_cpu_flags( nFlg );

	if ( memcpy_to_user( psUserDesc, &sDesc, sizeof( sDesc ) ) < 0 )
	{
		return ( -EFAULT );
	}
	return ( 0 );
}

/**
 * Returns the id of the calling thread. The address is not kept: clearing it
 * when the thread exits comes with thread creation.
 */
static int sys_set_tid_address( int *pnTid )
{
	return ( CURRENT_THREAD->tr_hThreadID );
}

static int linux_nosys( void )
{
	return ( -ENOSYS );
}

static const void *const g_apLinuxCalls[] = {
	[54] = sys_ioctl,
	[146] = sys_writev,
	[243] = sys_set_thread_area,
	[252] = sys_exit,		/* exit_group */
	[258] = sys_set_tid_address,
};

/**
 * Called from SysCallEntry. Returns NULL if the calling process uses the old
 * native calls, else the function for the call.
 */
const void *get_linux_call( uint32 nNumber )
{
	if ( CURRENT_PROC->pr_bLinuxCalls == false )
	{
		return ( NULL );
	}
	if ( nNumber < sizeof( g_apLinuxCalls ) / sizeof( g_apLinuxCalls[0] ) && g_apLinuxCalls[nNumber] != NULL )
	{
		return ( g_apLinuxCalls[nNumber] );
	}
	printk( "Unimplemented system call %d\n", nNumber );
	return ( linux_nosys );
}
