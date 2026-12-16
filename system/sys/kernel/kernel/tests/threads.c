/*
 * Run by threads_test: threads of the C library, which are made with
 * clone() and wait for each other with futex().
 */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <sched.h>
#include <semaphore.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/resource.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#define THREADS 4
#define ROUNDS 20000
#define YIELDS 1000

static pthread_mutex_t g_sLock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t g_sCond = PTHREAD_COND_INITIALIZER;
static sem_t g_sSema;
static long g_nCounter;
static int g_nTurn;
static int g_nReady;
static __thread int g_nOwn = 100;
static volatile sig_atomic_t g_nSignalThread;
static pthread_t g_hMain;

static long milliseconds( void )
{
	struct timespec sNow;

	clock_gettime( CLOCK_MONOTONIC, &sNow );
	return sNow.tv_sec * 1000 + sNow.tv_nsec / 1000000;
}

static void nap( int nMilliSeconds )
{
	struct timespec sTime = { nMilliSeconds / 1000, nMilliSeconds % 1000 * 1000000 };

	nanosleep( &sTime, NULL );
}

static volatile int g_nYieldTurn;

/* Waits for its turn by letting others run, YIELDS times. */
static void *yield_turns( void *pArg )
{
	int nOwn = ( int )( long )pArg;
	int nFailed = 0;
	int i;

	for ( i = 0; i < YIELDS; ++i )
	{
		while ( g_nYieldTurn != nOwn )
		{
			nFailed += sched_yield() != 0;
		}
		g_nYieldTurn = !nOwn;
	}
	return ( void * )( long )nFailed;
}

static void *count( void *pArg )
{
	int i;

	for ( i = 0; i < ROUNDS; ++i )
	{
		pthread_mutex_lock( &g_sLock );
		g_nCounter++;
		pthread_mutex_unlock( &g_sLock );
		g_nOwn++;
	}
	return ( void * )( long )( g_nOwn + ( long )pArg );
}

/* two threads take turns, each waits on the condition until it is its turn */
static void *take_turns( void *pArg )
{
	int nMe = ( int )( long )pArg;
	int i;

	for ( i = 0; i < 1000; ++i )
	{
		pthread_mutex_lock( &g_sLock );
		while ( g_nTurn != nMe )
		{
			pthread_cond_wait( &g_sCond, &g_sLock );
		}
		g_nTurn = !nMe;
		g_nCounter++;
		pthread_cond_broadcast( &g_sCond );
		pthread_mutex_unlock( &g_sLock );
	}
	return NULL;
}

static void *wait_for_broadcast( void *pArg )
{
	pthread_mutex_lock( &g_sLock );
	g_nReady++;
	while ( g_nTurn == 0 )
	{
		pthread_cond_wait( &g_sCond, &g_sLock );
	}
	g_nCounter++;
	pthread_mutex_unlock( &g_sLock );
	return NULL;
}

static void *ids( void *pArg )
{
	int *pnIds = pArg;

	pnIds[0] = getpid();
	pnIds[1] = syscall( SYS_gettid );
	return NULL;
}

static void handler( int nSignal )
{
	g_nSignalThread = pthread_equal( pthread_self(), g_hMain ) ? 1 : 2;
}

static void *wait_for_signal( void *pArg )
{
	sigset_t sNone;

	sigemptyset( &sNone );
	sem_post( &g_sSema );
	sigsuspend( &sNone );
	return NULL;
}

static void *post_later( void *pArg )
{
	nap( 200 );
	sem_post( &g_sSema );
	return NULL;
}

static void *end_process( void *pArg )
{
	nap( 200 );
	printf( "  a thread ends the process\n" );
	exit( 5 );
}

static void *end_by_signal( void *pArg )
{
	nap( 100 );
	pthread_kill( pthread_self(), SIGTERM );
	return NULL;
}

static void *outlive_main( void *pArg )
{
	nap( 300 );
	return NULL;
}

/* the lowest priority: the parent runs before such a thread ends */
static void *wait_for_the_end( void *pArg )
{
	setpriority( PRIO_PROCESS, 0, 19 );
	for ( ;; )
	{
		pause();
	}
	return NULL;
}

enum
{
	KILLED,
	EXIT,
	KILLED_IN_PTHREAD_EXIT
};

/* A child of nine threads has the write end of a pipe, which the last of
   its threads to end closes; eHow says how the child ends. When wait() has
   returned, the end is closed: read() finds the end of the pipe at once. */
static void end_with_threads( const char *pzHow, int eHow )
{
	int anPipe[2];
	char nByte;
	int nStatus;
	pid_t hChild;
	ssize_t nRead;
	int i;

	pipe( anPipe );
	hChild = fork();
	if ( hChild == 0 )
	{
		pthread_t hThread;

		close( anPipe[0] );
		for ( i = 0; i < 8; ++i )
		{
			pthread_create( &hThread, NULL, wait_for_the_end, NULL );
		}
		write( anPipe[1], "", 1 );
		if ( eHow == EXIT )
		{
			exit( 3 );
		}
		if ( eHow == KILLED_IN_PTHREAD_EXIT )
		{
			pthread_exit( NULL );
		}
		for ( ;; )
		{
			pause();
		}
	}
	close( anPipe[1] );
	read( anPipe[0], &nByte, 1 );
	if ( eHow == KILLED_IN_PTHREAD_EXIT )
	{
		/* time to get there */
		nap( 100 );
	}
	if ( eHow != EXIT )
	{
		kill( hChild, SIGKILL );
	}
	waitpid( hChild, &nStatus, 0 );
	fcntl( anPipe[0], F_SETFL, O_NONBLOCK );
	nRead = read( anPipe[0], &nByte, 1 );
	printf( "  %s: %s %d, its files closed: %s\n", pzHow, WIFSIGNALED( nStatus ) ? "signal" : "status",
		WIFSIGNALED( nStatus ) ? WTERMSIG( nStatus ) : WEXITSTATUS( nStatus ), ( nRead == 0 ) ? "yes" : "no" );
	close( anPipe[0] );
}

/* A thread keeps %gs, sleeps, which may move it to another processor, and
   loads %gs again: it must still reach its own thread-local storage. */
static void *keep_gs( void *pArg )
{
	pthread_t hSelf = pthread_self();
	long nWrong = 0;
	int i;

	for ( i = 0; i < 100; ++i )
	{
		unsigned short nGS;

		__asm__ __volatile__( "mov %%gs,%0" : "=r" ( nGS ) );
		nap( 1 );
		__asm__ __volatile__( "mov %0,%%gs" : : "r" ( nGS ) );
		if ( pthread_self() != hSelf )
		{
			nWrong++;
		}
	}
	return ( void * )nWrong;
}

static unsigned short read_fs( void )
{
	unsigned short nFS;

	__asm__ __volatile__( "mov %%fs,%0" : "=r" ( nFS ) );
	return nFS;
}

/* The kernel uses %fs itself: a program's must be as it was after a system
   call, a page fault, and a sleep that may move the thread. */
static int lost_fs( void )
{
	int nLost = 0;
	int i;

	for ( i = 0; i < 100; ++i )
	{
		unsigned short nFS;
		volatile char *pPage = mmap( NULL, 4096, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0 );

		/* the descriptor of %gs, so that it differs from what the kernel starts a program with */
		__asm__ __volatile__( "mov %%gs,%0\n\tmov %0,%%fs" : "=r" ( nFS ) );
		getppid();
		nLost += read_fs() != nFS;
		*pPage = 1;
		nLost += read_fs() != nFS;
		nap( 1 );
		nLost += read_fs() != nFS;
		munmap( ( void * )pPage, 4096 );
	}
	return nLost;
}

int main( void )
{
	pthread_t ahThreads[8];
	struct timespec sTime;
	sigset_t sBlocked;
	void *pResult;
	long nStart;
	long nSum = 0;
	int anIds[2];
	int nStatus;
	int nResult;
	pid_t hChild;
	int i;

	g_hMain = pthread_self();
	sem_init( &g_sSema, 0, 0 );

	/* before this process has threads of its own, so that fork() is simple */
	printf( "the first thread ends before another\n" );
	fflush( stdout );
	nStart = milliseconds();
	hChild = fork();
	if ( hChild == 0 )
	{
		pthread_create( &ahThreads[0], NULL, outlive_main, NULL );
		pthread_exit( NULL );
	}
	nResult = waitpid( hChild, &nStatus, 0 );
	printf( "  the process: %s, status %d, after the other thread: %s\n", ( nResult == hChild ) ? "ended" : strerror( errno ), nStatus, ( milliseconds() - nStart >= 250 ) ? "yes" : "no" );

	printf( "a signal ends one thread\n" );
	fflush( stdout );
	hChild = fork();
	if ( hChild == 0 )
	{
		pthread_create( &ahThreads[0], NULL, end_by_signal, NULL );
		for ( ;; )
		{
			pause();
		}
	}
	nResult = waitpid( hChild, &nStatus, 0 );
	printf( "  the process: %s, by signal %d\n", ( nResult == hChild ) ? "ended" : strerror( errno ), WIFSIGNALED( nStatus ) ? WTERMSIG( nStatus ) : 0 );

	/* the first thread ends last, so the parent's wait() returns after
	   the files are closed */
	printf( "the end of a process of several threads\n" );
	fflush( stdout );
	end_with_threads( "killed", KILLED );
	end_with_threads( "exit()", EXIT );
	end_with_threads( "killed in pthread_exit()", KILLED_IN_PTHREAD_EXIT );

	printf( "a lock\n" );
	for ( i = 0; i < THREADS; ++i )
	{
		nResult = pthread_create( &ahThreads[i], NULL, count, ( void * )( long )( i * 1000000 ) );
		if ( nResult != 0 )
		{
			printf( "pthread_create failed: %s\n", strerror( nResult ) );
			return 1;
		}
	}
	for ( i = 0; i < THREADS; ++i )
	{
		pthread_join( ahThreads[i], &pResult );
		nSum += ( long )pResult;
	}
	printf( "  counted %ld\n", g_nCounter );
	printf( "  each thread its own variable: %ld, ours %d\n", nSum, g_nOwn );

	printf( "a condition\n" );
	g_nCounter = 0;
	pthread_create( &ahThreads[0], NULL, take_turns, ( void * )0 );
	pthread_create( &ahThreads[1], NULL, take_turns, ( void * )1 );
	pthread_join( ahThreads[0], NULL );
	pthread_join( ahThreads[1], NULL );
	printf( "  turns taken: %ld\n", g_nCounter );
	g_nCounter = 0;
	g_nTurn = 0;
	for ( i = 0; i < 8; ++i )
	{
		pthread_create( &ahThreads[i], NULL, wait_for_broadcast, NULL );
	}
	for ( ;; )
	{
		pthread_mutex_lock( &g_sLock );
		if ( g_nReady == 8 )
		{
			break;
		}
		pthread_mutex_unlock( &g_sLock );
		nap( 10 );
	}
	g_nTurn = 1;
	pthread_cond_broadcast( &g_sCond );
	pthread_mutex_unlock( &g_sLock );
	for ( i = 0; i < 8; ++i )
	{
		pthread_join( ahThreads[i], NULL );
	}
	printf( "  woken by one broadcast: %ld\n", g_nCounter );
	clock_gettime( CLOCK_REALTIME, &sTime );
	sTime.tv_nsec += 200000000;
	if ( sTime.tv_nsec >= 1000000000 )
	{
		sTime.tv_sec++;
		sTime.tv_nsec -= 1000000000;
	}
	g_nTurn = 0;
	nStart = milliseconds();
	pthread_mutex_lock( &g_sLock );
	nResult = pthread_cond_timedwait( &g_sCond, &g_sLock, &sTime );
	pthread_mutex_unlock( &g_sLock );
	printf( "  time limit: %s, waited %s\n", strerror( nResult ), ( milliseconds() - nStart >= 190 ) ? "yes" : "no" );

	printf( "a semaphore\n" );
	pthread_create( &ahThreads[0], NULL, post_later, NULL );
	nStart = milliseconds();
	nResult = sem_wait( &g_sSema );
	printf( "  posted by another thread: %d, waited %s\n", nResult, ( milliseconds() - nStart >= 190 ) ? "yes" : "no" );
	pthread_join( ahThreads[0], NULL );

	printf( "ids\n" );
	pthread_create( &ahThreads[0], NULL, ids, anIds );
	pthread_join( ahThreads[0], NULL );
	printf( "  same process: %s, another thread: %s\n", ( anIds[0] == getpid() ) ? "yes" : "no", ( anIds[1] != getpid() && anIds[1] > 0 ) ? "yes" : "no" );

	printf( "signals\n" );
	sigemptyset( &sBlocked );
	sigaddset( &sBlocked, SIGUSR1 );
	pthread_sigmask( SIG_BLOCK, &sBlocked, NULL );
	pthread_create( &ahThreads[0], NULL, wait_for_signal, NULL );
	sem_wait( &g_sSema );
	/* an action that is set when the thread exists already is its action too */
	signal( SIGUSR1, handler );
	nap( 100 );
	pthread_kill( ahThreads[0], SIGUSR1 );
	pthread_join( ahThreads[0], NULL );
	printf( "  handled by: %s\n", ( g_nSignalThread == 2 ) ? "the other thread" : ( g_nSignalThread == 1 ) ? "the first thread" : "nobody" );

	printf( "sched_yield()\n" );
	{
		long nStart = milliseconds();

		pthread_create( &ahThreads[0], NULL, yield_turns, ( void * )1L );
		nSum = ( long )yield_turns( NULL );
		pthread_join( ahThreads[0], &pResult );
		nSum += ( long )pResult;
		/* a thread that keeps its time has 100 ms of it at each turn */
		printf( "  failed: %ld, in time: %s\n", nSum, ( milliseconds() - nStart < 20000 ) ? "yes" : "no" );
	}

	printf( "a detached thread\n" );
	{
		pthread_attr_t sAttr;

		pthread_attr_init( &sAttr );
		pthread_attr_setdetachstate( &sAttr, PTHREAD_CREATE_DETACHED );
		nResult = pthread_create( &ahThreads[0], &sAttr, post_later, NULL );
		sem_wait( &g_sSema );
		nap( 50 );
		printf( "  ran: %s\n", ( nResult == 0 ) ? "yes" : strerror( nResult ) );
	}

	printf( "%%fs after calls, page faults and sleeps\n" );
	printf( "  lost: %d\n", lost_fs() );

	printf( "%%gs kept and loaded again\n" );
	nSum = 0;
	for ( i = 0; i < THREADS; ++i )
	{
		pthread_create( &ahThreads[i], NULL, keep_gs, NULL );
	}
	for ( i = 0; i < THREADS; ++i )
	{
		pthread_join( ahThreads[i], &pResult );
		nSum += ( long )pResult;
	}
	printf( "  its own thread each time: %s\n", ( nSum == 0 ) ? "yes" : "no" );

	printf( "the end\n" );
	fflush( stdout );
	pthread_create( &ahThreads[0], NULL, end_process, NULL );
	for ( ;; )
	{
		pause();
	}
}
