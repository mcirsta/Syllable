/*
 *  The Syllable kernel
 *  Lock order checker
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

/* Two threads that take the same two locks in opposite orders wait for each
 * other for ever, but only when they meet in the middle, which may take
 * thousands of runs. This checker needs no such meeting: it remembers every
 * order in which locks were taken, by any thread at any time, and reports
 * the first time a lock is wanted in an order that closes a circle.
 *
 * A lock is a kernel semaphore that was created with a count of 1, or a
 * kernel read-write lock. Locks with the same name are one class; the order
 * of two locks of one class is not checked.
 *
 * A read-write lock is two things to hold or to want: for reading and for
 * writing. A reader makes nobody wait but a writer, and a reader waits only
 * for a writer, one that holds the lock or one that waits for it. So two
 * readers of a lock are no step in a circle, unless some thread was seen to
 * wait for writing to a lock of that class. The network code holds read
 * locks for as long as it uses an interface or a route, and writes only
 * when it can at once: those are no reports.
 *
 * Built only with -DSYLLABLE_LOCK_ORDER=ON. A report is two call paths in
 * the kernel log, after a line that starts with "Lock order:". It says that
 * the two orders exist, not that they can meet: each report needs reading.
 */

#include <kernel/types.h>
#include <kernel/kdebug.h>
#include <kernel/spinlock.h>
#include <kernel/stdlib.h>
#include <kernel/schedule.h>
#include <macros.h>

#include <inc/scheduler.h>
#include <inc/sysbase.h>
#include <inc/smp.h>
#include <inc/lockorder.h>

#define LO_CLASSES	160	/* names of locks */
#define LO_EDGES	2048	/* orders seen: "B was wanted with A held" */
#define LO_TRACE	8	/* return addresses kept for each */

/* A lock held or wanted: twice the class, and 1 for reading. */
#define LO_NODE( nLock )	( ( ( nLock ) & 0xff ) * 2 + ( ( ( nLock ) & LO_READ ) ? 1 : 0 ) )
#define LO_NODES		( LO_CLASSES * 2 )

typedef struct
{
	uint16 le_nHeld;
	uint16 le_nWanted;
	uint32 le_anTrace[LO_TRACE];
} LockEdge_s;

static char g_azClasses[LO_CLASSES][OS_NAME_LENGTH];
static int g_nClasses = 1;	/* class 0: not checked */
static LockEdge_s g_asEdges[LO_EDGES];
static int g_nEdges = 0;
static uint16 g_anEdge[LO_NODES][LO_NODES];	/* [held][wanted]: index + 1 into g_asEdges */
static uint8 g_abWriteWaits[LO_CLASSES];	/* a thread may wait for writing to a lock of the class */

SPIN_LOCK( g_sLockOrderLock, "lock_order_slock" );

void print_symbol( int nIndex, uint32 nAddress );

/** The class of a lock by its name; 0 when the table is full. */
int lockorder_class( const char *pzName )
{
	char zName[OS_NAME_LENGTH];
	int nFlg;
	int i;

	strncpy( zName, pzName, OS_NAME_LENGTH );
	zName[OS_NAME_LENGTH - 1] = '\0';

	nFlg = spinlock_disable( &g_sLockOrderLock );
	for ( i = 1; i < g_nClasses; ++i )
	{
		if ( strcmp( g_azClasses[i], zName ) == 0 )
		{
			break;
		}
	}
	if ( i == g_nClasses )
	{
		if ( g_nClasses < LO_CLASSES )
		{
			strcpy( g_azClasses[g_nClasses++], zName );
		}
		else
		{
			i = 0;
		}
	}
	spinunlock_enable( &g_sLockOrderLock, nFlg );
	return ( i );
}

/* Does a thread that wants nWanted wait for one that holds nHeld, a lock of
 * the same class? */
static bool lock_waits( int nWanted, int nHeld )
{
	return ( ( nWanted & 1 ) == 0 || ( nHeld & 1 ) == 0 || g_abWriteWaits[nWanted / 2] );
}

/* Does a thread that wants nFrom wait, through the orders seen, for one
 * that wants a lock for which the holder of nTo makes it wait? The way is
 * left in pnPath as edge indices, last step first; returns its length. */
static int find_path( int nFrom, int nTo, int *pnPath, uint8 *pbSeen, int nDepth )
{
	int nMode;
	int i;

	if ( nDepth >= LO_HELD )
	{
		return ( 0 );
	}
	pbSeen[nFrom] = 1;
	for ( nMode = 0; nMode < 2; ++nMode )
	{
		int nHeld = ( nFrom & ~1 ) + nMode;

		if ( lock_waits( nFrom, nHeld ) == false )
		{
			continue;
		}
		for ( i = 2; i < g_nClasses * 2; ++i )
		{
			int nEdge = g_anEdge[nHeld][i];
			int nLen;

			if ( nEdge == 0 )
			{
				continue;
			}
			if ( i / 2 == nTo / 2 && lock_waits( i, nTo ) )
			{
				pnPath[0] = nEdge - 1;
				return ( 1 );
			}
			if ( pbSeen[i] )
			{
				continue;
			}
			nLen = find_path( i, nTo, pnPath, pbSeen, nDepth + 1 );
			if ( nLen > 0 )
			{
				pnPath[nLen] = nEdge - 1;
				return ( nLen + 1 );
			}
		}
	}
	return ( 0 );
}

/* For the report. */
static const char *lock_mode( int nNode )
{
	return ( ( nNode & 1 ) ? " (read)" : "" );
}

/* The return addresses on the stack of the caller, as trace_stack() finds them. */
static void save_trace( uint32 *pnTrace )
{
	uint32 *pStack = __builtin_frame_address( 0 );
	int i;

	for ( i = 0; i < LO_TRACE; ++i )
	{
		pnTrace[i] = 0;
	}
	for ( i = 0; i < LO_TRACE; ++i )
	{
		/* A driver built without frame pointers leaves anything here. */
		if ( ( ( uint32 )pStack ) < 1024 * 1024 || ( ( uint32 )pStack ) >= ( g_sSysBase.ex_nTotalPageCount * PAGE_SIZE ) - 8 || ( ( ( uint32 )pStack ) & 3 ) != 0 )
		{
			break;
		}
		pnTrace[i] = pStack[1];
		pStack = ( uint32 * )pStack[0];
	}
}

static void want_lock( int nLock, bool bUpgrade )
{
	int nClass = LO_NODE( nLock );
	Thread_s *psThread = CURRENT_THREAD;
	static LockEdge_s asReport[LO_HELD + 1];	/* guarded by g_bReporting */
	static bool g_bReporting = false;
	int nReport = 0;
	int nFlg;
	int i;

	if ( nClass < 2 || psThread == NULL || psThread->tr_bLockOrderBusy )
	{
		return;
	}
	if ( ( nClass & 1 ) == 0 )
	{
		g_abWriteWaits[nClass / 2] = 1;
	}
	for ( i = 0; bUpgrade == false && i < psThread->tr_nHeldLocks && i < LO_HELD; ++i )
	{
		if ( psThread->tr_anHeldLocks[i] / 2 == nClass / 2 )
		{
			/* Taken again, or another lock of the same class: no new order. */
			return;
		}
	}
	psThread->tr_bLockOrderBusy = true;	/* what is called below takes locks too */

	nFlg = spinlock_disable( &g_sLockOrderLock );
	for ( i = 0; i < psThread->tr_nHeldLocks && nReport == 0; ++i )
	{
		int nHeld = psThread->tr_anHeldLocks[i];
		LockEdge_s *psEdge;
		int anPath[LO_HELD + 1];
		uint8 abSeen[LO_NODES];
		int nLen;
		int j;

		if ( nHeld / 2 == nClass / 2 || g_anEdge[nHeld][nClass] != 0 || g_nEdges == LO_EDGES )
		{
			continue;
		}
		psEdge = &g_asEdges[g_nEdges++];
		psEdge->le_nHeld = nHeld;
		psEdge->le_nWanted = nClass;
		save_trace( psEdge->le_anTrace );

		/* Was the held lock ever wanted, directly or through others, by a
		 * thread that held the wanted one? */
		memset( abSeen, 0, sizeof( abSeen ) );
		nLen = find_path( nClass, nHeld, anPath, abSeen, 0 );
		g_anEdge[nHeld][nClass] = g_nEdges;
		if ( nLen > 0 && g_bReporting == false )
		{
			g_bReporting = true;
			asReport[nReport++] = *psEdge;
			for ( j = nLen - 1; j >= 0; --j )
			{
				asReport[nReport++] = g_asEdges[anPath[j]];
			}
		}
	}
	spinunlock_enable( &g_sLockOrderLock, nFlg );

	if ( nReport > 0 )
	{
		int j;

		printk( "Lock order: thread %s wants '%s'%s and holds '%s'%s:\n", psThread->tr_zName, g_azClasses[asReport[0].le_nWanted / 2], lock_mode( asReport[0].le_nWanted ), g_azClasses[asReport[0].le_nHeld / 2], lock_mode( asReport[0].le_nHeld ) );
		for ( j = 0; j < LO_TRACE && asReport[0].le_anTrace[j] != 0; ++j )
		{
			print_symbol( j, asReport[0].le_anTrace[j] );
		}
		for ( i = 1; i < nReport; ++i )
		{
			printk( "Lock order: before, '%s'%s was wanted with '%s'%s held:\n", g_azClasses[asReport[i].le_nWanted / 2], lock_mode( asReport[i].le_nWanted ), g_azClasses[asReport[i].le_nHeld / 2], lock_mode( asReport[i].le_nHeld ) );
			for ( j = 0; j < LO_TRACE && asReport[i].le_anTrace[j] != 0; ++j )
			{
				print_symbol( j, asReport[i].le_anTrace[j] );
			}
		}
		printk( "Lock order: end of report\n" );
		g_bReporting = false;
	}
	psThread->tr_bLockOrderBusy = false;
}

/** The current thread wants the lock nLock and may wait for it. */
void lockorder_want( int nLock )
{
	want_lock( nLock, false );
}

/** The current thread reads the read-write lock nLock and may wait to write
 * to it. It then waits for the other readers with every other lock
 * it holds, also those it took after this one.
 */
void lockorder_upgrade( int nLock )
{
	want_lock( nLock, true );
}

/** The current thread got the lock nLock. */
void lockorder_got( int nLock )
{
	Thread_s *psThread = CURRENT_THREAD;
	int nClass = LO_NODE( nLock );

	if ( nClass < 2 || psThread == NULL )
	{
		return;
	}
	if ( psThread->tr_nHeldLocks < LO_HELD )
	{
		psThread->tr_anHeldLocks[psThread->tr_nHeldLocks] = nClass;
	}
	psThread->tr_nHeldLocks++;
}

/** The current thread let go of the lock nLock. */
void lockorder_put( int nLock )
{
	Thread_s *psThread = CURRENT_THREAD;
	int nClass = LO_NODE( nLock );
	int i;

	if ( nClass < 2 || psThread == NULL || psThread->tr_nHeldLocks == 0 )
	{
		return;
	}
	if ( psThread->tr_nHeldLocks > LO_HELD )
	{
		/* more were held than are remembered */
		psThread->tr_nHeldLocks--;
		return;
	}
	for ( i = psThread->tr_nHeldLocks - 1; i >= 0; --i )
	{
		if ( psThread->tr_anHeldLocks[i] == nClass )
		{
			for ( ; i < psThread->tr_nHeldLocks - 1; ++i )
			{
				psThread->tr_anHeldLocks[i] = psThread->tr_anHeldLocks[i + 1];
			}
			psThread->tr_nHeldLocks--;
			return;
		}
	}
	/* Not held by this thread: the lock was taken by another one. */
}
