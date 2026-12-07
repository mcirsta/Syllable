/*
 *  The Syllable kernel
 *  Futexes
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
 * Futexes of the Linux-shaped system calls: a thread waits on a word of
 * its memory until another thread of the same process wakes it. The C
 * library builds its locks and conditions on this.
 *
 * A futex is known by the memory context and the address, so it works
 * between the threads of one process only.
 */

#include <kernel/types.h>
#include <kernel/schedule.h>
#include <kernel/areas.h>
#include <kernel/time.h>
#include <kernel/irq.h>
#include <kernel/kdebug.h>
#include <posix/errno.h>
#include <macros.h>

#include <inc/scheduler.h>
#include <inc/areas.h>

typedef struct _FutexWaiter FutexWaiter_s;
struct _FutexWaiter
{
	FutexWaiter_s *fw_psNext;
	FutexWaiter_s *fw_psPrev;
	MemContext_s *fw_psContext;
	uint32 fw_nAddress;
	thread_id fw_hThread;
	bool fw_bWoken;
};

/* All waiting threads, the one that waits longest first. Protected by the
 * scheduler lock.
 */
static FutexWaiter_s *g_psFirstWaiter;
static FutexWaiter_s *g_psLastWaiter;

static void futex_unlink( FutexWaiter_s *psWaiter )
{
	if ( psWaiter->fw_psPrev != NULL )
	{
		psWaiter->fw_psPrev->fw_psNext = psWaiter->fw_psNext;
	}
	else
	{
		g_psFirstWaiter = psWaiter->fw_psNext;
	}
	if ( psWaiter->fw_psNext != NULL )
	{
		psWaiter->fw_psNext->fw_psPrev = psWaiter->fw_psPrev;
	}
	else
	{
		g_psLastWaiter = psWaiter->fw_psPrev;
	}
}

/**
 * Waits until futex_wake() is called for the address, if the word there
 * still holds nValue.
 * \param nAddress address of the word, in the memory of the caller.
 * \param nValue what the word is expected to hold.
 * \param nTimeOut how long to wait, in microseconds, or INFINITE_TIMEOUT.
 * \return 0 when woken, -EAGAIN if the word holds something else,
 *     -ETIMEDOUT, -EINTR when a signal came, -EFAULT.
 */
status_t futex_wait( uint32 nAddress, uint32 nValue, bigtime_t nTimeOut )
{
	Thread_s *psThread = CURRENT_THREAD;
	FutexWaiter_s sWaiter;
	WaitQueue_s sSleepNode;
	bool bTimed = ( nTimeOut != INFINITE_TIMEOUT );
	int nFlg;

	if ( ( nAddress & 3 ) != 0 )
	{
		return ( -EINVAL );
	}
	/* brings the page in, so that it can be read with the scheduler locked */
	if ( verify_mem_area( ( void * )nAddress, sizeof( uint32 ), false ) < 0 )
	{
		return ( -EFAULT );
	}
	sWaiter.fw_psContext = psThread->tr_psProcess->tc_psMemSeg;
	sWaiter.fw_nAddress = nAddress;
	sWaiter.fw_hThread = psThread->tr_hThreadID;
	sWaiter.fw_bWoken = false;
	sWaiter.fw_psNext = NULL;

	sSleepNode.wq_nResumeTime = get_system_time() + nTimeOut;
	sSleepNode.wq_hThread = psThread->tr_hThreadID;
	sSleepNode.wq_bIsMember = false;

	nFlg = cli();
	sched_lock();

	/* The word is compared and the thread put on the list in one step: a
	 * thread that changes the word and then wakes cannot come in between.
	 */
	if ( *( ( volatile uint32 * )nAddress ) != nValue )
	{
		sched_unlock();
		put_cpu_flags( nFlg );
		return ( -EAGAIN );
	}
	/* A signal that came since the thread entered the kernel found it
	 * running and woke nobody: it must not go to sleep on top of it.
	 */
	if ( is_signal_pending() )
	{
		sched_unlock();
		put_cpu_flags( nFlg );
		return ( -EINTR );
	}
	sWaiter.fw_psPrev = g_psLastWaiter;
	if ( g_psLastWaiter != NULL )
	{
		g_psLastWaiter->fw_psNext = &sWaiter;
	}
	else
	{
		g_psFirstWaiter = &sWaiter;
	}
	g_psLastWaiter = &sWaiter;

	if ( bTimed )
	{
		psThread->tr_nState = TS_SLEEP;
		add_to_sleeplist( false, &sSleepNode );
	}
	else
	{
		psThread->tr_nState = TS_WAIT;
	}
	sched_unlock();
	put_cpu_flags( nFlg );

	Schedule();

	if ( bTimed )
	{
		remove_from_sleeplist( &sSleepNode );
	}
	nFlg = cli();
	sched_lock();
	if ( sWaiter.fw_bWoken == false )
	{
		futex_unlink( &sWaiter );
	}
	sched_unlock();
	put_cpu_flags( nFlg );

	if ( sWaiter.fw_bWoken )
	{
		return ( 0 );
	}
	if ( bTimed && sSleepNode.wq_nResumeTime <= get_system_time() )
	{
		return ( -ETIMEDOUT );
	}
	return ( -EINTR );
}

/**
 * Wakes threads that wait on an address, and moves others to wait on
 * another address.
 * \param nAddress address of the word, in the memory of the caller.
 * \param nWake how many threads to wake at most.
 * \param nRequeue how many of the rest to move at most.
 * \param nNewAddress the address they wait on from then on.
 * \return the number of threads woken.
 */
int futex_requeue( uint32 nAddress, int nWake, int nRequeue, uint32 nNewAddress )
{
	MemContext_s *psCtx = CURRENT_PROC->tc_psMemSeg;
	FutexWaiter_s *psWaiter;
	FutexWaiter_s *psNext;
	int nWoken = 0;
	int nFlg;

	nFlg = cli();
	sched_lock();
	for ( psWaiter = g_psFirstWaiter; psWaiter != NULL; psWaiter = psNext )
	{
		psNext = psWaiter->fw_psNext;
		if ( psWaiter->fw_psContext != psCtx || psWaiter->fw_nAddress != nAddress )
		{
			continue;
		}
		if ( nWoken < nWake )
		{
			Thread_s *psThread = get_thread_by_handle( psWaiter->fw_hThread );

			/* the waiter lies on the stack of its thread: not touched after this */
			futex_unlink( psWaiter );
			psWaiter->fw_bWoken = true;
			if ( psThread != NULL && ( psThread->tr_nState == TS_WAIT || psThread->tr_nState == TS_SLEEP ) )
			{
				add_thread_to_ready( psThread );
			}
			nWoken++;
		}
		else if ( nRequeue > 0 )
		{
			psWaiter->fw_nAddress = nNewAddress;
			nRequeue--;
		}
		else
		{
			break;
		}
	}
	if ( nWoken > 0 )
	{
		g_bNeedSchedule = true;
	}
	sched_unlock();
	put_cpu_flags( nFlg );
	return ( nWoken );
}

/** Wakes at most nCount threads that wait on an address. Returns how many. */
int futex_wake( uint32 nAddress, int nCount )
{
	return ( futex_requeue( nAddress, nCount, 0, 0 ) );
}

/**
 * For a thread that ends: clears the word that set_tid_address() or
 * clone() named and wakes who waits on it, which is how the C library
 * learns that the thread is gone.
 */
void futex_thread_exit( Thread_s *psThread )
{
	int *pnTid = psThread->tr_pnClearTid;
	int nZero = 0;

	if ( pnTid == NULL )
	{
		return;
	}
	psThread->tr_pnClearTid = NULL;
	/* nothing to tell when it is the last thread: the memory goes with it */
	if ( atomic_read( &psThread->tr_psProcess->pr_nLivingThreadCount ) > 1 && memcpy_to_user( pnTid, &nZero, sizeof( nZero ) ) >= 0 )
	{
		futex_wake( ( uint32 )pnTid, 1 );
	}
}
