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
 * A lock is a kernel semaphore that was created with a count of 1. Locks
 * with the same name are one class; the order of two locks of one class is
 * not checked. Read-write locks are not checked.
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
#define LO_EDGES	1024	/* orders seen: "B was wanted with A held" */
#define LO_TRACE	8	/* return addresses kept for each */

typedef struct
{
	uint8 le_nHeld;
	uint8 le_nWanted;
	uint32 le_anTrace[LO_TRACE];
} LockEdge_s;

static char g_azClasses[LO_CLASSES][OS_NAME_LENGTH];
static int g_nClasses = 1;	/* class 0: not checked */
static LockEdge_s g_asEdges[LO_EDGES];
static int g_nEdges = 0;
static uint16 g_anEdge[LO_CLASSES][LO_CLASSES];	/* [held][wanted]: index + 1 into g_asEdges */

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

/* Is there a way from nFrom to nTo through the orders seen? The way is
 * left in pnPath as edge indices, last step first; returns its length. */
static int find_path( int nFrom, int nTo, int *pnPath, uint8 *pbSeen, int nDepth )
{
	int i;

	if ( nDepth >= LO_HELD )
	{
		return ( 0 );
	}
	pbSeen[nFrom] = 1;
	for ( i = 1; i < g_nClasses; ++i )
	{
		int nEdge = g_anEdge[nFrom][i];
		int nLen;

		if ( nEdge == 0 )
		{
			continue;
		}
		if ( i == nTo )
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
	return ( 0 );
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
		if ( ( ( uint32 )pStack ) < 1024 * 1024 || ( ( uint32 )pStack + 8 ) >= ( g_sSysBase.ex_nTotalPageCount * PAGE_SIZE ) )
		{
			break;
		}
		pnTrace[i] = pStack[1];
		pStack = ( uint32 * )pStack[0];
	}
}

/** The current thread wants a lock of class nClass and may wait for it. */
void lockorder_want( int nClass )
{
	Thread_s *psThread = CURRENT_THREAD;
	static LockEdge_s asReport[LO_HELD + 1];	/* guarded by g_bReporting */
	static bool g_bReporting = false;
	int nReport = 0;
	int nFlg;
	int i;

	if ( nClass == 0 || psThread == NULL || psThread->tr_bLockOrderBusy )
	{
		return;
	}
	for ( i = 0; i < psThread->tr_nHeldLocks && i < LO_HELD; ++i )
	{
		if ( psThread->tr_anHeldLocks[i] == nClass )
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
		uint8 abSeen[LO_CLASSES];
		int nLen;
		int j;

		if ( nHeld == nClass || g_anEdge[nHeld][nClass] != 0 || g_nEdges == LO_EDGES )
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

		printk( "Lock order: thread %s wants '%s' and holds '%s':\n", psThread->tr_zName, g_azClasses[asReport[0].le_nWanted], g_azClasses[asReport[0].le_nHeld] );
		for ( j = 0; j < LO_TRACE && asReport[0].le_anTrace[j] != 0; ++j )
		{
			print_symbol( j, asReport[0].le_anTrace[j] );
		}
		for ( i = 1; i < nReport; ++i )
		{
			printk( "Lock order: before, '%s' was wanted with '%s' held:\n", g_azClasses[asReport[i].le_nWanted], g_azClasses[asReport[i].le_nHeld] );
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

/** The current thread got a lock of class nClass. */
void lockorder_got( int nClass )
{
	Thread_s *psThread = CURRENT_THREAD;

	if ( nClass == 0 || psThread == NULL )
	{
		return;
	}
	if ( psThread->tr_nHeldLocks < LO_HELD )
	{
		psThread->tr_anHeldLocks[psThread->tr_nHeldLocks] = nClass;
	}
	psThread->tr_nHeldLocks++;
}

/** The current thread let go of a lock of class nClass. */
void lockorder_put( int nClass )
{
	Thread_s *psThread = CURRENT_THREAD;
	int i;

	if ( nClass == 0 || psThread == NULL || psThread->tr_nHeldLocks == 0 )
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
