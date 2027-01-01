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

#ifndef	__F_SEMAPHORES_H__
#define	__F_SEMAPHORES_H__

#include <kernel/types.h>

#include <inc/typedefs.h>

#ifdef __cplusplus
extern "C"
{
#if 0
}				/*make emacs indention work */
#endif
#endif

typedef struct _Semaphore Semaphore_s;
struct _Semaphore
{
	char ss_zName[OS_NAME_LENGTH];
	/* The state: changed in one step by who takes or releases the semaphore
	 * while nobody waits for it, see sem_change() in sema.c */
	union
	{
		int32 ss_nState;	/* The first two fields below */
		struct
		{
			uint32 ss_bSlow : 1;	/* Only who has the semaphore's spinlock changes the state */
			int32 ss_lNestCount : 31;
			thread_id ss_hHolder;	/* Last thread holding the semaphore */
		};
	} __attribute__(( aligned( 8 ) ));
	sem_id ss_hSemaID;	/* 0: deleted, or not made yet */
	uint32 ss_nFlags;
	WaitQueue_s *ss_psWaitQueue;
	sem_id ss_hTableID;	/* The id this memory stays with, also when deleted */
	Semaphore_s *ss_psNextFree;	/* Of the deleted ones */
#ifdef __LOCK_ORDER_CHECK__
	int ss_nLockClass;	/* For lockorder.c, 0: not checked */
#endif
#ifdef SYLLABLE_DEBUG_CHECKS
	bool ss_bIsLock;	/* A kernel lock, for the watchdog (debugcheck.c) */
#endif
//  int32               ss_anLockers[16];
//  int         ss_nLockBufPos;
};

typedef struct _RWHolder RWHolder_s;
struct _RWHolder
{
	RWHolder_s *rwh_psNext;
	thread_id rwh_hThreadId;
	int32 rwh_nReadCount;
	int32 rwh_nWriteCount;
};

typedef struct _RWWaiter RWWaiter_s;
struct _RWWaiter
{
	RWWaiter_s *rww_psNext;
	WaitQueue_s *rww_psWaitQueue;
	int32 rww_nReading;
};

typedef struct _RWLock RWLock_s;
struct _RWLock
{
	Semaphore_s rw_sSemaphore;
	RWHolder_s *rw_psHolders;
	RWWaiter_s *rw_psWaiters;
};

status_t lock_select_semaphore( sem_id hSema, bigtime_t nDeadline );
void init_semaphores( void );
void release_thread_semaphores( thread_id hThread );

Semaphore_s *get_semaphore_by_handle( sem_id hSema );

#ifdef __cplusplus
}
#endif


#endif /* __F_SEMAPHORES_H__ */
