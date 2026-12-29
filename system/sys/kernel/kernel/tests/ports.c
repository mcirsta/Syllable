/* Syllable's own calls for message ports and areas, from the C library
 * (<syllable/msgport.h>, <syllable/areas.h>), within a process and between
 * two. Runs on our own image.
 */
#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/time.h>
#include <sys/wait.h>
#include <unistd.h>

#include <syllable/areas.h>
#include <syllable/msgport.h>
#include "access_fault.h"

#define PAGE 4096

static port_id g_hNextServer;

static void next_server( int nSignal )
{
	set_app_server_port( g_hNextServer );
}

static int denied( area_id hArea )
{
	AreaInfo_s sInfo;

	return get_area_info( hArea, &sInfo ) < 0 && errno == EACCES &&
		clone_area( "private", NULL, AREA_READ, AREA_NO_LOCK, hArea ) < 0 && errno == EACCES &&
		grant_area( hArea, getpid(), AREA_READ ) < 0 && errno == EACCES;
}

int main( int argc, char **argv )
{
	struct itimerval sSoon = { { 0, 0 }, { 0, 100000 } };
	port_id hPort, hReply;
	area_id hArea, hClone;
	port_info sPort;
	AreaInfo_s sArea;
	uint32_t nCode;
	char zBuffer[64];
	char *pBase = NULL, *pClone = NULL;
	int nStatus;
	pid_t hChild;
	void **ppShared;

	if ( argc == 2 )
		return !denied( atoi( argv[1] ) );

	/* a port, a message to it and back */
	hPort = create_port( "test port", DEFAULT_PORT_SIZE );
	if ( hPort < 0 )
	{
		printf( "create_port: %s\n", strerror( errno ) );
		return 1;
	}
	if ( send_msg( hPort, 42, "hello", 6 ) < 0 )
	{
		printf( "send_msg: %s\n", strerror( errno ) );
		return 1;
	}
	printf( "next message %zu bytes\n", get_msg_size( hPort ) );
	if ( get_msg( hPort, &nCode, zBuffer, sizeof( zBuffer ) ) < 0 )
	{
		printf( "get_msg: %s\n", strerror( errno ) );
		return 1;
	}
	printf( "message %u \"%s\"\n", nCode, zBuffer );
	if ( get_msg_x( hPort, &nCode, zBuffer, sizeof( zBuffer ), 100000 ) < 0 )
	{
		printf( "empty port: %s\n", errno == ETIME ? "timed out" : strerror( errno ) );
	}
	if ( get_port_info( hPort, &sPort ) < 0 )
	{
		printf( "get_port_info: %s\n", strerror( errno ) );
		return 1;
	}
	printf( "port \"%s\" holds %d, has %d\n", sPort.pi_name, sPort.pi_max_count, sPort.pi_cur_count );
	if ( sPort.pi_owner != getpid() )
		return 1;
	if ( find_port( "test port" ) < 0 )
	{
		printf( "private port not found: %s\n", errno == ENOENT ? "ENOENT" : strerror( errno ) );
	}
	make_port_public( hPort );
	printf( "public port found %d\n", find_port( "test port" ) == hPort );

	/* an area, and the same pages again in this process */
	hArea = create_area( "test area", ( void ** )&pBase, 3 * PAGE, AREA_READ | AREA_WRITE, AREA_NO_LOCK );
	if ( hArea < 0 )
	{
		printf( "create_area: %s\n", strerror( errno ) );
		return 1;
	}
	strcpy( pBase + 2 * PAGE, "in the third page" );
	if ( get_area_info( hArea, &sArea ) < 0 )
	{
		printf( "get_area_info: %s\n", strerror( errno ) );
		return 1;
	}
	printf( "area of %zu bytes, at its address %d\n", sArea.nSize, sArea.pAddress == pBase );
	hClone = clone_area( "test clone", ( void ** )&pClone, AREA_READ | AREA_WRITE, AREA_NO_LOCK, hArea );
	if ( hClone < 0 )
	{
		printf( "clone_area: %s\n", strerror( errno ) );
		return 1;
	}
	printf( "clone elsewhere %d, reads \"%s\"\n", pClone != pBase, pClone + 2 * PAGE );
	strcpy( pClone, "written in the clone" );
	printf( "area reads \"%s\"\n", pBase );
	delete_area( hClone );

	/* init_areas() installs the kernel's first megabyte as area 0. */
	if ( !denied( 0 ) || clone_area( "kernel", NULL, 0x08, AREA_NO_LOCK, hArea ) >= 0 ||
	     errno != EINVAL || grant_area( hArea, -1, AREA_READ ) >= 0 || errno != ESRCH )
		return 1;
	printf( "kernel area and invalid recipient refused\n" );

	/* another process finds the port, clones the area and answers */
	hReply = create_port( "test reply", DEFAULT_PORT_SIZE );
	hChild = fork();
	if ( hChild == 0 )
	{
		port_id hFound = find_port( "test port" );
		char *pChild = NULL;
		area_id hChildArea;

		if ( geteuid() != 0 || !denied( hArea ) || delete_area( hArea ) >= 0 ||
		     remap_area( hArea, NULL ) >= 0 || errno != EACCES || setuid( 1000 ) != 0 ||
		     geteuid() != 1000 || !denied( hArea ) )
			_exit( 1 );
		send_msg( hFound, 2, NULL, 0 );
		if ( get_msg( hReply, &nCode, &hArea, sizeof( hArea ) ) < 0 )
		{
			_exit( 2 );
		}
		/* Read permission alone, then a wider grant from the owner. */
		if ( clone_area( "too much", NULL, AREA_READ | AREA_WRITE, AREA_NO_LOCK, hArea ) >= 0 || errno != EACCES ||
		     clone_area( "execute", NULL, AREA_READ | AREA_EXEC, AREA_NO_LOCK, hArea ) >= 0 || errno != EACCES )
			_exit( 7 );
		char *pRead = NULL;
		area_id hRead = clone_area( "reader", ( void ** )&pRead, AREA_READ, AREA_NO_LOCK, hArea );
		if ( hRead < 0 || strcmp( pRead, "written in the clone" ) != 0 ||
		     !access_denied( pRead, 1 ) || !access_denied( pRead + PAGE, 1 ) ||
		     get_area_info( hRead, &sArea ) < 0 || ( sArea.nProtection & AREA_FULL_ACCESS ) != AREA_READ ||
		     clone_area( "upgrade", NULL, AREA_READ | AREA_WRITE, AREA_NO_LOCK, hRead ) >= 0 || errno != EACCES )
			_exit( 8 );
		send_msg( hFound, 3, NULL, 0 );
		if ( get_msg( hReply, &nCode, NULL, 0 ) < 0 )
			_exit( 9 );
		hChildArea = clone_area( "child clone", ( void ** )&pChild, AREA_READ | AREA_WRITE, AREA_NO_LOCK, hArea );
		if ( hChildArea < 0 || get_area_info( hArea, &sArea ) < 0 || sArea.nSize != 3 * PAGE ||
		     grant_area( hArea, getppid(), AREA_READ ) >= 0 || errno != EACCES ||
		     grant_area( hChildArea, getppid(), AREA_READ ) >= 0 || errno != EACCES )
		{
			_exit( 3 );
		}
		char *pSecond = NULL;
		if ( clone_area( "second reader", ( void ** )&pSecond, AREA_READ, AREA_NO_LOCK, hArea ) < 0 ||
		     !access_denied( pSecond, 1 ) )
			_exit( 11 );
		send_msg( hFound, 5, NULL, 0 );
		if ( get_msg( hReply, &nCode, NULL, 0 ) < 0 ||
		     clone_area( "after narrowing", NULL, AREA_READ | AREA_WRITE, AREA_NO_LOCK, hArea ) >= 0 || errno != EACCES )
			_exit( 12 );
		strcpy( pChild + PAGE, "from the child" );
		if ( strcmp( pRead + PAGE, "from the child" ) != 0 || !access_denied( pRead + PAGE, 1 ) ||
		     get_area_info( hRead, &sArea ) < 0 || ( sArea.nProtection & AREA_WRITE ) )
			_exit( 10 );
		send_msg( hFound, 7, pChild + 2 * PAGE, strlen( pChild + 2 * PAGE ) + 1 );
		pid_t hOther = fork();
		if ( hOther == 0 )
			_exit( !denied( hArea ) );
		if ( hOther < 0 || waitpid( hOther, &nStatus, 0 ) < 0 || nStatus != 0 )
			_exit( 4 );
		snprintf( zBuffer, sizeof( zBuffer ), "%d", hArea );
		execl( "/test/ports", "ports", zBuffer, ( char * )NULL );
		_exit( 5 );
	}
	if ( hChild < 0 || get_msg_x( hPort, &nCode, NULL, 0, 5000000 ) < 0 || nCode != 2 ||
	     grant_area( hArea, hChild, AREA_FULL_ACCESS ) >= 0 || errno != EACCES ||
	     grant_area( hArea, hChild, AREA_NONE ) >= 0 || errno != EINVAL ||
	     grant_area( hArea, hChild, AREA_READ ) < 0 || grant_area( hArea, hChild, AREA_READ ) < 0 )
		return 1;
	printf( "private area refused for root and user, granted twice\n" );
	send_msg( hReply, 1, &hArea, sizeof( hArea ) );
	if ( get_msg_x( hPort, &nCode, NULL, 0, 5000000 ) < 0 || nCode != 3 ||
	     grant_area( hArea, hChild, AREA_READ | AREA_WRITE ) < 0 )
		return 1;
	printf( "read-only grant checked before granting write access\n" );
	send_msg( hReply, 4, NULL, 0 );
	if ( get_msg_x( hPort, &nCode, NULL, 0, 5000000 ) < 0 || nCode != 5 ||
	     grant_area( hArea, hChild, AREA_READ ) < 0 )
		return 1;
	send_msg( hReply, 6, NULL, 0 );
	if ( get_msg_x( hPort, &nCode, zBuffer, sizeof( zBuffer ), 5000000 ) < 0 )
	{
		printf( "get_msg from the child: %s\n", strerror( errno ) );
		return 1;
	}
	if ( waitpid( hChild, &nStatus, 0 ) < 0 || nStatus != 0 ||
	     grant_area( hArea, hChild, AREA_READ | AREA_WRITE ) >= 0 || errno != ESRCH )
	{
		printf( "grant lifetime failed, status %d\n", nStatus );
		return 1;
	}
	printf( "child sent %u \"%s\", wrote \"%s\", exit %d\n", nCode, zBuffer, pBase + PAGE, WEXITSTATUS( nStatus ) );

	/* the address of a clone goes to a page that is shared with a child
	 * since the fork: the kernel has to copy the page first */
	ppShared = mmap( NULL, PAGE, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0 );
	*ppShared = NULL;
	hChild = fork();
	if ( hChild == 0 )
	{
		get_msg( hReply, &nCode, NULL, 0 );
		_exit( *ppShared != NULL );
	}
	hClone = clone_area( "test clone", ppShared, AREA_READ | AREA_WRITE, AREA_NO_LOCK, hArea );
	send_msg( hReply, 1, NULL, 0 );
	waitpid( hChild, &nStatus, 0 );
	printf( "clone after a fork reads \"%s\", exit %d\n", hClone < 0 ? strerror( errno ) : ( char * )*ppShared, WEXITSTATUS( nStatus ) );
	delete_area( hClone );
	if ( clone_area( "test clone", ( void ** )PAGE, AREA_READ | AREA_WRITE, AREA_NO_LOCK, hArea ) < 0 )
	{
		printf( "clone with a bad pointer: %s\n", errno == EFAULT ? "EFAULT" : strerror( errno ) );
	}

	/* Leave one grant for exit to remove and delete another at its source. */
	hChild = fork();
	if ( hChild == 0 )
	{
		area_id hGone;

		if ( get_msg( hReply, &nCode, &hGone, sizeof( hGone ) ) < 0 ||
		     get_area_info( hGone, &sArea ) >= 0 || errno != EINVAL ||
		     get_area_info( hArea, &sArea ) < 0 )
			_exit( 6 );
		_exit( 0 );
	}
	area_id hGone = create_area( "short lived", NULL, PAGE, AREA_READ, AREA_NO_LOCK );
	if ( hChild < 0 || hGone < 0 || grant_area( hArea, hChild, AREA_READ | AREA_WRITE ) < 0 ||
	     grant_area( hGone, hChild, AREA_READ ) < 0 || delete_area( hGone ) < 0 ||
	     send_msg( hReply, 3, &hGone, sizeof( hGone ) ) < 0 ||
	     waitpid( hChild, &nStatus, 0 ) < 0 || nStatus != 0 ||
	     delete_area( hArea ) < 0 || get_area_info( hArea, &sArea ) >= 0 || errno != EINVAL )
		return 1;
	printf( "grants cleaned up on deletion and exit\n" );
	delete_port( hReply );
	delete_port( hPort );
	if ( send_msg( hPort, 1, NULL, 0 ) < 0 )
	{
		printf( "deleted port: %s\n", errno == EINVAL ? "EINVAL" : strerror( errno ) );
	}

	/* the application server's port is forgotten with the port: who asks
	 * for it then waits for the next server, here the signal handler */
	hPort = create_port( "test server", DEFAULT_PORT_SIZE );
	g_hNextServer = create_port( "test next server", DEFAULT_PORT_SIZE );
	set_app_server_port( hPort );
	printf( "server found %d\n", get_app_server_port() == hPort );
	delete_port( hPort );
	signal( SIGALRM, next_server );
	setitimer( ITIMER_REAL, &sSoon, NULL );
	printf( "next server found %d\n", get_app_server_port() == g_hNextServer );
	delete_port( g_hNextServer );
	return 0;
}
