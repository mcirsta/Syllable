/*
 * Run by udp_cards_test, with eth0 and eth1 on one QEMU hub: two sockets
 * on port 68, each tied to a card with SO_BINDTODEVICE, as dhcpc has one
 * for each card. A broadcast sent out of one card comes in on the other,
 * and only the socket tied to that card gets it (kernel/net/udp.c).
 */
#include <errno.h>
#include <netinet/in.h>
#include <stdio.h>
#include <string.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <unistd.h>

static int open_card( const char *pzCard, int nPort )
{
	struct sockaddr_in sAddr;
	int nOn = 1;
	int nSocket = socket( AF_INET, SOCK_DGRAM, 0 );

	if ( setsockopt( nSocket, SOL_SOCKET, SO_BINDTODEVICE, pzCard, strlen( pzCard ) + 1 ) < 0 ||
	     setsockopt( nSocket, SOL_SOCKET, SO_BROADCAST, &nOn, sizeof( nOn ) ) < 0 )
	{
		printf( "setsockopt %s: %s\n", pzCard, strerror( errno ) );
		return -1;
	}
	memset( &sAddr, 0, sizeof( sAddr ) );
	sAddr.sin_family = AF_INET;
	sAddr.sin_port = htons( nPort );
	if ( bind( nSocket, ( struct sockaddr * )&sAddr, sizeof( sAddr ) ) < 0 )
	{
		printf( "bind %s:%d: %s\n", pzCard, nPort, strerror( errno ) );
		return -1;
	}
	printf( "bind %s:%d: ok\n", pzCard, nPort );
	return nSocket;
}

/* a broadcast to port 68 out of a card, and which socket gets it */
static void send_out( int nFrom, const char *pzCard, int anSocket[2] )
{
	struct sockaddr_in sTo;
	struct timeval sWait = { 5, 0 };
	char zText[64];
	char acGot[64];
	fd_set sSet;
	int nGot;
	int i;

	memset( &sTo, 0, sizeof( sTo ) );
	sTo.sin_family = AF_INET;
	sTo.sin_port = htons( 68 );
	sTo.sin_addr.s_addr = htonl( INADDR_BROADCAST );
	snprintf( zText, sizeof( zText ), "out of %s", pzCard );
	if ( sendto( nFrom, zText, strlen( zText ), 0, ( struct sockaddr * )&sTo, sizeof( sTo ) ) < 0 )
	{
		printf( "send %s: %s\n", zText, strerror( errno ) );
		return;
	}
	FD_ZERO( &sSet );
	FD_SET( anSocket[0], &sSet );
	FD_SET( anSocket[1], &sSet );
	if ( select( ( anSocket[0] > anSocket[1] ? anSocket[0] : anSocket[1] ) + 1, &sSet, NULL, NULL, &sWait ) <= 0 )
	{
		printf( "%s: nobody got it\n", zText );
		return;
	}
	for ( i = 0; i < 2; i++ )
	{
		if ( FD_ISSET( anSocket[i], &sSet ) )
		{
			nGot = recv( anSocket[i], acGot, sizeof( acGot ) - 1, 0 );
			acGot[nGot < 0 ? 0 : nGot] = 0;
			printf( "the socket of eth%d got: %s\n", i, acGot );
		}
	}
}

int main( void )
{
	int anSocket[2];
	int anFrom[2];

	anSocket[0] = open_card( "eth0", 68 );
	anSocket[1] = open_card( "eth1", 68 );
	anFrom[0] = open_card( "eth0", 67 );
	anFrom[1] = open_card( "eth1", 67 );
	if ( anSocket[0] < 0 || anSocket[1] < 0 || anFrom[0] < 0 || anFrom[1] < 0 )
	{
		return 1;
	}
	send_out( anFrom[0], "eth0", anSocket );
	send_out( anFrom[1], "eth1", anSocket );
	return 0;
}
