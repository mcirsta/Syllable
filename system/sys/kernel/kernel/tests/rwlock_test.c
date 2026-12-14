/*
 * For rwlock_test: a driver that tries the kernel's read-write locks
 * (kernel/sema.c) when it is started and writes what it found to the
 * kernel's log. The last line is "rwlock_test: passed" or
 * "rwlock_test: N checks failed".
 *
 * Each case has a thread wait for the lock while the driver's thread holds
 * it; the waits have a time limit, so a reader that is never woken fails
 * the test instead of stopping the boot.
 */

#include <posix/errno.h>
#include <kernel/types.h>
#include <kernel/device.h>
#include <kernel/kdebug.h>
#include <kernel/threads.h>
#include <kernel/semaphore.h>
#include <kernel/atomic.h>
#include <atheos/time.h>
#include <macros.h>

static int g_nFailed;

#define CHECK( bTrue ) \
	do { if ( !( bTrue ) ) { printk( "rwlock_test: line %d: not true: %s\n", __LINE__, #bTrue ); g_nFailed++; } } while ( 0 )

#define LIMIT	2000000LL	/* the waiting threads' time limit, us */

static sem_id g_hLock;
static atomic_t g_nReaderHas = ATOMIC_INIT( 0 );	/* 1: got it, -1: did not */
static atomic_t g_nReaderDone = ATOMIC_INIT( 0 );
static atomic_t g_nWriterHas = ATOMIC_INIT( 0 );
static atomic_t g_nWriterDone = ATOMIC_INIT( 0 );
static atomic_t g_nBadUnlock = ATOMIC_INIT( 0 );
static atomic_t g_nOrder = ATOMIC_INIT( 0 );		/* who got it first: 1 writer, 2 reader */

static int reader( void *pData )
{
	int nError = rwl_lock_read_ex( g_hLock, 0, LIMIT );

	if ( nError >= 0 )
	{
		atomic_add( &g_nOrder, atomic_read( &g_nOrder ) == 0 ? 2 : 0 );
		atomic_set( &g_nReaderHas, 1 );
		snooze( 20000 );
		/* fails when the lock call said yes without the lock */
		if ( RWL_UNLOCK_RO( g_hLock ) < 0 )
		{
			printk( "rwlock_test: the reader did not hold what it was given\n" );
			atomic_set( &g_nBadUnlock, 1 );
		}
	}
	else
	{
		printk( "rwlock_test: the reader did not get the lock: %d\n", nError );
		atomic_set( &g_nReaderHas, -1 );
	}
	atomic_set( &g_nReaderDone, 1 );
	return ( 0 );
}

static int writer( void *pData )
{
	int nError = rwl_lock_write_ex( g_hLock, 0, LIMIT );

	if ( nError >= 0 )
	{
		atomic_add( &g_nOrder, atomic_read( &g_nOrder ) == 0 ? 1 : 0 );
		atomic_set( &g_nWriterHas, 1 );
		snooze( 100000 );
		RWL_UNLOCK_RW( g_hLock );
	}
	else
	{
		printk( "rwlock_test: the writer did not get the lock: %d\n", nError );
		atomic_set( &g_nWriterHas, -1 );
	}
	atomic_set( &g_nWriterDone, 1 );
	return ( 0 );
}

static void start( const char *pzName, void *pfEntry )
{
	thread_id hThread = spawn_kernel_thread( pzName, pfEntry, 0, 0, NULL );

	CHECK( hThread >= 0 );
	if ( hThread >= 0 )
	{
		wakeup_thread( hThread, false );
	}
}

/* Waits up to nTime us for *pnFlag to be other than 0 */
static void wait_for( atomic_t *pnFlag, bigtime_t nTime )
{
	bigtime_t nEnd = get_system_time() + nTime;

	while ( atomic_read( pnFlag ) == 0 && get_system_time() < nEnd )
	{
		snooze( 5000 );
	}
}

static void reset( void )
{
	atomic_set( &g_nReaderHas, 0 );
	atomic_set( &g_nReaderDone, 0 );
	atomic_set( &g_nWriterHas, 0 );
	atomic_set( &g_nWriterDone, 0 );
	atomic_set( &g_nOrder, 0 );
}

/* A reader that waits for a writer gets the lock when the writer keeps only
   a read lock (as set_interface_params() does): it waited until every reader
   had let go, the writer included. */
static void test_downgrade( void )
{
	reset();
	printk( "rwlock_test: a writer that keeps a read lock\n" );
	CHECK( RWL_LOCK_RO( g_hLock ) >= 0 );
	CHECK( RWL_UPGRADE( g_hLock ) >= 0 );
	start( "rwlock_test reader", reader );
	snooze( 50000 );
	CHECK( atomic_read( &g_nReaderHas ) == 0 );	/* it waits for the writer */
	RWL_DOWNGRADE( g_hLock );
	wait_for( &g_nReaderHas, 500000 );	/* well within its time limit */
	CHECK( atomic_read( &g_nReaderHas ) == 1 );	/* while this one still reads */
	RWL_UNLOCK_RO( g_hLock );
	wait_for( &g_nReaderDone, LIMIT + 500000 );
}

/* A reader that waited and was woken gets the lock: it took its own wait
   node for a writer ahead of it and slept again. */
static void test_woken_reader( void )
{
	reset();
	printk( "rwlock_test: a woken reader\n" );
	CHECK( RWL_LOCK_RW( g_hLock ) >= 0 );
	start( "rwlock_test reader", reader );
	snooze( 50000 );
	CHECK( atomic_read( &g_nReaderHas ) == 0 );
	RWL_UNLOCK_RW( g_hLock );
	wait_for( &g_nReaderDone, LIMIT + 500000 );
	CHECK( atomic_read( &g_nReaderHas ) == 1 );
}

/* A reader still waits behind a writer that waits, while others read */
static void test_writer_first( void )
{
	reset();
	printk( "rwlock_test: a waiting writer first\n" );
	CHECK( RWL_LOCK_RO( g_hLock ) >= 0 );
	start( "rwlock_test writer", writer );
	snooze( 50000 );
	start( "rwlock_test reader", reader );
	snooze( 50000 );
	CHECK( atomic_read( &g_nWriterHas ) == 0 );
	CHECK( atomic_read( &g_nReaderHas ) == 0 );	/* behind the writer */
	RWL_UNLOCK_RO( g_hLock );
	wait_for( &g_nWriterDone, LIMIT + 500000 );
	wait_for( &g_nReaderDone, LIMIT + 500000 );
	CHECK( atomic_read( &g_nWriterHas ) == 1 );
	CHECK( atomic_read( &g_nReaderHas ) == 1 );
	CHECK( atomic_read( &g_nOrder ) == 1 );
}

status_t device_init( int nDeviceID )
{
	g_hLock = CREATE_RWLOCK( "rwlock_test" );
	CHECK( g_hLock >= 0 );
	if ( g_hLock >= 0 )
	{
		test_downgrade();
		test_woken_reader();
		test_writer_first();
		delete_semaphore( g_hLock );
	}
	CHECK( atomic_read( &g_nBadUnlock ) == 0 );
	if ( g_nFailed == 0 )
	{
		printk( "rwlock_test: passed\n" );
	}
	else
	{
		printk( "rwlock_test: %d checks failed\n", g_nFailed );
	}
	return ( 0 );
}

status_t device_uninit( int nDeviceID )
{
	return ( 0 );
}
