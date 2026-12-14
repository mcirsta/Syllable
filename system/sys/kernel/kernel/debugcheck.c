/*
 *  The Syllable kernel
 *
 *  This program is free software; you can redistribute it and/or
 *  modify it under the terms of version 2 of the GNU Library
 *  General Public License as published by the Free Software
 *  Foundation.
 */

/*
 * Checks of timing and context that only Debug builds have (owner,
 * 2026-12-14), as Linux's lockup detectors, hung task detector and
 * might_sleep(), and a delay injection of our own. Built only with
 * SYLLABLE_DEBUG_CHECKS, which Debug builds define (../CMakeLists.txt).
 *
 * The watchdog: each processor counts its timer interrupts
 * (debug_watchdog_tick(), from do_smp_preempt()) and watches the next
 * processor's count. One whose count has not moved for debug_lockup=
 * seconds (10) has run that long with interrupts off: it is reported, and
 * an NMI makes it print its registers and its stack
 * (debug_watchdog_nmi()). With one processor there is no one to watch it.
 * A thread "watchdog" looks every few seconds for threads that have waited
 * debug_hung_wait= seconds (60) for a lock that another thread holds
 * (debug_find_hung_waits() in sema.c).
 *
 * Sleep checks: a wait on a semaphore, or a sleep, with interrupts off or
 * in an interrupt handler is reported once for each place it is called
 * from (debug_might_sleep()), whether or not it had to wait.
 *
 * Delays: at one place in debug_delays= (256) of those where another
 * processor's code may run next, as a lock that is let go of, a semaphore
 * that wakes a thread, or an interrupt that comes in, the processor waits
 * 1 to 50 microseconds (debug_delay_point()), so that races show in
 * ordinary runs; debug_delays=0 turns them off.
 *
 * Reports begin with "Watchdog:" or "Sleep check:", and a test fails on
 * either.
 */

#include <kernel/types.h>
#include <kernel/kdebug.h>
#include <kernel/time.h>
#include <kernel/spinlock.h>
#include <kernel/threads.h>
#include <kernel/schedule.h>
#include <kernel/udelay.h>
#include <kernel/kasan.h>
#include <kernel/debugcheck.h>
#include <atheos/time.h>
#include <atheos/threads.h>
#include <macros.h>

#include <inc/scheduler.h>
#include <inc/smp.h>
#include <inc/apic.h>
#include <inc/pit_timer.h>

#define WATCHDOG_PERIOD	3000000LL	/* how often the thread looks, us */

uint32 g_nDebugDelays = 256;
uint32 g_nDebugLockup = 10;
uint32 g_nDebugHungWait = 60;

static bool g_bDebugChecksOn = false;
static bool g_bSleepChecksOff = false;

/* The watchdog's counts, by processor */
static atomic_t g_anWdTicks[MAX_CPU_COUNT];
static int g_anWdSeen[MAX_CPU_COUNT];	/* the next processor's count */
static uint32 g_anWdSame[MAX_CPU_COUNT];	/* own ticks since it moved */
static volatile bool g_abWdStuck[MAX_CPU_COUNT];
static volatile bool g_bWdNmiSent = false;

/* One state for all processors: a lost update to a race is only another
   random number, and the processor's number would be a read of its
   local APIC, which QEMU emulates, at every place */
static uint32 g_nDelayRand = 1;
static atomic_t g_nDelaysDone = ATOMIC_INIT( 0 );

/* Bottom handlers running now (irq.c): they run with interrupts on */
atomic_t g_nDebugBottomHandlers = ATOMIC_INIT( 0 );

/* Places already reported by the sleep checks */
#define MAX_SLEEP_REPORTS 64
static uint32 g_anSleepReported[MAX_SLEEP_REPORTS];
static int g_nSleepReported = 0;
static SPIN_LOCK( g_sSleepCheckLock, "sleep_check_slock" );

void print_register_values( SysCallRegs_s * psRegs );
void debug_find_hung_waits( bigtime_t nLimit );

static int next_processor( int nCPU )
{
	int i;

	for ( i = 1; i < MAX_CPU_COUNT; ++i )
	{
		int n = ( nCPU + i ) % MAX_CPU_COUNT;

		if ( g_asProcessorDescs[n].pi_bIsRunning )
			return ( n );
	}
	return ( nCPU );
}

/* Each processor's timer interrupt (do_smp_preempt()), interrupts off */
void debug_watchdog_tick( void )
{
	int nCPU = get_processor_id();
	int nNext;
	int nCount;

	atomic_inc( &g_anWdTicks[nCPU] );
	if ( !g_bDebugChecksOn || g_nDebugLockup == 0 )
		return;
	nNext = next_processor( nCPU );
	if ( nNext == nCPU )
		return;
	nCount = atomic_read( &g_anWdTicks[nNext] );
	if ( nCount != g_anWdSeen[nCPU] )
	{
		g_anWdSeen[nCPU] = nCount;
		g_anWdSame[nCPU] = 0;
		return;
	}
	if ( ++g_anWdSame[nCPU] != g_nDebugLockup * INT_FREQ )
		return;
	printk( "Watchdog: processor %d took no timer interrupt for %d s: it runs with interrupts off\n", nNext, g_nDebugLockup );
	g_abWdStuck[nNext] = true;
	g_bWdNmiSent = true;
	apic_send_ipi( APIC_DEST_ALLBUT, APIC_DM_NMI, 0 );
}

/* An NMI (ExceptionHand()): true when it was the watchdog's */
bool debug_watchdog_nmi( SysCallRegs_s * psRegs )
{
	int nCPU = get_processor_id();

	if ( !g_bWdNmiSent )
		return ( false );
	if ( g_abWdStuck[nCPU] )
	{
		g_abWdStuck[nCPU] = false;
		printk( "Watchdog: processor %d was here, with interrupts off:\n", nCPU );
		/* print_registers() would name the frames, which takes locks
		   the stuck processor may hold: KASAN's printer takes none */
		print_register_values( psRegs );
		kasan_print_stack( psRegs->eip, ( uint32 * )psRegs->ebp );
	}
	/* The others' NMI is for the one that is stuck */
	return ( true );
}

/* A key for the place a wait was called from: the return addresses of the
   first frames, so that a wait through lock_semaphore() is told apart by
   the function that called that */
static uint32 __no_kasan caller_key( void )
{
	uint32 *pnFrame = __builtin_frame_address( 0 );
	uint32 nKey = 0;
	int i;

	for ( i = 0; i < 6; ++i )
	{
		uint32 *pnNext = ( uint32 * )pnFrame[0];

		nKey = nKey * 31 + pnFrame[1];
		if ( pnNext <= pnFrame || pnNext > pnFrame + 4096 )
			break;
		pnFrame = pnNext;
	}
	return ( nKey );
}

/* A wait or a sleep is about to begin (sema.c, snooze()). A wait that
   lets go of a spinlock (spinunlock_and_suspend()) is called with
   interrupts off, and says so with bInterruptsOffOk. */
void debug_might_sleep( const char *pzWhat, bool bInterruptsOffOk )
{
	Thread_s *psThread;
	bool bFlagsOff, bOff, bIrq;
	uint32 *pFrame;
	uint32 nKey;
	uint32 nFlg;
	int i;

	if ( !g_bDebugChecksOn || g_bSleepChecksOff || g_bPanicStop )
		return;
	/* The thread is a read of the local APIC, which QEMU emulates, and
	   this runs at every wait: with interrupts on and no bottom handler
	   running, it is neither in an interrupt nor with interrupts off. A top
	   handler runs with interrupts off. */
	bFlagsOff = ( get_cpu_flags() & EFLG_IF ) == 0;
	if ( !bFlagsOff && atomic_read( &g_nDebugBottomHandlers ) == 0 )
		return;
	psThread = CURRENT_THREAD;
	if ( psThread == NULL || psThread->tr_nReportDepth > 0 )
		return;
	bOff = !bInterruptsOffOk && bFlagsOff;
	bIrq = psThread->tr_nIrqDepth > 0;
	if ( !bOff && !bIrq )
		return;

	nKey = caller_key();
	nFlg = spinlock_disable( &g_sSleepCheckLock );
	for ( i = 0; i < g_nSleepReported; ++i )
	{
		if ( g_anSleepReported[i] == nKey )
		{
			spinunlock_enable( &g_sSleepCheckLock, nFlg );
			return;
		}
	}
	if ( g_nSleepReported < MAX_SLEEP_REPORTS )
		g_anSleepReported[g_nSleepReported++] = nKey;
	spinunlock_enable( &g_sSleepCheckLock, nFlg );

	printk( "Sleep check: %s %s, thread %d (%s)\n", pzWhat, bIrq ? "in an interrupt handler" : "with interrupts off",
		psThread->tr_hThreadID, psThread->tr_zName );
	pFrame = __builtin_frame_address( 0 );
	kasan_print_stack( pFrame[1], ( uint32 * )pFrame[0] );
}

/* From the start of a shut-down on, as Linux's might_sleep() outside
   SYSTEM_RUNNING: the power-off itself runs with interrupts off and may
   take locks (ACPI) */
void debug_sleep_checks_off( void )
{
	g_bSleepChecksOff = true;
}

/* A fault report (print_symbol()) names frames through the module list,
   which takes the area table's and the images' locks, with interrupts off
   or in an interrupt handler: the sleep checks are off for its thread
   while it prints, as Linux has none in its oops (owner, 2026-12-14). It
   can still wait for ever if another thread holds one of those locks. */
void debug_report_begin( void )
{
	Thread_s *psThread = CURRENT_THREAD;

	if ( psThread != NULL )
		psThread->tr_nReportDepth++;
}

void debug_report_end( void )
{
	Thread_s *psThread = CURRENT_THREAD;

	if ( psThread != NULL && psThread->tr_nReportDepth > 0 )
		psThread->tr_nReportDepth--;
}

void debug_delay_point( void )
{
	uint32 nTsc;
	uint32 x;

	if ( !g_bDebugChecksOn || g_nDebugDelays == 0 || g_bPanicStop )
		return;
	/* xorshift32, with the time stamp counter, so that the processors
	   that share the state do not take the same steps */
	rdtscl( nTsc );
	x = g_nDelayRand ^ nTsc;
	x ^= x << 13;
	x ^= x >> 17;
	x ^= x << 5;
	if ( x == 0 )
		x = 1;
	g_nDelayRand = x;
	if ( x % g_nDebugDelays != 0 )
		return;
	udelay( 1 + ( x >> 16 ) % 50 );
	atomic_inc( &g_nDelaysDone );
}

int debug_delays_done( void )
{
	return ( atomic_read( &g_nDelaysDone ) );
}

static int watchdog_thread( void *pData )
{
	for ( ;; )
	{
		snooze( WATCHDOG_PERIOD );
		if ( g_nDebugHungWait != 0 )
			debug_find_hung_waits( ( bigtime_t )g_nDebugHungWait * 1000000 );
	}
	return ( 0 );
}

/* From kernel_init(), once threads run and interrupts are on */
void init_debug_checks( void )
{
	thread_id hThread;

	g_nDelayRand = 0x9e3779b9u ^ ( uint32 )get_system_time();
	hThread = spawn_kernel_thread( "watchdog", watchdog_thread, 0, 0, NULL );
	if ( hThread >= 0 )
		wakeup_thread( hThread, false );
	g_bDebugChecksOn = true;
	printk( "Debug checks: lockups after %d s, lock waits after %d s, sleep checks, delays at one place in %d\n",
		g_nDebugLockup, g_nDebugHungWait, g_nDebugDelays );
}
