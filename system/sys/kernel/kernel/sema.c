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
#include <kernel/kdebug.h>
#include <kernel/semaphore.h>
#include <kernel/time.h>
#include <kernel/spinlock.h>
#include <kernel/seqlock.h>
#include <kernel/stdlib.h>
#include <kernel/schedule.h>
#include <kernel/malloc.h>
#include <kernel/debugcheck.h>
#include <posix/errno.h>
#include <macros.h>

#include <inc/semaphore.h>
#include <inc/scheduler.h>
#include <inc/sysbase.h>
#include <inc/smp.h>
#ifdef __LOCK_ORDER_CHECK__
#include <inc/lockorder.h>
#endif

/* Selective debugging level overrides */
#ifdef KERNEL_DEBUG_SEMA
#undef DEBUG_LIMIT
#define DEBUG_LIMIT KERNEL_DEBUG_SEMA
#endif

/* All semaphores, by their id. The table grows while semaphores in it are
 * used: see sem_slot().
 *
 * The memory of a semaphore stays with its id and is never freed, so that a
 * processor may look at a semaphore, and try to take it, without a lock: at
 * worst it finds it deleted. Deleted ones are used again, the one deleted
 * first before the others, and not before there are SEM_KEEP_FREE of them:
 * an id used by mistake after its semaphore is gone should find nothing. */
#define SEM_KEEP_FREE	256

static struct
{
	Semaphore_s **volatile st_apsSemaphores;
	volatile int st_nMaxCount;
	int st_nNextID;		/* The lowest id that was never used */
	Semaphore_s *st_psFirstFree;
	Semaphore_s *st_psLastFree;
	int st_nFreeCount;
} g_sSemaphores = { .st_nNextID = 1 };	/* 0 is no id */

/* Guards the table: where it is, and the deleted semaphores. */
static SPIN_LOCK( g_sSemListSpinLock, "semlist_slock" );

/* Guard the semaphores, each those whose ids end in its number: what is in
 * the semaphore, and that it is not deleted. Two processors that use two
 * semaphores seldom wait for each other. Each has a cache line of its own.
 * A semaphore nobody waits for is taken and released without: sem_change().
 *
 * The order: the lock of a semaphore, then the table's, then the scheduler's.
 * Nobody takes the locks of two semaphores, but for printk(), which wakes the
 * reader of the log and may be called with any of them held. */
#define SEM_LOCK_COUNT	64

static struct
{
	SpinLock_s sl_sLock;
} __attribute__(( aligned( 64 ) )) g_asSemLocks[SEM_LOCK_COUNT] = { [0 ... SEM_LOCK_COUNT - 1] = { INIT_SPIN_LOCK( "sem_slock" ) } };

static inline SpinLock_s *sem_lock( sem_id hSema )
{
	SpinLock_s *psLock = &g_asSemLocks[hSema & ( SEM_LOCK_COUNT - 1 )].sl_sLock;

	/* GCC is not to know where the address comes from: it computed it again
	 * for each field of the lock, 3 to 4% more instructions in a file call
	 * (2026-12-16). */
	__asm__( "" : "+r"( psLock ) );
	return ( psLock );
}

void dump_semaphore( Semaphore_s *psSema, bool bShort );

/**
 * \par Description:
 * Makes the table of semaphores larger. The table's lock is held.
 *
 * The old table is not freed: a processor that looks for a semaphore holds
 * no lock and may still read it. The old ones together are smaller than the
 * new one.
 */
static status_t expand_sem_table( void )
{
	int nNewCount = ( g_sSemaphores.st_nMaxCount == 0 ) ? 256 : ( g_sSemaphores.st_nMaxCount << 1 );
	Semaphore_s **apsNew = kmalloc( nNewCount * sizeof( *apsNew ), MEMF_KERNEL | MEMF_CLEAR | MEMF_NOBLOCK );

	if ( apsNew == NULL )
	{
		return ( -ENOMEM );
	}
	if ( g_sSemaphores.st_nMaxCount != 0 )
	{
		memcpy( apsNew, g_sSemaphores.st_apsSemaphores, g_sSemaphores.st_nMaxCount * sizeof( *apsNew ) );
	}
	/* The count last: who sees it sees the table it belongs to. */
	smp_wmb();
	g_sSemaphores.st_apsSemaphores = apsNew;
	smp_wmb();
	g_sSemaphores.st_nMaxCount = nNewCount;
	return ( 0 );
}

/**
 * \par Description:
 * Gives a new semaphore an id: that of a deleted one with its memory, or one
 * that was never used. Nobody finds the semaphore before publish_semaphore().
 *
 * \return The semaphore, or NULL if there is no memory.
 */
static Semaphore_s *alloc_semaphore( sem_id *phSema )
{
	Semaphore_s *psSema = NULL;
	Semaphore_s *psNew = NULL;
	int nFlg;

	for ( ;; )
	{
		nFlg = spinlock_disable( &g_sSemListSpinLock );
		if ( g_sSemaphores.st_nFreeCount > SEM_KEEP_FREE )
		{
			psSema = g_sSemaphores.st_psFirstFree;
			g_sSemaphores.st_psFirstFree = psSema->ss_psNextFree;
			g_sSemaphores.st_nFreeCount--;
			*phSema = psSema->ss_hTableID;
		}
		else if ( psNew != NULL && ( g_sSemaphores.st_nNextID < g_sSemaphores.st_nMaxCount || expand_sem_table() == 0 ) )
		{
			psSema = psNew;
			psNew = NULL;
			*phSema = psSema->ss_hTableID = g_sSemaphores.st_nNextID++;
			smp_wmb();
			g_sSemaphores.st_apsSemaphores[*phSema] = psSema;
		}
		spinunlock_enable( &g_sSemListSpinLock, nFlg );

		if ( psSema != NULL )
		{
			break;
		}
		if ( psNew != NULL )
		{
			/* There was not enough memory to expand the table: shrink
			 * caches and try again. */
			shrink_caches( 65536 );
			continue;
		}
		/* One size for both styles, as the memory is used for either later */
		psNew = kmalloc( sizeof( RWLock_s ), MEMF_KERNEL | MEMF_CLEAR | MEMF_OKTOFAIL );
		if ( psNew == NULL )
		{
			return ( NULL );
		}
		psNew->ss_bSlow = true;
	}
	if ( psNew != NULL )
	{
		kfree( psNew );
	}
	return ( psSema );
}

/**
 * \par Description:
 * Keeps the memory and the id of a deleted semaphore for a new one.
 */
static void free_semaphore( Semaphore_s *psSema )
{
	int nFlg = spinlock_disable( &g_sSemListSpinLock );

	psSema->ss_psNextFree = NULL;
	if ( g_sSemaphores.st_nFreeCount++ == 0 )
	{
		g_sSemaphores.st_psFirstFree = psSema;
	}
	else
	{
		g_sSemaphores.st_psLastFree->ss_psNextFree = psSema;
	}
	g_sSemaphores.st_psLastFree = psSema;
	spinunlock_enable( &g_sSemListSpinLock, nFlg );
}

/**
 * \par Description:
 * Returns the memory of the semaphore hSema, or NULL if there never was one.
 * The semaphore may be deleted, or not made yet.
 *
 * The table may grow meanwhile. The count is read before the table, so the
 * table is never smaller than the count; in an old table the memory is the
 * same, as it stays with the id.
 */
static inline Semaphore_s *sem_slot( sem_id hSema )
{
	if ( hSema >= 0 && hSema < g_sSemaphores.st_nMaxCount )
	{
		return ( g_sSemaphores.st_apsSemaphores[hSema] );
	}
	return ( NULL );
}

/**
 * \par Description:
 * Returns a pointer to the semaphore structure for the id hSema.
 * This function must only be executed while the lock of the semaphore
 * (sem_lock()) is held.  The semaphore is not deleted while that
 * lock is still held.
 */
Semaphore_s *get_semaphore_by_handle( sem_id hSema )
{
	Semaphore_s *psSema = sem_slot( hSema );

	return ( ( psSema != NULL && psSema->ss_hSemaID == hSema ) ? psSema : NULL );
}

/**
 * \par Description:
 * Same as get_semaphore_by_handle(), for who changes the count or the holder,
 * or waits: from here on others take the spinlock too, and do not change the
 * state with sem_change() alone, until sem_done().
 */
static Semaphore_s *sem_find( sem_id hSema )
{
	Semaphore_s *psSema = get_semaphore_by_handle( hSema );

	/* The compiler keeps nothing of the state from before in a register */
	if ( psSema != NULL && psSema->ss_bSlow == false )
	{
		__asm__ __volatile__( "lock; orl $1,%0" : "+m"( psSema->ss_nState ) : : "memory" );
	}
	return ( psSema );
}

/**
 * \par Description:
 * To be called before the spinlock is given up after sem_find(). While
 * somebody waits, who releases the semaphore has to take the spinlock.
 */
static inline void sem_done( Semaphore_s *psSema )
{
	if ( psSema != NULL && psSema->ss_hSemaID != 0 && psSema->ss_psWaitQueue == NULL && ( psSema->ss_nFlags & SEM_STYLE_MASK ) == SEMSTYLE_COUNTING )
	{
		smp_wmb();
		psSema->ss_bSlow = false;
	}
}

/**
 * \par Description:
 * Changes the count and the holder of a semaphore in one step, if they are
 * still what they were: without a spinlock, as Linux takes a mutex.
 */
static inline bool sem_change( Semaphore_s *psSema, int32 nState, thread_id hHolder, int32 nNewState, thread_id hNewHolder )
{
	bool bDone;

	_Static_assert( offsetof( Semaphore_s, ss_hHolder ) == offsetof( Semaphore_s, ss_nState ) + 4, "count and holder are changed as one" );
	__asm__ __volatile__( "lock; cmpxchg8b %1"
		: "=@ccz"( bDone ), "+m"( *( uint64 * )&psSema->ss_nState ), "+a"( nState ), "+d"( hHolder )
		: "b"( nNewState ), "c"( hNewHolder ) : "memory" );
	return ( bDone );
}

/* ss_nState with a count of nCount */
#define SEM_STATE( nCount )	( ( nCount ) * 2 )

/* The holder a lock is taken for: the thread, or -1, no thread, for the
 * boot code, which runs before the first thread is scheduled and has no
 * thread to read an id from. -1 is also a free semaphore's holder. */
static inline thread_id current_holder_id( Thread_s *psThread )
{
	return ( psThread != NULL ? psThread->tr_hThreadID : -1 );
}

/**
 * \par Description:
 * Takes a semaphore that is free, or that the thread may take again, and that
 * nobody waits for.
 *
 * \return false if it is not so: the caller needs the spinlock to find out why.
 */
static inline bool sem_take_free( sem_id hSema, int nCount, thread_id hMyThread )
{
	Semaphore_s *psSema = sem_slot( hSema );
	thread_id hHolder;
	int32 nState;

	if ( psSema == NULL )
	{
		return ( false );
	}
	do
	{
		nState = *( volatile int32 * )&psSema->ss_nState;
		hHolder = *( volatile thread_id * )&psSema->ss_hHolder;

		if ( ( nState & 1 ) != 0 || ( nState - SEM_STATE( nCount ) < 0 && ( hHolder != hMyThread || ( psSema->ss_nFlags & SEM_RECURSIVE ) == 0 ) ) )
		{
			return ( false );
		}
	}
	while ( sem_change( psSema, nState, hHolder, nState - SEM_STATE( nCount ), hMyThread ) == false );
#ifdef __LOCK_ORDER_CHECK__
	lockorder_got( psSema->ss_nLockClass );
#endif
	return ( true );
}

/**
 * \par Description:
 * Releases a semaphore that nobody waits for.
 *
 * \return false if somebody does, or if there is an error to report.
 */
static inline bool sem_release_free( sem_id hSema, int nCount )
{
	Semaphore_s *psSema = sem_slot( hSema );
	thread_id hHolder;
	int32 nState, nNewState;
#ifdef __LOCK_ORDER_CHECK__
	int nClass;
#endif

	if ( psSema == NULL )
	{
		return ( false );
	}
#ifdef __LOCK_ORDER_CHECK__
	nClass = psSema->ss_nLockClass;	/* Somebody may delete it once it is free */
#endif
	do
	{
		nState = *( volatile int32 * )&psSema->ss_nState;
		hHolder = *( volatile thread_id * )&psSema->ss_hHolder;
		nNewState = nState + SEM_STATE( nCount );

		if ( ( nState & 1 ) != 0 || ( nNewState > SEM_STATE( 1 ) && ( psSema->ss_nFlags & SEM_WARN_DBL_UNLOCK ) ) )
		{
			return ( false );
		}
	}
	while ( sem_change( psSema, nState, hHolder, nNewState, ( nNewState > 0 ) ? -1 : hHolder ) == false );
#ifdef __LOCK_ORDER_CHECK__
	lockorder_put( nClass );
#endif
	return ( true );
}

/** Create a semaphore.
 * \ingroup DriverAPI
 * \ingroup SysCalls
 * \par Description:
 *	Create a kernel semaphore. Since AtheOS is heavily
 *	multithreaded semaphores are a frequently used object both in
 *	user-space and inside the kernel. Semaphores are used for
 *	various types of syncronizations. Most often it is used to
 *	give mutual exclusive access to a shared resource but it can
 *	also be used as a wait-list (conditional variable) where
 *	threads add themself to the list waiting for a condition to be
 *	triggered and a external thread wake up one or more of the
 *	blocked threads.
 *
 *	The object returned by create_semaphore() can be used both as a
 *	counting semaphore, and as a condition variable. Whether it is
 *	used as a semaphore or a conditional variable depend on the functions
 *	used to acquire/release the semaphore.
 *
 *	A semaphore consist of a counter and a thread-list keeping
 *	track on threads waiting for the semaphore to be released.
 *
 *	When used as a counting semaphore the functions
 *	lock_semaphore() and unlock_semaphore() are used to acquire and
 *	release the semaphore. The counter is given a initial value
 *	through create_semaphore() and lock_semaphore() will decrease
 *	the counter and unlock_semaphore() will increase it. If
 *	lock_semaphore() cause the counter to be negative the calling
 *	thread will be blocked until the counter become positive
 *	again. If a call to unlock_semaphore() cause the counter to go
 *	from negative to positive the first thread in the wait-list
 *	will be waked up.
 *
 *	When used as a conditional variable the counter is ignored and
 *	the semaphore are controlled with sleep_on_sem(), wakeup_sem()
 *	and a few other functions. When a thread call sleep_on_sem()
 *	it will unconditionally be added to the semaphores thread-list
 *	and blocked. Another thread can then wake up the first or all
 *	threads in the list with wakeup_sem().
 *	
 * \param pzName
 *	Like most other objects in AtheOS a semaphore is named. The name
 *	is mostly used for debugging and don't have to be unique.
 * \param nCount
 *	The initial nesting count. Normally this is 1, but can be other
 *	values if the semaphore is not used as a simple mutex. If the
 *	semaphore will be used as a conditional variable the count value
 *	is not used.
 * \param nFlags
 *	Various flags describing how to create the semaphore.
 *		- SEM_RECURSIVE	Don't block if the semaphore is
 *				acquired multiple times by the same
 *				thread.
 * \return
 *	On success a positive handle is returned.
 *	\if document_driver_api
 *	On error a negative error code is returned.
 *	\endif
 *	\if document_syscalls
 *	On error -1 is returned "errno" will receive the error code.
 *	\endif
 * \sa	delete_semaphore(), lock_semaphore(), lock_semaphore_ex(),
 *	unlock_semaphore(), unlock_semaphore_ex(), sleep_on_sem(),
 *	wakeup_sem(), unlock_and_suspend()
 *	\if document_driver_api
 *	,spinunlock_and_suspend()
 *	\endif
 * \author	Kurt Skauen (kurt@atheos.cx)
 *****************************************************************************/


sem_id create_semaphore( const char *pzName, int nCount, uint32 nFlags )
{
	Semaphore_s *psSema;
	sem_id hSema;
	bool bCounting = ( nFlags & SEM_STYLE_MASK ) == SEMSTYLE_COUNTING;

	if ( bCounting == false && ( nFlags & SEM_STYLE_MASK ) != SEMSTYLE_RWLOCK )
	{
		return ( -EINVAL );
	}

	psSema = alloc_semaphore( &hSema );
	if ( psSema == NULL )
	{
		return ( -ENOMEM );
	}

	psSema->ss_hHolder = -1;
	psSema->ss_lNestCount = 0;
	if ( bCounting )
	{
		if ( ( nFlags & SEM_RECURSIVE ) && nCount <= 0 )
		{
			psSema->ss_hHolder = current_holder_id( CURRENT_THREAD );
		}
		psSema->ss_lNestCount = nCount;
	}
	strncpy( psSema->ss_zName, pzName, OS_NAME_LENGTH );
	psSema->ss_zName[OS_NAME_LENGTH - 1] = '\0';
	psSema->ss_nFlags = nFlags;
#ifdef SYLLABLE_DEBUG_CHECKS
	psSema->ss_bIsLock = bCounting && nCount == 1;
#endif
#ifdef __LOCK_ORDER_CHECK__
	psSema->ss_nLockClass = ( ( bCounting && nCount == 1 ) || bCounting == false ) ? lockorder_class( psSema->ss_zName ) : 0;
#endif
	/* From here on others find it, first those with the spinlock, then all */
	smp_wmb();
	psSema->ss_hSemaID = hSema;
	sem_done( psSema );

	atomic_inc( &g_sSysBase.ex_nSemaphoreCount );
	return ( hSema );
}

/** Delete a kernel semaphore.
 * \ingroup DriverAPI
 * \ingroup SysCalls
 * \par Description:
 *	Delete a semaphore previously created with create_semaphore().
 *	Resources consumed by the semaphore will be released and
 *	all threads currently blocked on the semaphore will be waked
 *	up and the blocking function will return an error code.
 * \param hSema
 *	Semaphore handle returned by a previous call to create_semaphore()
 * \return
 *	On success 0 is returned.
 *	\if document_driver_api
 *	On error a negative error code is returned.
 *	\endif
 *	\if document_syscalls
 *	On error -1 is returned "errno" will receive the error code.
 *	\endif
 * \sa	create_semaphore(), lock_semaphore(), lock_semaphore_ex(),
 *	unlock_semaphore(), unlock_semaphore_ex(), sleep_on_sem(),
 *	wakeup_sem(), unlock_and_suspend()
 *	\if document_driver_api
 *	,spinunlock_and_suspend()
 *	\endif
 * \author	Kurt Skauen (kurt@atheos.cx)
 *****************************************************************************/

status_t delete_semaphore( sem_id hSema )
{
	Semaphore_s *psSema;
	RWWaiter_s *psWaiters = NULL;
	RWHolder_s *psHolders = NULL;
	int nFlg;

	if ( 0 == hSema )
	{
		printk( "Error : attempt to delete semaphore 0\n" );
		return ( -EINVAL );
	}

	nFlg = spinlock_disable( sem_lock( hSema ) );
	psSema = sem_find( hSema );
	if ( psSema != NULL )
	{
#ifdef __LOCK_ORDER_CHECK__
		if ( ( psSema->ss_nFlags & SEM_STYLE_MASK ) == SEMSTYLE_COUNTING )
		{
			int nCount;

			/* A lock that is deleted while it is held, as tmpfs does with
			 * the lock of an inode, is not held after that. */
			for ( nCount = psSema->ss_lNestCount; nCount < 1; ++nCount )
			{
				lockorder_put( psSema->ss_nLockClass );
			}
		}
		else if ( ( psSema->ss_nFlags & SEM_STYLE_MASK ) == SEMSTYLE_RWLOCK )
		{
			RWHolder_s *psHolder;
			int nCount;

			/* The network code deletes the lock of an interface or a
			 * route while it holds it. */
			for ( psHolder = ( ( RWLock_s * ) psSema )->rw_psHolders; psHolder != NULL; psHolder = psHolder->rwh_psNext )
			{
				if ( psHolder->rwh_hThreadId != CURRENT_THREAD->tr_hThreadID )
				{
					continue;
				}
				for ( nCount = 0; nCount < psHolder->rwh_nReadCount; ++nCount )
				{
					lockorder_put( psSema->ss_nLockClass | LO_READ );
				}
				for ( nCount = 0; nCount < psHolder->rwh_nWriteCount; ++nCount )
				{
					lockorder_put( psSema->ss_nLockClass );
				}
			}
		}
#endif
		/* Nobody finds it any more. Who looks at its state alone is sent to
		 * the spinlock, as sem_done() is not called. */
		psSema->ss_hSemaID = 0;
		psSema->ss_hHolder = -1;

		/* Wake up all waiting threads. This is done before the lock of the
		 * semaphore is given up: a thread that finds its semaphore gone leaves
		 * its node, which is on its stack, in the queue and returns, and it
		 * cannot look for the semaphore until the lock is free. */
		wake_up_queue( true, psSema->ss_psWaitQueue, 0, true );
		psSema->ss_psWaitQueue = NULL;
		if ( ( psSema->ss_nFlags & SEM_STYLE_MASK ) == SEMSTYLE_RWLOCK )
		{
			RWLock_s *psRWLock = ( RWLock_s * ) psSema;
			RWWaiter_s *psWaiter;

			psWaiters = psRWLock->rw_psWaiters;
			psHolders = psRWLock->rw_psHolders;
			psRWLock->rw_psWaiters = NULL;
			psRWLock->rw_psHolders = NULL;

			for ( psWaiter = psWaiters; psWaiter != NULL; psWaiter = psWaiter->rww_psNext )
			{
				wake_up_queue( true, psWaiter->rww_psWaitQueue, 0, true );
			}
		}
	}
	spinunlock_enable( sem_lock( hSema ), nFlg );

	if ( psSema == NULL )
	{
		return ( -EINVAL );
	}

	/* Delete holder and waiter queues for reader-writer lock */
	while ( psWaiters != NULL )
	{
		RWWaiter_s *psNext = psWaiters->rww_psNext;

		kfree( psWaiters );
		psWaiters = psNext;
	}
	while ( psHolders != NULL )
	{
		RWHolder_s *psNext = psHolders->rwh_psNext;

		kfree( psHolders );
		psHolders = psNext;
	}

	free_semaphore( psSema );
	atomic_dec( &g_sSysBase.ex_nSemaphoreCount );

	return ( 0 );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/


/**
 * \par Description:
 * Releases all the kernel r-w semaphores currently held by this thread.
 * \par Locks Taken:
 * The semaphores', one after the other, and the scheduler's after each: the
 * caller holds none of them.
 */
void release_thread_semaphores( thread_id hThreadId )
{
	Semaphore_s *psSema;
	RWLock_s *psRWLock;
	int nFlg;
	int i, nLock;

	/* The ids of one lock after the other, so that each is taken once */
	for ( nLock = 0; nLock < SEM_LOCK_COUNT; ++nLock )
	{
		nFlg = spinlock_disable( sem_lock( nLock ) );
		for ( i = nLock; i < g_sSemaphores.st_nMaxCount; i += SEM_LOCK_COUNT )
		{
			psSema = get_semaphore_by_handle( i );
			if ( psSema == NULL )
				continue;

			if ( ( psSema->ss_nFlags & SEM_STYLE_MASK ) == SEMSTYLE_RWLOCK )
			{
				RWWaiter_s **ppsWaiter;
				RWHolder_s **ppsHolder;
				int loops = 0;

				/* Look for hold & wait requests referring to the thread */
				psRWLock = ( RWLock_s * ) psSema;

				/* Examine all waiters on all wait nodes */
				for ( ppsWaiter = &psRWLock->rw_psWaiters; ( *ppsWaiter ) != NULL; )
				{
					WaitQueue_s *psWaitNode = ( *ppsWaiter )->rww_psWaitQueue;
					RWWaiter_s *psRemove;

					if ( loops++ > 100000 )
					{
						printk( "Too many loops for waiter.\n" );
						break;
					}

					if ( psWaitNode != NULL )
					{
						/* Iterate over wait queue */
						do
						{
							if ( loops++ > 100000 )
							{
								printk( "Too many loops for wait node.\n" );
								break;
							}

							if ( psWaitNode->wq_hThread == hThreadId )
							{
								kerndbg( KERN_DEBUG, __FUNCTION__ "(): Found thread id %d " "waiting on RWLock %d.\n", hThreadId, psSema->ss_hSemaID );
								// remove_from_waitlist( &(*ppsWaiter)->rww_psWaitQueue, psWaitNode );

								/* Break if removing the last node */
								// if( psWaitNode->wq_psNext == psWaitNode )
								//      break;
							}


							/* Ignore memory -- it is allocated on someone's stack */
							psWaitNode = psWaitNode->wq_psNext;
						}
						while ( psWaitNode != ( *ppsWaiter )->rww_psWaitQueue );
					}

					/* If waiter is now empty, remove it */
					if ( ( *ppsWaiter )->rww_psWaitQueue == NULL )
					{
						kerndbg( KERN_DEBUG, __FUNCTION__ "(): Removing empty waiter from sema id %d.\n", psSema->ss_hSemaID );
						psRemove = ( *ppsWaiter );
						( *ppsWaiter ) = psRemove->rww_psNext;

						kfree( psRemove );
					}
					else
					{
						ppsWaiter = &( *ppsWaiter )->rww_psNext;
					}
				}

				/* Examine all holders */
				loops = 0;
				for ( ppsHolder = &psRWLock->rw_psHolders; ( *ppsHolder ) != NULL; )
				{
					RWHolder_s *psRemove;

					if ( loops++ > 100000 )
					{
						kerndbg( KERN_DEBUG, "Too many loops looking for holders.\n" );
						break;
					}

					if ( ( *ppsHolder )->rwh_hThreadId == hThreadId )
					{
						psRemove = ( *ppsHolder );
						( *ppsHolder ) = psRemove->rwh_psNext;

						kerndbg( KERN_DEBUG, __FUNCTION__ "(): Thread %d forgot to release r-w lock %d (%ld read, %ld write)!\n", hThreadId, psSema->ss_hSemaID, psRemove->rwh_nReadCount, psRemove->rwh_nWriteCount );

						kfree( psRemove );

						if ( psRWLock->rw_psHolders == NULL && psRWLock->rw_psWaiters != NULL )
						{
							/* We just removed the only holder -- wake up the next queue node */
							wake_up_queue( true, psRWLock->rw_psWaiters->rww_psWaitQueue, 0, true );
						}
					}
					else
					{
						ppsHolder = &( *ppsHolder )->rwh_psNext;
					}
				}
			}
		}
		spinunlock_enable( sem_lock( nLock ), nFlg );
	}
}


#ifdef __LOCK_ORDER_CHECK__
/* Tells the lock order checker that the caller is about to wait for hSema. */
static void lockorder_want_sema( sem_id hSema )
{
	Semaphore_s *psSema;
	int nClass = 0;
	int nFlg;

	nFlg = spinlock_disable( sem_lock( hSema ) );
	psSema = get_semaphore_by_handle( hSema );
	if ( psSema != NULL && ( psSema->ss_nFlags & SEM_STYLE_MASK ) == SEMSTYLE_COUNTING )
	{
		nClass = psSema->ss_nLockClass;
	}
	spinunlock_enable( sem_lock( hSema ), nFlg );
	lockorder_want( nClass );
}
#endif

/** Acquire a semaphore.
 * \ingroup DriverAPI
 * \ingroup SysCalls
 * \par Description:
 *	Acquire a semaphore. lock_semaphore_ex() will decrease the
 *	semaphore's nesting counter with "nCount".
 *
 *	If the timeout is larger than 0 and the nesting counter
 *	becomes negative the calling thread will be blocked.
 *	The thread will then stay blocked until one of the
 *	following conditions are met:
 *
 *		- Another thread release the semaphore and cause
 *		  the nesting counter to become positive again
 *		  and the function returns successfully.
 *		- The timeout runs out and the function returns
 *		  with an ETIME error.
 *		- The calling threads catch a signal and the
 *		  function return the EINTR error code.
 *
 *	If the timeout is 0 lock_semaphore_ex() will never block, but
 *	instead returns immediatly with ETIME if the semaphore can
 *	not be acquired. If the timeout is INFINITE_TIMEOUT the thread
 *	will be blocked until it can be successfully acquired or a
 *	signal is caught.
 *
 * \if document_driver_api
 * \par Warning:
 *	Since lock_semaphore_ex() called with a non-0 timeout might
 *	block it must never be called from a interrupt
 *	handler. Non-atomic resources accessed from interrupt handlers
 *	must be protected with spinlocks.
 * \endif
 * \param hSema
 *	Semaphore handle to lock.
 * \param nCount
 *	Positive value that should be subtracted from the current
 *	nesting counter.
 * \param nFlags
 * \if document_syscalls
 *	No flags currently defined
 * \endif
 * \if document_driver_api
 *		- SEM_NOSIG Ignore signals while blocking on the semaphore.
 *			    Only set this flag on semaphores that are known
 *			    to be released realtively soon. Otherwhise the
 *			    caller should handle the EINTR error and exit
 *			    from the kernel as soon as possible if a signal
 *			    is caught.
 * \endif
 * \param nTimeOut
 *	Maximum number of micro seconds to wait for the semaphore to
 *	be released. If the timeout is 0 lock_semaphore_ex() will
 *	never return, and if it is INFINITE_TIMEOUT it will block
 *	until the semaphore can be acquired or a signel is caught.
 * \return
 *	On success 0 is returned.
 *	\if document_driver_api
 *	On error a negative error code is returned.
 *	\endif
 *	\if document_syscalls
 *	On error -1 is returned "errno" will receive the error code.
 *	\endif
 *
 * \par Error codes:
 *	- \b ETIME  the semaphore could not be acquired before the timeout expiered.
 *	- \b EINTR  a signal was caught before the semaphore could be acquired.
 *	- \b EINVAL hSema was not a valid semaphore handle, or the semaphore
 *		    was deleted while we blocked.
 *
 * \sa	unlock_semaphore_ex(), lock_semaphore(), unlock_semaphore_ex(),
 *	create_semaphore(),  delete_semaphore(), unlock_semaphore(),
 *	unlock_semaphore_ex(), sleep_on_sem(), wakeup_sem(),
 *	unlock_and_suspend()
 *	\if document_driver_api
 *	spinunlock_and_suspend()
 *	\endif
 * \author	Kurt Skauen (kurt@atheos.cx)
 *****************************************************************************/

static status_t lock_semaphore_slow( sem_id hSema, int nCount, uint32 nFlags, bigtime_t nTimeOut, bool bAbsolute );

static status_t lock_counted( sem_id hSema, int nCount, uint32 nFlags, bigtime_t nTimeOut, bool bAbsolute )
{
	if ( nTimeOut != 0 )
		debug_might_sleep( "lock_semaphore()", false );
#ifdef __LOCK_ORDER_CHECK__
	if ( nTimeOut != 0 )
	{
		lockorder_want_sema( hSema );
	}
#endif
	if ( sem_take_free( hSema, nCount, current_holder_id( CURRENT_THREAD ) ) )
	{
		return ( 0 );
	}
	return ( lock_semaphore_slow( hSema, nCount, nFlags, nTimeOut, bAbsolute ) );
}

status_t lock_semaphore_ex( sem_id hSema, int nCount, uint32 nFlags, bigtime_t nTimeOut )
{
	return ( lock_counted( hSema, nCount, nFlags, nTimeOut, false ) );
}

/* The descriptor scan and registration have already consumed part of
 * the caller's timeout. Still take an available token at expiry. */
status_t lock_select_semaphore( sem_id hSema, bigtime_t nDeadline )
{
#ifdef SYLLABLE_POLL_TIMINGS
	CURRENT_THREAD->tr_sPoll.nArm = get_system_time();
#endif
	return ( lock_counted( hSema, 1, 0, nDeadline, true ) );
}

/* lock_semaphore_ex() of a semaphore that is taken, that others wait for, or
 * that is none */
static __attribute__(( noinline )) status_t lock_semaphore_slow( sem_id hSema, int nCount, uint32 nFlags, bigtime_t nTimeOut, bool bAbsolute )
{
	Thread_s *psMyThread = CURRENT_THREAD;
	thread_id hMyThread = current_holder_id( psMyThread );
	Semaphore_s *psSema;
	int nFlg;
	int nError;
	bigtime_t nResumeTime;
	bool bDumpStack = true;

	if ( 0 == hSema )
	{
		printk( "Error : attempt to lock semaphore 0\n" );
//      trace_stack( 0, NULL );
		return ( -EINVAL );
	}

	nFlg = spinlock_disable( sem_lock( hSema ) );

	if ( atomic_read( &sem_lock( hSema )->sl_nNest ) != 1 )
	{
		printk( "Panic: lock_semaphore_ex() spinlock nest count is %d, dumping call-stack...\n", atomic_read( &sem_lock( hSema )->sl_nNest ) );
		bDumpStack = true;
	}

	nResumeTime = bAbsolute ? nTimeOut : get_resume_time( nTimeOut );

	for ( ;; )
	{
		nError = 0;

		psSema = sem_find( hSema );

		if ( NULL == psSema )
		{
			printk( "Error : lock_semaphore_ex( %d ) called with invalid semaphore id!!\n", hSema );
			bDumpStack = true;
			nError = -EINVAL;
			break;
		}
	

		if ( ( psSema->ss_nFlags & SEM_STYLE_MASK ) != SEMSTYLE_COUNTING )
		{
			kerndbg( KERN_DEBUG, __FUNCTION__ "(): Incorrect semaphore style (id %d).\n", hSema );
			nError = -EINVAL;
			break;
		}

		if ( psSema->ss_lNestCount - nCount >= 0 || ( ( psSema->ss_nFlags & SEM_RECURSIVE ) && psSema->ss_hHolder == hMyThread ) )
		{
			psSema->ss_lNestCount -= nCount;
			psSema->ss_hHolder = hMyThread;
			nError = 0;
#ifdef __LOCK_ORDER_CHECK__
			lockorder_got( psSema->ss_nLockClass );
#endif

			break;
		}
		else
		{
			WaitQueue_s sSleepNode;
			WaitQueue_s sWaitNode;


			if ( ( psSema->ss_nFlags & SEM_WARN_DBL_LOCK ) && psSema->ss_hHolder == hMyThread )
			{
				printk( "Warning: %s semaphore %s(%d) taken twice\n", ( ( psSema->ss_nFlags & SEM_RECURSIVE ) ? "Recursive" : "None recursive" ), psSema->ss_zName, hSema );
				bDumpStack = true;
			}

			if ( 0 == nTimeOut )
			{
				nError = -EWOULDBLOCK;
				break;
			}
			
			sched_lock();
			if ( ( nFlags & SEM_NOSIG ) == 0 && signal_came_before_wait() )
			{
				sched_unlock();
				nError = -EINTR;
				wake_up_queue( true, psSema->ss_psWaitQueue, 0, false );
				break;
			}
			if ( nTimeOut != INFINITE_TIMEOUT && get_system_time() >= nResumeTime )
			{
				sched_unlock();
				nError = -ETIME;
				break;
			}
			sWaitNode.wq_hThread = hMyThread;
			psMyThread->tr_hBlockSema = hSema;
#ifdef SYLLABLE_DEBUG_CHECKS
			psMyThread->tr_nBlockStart = get_system_time();
			psMyThread->tr_bHungReported = false;
#endif

			if ( INFINITE_TIMEOUT == nTimeOut )
			{
				psMyThread->tr_nState = TS_WAIT;
			}
			else
			{
				psMyThread->tr_nState = TS_SLEEP;
				sSleepNode.wq_bIsMember = false;
				sSleepNode.wq_hThread = hMyThread;
				sSleepNode.wq_nResumeTime = nResumeTime;
#ifdef SYLLABLE_POLL_TIMINGS
				if ( bAbsolute )
				{
					psMyThread->tr_bPollSleeping = true;
					psMyThread->tr_sPoll.nSleep = get_system_time();
					psMyThread->tr_sPoll.nTimer = 0;
					psMyThread->tr_sPoll.nTickStep = 0;
					psMyThread->tr_sPoll.nReady = 0;
					psMyThread->tr_sPoll.nDispatch = 0;
				}
#endif
				add_to_sleeplist( false, &sSleepNode );
			}
			add_to_waitlist( false, &psSema->ss_psWaitQueue, &sWaitNode );
			sched_unlock();
			spinunlock_enable( sem_lock( hSema ), nFlg );

			Schedule();
#ifdef SYLLABLE_POLL_TIMINGS
			if ( bAbsolute && nTimeOut != INFINITE_TIMEOUT )
				psMyThread->tr_sPoll.nRun = get_system_time();
#endif

			nFlg = spinlock_disable( sem_lock( hSema ) );

			if ( INFINITE_TIMEOUT != nTimeOut )
			{
				remove_from_sleeplist( &sSleepNode );
			}

	      /*** We must make sure nobody deleted the semaphore while we snoozed! ***/

			psSema = sem_find( hSema );

			if ( NULL == psSema )
			{
				printk( "Error : lock_semaphore_ex( %d ) semaphore deleted while we snoozed!!\n", hSema );
				nError = -EINVAL;
				break;
			}
			remove_from_waitlist( true, &psSema->ss_psWaitQueue, &sWaitNode );

			psMyThread->tr_hBlockSema = -1;

			if ( ( nFlags & SEM_NOSIG ) == 0 && is_signal_pending() )
			{
				nError = -EINTR;
			}
		}
		if ( 0 != nError )
		{

	      /*** If we give up we better tell the next one to give it a try	***/
			wake_up_queue( true, psSema->ss_psWaitQueue, 0, false );
			break;
		}
	}
	sem_done( psSema );
	spinunlock_enable( sem_lock( hSema ), nFlg );

//    if ( bDumpStack ) {
//      trace_stack( 0, NULL );
//    }
	return ( nError );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

status_t lock_mutex( sem_id hSema, bool bIgnoreSignals )
{
	Thread_s *psMyThread = CURRENT_THREAD;
	thread_id hMyThread = psMyThread->tr_hThreadID;
	Semaphore_s *psSema;
	int nFlg;
	int nError = 0;

	debug_might_sleep( "lock_mutex()", false );

	if ( 0 == hSema )
	{
		printk( "Error : lock_mutex() attempt to lock semaphore 0\n" );
		return ( -EINVAL );
	}
#ifdef __LOCK_ORDER_CHECK__
	lockorder_want_sema( hSema );
#endif

	nFlg = spinlock_disable( sem_lock( hSema ) );
	psSema = sem_find( hSema );

	if ( psSema == NULL || ( psSema->ss_nFlags & SEM_STYLE_MASK ) != SEMSTYLE_COUNTING )
	{
		kerndbg( KERN_DEBUG, __FUNCTION__ "(): Incorrect semaphore style.\n" );

		sem_done( psSema );
		spinunlock_enable( sem_lock( hSema ), nFlg );

		return ( -EINVAL );
	}

	while ( psSema->ss_lNestCount <= 0 )
	{
		WaitQueue_s sWaitNode;

		sWaitNode.wq_hThread = hMyThread;
		sched_lock();
		if ( bIgnoreSignals == false && signal_came_before_wait() )
		{
			sched_unlock();
			nError = -EINTR;
			break;
		}
		psMyThread->tr_hBlockSema = hSema;
#ifdef SYLLABLE_DEBUG_CHECKS
		psMyThread->tr_nBlockStart = get_system_time();
		psMyThread->tr_bHungReported = false;
#endif
		psMyThread->tr_nState = TS_WAIT;

		add_to_waitlist( false, &psSema->ss_psWaitQueue, &sWaitNode );
		sched_unlock();
		spinunlock_enable( sem_lock( hSema ), nFlg );

		Schedule();

		nFlg = spinlock_disable( sem_lock( hSema ) );

	  /*** We must make sure nobody deleted the semaphore while we snoozed! ***/

		psSema = sem_find( hSema );

		if ( NULL == psSema )
		{
			printk( "Error : lock_mutex( %d ) semaphore deleted while we snoozed!!\n", hSema );
			nError = -EINVAL;
			break;
		}
		remove_from_waitlist( true, &psSema->ss_psWaitQueue, &sWaitNode );

		psMyThread->tr_hBlockSema = -1;

		if ( bIgnoreSignals == false && is_signal_pending() )
		{
			nError = -EINTR;
			break;
		}
		if ( 0 != nError )
		{

	      /*** If we give up we better tell the next one to give it a try	***/
			wake_up_queue( true, psSema->ss_psWaitQueue, 0, false );
			break;
		}
	}
	if ( nError == 0 )
	{
		psSema->ss_lNestCount--;
#ifdef __LOCK_ORDER_CHECK__
		lockorder_got( psSema->ss_nLockClass );
#endif
	}
	sem_done( psSema );
	spinunlock_enable( sem_lock( hSema ), nFlg );
	return ( nError );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

status_t unlock_mutex( sem_id hSema )
{
	Semaphore_s *psSema;
	int nFlg;

	if ( 0 == hSema )
	{
		printk( "Error : attempt to unlock semaphore 0\n" );
		return ( -EINVAL );
	}

	nFlg = spinlock_disable( sem_lock( hSema ) );

	psSema = sem_find( hSema );
	if ( psSema == NULL )
	{
		spinunlock_enable( sem_lock( hSema ), nFlg );
		printk( "Error : ReleaseSemaphore() called with invalid semaphore %d!!\n", hSema );
		return ( -EINVAL );
	}

	if ( ( psSema->ss_nFlags & SEM_STYLE_MASK ) != SEMSTYLE_COUNTING )
	{
		kerndbg( KERN_DEBUG, __FUNCTION__ "(): Incorrect semaphore style.\n" );

		spinunlock_enable( sem_lock( hSema ), nFlg );

		return ( -EINVAL );
	}

	psSema->ss_lNestCount++;
#ifdef __LOCK_ORDER_CHECK__
	lockorder_put( psSema->ss_nLockClass );
#endif

	if ( psSema->ss_lNestCount > 0 )
	{
		psSema->ss_hHolder = -1;
		wake_up_queue( true, psSema->ss_psWaitQueue, 0, false );
	}
	sem_done( psSema );
	spinunlock_enable( sem_lock( hSema ), nFlg );

	return ( 0 );
}

/** Lock a semaphore.
 * \ingroup DriverAPI
 * \ingroup SysCalls
 * \par Description:
 *	Locks a semaphore. Equivalent of calling lock_semaphore_ex()
 *	with a count of 1.
 *
 * \param hSema
 *	Semaphore handle to lock.
 * \param nFlags
 * \if document_syscalls
 *	No flags currently defined
 * \endif
 * \if document_driver_api
 *		- SEM_NOSIG Ignore signals while blocking on the semaphore.
 *			    Only set this flag on semaphores that are known
 *			    to be released realtively soon. Otherwhise the
 *			    caller should handle the EINTR error and exit
 *			    from the kernel as soon as possible if a signal
 *			    is caught.
 * \endif
 * \param nTimeOut
 *	Maximum number of micro seconds to wait for the semaphore to
 *	be released. If the timeout is 0 lock_semaphore_ex() will
 *	never return, and if it is INFINITE_TIMEOUT it will block
 *	until the semaphore can be acquired or a signel is caught.
 * \return
 *	On success 0 is returned.
 *	\if document_driver_api
 *	On error a negative error code is returned.
 *	\endif
 *	\if document_syscalls
 *	On error -1 is returned "errno" will receive the error code.
 *	\endif
 *
 * \par Error codes:
 *	- \b ETIME  the semaphore could not be acquired before the timeout expiered.
 *	- \b EINTR  a signal was caught before the semaphore could be acquired.
 *	- \b EINVAL hSema was not a valid semaphore handle, or the semaphore
 *		    was deleted while we blocked.
 *
 * \sa lock_semaphore_ex()
 * \author	Kurt Skauen (kurt@atheos.cx)
 *****************************************************************************/

status_t lock_semaphore( sem_id hSema, uint32 nFlags, bigtime_t nTimeOut )
{
	return ( lock_semaphore_ex( hSema, 1, nFlags, nTimeOut ) );
}

/** Release a semaphore.
 * \ingroup DriverAPI
 * \ingroup SysCalls
 * \par Description:
 *	Release a semaphore "nCount" number of times. The value of "nCount"
 *	will be added to the semaphores nesting counter and if the counter
 *	become positive (>=0) the first thread blocking on the semaphore
 *	will be unblocked.
 * \par Note:
 *	If "nCount" is larger than 1 all blocked threads will be
 *	unblocked and they will then compeat for the semaphore based
 *	on their scheduler priority. If "nCount" is 1 only the first
 *	blocked thread will be unblocked.
 *	
 * \param hSema
 *	The semaphore to release.
 * \param nCount
 *	Number of times to release the semaphore.
 * \return
 *	On success 0 is returned.
 *	\if document_driver_api
 *	On error a negative error code is returned.
 *	\endif
 *	\if document_syscalls
 *	On error -1 is returned "errno" will receive the error code.
 *	\endif
 * \par Error codes:
 *	- EINVAL hSema is not a valid semaphore handle.
 * \sa unlock_semaphore(), lock_semaphore_ex()
 * \author	Kurt Skauen (kurt@atheos.cx)
 *****************************************************************************/

static status_t unlock_semaphore_slow( sem_id hSema, int nCount );

status_t unlock_semaphore_ex( sem_id hSema, int nCount )
{
	debug_delay_point();

	if ( sem_release_free( hSema, nCount ) )
	{
		return ( 0 );
	}
	return ( unlock_semaphore_slow( hSema, nCount ) );
}

/* unlock_semaphore_ex() of a semaphore that others wait for, or that is none */
static __attribute__(( noinline )) status_t unlock_semaphore_slow( sem_id hSema, int nCount )
{
	Thread_s *psThread = CURRENT_THREAD;
	Semaphore_s *psSema;
	int nFlg;

	if ( 0 == hSema )
	{
		printk( "Error : attempt to unlock semaphore 0\n" );
		return ( -EINVAL );
	}

	nFlg = spinlock_disable( sem_lock( hSema ) );

	psSema = sem_find( hSema );
	if ( psSema == NULL )
	{
		spinunlock_enable( sem_lock( hSema ), nFlg );

		kerndbg( KERN_DEBUG, __FUNCTION__ "(): Called with invalid semaphore %d!\n", hSema );

		return ( -EINVAL );
	}
	

	if ( ( psSema->ss_nFlags & SEM_STYLE_MASK ) != SEMSTYLE_COUNTING )
	{
		kerndbg( KERN_DEBUG, __FUNCTION__ "(): Incorrect semaphore style.\n" );

		spinunlock_enable( sem_lock( hSema ), nFlg );

		return ( -EINVAL );
	}

	if ( ( psSema->ss_nFlags & SEM_RECURSIVE ) || ( psSema->ss_nFlags & SEM_WARN_DBL_UNLOCK ) )
	{
		if ( current_holder_id( psThread ) != psSema->ss_hHolder )
		{
			if ( psThread != CURRENT_THREAD )
			{
				printk( "PANIC: We changed identity! Before spinlock : %s(%d) after: %s(%d)\n", psThread->tr_zName, psThread->tr_hThreadID, CURRENT_THREAD->tr_zName, CURRENT_THREAD->tr_hThreadID );
			}
			kerndbg( KERN_DEBUG, "Prev CPU: %d\n", psThread != NULL ? psThread->tr_nCurrentCPU : -1 );
			kerndbg( KERN_DEBUG, "APIC ID=%d Lock Flg=%d Lock nest=%d Lock owner=%d\n", get_processor_id(), g_sSchedSpinLock.sl_nLocked, g_sSchedSpinLock.sl_nNest, g_sSchedSpinLock.sl_nProc );
			kerndbg( KERN_DEBUG, "Error: unlock_semaphore_ex() sem %s (%d) not owned by us (%d) but by %d\n", psSema->ss_zName, hSema, current_holder_id( psThread ), psSema->ss_hHolder );
		}
	}

	psSema->ss_lNestCount += nCount;
#ifdef __LOCK_ORDER_CHECK__
	lockorder_put( psSema->ss_nLockClass );
#endif

	if ( psSema->ss_lNestCount > 0 )
	{
		psSema->ss_hHolder = -1;

		if ( psSema->ss_lNestCount > 1 && psSema->ss_nFlags & SEM_WARN_DBL_UNLOCK )
		{
			printk( "Error: unlock_semaphore_ex() sem %s (%d) got count of %d\n", psSema->ss_zName, hSema, psSema->ss_lNestCount );
		}

		wake_up_queue( true, psSema->ss_psWaitQueue, 0, nCount > 1 );
	}
	sem_done( psSema );
	spinunlock_enable( sem_lock( hSema ), nFlg );
	return ( 0 );
}

/** Release a semaphore.
 * \ingroup DriverAPI
 * \ingroup SysCalls
 * \par Description:
 *	Same as unlock_semaphore_x() with a count of 1.
 * \sa unlock_semaphore_x()
 * \author	Kurt Skauen (kurt@atheos.cx)
 *****************************************************************************/


status_t unlock_semaphore( sem_id hSema )
{
	return ( unlock_semaphore_ex( hSema, 1 ) );
}

/** Unlock a reqular semaphore and block on a wait-queue.
 * \ingroup DriverAPI
 * \par Description:
 *	Unlocks an regular semaphore, and sleep on a wait-queue in
 *	one atomic operation.
 *	No other thread's will be able to lock the semaphore until
 *	we are safely added to the wait-queue.
 *	This is useful for example when waiting for data to arrive
 *	to an object, since it can guaranty that nobody can lock
 *	the object, and attempt to wake up sleeper's while you are
 *	in the gap between unlocking the object and blocking on
 *	the wait-queue.
 * \param hWaitQueue
 *	Handle to the wait-queue to block on (created earlier with
 *	create_semaphore())
 * \param hSema
 *	Semaphore to release.
 *
 * \return
 *	0 on success or a negative error code on failure.
 * \sa unlock_semaphore(), sleep_on_sem(), spinunlock_and_suspend()
 * \author	Kurt Skauen (kurt@atheos.cx)
 *****************************************************************************/

static status_t do_unlock_and_suspend( sem_id hWaitQueue, sem_id hSema, uint32 nFlags, bigtime_t nTimeOut )
{
	Semaphore_s *psWaitQueue, *psSema;
	Thread_s *psThread = CURRENT_THREAD;
	WaitQueue_s sWaitNode;
	WaitQueue_s sSleepNode;
	bool bTimedOut;
	int nError;
	int nFlg;

	debug_might_sleep( "unlock_and_suspend()", false );

	sWaitNode.wq_hThread = psThread->tr_hThreadID;
	sWaitNode.wq_bWoken = false;

	/* Looked at first, as only one semaphore's lock is held at a time. The
	 * caller holds hSema, so nobody deletes it. */
	nFlg = spinlock_disable( sem_lock( hSema ) );
	psSema = get_semaphore_by_handle( hSema );
	if ( psSema == NULL || ( psSema->ss_nFlags & SEM_STYLE_MASK ) != SEMSTYLE_COUNTING )
	{
		spinunlock_enable( sem_lock( hSema ), nFlg );
		kerndbg( KERN_DEBUG, __FUNCTION__ "(): Called with invalid semaphore %d!\n", hSema );

		return ( -EINVAL );
	}
	spinunlock_enable( sem_lock( hSema ), nFlg );

	nFlg = spinlock_disable( sem_lock( hWaitQueue ) );

	psWaitQueue = sem_find( hWaitQueue );
	if ( psWaitQueue == NULL )
	{
		kerndbg( KERN_DEBUG, __FUNCTION__ "(): Called with invalid waitqueue ID %d\n", hWaitQueue );
		nError = -EINVAL;
		goto error;
	}

	if ( ( psWaitQueue->ss_nFlags & SEM_STYLE_MASK ) != SEMSTYLE_COUNTING )
	{
		kerndbg( KERN_DEBUG, __FUNCTION__ "(): Incorrect wait queue style.\n" );

		nError = -EINVAL;
		goto error;
	}

	sched_lock();
	if ( ( nFlags & SEM_NOSIG ) == 0 && signal_came_before_wait() )
	{
		sched_unlock();
		sem_done( psWaitQueue );
		spinunlock_enable( sem_lock( hWaitQueue ), nFlg );
		nError = unlock_semaphore( hSema );
		return ( ( nError != 0 ) ? nError : -EINTR );
	}
	if ( nTimeOut == INFINITE_TIMEOUT )
	{
		psThread->tr_nState = TS_WAIT;
	}
	else
	{
		psThread->tr_nState = TS_SLEEP;
		sSleepNode.wq_bIsMember = false;
		sSleepNode.wq_hThread = psThread->tr_hThreadID;
		sSleepNode.wq_nResumeTime = get_resume_time( nTimeOut );
		add_to_sleeplist( false, &sSleepNode );
	}
	psThread->tr_hBlockSema = hWaitQueue;
#ifdef SYLLABLE_DEBUG_CHECKS
	psThread->tr_nBlockStart = get_system_time();
	psThread->tr_bHungReported = false;
#endif

	add_to_waitlist( false, &psWaitQueue->ss_psWaitQueue, &sWaitNode );
	sched_unlock();
	// NOTE: Leave interrupt's disabled, we don't want to be pre-empted
	//       until the semaphore is unlocked.

	spinunlock( sem_lock( hWaitQueue ) );

	// unlock_semaphore() might call schedule(), but that should be ok
	// as long as we already is added to the wait-list, and the
	// thread state is set to TS_WAIT.

	nError = unlock_semaphore( hSema );

	put_cpu_flags( nFlg );

	Schedule();

	for ( ;; )
	{
		nFlg = spinlock_disable( sem_lock( hWaitQueue ) );
		sched_lock();
		/* wake_up_sleepers() took the node off its list if the time ran out */
		bTimedOut = ( nTimeOut != INFINITE_TIMEOUT && sSleepNode.wq_bIsMember == false );
		if ( ( nFlags & SEM_NOSIG ) == 0 || nError != 0 || sWaitNode.wq_bWoken || bTimedOut )
		{
			sched_unlock();
			break;
		}
		/* A signal woke us, and this wait is not ended by one. Both nodes
		   are still on their lists. */
		psThread->tr_nState = ( nTimeOut == INFINITE_TIMEOUT ) ? TS_WAIT : TS_SLEEP;
		sched_unlock();
		spinunlock_enable( sem_lock( hWaitQueue ), nFlg );
		Schedule();
	}
	if ( nTimeOut != INFINITE_TIMEOUT )
	{
		remove_from_sleeplist( &sSleepNode );
	}

	/* The wait queue may have been deleted while we waited for it */
	psWaitQueue = sem_find( hWaitQueue );
	if ( psWaitQueue == NULL )
	{
		printk( "Error: unlock_and_suspend() waitqueue %d deleted while we waited for it\n", hWaitQueue );
		nError = -EINVAL;
		goto error;
	}
	remove_from_waitlist( true, &psWaitQueue->ss_psWaitQueue, &sWaitNode );
	sem_done( psWaitQueue );

	spinunlock_enable( sem_lock( hWaitQueue ), nFlg );

	if ( nError != 0 )
	{
		return ( nError );
	}
	else if ( bTimedOut && sWaitNode.wq_bWoken == false )
	{
		return ( -ETIME );
	}
	else if ( ( nFlags & SEM_NOSIG ) == 0 && is_signal_pending() )
	{
		return ( -EINTR );
	}
	else
	{
		return ( 0 );
	}
      error:
	sem_done( psWaitQueue );
	spinunlock_enable( sem_lock( hWaitQueue ), nFlg );
	return ( nError );
}

status_t unlock_and_suspend( sem_id hWaitQueue, sem_id hSema )
{
	return ( do_unlock_and_suspend( hWaitQueue, hSema, 0, INFINITE_TIMEOUT ) );
}

/** Release a semaphore and block on a wait-queue, for a limited time
 *  and through signals if so asked.
 * \ingroup DriverAPI
 * \par Description:
 *	Same as unlock_and_suspend(), except that the wait ends by itself
 *	when nTimeOut microseconds have passed, and that SEM_NOSIG keeps
 *	a signal from ending it.
 * \par Note:
 *	The semaphore is released in every case but that of an invalid
 *	handle, also when the time is 0. It is not taken again: a caller
 *	that goes on with it locks it after the call.
 *
 *	Without SEM_NOSIG the wait ends when a signal arrives, and
 *	-EINTR is returned whenever one is pending, also when the thread
 *	was woken up. With it the wait ends only by a wake-up or by the
 *	time: only set it for a wait that is known to end soon.
 * \param hWaitQueue
 *	Handle to the wait-queue to block on (created earlier with
 *	create_semaphore())
 * \param hSema
 *	Semaphore to release.
 * \param nFlags
 *	0 or SEM_NOSIG.
 * \param nTimeOut
 *	Maximum number of microseconds to wait for someone to wake us
 *	up, or INFINITE_TIMEOUT.
 * \return
 *	0 when woken up, -ETIME when the time ran out first, -EINTR for
 *	a signal, -EINVAL for an invalid handle.
 * \sa unlock_and_suspend(), wakeup_sem()
 *****************************************************************************/

status_t unlock_and_suspend_ex( sem_id hWaitQueue, sem_id hSema, uint32 nFlags, bigtime_t nTimeOut )
{
	if ( nTimeOut == 0 )
	{
		status_t nError = unlock_semaphore( hSema );

		return ( ( nError < 0 ) ? nError : -ETIME );
	}
	return ( do_unlock_and_suspend( hWaitQueue, hSema, nFlags, nTimeOut ) );
}

/** Release a spinlock and block on a wait-queue in one atomic operation.
 * \ingroup DriverAPI
 * \par Description:
 *	Same as unlock_and_suspend() except that it releases a spinlock
 *	instead of a regular semaphore. This is usefull for device-drivers
 *	that receive or transmitt data through interrupt handlers, and then
 *	need to syncronize this with threads that deliver or use the data.
 * \par Note:
 *	Interrupts *MUST* be disabled prior to calling this function.
 *	The CPU flags will be restored to the value of nCPUFlags before
 *	returning unless an error (other than receiving a signal) occured.
 *
 *	This function can only be called from the kernel, or from device
 *	drivers. From user-space you should use unlock_and_suspend()
 * \par Warning:
 * \param hWaitQueue
 *	Handle to the wait-queue to block on (created earlier with
 *	create_semaphore()).
 * \param psLock
 *	Spinlock to release.
 * \param nCPUFlags
 *	The CPU flags to restore before returning.
 * \param nTimeOut
 *	Maximum number of microseconds to wait for someone to wake us
 *	up before ETIME is returned.
 * \return
 *	On success 0 is returned.
 *	On error a negative error code is returned.
 * \sa unlock_and_suspend()
 * \author	Kurt Skauen (kurt@atheos.cx)
 *****************************************************************************/

status_t spinunlock_and_suspend( sem_id hWaitQueue, SpinLock_s * psLock, uint32 nCPUFlags, bigtime_t nTimeOut )
{
	return ( spinunlock_and_suspend_ex( hWaitQueue, psLock, nCPUFlags, 0, nTimeOut ) );
}

/** Release a spinlock and block on a wait-queue, through signals if so asked.
 * \ingroup DriverAPI
 * \par Description:
 *	Same as spinunlock_and_suspend(), except that SEM_NOSIG in nFlags
 *	keeps a signal from ending the wait: for a wait that is known to end
 *	soon, in a caller that could only wait again.
 * \sa spinunlock_and_suspend(), unlock_and_suspend_ex()
 *****************************************************************************/

status_t spinunlock_and_suspend_ex( sem_id hWaitQueue, SpinLock_s * psLock, uint32 nCPUFlags, uint32 nFlags, bigtime_t nTimeOut )
{
	Semaphore_s *psWaitQueue;
	Thread_s *psThread = CURRENT_THREAD;
	WaitQueue_s sWaitNode;
	WaitQueue_s sSleepNode;
	bigtime_t nResumeTime = get_resume_time( nTimeOut );
	bool bTimedOut;
	int nError;

	debug_might_sleep( "spinunlock_and_suspend()", true );

	sWaitNode.wq_hThread = psThread->tr_hThreadID;
	sWaitNode.wq_bWoken = false;
	sSleepNode.wq_hThread = psThread->tr_hThreadID;

	// We just have to pray that the callee remembered to disable interrupts
	spinlock( sem_lock( hWaitQueue ) );

	psWaitQueue = sem_find( hWaitQueue );
	if ( psWaitQueue == NULL )
	{
		printk( "Error: unlock_and_suspend() called with invalid waitqueue ID %d\n", hWaitQueue );
		nError = -EINVAL;
		spinunlock( psLock );
		goto error;
	}

	if ( ( psWaitQueue->ss_nFlags & SEM_STYLE_MASK ) != SEMSTYLE_COUNTING )
	{
		kerndbg( KERN_DEBUG, __FUNCTION__ "(): Incorrect wait queue style.\n" );

		nError = -EINVAL;
		spinunlock( psLock );
		goto error;
	}
	sched_lock();
	/* A console reader is stopped once and exits. Its stop signal may
	 * arrive while it is still opening the keyboard, before this wait. */
	if ( !( nFlags & SEM_NOSIG ) &&
	     ( ( nFlags & SEM_CHECK_PENDING ) ? is_signal_pending() : signal_came_before_wait() ) )
	{
		sched_unlock();
		sem_done( psWaitQueue );
		spinunlock( sem_lock( hWaitQueue ) );
		spinunlock( psLock );
		put_cpu_flags( nCPUFlags );
		return ( -EINTR );
	}
	psThread->tr_hBlockSema = hWaitQueue;
#ifdef SYLLABLE_DEBUG_CHECKS
	psThread->tr_nBlockStart = get_system_time();
	psThread->tr_bHungReported = false;
#endif

	if ( nTimeOut == INFINITE_TIMEOUT )
	{
		psThread->tr_nState = TS_WAIT;
	}
	else
	{
		if ( get_system_time() > nResumeTime )
		{
			nError = -ETIME;
			sched_unlock();
			spinunlock( psLock );
			goto error;
		}
		else
		{
			psThread->tr_nState = TS_SLEEP;
			sSleepNode.wq_bIsMember = false;
			sSleepNode.wq_nResumeTime = nResumeTime;
			add_to_sleeplist( false, &sSleepNode );
		}
	}
	add_to_waitlist( false, &psWaitQueue->ss_psWaitQueue, &sWaitNode );
	sched_unlock();
	// NOTE: Leave interrupt's disabled, we don't want to be pre-empted
	//             until the spinlock is released.

	spinunlock( sem_lock( hWaitQueue ) );
	spinunlock( psLock );

	put_cpu_flags( nCPUFlags );

	Schedule();

	for ( ;; )
	{
		cli();
		spinlock( sem_lock( hWaitQueue ) );

		/* wake_up_sleepers() took the node off its list if the time ran out:
		   the system time moves on at its ticks only, so it may still be the
		   time the wait was to end */
		sched_lock();
		bTimedOut = ( nTimeOut != INFINITE_TIMEOUT && sSleepNode.wq_bIsMember == false );
		if ( ( nFlags & SEM_NOSIG ) == 0 || sWaitNode.wq_bWoken || bTimedOut )
		{
			sched_unlock();
			break;
		}
		/* A signal woke us, and this wait is not ended by one. Both nodes
		   are still on their lists. */
		psThread->tr_nState = ( nTimeOut == INFINITE_TIMEOUT ) ? TS_WAIT : TS_SLEEP;
		sched_unlock();
		spinunlock( sem_lock( hWaitQueue ) );
		put_cpu_flags( nCPUFlags );
		Schedule();
	}
	if ( INFINITE_TIMEOUT != nTimeOut )
	{
		remove_from_sleeplist( &sSleepNode );
	}

	psWaitQueue = sem_find( hWaitQueue );
	if ( psWaitQueue == NULL )
	{
		printk( "Error: unlock_and_suspend() waitqueue %d deleted while we waited for it\n", hWaitQueue );
		nError = -EINVAL;
		goto error;
	}

	remove_from_waitlist( true, &psWaitQueue->ss_psWaitQueue, &sWaitNode );
	sem_done( psWaitQueue );

	spinunlock( sem_lock( hWaitQueue ) );
	put_cpu_flags( nCPUFlags );

	if ( ( nFlags & SEM_NOSIG ) == 0 && is_signal_pending() )
	{
		return ( -EINTR );
	}
	else if ( bTimedOut )
	{
		return ( -ETIME );
	}
	else
	{
		return ( 0 );
	}

      error:
	sem_done( psWaitQueue );
	spinunlock( sem_lock( hWaitQueue ) );
	put_cpu_flags( nCPUFlags );
	return ( nError );
}

/** Reset the count on the given semaphore
 * \ingroup DriverAPI
 * \par Description:
 * Reset the count of the given semaphore.  The semaphore must
 * be a SEMSTYLE_COUNTING type semaphore.
 *
 * \par Warning
 * Calling this function when a thread has locked the semaphore
 * or is sleeping on the semaphore is dangerous.
 * \param hSema
 * The semaphore to modify.
 * \param nCount
 * The new count for the semaphore.
 * \return
 * On success 0 is returned.
 * On error a negative error code is returned.
 * \par Error codes:
 *  - \b EINVAL hSema os not a valid semaphore handle.
 * \sa lock_semaphore(), unlock_semaphore()
 * \author Kristian Van Der Vliet (vanders@liqwyd.com)
 *****************************************************************************/
 
status_t reset_semaphore( sem_id hSema, int nCount )
{
	Semaphore_s *psSema;
	int nFlg;

	if ( 0 == hSema )
	{
		kerndbg( KERN_DEBUG, __FUNCTION__ "(): Attempt to set count for semaphore 0\n" );
		return ( -EINVAL );
	}

	nFlg = spinlock_disable( sem_lock( hSema ) );

	psSema = sem_find( hSema );
	if ( NULL == psSema )
	{
		kerndbg( KERN_DEBUG, __FUNCTION__ "(): Invalid semaphore handle %d\n", hSema );
		spinunlock_enable( sem_lock( hSema ), nFlg );
		return ( -EINVAL );
	}

	if ( ( psSema->ss_nFlags & SEM_STYLE_MASK ) != SEMSTYLE_COUNTING )
	{
		kerndbg( KERN_DEBUG, __FUNCTION__ "(): Incorrect semaphore style.\n" );
		sem_done( psSema );
		spinunlock_enable( sem_lock( hSema ), nFlg );
		return ( -EINVAL );
	}

	psSema->ss_lNestCount = nCount;

	sem_done( psSema );
	spinunlock_enable( sem_lock( hSema ), nFlg );

	return 0;
}

/** Non conditionally block on a semaphore (wait-queue)
 * \ingroup DriverAPI
 * \par Description:
 *	Non conditionaly block on an semaphore until someone does a
 *	wakeup_sem(), we reach the timeout, or we catch a signal.
 *
 *	A semaphore (as created with create_semaphore()) can be used as
 *	a wait-queue rather than a semaphore/mutex by using sleep_on_sem()
 *	and wakeup_sem() instead of lock_semaphore() and unlock_semaphore().
 *
 * \par Warning:
 *	You should not mix calls to lock_semaphore()/unlock_semaphore()
 *	with sleep_on_sem()/wakeup_sem().
 * \param hSema
 *	The wait-queue to sleep on (created with create_semaphore()).
 * \param nTimeOut
 *	Maximum number of microseconds to wait for someone to wake us
 *	up before ETIME is returned.
 *	
 * \return
 *	On success 0 is returned.
 *	\if document_driver_api
 *	On error a negative error code is returned.
 *	\endif
 *	\if document_syscalls
 *	On error -1 is returned "errno" will receive the error code.
 *	\endif
 *
 * \par Error codes:
 *	- \b EINVAL hSema is not a valid semaphore handle.
 *	- \b ETIME Nobody woke us up before the timeout.
 *
 * \sa create_semaphore(), wakeup_sem()
 * \author	Kurt Skauen (kurt@atheos.cx)
 *****************************************************************************/

status_t sleep_on_sem( sem_id hSema, bigtime_t nTimeOut )
{
	Thread_s *psMyThread = CURRENT_THREAD;
	thread_id hMyThread = psMyThread->tr_hThreadID;
	Semaphore_s *psSema;
	WaitQueue_s sSleepNode;
	WaitQueue_s sWaitNode;
	bigtime_t nResumeTime = get_resume_time( nTimeOut );
	int nFlg;
	int nError = 0;

	if ( nTimeOut != 0 )
		debug_might_sleep( "sleep_on_sem()", false );

	if ( 0 == hSema )
	{
		printk( "Error : attempt to sleep on semaphore 0\n" );
		return ( -EINVAL );
	}

	nFlg = spinlock_disable( sem_lock( hSema ) );

	if ( atomic_read( &sem_lock( hSema )->sl_nNest ) != 1 )
	{
		printk( "PANIC: sleep_on_sem() spinlock nest count is %d\n", atomic_read( &sem_lock( hSema )->sl_nNest ) );
	}

	psSema = sem_find( hSema );

	if ( NULL == psSema )
	{
		printk( "Error : sleep_on_sem( %d ) called with invalid semaphore id!!\n", hSema );
		nError = -EINVAL;
		goto error;
	}

	if ( ( psSema->ss_nFlags & SEM_STYLE_MASK ) != SEMSTYLE_COUNTING )
	{
		kerndbg( KERN_DEBUG, __FUNCTION__ "(): Incorrect semaphore style.\n" );

		nError = -EINVAL;
		goto error;
	}

	if ( 0 == nTimeOut )
	{
		nError = -ETIME;
		goto error;
	}

	sched_lock();
	sWaitNode.wq_hThread = hMyThread;
	psMyThread->tr_hBlockSema = hSema;
#ifdef SYLLABLE_DEBUG_CHECKS
	psMyThread->tr_nBlockStart = get_system_time();
	psMyThread->tr_bHungReported = false;
#endif

	if ( INFINITE_TIMEOUT == nTimeOut )
	{
		psMyThread->tr_nState = TS_WAIT;
	}
	else
	{
		if ( get_system_time() > nResumeTime )
		{
			nError = -ETIME;
			sched_unlock();
			goto error;
		}
		else
		{
			psMyThread->tr_nState = TS_SLEEP;
			sSleepNode.wq_bIsMember = false;
			sSleepNode.wq_hThread = hMyThread;
			sSleepNode.wq_nResumeTime = nResumeTime;
			add_to_sleeplist( false, &sSleepNode );
		}
	}
	add_to_waitlist( false, &psSema->ss_psWaitQueue, &sWaitNode );
	sched_unlock();
	spinunlock_enable( sem_lock( hSema ), nFlg );

	Schedule();

	nFlg = spinlock_disable( sem_lock( hSema ) );

	if ( INFINITE_TIMEOUT != nTimeOut )
	{
		remove_from_sleeplist( &sSleepNode );
	}

      /*** We must make sure nobody deleted the semaphore while we snoozed! ***/

	psSema = sem_find( hSema );

	if ( NULL == psSema )
	{
		printk( "ERROR : sleep_on_sem( %d ) semaphore deleted while we snoozed!!\n", hSema );
		nError = -EINVAL;
		goto error;
	}

	remove_from_waitlist( true, &psSema->ss_psWaitQueue, &sWaitNode );

	psMyThread->tr_hBlockSema = -1;

      error:
	sem_done( psSema );
	spinunlock_enable( sem_lock( hSema ), nFlg );
	return ( nError );
}

/** Wake up threads blocked on a wait-queue
 * \ingroup DriverAPI
 * \par Description:
 
 *	Wake up eighter the first thread (the one that first blocked)
 *	or all threads blocked on a wait-queue.
 *
 *	If "bAll" is true all semaphores blocked on the queue will be
 *	released otherwhice only the first thread will be unblocked.
 * \par Warning:
 *	You should not mix calls to lock_semaphore()/unlock_semaphore()
 *	with sleep_on_sem()/wakeup_sem().
 * \param hSema
 *	Wait-queue to release (created with create_semaphore()).
 * \param bAll
 *	true to wake up all threads, false to only wake up the first
 *	thread in the queue.
 * \return
 *	On success 0 is returned.
 *	\if document_driver_api
 *	On error a negative error code is returned.
 *	\endif
 *	\if document_syscalls
 *	On error -1 is returned "errno" will receive the error code.
 *	\endif
 *
 * \par Error codes:
 *	- \b EINVAL hSema is not a valid semaphore handle.
 *	
 * \sa sleep_on_sem(), create_semaphore()
 * \author	Kurt Skauen (kurt@atheos.cx)
 *****************************************************************************/

status_t wakeup_sem( sem_id hSema, bool bAll )
{
	Semaphore_s *psSema;
	bool bNeetSchedule = false;
	int nFlg;
	int nError = 0;

	debug_delay_point();

	if ( 0 == hSema )
	{
		printk( "Error : wakeup_sem() attempt to unlock semaphore 0\n" );
		return ( -EINVAL );
	}

	nFlg = spinlock_disable( sem_lock( hSema ) );

	psSema = get_semaphore_by_handle( hSema );
	if ( psSema == NULL )
	{
		printk( "Error : wakeup_sem() called with invalid semaphore %d!!\n", hSema );
		nError = -EINVAL;
		goto error;
	}

	if ( ( psSema->ss_nFlags & SEM_STYLE_MASK ) != SEMSTYLE_COUNTING )
	{
		kerndbg( KERN_DEBUG, __FUNCTION__ "(): Incorrect semaphore style.\n" );

		nError = -EINVAL;
		goto error;
	}

	if ( psSema->ss_psWaitQueue != NULL )
	{
		bNeetSchedule = true;
		nError = wake_up_queue( true, psSema->ss_psWaitQueue, 0, bAll );
	}

      error:
	spinunlock_enable( sem_lock( hSema ), nFlg );

/*  
    if ( bNeetSchedule ) {
    Schedule();
    }
    */
	return ( nError );
}

/** Get information about a kernel semaphore.
 * \par Description:
 *	get_semaphore_info() retrieve information about a kernel semaphore.
 *	You can obtain info about global-semaphores, kernel-semaphores
 *	and semaphores in the local address-space of any running process.
 *
 *	
 * \par Note:
 * \par Warning:
 * \param hSema
 *	Identity of the semaphore to inspect.
 * \param hOwner
 *	Specifies what "name-space" \p hSema lives in. If \p hOwner
 *	is a valid process-id \p hSema should be a local semaphore
 *	id in that process. If \p hOwner is -1 \p hSema should be
 *	a global ID. If \p hOwner is 0 \p hSema should be in the
 *	kernel name-space.
 * \return
 * \par Error codes:
 * \sa
 * \author	Kurt Skauen (kurt@atheos.cx)
 *****************************************************************************/


/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

int get_semaphore_count( sem_id hSema )
{
	int nCount = 1;
	Semaphore_s *psSema;
	int nFlg;

	if ( 0 == hSema )
	{
		printk( "Error : attempt to get count for semaphore 0\n" );
		return ( -EINVAL );
	}

	nFlg = spinlock_disable( sem_lock( hSema ) );

	psSema = get_semaphore_by_handle( hSema );
	if ( psSema != NULL )
	{
		nCount = psSema->ss_lNestCount;
	}

	if ( psSema != NULL && ( psSema->ss_nFlags & SEM_STYLE_MASK ) != SEMSTYLE_COUNTING )
	{
		kerndbg( KERN_DEBUG, __FUNCTION__ "(): Incorrect semaphore style.\n" );

		nCount = -EINVAL;
	}

	spinunlock_enable( sem_lock( hSema ), nFlg );

	return ( nCount );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

thread_id get_semaphore_owner( sem_id hSema )
{
	thread_id hOwner = -1;
	Semaphore_s *psSema;
	int nFlg;

	nFlg = spinlock_disable( sem_lock( hSema ) );

	psSema = get_semaphore_by_handle( hSema );
	if ( psSema != NULL )
	{
		hOwner = psSema->ss_hHolder;
	}

	if ( psSema != NULL && ( psSema->ss_nFlags & SEM_STYLE_MASK ) != SEMSTYLE_COUNTING )
	{
		kerndbg( KERN_DEBUG, __FUNCTION__ "(): Incorrect semaphore style.\n" );

		hOwner = -1;
	}

	spinunlock_enable( sem_lock( hSema ), nFlg );

	return ( hOwner );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/
int is_semaphore_locked( sem_id hSema )
{
	Semaphore_s *psSema;
	RWLock_s *psRWLock;
	int nResult;
	int nFlg;

	/* Whether the caller holds it changes only by what the caller does, so
	 * that needs no spinlock. */
	psSema = sem_slot( hSema );
	if ( psSema != NULL && ( psSema->ss_nFlags & SEM_STYLE_MASK ) == SEMSTYLE_COUNTING )
	{
		return ( psSema->ss_hSemaID == hSema && psSema->ss_hHolder == current_holder_id( CURRENT_THREAD ) && psSema->ss_lNestCount < 1 );
	}

	nFlg = spinlock_disable( sem_lock( hSema ) );

	psSema = get_semaphore_by_handle( hSema );
	psRWLock = ( RWLock_s * ) psSema;

	if ( NULL != psSema )
	{
		switch ( ( psSema->ss_nFlags & SEM_STYLE_MASK ) )
		{
		case SEMSTYLE_RWLOCK:
			nResult = ( psRWLock->rw_psHolders != NULL );
			break;

		default:
			kerndbg( KERN_DEBUG, __FUNCTION__ "(): Unknown semaphore style.\n" );
			nResult = 0;
			break;
		}
	}
	else
	{
		nResult = 0;
	}

	spinunlock_enable( sem_lock( hSema ), nFlg );

	return ( nResult );
}

/**
 * \par Description:
 * Reader-writer locks maintain a list of threads that hold the lock and
 * the ways in which they hold the lock (e.g. for reading or for writing).
 * 
 * This function will look through the list of threads that hold this
 * lock to see if the current lock request can be added to an existing
 * entry.  If not, a new entry is created and the lock request is added
 * to it.
 *
 * \return If an error occurs while allocating memory, -ENOMEM is returned.
 * Otherwise zero is returned and the operation will complete successfully.
 */
static status_t rwlock_add_thread_hold( RWLock_s * psRWLock, thread_id hMyThread, bool bReading )
{
	RWHolder_s *psOurHold = NULL;

	/* We can acquire it right now! */
	psOurHold = kmalloc( sizeof( RWHolder_s ), MEMF_KERNEL | MEMF_CLEAR | MEMF_NOBLOCK );
	if ( psOurHold == NULL )
	{
		kerndbg( KERN_DEBUG, __FUNCTION__ "(): Ran out of memory for holders.\n" );

		return ( -ENOMEM );
	}

	/* Set up with details */
	psOurHold->rwh_hThreadId = hMyThread;

	if ( bReading )
		psOurHold->rwh_nReadCount = 1;
	else
		psOurHold->rwh_nWriteCount = 1;

	/* Insert into holder list */
	psOurHold->rwh_psNext = psRWLock->rw_psHolders;
	psRWLock->rw_psHolders = psOurHold;

	return ( 0 );
}

/**
 * \par Description:
 * Reader-writer locks maintain a list of threads that hold the lock and
 * the ways in which they hold the lock (e.g. for reading or for writing).
 * 
 * This function looks through the list of lock holders for the current
 * thread and removes a reference to it if found.
 *
 * \return If the current thread id is not found, -EACCES is returned.
 * Otherwise the function completes successfully and returns zero.
 */
static status_t rwlock_rem_thread_hold( RWLock_s * psRWLock, thread_id hMyThread, bool bReading )
{
	RWHolder_s **ppsCurrent;

	for ( ppsCurrent = &psRWLock->rw_psHolders; ( *ppsCurrent ) != NULL; ppsCurrent = &( *ppsCurrent )->rwh_psNext )
	{
		if ( ( *ppsCurrent )->rwh_hThreadId == hMyThread )
			break;
	}

	if ( ( *ppsCurrent ) == NULL )
		return ( -EACCES );

	if ( bReading )
	{
		if ( ( *ppsCurrent )->rwh_nReadCount < 1 )
			return ( -EACCES );

		--( *ppsCurrent )->rwh_nReadCount;
	}
	else
	{
		if ( ( *ppsCurrent )->rwh_nWriteCount < 1 )
			return -EACCES;

		--( *ppsCurrent )->rwh_nWriteCount;
	}

	if ( ( *ppsCurrent )->rwh_nReadCount < 1 && ( *ppsCurrent )->rwh_nWriteCount < 1 )
	{
		RWHolder_s *psRemove = ( *ppsCurrent );

		( *ppsCurrent ) = psRemove->rwh_psNext;

		kfree( psRemove );
	}

	return ( 0 );
}

/**
 * \par Description:
 * Reader-writer locks maintain a list of waiting nodes that preserves FIFO
 * scheduling for readers and writers.  Thus a thread must be removed from
 * the waiting list as well as the wait queue when it is ready to leave
 * do_rwlock_lock().
 *
 * This function must only be called while the lock of the semaphore is held.
 */
static status_t rwlock_remove_wait_node( RWLock_s * psRWLock, RWWaiter_s * psWaiter )
{
	RWWaiter_s **ppsCurrent;

	if ( psWaiter->rww_nReading > 1 )
	{
		/* There are other readers using this wait node */
		--psWaiter->rww_nReading;

		return ( 0 );
	}

	/* This wait node should be freed */
	for ( ppsCurrent = &psRWLock->rw_psWaiters; ( *ppsCurrent ) != NULL; ppsCurrent = &( *ppsCurrent )->rww_psNext )
	{
		if ( ( *ppsCurrent ) == psWaiter )
			break;
	}

	if ( ( *ppsCurrent ) == NULL )
		return ( -ENOENT );

	/* Remove from list */
	( *ppsCurrent ) = psWaiter->rww_psNext;

	if ( psWaiter->rww_psWaitQueue != NULL )
	{
		kerndbg( KERN_DEBUG, __FUNCTION__ "(): Freeing wait node, but queue is not empty!\n" );
	}

	kfree( psWaiter );

	return ( 0 );
}

/**
 * \par Description:
 * Whether a writer waits for the lock ahead of the wait node psOurs, or at
 * all when psOurs is NULL. A reader waits behind it; a reader that was queued
 * before it, or behind only readers, does not, its own node included.
 */
static bool rwlock_writer_waits_before( RWLock_s * psRWLock, RWWaiter_s * psOurs )
{
	RWWaiter_s *psWaiter;

	for ( psWaiter = psRWLock->rw_psWaiters; psWaiter != NULL && psWaiter != psOurs; psWaiter = psWaiter->rww_psNext )
	{
		if ( psWaiter->rww_nReading < 0 )
			return ( true );
	}
	return ( false );
}

/**
 * \par Description:
 * Whether a thread holds the lock for writing.
 */
static bool rwlock_is_written( RWLock_s * psRWLock )
{
	RWHolder_s *psHolder;

	for ( psHolder = psRWLock->rw_psHolders; psHolder != NULL; psHolder = psHolder->rwh_psNext )
	{
		if ( psHolder->rwh_nWriteCount > 0 )
			return ( true );
	}
	return ( false );
}

/**
 * \par Description:
 * Finds an appropriate wait node in the lock's wait node list, creating a
 * new node if necessary.
 *
 * \return Returns the wait node found, or NULL if a new node could not be
 * allocated.
 */
static RWWaiter_s *rwlock_find_wait_node( RWLock_s * psRWLock, bool bReading )
{
	RWWaiter_s *psWaiter, *psOurWait = NULL;

	/* Find the last element in the wait node list */
	for ( psWaiter = psRWLock->rw_psWaiters; psWaiter != NULL; psWaiter = psWaiter->rww_psNext )
	{
		psOurWait = psWaiter;
	}

	/* If there is an entry, is it a reader entry? Are we also reading? */
	if ( psOurWait != NULL && psOurWait->rww_nReading > 0 && bReading )
	{
		/* Yes! Add to this wait node. */
		++psOurWait->rww_nReading;
		return ( psOurWait );
	}

	/* No suitable wait node, make a new wait entry */
	psWaiter = kmalloc( sizeof( RWWaiter_s ), MEMF_KERNEL | MEMF_CLEAR | MEMF_NOBLOCK );
	if ( psWaiter == NULL )
	{
		kerndbg( KERN_DEBUG, __FUNCTION__ "(): Ran out of memory for waiters.\n" );
		return NULL;
	}

	if ( bReading )
		psWaiter->rww_nReading = 1;
	else
		psWaiter->rww_nReading = -1;

	/* Add to list */
	if ( psOurWait )
		psOurWait->rww_psNext = psWaiter;
	else
		psRWLock->rw_psWaiters = psWaiter;

	return ( psWaiter );
}

/**
 * \par Description:
 * Returns the rw-lock count for the either the current thread or
 * all threads, for either read or write.
 */
static status_t do_rwlock_get_count( sem_id hSema, bool bShared, bool bAll )
{
	Thread_s *psMyThread = CURRENT_THREAD;
	thread_id hMyThread = psMyThread->tr_hThreadID;
	Semaphore_s *psSema;
	int nCount = 0;
	int nFlg;

	if ( 0 == hSema )
	{
		kerndbg( KERN_DEBUG, __FUNCTION__ "(): Attempt to get count for semaphore 0\n" );

		return ( -EINVAL );
	}

	nFlg = spinlock_disable( sem_lock( hSema ) );

	if ( ( psSema = get_semaphore_by_handle( hSema ) ) )
	{
		if ( ( psSema->ss_nFlags & SEM_STYLE_MASK ) == SEMSTYLE_RWLOCK )
		{
			RWLock_s *psRWLock = ( RWLock_s * ) psSema;
			RWHolder_s *psHolder;

			for ( psHolder = psRWLock->rw_psHolders; psHolder != NULL; psHolder = psHolder->rwh_psNext )
			{
				if ( bAll || psHolder->rwh_hThreadId == hMyThread )
				{
					if ( bShared )
						nCount += psHolder->rwh_nReadCount;
					else
						nCount += psHolder->rwh_nWriteCount;
				}
			}
		}
		else
		{
			kerndbg( KERN_DEBUG, __FUNCTION__ "(): Incorrect semaphore style.\n" );
			dump_semaphore( psSema, false );

			nCount = -EINVAL;
		}
	}
	else
	{
		kerndbg( KERN_DEBUG, __FUNCTION__ "(): Invalid semaphore id %d.\n", hSema );

		nCount = -EINVAL;
	}

	spinunlock_enable( sem_lock( hSema ), nFlg );

	return ( nCount );
}

status_t rwl_count_readers( sem_id hSema )
{
	return do_rwlock_get_count( hSema, true, false );
}

status_t rwl_count_all_readers( sem_id hSema )
{
	return do_rwlock_get_count( hSema, true, true );
}

status_t rwl_count_writers( sem_id hSema )
{
	return do_rwlock_get_count( hSema, false, false );
}

status_t rwl_count_all_writers( sem_id hSema )
{
	return do_rwlock_get_count( hSema, false, true );
}

#ifdef __LOCK_ORDER_CHECK__
/* Tells the lock order checker that the caller is about to wait for the
 * reader-writer lock hSema. Readers and writers are one class: a reader
 * waits too when a writer waits.
 */
static void lockorder_want_rwlock( sem_id hSema, bool bWantShared )
{
	thread_id hMyThread = CURRENT_THREAD->tr_hThreadID;
	Semaphore_s *psSema;
	bool bUpgrade = false;
	int nClass = 0;
	int nFlg;

	nFlg = spinlock_disable( sem_lock( hSema ) );
	psSema = get_semaphore_by_handle( hSema );
	if ( psSema != NULL && ( psSema->ss_nFlags & SEM_STYLE_MASK ) == SEMSTYLE_RWLOCK )
	{
		RWHolder_s *psHolder;

		nClass = psSema->ss_nLockClass;
		for ( psHolder = ( ( RWLock_s * ) psSema )->rw_psHolders; psHolder != NULL; psHolder = psHolder->rwh_psNext )
		{
			if ( psHolder->rwh_hThreadId == hMyThread && psHolder->rwh_nWriteCount == 0 )
			{
				bUpgrade = ( bWantShared == false );
			}
		}
	}
	spinunlock_enable( sem_lock( hSema ), nFlg );
	if ( bUpgrade )
	{
		lockorder_upgrade( nClass );
	}
	else
	{
		lockorder_want( nClass | ( bWantShared ? LO_READ : 0 ) );
	}
}
#endif

/**
 * \par Description:
 * Tries to lock the reader-writer lock hSema for shared or exclusive access.
 * If exclusive access is requested and the current thread holds a shared
 * lock, a lock upgrade is attempted.
 */
static status_t do_rwlock_lock( bool bIgnored, sem_id hSema, bool bWantShared, uint32 nFlags, bigtime_t nTimeOut )
{
	Thread_s *psMyThread = CURRENT_THREAD;
	thread_id hMyThread = psMyThread->tr_hThreadID;
	int nFlg;
	int nError;
	bigtime_t nResumeTime;
	bool bWakeNext;
	WaitQueue_s **ppsWaitQueue = NULL;
	RWWaiter_s *psWaiter = NULL;
	RWLock_s *psRWLock = NULL;

	if ( 0 == hSema )
	{
		kerndbg( KERN_WARNING, __FUNCTION__ "(): Attempt to lock rwlock 0\n" );
		return ( -EINVAL );
	}
#ifdef __LOCK_ORDER_CHECK__
	if ( nTimeOut != 0 )
	{
		lockorder_want_rwlock( hSema, bWantShared );
	}
#endif

	/* Disable interrupts and acquire the lock of the semaphore */
	nFlg = spinlock_disable( sem_lock( hSema ) );

	if ( atomic_read( &sem_lock( hSema )->sl_nNest ) != 1 )
	{
		kerndbg( KERN_FATAL, __FUNCTION__ "(): Spinlock of the semaphore held more than once - BAD.\n" );
	}

	/* Calculate resume time (ignored if nTimeOut == INFINITE_TIMEOUT) */
	nResumeTime = get_resume_time( nTimeOut );

	/* Loop until we acquire the rw-lock or an error is detected. */

	/**
	 * Store the wait queue we have been using so we can remove
	 * from the correct queue.
	 **/
	for ( ;; )
	{
		Semaphore_s *psSema;
		RWHolder_s *psHolder, *psOurHold = NULL;
		WaitQueue_s sSleepNode;
		WaitQueue_s sWaitNode;
		bool bLockHeld = false, bHeldShared = false;
		bool bOtherReaders = false, bOtherWriters = false;


		nError = 0;
		bWakeNext = false;

		/* Get the RW lock structure */
		psSema = get_semaphore_by_handle( hSema );
		psRWLock = ( RWLock_s * ) psSema;

		if ( NULL == psSema )
		{
			kerndbg( KERN_DEBUG, __FUNCTION__ "(): Invalid semaphore id: %d\n", hSema );
			nError = -EINVAL;
			break;
		}

		if ( ( psSema->ss_nFlags & SEM_STYLE_MASK ) != SEMSTYLE_RWLOCK )
		{
			kerndbg( KERN_DEBUG, __FUNCTION__ "(): Incorrect semaphore style (id %d).\n", hSema );
			nError = -EINVAL;
			break;
		}

		/* See if we hold the mutex and who else holds it */
		for ( psHolder = psRWLock->rw_psHolders; psHolder != NULL; psHolder = psHolder->rwh_psNext )
		{

			if ( psHolder->rwh_hThreadId == hMyThread )
			{
				psOurHold = psHolder;
				bLockHeld = true;
				bHeldShared = ( psHolder->rwh_nWriteCount == 0 );
			}
			else
			{
				bOtherReaders = ( bOtherReaders || psHolder->rwh_nReadCount > 0 );
				bOtherWriters = ( bOtherWriters || psHolder->rwh_nWriteCount > 0 );
			}
		}

		/**
		 * What are we trying to do?
		 * Read-lock? Write-lock? Upgrade? Recursive-lock?
		 **/
		if ( bLockHeld )
		{
			/* We hold a lock. */
			if ( bHeldShared )
			{
				/* We have a read lock */
				if ( bWantShared )
				{
					/* Recursive read lock -- always granted */
					++psOurHold->rwh_nReadCount;
					break;
				}
				else	// bWantShared == false
				{

					/**
					 * Upgrade read lock to add write -- will fail if someone else is
					 * also trying to upgrade.
					 **/
					if ( bOtherReaders )
					{

						/**
						 * Look to see if another thread is registered as wanting to
						 * upgrade.
						 **/
						if ( psSema->ss_hHolder != hMyThread && psSema->ss_hHolder != -1 )
						{
							/* Upgrade attempt fails.  Return to the user. */
							kerndbg( KERN_DEBUG, __FUNCTION__ "(): Another upgrade attempt is underway.\n" );
							nError = -EBUSY;
							break;
						}
						else
						{
							/* Register as wanting to upgrade.  Add self to wait queue. */
							psSema->ss_hHolder = hMyThread;
							ppsWaitQueue = &psSema->ss_psWaitQueue;
						}
					}
					else	// bOtherReaders == false
					{
						/* No other readers -- we can safely upgrade now */
#ifdef __ENABLE_DEBUG__
						/* Consistency checks */
						if ( bOtherWriters )
						{
							kerndbg( KERN_DEBUG, __FUNCTION__ "(): We have read lock, but someone else is writing!\n" );
							nError = -EINVAL;
							break;
						}

						if ( psRWLock->rw_psHolders == NULL )
						{
							kerndbg( KERN_FATAL, __FUNCTION__ "(): We hold lock, but we aren't in the list.\n" );
							nError = -EINVAL;
							break;
						}

						if ( psRWLock->rw_psHolders->rwh_hThreadId != hMyThread )
						{
							kerndbg( KERN_FATAL, __FUNCTION__ "(): Only we (%d) hold the lock, but we aren't the first in the list.\n", hMyThread );
							dump_semaphore( psSema, false );
							nError = -EINVAL;
							break;
						}
#endif
						if ( psSema->ss_hHolder != hMyThread && psSema->ss_hHolder != -1 )
						{
							/* Upgrade attempt fails.  Return to the user. */
							kerndbg( KERN_DEBUG, __FUNCTION__ "(): Another upgrade attempt is underway.\n" );
							nError = -EBUSY;
							break;
						}

						psSema->ss_hHolder = -1;
						++psRWLock->rw_psHolders->rwh_nWriteCount;
						break;
					}
				}
			}
			else	// bHeldShared == false, i.e. we hold a write lock
			{
#ifdef __ENABLE_DEBUG__
				/* Consistency checks */
				if ( bOtherWriters )
				{
					kerndbg( KERN_DEBUG, __FUNCTION__ "(): We have write lock, but someone else is writing!\n" );
					nError = -EINVAL;
					break;
				}

				if ( bOtherReaders )
				{
					kerndbg( KERN_DEBUG, __FUNCTION__ "(): We have write lock, but someone else is reading!\n" );
					nError = -EINVAL;
					break;
				}

				if ( psRWLock->rw_psHolders == NULL )
				{
					kerndbg( KERN_FATAL, __FUNCTION__ "(): We hold write lock, but we aren't in the list.\n" );
					nError = -EINVAL;
					break;
				}

				if ( psRWLock->rw_psHolders->rwh_hThreadId != hMyThread )
				{
					kerndbg( KERN_FATAL, __FUNCTION__ "(): Only we (%d) hold the lock, but we aren't the first in the list.\n", hMyThread );
					dump_semaphore( psSema, false );
					nError = -EINVAL;
					break;
				}
#endif
				/* We have a write lock */
				if ( bWantShared )
				{
					/* Read lock on write lock -- will always be granted */
					++psRWLock->rw_psHolders->rwh_nReadCount;
					break;
				}
				else
				{
					/* Recursive write lock -- should be allowed? */
					++psRWLock->rw_psHolders->rwh_nWriteCount;
					break;
				}
			}
		}
		else		// bLockHeld == false
		{
			/* We don't hold the lock. */
			if ( bWantShared )
			{
				/* We want a shared lock */
				if ( bOtherWriters )
				{
					/* We have to wait -- is this the first time? */
					if ( psWaiter == NULL )
					{
						psWaiter = rwlock_find_wait_node( psRWLock, true );
						if ( psWaiter == NULL )
						{
							nError = -ENOMEM;
							break;
						}

						ppsWaitQueue = &psWaiter->rww_psWaitQueue;
					}
					/* else { We will wait on the same queue again. } */
				}
				else	// bOtherWriters == false
				{
					/* Readers wait behind a writer that waits; not behind other
					 * readers, nor behind their own wait node, which a woken reader
					 * still has (it slept again for ever when it counted its own). */
					if ( rwlock_writer_waits_before( psRWLock, psWaiter ) == false )
					{
						/* We can acquire a shared lock now */
						nError = rwlock_add_thread_hold( psRWLock, hMyThread, true );
						break;
					}

					/* We have to wait -- is this the first time? It went on
					 * here, as if it had the lock, without waiting. */
					if ( psWaiter == NULL )
					{
						psWaiter = rwlock_find_wait_node( psRWLock, true );
						if ( psWaiter == NULL )
						{
							nError = -ENOMEM;
							break;
						}

						ppsWaitQueue = &psWaiter->rww_psWaitQueue;
					}
					/* else { We will wait on the same queue again. } */
				}
			}
			else	// bWantShared == false
			{
				/* We want an exclusive lock */
				if ( bOtherReaders || bOtherWriters )
				{
					/* We have to wait -- is this the first time? */
					if ( psWaiter == NULL )
					{
						psWaiter = rwlock_find_wait_node( psRWLock, false );
						if ( psWaiter == NULL )
						{
							nError = -ENOMEM;
							break;
						}

						ppsWaitQueue = &psWaiter->rww_psWaitQueue;
					}
					/* else { We will wait on the same queue again. } */
				}
				else
				{
					/* We can acquire it now! */
					nError = rwlock_add_thread_hold( psRWLock, hMyThread, false );
					break;
				}
			}
		}

		/* Now check if we have a zero timeout */
		if ( 0 == nTimeOut )
		{
			nError = -EWOULDBLOCK;
			break;
		}
		sched_lock();
		if ( ( nFlags & SEM_NOSIG ) == 0 && signal_came_before_wait() )
		{
			nError = -EINTR;
			sched_unlock();
			break;
		}

		/* Do we have a timeout at all? */
		if ( INFINITE_TIMEOUT == nTimeOut )
		{
			psMyThread->tr_nState = TS_WAIT;
		}
		else
		{
			/* Has the timeout expired? */
			if ( get_system_time() > nResumeTime )
			{
				nError = -ETIME;
				sched_unlock();
				break;
			}
			else
			{
				/* Add to sleep queue as well so we will be woken after timeout */
				psMyThread->tr_nState = TS_SLEEP;
				sSleepNode.wq_bIsMember = false;
				sSleepNode.wq_hThread = hMyThread;
				sSleepNode.wq_nResumeTime = nResumeTime;
				add_to_sleeplist( false, &sSleepNode );
			}
		}

		/* If we get here, we are waiting this time. */
		sWaitNode.wq_hThread = hMyThread;
		psMyThread->tr_hBlockSema = hSema;
#ifdef SYLLABLE_DEBUG_CHECKS
		psMyThread->tr_nBlockStart = get_system_time();
		psMyThread->tr_bHungReported = false;
#endif

		add_to_waitlist( false, ppsWaitQueue, &sWaitNode );
		sched_unlock();
		/* Give up the lock of the semaphore, yield processor until we are woken up */
		spinunlock_enable( sem_lock( hSema ), nFlg );

		Schedule();

		nFlg = spinlock_disable( sem_lock( hSema ) );

		/**
		 * Okay, someone has woken us up.  Check our initial assumptions,
		 * then try the whole process again.
		 **/
		if ( INFINITE_TIMEOUT != nTimeOut )
		{
			remove_from_sleeplist( &sSleepNode );
		}

		psSema = get_semaphore_by_handle( hSema );
		psRWLock = ( RWLock_s * ) psSema;
		if ( NULL == psSema )
		{
			kerndbg( KERN_DEBUG, __FUNCTION__ "(): RW lock %d deleted while we waited for it!\n", hSema );
			nError = -EINVAL;
			psWaiter = NULL;	/* Will no longer be valid */
			break;
		}

		/* Remove from the current wait queue */
		bWakeNext = true;	/* We are consuming a wake-up message */
		remove_from_waitlist( true, ppsWaitQueue, &sWaitNode );
		psMyThread->tr_hBlockSema = -1;

		if ( ( nFlags & SEM_NOSIG ) == 0 && is_signal_pending() )
		{
			nError = -EINTR;
			break;
		}
	}

	/* If the lock is still intact, clean up before exiting */
	if ( psRWLock != NULL )
	{
		/* Remove our wait node, if any */
		if ( psWaiter != NULL )
		{
			if ( rwlock_remove_wait_node( psRWLock, psWaiter ) < 0 )
			{
				kerndbg( KERN_DEBUG, __FUNCTION__ "(): Tried to remove non-existent wait node!\n" );
			}
		}

		/* Remove our upgrade marker if set */
		if ( psRWLock->rw_sSemaphore.ss_hHolder == hMyThread )
			psRWLock->rw_sSemaphore.ss_hHolder = -1;

		if ( 0 != nError && bWakeNext && psRWLock->rw_psWaiters != NULL )
		{
			/* If we give up, we'd better wake up the next wait node */
			wake_up_queue( true, psRWLock->rw_psWaiters->rww_psWaitQueue, 0, true );
		}
#ifdef __LOCK_ORDER_CHECK__
		if ( nError == 0 )
		{
			lockorder_got( psRWLock->rw_sSemaphore.ss_nLockClass | ( bWantShared ? LO_READ : 0 ) );
		}
#endif
	}

	spinunlock_enable( sem_lock( hSema ), nFlg );

	return ( nError );
}


/**
 * \par Description:
 * Kernel library call.
 */
status_t rwl_lock_read_ex( sem_id hSema, uint32 nFlags, bigtime_t nTimeOut )
{
	return do_rwlock_lock( true, hSema, true, nFlags, nTimeOut );
}

/* These two wait through signals, as LOCK() does */
status_t rwl_lock_read( sem_id hSema )
{
	return do_rwlock_lock( true, hSema, true, SEM_NOSIG, INFINITE_TIMEOUT );
}

status_t rwl_lock_write_ex( sem_id hSema, uint32 nFlags, bigtime_t nTimeOut )
{
	return do_rwlock_lock( true, hSema, false, nFlags, nTimeOut );
}

status_t rwl_lock_write( sem_id hSema )
{
	return do_rwlock_lock( true, hSema, false, SEM_NOSIG, INFINITE_TIMEOUT );
}

/**
 * \par Description:
 * Converts one read lock held by the current thread into an anonymous
 * read lock that can be recaptured by another thread.
 */
status_t rwl_convert_to_anon( sem_id hSema )
{
	Thread_s *psMyThread = CURRENT_THREAD;
	thread_id hMyThread = psMyThread->tr_hThreadID;
	Semaphore_s *psSema;
	RWLock_s *psRWLock;
	int nFlg;

	if ( 0 == hSema )
	{
		kerndbg( KERN_DEBUG, __FUNCTION__ "(): Attempt to convert r-w lock 0\n" );
		return ( -EINVAL );
	}

	/* Acquire the lock of the semaphore */
	nFlg = spinlock_disable( sem_lock( hSema ) );

	psSema = get_semaphore_by_handle( hSema );
	psRWLock = ( RWLock_s * ) psSema;
	if ( psSema == NULL )
	{
		spinunlock_enable( sem_lock( hSema ), nFlg );

		kerndbg( KERN_DEBUG, __FUNCTION__ "(): Called with invalid r-w lock %d!\n", hSema );
		return ( -EINVAL );
	}

	if ( ( psSema->ss_nFlags & SEM_STYLE_MASK ) != SEMSTYLE_RWLOCK )
	{
		spinunlock_enable( sem_lock( hSema ), nFlg );

		kerndbg( KERN_DEBUG, __FUNCTION__ "(): Called with invalid semaphore style.\n" );

		return ( -EINVAL );
	}

	/* Check that we hold the kind of lock we are unlocking */
	if ( rwlock_rem_thread_hold( psRWLock, hMyThread, true ) < 0 )
	{
		spinunlock_enable( sem_lock( hSema ), nFlg );

		kerndbg( KERN_DEBUG, __FUNCTION__ "(): Thread ID %d does not hold read lock for sema %d.\n", hMyThread, hSema );

		dump_semaphore( psSema, false );

		return ( -EACCES );
	}

#ifdef __LOCK_ORDER_CHECK__
	lockorder_put( psSema->ss_nLockClass | LO_READ );
#endif
	/* Check if upgrade is in progress */
	if ( rwlock_add_thread_hold( psRWLock, -2, true ) < 0 )
	{
		spinunlock_enable( sem_lock( hSema ), nFlg );

		kerndbg( KERN_DEBUG, __FUNCTION__ "(): Lock conversion failed due to insufficient memory.\n" );

		dump_semaphore( psSema, false );

		return ( -ENOMEM );
	}

	spinunlock_enable( sem_lock( hSema ), nFlg );

	return ( 0 );
}

/**
 * \par Description:
 * Converts one anonymous read lock into a read lock held by this thread.
 */
status_t rwl_convert_from_anon( sem_id hSema )
{
	Thread_s *psMyThread = CURRENT_THREAD;
	thread_id hMyThread = psMyThread->tr_hThreadID;
	Semaphore_s *psSema;
	RWLock_s *psRWLock;
	int nFlg;

	if ( 0 == hSema )
	{
		kerndbg( KERN_DEBUG, __FUNCTION__ "(): Attempt to convert r-w lock 0\n" );
		return ( -EINVAL );
	}

	/* Acquire the lock of the semaphore */
	nFlg = spinlock_disable( sem_lock( hSema ) );

	psSema = get_semaphore_by_handle( hSema );
	psRWLock = ( RWLock_s * ) psSema;
	if ( psSema == NULL )
	{
		spinunlock_enable( sem_lock( hSema ), nFlg );

		kerndbg( KERN_DEBUG, __FUNCTION__ "(): Called with invalid r-w lock %d!\n", hSema );
		return ( -EINVAL );
	}

	if ( ( psSema->ss_nFlags & SEM_STYLE_MASK ) != SEMSTYLE_RWLOCK )
	{
		spinunlock_enable( sem_lock( hSema ), nFlg );

		kerndbg( KERN_DEBUG, __FUNCTION__ "(): Called with invalid semaphore style.\n" );

		return ( -EINVAL );
	}

	/* Check that we hold the kind of lock we are unlocking */
	if ( rwlock_rem_thread_hold( psRWLock, -2, true ) < 0 )
	{
		spinunlock_enable( sem_lock( hSema ), nFlg );

		kerndbg( KERN_DEBUG, __FUNCTION__ "(): No anonymous read locks held for sema %d.\n", hSema );

		dump_semaphore( psSema, false );

		return ( -EACCES );
	}

	/* Check if upgrade is in progress */
	if ( rwlock_add_thread_hold( psRWLock, hMyThread, true ) < 0 )
	{
		spinunlock_enable( sem_lock( hSema ), nFlg );

		kerndbg( KERN_DEBUG, __FUNCTION__ "(): Lock conversion failed due to insufficient memory.\n" );

		dump_semaphore( psSema, false );

		return ( -ENOMEM );
	}

#ifdef __LOCK_ORDER_CHECK__
	lockorder_got( psSema->ss_nLockClass | LO_READ );
#endif
	spinunlock_enable( sem_lock( hSema ), nFlg );

	return ( 0 );
}

/**
 * \par Description:
 * Unlocks a reader-writer lock.
 */
static status_t do_rwlock_unlock( bool bIgnored, sem_id hSema, bool bShared )
{
	Thread_s *psMyThread = CURRENT_THREAD;
	thread_id hMyThread = psMyThread->tr_hThreadID;
	Semaphore_s *psSema;
	RWLock_s *psRWLock;
	WaitQueue_s *psWaitQueue = NULL;
	int nFlg;

	if ( 0 == hSema )
	{
		kerndbg( KERN_DEBUG, __FUNCTION__ "(): Attempt to unlock r-w lock 0\n" );
		return ( -EINVAL );
	}

	/* Acquire the lock of the semaphore */
	nFlg = spinlock_disable( sem_lock( hSema ) );

	psSema = get_semaphore_by_handle( hSema );
	psRWLock = ( RWLock_s * ) psSema;
	if ( psSema == NULL )
	{
		spinunlock_enable( sem_lock( hSema ), nFlg );

		kerndbg( KERN_DEBUG, __FUNCTION__ "(): Called with invalid r-w lock %d!\n", hSema );
		return ( -EINVAL );
	}

	if ( ( psSema->ss_nFlags & SEM_STYLE_MASK ) != SEMSTYLE_RWLOCK )
	{
		spinunlock_enable( sem_lock( hSema ), nFlg );

		kerndbg( KERN_DEBUG, __FUNCTION__ "(): Called with invalid semaphore style.\n" );

		return ( -EINVAL );
	}

	/* Check that we hold the kind of lock we are unlocking */
	if ( rwlock_rem_thread_hold( psRWLock, hMyThread, bShared ) < 0 )
	{
		spinunlock_enable( sem_lock( hSema ), nFlg );

		kerndbg( KERN_DEBUG, __FUNCTION__ "(): Thread ID %d does not hold %s lock for sema %d.\n", hMyThread, bShared ? "read" : "write", hSema );

		dump_semaphore( psSema, false );

		return ( -EACCES );
	}

#ifdef __LOCK_ORDER_CHECK__
	lockorder_put( psSema->ss_nLockClass | ( bShared ? LO_READ : 0 ) );
#endif
	/* Check if upgrade is in progress */
	if ( psSema->ss_hHolder != -1 )
	{
		/* Upgrade may proceed? */
		if ( psRWLock->rw_psHolders != NULL )
		{
			if ( psRWLock->rw_psHolders->rwh_psNext == NULL && psRWLock->rw_psHolders->rwh_hThreadId == psSema->ss_hHolder )
			{
				/* Yes. Upgrade may proceed. */
				psWaitQueue = psSema->ss_psWaitQueue;
			}
			else
			{
				/* No. There is more than one person holding the lock,
				 * so don't wake up -- upgrade will fail.
				 **/
				psWaitQueue = NULL;
			}
		}
		else
		{
			/* Inconsistency -- no-one left holding, but upgrade in progress! */
			kerndbg( KERN_DEBUG, __FUNCTION__ "(): Upgrade in progress but all locks were undone!\n" );

			psWaitQueue = psSema->ss_psWaitQueue;
		}
	}
	else
	{
		/* Upgrade not in progress: wake the first waiters when they can have
		 * the lock now -- anyone when no one holds it, readers when no one
		 * writes. A writer that keeps a read lock, or one reader of several
		 * that lets go, left waiting readers asleep until every reader had
		 * let go: a reader that waited for one of them waited for ever. */
		if ( psRWLock->rw_psWaiters != NULL && ( psRWLock->rw_psHolders == NULL ||
			( psRWLock->rw_psWaiters->rww_nReading > 0 && rwlock_is_written( psRWLock ) == false ) ) )
		{
			psWaitQueue = psRWLock->rw_psWaiters->rww_psWaitQueue;
		}
	}

	if ( psWaitQueue != NULL )
		wake_up_queue( true, psWaitQueue, 0, true );

	spinunlock_enable( sem_lock( hSema ), nFlg );

	return ( 0 );
}

/**
 * \par Description:
 * Kernel library call.
 */
status_t rwl_unlock_read( sem_id hSema )
{
	return do_rwlock_unlock( true, hSema, true );
}

/**
 * \par Description:
 * Kernel library call.
 */
status_t rwl_unlock_write( sem_id hSema )
{
	return do_rwlock_unlock( true, hSema, false );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/
void dump_semaphore( Semaphore_s *psSema, bool bShort )
{
	RWLock_s *psRWLock = ( RWLock_s * ) psSema;

	if ( psSema == NULL )
		return;

	dbprintf( DBP_DEBUGGER, "Semaphore %05d (\"%s\"):", psSema->ss_hSemaID, psSema->ss_zName );

	switch ( ( psSema->ss_nFlags & SEM_STYLE_MASK ) )
	{
	case SEMSTYLE_COUNTING:
		if ( bShort )
			dbprintf( DBP_DEBUGGER, "  Style: counting  Count: %d  Flags: 0x%8.8X Owner: %d\n", psSema->ss_lNestCount, psSema->ss_nFlags, psSema->ss_hHolder );
		else
			dbprintf( DBP_DEBUGGER, "  Style: counting\n  Count: %d\n  Flags: 0x%8.8X\n  Owner: %d\n  Nest: %d\n", psSema->ss_lNestCount, psSema->ss_nFlags, psSema->ss_hHolder , psSema->ss_lNestCount);
		break;

	case SEMSTYLE_RWLOCK:
		if ( bShort )
		{
			dbprintf( DBP_DEBUGGER, "  Style: reader-writer\n" );
			break;
		}

		dbprintf( DBP_DEBUGGER, "  Style: reader-writer\n  Holders:" );

		if ( psRWLock->rw_psHolders )
		{
			RWHolder_s *psHolder;

			dbprintf( DBP_DEBUGGER, "\n" );

			for ( psHolder = psRWLock->rw_psHolders; psHolder != NULL; psHolder = psHolder->rwh_psNext )
			{
				dbprintf( DBP_DEBUGGER, "    Thread %-6d:  %-3d Read; %-3d Write.\n", psHolder->rwh_hThreadId, psHolder->rwh_nReadCount, psHolder->rwh_nWriteCount );
			}
		}
		else
		{
			dbprintf( DBP_DEBUGGER, " none\n" );
		}
		break;

	default:
		dbprintf( DBP_DEBUGGER, "  Style: unknown\n" );
		break;
	}

	dbprintf( DBP_DEBUGGER, "\n" );
}

void dump_sem_list( int argc, char **argv )
{
	bool bShort = true;
	int i;

	if ( argc > 2 )
	{
		dbprintf( DBP_DEBUGGER, "Usage: %s [short|long]\n", *argv );

		return;
	}

	if ( argc > 1 && strcmp( argv[1], "long" ) == 0 )
	{
		bShort = false;
	}

	for ( i = 0; i < g_sSemaphores.st_nMaxCount; ++i )
	{
		dump_semaphore( get_semaphore_by_handle( i ), bShort );
	}
}

static void db_dump_semaphore( int argc, char **argv )
{
	sem_id hSema;
	Semaphore_s *psSema = NULL;
	bool bShort = true;

	if ( argc < 2 || argc > 3 )
	{
		dbprintf( DBP_DEBUGGER, "Usage: %s [short|long] sem-id\n", *argv );

		return;
	}

	++argv;

	if ( argc > 1 )
	{
		if ( strcmp( *argv, "long" ) == 0 )
		{
			bShort = false;
			++argv, --argc;
		}
		else if ( strcmp( *argv, "short" ) == 0 )
		{
			bShort = true;
			++argv, --argc;
		}
	}

	hSema = atol( *argv );
	if ( hSema < 1 )
	{
		dbprintf( DBP_DEBUGGER, "Invalid semaphore id: %d\n", hSema );

		return;
	}

	psSema = get_semaphore_by_handle( hSema );
	if ( psSema == NULL )
	{
		dbprintf( DBP_DEBUGGER, "Invalid semaphore id: %d\n", hSema );

		return;
	}

	dump_semaphore( psSema, bShort );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

void db_toggle_sema( int argc, char **argv )
{
	sem_id hSem;
	Semaphore_s *psSema;

	if ( argc != 2 )
	{
		dbprintf( DBP_DEBUGGER, "Usage : %s sem_id\n", argv[0] );
		return;
	}
	hSem = atol( argv[1] );

	psSema = get_semaphore_by_handle( hSem );

	if ( NULL != psSema )
	{
		if ( ( psSema->ss_nFlags & SEM_STYLE_MASK ) == SEMSTYLE_COUNTING )
		{
			dbprintf( DBP_DEBUGGER, "Toggle semaphore '%s'\n", psSema->ss_zName );
			UNLOCK( hSem );
			atomic_sub( ( atomic_t * )&psSema->ss_nState, SEM_STATE( 1 ) );
		}
		else
		{
			dbprintf( DBP_DEBUGGER, "Can't toggle non-counting semaphore.\n" );
		}
	}
	else
	{
		dbprintf( DBP_DEBUGGER, "Error: semaphore %d does not exist\n", hSem );
	}
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

static void db_unlock_sema( int argc, char **argv )
{
	sem_id hSem;
	Semaphore_s *psSema;
	int nCount = 1;

	if ( argc < 2 || argc > 3 )
	{
		dbprintf( DBP_DEBUGGER, "usage : %s sem_id [count]\n", argv[0] );
		return;
	}
	hSem = atol( argv[1] );

	if ( argc > 2 )
		nCount = ( int )atol( argv[2] );

	psSema = get_semaphore_by_handle( hSem );

	if ( NULL != psSema )
	{
		dbprintf( DBP_DEBUGGER, "Unlock semaphore '%s'\n", psSema->ss_zName );
		unlock_semaphore_ex( hSem, nCount );
	}
	else
	{
		dbprintf( DBP_DEBUGGER, "Error: semaphore %d does not exist\n", hSem );
	}
}

static void db_count_sema( int argc, char **argv )
{
	sem_id hSem;
	Semaphore_s *psSema;
	int nCount;

	if ( argc != 2 )
	{
		dbprintf( DBP_DEBUGGER, "Usage: %s sem_id\n", argv[0] );
		return;
	}
	hSem = atol( argv[1] );

	psSema = get_semaphore_by_handle( hSem );

	if ( NULL != psSema )
	{
		nCount = get_semaphore_count( hSem );
		dbprintf( DBP_DEBUGGER, "Semaphore '%s' count: %d\n", psSema->ss_zName, nCount );
	}
	else
	{
		dbprintf( DBP_DEBUGGER, "Error: semaphore %d does not exist\n", hSem );
	}
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

static void db_lock_sema( int argc, char **argv )
{
	sem_id hSem;
	Semaphore_s *psSema;

	if ( argc != 2 )
	{
		dbprintf( DBP_DEBUGGER, "usage : %s sem_id\n", argv[0] );
		return;
	}
	hSem = atol( argv[1] );

	psSema = get_semaphore_by_handle( hSem );

	if ( NULL != psSema )
	{
		dbprintf( DBP_DEBUGGER, "Lock semaphore '%s'\n", psSema->ss_zName );
		atomic_sub( ( atomic_t * )&psSema->ss_nState, SEM_STATE( 1 ) );
	}
	else
	{
		dbprintf( DBP_DEBUGGER, "Error: semaphore %d does not exist\n", hSem );
	}
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

void init_semaphores( void )
{
	register_debug_cmd( "ls_sem", "dump the semaphore list.", dump_sem_list );
	register_debug_cmd( "show_sem", "show a semaphore entry.", db_dump_semaphore );
	register_debug_cmd( "toggle_sem", "unlock, then lock a semaphore.", db_toggle_sema );
	register_debug_cmd( "lock", "lock a semaphore.", db_lock_sema );
	register_debug_cmd( "unlock", "unlock a semaphore.", db_unlock_sema );
	register_debug_cmd( "sem_count", "show semaphore count", db_count_sema );
}

#ifdef SYLLABLE_DEBUG_CHECKS
/* The watchdog thread (debugcheck.c): reports the threads that have waited
   nLimit us for a kernel lock, a semaphore made with a count of one, that
   another thread holds, once for each wait, with what that thread does */
void debug_find_hung_waits( bigtime_t nLimit )
{
	struct
	{
		thread_id hWaiter, hHolder;
		sem_id hSema, hHolderWaits;
		int nSeconds, nHolderState;
		char zWaiter[OS_NAME_LENGTH], zHolder[OS_NAME_LENGTH], zSema[OS_NAME_LENGTH];
	} asFound[4];
	int nFound = 0, i, nLock;
	bigtime_t nNow = get_system_time();
	thread_id hThread;
	Thread_s *psThread;
	int nFlg;

	/* The lock of a semaphore comes before the scheduler's: for each of them
	   the threads that wait for a semaphore it guards */
	for ( nLock = 0; nLock < SEM_LOCK_COUNT; ++nLock )
	{
		nFlg = spinlock_disable( sem_lock( nLock ) );
		sched_lock();
		FOR_EACH_THREAD( hThread, psThread )
		{
			Semaphore_s *psSema;
			Thread_s *psHolder;

			if ( nFound == 4 )
				break;
			if ( psThread->tr_hBlockSema < 0 || sem_lock( psThread->tr_hBlockSema ) != sem_lock( nLock ) )
				continue;
			if ( psThread->tr_bHungReported || nNow - psThread->tr_nBlockStart < nLimit )
				continue;
			psSema = get_semaphore_by_handle( psThread->tr_hBlockSema );
			if ( psSema == NULL || !psSema->ss_bIsLock || psSema->ss_lNestCount > 0 || psSema->ss_hHolder < 0 || psSema->ss_hHolder == hThread )
				continue;
			psHolder = get_thread_by_handle( psSema->ss_hHolder );
			psThread->tr_bHungReported = true;
			asFound[nFound].hWaiter = hThread;
			asFound[nFound].hHolder = psSema->ss_hHolder;
			asFound[nFound].hSema = psThread->tr_hBlockSema;
			asFound[nFound].nSeconds = ( nNow - psThread->tr_nBlockStart ) / 1000000;
			strcpy( asFound[nFound].zWaiter, psThread->tr_zName );
			strcpy( asFound[nFound].zSema, psSema->ss_zName );
			if ( psHolder != NULL )
			{
				strcpy( asFound[nFound].zHolder, psHolder->tr_zName );
				asFound[nFound].nHolderState = psHolder->tr_nState;
				asFound[nFound].hHolderWaits = psHolder->tr_hBlockSema;
			}
			else
			{
				strcpy( asFound[nFound].zHolder, "gone" );
				asFound[nFound].nHolderState = -1;
				asFound[nFound].hHolderWaits = -1;
			}
			nFound++;
		}
		sched_unlock();
		spinunlock_enable( sem_lock( nLock ), nFlg );
	}

	for ( i = 0; i < nFound; ++i )
	{
		printk( "Watchdog: thread %d (%s) has waited %d s for the lock %s (%d), held by thread %d (%s), which %s %d\n",
			asFound[i].hWaiter, asFound[i].zWaiter, asFound[i].nSeconds, asFound[i].zSema, asFound[i].hSema,
			asFound[i].hHolder, asFound[i].zHolder,
			asFound[i].hHolderWaits >= 0 ? "waits for semaphore" : "is in state", asFound[i].hHolderWaits >= 0 ? asFound[i].hHolderWaits : asFound[i].nHolderState );
	}
}
#endif
