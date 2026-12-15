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
	
#include <kernel/semaphore.h>
#include <kernel/spinlock.h>
#include <kernel/stdlib.h>
#include <kernel/kdebug.h>
#include <posix/errno.h>
#include <macros.h>
	
#include <inc/scheduler.h>
#include <inc/sysbase.h>
#include <inc/mman.h>
#include <inc/array.h>

MultiArray_s g_sProcessTable;


/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/ 
void remove_process( Process_s *psProc ) 
{
	uint32 nFlg = cli();

	sched_lock();
	MArray_Remove( &g_sProcessTable, psProc->tc_hProcID );
	sched_unlock();
	put_cpu_flags( nFlg );
} 

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/ 
Process_s *get_proc_by_handle( proc_id hProcID ) 
{
	Process_s *psProc;
	uint32 nFlg = cli();

	sched_lock();
	psProc = MArray_GetObj( &g_sProcessTable, hProcID );
	sched_unlock();
	put_cpu_flags( nFlg );
	return ( psProc );
}



/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/ 
proc_id sys_get_next_proc( const proc_id hPrev ) 
{
	proc_id hNext;
	int nFlg = cli();

	sched_lock();
	hNext = MArray_GetNextIndex( &g_sProcessTable, hPrev );
	sched_unlock();
	put_cpu_flags( nFlg );
	return ( hNext );
}



/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/ 
proc_id sys_get_prev_proc( const proc_id hProc ) 
{
	proc_id hPrev;
	int nFlg = cli();

	sched_lock();
	hPrev = MArray_GetPrevIndex( &g_sProcessTable, hProc );
	sched_unlock();
	put_cpu_flags( nFlg );
	return ( hPrev );
}



/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/ 
static Process_s *get_process_by_name( const char *pzName ) 
{
	Process_s *psProc = NULL;
	Thread_s *psThread;
	
	psThread = get_thread_by_name( pzName );
	if ( NULL != psThread )
	{
		psProc = psThread->tr_psProcess;
	}
	return ( psProc );
}



/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/ 
proc_id sys_get_process_id( const char *pzName ) 
{
	Process_s *psProc;
	proc_id hProcID = -1;
	int nFlg = cli();

	sched_lock();
	psProc = get_process_by_name( pzName );
	if ( NULL != psProc )
	{
		hProcID = psProc->tc_hProcID;
	}
	sched_unlock();
	put_cpu_flags( nFlg );
	return ( hProcID );
}



/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/ 
status_t sys_rename_process( int nProcessID, const char *pzName ) 
{
	Process_s *psProc;

	if ( nProcessID != -1 )
	{
		psProc = get_proc_by_handle( nProcessID );
	}
	else
	{
		psProc = CURRENT_PROC;
	}
	if ( NULL != psProc )
	{
		strncpy_from_user( psProc->tc_zName, pzName, OS_NAME_LENGTH );
		return ( 0 );
	}
	else
	{
		return ( -ESRCH );
	}
}


//****************************************************************************/
/** Rename a process.
 * \ingroup DriverAPI
 * \par Description:
 *      All processes have a name to aid debugging and to some degree
 *	make it possible to search for a process by name. The name
 *	is normally inherited from the parent during fork and later
 *	set to the executable name if the process exec's but it can
 *	also be set explicitly with rename_process().
 *
 * \par Note:
 *	The name will be replaced with the name of the executable if
 *	the process ever call execve().
 *
 * \param nProcessID
 *	Identity of the process to rename. You can also pass in -1
 *	to rename the calling process.
 *
 * \param pzName
 *	The new process name. Maximum OS_NAME_LENGTH characters long
 *	including the 0 termination.
 *	On success 0 is returned.
 *	\if document_driver_api
 *	On error a negative error code is returned.
 *	\endif
 *	\if document_syscalls
 *	On error -1 is returned "errno" will receive the error code.
 *	\endif
 *	
 * \par Error codes:
 *	- \b ESRCH \p nProcessID is not -1 and there is not process with that ID.
 * \if document_syscalls
 *	- \b EFAULT \p pzName points to an address not accessible by this process.
 * \endif
 *
 * \sa rename_thread(), get_process_id()
 * \author	Kurt Skauen (kurt@atheos.cx)
 *****************************************************************************/ 
status_t rename_process( int nProcessID, const char *pzName ) 
{
	Process_s *psProc;

	if ( nProcessID != -1 )
	{
		psProc = get_proc_by_handle( nProcessID );
	}
	else
	{
		psProc = CURRENT_PROC;
	}
	if ( NULL != psProc )
	{
		strncpy( psProc->tc_zName, pzName, OS_NAME_LENGTH );
		psProc->tc_zName[OS_NAME_LENGTH - 1] = '\0';
		return ( 0 );
	}
	else
	{
		return ( -ESRCH );
	}
}


/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/ 
void init_processes( void ) 
{
	MArray_Init( &g_sProcessTable );
} 
