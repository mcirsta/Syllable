/* Syllable's own calls for message ports and areas, from the C library
 * (<syllable/msgport.h>, <syllable/areas.h>), within a process and between
 * two. Runs on our own image.
 */
#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/time.h>
#include <sys/wait.h>
#include <unistd.h>

#include <syllable/areas.h>
#include <syllable/msgport.h>

#define PAGE 4096

static port_id g_hNextServer;

static void next_server( int nSignal )
{
	set_app_server_port( g_hNextServer );
}

int main( void )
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

	/* another process finds the port, clones the area and answers */
	hReply = create_port( "test reply", DEFAULT_PORT_SIZE );
	hChild = fork();
	if ( hChild == 0 )
	{
		port_id hFound = find_port( "test port" );
		char *pChild = NULL;
		area_id hChildArea;

		if ( get_msg( hReply, &nCode, &hArea, sizeof( hArea ) ) < 0 )
		{
			_exit( 2 );
		}
		hChildArea = clone_area( "child clone", ( void ** )&pChild, AREA_READ | AREA_WRITE, AREA_NO_LOCK, hArea );
		if ( hFound < 0 || hChildArea < 0 )
		{
			_exit( 3 );
		}
		strcpy( pChild + PAGE, "from the child" );
		send_msg( hFound, 7, pChild + 2 * PAGE, strlen( pChild + 2 * PAGE ) + 1 );
		_exit( 0 );
	}
	send_msg( hReply, 1, &hArea, sizeof( hArea ) );
	if ( get_msg( hPort, &nCode, zBuffer, sizeof( zBuffer ) ) < 0 )
	{
		printf( "get_msg from the child: %s\n", strerror( errno ) );
		return 1;
	}
	waitpid( hChild, &nStatus, 0 );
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

	delete_area( hArea );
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
