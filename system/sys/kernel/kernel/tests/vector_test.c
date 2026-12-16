/*
 * For vector_test: a driver that takes the interrupt vectors for drivers
 * and gives them back (kernel/irq.c request_vector()), from a thread for
 * each vector and one more. No device is needed: the threads raise the
 * vectors themselves, with the int instruction. Each handler counts its
 * calls in data that the thread frees once release_vector() has returned.
 * The last line is "vector_test: passed" or "vector_test: N checks failed".
 */

#include <posix/errno.h>
#include <kernel/types.h>
#include <kernel/device.h>
#include <kernel/kdebug.h>
#include <kernel/irq.h>
#include <kernel/threads.h>
#include <kernel/smp.h>
#include <kernel/malloc.h>
#include <kernel/atomic.h>
#include <atheos/time.h>
#include <macros.h>

#define THREADS		( VECTOR_COUNT + 1 )
#define CALLS		10
#define RUN_TIME	300000	/* in us */

static int g_nFailed;

#define CHECK( bTrue ) \
	do { if ( !( bTrue ) ) { printk( "vector_test: line %d: not true: %s\n", __LINE__, #bTrue ); g_nFailed++; } } while ( 0 )

static atomic_t g_nRounds = ATOMIC_INIT( 0 );
static atomic_t g_nBusy = ATOMIC_INIT( 0 );
static atomic_t g_nBad = ATOMIC_INIT( 0 );
static atomic_t g_nDone = ATOMIC_INIT( 0 );	/* threads */
static bigtime_t g_nEnd;

typedef struct
{
	int nVector;
	int nCalls;
} Counter_s;

static int count( int nVector, void *pData, SysCallRegs_s *psRegs )
{
	Counter_s *psCounter = pData;

	if ( nVector == psCounter->nVector )
	{
		psCounter->nCalls++;
	}
	return ( ( psCounter->nCalls & 1 ) ? IRQRET_SCHEDULE : 0 );
}

static void raise_vector( int nVector )
{
	switch ( nVector )
	{
		case INT_VECTOR0 + 0: __asm__ volatile ( "int %0" : : "i"( INT_VECTOR0 + 0 ) : "memory" ); break;
		case INT_VECTOR0 + 1: __asm__ volatile ( "int %0" : : "i"( INT_VECTOR0 + 1 ) : "memory" ); break;
		case INT_VECTOR0 + 2: __asm__ volatile ( "int %0" : : "i"( INT_VECTOR0 + 2 ) : "memory" ); break;
		case INT_VECTOR0 + 3: __asm__ volatile ( "int %0" : : "i"( INT_VECTOR0 + 3 ) : "memory" ); break;
	}
}

static int take_and_release( void *pData )
{
	while ( get_system_time() < g_nEnd )
	{
		Counter_s *psCounter = kmalloc( sizeof( *psCounter ), MEMF_KERNEL | MEMF_CLEAR );
		int nVector = request_vector( count, psCounter );
		int i;

		if ( nVector < 0 )
		{
			/* One thread more than there are vectors */
			atomic_inc( nVector == -EBUSY ? &g_nBusy : &g_nBad );
			kfree( psCounter );
			snooze( 1000 );
			continue;
		}
		psCounter->nVector = nVector;
		for ( i = 0; i < CALLS; i++ )
		{
			raise_vector( nVector );
		}
		release_vector( nVector );
		if ( psCounter->nCalls != CALLS )
		{
			atomic_inc( &g_nBad );
		}
		kfree( psCounter );
		atomic_inc( &g_nRounds );
	}
	atomic_inc( &g_nDone );
	return ( 0 );
}

status_t device_init( int nDeviceID )
{
	Counter_s asCounters[VECTOR_COUNT] = { { 0 } };
	int i;

	/* As many as there are, each with a vector of its own */
	for ( i = 0; i < VECTOR_COUNT; i++ )
	{
		asCounters[i].nVector = request_vector( count, &asCounters[i] );
		CHECK( asCounters[i].nVector == INT_VECTOR0 + i );
	}
	CHECK( request_vector( count, NULL ) == -EBUSY );
	for ( i = 0; i < VECTOR_COUNT; i++ )
	{
		raise_vector( INT_VECTOR0 + i );
		CHECK( asCounters[i].nCalls == 1 );
		release_vector( INT_VECTOR0 + i );
		/* Nobody's now */
		raise_vector( INT_VECTOR0 + i );
		CHECK( asCounters[i].nCalls == 1 );
	}

	g_nEnd = get_system_time() + RUN_TIME;
	for ( i = 0; i < THREADS; i++ )
	{
		thread_id hThread = spawn_kernel_thread( "vector_test", take_and_release, 0, 0, NULL );

		CHECK( hThread >= 0 );
		wakeup_thread( hThread, false );
	}
	while ( atomic_read( &g_nDone ) < THREADS )
	{
		snooze( 10000 );
	}

	printk( "vector_test: vectors taken %d times on %d processors, %d times none was free\n", atomic_read( &g_nRounds ), get_active_cpu_count(), atomic_read( &g_nBusy ) );
	CHECK( atomic_read( &g_nBad ) == 0 );
	CHECK( atomic_read( &g_nRounds ) > 100 );
	if ( g_nFailed == 0 )
	{
		printk( "vector_test: passed\n" );
	}
	else
	{
		printk( "vector_test: %d checks failed\n", g_nFailed );
	}
	return ( 0 );
}

status_t device_uninit( int nDeviceID )
{
	return ( 0 );
}
