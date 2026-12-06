/*
 * The fourth program for the Linux-shaped system calls, run by signals_test:
 * handlers with and without SA_SIGINFO, the signal mask, sigsuspend, a memory
 * fault that is caught, and a child that a signal ends.
 */
#include <errno.h>
#include <setjmp.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

static volatile sig_atomic_t g_nSignal;
static volatile sig_atomic_t g_nCount;
static volatile sig_atomic_t g_nInfoSignal;
static volatile sig_atomic_t g_bContext;
static volatile sig_atomic_t g_nChildSignals;
static void *volatile g_pFaultAddress = ( void * )-1;
static sigjmp_buf g_sJump;

static void handler( int nSignal )
{
	g_nSignal = nSignal;
	++g_nCount;
}

static void info_handler( int nSignal, siginfo_t *psInfo, void *pContext )
{
	g_nSignal = nSignal;
	g_nInfoSignal = psInfo->si_signo;
	g_bContext = ( pContext != NULL );
}

static void fault_handler( int nSignal, siginfo_t *psInfo, void *pContext )
{
	g_nSignal = nSignal;
	g_pFaultAddress = psInfo->si_addr;
	siglongjmp( g_sJump, 1 );
}

static void child_handler( int nSignal )
{
	++g_nChildSignals;
}

int main( void )
{
	struct sigaction sAction;
	sigset_t sSet;
	sigset_t sEmpty;
	sigset_t sPending;
	volatile int *pnNowhere = NULL;	/* address 0 belongs to the kernel */
	int nStatus = 0;
	int nResult;
	pid_t hChild;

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
	printf( "info: signal %d info %d context %d\n", ( int )g_nSignal, ( int )g_nInfoSignal, ( int )g_bContext );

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
		*pnNowhere = 1;
		printf( "fault: none\n" );
	}
	else
	{
		printf( "fault: signal %d address %lx\n", ( int )g_nSignal, ( unsigned long )g_pFaultAddress );
	}

	/* a child that a signal ends; SIGCHLD arrives while the parent waits */
	memset( &sAction, 0, sizeof( sAction ) );
	sAction.sa_handler = child_handler;
	sAction.sa_flags = SA_RESTART;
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
	printf( "killed: signaled %d signal %d child signals %d\n", WIFSIGNALED( nStatus ), WTERMSIG( nStatus ), ( int )g_nChildSignals );
	return 0;
}
