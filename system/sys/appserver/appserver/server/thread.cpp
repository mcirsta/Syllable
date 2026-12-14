/* The application server's threads (thread.h) */

#include <pthread.h>
#include <string.h>
#include <sys/resource.h>
#include <new>

#include "thread.h"

struct ThreadStart_s
{
	char zName[16];
	int nPriority;
	void ( *pfEntry )( void * );
	void *pData;
};

static void *thread_entry( void *pArg )
{
	ThreadStart_s sStart = *static_cast < ThreadStart_s * >( pArg );

	delete static_cast < ThreadStart_s * >( pArg );
	pthread_setname_np( pthread_self(), sStart.zName );
	/* a priority above normal needs the super user, which the server is */
	setpriority( PRIO_PROCESS, 0, -sStart.nPriority / 5 );
	sStart.pfEntry( sStart.pData );
	return ( NULL );
}

int start_thread( const char *pzName, int nPriority, void ( *pfEntry )( void * ), void *pData )
{
	ThreadStart_s *psStart = new( std::nothrow ) ThreadStart_s;
	pthread_attr_t sAttr;
	pthread_t hThread;
	int nError;

	if( psStart == NULL )
	{
		return ( -1 );
	}
	strncpy( psStart->zName, pzName, sizeof( psStart->zName ) - 1 );
	psStart->zName[sizeof( psStart->zName ) - 1] = '\0';
	psStart->nPriority = nPriority;
	psStart->pfEntry = pfEntry;
	psStart->pData = pData;

	pthread_attr_init( &sAttr );
	pthread_attr_setdetachstate( &sAttr, PTHREAD_CREATE_DETACHED );
	nError = pthread_create( &hThread, &sAttr, thread_entry, psStart );
	pthread_attr_destroy( &sAttr );
	if( nError != 0 )
	{
		delete psStart;
		return ( -1 );
	}
	return ( 0 );
}

void name_thread( const char *pzName )
{
	char zName[16];

	strncpy( zName, pzName, sizeof( zName ) - 1 );
	zName[sizeof( zName ) - 1] = '\0';
	pthread_setname_np( pthread_self(), zName );
}
