/*
 * ifup and ifdown: put a network card in use with its settings in
 * /etc/network/interfaces (interfaces.h), and out of use. init has all cards
 * that are used put in use at the start; the admin service does it for a
 * card when the user has changed its settings.
 *
 *	ifup CARD	with -a all cards that the file says are used
 *	ifdown CARD
 *
 * A card that gets its address from the network has the DHCP client running
 * for it (../../apps/utils/dhcpc), which is found again by the lock that it
 * keeps. ifup does not wait for the address.
 */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <net/if.h>
#include <net/route.h>
#include <netinet/in.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <syslog.h>
#include <unistd.h>

#include "interfaces.h"

#define DHCPC		"/sbin/dhcpc"
#define STATE_DIR	"/run/network"
#define END_TIME	5		/* s that the DHCP client has to end */

static int g_nSocket;

static int fail( const char *pzCard, const char *pzWhat )
{
	syslog( LOG_ERR, "%s: %s: %s", pzCard, pzWhat, strerror( errno ) );
	return( 1 );
}

static void time_over( int nSignal )
{
}

/* Ends the DHCP client of the card, which gives the address back, and waits
 * for that */
static void end_dhcpc( const char *pzCard )
{
	struct sigaction sAction = { .sa_handler = time_over };
	struct flock sLock = { .l_type = F_WRLCK, .l_whence = SEEK_SET };
	char zPath[64];
	int nFile;

	snprintf( zPath, sizeof( zPath ), STATE_DIR "/%s.lock", pzCard );
	nFile = open( zPath, O_RDWR | O_CLOEXEC );
	if ( nFile < 0 )
	{
		return;
	}
	if ( fcntl( nFile, F_GETLK, &sLock ) == 0 && sLock.l_type != F_UNLCK )
	{
		const pid_t hClient = sLock.l_pid;

		sigaction( SIGALRM, &sAction, NULL );
		kill( hClient, SIGTERM );
		alarm( END_TIME );
		sLock.l_type = F_WRLCK;
		sLock.l_start = 0;
		sLock.l_len = 0;
		if ( fcntl( nFile, F_SETLKW, &sLock ) < 0 )
		{
			fail( pzCard, "the DHCP client does not end" );
			kill( hClient, SIGKILL );
			snprintf( zPath, sizeof( zPath ), STATE_DIR "/%s", pzCard );
			unlink( zPath );
		}
		alarm( 0 );
	}
	close( nFile );
}

static int start_dhcpc( const char *pzCard )
{
	int nStatus = 1;
	pid_t hChild = fork();

	if ( hChild == 0 )
	{
		execl( DHCPC, DHCPC, "-d", pzCard, ( char * )NULL );
		_exit( fail( pzCard, DHCPC ) );
	}
	if ( hChild < 0 )
	{
		return( fail( pzCard, "fork" ) );
	}
	while ( waitpid( hChild, &nStatus, 0 ) < 0 && errno == EINTR )
	{
	}
	return( nStatus != 0 );
}

static struct ifreq make_request( const char *pzCard, struct in_addr sAddress )
{
	struct ifreq sRequest;
	struct sockaddr_in *psAddress = ( struct sockaddr_in * )&sRequest.ifr_addr;

	memset( &sRequest, 0, sizeof( sRequest ) );
	snprintf( sRequest.ifr_name, sizeof( sRequest.ifr_name ), "%s", pzCard );
	psAddress->sin_family = AF_INET;
	psAddress->sin_addr = sAddress;
	return( sRequest );
}

static int set_address( const char *pzCard, struct in_addr sAddress, struct in_addr sMask )
{
	struct ifreq sRequest = make_request( pzCard, sAddress );

	if ( ioctl( g_nSocket, SIOCSIFADDR, &sRequest ) < 0 )
	{
		return( fail( pzCard, "setting the address" ) );
	}
	sRequest = make_request( pzCard, sMask );
	return( ( ioctl( g_nSocket, SIOCSIFNETMASK, &sRequest ) < 0 ) ? fail( pzCard, "setting the network mask" ) : 0 );
}

static int set_up( const char *pzCard, int bUp )
{
	const struct in_addr sNone = { INADDR_ANY };
	struct ifreq sRequest = make_request( pzCard, sNone );

	if ( ioctl( g_nSocket, SIOCGIFFLAGS, &sRequest ) < 0 )
	{
		return( fail( pzCard, "the card" ) );
	}
	if ( ( ( sRequest.ifr_flags & IFF_UP ) != 0 ) == bUp )
	{
		return( 0 );
	}
	sRequest.ifr_flags ^= IFF_UP;
	return( ( ioctl( g_nSocket, SIOCSIFFLAGS, &sRequest ) < 0 ) ? fail( pzCard, "switching the card" ) : 0 );
}

static int change_route( unsigned long nRequest, struct in_addr sGateway )
{
	struct rtentry sRoute;
	struct sockaddr_in *psGateway = ( struct sockaddr_in * )&sRoute.rt_gateway;

	memset( &sRoute, 0, sizeof( sRoute ) );
	sRoute.rt_dst.sa_family = AF_INET;
	sRoute.rt_genmask.sa_family = AF_INET;
	psGateway->sin_family = AF_INET;
	psGateway->sin_addr = sGateway;
	sRoute.rt_flags = RTF_UP | RTF_GATEWAY;
	return( ioctl( g_nSocket, nRequest, &sRoute ) );
}

static int bring_down( const struct card_settings *psCard )
{
	const struct in_addr sNone = { INADDR_ANY };
	/* as the kernel has it at the start: with 0.0.0.0 all addresses would
	 * seem to be on this card */
	const struct in_addr sNoMask = { INADDR_BROADCAST };
	const char *pzCard = psCard->c_zName;
	struct ifreq sAddress = make_request( pzCard, sNone );

	end_dhcpc( pzCard );
	/* the DHCP client has taken its gateway away itself */
	if ( !psCard->c_bDhcp && psCard->c_sGateway.s_addr != 0 && ioctl( g_nSocket, SIOCGIFADDR, &sAddress ) == 0 &&
	     ( ( struct sockaddr_in * )&sAddress.ifr_addr )->sin_addr.s_addr == psCard->c_sAddress.s_addr &&
	     change_route( SIOCDELRT, psCard->c_sGateway ) < 0 && errno != ENOENT )
	{
		fail( pzCard, "removing the gateway" );
	}
	return( set_address( pzCard, sNone, sNoMask ) | set_up( pzCard, 0 ) );
}

static int bring_up( const struct card_settings *psCard )
{
	const char *pzCard = psCard->c_zName;

	end_dhcpc( pzCard );
	if ( psCard->c_bDhcp )
	{
		return( start_dhcpc( pzCard ) );
	}
	if ( check_card( psCard ) != 0 )
	{
		syslog( LOG_ERR, "%s: the address in %s cannot be used", pzCard, INTERFACES );
		return( 1 );
	}
	if ( set_up( pzCard, 1 ) != 0 || set_address( pzCard, psCard->c_sAddress, psCard->c_sMask ) != 0 )
	{
		return( 1 );
	}
	return( ( psCard->c_sGateway.s_addr != 0 && change_route( SIOCADDRT, psCard->c_sGateway ) < 0 ) ? fail( pzCard, "adding the gateway" ) : 0 );
}

int main( int argc, char **argv )
{
	const char *pzName = strrchr( argv[0], '/' );
	struct card_settings sCard;
	char zCard[IFNAMSIZ];
	int nResult = 0;
	int bUp;
	int i;

	pzName = ( pzName == NULL ) ? argv[0] : pzName + 1;
	bUp = strcmp( pzName, "ifdown" ) != 0;
	if ( argc != 2 || ( !bUp && strcmp( argv[1], "-a" ) == 0 ) )
	{
		fprintf( stderr, bUp ? "usage: ifup -a | CARD\n" : "usage: ifdown CARD\n" );
		return( 2 );
	}
	openlog( pzName, LOG_PERROR, LOG_DAEMON );
	mkdir( STATE_DIR, 0755 );
	g_nSocket = socket( AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0 );
	if ( g_nSocket < 0 )
	{
		return( fail( argv[1], "socket" ) );
	}
	if ( strcmp( argv[1], "-a" ) != 0 )
	{
		if ( if_nametoindex( argv[1] ) == 0 )
		{
			return( fail( argv[1], "the card" ) );
		}
		read_card( argv[1], &sCard );
		return( bUp ? bring_up( &sCard ) : bring_down( &sCard ) );
	}
	for ( i = 0; get_used_card( i, zCard ); ++i )
	{
		/* a card that is in the file may have been taken out of the computer */
		if ( if_nametoindex( zCard ) != 0 )
		{
			read_card( zCard, &sCard );
			nResult |= bring_up( &sCard );
		}
	}
	return( nResult );
}
