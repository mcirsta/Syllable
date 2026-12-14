/*
 * For debug_checks_test, in the Debug build only: the checks of
 * kernel/debugcheck.c report what they are for. The kernel runs on two
 * processors with debug_lockup=2 and debug_hung_wait=3. The driver
 *  - locks a semaphore with interrupts off, in a thread of its own, and in
 *    the handler of the clock's interrupt: the sleep checks must report
 *    both;
 *  - lets a thread wait 8 s for a lock that another thread holds: the
 *    watchdog must report the wait;
 *  - keeps interrupts off on one processor for 4 s: the watchdog must
 *    report it, with where that processor was (in this driver);
 *  - checks that delays were made.
 * Its last line is "debug_checks_test: passed" or "debug_checks_test: N
 * checks failed".
 */

#include <posix/errno.h>
#include <kernel/types.h>
#include <kernel/device.h>
#include <kernel/kdebug.h>
#include <kernel/irq.h>
#include <kernel/isa_io.h>
#include <kernel/threads.h>
#include <kernel/semaphore.h>
#include <kernel/atomic.h>
#include <kernel/udelay.h>
#include <kernel/debugcheck.h>
#include <atheos/time.h>
#include <macros.h>

#define RTC_IRQ		8
#define HOLD_TIME	8000000	/* in us: more than debug_hung_wait and its watchdog's 3 s */
#define SPIN_TIME	4000	/* in ms: more than debug_lockup */

static int g_nFailed;

#define CHECK( bTrue ) \
	do { if ( !( bTrue ) ) { printk( "debug_checks_test: line %d: not true: %s\n", __LINE__, #bTrue ); g_nFailed++; } } while ( 0 )

static sem_id g_hSema;		/* free: locked and given back at once */
static sem_id g_hLock;		/* held by holder() */
static atomic_t g_nIrqDone = ATOMIC_INIT( 0 );
static atomic_t g_nOffDone = ATOMIC_INIT( 0 );
static atomic_t g_nHeld = ATOMIC_INIT( 0 );
static atomic_t g_nWaited = ATOMIC_INIT( 0 );
static atomic_t g_nSpun = ATOMIC_INIT( 0 );

static uint8 rtc_read( uint8 nReg )
{
	outb( nReg, 0x70 );
	return ( inb( 0x71 ) );
}

static void rtc_write( uint8 nReg, uint8 nValue )
{
	outb( nReg, 0x70 );
	outb( nValue, 0x71 );
}

static int tick( int nIrq, void *pData, SysCallRegs_s *psRegs )
{
	if ( atomic_read( &g_nIrqDone ) == 0 )
	{
		LOCK( g_hSema );
		UNLOCK( g_hSema );
		atomic_set( &g_nIrqDone, 1 );
		rtc_write( 0x0b, rtc_read( 0x0b ) & ~0x40 );
	}
	rtc_read( 0x0c );
	return ( IRQRET_CONTINUE );
}

static int interrupts_off( void *pData )
{
	uint32 nFlg = cli();

	LOCK( g_hSema );
	UNLOCK( g_hSema );
	put_cpu_flags( nFlg );
	atomic_set( &g_nOffDone, 1 );
	return ( 0 );
}

static int holder( void *pData )
{
	LOCK( g_hLock );
	atomic_set( &g_nHeld, 1 );
	snooze( HOLD_TIME );
	UNLOCK( g_hLock );
	return ( 0 );
}

static int waiter( void *pData )
{
	LOCK( g_hLock );
	UNLOCK( g_hLock );
	atomic_set( &g_nWaited, 1 );
	return ( 0 );
}

static int spinner( void *pData )
{
	uint32 nFlg = cli();
	int i;

	for ( i = 0; i < SPIN_TIME; i++ )
	{
		udelay( 1000 );
	}
	put_cpu_flags( nFlg );
	atomic_set( &g_nSpun, 1 );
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

/* Waits up to nTime us for *pnDone */
static void wait_for( atomic_t *pnDone, bigtime_t nTime )
{
	bigtime_t nEnd = get_system_time() + nTime;

	while ( atomic_read( pnDone ) == 0 && get_system_time() < nEnd )
	{
		snooze( 10000 );
	}
}

status_t device_init( int nDeviceID )
{
	int nHandle;

	g_hSema = create_semaphore( "debug_checks_sema", 1, 0 );
	g_hLock = create_semaphore( "debug_checks_lock", 1, 0 );
	CHECK( g_hSema >= 0 && g_hLock >= 0 );

	/* a sleep check in an interrupt handler: the clock's periodic
	   interrupt, 1024 times a second, which the handler turns off */
	nHandle = request_irq( RTC_IRQ, tick, NULL, 0, "debug_checks_test", NULL );
	CHECK( nHandle >= 0 );
	if ( nHandle >= 0 )
	{
		rtc_write( 0x0a, ( rtc_read( 0x0a ) & 0xf0 ) | 6 );
		rtc_write( 0x0b, rtc_read( 0x0b ) | 0x40 );
		rtc_read( 0x0c );
		wait_for( &g_nIrqDone, 1000000 );
		CHECK( atomic_read( &g_nIrqDone ) == 1 );
		release_irq( RTC_IRQ, nHandle );
	}

	/* a sleep check with interrupts off */
	start( "debug_checks_test", interrupts_off );
	wait_for( &g_nOffDone, 1000000 );
	CHECK( atomic_read( &g_nOffDone ) == 1 );

	/* a long wait for a lock, and a processor with interrupts off */
	start( "debug_checks_holder", holder );
	wait_for( &g_nHeld, 1000000 );
	CHECK( atomic_read( &g_nHeld ) == 1 );
	start( "debug_checks_waiter", waiter );
	start( "debug_checks_spinner", spinner );
	wait_for( &g_nSpun, HOLD_TIME + 4000000 );
	CHECK( atomic_read( &g_nSpun ) == 1 );
	wait_for( &g_nWaited, HOLD_TIME + 4000000 );
	CHECK( atomic_read( &g_nWaited ) == 1 );

	CHECK( debug_delays_done() > 0 );
	printk( "debug_checks_test: %d delays\n", debug_delays_done() );

	if ( g_nFailed == 0 )
	{
		printk( "debug_checks_test: passed\n" );
	}
	else
	{
		printk( "debug_checks_test: %d checks failed\n", g_nFailed );
	}
	return ( 0 );
}

status_t device_uninit( int nDeviceID )
{
	return ( 0 );
}
