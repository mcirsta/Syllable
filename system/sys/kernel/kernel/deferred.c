/*
 *  The Syllable kernel
 *  Work that an interrupt handler leaves for a thread
 *
 *  This program is free software; you can redistribute it and/or
 *  modify it under the terms of version 2 of the GNU Library
 *  General Public License as published by the Free Software
 *  Foundation.
 *
 *  This program is distributed in the hope that it will be useful,
 *  but WITHOUT ANY WARRANTY; without even the implied warranty of
 *  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *  GNU Library General Public License for more details.
 *
 *  You should have received a copy of the GNU Library General Public
 *  License along with this program; if not, write to the Free
 *  Software Foundation, Inc., 59 Temple Place - Suite 330, Boston,
 *  MA 02111-1307, USA
 */

#include <posix/errno.h>
#include <kernel/types.h>
#include <kernel/kdebug.h>
#include <kernel/malloc.h>
#include <kernel/semaphore.h>
#include <kernel/spinlock.h>
#include <kernel/threads.h>
#include <kernel/deferred.h>
#include <macros.h>

#include "inc/scheduler.h"

struct DeferredWork
{
	DeferredWork_s*		dw_psNext;	/* in the list of scheduled work */
	deferred_function*	dw_pfFunction;
	void*			dw_pData;
	bool			dw_bScheduled;
};

SPIN_LOCK( g_sDeferredLock, "deferred_lock" );

/* Scheduled work, in the order it was scheduled, and the work whose function
   is being run. Both under g_sDeferredLock. */
static DeferredWork_s *g_psFirst;
static DeferredWork_s *g_psLast;
static DeferredWork_s *g_psRunning;

static sem_id g_hDeferredWait;		/* the thread waits here for work */
static sem_id g_hDeferredDone;		/* delete_deferred_work() waits here for a function to return */
static sem_id g_hDeferredStart;		/* guards the start of the thread */
static thread_id g_hDeferredThread = -1;

static int deferred_thread( void *pData )
{
	for ( ;; )
	{
		DeferredWork_s *psWork;
		uint32 nFlags = spinlock_disable( &g_sDeferredLock );

		psWork = g_psFirst;
		if ( psWork == NULL )
		{
			spinunlock_and_suspend( g_hDeferredWait, &g_sDeferredLock, nFlags, INFINITE_TIMEOUT );
			continue;
		}
		g_psFirst = psWork->dw_psNext;
		if ( g_psFirst == NULL )
		{
			g_psLast = NULL;
		}
		/* Scheduled again from here on, the function runs once more: what
		   it is told about may come after it has looked. */
		psWork->dw_bScheduled = false;
		g_psRunning = psWork;
		spinunlock_enable( &g_sDeferredLock, nFlags );

		psWork->dw_pfFunction( psWork->dw_pData );

		nFlags = spinlock_disable( &g_sDeferredLock );
		g_psRunning = NULL;
		spinunlock_enable( &g_sDeferredLock, nFlags );
		wakeup_sem( g_hDeferredDone, true );
	}
	return ( 0 );
}

/**
 * Creates a piece of work for schedule_deferred_work().
 * \ingroup DriverAPI
 * \par Note:
 * The function is run by a thread that all drivers share. It must be
 * short: it may wait for a lock that is held briefly, and not for a
 * device or for a time to pass.
 * \param pfFunction the function that does the work.
 * \param pData what the function is called with.
 * \return the work, or NULL.
 * \sa delete_deferred_work()
 */
DeferredWork_s* create_deferred_work( deferred_function* pfFunction, void* pData )
{
	DeferredWork_s *psWork = kmalloc( sizeof( DeferredWork_s ), MEMF_KERNEL | MEMF_CLEAR | MEMF_OKTOFAIL );

	if ( psWork == NULL )
	{
		return ( NULL );
	}
	psWork->dw_pfFunction = pfFunction;
	psWork->dw_pData = pData;

	/* The thread is started with the first work there is for it. */
	LOCK( g_hDeferredStart );
	if ( g_hDeferredThread < 0 )
	{
		g_hDeferredThread = spawn_kernel_thread( "deferred_work", deferred_thread, URGENT_DISPLAY_PRIORITY, DEFAULT_KERNEL_STACK, NULL );
		if ( g_hDeferredThread >= 0 )
		{
			wakeup_thread( g_hDeferredThread, false );
		}
	}
	UNLOCK( g_hDeferredStart );
	if ( g_hDeferredThread < 0 )
	{
		kfree( psWork );
		return ( NULL );
	}
	return ( psWork );
}

/**
 * Has the function of a piece of work run soon, by the kernel's thread for
 * deferred work.
 * \ingroup DriverAPI
 * \par Note:
 * May be called from an interrupt handler. Work that is scheduled and has
 * not started yet is not scheduled a second time. Work whose function is
 * running is: the function then runs once more.
 * \sa create_deferred_work()
 */
void schedule_deferred_work( DeferredWork_s* psWork )
{
	uint32 nFlags = spinlock_disable( &g_sDeferredLock );
	bool bWake = false;

	if ( psWork->dw_bScheduled == false )
	{
		psWork->dw_bScheduled = true;
		psWork->dw_psNext = NULL;
		if ( g_psLast != NULL )
		{
			g_psLast->dw_psNext = psWork;
		}
		else
		{
			g_psFirst = psWork;
		}
		g_psLast = psWork;
		bWake = true;
	}
	spinunlock_enable( &g_sDeferredLock, nFlags );
	if ( bWake )
	{
		wakeup_sem( g_hDeferredWait, false );
	}
}

/**
 * Deletes a piece of work.
 * \ingroup DriverAPI
 * \par Note:
 * Work that is scheduled is taken back. If the function is running, the
 * call returns when the function has: nothing of the driver is in use by
 * it afterwards. The caller sees to it that the work is not scheduled
 * again meanwhile, and does not call this from the function itself.
 */
void delete_deferred_work( DeferredWork_s* psWork )
{
	uint32 nFlags = spinlock_disable( &g_sDeferredLock );

	if ( psWork->dw_bScheduled )
	{
		DeferredWork_s **ppsLink;
		DeferredWork_s *psPrev = NULL;

		for ( ppsLink = &g_psFirst; *ppsLink != psWork; ppsLink = &( *ppsLink )->dw_psNext )
		{
			psPrev = *ppsLink;
		}
		*ppsLink = psWork->dw_psNext;
		if ( g_psLast == psWork )
		{
			g_psLast = psPrev;
		}
	}
	while ( g_psRunning == psWork )
	{
		spinunlock_and_suspend_ex( g_hDeferredDone, &g_sDeferredLock, nFlags, SEM_NOSIG, INFINITE_TIMEOUT );
		nFlags = spinlock_disable( &g_sDeferredLock );
	}
	spinunlock_enable( &g_sDeferredLock, nFlags );
	kfree( psWork );
}

void init_deferred_work( void )
{
	g_hDeferredWait = create_semaphore( "deferred_wait", 0, 0 );
	g_hDeferredDone = create_semaphore( "deferred_done", 0, 0 );
	g_hDeferredStart = create_semaphore( "deferred_start", 1, 0 );
}
