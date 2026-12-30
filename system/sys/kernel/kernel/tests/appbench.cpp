/* Time one installed application, from fork to its first visible window. */
#include <assert.h>
#include <grp.h>
#include <pwd.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#include <syllable/sysinfo.h>
#include <util/application.h>
#include <util/event.h>
#include <util/message.h>

using namespace os;

static double now()
{
	timespec sTime;
	assert( clock_gettime( CLOCK_MONOTONIC, &sTime ) == 0 );
	return sTime.tv_sec * 1000.0 + sTime.tv_nsec / 1000000.0;
}

static int used()
{
	system_info sInfo;
	assert( get_system_info( &sInfo ) == 0 );
	return ( sInfo.nMaxPages - sInfo.nFreePages ) * 4;
}

class Observer : public Application
{
public:
	Observer( const char *pzName, const char *pzType )
		: Application( "application/x-vnd.syllable-appbench" ), m_pzName( pzName ), m_cType( pzType )
	{
		m_cWindows.SetToRemote( "os/Window/", -1 );
		assert( m_cWindows.SetMonitorEnabled( true, this, 1 ) == 0 );
		m_nUsed = used();
		m_vStart = now();
		m_hChild = fork();
		assert( m_hChild >= 0 );
		if( m_hChild == 0 )
		{
			execlp( pzName, pzName, NULL );
			_exit( 127 );
		}
	}

	void HandleMessage( Message *pcMessage ) override
	{
		if( pcMessage->GetCode() != 1 )
			return Application::HandleMessage( pcMessage );
		String cApp;
		bool bVisible;
		if( pcMessage->FindString( "application", &cApp ) || cApp != m_cType ||
		    pcMessage->FindBool( "visible", &bVisible ) || !bVisible )
			return;
		double vElapsed = now() - m_vStart;
		sleep( 1 );
		int nDelta = used() - m_nUsed;
		assert( kill( m_hChild, SIGTERM ) == 0 );
		int nStatus;
		assert( waitpid( m_hChild, &nStatus, 0 ) == m_hChild );
		printf( "startup %s %.3f %d\n", m_pzName, vElapsed, nDelta );
		fflush( stdout );
		_exit( 0 );
	}

private:
	Event m_cWindows;
	const char *m_pzName;
	String m_cType;
	int m_nUsed;
	double m_vStart;
	pid_t m_hChild;
};

int main( int argc, char **argv )
{
	assert( argc == 3 );
	alarm( 20 );
	passwd *psUser = getpwnam( "syllable" );
	assert( psUser && !initgroups( psUser->pw_name, psUser->pw_gid ) );
	assert( !setgid( psUser->pw_gid ) && !setuid( psUser->pw_uid ) );
	assert( !chdir( psUser->pw_dir ) );
	setenv( "HOME", psUser->pw_dir, 1 );
	setenv( "USER", psUser->pw_name, 1 );
	setenv( "LOGNAME", psUser->pw_name, 1 );
	( new Observer( argv[1], argv[2] ) )->Run();
	return 1;
}
