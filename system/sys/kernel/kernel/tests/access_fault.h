/* Exercise the processor's permissions. Only a protection fault at
 * the byte under test counts, and other faults still fail the test. */
#include <setjmp.h>
#include <signal.h>
#include <unistd.h>

static sigjmp_buf g_sAccessJump;
static volatile void *volatile g_pAccess;
static struct sigaction g_sOld;

static void access_fault( int nSignal, siginfo_t *psInfo, void *pContext )
{
	if ( psInfo->si_code != SEGV_ACCERR || psInfo->si_addr != g_pAccess )
		_exit( 99 );
	siglongjmp( g_sAccessJump, 1 );
}

static int access_denied( volatile void *pAddress, int bWrite )
{
	struct sigaction sAction = { 0 };
	volatile unsigned char *pByte = pAddress;

	sAction.sa_sigaction = access_fault;
	sAction.sa_flags = SA_SIGINFO;
	g_pAccess = pAddress;
	if ( sigsetjmp( g_sAccessJump, 1 ) == 0 )
	{
		if ( sigaction( SIGSEGV, &sAction, &g_sOld ) < 0 )
			return 0;
		if ( bWrite )
			*pByte = 42;
		else
			( void )*pByte;
		sigaction( SIGSEGV, &g_sOld, NULL );
		return 0;
	}
	return sigaction( SIGSEGV, &g_sOld, NULL ) == 0;
}
