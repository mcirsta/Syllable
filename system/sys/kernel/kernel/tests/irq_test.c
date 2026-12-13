/*
 * For irq_test: a driver that adds and removes handlers of an interrupt
 * that comes often, from threads on every processor, while the boot
 * processor calls the handlers (kernel/irq.c). The interrupt is the CMOS
 * clock's periodic one, IRQ 8, 1024 a second, which a handler of the
 * test's own acknowledges throughout. Each handler that a thread adds has
 * data of its own that the thread frees once release_irq() has returned:
 * a handler called after that, or a handler that release_irq() frees
 * while the boot processor is in it, uses freed memory, which the Debug
 * kernel's KASAN reports. Two changes of the list at once must lose
 * neither. The last line is "irq_test: passed" or "irq_test: N checks
 * failed".
 */

#include <posix/errno.h>
#include <kernel/types.h>
#include <kernel/device.h>
#include <kernel/kdebug.h>
#include <kernel/irq.h>
#include <kernel/signal.h>	/* SA_SHIRQ */
#include <kernel/isa_io.h>
#include <kernel/threads.h>
#include <kernel/smp.h>
#include <kernel/malloc.h>
#include <kernel/atomic.h>
#include <kernel/udelay.h>
#include <atheos/time.h>
#include <macros.h>

#define RTC_IRQ		8
#define THREADS		4
#define RUN_TIME	1000000	/* in us */

static int g_nFailed;

#define CHECK( bTrue ) \
	do { if ( !( bTrue ) ) { printk( "irq_test: line %d: not true: %s\n", __LINE__, #bTrue ); g_nFailed++; } } while ( 0 )

static atomic_t g_nTicks = ATOMIC_INIT( 0 );	/* of the test's own handler */
static atomic_t g_nCalls = ATOMIC_INIT( 0 );	/* of the handlers the threads add */
static atomic_t g_nBadReleases = ATOMIC_INIT( 0 );
static atomic_t g_nDone = ATOMIC_INIT( 0 );	/* threads */
static int g_anRounds[THREADS];
static bigtime_t g_nEnd;	/* when the threads stop, together */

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

/* Acknowledges the clock's interrupt: register C */
static int tick( int nIrq, void *pData, SysCallRegs_s *psRegs )
{
	rtc_read( 0x0c );
	atomic_inc( &g_nTicks );
	return ( IRQRET_CONTINUE );
}

/* Uses its data, slowly enough that release_irq() meets it running */
static int added( int nIrq, void *pData, SysCallRegs_s *psRegs )
{
	volatile int *pnData = pData;

	( *pnData )++;
	udelay( 20 );
	( *pnData )++;
	atomic_inc( &g_nCalls );
	return ( IRQRET_CONTINUE );
}

static int churn( void *pData )
{
	int nThread = ( int )pData;

	while ( get_system_time() < g_nEnd )
	{
		int *pnData = kmalloc( sizeof( int ), MEMF_KERNEL | MEMF_CLEAR );
		int nHandle = request_irq( RTC_IRQ, added, NULL, SA_SHIRQ, "irq_test_added", pnData );

		if ( nHandle < 0 )
		{
			atomic_inc( &g_nBadReleases );
			kfree( pnData );
			continue;
		}
		udelay( ( g_anRounds[nThread] * 7 ) % 300 );
		if ( release_irq( RTC_IRQ, nHandle ) != 0 )
		{
			atomic_inc( &g_nBadReleases );
		}
		/* No handler may use it now */
		kfree( pnData );
		g_anRounds[nThread]++;
	}
	atomic_inc( &g_nDone );
	return ( 0 );
}

status_t device_init( int nDeviceID )
{
	thread_id ahThreads[THREADS];
	int nHandle;
	int nRounds = 0;
	uint32 nFlags;
	int i;

	nHandle = request_irq( RTC_IRQ, tick, NULL, SA_SHIRQ, "irq_test", NULL );
	CHECK( nHandle >= 0 );

	/* 1024 interrupts a second: rate 6 in register A, PIE in B */
	nFlags = cli();
	rtc_write( 0x0a, ( rtc_read( 0x0a ) & 0xf0 ) | 6 );
	rtc_write( 0x0b, rtc_read( 0x0b ) | 0x40 );
	rtc_read( 0x0c );
	put_cpu_flags( nFlags );

	g_nEnd = get_system_time() + RUN_TIME;
	for ( i = 0; i < THREADS; i++ )
	{
		ahThreads[i] = spawn_kernel_thread( "irq_test", churn, 0, 0, ( void * )i );
		CHECK( ahThreads[i] >= 0 );
		wakeup_thread( ahThreads[i], false );
	}
	while ( atomic_read( &g_nDone ) < THREADS )
	{
		snooze( 10000 );
	}
	for ( i = 0; i < THREADS; i++ )
	{
		nRounds += g_anRounds[i];
	}

	nFlags = cli();
	rtc_write( 0x0b, rtc_read( 0x0b ) & ~0x40 );
	rtc_read( 0x0c );
	put_cpu_flags( nFlags );
	CHECK( release_irq( RTC_IRQ, nHandle ) == 0 );

	printk( "irq_test: %d handlers added and removed on %d processors, %d interrupts, %d calls of them\n", nRounds, get_active_cpu_count(), atomic_read( &g_nTicks ), atomic_read( &g_nCalls ) );
	CHECK( atomic_read( &g_nBadReleases ) == 0 );
	CHECK( atomic_read( &g_nTicks ) > 500 );
	CHECK( atomic_read( &g_nCalls ) > 0 );
	CHECK( nRounds > 1000 );
	if ( g_nFailed == 0 )
	{
		printk( "irq_test: passed\n" );
	}
	else
	{
		printk( "irq_test: %d checks failed\n", g_nFailed );
	}
	return ( 0 );
}

status_t device_uninit( int nDeviceID )
{
	return ( 0 );
}
