/*
 * dhcpc: Syllable's DHCP client (RFC 2131 and 2132). It asks the network
 * for the address of one card, gives the card what it gets, renews it in
 * time, and gives it back when it is ended with SIGTERM.
 *
 *	dhcpc [-d] CARD
 *
 * With -d it goes on in the background, and has returned when that has
 * begun, not when there is an address. It logs to the system log.
 *
 * It needs no packet socket: its UDP socket is tied to the card, which the
 * kernel then uses even without an address. The socket is open only while an
 * answer is waited for. Everything happens in one loop that sleeps until a
 * message, a signal or the next time to act.
 *
 * In /run/network it keeps two files for a card. CARD.lock is locked as long
 * as the program runs, so that ifdown (init/ifup.c) can find it and wait for
 * its end. CARD says in one word how it stands, for those who show it: they
 * can watch the directory, as the file is always made anew.
 *
 *	asking		no answer yet
 *	silent		no answer to several requests; it goes on asking
 *	bound		the card has an address
 *
 * The name servers go to /run/resolv.conf, which /etc/resolv.conf is a link
 * to unless the user has given their own.
 *
 * Copyright (C) 2002-2003, 2007 Kristian Van Der Vliet: the first dhcpc,
 * which this one replaces.
 *
 * This is free software; you can redistribute it and/or modify it
 * under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 */
#define _GNU_SOURCE
#include <arpa/inet.h>
#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <net/if.h>
#include <net/if_arp.h>
#include <net/route.h>
#include <netinet/in.h>
#include <poll.h>
#include <signal.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/random.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <syslog.h>
#include <time.h>
#include <unistd.h>

#define STATE_DIR	"/run/network"
#define RESOLV_CONF	"/run/resolv.conf"

#define SERVER_PORT	67
#define CLIENT_PORT	68
#define BOOT_REQUEST	1
#define BOOT_REPLY	2
#define FLAG_BROADCAST	0x8000		/* the answer must not go to an address we lack */
#define COOKIE		0x63825363
#define OPTIONS_SIZE	308
#define MAX_NAME_SERVERS	3	/* the C library reads no more */
#define MAX_DOMAIN	64

#define DEFAULT_LEASE	3600		/* s, when the server does not say */
#define NEVER		0xffffffffu	/* a lease without an end */
#define SHORTEST_LEASE	4		/* s; a shorter one would be renewed without a rest */
#define FIRST_WAIT	2		/* s for an answer; twice as long each time */
#define LONGEST_WAIT	64
#define SILENT_AFTER	3		/* requests */
#define MAX_REQUESTS	4		/* for one offer */
#define RENEW_WAIT	60		/* s at least between two requests to renew */

enum
{
	OPTION_PAD = 0,
	OPTION_MASK = 1,
	OPTION_ROUTERS = 3,
	OPTION_NAME_SERVERS = 6,
	OPTION_HOST_NAME = 12,
	OPTION_DOMAIN = 15,
	OPTION_ADDRESS = 50,
	OPTION_LEASE = 51,
	OPTION_TYPE = 53,
	OPTION_SERVER = 54,
	OPTION_WANTED = 55,
	OPTION_T1 = 58,
	OPTION_T2 = 59,
	OPTION_CLIENT = 61,
	OPTION_END = 255
};

enum
{
	DISCOVER = 1,
	OFFER,
	REQUEST,
	DECLINE,
	ACK,
	NAK,
	RELEASE
};

struct message
{
	uint8_t m_nOp;
	uint8_t m_nHardware;		/* ARPHRD_ETHER */
	uint8_t m_nHardwareSize;
	uint8_t m_nHops;
	uint32_t m_nId;
	uint16_t m_nSeconds;
	uint16_t m_nFlags;
	uint32_t m_nClient;		/* the address that we have */
	uint32_t m_nYours;		/* the one that we may have */
	uint32_t m_nNextServer;
	uint32_t m_nRelay;
	uint8_t m_anHardware[16];
	char m_zServer[64];
	char m_zFile[128];
	uint32_t m_nCookie;
	uint8_t m_anOptions[OPTIONS_SIZE];
};

#define HEADER_SIZE	offsetof( struct message, m_anOptions )

/* All addresses are in network byte order, as in the messages */
struct lease
{
	uint32_t l_nAddress;
	uint32_t l_nMask;
	uint32_t l_nRouter;		/* 0 without one */
	uint32_t l_anNameServers[MAX_NAME_SERVERS];
	int l_nNameServers;
	char l_zDomain[MAX_DOMAIN];
};

static enum
{
	SELECTING,		/* asks for offers */
	REQUESTING,		/* asks for the address that was offered */
	BOUND,
	RENEWING,		/* asks the server that gave the address for more time */
	REBINDING		/* asks any server for it */
} g_nState;

static const char *g_pzCard;
static uint8_t g_anHardware[6];
static int g_nSocket = -1;
static uint32_t g_nId;		/* of the exchange, as it is sent */
static uint32_t g_nServer;
static uint32_t g_nOffered;
static struct lease g_sLease;	/* l_nAddress is 0 without one */
static int g_nTries;		/* requests without an answer */
static const char *g_pzStatus = "";
/* In ms, as get_ms() gives it. g_nNextAt is when to act without a message. */
static int64_t g_nNextAt;
static int64_t g_nStartedAt;	/* the exchange */
static int64_t g_nSentAt;	/* the last request */
static int64_t g_nRebindAt;
static int64_t g_nEndAt;	/* of the lease */
static volatile sig_atomic_t g_bEnd;

static void end( int nSignal )
{
	g_bEnd = 1;
}

static int64_t get_ms( void )
{
	struct timespec sTime;

	clock_gettime( CLOCK_MONOTONIC, &sTime );
	return( ( int64_t )sTime.tv_sec * 1000 + sTime.tv_nsec / 1000000 );
}

static void say( int nPriority, const char *pzFormat, ... )
{
	char zText[256];
	va_list hArgs;

	va_start( hArgs, pzFormat );
	vsnprintf( zText, sizeof( zText ), pzFormat, hArgs );
	va_end( hArgs );
	syslog( nPriority, "%s: %s", g_pzCard, zText );
}

static const char *to_text( uint32_t nAddress, char *pzText )
{
	return( inet_ntop( AF_INET, &nAddress, pzText, INET_ADDRSTRLEN ) );
}

/* Writes a file of /run anew beside the old one and renames it, so that
 * there is always a whole one. */
static void write_file( const char *pzPath, const char *pzText )
{
	char zNew[64];
	size_t nSize = strlen( pzText );
	int nFile;

	snprintf( zNew, sizeof( zNew ), "%s.new", pzPath );
	nFile = open( zNew, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644 );
	if ( nFile < 0 || write( nFile, pzText, nSize ) != ( ssize_t )nSize || rename( zNew, pzPath ) < 0 )
	{
		say( LOG_ERR, "%s: %s", pzPath, strerror( errno ) );
	}
	if ( nFile >= 0 )
	{
		close( nFile );
	}
}

static void set_status( const char *pzStatus )
{
	char zPath[64];
	char zText[16];

	if ( strcmp( pzStatus, g_pzStatus ) == 0 )
	{
		return;
	}
	g_pzStatus = pzStatus;
	snprintf( zPath, sizeof( zPath ), STATE_DIR "/%s", g_pzCard );
	snprintf( zText, sizeof( zText ), "%s\n", pzStatus );
	write_file( zPath, zText );
}

/*
 * The card
 */

static int card_ioctl( int nSocket, unsigned long nRequest, struct ifreq *psRequest, const char *pzWhat )
{
	if ( ioctl( nSocket, nRequest, psRequest ) < 0 )
	{
		say( LOG_ERR, "%s: %s", pzWhat, strerror( errno ) );
		return( -1 );
	}
	return( 0 );
}

static struct ifreq card_request( uint32_t nAddress )
{
	struct ifreq sRequest;
	struct sockaddr_in *psAddress = ( struct sockaddr_in * )&sRequest.ifr_addr;

	memset( &sRequest, 0, sizeof( sRequest ) );
	snprintf( sRequest.ifr_name, sizeof( sRequest.ifr_name ), "%s", g_pzCard );
	psAddress->sin_family = AF_INET;
	psAddress->sin_addr.s_addr = nAddress;
	return( sRequest );
}

/* Brings the card up and learns its hardware address */
static int open_card( void )
{
	struct ifreq sRequest = card_request( 0 );
	int nSocket = socket( AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0 );
	int nError = -1;

	if ( nSocket < 0 )
	{
		say( LOG_ERR, "socket: %s", strerror( errno ) );
		return( -1 );
	}
	if ( card_ioctl( nSocket, SIOCGIFFLAGS, &sRequest, "the card" ) == 0 )
	{
		sRequest.ifr_flags |= IFF_UP;
		if ( card_ioctl( nSocket, SIOCSIFFLAGS, &sRequest, "bringing the card up" ) == 0 &&
		     card_ioctl( nSocket, SIOCGIFHWADDR, &sRequest, "the hardware address" ) == 0 )
		{
			memcpy( g_anHardware, sRequest.ifr_hwaddr.sa_data, sizeof( g_anHardware ) );
			nError = 0;
		}
	}
	close( nSocket );
	return( nError );
}

static int change_route( int nSocket, unsigned long nRequest, uint32_t nRouter )
{
	struct rtentry sRoute;
	struct sockaddr_in *psRouter = ( struct sockaddr_in * )&sRoute.rt_gateway;

	memset( &sRoute, 0, sizeof( sRoute ) );
	sRoute.rt_dst.sa_family = AF_INET;
	sRoute.rt_genmask.sa_family = AF_INET;
	psRouter->sin_family = AF_INET;
	psRouter->sin_addr.s_addr = nRouter;
	sRoute.rt_flags = RTF_UP | RTF_GATEWAY;
	return( ioctl( nSocket, nRequest, &sRoute ) );
}

/* Gives the card the address of the lease, and the system the gateway;
 * without a lease, takes the ones it had away. */
static int set_card( const struct lease *psNew )
{
	struct ifreq sAddress = card_request( psNew->l_nAddress );
	struct ifreq sMask = card_request( psNew->l_nMask );
	int nSocket = socket( AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0 );
	int nError = -1;

	if ( nSocket < 0 )
	{
		say( LOG_ERR, "socket: %s", strerror( errno ) );
		return( -1 );
	}
	/* the route first: the kernel forgets how it reached others when the
	 * address changes */
	if ( g_sLease.l_nRouter != 0 && change_route( nSocket, SIOCDELRT, g_sLease.l_nRouter ) < 0 && errno != ENOENT )
	{
		say( LOG_WARNING, "removing the gateway: %s", strerror( errno ) );
	}
	if ( card_ioctl( nSocket, SIOCSIFADDR, &sAddress, "setting the address" ) == 0 &&
	     card_ioctl( nSocket, SIOCSIFNETMASK, &sMask, "setting the network mask" ) == 0 )
	{
		nError = 0;
		if ( psNew->l_nRouter != 0 && change_route( nSocket, SIOCADDRT, psNew->l_nRouter ) < 0 )
		{
			say( LOG_ERR, "adding the gateway: %s", strerror( errno ) );
		}
	}
	close( nSocket );
	return( nError );
}

/* The name servers of the new lease. A client whose network has none leaves
 * those of another card's client. */
static void write_name_servers( const struct lease *psLease )
{
	char zText[MAX_DOMAIN + 16 + MAX_NAME_SERVERS * ( INET_ADDRSTRLEN + 16 )];
	char zAddress[INET_ADDRSTRLEN];
	int nSize = 0;
	int i;

	if ( psLease->l_nNameServers == 0 )
	{
		if ( g_sLease.l_nNameServers != 0 )
		{
			unlink( RESOLV_CONF );
		}
		return;
	}
	if ( psLease->l_zDomain[0] != '\0' )
	{
		nSize = snprintf( zText, sizeof( zText ), "search %s\n", psLease->l_zDomain );
	}
	for ( i = 0; i < psLease->l_nNameServers; ++i )
	{
		nSize += snprintf( zText + nSize, sizeof( zText ) - nSize, "nameserver %s\n", to_text( psLease->l_anNameServers[i], zAddress ) );
	}
	write_file( RESOLV_CONF, zText );
}

/* The address is not ours any more */
static void drop_lease( void )
{
	struct lease sNone;

	if ( g_sLease.l_nAddress == 0 )
	{
		return;
	}
	memset( &sNone, 0, sizeof( sNone ) );
	/* as the kernel has it at the start: with 0.0.0.0 for the mask too, all
	 * other addresses would seem to be on this card */
	sNone.l_nMask = INADDR_BROADCAST;
	set_card( &sNone );
	write_name_servers( &sNone );
	memset( &g_sLease, 0, sizeof( g_sLease ) );
}

/*
 * The messages
 */

/* The option of that type, with nSize bytes at least, or NULL */
static const uint8_t *find_option( const struct message *psMessage, size_t nMessage, int nType, size_t nSize, size_t *pnSize )
{
	const uint8_t *pnOptions = psMessage->m_anOptions;
	const size_t nEnd = nMessage - HEADER_SIZE;
	size_t i = 0;

	while ( i < nEnd && pnOptions[i] != OPTION_END )
	{
		if ( pnOptions[i] == OPTION_PAD )
		{
			++i;
			continue;
		}
		if ( i + 2 > nEnd || i + 2 + pnOptions[i + 1] > nEnd )
		{
			break;
		}
		if ( pnOptions[i] == nType && pnOptions[i + 1] >= nSize )
		{
			if ( pnSize != NULL )
			{
				*pnSize = pnOptions[i + 1];
			}
			return( pnOptions + i + 2 );
		}
		i += 2 + pnOptions[i + 1];
	}
	return( NULL );
}

static uint32_t get_address( const struct message *psMessage, size_t nMessage, int nType )
{
	const uint8_t *pnOption = find_option( psMessage, nMessage, nType, 4, NULL );
	uint32_t nAddress = 0;

	if ( pnOption != NULL )
	{
		memcpy( &nAddress, pnOption, 4 );
	}
	return( nAddress );
}

static uint32_t get_seconds( const struct message *psMessage, size_t nMessage, int nType, uint32_t nDefault )
{
	const uint32_t nSeconds = ntohl( get_address( psMessage, nMessage, nType ) );

	return( nSeconds != 0 ? nSeconds : nDefault );
}

static uint8_t *add_option( uint8_t *pnTo, int nType, const void *pValue, size_t nSize )
{
	*pnTo++ = nType;
	*pnTo++ = nSize;
	memcpy( pnTo, pValue, nSize );
	return( pnTo + nSize );
}

static int open_socket( void )
{
	struct sockaddr_in sOwn;
	const int bYes = 1;

	if ( g_nSocket >= 0 )
	{
		return( 0 );
	}
	memset( &sOwn, 0, sizeof( sOwn ) );
	sOwn.sin_family = AF_INET;
	sOwn.sin_port = htons( CLIENT_PORT );
	g_nSocket = socket( AF_INET, SOCK_DGRAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0 );
	/* tied to the card first: the clients of other cards have the same port */
	if ( g_nSocket < 0 ||
	     setsockopt( g_nSocket, SOL_SOCKET, SO_BINDTODEVICE, g_pzCard, strlen( g_pzCard ) + 1 ) < 0 ||
	     setsockopt( g_nSocket, SOL_SOCKET, SO_BROADCAST, &bYes, sizeof( bYes ) ) < 0 ||
	     bind( g_nSocket, ( struct sockaddr * )&sOwn, sizeof( sOwn ) ) < 0 )
	{
		say( LOG_ERR, "the socket: %s", strerror( errno ) );
		if ( g_nSocket >= 0 )
		{
			close( g_nSocket );
			g_nSocket = -1;
		}
		return( -1 );
	}
	return( 0 );
}

static void close_socket( void )
{
	if ( g_nSocket >= 0 )
	{
		close( g_nSocket );
		g_nSocket = -1;
	}
}

/* Sends a message of that type to a server, or to all with INADDR_BROADCAST */
static void send_message( int nType, uint32_t nTo )
{
	static const uint8_t anWanted[] = { OPTION_MASK, OPTION_ROUTERS, OPTION_NAME_SERVERS, OPTION_DOMAIN,
					    OPTION_LEASE, OPTION_T1, OPTION_T2 };
	struct message sMessage;
	struct sockaddr_in sTo;
	uint8_t anClient[1 + sizeof( g_anHardware )] = { ARPHRD_ETHER };
	uint8_t *pnOption = sMessage.m_anOptions;
	const uint8_t nTypeOption = nType;
	char zHost[HOST_NAME_MAX + 1];
	int64_t nSeconds;

	g_nSentAt = get_ms();
	if ( open_socket() < 0 )
	{
		return;
	}
	memset( &sMessage, 0, sizeof( sMessage ) );
	sMessage.m_nOp = BOOT_REQUEST;
	sMessage.m_nHardware = ARPHRD_ETHER;
	sMessage.m_nHardwareSize = sizeof( g_anHardware );
	memcpy( sMessage.m_anHardware, g_anHardware, sizeof( g_anHardware ) );
	sMessage.m_nId = g_nId;
	nSeconds = ( g_nSentAt - g_nStartedAt ) / 1000;
	sMessage.m_nSeconds = htons( nSeconds > 0xffff ? 0xffff : nSeconds );
	sMessage.m_nClient = g_sLease.l_nAddress;
	if ( g_sLease.l_nAddress == 0 )
	{
		sMessage.m_nFlags = htons( FLAG_BROADCAST );
	}
	sMessage.m_nCookie = htonl( COOKIE );

	pnOption = add_option( pnOption, OPTION_TYPE, &nTypeOption, 1 );
	memcpy( anClient + 1, g_anHardware, sizeof( g_anHardware ) );
	pnOption = add_option( pnOption, OPTION_CLIENT, anClient, sizeof( anClient ) );
	if ( nType == RELEASE || g_nState == REQUESTING )
	{
		pnOption = add_option( pnOption, OPTION_SERVER, &g_nServer, 4 );
	}
	if ( g_nState == REQUESTING )
	{
		pnOption = add_option( pnOption, OPTION_ADDRESS, &g_nOffered, 4 );
	}
	if ( nType != RELEASE )
	{
		pnOption = add_option( pnOption, OPTION_WANTED, anWanted, sizeof( anWanted ) );
		/* the name for the server's list, without its domain */
		if ( gethostname( zHost, sizeof( zHost ) ) == 0 )
		{
			zHost[strcspn( zHost, "." )] = '\0';
			if ( zHost[0] != '\0' && strcmp( zHost, "localhost" ) != 0 )
			{
				pnOption = add_option( pnOption, OPTION_HOST_NAME, zHost, strlen( zHost ) );
			}
		}
	}
	*pnOption = OPTION_END;

	memset( &sTo, 0, sizeof( sTo ) );
	sTo.sin_family = AF_INET;
	sTo.sin_port = htons( SERVER_PORT );
	sTo.sin_addr.s_addr = nTo;
	if ( sendto( g_nSocket, &sMessage, sizeof( sMessage ), 0, ( struct sockaddr * )&sTo, sizeof( sTo ) ) < 0 )
	{
		say( LOG_WARNING, "sending: %s", strerror( errno ) );
	}
}

static void new_id( void )
{
	getrandom( &g_nId, sizeof( g_nId ), 0 );
	g_nStartedAt = get_ms();
}

/* Asks from the start, after a while in seconds */
static void start( int nWait )
{
	drop_lease();
	g_nState = SELECTING;
	g_nTries = 0;
	new_id();
	g_nNextAt = g_nStartedAt + nWait * 1000;
	set_status( "asking" );
}

static int64_t next_try( void )
{
	int nWait = FIRST_WAIT;
	int i;

	for ( i = 0; i < g_nTries && nWait < LONGEST_WAIT; ++i )
	{
		nWait *= 2;
	}
	++g_nTries;
	return( get_ms() + nWait * 1000 );
}

/* Between two requests for more time: half of what is left to nUntil */
static int64_t next_renewal( int64_t nUntil )
{
	const int64_t nNow = get_ms();
	const int64_t nHalf = ( nUntil - nNow ) / 2;
	const int64_t nNext = nNow + ( nHalf > RENEW_WAIT * 1000 ? nHalf : RENEW_WAIT * 1000 );

	return( nNext < nUntil ? nNext : nUntil );
}

/* What is to be done at g_nNextAt */
static void act( void )
{
	const int64_t nNow = get_ms();

	switch ( g_nState )
	{
	case SELECTING:
		if ( g_nTries == SILENT_AFTER )
		{
			say( LOG_WARNING, "no DHCP server answers" );
			set_status( "silent" );
		}
		send_message( DISCOVER, INADDR_BROADCAST );
		g_nNextAt = next_try();
		break;
	case REQUESTING:
		if ( g_nTries == MAX_REQUESTS )
		{
			start( 0 );
			break;
		}
		send_message( REQUEST, INADDR_BROADCAST );
		g_nNextAt = next_try();
		break;
	case BOUND:
		g_nState = RENEWING;
		new_id();
		/* fall through */
	case RENEWING:
		if ( nNow < g_nRebindAt )
		{
			send_message( REQUEST, g_nServer );
			g_nNextAt = next_renewal( g_nRebindAt );
			break;
		}
		g_nState = REBINDING;
		/* fall through */
	case REBINDING:
		if ( nNow < g_nEndAt )
		{
			send_message( REQUEST, INADDR_BROADCAST );
			g_nNextAt = next_renewal( g_nEndAt );
			break;
		}
		say( LOG_WARNING, "the time of the address is over" );
		start( 0 );
		break;
	}
}

/* The server gives the address, or more time for it */
static void take_lease( const struct message *psMessage, size_t nMessage )
{
	struct lease sNew;
	char zAddress[INET_ADDRSTRLEN];
	char zRouter[INET_ADDRSTRLEN];
	char zServer[INET_ADDRSTRLEN];
	const uint8_t *pnOption;
	uint32_t nLease = get_seconds( psMessage, nMessage, OPTION_LEASE, DEFAULT_LEASE );
	uint32_t nRenew = get_seconds( psMessage, nMessage, OPTION_T1, 0 );
	uint32_t nRebind = get_seconds( psMessage, nMessage, OPTION_T2, 0 );
	const uint32_t nServer = get_address( psMessage, nMessage, OPTION_SERVER );
	size_t nSize;
	size_t i;

	memset( &sNew, 0, sizeof( sNew ) );
	sNew.l_nAddress = psMessage->m_nYours;
	sNew.l_nMask = get_address( psMessage, nMessage, OPTION_MASK );
	if ( sNew.l_nMask == 0 )
	{
		/* that of the address's old class */
		const uint32_t nHost = ntohl( sNew.l_nAddress );

		sNew.l_nMask = htonl( nHost < 0x80000000u ? 0xff000000u : nHost < 0xc0000000u ? 0xffff0000u : 0xffffff00u );
	}
	sNew.l_nRouter = get_address( psMessage, nMessage, OPTION_ROUTERS );
	pnOption = find_option( psMessage, nMessage, OPTION_NAME_SERVERS, 4, &nSize );
	if ( pnOption != NULL )
	{
		sNew.l_nNameServers = ( nSize / 4 < MAX_NAME_SERVERS ) ? nSize / 4 : MAX_NAME_SERVERS;
		memcpy( sNew.l_anNameServers, pnOption, sNew.l_nNameServers * 4 );
	}
	pnOption = find_option( psMessage, nMessage, OPTION_DOMAIN, 1, &nSize );
	if ( pnOption != NULL && nSize < sizeof( sNew.l_zDomain ) )
	{
		memcpy( sNew.l_zDomain, pnOption, nSize );
		for ( i = 0; sNew.l_zDomain[i] != '\0'; ++i )
		{
			/* it goes into a file of lines and words */
			if ( !isalnum( ( unsigned char )sNew.l_zDomain[i] ) && strchr( ".-_", sNew.l_zDomain[i] ) == NULL )
			{
				sNew.l_zDomain[0] = '\0';
				break;
			}
		}
	}
	if ( nServer != 0 )
	{
		g_nServer = nServer;
	}
	if ( memcmp( &sNew, &g_sLease, sizeof( sNew ) ) != 0 )
	{
		if ( sNew.l_nAddress != g_sLease.l_nAddress || sNew.l_nMask != g_sLease.l_nMask || sNew.l_nRouter != g_sLease.l_nRouter )
		{
			if ( set_card( &sNew ) < 0 )
			{
				start( LONGEST_WAIT );
				return;
			}
		}
		write_name_servers( &sNew );
		g_sLease = sNew;
		say( LOG_INFO, "address %s, gateway %s, nameserver %s, for %u s", to_text( sNew.l_nAddress, zAddress ),
		     sNew.l_nRouter ? to_text( sNew.l_nRouter, zRouter ) : "none",
		     sNew.l_nNameServers ? to_text( sNew.l_anNameServers[0], zServer ) : "none", ( unsigned )nLease );
	}
	else
	{
		say( LOG_INFO, "renewed for %u s", ( unsigned )nLease );
	}

	if ( nLease < SHORTEST_LEASE )
	{
		nLease = SHORTEST_LEASE;
	}

	/* The time counts from the request. T1 and T2 are half and 7/8 of it
	 * unless the server says others that make sense. */
	if ( nLease == NEVER )
	{
		g_nNextAt = INT64_MAX;
	}
	else
	{
		if ( nRebind == 0 || nRebind >= nLease )
		{
			nRebind = nLease - nLease / 8;
		}
		if ( nRenew == 0 || nRenew >= nRebind )
		{
			nRenew = ( nLease / 2 < nRebind ) ? nLease / 2 : nRebind;
		}
		g_nNextAt = g_nSentAt + ( int64_t )nRenew * 1000;
		g_nRebindAt = g_nSentAt + ( int64_t )nRebind * 1000;
		g_nEndAt = g_nSentAt + ( int64_t )nLease * 1000;
	}
	g_nState = BOUND;
	close_socket();
	set_status( "bound" );
}

static void receive( void )
{
	struct message sMessage;
	const uint8_t *pnType;
	ssize_t nSize = recv( g_nSocket, &sMessage, sizeof( sMessage ), 0 );

	if ( nSize < ( ssize_t )HEADER_SIZE || sMessage.m_nOp != BOOT_REPLY || sMessage.m_nId != g_nId ||
	     sMessage.m_nCookie != htonl( COOKIE ) || memcmp( sMessage.m_anHardware, g_anHardware, sizeof( g_anHardware ) ) != 0 )
	{
		return;
	}
	pnType = find_option( &sMessage, nSize, OPTION_TYPE, 1, NULL );
	if ( pnType == NULL )
	{
		return;
	}
	if ( g_nState == SELECTING )
	{
		/* the first offer is as good as another */
		if ( *pnType == OFFER && sMessage.m_nYours != 0 )
		{
			g_nOffered = sMessage.m_nYours;
			g_nServer = get_address( &sMessage, nSize, OPTION_SERVER );
			if ( g_nServer != 0 )
			{
				g_nState = REQUESTING;
				g_nTries = 0;
				act();
			}
		}
	}
	else if ( *pnType == ACK && sMessage.m_nYours != 0 )
	{
		take_lease( &sMessage, nSize );
	}
	else if ( *pnType == NAK )
	{
		say( LOG_WARNING, "the server takes the address back" );
		start( FIRST_WAIT );
	}
}

/* Goes on in the background; the first process ends when the second has the
 * lock, or could not get it. Returns the end of a pipe to write to then. */
static int go_to_background( void )
{
	int anPipe[2];
	char nByte;
	pid_t hChild;

	if ( pipe2( anPipe, O_CLOEXEC ) < 0 || ( hChild = fork() ) < 0 )
	{
		say( LOG_ERR, "fork: %s", strerror( errno ) );
		exit( 1 );
	}
	if ( hChild != 0 )
	{
		close( anPipe[1] );
		exit( read( anPipe[0], &nByte, 1 ) == 1 ? 0 : 1 );
	}
	close( anPipe[0] );
	setsid();
	return( anPipe[1] );
}

/* The lock lasts as long as this process. One of a running client is not
 * waited for. */
static int lock( void )
{
	struct flock sLock = { .l_type = F_WRLCK, .l_whence = SEEK_SET };
	char zPath[64];
	int nFile;

	mkdir( STATE_DIR, 0755 );
	snprintf( zPath, sizeof( zPath ), STATE_DIR "/%s.lock", g_pzCard );
	nFile = open( zPath, O_RDWR | O_CREAT | O_CLOEXEC, 0600 );
	if ( nFile < 0 )
	{
		say( LOG_ERR, "%s: %s", zPath, strerror( errno ) );
		return( -1 );
	}
	if ( fcntl( nFile, F_SETLK, &sLock ) < 0 )
	{
		say( LOG_ERR, "locking %s: %s", zPath, strerror( errno ) );
		return( -1 );
	}
	return( 0 );
}

int main( int argc, char **argv )
{
	struct sigaction sAction = { .sa_handler = end };
	char zPath[64];
	sigset_t sEnd;
	sigset_t sOld;
	int bBackground = 0;
	int nReady = -1;
	int c;

	while ( ( c = getopt( argc, argv, "d" ) ) != -1 )
	{
		if ( c != 'd' )
		{
			return( 2 );
		}
		bBackground = 1;
	}
	if ( optind != argc - 1 || strlen( argv[optind] ) >= IFNAMSIZ || strchr( argv[optind], '/' ) != NULL )
	{
		fprintf( stderr, "usage: dhcpc [-d] CARD\n" );
		return( 2 );
	}
	g_pzCard = argv[optind];
	openlog( "dhcpc", LOG_PID | LOG_PERROR, LOG_DAEMON );
	/* the signals come in only while the loop sleeps */
	sigemptyset( &sEnd );
	sigaddset( &sEnd, SIGTERM );
	sigaddset( &sEnd, SIGINT );
	sigprocmask( SIG_BLOCK, &sEnd, &sOld );
	sigdelset( &sOld, SIGTERM );
	sigdelset( &sOld, SIGINT );
	sigaction( SIGTERM, &sAction, NULL );
	sigaction( SIGINT, &sAction, NULL );
	umask( 022 );
	if ( bBackground )
	{
		nReady = go_to_background();
	}
	if ( lock() < 0 || open_card() < 0 )
	{
		return( 1 );
	}
	if ( bBackground )
	{
		const int nNull = open( "/dev/null", O_RDWR );

		write( nReady, "", 1 );
		close( nReady );
		if ( nNull >= 0 )
		{
			dup2( nNull, 0 );
			dup2( nNull, 1 );
			dup2( nNull, 2 );
			if ( nNull > 2 )
			{
				close( nNull );
			}
		}
		closelog();
		openlog( "dhcpc", LOG_PID, LOG_DAEMON );
		chdir( "/" );
	}

	start( 0 );
	while ( !g_bEnd )
	{
		struct pollfd sSocket = { g_nSocket, POLLIN, 0 };
		const int64_t nLeft = g_nNextAt - get_ms();
		struct timespec sLeft = { nLeft / 1000, nLeft % 1000 * 1000000 };

		if ( nLeft <= 0 )
		{
			act();
		}
		else if ( ppoll( &sSocket, g_nSocket >= 0, g_nNextAt == INT64_MAX ? NULL : &sLeft, &sOld ) > 0 )
		{
			receive();
		}
	}
	if ( g_sLease.l_nAddress != 0 )
	{
		/* To all, with the server's address in it: a packet to the server
		 * alone may have to wait until the server's hardware address is
		 * known, and it is lost when the card's address goes. */
		send_message( RELEASE, INADDR_BROADCAST );
		say( LOG_INFO, "gave the address back" );
		drop_lease();
	}
	snprintf( zPath, sizeof( zPath ), STATE_DIR "/%s", g_pzCard );
	unlink( zPath );
	return( 0 );
}
