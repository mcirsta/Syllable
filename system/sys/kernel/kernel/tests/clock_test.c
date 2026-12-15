/*
 * For clock_test: a driver that keeps interrupts off for 200 ms and checks
 * that the clock went on meanwhile, as it does when it follows the ACPI PM
 * timer (kernel/timer.c): counting the PIT's interrupts alone, it would gain
 * 1 ms, for the one interrupt that waited. Then it turns the PIT's interrupt
 * off and sleeps: the local APIC timer must move the clock and end the
 * sleep. It runs on one processor, the one that takes the PIT's interrupts.
 * The last line is "clock_test: passed" or "clock_test: N checks failed".
 */

#include <posix/errno.h>
#include <kernel/types.h>
#include <kernel/device.h>
#include <kernel/kdebug.h>
#include <kernel/irq.h>
#include <kernel/udelay.h>
#include <atheos/time.h>
#include <macros.h>

static int g_nFailed;

#define CHECK( bTrue ) \
	do { if ( !( bTrue ) ) { printk( "clock_test: line %d: not true: %s\n", __LINE__, #bTrue ); g_nFailed++; } } while ( 0 )

status_t device_init( int nDeviceID )
{
	bigtime_t nStart = get_system_time();
	bigtime_t nGone;
	uint32 nFlags;
	int i;

	nFlags = cli();
	for ( i = 0; i < 200; i++ )
	{
		udelay( 1000 );
	}
	put_cpu_flags( nFlags );
	/* the PIT interrupt that waited comes now, and another in this */
	udelay( 5000 );
	nGone = get_system_time() - nStart;
	printk( "clock_test: %d us went by in 200 ms with interrupts off\n", ( int )nGone );
	/* far from 200 ms both ways: without the PM timer udelay() keeps time
	   only as well as the emulator runs as fast as when it was calibrated */
	CHECK( nGone >= 100000 );
	CHECK( nGone < 2000000 );

	/* without the PIT's interrupt the sleep would not end */
	disable_irq_nosync( 0 );
	nStart = get_system_time();
	snooze( 100000 );
	nGone = get_system_time() - nStart;
	enable_irq( 0 );
	printk( "clock_test: a sleep of 100000 us without the PIT took %d us\n", ( int )nGone );
	CHECK( nGone >= 100000 );
	CHECK( nGone < 2000000 );
	if ( g_nFailed == 0 )
	{
		printk( "clock_test: passed\n" );
	}
	else
	{
		printk( "clock_test: %d checks failed\n", g_nFailed );
	}
	return ( 0 );
}

status_t device_uninit( int nDeviceID )
{
	return ( 0 );
}
