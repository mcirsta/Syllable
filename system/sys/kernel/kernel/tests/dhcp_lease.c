/*
 * For dhcp_lease_test: starts dhcpc on eth0, whose other end is
 * dhcp_server.py on the host, and prints each state that dhcpc writes to
 * /run/network/eth0 with the address and the network mask that the card has
 * then, and the name servers. After the second address it ends dhcpc as
 * ifdown does: it finds it by its lock and waits for that.
 */
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <net/if.h>
#include <netinet/in.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

#define STATUS	"/run/network/eth0"

static const char *get_address( unsigned long nRequest )
{
	static char azText[2][INET_ADDRSTRLEN];
	static int nText;
	struct ifreq sRequest;
	int nSocket = socket( AF_INET, SOCK_DGRAM, 0 );

	memset( &sRequest, 0, sizeof( sRequest ) );
	strcpy( sRequest.ifr_name, "eth0" );
	if ( ioctl( nSocket, nRequest, &sRequest ) < 0 )
	{
		printf( "ioctl: %s\n", strerror( errno ) );
	}
	close( nSocket );
	nText = !nText;
	return( inet_ntop( AF_INET, &( ( struct sockaddr_in * )&sRequest.ifr_addr )->sin_addr, azText[nText], INET_ADDRSTRLEN ) );
}

static void read_file( const char *pzPath, char *pzText, size_t nSize )
{
	int nFile = open( pzPath, O_RDONLY );
	ssize_t nRead = ( nFile < 0 ) ? 0 : read( nFile, pzText, nSize - 1 );

	pzText[nRead < 0 ? 0 : nRead] = '\0';
	if ( nFile >= 0 )
	{
		close( nFile );
	}
}

static void show( const char *pzStatus )
{
	char zNames[256];

	read_file( "/etc/resolv.conf", zNames, sizeof( zNames ) );
	printf( "%s: %s %s\n%s", pzStatus, get_address( SIOCGIFADDR ), get_address( SIOCGIFNETMASK ), zNames );
}

int main( void )
{
	struct flock sLock = { .l_type = F_WRLCK, .l_whence = SEEK_SET };
	const time_t nEnd = time( NULL ) + 90;
	char zOld[32] = "";
	char zStatus[32];
	int nBound = 0;
	int nLock;

	setvbuf( stdout, NULL, _IONBF, 0 );
	printf( "dhcpc: %d\n", system( "/sbin/dhcpc -d eth0" ) );
	while ( nBound < 2 && time( NULL ) < nEnd )
	{
		read_file( STATUS, zStatus, sizeof( zStatus ) );
		zStatus[strcspn( zStatus, "\n" )] = '\0';
		if ( strcmp( zStatus, zOld ) != 0 )
		{
			strcpy( zOld, zStatus );
			show( zStatus );
			nBound += strcmp( zStatus, "bound" ) == 0;
		}
		usleep( 50000 );
	}
	printf( "a second one: %d\n", system( "/sbin/dhcpc -d eth0 2> /dev/null" ) != 0 );
	nLock = open( STATUS ".lock", O_RDWR );
	if ( nLock < 0 || fcntl( nLock, F_GETLK, &sLock ) < 0 || sLock.l_type != F_WRLCK )
	{
		printf( "the lock: %s, type %d\n", strerror( errno ), sLock.l_type );
		return( 1 );
	}
	kill( sLock.l_pid, SIGTERM );
	sLock.l_type = F_WRLCK;
	sLock.l_start = 0;
	sLock.l_len = 0;
	if ( fcntl( nLock, F_SETLKW, &sLock ) < 0 )
	{
		printf( "waiting: %s\n", strerror( errno ) );
	}
	show( access( STATUS, F_OK ) < 0 ? "ended" : "ended, with a state" );
	return( 0 );
}
