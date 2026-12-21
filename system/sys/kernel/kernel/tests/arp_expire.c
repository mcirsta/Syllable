/*
 * Run by arp_expire_test: datagrams to a neighbour whose hardware address
 * is not known yet, and at once the card's address taken away, which drops
 * the card's ARP entries (kernel/net/arp.c arp_expire_interface()) while
 * arp_answer.py answers the ARP request that the datagrams sent.
 */
#include <arpa/inet.h>
#include <errno.h>
#include <net/if.h>
#include <netinet/in.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/socket.h>

#define ROUNDS 100
#define NEIGHBOURS 40

static int set_address( int nSocket, const char *pzAddr )
{
	struct ifreq sReq;
	struct sockaddr_in *psAddr = ( struct sockaddr_in * )&sReq.ifr_addr;

	memset( &sReq, 0, sizeof( sReq ) );
	strcpy( sReq.ifr_name, "eth0" );
	psAddr->sin_family = AF_INET;
	inet_aton( pzAddr, &psAddr->sin_addr );
	return ioctl( nSocket, SIOCSIFADDR, &sReq );
}

int main( void )
{
	struct sockaddr_in sTo;
	int nSocket = socket( AF_INET, SOCK_DGRAM, 0 );
	int nFailed = 0;
	int nSent = 0;
	int i, j;

	memset( &sTo, 0, sizeof( sTo ) );
	sTo.sin_family = AF_INET;
	sTo.sin_port = htons( 9 );
	for ( i = 0; i < ROUNDS; i++ )
	{
		if ( set_address( nSocket, "10.0.3.15" ) < 0 )
		{
			nFailed++;
		}
		/* many neighbours, each with an ARP request and a queue, so
		   that answers come in while the entries are dropped */
		for ( j = 0; j < NEIGHBOURS * 2; j++ )
		{
			sTo.sin_addr.s_addr = htonl( 0x0a000300 | ( 16 + j % NEIGHBOURS ) );
			if ( sendto( nSocket, "x", 1, 0, ( struct sockaddr * )&sTo, sizeof( sTo ) ) == 1 )
			{
				nSent++;
			}
		}
		if ( set_address( nSocket, "0.0.0.0" ) < 0 )
		{
			nFailed++;
		}
	}
	printf( "rounds: %d, address changes that failed: %d, datagrams sent: %s\n", ROUNDS, nFailed, nSent > 0 ? "some" : "none" );
	return 0;
}
