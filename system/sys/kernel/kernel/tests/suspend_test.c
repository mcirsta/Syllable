/*
 * For suspend_test: a driver that tries unlock_and_suspend_ex() and
 * spinunlock_and_suspend() when it is started and writes what it found to the kernel's log. The last line is
 * "suspend_test: passed" or "suspend_test: N checks failed".
 */

#include <posix/errno.h>
#include <kernel/signal.h>
#include <atheos/time.h>
#include <kernel/types.h>
#include <kernel/device.h>
#include <kernel/kdebug.h>
#include <kernel/semaphore.h>
#include <kernel/spinlock.h>
#include <kernel/threads.h>
#include <kernel/timer.h>
#include <macros.h>

static int g_nFailed;

#define CHECK( bTrue ) \
	do { if ( !( bTrue ) ) { printk( "suspend_test: line %d: not true: %s\n", __LINE__, #bTrue ); g_nFailed++; } } while ( 0 )

static sem_id g_hQueue;
static sem_id g_hMutex;

static void wake( void *pData )
{
	wakeup_sem( g_hQueue, false );
}

static void test_time( void )
{
	ktimer_t hTimer = create_timer();
	bigtime_t nStart;
	bigtime_t nTime;

	/* nobody wakes us: the time runs out, and the mutex was released */
	LOCK( g_hMutex );
	nStart = get_system_time();
	CHECK( unlock_and_suspend_ex( g_hQueue, g_hMutex, 0, 200000 ) == -ETIME );
	nTime = get_system_time() - nStart;
	CHECK( nTime >= 190000 && nTime < 1000000 );
	CHECK( is_semaphore_locked( g_hMutex ) == false );

	/* woken long before the time runs out */
	LOCK( g_hMutex );
	nStart = get_system_time();
	start_timer( hTimer, wake, NULL, 50000, true );
	CHECK( unlock_and_suspend_ex( g_hQueue, g_hMutex, 0, 5000000 ) == 0 );
	nTime = get_system_time() - nStart;
	CHECK( nTime >= 40000 && nTime < 2000000 );
	CHECK( is_semaphore_locked( g_hMutex ) == false );

	/* a wake-up that finds nobody does not end the next wait */
	wakeup_sem( g_hQueue, true );
	LOCK( g_hMutex );
	CHECK( unlock_and_suspend_ex( g_hQueue, g_hMutex, 0, 100000 ) == -ETIME );

	/* no time at all: the mutex is released all the same */
	LOCK( g_hMutex );
	CHECK( unlock_and_suspend_ex( g_hQueue, g_hMutex, 0, 0 ) == -ETIME );
	CHECK( is_semaphore_locked( g_hMutex ) == false );

	/* without a limit, as before */
	LOCK( g_hMutex );
	start_timer( hTimer, wake, NULL, 50000, true );
	CHECK( unlock_and_suspend_ex( g_hQueue, g_hMutex, 0, INFINITE_TIMEOUT ) == 0 );
	LOCK( g_hMutex );
	start_timer( hTimer, wake, NULL, 50000, true );
	CHECK( unlock_and_suspend( g_hQueue, g_hMutex ) == 0 );
	CHECK( is_semaphore_locked( g_hMutex ) == false );

	CHECK( unlock_and_suspend_ex( -1, g_hMutex, 0, 1000 ) == -EINVAL );
	delete_timer( hTimer );
}

/*
 * Signals. A thread of its own gets the signal: it never leaves the kernel,
 * so the signal stays pending. g_nStep says which wait the thread is about
 * to start; the starter acts a while after it sees the step.
 */
static volatile int g_nStep;
static status_t g_anResult[5];
static bigtime_t g_anTime[5];
static bool g_bSpin;			/* spinunlock_and_suspend_ex() instead */
static SpinLock_s g_sSpinLock = INIT_SPIN_LOCK( "suspend_test_signal_lock" );

static void waiter_wait( int nStep, uint32 nFlags, bigtime_t nTimeOut )
{
	bigtime_t nStart;

	if ( g_bSpin )
	{
		uint32 nFlg = spinlock_disable( &g_sSpinLock );

		nStart = get_system_time();
		g_nStep = nStep;
		g_anResult[nStep] = spinunlock_and_suspend_ex( g_hQueue, &g_sSpinLock, nFlg, nFlags, nTimeOut );
	}
	else
	{
		LOCK( g_hMutex );
		nStart = get_system_time();
		g_nStep = nStep;
		g_anResult[nStep] = unlock_and_suspend_ex( g_hQueue, g_hMutex, nFlags, nTimeOut );
	}
	g_anTime[nStep] = get_system_time() - nStart;
}

static int waiter( void *pData )
{
	waiter_wait( 1, SEM_NOSIG, 600000 );	/* a signal arrives: goes on to the time */
	waiter_wait( 2, SEM_NOSIG, 10000000 );	/* a signal is pending: woken up */
	waiter_wait( 3, 0, 10000000 );		/* the same without the flag */
	waiter_wait( 4, SEM_NOSIG, INFINITE_TIMEOUT );
	g_nStep = 5;
	return ( 0 );
}

static void await_step( int nStep )
{
	int i;

	for ( i = 0; i < 2000 && g_nStep != nStep; i++ )
	{
		snooze( 10000 );
	}
	CHECK( g_nStep == nStep );
	snooze( 150000 );
}

static void test_signals( bool bSpin )
{
	thread_id hWaiter;

	g_bSpin = bSpin;
	g_nStep = 0;
	hWaiter = spawn_kernel_thread( "suspend_test", waiter, 0, 0, NULL );
	CHECK( hWaiter >= 0 );
	if ( hWaiter < 0 )
	{
		return;
	}
	wakeup_thread( hWaiter, false );

	await_step( 1 );
	CHECK( sys_kill( hWaiter, SIGUSR1 ) == 0 );
	await_step( 2 );
	CHECK( g_anResult[1] == -ETIME );
	CHECK( g_anTime[1] >= 590000 );
	wakeup_sem( g_hQueue, false );
	await_step( 3 );
	CHECK( g_anResult[2] == 0 );
	CHECK( g_anTime[2] < 5000000 );
	wakeup_sem( g_hQueue, false );
	await_step( 4 );
	CHECK( g_anResult[3] == -EINTR );
	/* a second signal does not end a wait without a time either */
	CHECK( sys_kill( hWaiter, SIGUSR2 ) == 0 );
	snooze( 300000 );
	CHECK( g_nStep == 4 );
	wakeup_sem( g_hQueue, false );
	await_step( 5 );
	CHECK( g_anResult[4] == 0 );
}

/* spinunlock_and_suspend(), the same wait for a spinlock: nobody wakes us,
   and the time runs out */
static void test_spin_time( void )
{
	SpinLock_s sLock = INIT_SPIN_LOCK( "suspend_test_lock" );
	bigtime_t nStart;
	bigtime_t nTime;
	uint32 nFlg;

	nFlg = spinlock_disable( &sLock );
	nStart = get_system_time();
	CHECK( spinunlock_and_suspend( g_hQueue, &sLock, nFlg, 200000 ) == -ETIME );
	nTime = get_system_time() - nStart;
	CHECK( nTime >= 190000 && nTime < 1000000 );
}

status_t device_init( int nDeviceID )
{
	g_hQueue = create_semaphore( "suspend_test_queue", 0, 0 );
	g_hMutex = create_semaphore( "suspend_test_mutex", 1, 0 );
	test_time();
	test_spin_time();
	test_signals( false );
	test_signals( true );
	delete_semaphore( g_hQueue );
	delete_semaphore( g_hMutex );
	if ( g_nFailed == 0 )
	{
		printk( "suspend_test: passed\n" );
	}
	else
	{
		printk( "suspend_test: %d checks failed\n", g_nFailed );
	}
	return ( 0 );
}

status_t device_uninit( int nDeviceID )
{
	return ( 0 );
}
