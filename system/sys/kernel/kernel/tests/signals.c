/*
 * The fourth program for the Linux-shaped system calls, run by signals_test:
 * handlers with and without SA_SIGINFO, the signal mask, sigsuspend, a memory
 * fault that is caught, an alternate stack, a child that a signal ends, and
 * what a program started with execve inherits.
 */
#include <errno.h>
#include <setjmp.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <sys/time.h>
#include <sys/times.h>
#include <sys/wait.h>
#include <unistd.h>

extern char **environ;

static volatile sig_atomic_t g_nSignal;
static volatile sig_atomic_t g_nCount;
static volatile sig_atomic_t g_nInfoSignal;
static volatile sig_atomic_t g_nInfoCode;
static volatile sig_atomic_t g_nInfoSender;
static volatile sig_atomic_t g_nInfoStatus;
static volatile sig_atomic_t g_bContext;
static volatile sig_atomic_t g_nChildSignals;
static volatile sig_atomic_t g_bOnStack;
static volatile sig_atomic_t g_nStackFlags;
static void *volatile g_pFaultAddress = ( void * )-1;
static sigjmp_buf g_sJump;
static char g_anStack[16384];

static void handler( int nSignal )
{
	g_nSignal = nSignal;
	++g_nCount;
}

static void info_handler( int nSignal, siginfo_t *psInfo, void *pContext )
{
	g_nSignal = nSignal;
	g_nInfoSignal = psInfo->si_signo;
	g_nInfoCode = psInfo->si_code;
	g_nInfoSender = psInfo->si_pid;
	g_bContext = ( pContext != NULL );
}

static void fault_handler( int nSignal, siginfo_t *psInfo, void *pContext )
{
	g_nSignal = nSignal;
	g_nInfoCode = psInfo->si_code;
	g_pFaultAddress = psInfo->si_addr;
	siglongjmp( g_sJump, 1 );
}

static void stack_handler( int nSignal )
{
	char nLocal;
	stack_t sStack;

	g_bOnStack = ( &nLocal >= g_anStack && &nLocal < g_anStack + sizeof( g_anStack ) );
	sigaltstack( NULL, &sStack );
	g_nStackFlags = sStack.ss_flags;
}

static void child_handler( int nSignal, siginfo_t *psInfo, void *pContext )
{
	++g_nChildSignals;
	g_nInfoCode = psInfo->si_code;
	g_nInfoSender = psInfo->si_pid;
	g_nInfoStatus = psInfo->si_status;
}

/* Started with execve by the parent, which ignored SIGUSR1, had a handler for SIGUSR2 and blocked SIGTERM. */
/* Writes to address 0, which belongs to the kernel, for the fault the test
 * catches; UBSan, in a Debug build, would stop it before it is made. */
static void __attribute__(( noinline, no_sanitize( "null" ) )) write_nowhere( volatile int *pnNowhere )
{
	*pnNowhere = 1;
}

static int inherited( void )
{
	struct sigaction sAction;
	sigset_t sSet;
	int bIgnored;

	sigaction( SIGUSR1, NULL, &sAction );
	bIgnored = ( sAction.sa_handler == SIG_IGN );
	sigaction( SIGUSR2, NULL, &sAction );
	sigprocmask( SIG_BLOCK, NULL, &sSet );
	printf( "execve: ignored %d default %d blocked %d\n", bIgnored, sAction.sa_handler == SIG_DFL, sigismember( &sSet, SIGTERM ) );
	return 0;
}

/* alarm(), the interval timers and times() */
static void timers( void )
{
	struct itimerval sTimer;
	struct itimerval sRunning;
	struct itimerval sOld;
	struct itimerval sStopped;
	struct tms sTimes;
	sigset_t sEmpty;
	volatile unsigned nLoops = 0;
	unsigned nLeft;
	clock_t nTicks;
	int nResult;

	sigemptyset( &sEmpty );
	signal( SIGALRM, handler );
	signal( SIGVTALRM, handler );

	g_nSignal = 0;
	alarm( 1 );
	sigsuspend( &sEmpty );
	printf( "alarm: signal %d", g_nSignal == SIGALRM );
	alarm( 10 );
	nLeft = alarm( 0 );
	printf( " left %u then %u\n", nLeft, alarm( 0 ) );

	/* every 50 ms */
	memset( &sTimer, 0, sizeof( sTimer ) );
	sTimer.it_value.tv_usec = 50000;
	sTimer.it_interval.tv_usec = 50000;
	g_nCount = 0;
	nResult = setitimer( ITIMER_REAL, &sTimer, NULL );
	while ( g_nCount < 3 )
	{
		sigsuspend( &sEmpty );
	}
	getitimer( ITIMER_REAL, &sRunning );
	memset( &sTimer, 0, sizeof( sTimer ) );
	setitimer( ITIMER_REAL, &sTimer, &sOld );
	getitimer( ITIMER_REAL, &sStopped );
	printf( "setitimer: %d running %d interval %d old %d stopped %d\n", nResult,
		sRunning.it_value.tv_sec == 0 && sRunning.it_value.tv_usec > 0 && sRunning.it_value.tv_usec <= 50000,
		( int )sRunning.it_interval.tv_usec,
		sOld.it_value.tv_sec == 0 && sOld.it_value.tv_usec > 0 && sOld.it_interval.tv_usec == 50000,
		sStopped.it_value.tv_sec == 0 && sStopped.it_value.tv_usec == 0 && sStopped.it_interval.tv_usec == 0 );
	errno = 0;
	nResult = setitimer( 7, &sTimer, NULL );
	printf( "no such timer: %d %s\n", nResult, strerror( errno ) );

	/* a timer that counts only while the program runs */
	g_nSignal = 0;
	sTimer.it_value.tv_usec = 50000;
	setitimer( ITIMER_VIRTUAL, &sTimer, NULL );
	while ( g_nSignal != SIGVTALRM && nLoops < 2000000000u )
	{
		++nLoops;
	}
	printf( "virtual timer: signal %d\n", g_nSignal == SIGVTALRM );

	nTicks = times( &sTimes );
	printf( "times: %d used %d\n", nTicks > 0, sTimes.tms_utime >= 5 );
	signal( SIGALRM, SIG_DFL );
	signal( SIGVTALRM, SIG_DFL );
}

int main( int argc, char **argv )
{
	struct sigaction sAction;
	sigset_t sSet;
	sigset_t sEmpty;
	sigset_t sPending;
	stack_t sStack;
	volatile int *pnNowhere = NULL;	/* address 0 belongs to the kernel */
	char *apzInherited[] = { argv[0], "inherited", NULL };
	int nStatus = 0;
	int nResult;
	pid_t hChild;

	if ( argc > 1 )
	{
		return inherited();
	}
	sigemptyset( &sEmpty );

	/* a plain handler */
	memset( &sAction, 0, sizeof( sAction ) );
	sAction.sa_handler = handler;
	sigaction( SIGUSR1, &sAction, NULL );
	raise( SIGUSR1 );
	printf( "handler: signal %d count %d\n", ( int )g_nSignal, ( int )g_nCount );

	/* a handler with SA_SIGINFO */
	memset( &sAction, 0, sizeof( sAction ) );
	sAction.sa_sigaction = info_handler;
	sAction.sa_flags = SA_SIGINFO;
	sigaction( SIGUSR2, &sAction, NULL );
	kill( getpid(), SIGUSR2 );
	printf( "info: signal %d info %d context %d code %d from us %d\n", ( int )g_nSignal, ( int )g_nInfoSignal, ( int )g_bContext, ( int )g_nInfoCode, g_nInfoSender == getpid() );

	/* a blocked signal waits, and sigsuspend lets it in */
	sigemptyset( &sSet );
	sigaddset( &sSet, SIGUSR1 );
	sigprocmask( SIG_BLOCK, &sSet, NULL );
	raise( SIGUSR1 );
	sigpending( &sPending );
	printf( "blocked: count %d pending %d\n", ( int )g_nCount, sigismember( &sPending, SIGUSR1 ) );
	nResult = sigsuspend( &sEmpty );
	sigprocmask( SIG_BLOCK, NULL, &sSet );
	printf( "suspend: %d %s count %d blocked %d\n", nResult, strerror( errno ), ( int )g_nCount, sigismember( &sSet, SIGUSR1 ) );
	sigprocmask( SIG_SETMASK, &sEmpty, NULL );

	/* a memory fault, left with siglongjmp */
	memset( &sAction, 0, sizeof( sAction ) );
	sAction.sa_sigaction = fault_handler;
	sAction.sa_flags = SA_SIGINFO;
	sigaction( SIGSEGV, &sAction, NULL );
	if ( sigsetjmp( g_sJump, 1 ) == 0 )
	{
		write_nowhere( pnNowhere );
		printf( "fault: none\n" );
	}
	else
	{
		printf( "fault: signal %d address %lx code %d\n", ( int )g_nSignal, ( unsigned long )g_pFaultAddress, ( int )g_nInfoCode );
	}

	/* a handler on an alternate stack */
	sStack.ss_sp = g_anStack;
	sStack.ss_size = sizeof( g_anStack );
	sStack.ss_flags = 0;
	nResult = sigaltstack( &sStack, NULL );
	memset( &sAction, 0, sizeof( sAction ) );
	sAction.sa_handler = stack_handler;
	sAction.sa_flags = SA_ONSTACK;
	sigaction( SIGUSR1, &sAction, NULL );
	raise( SIGUSR1 );
	sigaltstack( NULL, &sStack );
	printf( "stack: %d on it %d flags %d then %d\n", nResult, ( int )g_bOnStack, ( int )g_nStackFlags, sStack.ss_flags );

	/* a child that a signal ends; SIGCHLD arrives while the parent waits */
	memset( &sAction, 0, sizeof( sAction ) );
	sAction.sa_sigaction = child_handler;
	sAction.sa_flags = SA_RESTART | SA_SIGINFO;
	sigaction( SIGCHLD, &sAction, NULL );
	fflush( stdout );
	hChild = fork();
	if ( hChild == 0 )
	{
		for ( ;; )
		{
			sigsuspend( &sEmpty );
		}
	}
	kill( hChild, SIGTERM );
	if ( hChild < 0 || waitpid( hChild, &nStatus, 0 ) != hChild )
	{
		printf( "waitpid failed: %s\n", strerror( errno ) );
		return 1;
	}
	printf( "killed: signaled %d signal %d child signals %d code %d status %d from child %d\n", WIFSIGNALED( nStatus ), WTERMSIG( nStatus ),
		( int )g_nChildSignals, ( int )g_nInfoCode, ( int )g_nInfoStatus, g_nInfoSender == hChild );
	signal( SIGCHLD, SIG_DFL );

	timers();

	/* what execve keeps */
	signal( SIGUSR1, SIG_IGN );
	sigemptyset( &sSet );
	sigaddset( &sSet, SIGTERM );
	sigprocmask( SIG_BLOCK, &sSet, NULL );
	fflush( stdout );
	hChild = fork();
	if ( hChild == 0 )
	{
		execve( argv[0], apzInherited, environ );
		_exit( 99 );
	}
	waitpid( hChild, &nStatus, 0 );
	return 0;
}
