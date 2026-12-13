/*
 * Run by devfs_test: devfs's own directory operations at the same time as
 * a driver's (kernel/vfs/dev.c). Opening /dev/test/churn/ctl loads the
 * driver devfs_churn (kernel/tests/devfs_churn.c), which then makes and
 * deletes the nodes n0 to n3 in /dev/test/churn for 3 seconds. Meanwhile,
 * for 2 seconds, one thread here makes and removes directories in the same
 * directory, one lists it and one opens and closes the nodes as they come
 * and go. A change that is lost shows as a mkdir or rmdir that fails, or
 * as a name left over at the end, when only ctl may be there; a node used
 * after it was freed shows in the Debug kernel's KASAN.
 */
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define NAMES	4

static struct timespec g_sEnd;
static int g_nErrors;

static int running( void )
{
	struct timespec sNow;

	clock_gettime( CLOCK_MONOTONIC, &sNow );
	return ( sNow.tv_sec < g_sEnd.tv_sec || ( sNow.tv_sec == g_sEnd.tv_sec && sNow.tv_nsec < g_sEnd.tv_nsec ) );
}

static void error( const char *pzWhat, const char *pzPath )
{
	if ( __sync_fetch_and_add( &g_nErrors, 1 ) < 10 )
	{
		printf( "%s %s: %s\n", pzWhat, pzPath, strerror( errno ) );
	}
}

static void *make_dirs( void *pData )
{
	char zPath[64];
	int i;

	for ( i = 0; running(); i++ )
	{
		snprintf( zPath, sizeof( zPath ), "/dev/test/churn/d%d", i % NAMES );
		if ( mkdir( zPath, 0777 ) < 0 )
		{
			error( "mkdir", zPath );
		}
		else if ( rmdir( zPath ) < 0 )
		{
			error( "rmdir", zPath );
		}
	}
	return ( NULL );
}

static void *list_dir( void *pData )
{
	DIR *psDir;

	while ( running() )
	{
		if ( ( psDir = opendir( "/dev/test/churn" ) ) == NULL )
		{
			error( "opendir", "/dev/test/churn" );
			continue;
		}
		while ( readdir( psDir ) != NULL )
		{
		}
		closedir( psDir );
	}
	return ( NULL );
}

static void *open_nodes( void *pData )
{
	char zPath[64];
	int nFile;
	int i;

	for ( i = 0; running(); i++ )
	{
		snprintf( zPath, sizeof( zPath ), "/dev/test/churn/n%d", i % NAMES );
		if ( ( nFile = open( zPath, O_RDWR ) ) >= 0 )
		{
			close( nFile );
		}
		else if ( errno != ENOENT )
		{
			error( "open", zPath );
		}
	}
	return ( NULL );
}

int main( void )
{
	struct timespec sChurnDone = { 1, 500000000 };
	pthread_t ahThreads[3];
	struct dirent *psEntry;
	DIR *psDir;
	int nLeft = 0;
	int nFile;
	int i;

	nFile = open( "/dev/test/churn/ctl", O_RDWR );
	printf( "/dev/test/churn/ctl: %s\n", nFile >= 0 ? "ok" : strerror( errno ) );
	if ( nFile < 0 )
	{
		return ( 1 );
	}

	clock_gettime( CLOCK_MONOTONIC, &g_sEnd );
	g_sEnd.tv_sec += 2;
	pthread_create( &ahThreads[0], NULL, make_dirs, NULL );
	pthread_create( &ahThreads[1], NULL, list_dir, NULL );
	pthread_create( &ahThreads[2], NULL, open_nodes, NULL );
	for ( i = 0; i < 3; i++ )
	{
		pthread_join( ahThreads[i], NULL );
	}
	printf( "made, removed, listed and opened: %s\n", g_nErrors == 0 ? "ok" : "errors" );

	/* the driver's thread runs a second longer */
	nanosleep( &sChurnDone, NULL );
	if ( ( psDir = opendir( "/dev/test/churn" ) ) != NULL )
	{
		while ( ( psEntry = readdir( psDir ) ) != NULL )
		{
			if ( strcmp( psEntry->d_name, "." ) != 0 && strcmp( psEntry->d_name, ".." ) != 0 && strcmp( psEntry->d_name, "ctl" ) != 0 )
			{
				printf( "left over: %s\n", psEntry->d_name );
				nLeft++;
			}
		}
		closedir( psDir );
	}
	printf( "left over: %s\n", nLeft == 0 ? "none" : "some" );
	close( nFile );
	return ( 0 );
}
