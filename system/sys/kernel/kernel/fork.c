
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
#include <kernel/msgport.h>
#include <kernel/areas.h>
#include <kernel/spinlock.h>
#include <kernel/syscall.h>
#include <kernel/pgroups.h>
#include <kernel/stdlib.h>
#include <kernel/schedule.h>
#include <kernel/malloc.h>
#include <kernel/kdebug.h>
#include <posix/errno.h>
#include <posix/select.h>
#include <macros.h>

#include <inc/scheduler.h>
#include <inc/semaphore.h>
#include <inc/areas.h>
#include <inc/sysbase.h>
#include <inc/smp.h>
#include <inc/aio.h>

extern MultiArray_s g_sProcessTable;
extern MultiArray_s g_sThreadTable;	// Global thread table

void system_init( void );
void idle_loop( void );

/*****************************************************************************
 * NAME:
 * DESC:
 *	Determine if a process group is "orphaned", according to the POSIX
 *	definition in 2.2.2.52.  Orphaned process groups are not to be affected
 *	by terminal-generated stop signals.  Newly orphaned process groups are 
 *	to receive a SIGHUP and a SIGCONT.
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

static int will_become_orphaned_pgrp( int nPGroup, Thread_s *psIgnoredThread )
{
	thread_id hThread;
	int nFlg;
	bool bResult = true;

	nFlg = cli();
	sched_lock();
	for ( hThread = 0; -1 != hThread; hThread = get_next_thread( hThread ) )
	{
		Thread_s *psThread = get_thread_by_handle( hThread );
		Process_s *psProc = psThread->tr_psProcess;
		Process_s *psParent = get_thread_by_handle( psThread->tr_hParent )->tr_psProcess;

		if ( ( psThread == psIgnoredThread ) || ( psProc->pr_hPGroupID != nPGroup ) || ( psThread->tr_nState == TS_ZOMBIE ) || ( psThread->tr_hParent == 1 ) )
		{
			continue;
		}
		if ( ( psParent->pr_hPGroupID != nPGroup ) && ( psParent->pr_nSession == psProc->pr_nSession ) )
		{
			bResult = false;;
			break;
		}
	}
	sched_unlock();
	put_cpu_flags( nFlg );
	if ( bResult )
	{
		printk( "Process group %d will be orphaned\n", nPGroup );
	}
	return ( bResult );	/* (sighing) "Often!" */
}

int is_orphaned_pgrp( int pgrp )
{
	return will_become_orphaned_pgrp( pgrp, 0 );
}


/**
 * The first thread of a Linux program is the process for its parent and for
 * getpid(), and the last of its threads to end closes the process's files:
 * the first thread waits here for the others before it ends, so that the
 * parent's wait() returns once the files are closed, as on Linux. Another
 * thread, or a first thread that is the only one, goes on at once. A SIGKILL
 * while it waits ends the others as well, unless bOthersKilled says that
 * they were sent one already. The thread does not go back to the program,
 * and every other signal is blocked.
 */
void wait_for_other_threads( bool bOthersKilled )
{
	Thread_s *psThread = CURRENT_THREAD;
	Process_s *psProc = psThread->tr_psProcess;
	WaitQueue_s sWaitNode;
	int nFlg;

	if ( psThread != psProc->pr_psFirstThread )
	{
		return;
	}
	memset( &psThread->tr_sSigBlock, 0xff, sizeof( psThread->tr_sSigBlock ) );
	sigdelset( &psThread->tr_sSigBlock, SIGKILL );
	sWaitNode.wq_hThread = psThread->tr_hThreadID;
	for ( ;; )
	{
		/* Each other thread counts itself out when it ends (do_exit()),
		 * and then wakes it with the scheduler's lock held. This thread
		 * looks at the count and goes to wait in one step under that
		 * lock, so a wake-up between the two is not lost. */
		nFlg = cli();
		sched_lock();
		if ( atomic_read( &psProc->pr_nLivingThreadCount ) <= 1 )
		{
			sched_unlock();
			put_cpu_flags( nFlg );
			return;
		}
		if ( sigismember( &psThread->tr_sSigPend, SIGKILL ) )
		{
			sigdelset( &psThread->tr_sSigPend, SIGKILL );
			sched_unlock();
			put_cpu_flags( nFlg );
			if ( bOthersKilled == false )
			{
				/* killed while it waits in exit(): so is the program */
				if ( psProc->pr_bExitGroup == false )
				{
					psProc->pr_nExitGroupCode = SIGKILL;
					psProc->pr_bExitGroup = true;
				}
				sys_kill_proc( psProc->tc_hProcID, SIGKILL );
				bOthersKilled = true;
			}
			continue;
		}
		psThread->tr_nState = TS_WAIT;
		add_to_waitlist( false, &psProc->pr_psExitWaitList, &sWaitNode );
		sched_unlock();
		put_cpu_flags( nFlg );

		Schedule();

		remove_from_waitlist( true, &psProc->pr_psExitWaitList, &sWaitNode );
	}
}

int do_exit( int nErrorCode )
{
	Thread_s *psThread = CURRENT_THREAD;
	Process_s *psProc;
	Thread_s *psParentThread;
	Process_s *psParentProc;
	thread_id hChild;
	thread_id hOurPGrp;
	bool bHasStoppedChildren = false;
	bool bChildrenLeft = false;

	if ( psThread == NULL )
	{
		printk( "do_exit1() no current thread - call schedule\n" );
		for ( ;; )
		{
			Schedule();	/* Does not return */

			printk( "do_exit1(%s) : Schedule() returned!!!\n", psThread->tr_zName );
		}
	}

	psProc = psThread->tr_psProcess;

	/* After exit_group() every thread ends with the code of the process,
	 * also the ones that the call killed.
	 */
	if ( psProc->pr_bExitGroup )
	{
		nErrorCode = psProc->pr_nExitGroupCode;
	}
	futex_thread_exit( psThread );
	timer_thread_exit( psThread->tr_hThreadID );

	psThread->tr_nExitCode = nErrorCode;

	kassertw( atomic_read(&psProc->pr_nLivingThreadCount) >= 1 );

	if ( atomic_dec_and_test( &psProc->pr_nLivingThreadCount ) )	/* Last out closing the door    */
	{
		end_exec_wait( psProc );
		IoContext_s *psIOCtx;
		DR_ThreadDied_s sAppMsg;
		port_id hAppServerPort = get_app_server_port();
		uint32 nFlags;

		// We delete the heap as soon as possible. This helps prevent a
		// deadlock if we are out of memory and the process was killed
		// in an attempt to free some. This way we hopefully won't end
		// up waiting for more RAM ourself when starting to close files
		// and sending the leave message to the application server.

		delete_area( psProc->pr_nHeapArea );
		psProc->pr_nHeapArea = -1;


		close_all_images( psProc->pr_psImageContext );
		delete_image_context( psProc->pr_psImageContext );

		if ( psProc->pr_bIsGroupLeader )
		{
			disassociate_ctty( true );
		}

		nFlags = cli();
		sched_lock();

		psIOCtx = psProc->pr_psIoContext;
		psProc->pr_psIoContext = NULL;

		sched_unlock();
		put_cpu_flags( nFlags );

		fs_free_ioctx( psIOCtx );

		exit_free_ports( psProc );
		exit_free_semaphores( psProc );

		if ( hAppServerPort >= 0 )
		{
			/* the id that the process knows itself by */
			sAppMsg.hThread = psProc->pr_hFirstThread;
			send_msg_x( hAppServerPort, -1, &sAppMsg, sizeof( sAppMsg ), INFINITE_TIMEOUT );
		}
	}
	else
	{
		/* The first thread may wait for the others (wait_for_other_threads()),
		 * with its node of the list on its stack. Once the count above has
		 * gone down it may leave the list and use that stack again, so the
		 * list is read only with the scheduler's lock held, which it takes
		 * to leave. */
		int nFlg = cli();

		sched_lock();
		wake_up_queue( false, psProc->pr_psExitWaitList, 0, true );
		sched_unlock();
		put_cpu_flags( nFlg );
	}

	// Hand children over to the psycho killer (init thread)
	cli();
	sched_lock();

	/* The parent is looked up only here, as closing the files can wait: a
	 * parent that ended meanwhile has handed this thread over to init, as is
	 * done below with the same lock held, and can be freed already. */
	psParentThread = get_thread_by_handle( psThread->tr_hParent );
	psParentProc = psParentThread->tr_psProcess;
	hOurPGrp = psParentProc->pr_hPGroupID;

	for ( hChild = 0; -1 != hChild; hChild = get_next_thread( hChild ) )
	{
		Thread_s *psChild = get_thread_by_handle( hChild );

//    Process_s* psParent = get_thread_by_handle( psChild->tr_hParent )->tr_psProcess;

		kassertw( NULL != psChild );

		if ( psChild == psThread )
		{
			continue;
		}

		if ( psChild->tr_hParent == psThread->tr_hThreadID )
		{
			if ( psChild->tr_psProcess->pr_hPGroupID == hOurPGrp && psChild->tr_nState == TS_STOPPED )
			{
				bHasStoppedChildren = true;
			}

			psChild->tr_hParent = 1;	/* Hand all children over to psycho_killer */
			bChildrenLeft = true;
		}
	}
//  sched_unlock();
	// Might start interrupts???


	/* 
	 * Check to see if any process groups have become orphaned
	 * as a result of our exiting, and if they have any stopped
	 * jobs, send them a SIGHUP and then a SIGCONT.  (POSIX 3.2.2.2)
	 *
	 * Case i: Our father is in a different pgrp than we are
	 * and we were the only connection outside, so our pgrp
	 * is about to become orphaned.
	 */

/*
  if ( bHasStoppedChildren &&
  (psParentProc->pr_hPGroupID != pr_hGroupID) &&
  (psParentProc->session == psProc->session) &&
  will_become_orphaned_pgrp( psProc->pr_hPGroupID, psProc ))
  {
  sys_killpg( psProc->pr_hPGroupID, SIGHUP );
  sys_killpg( psProc->pr_hPGroupID, SIGCONT );
  }
  if ( bHasStoppedChildren && psParentProc->pr_hPGroupID != pr_hPGroupID && psParentProc->session == psProc->session )
  bGrpOrphaned = true;
  cli();
  sched_lock();
  for ( hChild = 0 ; -1 != hChild ; hChild = get_next_thread( hChild ) )
  {
  Thread_s* psChild = get_thread_by_handle( hChild );
  Process_s* psParent = get_thread_by_handle( psChild->tr_hParent )->tr_psProcess;
    
  kassertw( NULL != psChild );

  if ( psChild == psThread ) {
  continue;
  }
  if ( psChild->tr_nState == TS_ZOMBIE ) {
  continue;
  }
    
  if ( psChild->tr_psProcess != hOurPGrp || psChild->tr_hParent == 1 ) {
  continue;
  }
  if ( (psParent->pgrp != pgrp) && (psParent->session == psChild->session) ) {
  bGrpOrphaned = false;
  }
  }
  */
	if ( bChildrenLeft )
	{
		send_signal( get_thread_by_handle( 1 ), SIGCHLD, true );

/*			printk( "Send SIGCHLD to init\n" ); */
	}

	send_signal( psParentThread, SIGCHLD, true );
	if ( ( nErrorCode & 0x7f ) == 0 )
	{
		set_signal_info( psParentThread, SIGCHLD, CLD_EXITED, psThread->tr_hThreadID, psProc->pr_nUID, ( nErrorCode >> 8 ) & 0xff );
	}
	else
	{
		set_signal_info( psParentThread, SIGCHLD, ( nErrorCode & 0x80 ) ? CLD_DUMPED : CLD_KILLED, psThread->tr_hThreadID, psProc->pr_nUID, nErrorCode & 0x7f );
	}
	psThread->tr_nState = TS_ZOMBIE;
	wake_up_queue( false, psThread->tr_psTermWaitList, nErrorCode, true );

	/* It stays the current thread until Schedule() has left its stack,
	 * which Thread_Delete() waits for before it frees the stack. */
	sched_unlock();

	for ( ;; )
	{
		Schedule();	/* Does not return */
		printk( "do_exit2(%s) : Schedule() returned!!!\n", psThread->tr_zName );
	}

	return ( 0 );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

int sys_exit_thread( int nErrorCode )
{
	return ( do_exit( nErrorCode ) );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

int sys_exit( int nErrorCode )
{
	Process_s *psProc = CURRENT_PROC;

	if( psProc->pr_psAioContext != NULL )
		aio_stop( psProc );

	sys_kill_proc( psProc->tc_hProcID, SIGKILL );
	if ( psProc->pr_bLinuxCalls )
	{
		/* exit_group(): the first thread ends last */
		wait_for_other_threads( true );
	}

	return ( do_exit( ( nErrorCode & 0xff ) << 8 ) );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

static Process_s *alloc_process( MemContext_s *psMemSeg )
{
	Process_s *psProc = kmalloc( sizeof( Process_s ), MEMF_CLEAR | MEMF_KERNEL | MEMF_LOCKED | MEMF_OKTOFAIL );

	if ( psProc == NULL )
	{
		printk( "Warning: alloc_process() no memory for process structure\n" );
		return ( NULL );
	}
	psProc->tc_psMemSeg = psMemSeg;

	psProc->pr_hSem = create_semaphore( "Process", 1, SEM_RECURSIVE );

	if ( psProc->pr_hSem < 0 )
	{
		int nError = psProc->pr_hSem;

		printk( "Warning: alloc_process() failed to create mutex (%d)\n", nError );
		kfree( psProc );
		return ( NULL );
	}

	psProc->pr_nHeapArea = -1;
	psProc->pr_hExecWait = -1;
	psProc->tc_hProcID = -1;

	psProc->pr_hPGroupID = -1;
	psProc->pr_nSession = -1;
	psProc->tc_zName[0] = '\0';

	atomic_inc( &g_sSysBase.ex_nProcessCount );

	return ( psProc );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

thread_id create_init_proc( const char *Name )
{
	Process_s *psProc = alloc_process( g_psKernelSeg );
	thread_id hThread = -1;

	if ( psProc != NULL )
	{
		Thread_s *psThread;

		psProc->pr_psImageContext = create_image_ctx();
		psProc->pr_psSemContext = create_semaphore_context();

		psThread = Thread_New( psProc );

		set_idle_thread( psThread );

		psThread->tr_nUMask = S_IWGRP | S_IWOTH;

		psProc->pr_psFirstThread = psThread;
		
		/* Prepare kernel stack */
		SysCallRegs_s* psRegs = (SysCallRegs_s*)( psThread->tc_plKStack - sizeof( SysCallRegs_s ) / 4 - 1 );
		memset( psRegs, 0, sizeof( SysCallRegs_s ) );
		
		psRegs->ds = DS_KERNEL;
		psRegs->es = DS_KERNEL;
		psRegs->fs = DS_KERNEL;
		psRegs->gs = DS_KERNEL;
		psRegs->eip = (uint32)system_init;
		psRegs->cs = CS_KERNEL;
		psRegs->eflags = get_cpu_flags();
		psRegs->oldesp = (uint32)psThread->tc_plKStack;
		psRegs->oldss = DS_KERNEL;	

		hThread = MArray_Insert( &g_sThreadTable, psThread, false );
		psThread->tr_hThreadID = hThread;
		psProc->pr_hFirstThread = hThread;

		psProc->tc_hProcID = MArray_Insert( &g_sProcessTable, psProc, false );

		strcpy( psProc->tc_zName, Name );
		strcpy( psThread->tr_zName, Name );

		psProc->tc_hParent = -1;

		psProc->pr_psIoContext = fs_alloc_ioctx( FD_SETSIZE );

		psThread->tr_pESP = (void*)psRegs;
		psThread->tr_pEIP = exit_from_sys_call;
	}
	printk( "Start init thread\n" );
	DoSchedule( NULL );
	return ( hThread );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

thread_id create_idle_thread( const char *Name )
{
	Process_s *psProc = get_proc_by_handle( 0 );
	thread_id hThread = -1;
	Thread_s *psThread;

	psThread = Thread_New( psProc );

	set_idle_thread( psThread );

	psThread->tr_nPriority = -999;

	/* Prepare kernel stack */
	SysCallRegs_s* psRegs = (SysCallRegs_s*)( psThread->tc_plKStack - sizeof( SysCallRegs_s ) / 4 - 1 );
	memset( psRegs, 0, sizeof( SysCallRegs_s ) );
		
	psRegs->ds = DS_KERNEL;
	psRegs->es = DS_KERNEL;
	psRegs->fs = DS_KERNEL;
	psRegs->gs = DS_KERNEL;
	psRegs->eip = (uint32)idle_loop;
	psRegs->cs = CS_KERNEL;
	psRegs->eflags = get_cpu_flags();
	psRegs->oldesp = (uint32)psThread->tc_plKStack;
	psRegs->oldss = DS_KERNEL;
	
	hThread = MArray_Insert( &g_sThreadTable, psThread, false );
	psThread->tr_hThreadID = hThread;

	strcpy( psThread->tr_zName, Name );

	psThread->tr_pESP = (void*)psRegs;
	psThread->tr_pEIP = exit_from_sys_call;

	DoSchedule( NULL );
	return ( hThread );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

/**
 * Lets the parent of a process go on, if it waits in fork_and_wait() for
 * this process to start a program or to end.
 */
void end_exec_wait( Process_s *psProc )
{
	sem_id hExecWait = psProc->pr_hExecWait;

	if ( hExecWait >= 0 )
	{
		psProc->pr_hExecWait = -1;
		unlock_semaphore( hExecWait );
	}
}

/**
 * Makes a new process that is a copy of the caller.
 * \param psRegs the registers of the caller's system call.
 * \param pzName the name of the new process, or NULL for the caller's.
 * \param nStack the stack pointer of the new process, or 0 for the
 *     caller's.
 * \param bWaitForExec do not return in the caller before the new process
 *     has started a program or has ended.
 * \return the id of the new process, or a negative error code.
 */
static thread_id do_fork( SysCallRegs_s *psRegs, const char *pzName, uint32 nStack, bool bWaitForExec )
{
	sem_id hExecWait = -1;
	Thread_s *psParentThread;
	Thread_s *psNewThread;
	Process_s *psProc;
	Process_s *psParent;
	MemContext_s *psMemSeg;
	proc_id hParentID;
	thread_id hNewThread = -1;
	int i;
	int nFlg;
	int nError;

	psParentThread = CURRENT_THREAD;
	psParent = psParentThread->tr_psProcess;
	hParentID = psParent->tc_hProcID;
	

	if ( bWaitForExec )
	{
		hExecWait = create_semaphore( "exec_wait", 0, 0 );
		if ( hExecWait < 0 )
		{
			return ( hExecWait );
		}
	}
	psMemSeg = clone_mem_context( psParent->tc_psMemSeg );

	if ( psMemSeg == NULL )
	{
		nError = -ENOMEM;
		goto error1;
	}
	
	psProc = alloc_process( psMemSeg );

	if ( psProc == NULL )
	{
		nError = -ENOMEM;
		goto error2;
	}
	
	psNewThread = Thread_New( psProc );

	if ( psNewThread == NULL )
	{
		nError = -ENOMEM;
		goto error3;
	}

	psNewThread->tr_hParent = psParentThread->tr_hThreadID;
	psNewThread->tr_nSysTraceMask = psParentThread->tr_nSysTraceMask;
	psNewThread->tr_nUMask = psParentThread->tr_nUMask;
	psNewThread->tr_pThreadData = psParentThread->tr_pThreadData;
	psNewThread->tr_nUStackSize = psParentThread->tr_nUStackSize;
	psNewThread->tr_nAltStack = psParentThread->tr_nAltStack;
	psNewThread->tr_nAltStackSize = psParentThread->tr_nAltStackSize;

	if ( psParentThread->tr_nStackArea != -1 )
	{
		AreaInfo_s sInfo;
		MemArea_s *psArea;

		get_area_info( psParentThread->tr_nStackArea, &sInfo );
		psArea = get_area( psMemSeg, ( uint32 )sInfo.pAddress );

		psNewThread->tr_nStackArea = -1;
		if ( psArea != NULL )
		{
			psNewThread->tr_nStackArea = psArea->a_nAreaID;
			put_area( psArea );
		}
		else
		{
			printk( "Error: fork() could not find stack area in child\n" );
		}
	}
	
	psProc->pr_nUID = psParent->pr_nUID;
	psProc->pr_nEUID = psParent->pr_nEUID;
	psProc->pr_bLinuxCalls = psParent->pr_bLinuxCalls;
	psProc->pr_nBrk = psParent->pr_nBrk;
	psProc->pr_nSUID = psParent->pr_nSUID;
	psProc->pr_nFSUID = psParent->pr_nFSUID;
	psProc->pr_nGID = psParent->pr_nGID;
	psProc->pr_nEGID = psParent->pr_nEGID;
	psProc->pr_nSGID = psParent->pr_nSGID;
	psProc->pr_nFSGID = psParent->pr_nFSGID;
	psProc->pr_nNumGroups = psParent->pr_nNumGroups;

	memcpy( psProc->pr_anGroups, psParent->pr_anGroups, sizeof( psProc->pr_anGroups ) );
	memcpy( psProc->pr_anTLDBitmap, psParent->pr_anTLDBitmap, sizeof( psProc->pr_anTLDBitmap ) );


	psProc->pr_hPGroupID = psParent->pr_hPGroupID;
	psProc->pr_nSession = psParent->pr_nSession;

	psProc->pr_psFirstThread = psNewThread;
	psProc->pr_hExecWait = hExecWait;

	if ( pzName != NULL )
	{
		if ( strncpy_from_user( psProc->tc_zName, pzName, OS_NAME_LENGTH ) < 0 )
		{
			printk( "fork() got invalid pointer (%p) from user space\n", pzName );
		}
	}
	else
	{
		strcpy( psProc->tc_zName, psParent->tc_zName );
	}
	strcpy( psNewThread->tr_zName, psProc->tc_zName );


	psProc->tc_hParent = hParentID;
	psNewThread->tr_nPriority = psParentThread->tr_nPriority;
	psNewThread->tr_nQuantum = psParentThread->tr_nQuantum;
	
      /*** Clone file descriptors and cwd ***/
  
	psProc->pr_psIoContext = fs_clone_io_context( psParent->pr_psIoContext );

	if ( psProc->pr_psIoContext == NULL )
	{
		nError = -ENOMEM;
		goto error4;
	}
	
	psProc->pr_psSemContext = clone_semaphore_context( psParent->pr_psSemContext, hParentID );

	if ( psProc->pr_psSemContext == NULL )
	{
		nError = -ENOMEM;
		goto error5;
	}
		
	psProc->pr_psImageContext = clone_image_context( psParent->pr_psImageContext, psMemSeg );

	if ( psProc->pr_psImageContext == NULL )
	{
		nError = -ENOMEM;
		goto error6;
	}
	
      /*** Clone signal handlers ***/

	for ( i = 0; i < _NSIG; ++i )
	{
		psNewThread->tr_apsSigHandlers[i] = psParentThread->tr_apsSigHandlers[i];
	}
	if ( psParent->pr_nHeapArea != -1 )
	{
		AreaInfo_s sInfo;
		MemArea_s *psArea;

		psArea = NULL;
		if ( get_area_info( psParent->pr_nHeapArea, &sInfo ) >= 0 )
		{
			psArea = get_area( psMemSeg, ( uint32 )sInfo.pAddress );
		}

		psProc->pr_nHeapArea = -1;
		if ( psArea == NULL )
		{
			printk( "Error1: fork() could not find heap area in child!!\n" );
		}
		else
		{
			psProc->pr_nHeapArea = psArea->a_nAreaID;
			put_area( psArea );
		}
	}
	
	/* Copy FPU state and flags */
	if ( psParentThread->tr_nFlags & TF_FPU_USED )
	{
		if ( psParentThread->tr_nFlags & TF_FPU_DIRTY )
		{
			save_fpu_state( &psParentThread->tc_FPUState );
			psParentThread->tr_nFlags &= ~TF_FPU_DIRTY;
			stts();
		}
		
		memcpy( &psNewThread->tc_FPUState, &psParentThread->tc_FPUState, sizeof( union i3FPURegs_u ) );
	}
	psNewThread->tr_nFlags = psParentThread->tr_nFlags;

	psNewThread->tr_pESP -= sizeof( SysCallRegs_s );
	memcpy( psNewThread->tr_pESP, psRegs, sizeof( SysCallRegs_s ) );
	( ( SysCallRegs_s * ) psNewThread->tr_pESP )->eax = 0;
	if ( nStack != 0 )
	{
		( ( SysCallRegs_s * ) psNewThread->tr_pESP )->oldesp = nStack;
	}


	psNewThread->tr_pEIP = exit_from_sys_call;

	if ( NULL != pzName )
	{
		char zBuf[16];

		sprintf( zBuf, "(%d)", psNewThread->tr_hThreadID );
		strcat( psNewThread->tr_zName, zBuf );
	}
      again:
	nFlg = cli();
	sched_lock();
	psProc->tc_hProcID = MArray_Insert( &g_sProcessTable, psProc, true );

	if ( psProc->tc_hProcID >= 0 )
	{
		hNewThread = MArray_Insert( &g_sThreadTable, psNewThread, true );
		psNewThread->tr_hThreadID = hNewThread;
		psProc->pr_hFirstThread = hNewThread;

		if ( hNewThread < 0 )
		{
			MArray_Remove( &g_sProcessTable, psProc->tc_hProcID );
		}
		else
		{
			update_semaphore_context( psProc->pr_psSemContext, psProc->tc_hProcID );
			add_thread_to_ready( psNewThread );	/* Add thread to the 'ready' list */
		}
	}
	else
	{
		hNewThread = psProc->tc_hProcID;
	}

	sched_unlock();
	put_cpu_flags( nFlg );


	if ( hNewThread == -ENOMEM )
	{
		shrink_caches( 65536 );
		goto again;
	}
	if ( hExecWait >= 0 )
	{
		if ( hNewThread >= 0 )
		{
			lock_semaphore_ex( hExecWait, 1, SEM_NOSIG, INFINITE_TIMEOUT );
		}
		delete_semaphore( hExecWait );
	}
	return ( hNewThread );
      error6:
	exit_free_semaphores( psProc );
//    free_sem_context( psProc->pr_psSemContext );
      error5:
	fs_free_ioctx( psProc->pr_psIoContext );
      error4:
	Thread_Delete( psNewThread );
      error3:
	// Should delete process here, but there is not a 1-1 correspondance between Create/Delete process :(
      error2:
	delete_mem_context( psMemSeg );
      error1:
	if ( hExecWait >= 0 )
	{
		delete_semaphore( hExecWait );
	}
	return ( nError );
}

thread_id sys_Fork( SysCallRegs_s *psRegs )
{
	/* fork() of the Linux-shaped calls has no arguments */
	const char *const pzName = CURRENT_PROC->pr_bLinuxCalls ? NULL : ( const char * )psRegs->ebx;

	return ( do_fork( psRegs, pzName, 0, false ) );
}

/** Starts a kernel process with a name of its own (Fork() in init.c). */
thread_id kernel_fork( SysCallRegs_s *psRegs )
{
	return ( do_fork( psRegs, ( const char * )psRegs->ebx, 0, false ) );
}

/**
 * vfork(), and clone() as posix_spawn() uses it: a new process, and the
 * caller sleeps until that process has started a program or has ended.
 * On Linux the new process runs in the memory of the caller until then.
 * Here it has a copy, as after fork(): what it writes to memory the caller
 * never sees.
 * \param nStack the stack pointer of the new process, or 0 for the
 *     caller's.
 */
thread_id fork_and_wait( SysCallRegs_s *psRegs, uint32 nStack )
{
	return ( do_fork( psRegs, NULL, nStack, true ) );
}
