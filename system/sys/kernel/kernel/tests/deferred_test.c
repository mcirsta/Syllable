/*
 * For deferred_test: a driver that tries <kernel/deferred.h> when it is
 * started and writes what it found to the kernel's log. The last line is
 * "deferred_test: passed" or "deferred_test: N checks failed".
 */

#include <posix/errno.h>
#include <kernel/types.h>
#include <kernel/device.h>
#include <kernel/kdebug.h>
#include <kernel/semaphore.h>
#include <kernel/timer.h>
#include <atheos/time.h>
#include <kernel/deferred.h>
#include <macros.h>

static int g_nFailed;

#define CHECK( bTrue ) \
	do { if ( !( bTrue ) ) { printk( "deferred_test: line %d: not true: %s\n", __LINE__, #bTrue ); g_nFailed++; } } while ( 0 )

/* All the functions are run by the one thread, so they need no lock for
   what they share. */
static DeferredWork_s *g_apsWork[3];
static int g_anOrder[8];
static int g_nRuns;
static sem_id g_hLock;

static void record( void *pData )
{
	/* a thread, not an interrupt handler: a semaphore can be waited for */
	LOCK( g_hLock );
	if ( g_nRuns < 8 )
	{
		g_anOrder[g_nRuns] = ( int )pData;
	}
	g_nRuns++;
	UNLOCK( g_hLock );
}

/* A timer's function is called from the timer interrupt. test_order() holds
   g_hLock meanwhile, so the thread, which may be on another processor, gets
   no further than record() for work 2, and the second call for work 0 finds
   it scheduled. */
static void tick( void *pData )
{
	schedule_deferred_work( g_apsWork[2] );
	schedule_deferred_work( g_apsWork[0] );
	schedule_deferred_work( g_apsWork[1] );
	schedule_deferred_work( g_apsWork[0] );
}

static void test_order( void )
{
	ktimer_t hTimer = create_timer();
	int i;

	for ( i = 0; i < 3; i++ )
	{
		g_apsWork[i] = create_deferred_work( record, ( void * )i );
		CHECK( g_apsWork[i] != NULL );
	}
	LOCK( g_hLock );
	start_timer( hTimer, tick, NULL, 10000, true );
	snooze( 100000 );
	CHECK( g_nRuns == 0 );
	UNLOCK( g_hLock );
	snooze( 100000 );
	CHECK( g_nRuns == 3 );
	CHECK( g_anOrder[0] == 2 && g_anOrder[1] == 0 && g_anOrder[2] == 1 );
	delete_timer( hTimer );

	/* and the thread goes on after it has slept */
	schedule_deferred_work( g_apsWork[1] );
	snooze( 100000 );
	CHECK( g_nRuns == 4 );
	CHECK( g_anOrder[3] == 1 );
	for ( i = 0; i < 3; i++ )
	{
		delete_deferred_work( g_apsWork[i] );
	}
}

static DeferredWork_s *g_psAgain;
static int g_nAgain;

/* Scheduled while its function runs, work runs once more. */
static void again( void *pData )
{
	if ( ++g_nAgain == 1 )
	{
		schedule_deferred_work( g_psAgain );
	}
}

static void test_again( void )
{
	g_psAgain = create_deferred_work( again, NULL );
	schedule_deferred_work( g_psAgain );
	snooze( 100000 );
	CHECK( g_nAgain == 2 );
	delete_deferred_work( g_psAgain );
}

static volatile bool g_bSlowStarted;
static volatile bool g_bSlowDone;

/* Longer than a function may take: the test needs one that is running. */
static void slow( void *pData )
{
	g_bSlowStarted = true;
	snooze( 300000 );
	g_bSlowDone = true;
}

static void test_delete( void )
{
	DeferredWork_s *psSlow = create_deferred_work( slow, NULL );
	DeferredWork_s *psNever = create_deferred_work( record, ( void * )7 );
	int nRuns = g_nRuns;
	int i;

	schedule_deferred_work( psSlow );
	for ( i = 0; i < 100 && !g_bSlowStarted; i++ )
	{
		snooze( 10000 );
	}
	CHECK( g_bSlowStarted && !g_bSlowDone );

	/* scheduled work that is deleted is not run */
	schedule_deferred_work( psNever );
	delete_deferred_work( psNever );

	/* deleting work whose function runs waits for the function */
	delete_deferred_work( psSlow );
	CHECK( g_bSlowDone );
	snooze( 100000 );
	CHECK( g_nRuns == nRuns );
}

status_t device_init( int nDeviceID )
{
	g_hLock = create_semaphore( "deferred_test", 1, 0 );
	test_order();
	test_again();
	test_delete();
	delete_semaphore( g_hLock );
	if ( g_nFailed == 0 )
	{
		printk( "deferred_test: passed\n" );
	}
	else
	{
		printk( "deferred_test: %d checks failed\n", g_nFailed );
	}
	return ( 0 );
}

status_t device_uninit( int nDeviceID )
{
	return ( 0 );
}
