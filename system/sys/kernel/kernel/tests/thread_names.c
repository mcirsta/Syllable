/* Linux's calls for the name and the priority of a thread: prctl(),
 * pthread_setname_np(), setpriority() and getpriority(), which take the place
 * of the old interface's rename_thread() and set_thread_priority(). The
 * kernel's view is read back with get_thread_info(). Runs on our own image.
 */
#define _GNU_SOURCE
#include <errno.h>
#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <sys/prctl.h>
#include <sys/resource.h>
#include <unistd.h>

#include <syllable/threads.h>

static pthread_t g_hMain;

static void *other( void *pArg )
{
	thread_info sInfo;

	/* a thread names itself; musl does that with prctl() */
	pthread_setname_np( pthread_self(), "worker" );
	get_thread_info( gettid(), &sInfo );
	printf( "worker named \"%s\"\n", sInfo.ti_thread_name );
	/* another thread's name needs /proc, which there is not */
	printf( "naming another thread: %s\n", pthread_setname_np( g_hMain, "x" ) == 0 ? "done" : "fails" );
	return NULL;
}

int main( void )
{
	thread_info sInfo;
	char zName[16];
	pthread_t hThread;
	int nNice;

	g_hMain = pthread_self();
	prctl( PR_SET_NAME, "a name longer than fifteen" );
	memset( zName, 0, sizeof( zName ) );
	prctl( PR_GET_NAME, zName );
	get_thread_info( gettid(), &sInfo );
	printf( "name \"%s\", kernel \"%s\"\n", zName, sInfo.ti_thread_name );
	printf( "unknown prctl: %s\n", prctl( 12345, 0 ) < 0 && errno == EINVAL ? "EINVAL" : "accepted" );

	pthread_create( &hThread, NULL, other, NULL );
	pthread_join( hThread, NULL );

	/* nice values and Syllable's priorities */
	errno = 0;
	nNice = getpriority( PRIO_PROCESS, 0 );
	printf( "nice %d, errno %d\n", nNice, errno );
	for ( int i = 0; i < 4; ++i )
	{
		static const int anNice[] = { -10, 19, -20, 0 };

		setpriority( PRIO_PROCESS, 0, anNice[i] );
		get_thread_info( gettid(), &sInfo );
		printf( "nice %d: getpriority %d, priority %d\n", anNice[i], getpriority( PRIO_PROCESS, gettid() ), sInfo.ti_priority );
	}
	printf( "no such thread: %s\n", setpriority( PRIO_PROCESS, 99999, 0 ) < 0 && errno == ESRCH ? "ESRCH" : "accepted" );
	printf( "process group: %s\n", setpriority( PRIO_PGRP, 0, 0 ) < 0 && errno == EINVAL ? "EINVAL" : "accepted" );
	return 0;
}
