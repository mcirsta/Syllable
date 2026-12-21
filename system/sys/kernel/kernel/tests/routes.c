/*
 * Run by routes_test: routes routes add|del DEST MASK GATEWAY adds or
 * deletes a route with SIOCADDRT or SIOCDELRT (kernel/net/route.c), a
 * gateway of 0.0.0.0 being none.
 */
#include <arpa/inet.h>
#include <errno.h>
#include <net/route.h>
#include <netinet/in.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/socket.h>

static void set_address( struct sockaddr *psAddr, const char *pzAddr )
{
	struct sockaddr_in *psIn = ( struct sockaddr_in * )psAddr;

	psIn->sin_family = AF_INET;
	inet_aton( pzAddr, &psIn->sin_addr );
}

int main( int argc, char **argv )
{
	struct rtentry sRoute;
	int nSocket;
	int nResult;

	if ( argc != 5 )
	{
		return 2;
	}
	memset( &sRoute, 0, sizeof( sRoute ) );
	set_address( &sRoute.rt_dst, argv[2] );
	set_address( &sRoute.rt_genmask, argv[3] );
	set_address( &sRoute.rt_gateway, argv[4] );
	sRoute.rt_flags = RTF_UP | ( strcmp( argv[4], "0.0.0.0" ) != 0 ? RTF_GATEWAY : 0 );
	nSocket = socket( AF_INET, SOCK_DGRAM, 0 );
	nResult = ioctl( nSocket, strcmp( argv[1], "add" ) == 0 ? SIOCADDRT : SIOCDELRT, &sRoute );
	printf( "%s %s/%s via %s: %s\n", argv[1], argv[2], argv[3], argv[4], nResult == 0 ? "ok" : strerror( errno ) );
	return 0;
}
