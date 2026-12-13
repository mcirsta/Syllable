/*
 * For kernel_fault_test and kernel_fault_irq_test: faults in kernel code
 * (kernel/fault.c kernel_fault()). kernel_fault_test makes a general
 * protection fault, a divide error and an invalid instruction, each in a
 * kernel thread of its own. Each must be reported and its thread ended,
 * without coming back from the fault, while the rest goes on: a new thread
 * still runs. Its last line is "kernel_fault_test: passed" or
 * "kernel_fault_test: N checks failed". kernel_fault_irq_test (FAULT_IN_IRQ)
 * makes a general protection fault in the handler of the clock's interrupt,
 * where no thread can be ended and the kernel must stop.
 */

#include <posix/errno.h>
#include <kernel/types.h>
#include <kernel/device.h>
#include <kernel/kdebug.h>
#include <kernel/irq.h>
#include <kernel/isa_io.h>
#include <kernel/threads.h>
#include <kernel/atomic.h>
#include <atheos/time.h>
#include <macros.h>

/* SS cannot be loaded with the null selector: a general protection fault */
static void general_protection( void )
{
	__asm__ __volatile__( "movw %w0, %%ss" : : "r"( 0 ) );
}

/* in assembly: UBSan would check a division by zero in C first */
static void divide_error( void )
{
	uint32 nLow = 1, nHigh = 0;

	__asm__ __volatile__( "divl %2" : "+a"( nLow ), "+d"( nHigh ) : "r"( 0 ) );
}

/* A lock prefix on an instruction that takes none: an invalid instruction.
   Not ud2, which the Debug kernel takes for UBSan's report. */
static void invalid_instruction( void )
{
	__asm__ __volatile__( ".byte 0xf0, 0x90" );
}

static atomic_t g_nCameBack = ATOMIC_INIT( 0 );

#ifndef FAULT_IN_IRQ

#define FAULTS		3
#define WAIT_TIME	2000000	/* in us */

static int g_nFailed;

#define CHECK( bTrue ) \
	do { if ( !( bTrue ) ) { printk( "kernel_fault_test: line %d: not true: %s\n", __LINE__, #bTrue ); g_nFailed++; } } while ( 0 )

static atomic_t g_nStarted = ATOMIC_INIT( 0 );
static atomic_t g_nRan = ATOMIC_INIT( 0 );

static int fault( void *pData )
{
	void ( *pfFault )( void ) = pData;

	atomic_inc( &g_nStarted );
	pfFault();
	atomic_inc( &g_nCameBack );
	return ( 0 );
}

static int run( void *pData )
{
	atomic_inc( &g_nRan );
	return ( 0 );
}

static void start( void *pfEntry, void *pData )
{
	thread_id hThread = spawn_kernel_thread( "kernel_fault_test", pfEntry, 0, 0, pData );

	CHECK( hThread >= 0 );
	if ( hThread >= 0 )
	{
		wakeup_thread( hThread, false );
	}
}

status_t device_init( int nDeviceID )
{
	void ( *apfFaults[FAULTS] )( void ) = { general_protection, divide_error, invalid_instruction };
	bigtime_t nEnd = get_system_time() + WAIT_TIME;
	int i;

	for ( i = 0; i < FAULTS; i++ )
	{
		start( fault, apfFaults[i] );
	}
	while ( atomic_read( &g_nStarted ) < FAULTS && get_system_time() < nEnd )
	{
		snooze( 10000 );
	}
	/* time for the faults and their reports */
	snooze( 200000 );
	CHECK( atomic_read( &g_nStarted ) == FAULTS );
	CHECK( atomic_read( &g_nCameBack ) == 0 );

	/* the rest goes on */
	start( run, NULL );
	nEnd = get_system_time() + WAIT_TIME;
	while ( atomic_read( &g_nRan ) == 0 && get_system_time() < nEnd )
	{
		snooze( 10000 );
	}
	CHECK( atomic_read( &g_nRan ) == 1 );

	if ( g_nFailed == 0 )
	{
		printk( "kernel_fault_test: passed\n" );
	}
	else
	{
		printk( "kernel_fault_test: %d checks failed\n", g_nFailed );
	}
	return ( 0 );
}

#else

#define RTC_IRQ		8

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
	general_protection();
	atomic_inc( &g_nCameBack );
	rtc_read( 0x0c );
	return ( IRQRET_CONTINUE );
}

status_t device_init( int nDeviceID )
{
	int nHandle = request_irq( RTC_IRQ, tick, NULL, 0, "kernel_fault_irq_test", NULL );

	if ( nHandle < 0 )
	{
		printk( "kernel_fault_irq_test: request_irq() failed: %d\n", nHandle );
		return ( 0 );
	}
	/* the clock's periodic interrupt, 1024 times a second */
	rtc_write( 0x0a, ( rtc_read( 0x0a ) & 0xf0 ) | 6 );
	rtc_write( 0x0b, rtc_read( 0x0b ) | 0x40 );
	rtc_read( 0x0c );
	snooze( 1000000 );
	if ( atomic_read( &g_nCameBack ) > 0 )
	{
		printk( "kernel_fault_irq_test: the handler came back from its fault\n" );
	}
	return ( 0 );
}

#endif

status_t device_uninit( int nDeviceID )
{
	return ( 0 );
}
