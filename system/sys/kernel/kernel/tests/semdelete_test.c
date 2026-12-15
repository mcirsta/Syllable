/*
 * For semdelete_test: a driver that deletes semaphores and a read-write lock
 * that threads wait for (kernel/sema.c do_delete_semaphore()) when it is
 * started, and writes what it found to the kernel's log. The last line is
 * "semdelete_test: passed" or "semdelete_test: N checks failed".
 *
 * Every thread that waits must come back with an error. In the last case
 * the wait of a thread runs out at about the time the semaphore is deleted,
 * on another processor when there is one: such a thread finds the semaphore
 * gone and leaves, with its wait node still in the queue that
 * do_delete_semaphore() goes through to wake the waiting threads.
 */

#include <posix/errno.h>
#include <kernel/types.h>
#include <kernel/device.h>
#include <kernel/kdebug.h>
#include <kernel/threads.h>
#include <kernel/semaphore.h>
#include <kernel/atomic.h>
#include <kernel/malloc.h>
#include <atheos/time.h>
#include <macros.h>

static int g_nFailed;

#define CHECK( bTrue ) \
	do { if ( !( bTrue ) ) { printk( "semdelete_test: line %d: not true: %s\n", __LINE__, #bTrue ); g_nFailed++; } } while ( 0 )

#define LIMIT	5000000LL	/* of a wait that the deletion is to end, us */
#define ROUNDS	100
#define SHORT	2000		/* the wait that runs out, us */

#define WORKERS	4
#define OWN	1000		/* semaphores that each worker has at once */

static sem_id g_hSema;
static volatile int g_nShared;		/* g_hSema guards it */
static atomic_t g_nStarted = ATOMIC_INIT( 0 );
static atomic_t g_nBack = ATOMIC_INIT( 0 );
static atomic_t g_nErrors = ATOMIC_INIT( 0 );
static atomic_t g_nGone = ATOMIC_INIT( 0 );	/* waits that the deletion ended */

static void back( int nError )
{
	if ( nError < 0 )
	{
		atomic_inc( &g_nErrors );
	}
	if ( nError == -EINVAL )
	{
		atomic_inc( &g_nGone );
	}
	atomic_inc( &g_nBack );
}

/* pData: the time limit of the wait in us */
static int waiter( void *pData )
{
	atomic_inc( &g_nStarted );
	back( lock_semaphore( g_hSema, 0, ( bigtime_t )( int )pData ) );
	return ( 0 );
}

static int reader( void *pData )
{
	atomic_inc( &g_nStarted );
	back( rwl_lock_read_ex( g_hSema, 0, LIMIT ) );
	return ( 0 );
}

static int writer( void *pData )
{
	atomic_inc( &g_nStarted );
	back( rwl_lock_write_ex( g_hSema, 0, LIMIT ) );
	return ( 0 );
}

static void start( const char *pzName, void *pfEntry, int nData )
{
	thread_id hThread = spawn_kernel_thread( pzName, pfEntry, 0, 0, ( void * )nData );

	CHECK( hThread >= 0 );
	if ( hThread >= 0 )
	{
		wakeup_thread( hThread, false );
	}
}

/* Waits up to nTime us for *pnCount to get to nCount */
static void wait_for( atomic_t *pnCount, int nCount, bigtime_t nTime )
{
	bigtime_t nEnd = get_system_time() + nTime;

	while ( atomic_read( pnCount ) < nCount && get_system_time() < nEnd )
	{
		snooze( 1000 );
	}
}

static void reset( void )
{
	atomic_set( &g_nStarted, 0 );
	atomic_set( &g_nBack, 0 );
	atomic_set( &g_nErrors, 0 );
}

/* Four threads wait for a semaphore that is deleted */
static void test_semaphore( void )
{
	int i;

	reset();
	printk( "semdelete_test: a semaphore with four waiting threads\n" );
	g_hSema = create_semaphore( "semdelete_test", 0, 0 );
	CHECK( g_hSema >= 0 );
	for ( i = 0; i < 4; i++ )
	{
		start( "semdelete_test waiter", waiter, LIMIT );
	}
	wait_for( &g_nStarted, 4, 1000000 );
	snooze( 50000 );
	CHECK( atomic_read( &g_nBack ) == 0 );	/* they wait */
	CHECK( delete_semaphore( g_hSema ) == 0 );
	wait_for( &g_nBack, 4, 1000000 );	/* long before their time limit */
	CHECK( atomic_read( &g_nBack ) == 4 );
	CHECK( atomic_read( &g_nErrors ) == 4 );
}

/* A reader and a writer wait for a read-write lock that its writer deletes,
   as the network code does with the lock of an interface */
static void test_rwlock( void )
{
	reset();
	printk( "semdelete_test: a read-write lock with two waiting threads\n" );
	g_hSema = CREATE_RWLOCK( "semdelete_test" );
	CHECK( g_hSema >= 0 );
	CHECK( RWL_LOCK_RW( g_hSema ) >= 0 );
	start( "semdelete_test reader", reader, 0 );
	start( "semdelete_test writer", writer, 0 );
	wait_for( &g_nStarted, 2, 1000000 );
	snooze( 50000 );
	CHECK( atomic_read( &g_nBack ) == 0 );
	CHECK( delete_semaphore( g_hSema ) == 0 );
	wait_for( &g_nBack, 2, 1000000 );
	CHECK( atomic_read( &g_nBack ) == 2 );
	CHECK( atomic_read( &g_nErrors ) == 2 );
}

/* Makes OWN semaphores, uses each, and one that it has longer, and deletes
   them. Between them all workers count under one semaphore. */
static int worker( void *pData )
{
	sem_id *pahSema = kmalloc( OWN * sizeof( sem_id ), MEMF_KERNEL | MEMF_CLEAR );
	int nErrors = 0;
	int nRound, i;

	for ( nRound = 0; nRound < 3; nRound++ )
	{
		for ( i = 0; i < OWN; i++ )
		{
			sem_id hOld = pahSema[i / 2];

			pahSema[i] = create_semaphore( "semdelete_test", 1, 0 );
			/* nobody else has them, so they can be had at once */
			if ( lock_semaphore( pahSema[i], 0, 0 ) < 0 || unlock_semaphore( pahSema[i] ) < 0 )
			{
				nErrors++;
			}
			if ( i > 1 && ( lock_semaphore( hOld, 0, 0 ) < 0 || unlock_semaphore( hOld ) < 0 ) )
			{
				nErrors++;
			}
			if ( lock_semaphore( g_hSema, 0, LIMIT ) < 0 )
			{
				nErrors++;
				continue;
			}
			g_nShared++;
			unlock_semaphore( g_hSema );
		}
		for ( i = 0; i < OWN; i++ )
		{
			if ( delete_semaphore( pahSema[i] ) < 0 )
			{
				nErrors++;
			}
		}
	}
	kfree( pahSema );
	atomic_add( &g_nErrors, nErrors );
	atomic_inc( &g_nBack );
	return ( 0 );
}

/* Threads that make, use and delete semaphores at once, so many that the
   table of them grows while it is used */
static void test_many( void )
{
	int i;

	reset();
	printk( "semdelete_test: %d threads with %d semaphores each\n", WORKERS, OWN );
	g_hSema = create_semaphore( "semdelete_test", 1, 0 );
	for ( i = 0; i < WORKERS; i++ )
	{
		start( "semdelete_test worker", worker, 0 );
	}
	wait_for( &g_nBack, WORKERS, 60000000 );
	CHECK( atomic_read( &g_nBack ) == WORKERS );
	CHECK( atomic_read( &g_nErrors ) == 0 );
	CHECK( g_nShared == WORKERS * OWN * 3 );
	delete_semaphore( g_hSema );
}

/* The wait of a thread runs out when the semaphore is deleted */
static void test_time( void )
{
	int nBack = 0;
	int nErrors = 0;
	int i;

	printk( "semdelete_test: a wait that runs out at the deletion, %d times\n", ROUNDS );
	atomic_set( &g_nGone, 0 );
	for ( i = 0; i < ROUNDS; i++ )
	{
		reset();
		g_hSema = create_semaphore( "semdelete_test", 0, 0 );
		start( "semdelete_test waiter", waiter, SHORT );
		wait_for( &g_nStarted, 1, 1000000 );
		/* it started up to a tick ago */
		snooze( SHORT - 1000 );
		delete_semaphore( g_hSema );
		wait_for( &g_nBack, 1, 1000000 );
		nBack += atomic_read( &g_nBack );
		nErrors += atomic_read( &g_nErrors );
	}
	CHECK( nBack == ROUNDS );
	CHECK( nErrors == ROUNDS );	/* the time ran out, or the semaphore was gone */
	printk( "semdelete_test: %d of them found the semaphore gone\n", atomic_read( &g_nGone ) );
}

status_t device_init( int nDeviceID )
{
	test_semaphore();
	test_rwlock();
	test_time();
	test_many();
	if ( g_nFailed == 0 )
	{
		printk( "semdelete_test: passed\n" );
	}
	else
	{
		printk( "semdelete_test: %d checks failed\n", g_nFailed );
	}
	return ( 0 );
}

status_t device_uninit( int nDeviceID )
{
	return ( 0 );
}
