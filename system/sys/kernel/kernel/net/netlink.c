/*
 *  The Syllable kernel
 *  Netlink sockets
 *
 *  This program is free software; you can redistribute it and/or
 *  modify it under the terms of version 2 of the GNU Library
 *  General Public License as published by the Free Software
 *  Foundation.
 *
 *  This program is distributed in the hope that it will be useful,
 *  but WITHOUT ANY WARRANTY; without even the implied warranty of
 *  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *  GNU General Public License for more details.
 *
 *  You should have received a copy of the GNU General Public License
 *  along with this program; if not, write to the Free Software
 *  Foundation, Inc., 59 Temple Place, Suite 330, Boston, MA  02111-1307  USA
 */

/*
 * Sockets of the family AF_NETLINK, protocol NETLINK_ROUTE: the way
 * programs written for Linux ask for the interfaces, their addresses and
 * the routes, and change the routes. It is a front for what interface.c
 * and route.c do; <linux/rtnetlink.h> of our own headers says what is
 * understood.
 *
 * A request is answered before send() returns: the answer waits on the
 * socket for recv(). Nothing else is ever sent to a socket, so recv()
 * does not wait when there is nothing.
 */

#include <kernel/types.h>
#include <kernel/kdebug.h>
#include <kernel/socket.h>
#include <kernel/semaphore.h>
#include <kernel/stdlib.h>
#include <kernel/string.h>
#include <kernel/malloc.h>
#include <kernel/filesystem.h>
#include <kernel/threads.h>
#include <kernel/if.h>
#include <kernel/in.h>
#include <kernel/ip.h>
#include <kernel/net.h>
#include <kernel/route.h>
#include <posix/errno.h>
#include <net/sockios.h>
#include <net/if_arp.h>
#include <macros.h>

#include <linux/rtnetlink.h>

enum
{
	NL_REQUEST_MAX = 8192,	/* what a program may send at once */
	NL_DATA_SIZE = 8192,	/* what it is given at once: the buffer the C library reads into */
	NL_MESSAGE_MAX = 256	/* no message of an answer is longer */
};

/* What one recv() gives: one or more messages. */
typedef struct _NetlinkData NetlinkData_s;
struct _NetlinkData
{
	NetlinkData_s *nd_psNext;
	int nd_nSize;
	uint8 nd_anBytes[NL_DATA_SIZE];
};

typedef struct
{
	NetlinkData_s *ne_psFirst;	/* the answers not yet read */
	NetlinkData_s *ne_psLast;
	SelectRequest_s *ne_psFirstReadSelReq;
} NetlinkEnd_s;

/* An answer while it is put together. */
typedef struct
{
	NetlinkEnd_s *na_psEnd;
	const struct nlmsghdr *na_psRequest;
	NetlinkData_s *na_psData;
	int na_nError;
} NetlinkAnswer_s;

static sem_id g_hNetlinkLock = -1;	/* the lists of all netlink sockets */
static SocketOps_s g_sNetlinkOperations;

/** Puts what has been put together where recv() finds it. */
static void nl_send( NetlinkAnswer_s *psAnswer )
{
	NetlinkEnd_s *psEnd = psAnswer->na_psEnd;
	NetlinkData_s *psData = psAnswer->na_psData;
	SelectRequest_s *psReq;

	if ( psData == NULL )
	{
		return;
	}
	psAnswer->na_psData = NULL;
	psData->nd_psNext = NULL;

	LOCK( g_hNetlinkLock );
	if ( psEnd->ne_psLast == NULL )
	{
		psEnd->ne_psFirst = psData;
	}
	else
	{
		psEnd->ne_psLast->nd_psNext = psData;
	}
	psEnd->ne_psLast = psData;
	for ( psReq = psEnd->ne_psFirstReadSelReq; psReq != NULL; psReq = psReq->sr_psNext )
	{
		psReq->sr_bReady = true;
		UNLOCK( psReq->sr_hSema );
	}
	UNLOCK( g_hNetlinkLock );
}

/**
 * Starts a message of the answer, with room for NL_MESSAGE_MAX bytes.
 * Returns NULL when there is no memory, which send() then reports.
 */
static struct nlmsghdr *nl_begin( NetlinkAnswer_s *psAnswer, int nType, int nFlags, int nBodySize )
{
	struct nlmsghdr *psHeader;

	if ( psAnswer->na_nError < 0 )
	{
		return ( NULL );
	}
	if ( psAnswer->na_psData != NULL && psAnswer->na_psData->nd_nSize + NL_MESSAGE_MAX > NL_DATA_SIZE )
	{
		nl_send( psAnswer );
	}
	if ( psAnswer->na_psData == NULL )
	{
		psAnswer->na_psData = kmalloc( sizeof( NetlinkData_s ), MEMF_KERNEL );
		if ( psAnswer->na_psData == NULL )
		{
			psAnswer->na_nError = -ENOMEM;
			return ( NULL );
		}
		psAnswer->na_psData->nd_nSize = 0;
	}
	psHeader = ( struct nlmsghdr * )( psAnswer->na_psData->nd_anBytes + psAnswer->na_psData->nd_nSize );
	memset( psHeader, 0, NL_MESSAGE_MAX );
	psHeader->nlmsg_len = NLMSG_LENGTH( nBodySize );
	psHeader->nlmsg_type = nType;
	psHeader->nlmsg_flags = nFlags;
	psHeader->nlmsg_seq = psAnswer->na_psRequest->nlmsg_seq;
	psHeader->nlmsg_pid = sys_get_process_id( NULL );
	return ( psHeader );
}

static void nl_attribute( struct nlmsghdr *psHeader, int nType, const void *pValue, int nSize )
{
	struct rtattr *psAttribute = ( struct rtattr * )( ( char * )psHeader + NLMSG_ALIGN( psHeader->nlmsg_len ) );

	psAttribute->rta_len = RTA_LENGTH( nSize );
	psAttribute->rta_type = nType;
	memcpy( RTA_DATA( psAttribute ), pValue, nSize );
	/* the length of a message counts the padding of its attributes: the C library relies on it */
	psHeader->nlmsg_len = NLMSG_ALIGN( psHeader->nlmsg_len ) + RTA_SPACE( nSize );
}

static void nl_end( NetlinkAnswer_s *psAnswer, struct nlmsghdr *psHeader )
{
	psAnswer->na_psData->nd_nSize += NLMSG_ALIGN( psHeader->nlmsg_len );
}

/**
 * Ends a list. The end is given by a recv() of its own, as Linux does:
 * there are programs that do not look for it behind other messages.
 */
static void nl_done( NetlinkAnswer_s *psAnswer )
{
	struct nlmsghdr *psHeader;

	nl_send( psAnswer );
	psHeader = nl_begin( psAnswer, NLMSG_DONE, NLM_F_MULTI, sizeof( int ) );
	if ( psHeader != NULL )
	{
		nl_end( psAnswer, psHeader );
		nl_send( psAnswer );
	}
}

/** Answers with an error, or with 0 for a request that asked to be told. */
static void nl_error( NetlinkAnswer_s *psAnswer, int nError )
{
	struct nlmsghdr *psHeader = nl_begin( psAnswer, NLMSG_ERROR, 0, sizeof( struct nlmsgerr ) );

	if ( psHeader != NULL )
	{
		struct nlmsgerr *psError = NLMSG_DATA( psHeader );

		psError->error = nError;
		psError->msg = *psAnswer->na_psRequest;
		nl_end( psAnswer, psHeader );
		nl_send( psAnswer );
	}
}

/** The number of bits set at the start of a network mask. */
static int nl_mask_bits( const uint8 *pnMask )
{
	int nBits = 0;

	while ( nBits < 32 && ( pnMask[nBits / 8] & ( 0x80 >> ( nBits % 8 ) ) ) != 0 )
	{
		++nBits;
	}
	return ( nBits );
}

static bool nl_is_null( const uint8 *pnAddress )
{
	return ( ( pnAddress[0] | pnAddress[1] | pnAddress[2] | pnAddress[3] ) == 0 );
}

/** RTM_GETLINK: the interfaces. They are numbered from 1. */
static void nl_list_links( NetlinkAnswer_s *psAnswer )
{
	int i;

	for ( i = 0; i < MAX_NET_INTERFACES; ++i )
	{
		NetInterface_s *psInterface = get_net_interface( i );
		struct nlmsghdr *psHeader;

		if ( psInterface == NULL )
		{
			continue;
		}
		psHeader = nl_begin( psAnswer, RTM_NEWLINK, NLM_F_MULTI, sizeof( struct ifinfomsg ) );
		if ( psHeader != NULL )
		{
			struct ifinfomsg *psInfo = NLMSG_DATA( psHeader );
			unsigned int nMTU = psInterface->ni_nMTU;
			struct ifreq sRequest;

			psInfo->ifi_type = ( ( psInterface->ni_nFlags & IFF_LOOPBACK ) != 0 ) ? ARPHRD_LOOPBACK : ARPHRD_ETHER;
			psInfo->ifi_index = i + 1;
			psInfo->ifi_flags = psInterface->ni_nFlags;

			memset( &sRequest, 0, sizeof( sRequest ) );
			strncpy( sRequest.ifr_name, psInterface->ni_zName, IFNAMSIZ - 1 );
			nl_attribute( psHeader, IFLA_IFNAME, sRequest.ifr_name, strlen( sRequest.ifr_name ) + 1 );
			nl_attribute( psHeader, IFLA_MTU, &nMTU, sizeof( nMTU ) );
			/* the driver is asked for the hardware address, which it gives while the interface is up */
			if ( psInterface->ni_psOps->ni_ioctl != NULL && psInterface->ni_psOps->ni_ioctl( psInterface->ni_pInterface, SIOCGIFHWADDR, &sRequest ) >= 0 )
			{
				nl_attribute( psHeader, IFLA_ADDRESS, sRequest.ifr_hwaddr.sa_data, IFHWADDRLEN );
			}
			nl_end( psAnswer, psHeader );
		}
		release_net_interface( psInterface );
	}
}

/** RTM_GETADDR: the address of each interface that has one. */
static void nl_list_addresses( NetlinkAnswer_s *psAnswer, int nFamily )
{
	int i;

	if ( nFamily != AF_UNSPEC && nFamily != AF_INET )
	{
		return;
	}
	for ( i = 0; i < MAX_NET_INTERFACES; ++i )
	{
		NetInterface_s *psInterface = get_net_interface( i );
		struct nlmsghdr *psHeader = NULL;

		if ( psInterface == NULL )
		{
			continue;
		}
		if ( nl_is_null( psInterface->ni_anIpAddr ) == false )
		{
			psHeader = nl_begin( psAnswer, RTM_NEWADDR, NLM_F_MULTI, sizeof( struct ifaddrmsg ) );
		}
		if ( psHeader != NULL )
		{
			struct ifaddrmsg *psInfo = NLMSG_DATA( psHeader );
			char zName[IFNAMSIZ];

			psInfo->ifa_family = AF_INET;
			psInfo->ifa_prefixlen = nl_mask_bits( psInterface->ni_anSubNetMask );
			psInfo->ifa_scope = ( ( psInterface->ni_nFlags & IFF_LOOPBACK ) != 0 ) ? RT_SCOPE_HOST : RT_SCOPE_UNIVERSE;
			psInfo->ifa_index = i + 1;

			if ( ( psInterface->ni_nFlags & IFF_POINTOPOINT ) != 0 )
			{
				nl_attribute( psHeader, IFA_ADDRESS, psInterface->ni_anExtraAddr, IP_ADR_LEN );
				nl_attribute( psHeader, IFA_LOCAL, psInterface->ni_anIpAddr, IP_ADR_LEN );
			}
			else
			{
				nl_attribute( psHeader, IFA_ADDRESS, psInterface->ni_anIpAddr, IP_ADR_LEN );
				nl_attribute( psHeader, IFA_LOCAL, psInterface->ni_anIpAddr, IP_ADR_LEN );
				if ( ( psInterface->ni_nFlags & IFF_BROADCAST ) != 0 && nl_is_null( psInterface->ni_anExtraAddr ) == false )
				{
					nl_attribute( psHeader, IFA_BROADCAST, psInterface->ni_anExtraAddr, IP_ADR_LEN );
				}
			}
			memset( zName, 0, sizeof( zName ) );
			strncpy( zName, psInterface->ni_zName, IFNAMSIZ - 1 );
			nl_attribute( psHeader, IFA_LABEL, zName, strlen( zName ) + 1 );
			nl_end( psAnswer, psHeader );
		}
		release_net_interface( psInterface );
	}
}

/** RTM_GETROUTE: one route, from walk_route_table(). */
static int nl_list_route( const struct rtabentry *psEntry, int nInterface, void *pArg )
{
	NetlinkAnswer_s *psAnswer = pArg;
	struct nlmsghdr *psHeader = nl_begin( psAnswer, RTM_NEWROUTE, NLM_F_MULTI, sizeof( struct rtmsg ) );

	if ( psHeader != NULL )
	{
		struct rtmsg *psRoute = NLMSG_DATA( psHeader );
		bool bGateway = ( psEntry->rt_flags & RTF_GATEWAY ) != 0;

		psRoute->rtm_family = AF_INET;
		psRoute->rtm_dst_len = nl_mask_bits( ( ( const struct sockaddr_in * )&psEntry->rt_genmask )->sin_addr );
		psRoute->rtm_table = RT_TABLE_MAIN;
		psRoute->rtm_protocol = bGateway ? RTPROT_BOOT : RTPROT_KERNEL;
		psRoute->rtm_scope = bGateway ? RT_SCOPE_UNIVERSE : RT_SCOPE_LINK;
		psRoute->rtm_type = RTN_UNICAST;

		if ( psRoute->rtm_dst_len > 0 )
		{
			nl_attribute( psHeader, RTA_DST, ( ( const struct sockaddr_in * )&psEntry->rt_dst )->sin_addr, IP_ADR_LEN );
		}
		if ( bGateway )
		{
			nl_attribute( psHeader, RTA_GATEWAY, ( ( const struct sockaddr_in * )&psEntry->rt_gateway )->sin_addr, IP_ADR_LEN );
		}
		if ( nInterface >= 0 )
		{
			int nIndex = nInterface + 1;

			nl_attribute( psHeader, RTA_OIF, &nIndex, sizeof( nIndex ) );
		}
		if ( psEntry->rt_metric != 0 )
		{
			int nMetric = psEntry->rt_metric;

			nl_attribute( psHeader, RTA_PRIORITY, &nMetric, sizeof( nMetric ) );
		}
		nl_end( psAnswer, psHeader );
	}
	return ( 0 );
}

/**
 * RTM_NEWROUTE and RTM_DELROUTE. A route that is added goes through a
 * gateway: the network of an interface is a route without being added.
 */
static int nl_change_route( const struct nlmsghdr *psRequest, bool bAdd )
{
	const struct rtmsg *psRoute = NLMSG_DATA( psRequest );
	const struct rtattr *psAttribute;
	ipaddr_t anAddress = { 0, 0, 0, 0 };
	ipaddr_t anMask = { 0, 0, 0, 0 };
	ipaddr_t anGateway = { 0, 0, 0, 0 };
	bool bGateway = false;
	int nMetric = 0;
	int nLeft;
	int i;

	if ( is_root( false ) == false )
	{
		return ( -EPERM );
	}
	if ( psRequest->nlmsg_len < NLMSG_LENGTH( sizeof( *psRoute ) ) || psRoute->rtm_dst_len > 32 )
	{
		return ( -EINVAL );
	}
	if ( psRoute->rtm_family != AF_INET )
	{
		return ( -EAFNOSUPPORT );
	}
	nLeft = psRequest->nlmsg_len - NLMSG_SPACE( sizeof( *psRoute ) );
	for ( psAttribute = RTM_RTA( psRoute ); RTA_OK( psAttribute, nLeft ); psAttribute = RTA_NEXT( psAttribute, nLeft ) )
	{
		if ( RTA_PAYLOAD( psAttribute ) < IP_ADR_LEN )
		{
			return ( -EINVAL );
		}
		switch ( psAttribute->rta_type )
		{
		case RTA_DST:
			memcpy( anAddress, RTA_DATA( psAttribute ), IP_ADR_LEN );
			break;
		case RTA_GATEWAY:
			memcpy( anGateway, RTA_DATA( psAttribute ), IP_ADR_LEN );
			bGateway = true;
			break;
		case RTA_PRIORITY:
			memcpy( &nMetric, RTA_DATA( psAttribute ), sizeof( nMetric ) );
			break;
		default:
			/* a route cannot be tied to an interface (RTA_OIF) or be anything else that could be asked for */
			return ( -EOPNOTSUPP );
		}
	}
	for ( i = 0; i < psRoute->rtm_dst_len; ++i )
	{
		anMask[i / 8] |= 0x80 >> ( i % 8 );
	}
	for ( i = 0; i < IP_ADR_LEN; ++i )
	{
		anAddress[i] &= anMask[i];
	}

	if ( bAdd == false )
	{
		int nError = del_route( anAddress, anMask, bGateway ? anGateway : NULL );

		return ( ( nError == -ENOENT ) ? -ESRCH : nError );
	}
	if ( psRoute->rtm_type != RTN_UNICAST || bGateway == false )
	{
		return ( -EOPNOTSUPP );
	}
	return ( add_route( anAddress, anMask, anGateway, nMetric, RTF_GATEWAY | ( ( psRoute->rtm_dst_len == 32 ) ? RTF_HOST : 0 ) ) );
}

static void nl_request( NetlinkAnswer_s *psAnswer, const struct nlmsghdr *psRequest )
{
	int nFamily = AF_UNSPEC;
	int nError;

	psAnswer->na_psRequest = psRequest;
	if ( ( psRequest->nlmsg_flags & NLM_F_REQUEST ) == 0 )
	{
		return;
	}
	switch ( psRequest->nlmsg_type )
	{
	case RTM_GETLINK:
	case RTM_GETADDR:
	case RTM_GETROUTE:
		if ( ( psRequest->nlmsg_flags & NLM_F_DUMP ) != NLM_F_DUMP )
		{
			/* one interface or one route cannot be asked for */
			nError = -EOPNOTSUPP;
			break;
		}
		if ( psRequest->nlmsg_len >= NLMSG_LENGTH( sizeof( struct rtgenmsg ) ) )
		{
			nFamily = ( ( const struct rtgenmsg * )NLMSG_DATA( psRequest ) )->rtgen_family;
		}
		if ( psRequest->nlmsg_type == RTM_GETLINK )
		{
			nl_list_links( psAnswer );
		}
		else if ( psRequest->nlmsg_type == RTM_GETADDR )
		{
			nl_list_addresses( psAnswer, nFamily );
		}
		else if ( nFamily == AF_UNSPEC || nFamily == AF_INET )
		{
			nError = walk_route_table( nl_list_route, psAnswer );
			if ( nError < 0 && psAnswer->na_nError == 0 )
			{
				psAnswer->na_nError = nError;
			}
		}
		nl_done( psAnswer );
		return;
	case RTM_NEWROUTE:
		nError = nl_change_route( psRequest, true );
		break;
	case RTM_DELROUTE:
		nError = nl_change_route( psRequest, false );
		break;
	default:
		nError = -EOPNOTSUPP;
		break;
	}
	if ( nError < 0 || ( psRequest->nlmsg_flags & NLM_F_ACK ) != 0 )
	{
		nl_error( psAnswer, nError );
	}
}

static ssize_t netlink_sendmsg( Socket_s *psSocket, const struct msghdr *psMsg, int nFlags )
{
	NetlinkAnswer_s sAnswer = { psSocket->sk_pData, NULL, NULL, 0 };
	const struct nlmsghdr *psRequest;
	uint8 *pBuffer;
	int nSize = 0;
	int nLeft;
	int i;

	for ( i = 0; i < psMsg->msg_iovlen; ++i )
	{
		if ( psMsg->msg_iov[i].iov_len > NL_REQUEST_MAX - nSize )
		{
			return ( -EMSGSIZE );
		}
		nSize += psMsg->msg_iov[i].iov_len;
	}
	if ( nSize < sizeof( struct nlmsghdr ) )
	{
		return ( -EINVAL );
	}
	pBuffer = kmalloc( nSize, MEMF_KERNEL );
	if ( pBuffer == NULL )
	{
		return ( -ENOMEM );
	}
	nLeft = 0;
	for ( i = 0; i < psMsg->msg_iovlen; ++i )
	{
		memcpy( pBuffer + nLeft, psMsg->msg_iov[i].iov_base, psMsg->msg_iov[i].iov_len );
		nLeft += psMsg->msg_iov[i].iov_len;
	}
	for ( psRequest = ( const struct nlmsghdr * )pBuffer; NLMSG_OK( psRequest, nLeft ); psRequest = NLMSG_NEXT( psRequest, nLeft ) )
	{
		nl_request( &sAnswer, psRequest );
	}
	kfree( pBuffer );
	return ( ( sAnswer.na_nError < 0 ) ? sAnswer.na_nError : nSize );
}

static ssize_t netlink_recvmsg( Socket_s *psSocket, struct msghdr *psMsg, int nFlags )
{
	NetlinkEnd_s *psEnd = psSocket->sk_pData;
	NetlinkData_s *psData;
	int nSize = 0;
	int i;

	LOCK( g_hNetlinkLock );
	psData = psEnd->ne_psFirst;
	if ( psData == NULL )
	{
		UNLOCK( g_hNetlinkLock );
		return ( -EWOULDBLOCK );
	}
	/* what does not fit is lost, as with any datagram */
	for ( i = 0; i < psMsg->msg_iovlen && nSize < psData->nd_nSize; ++i )
	{
		int nPart = min( psMsg->msg_iov[i].iov_len, psData->nd_nSize - nSize );

		memcpy( psMsg->msg_iov[i].iov_base, psData->nd_anBytes + nSize, nPart );
		nSize += nPart;
	}
	if ( psMsg->msg_name != NULL && psMsg->msg_namelen >= sizeof( struct sockaddr_nl ) )
	{
		struct sockaddr_nl *psFrom = psMsg->msg_name;

		memset( psFrom, 0, sizeof( *psFrom ) );
		psFrom->nl_family = AF_NETLINK;
		psMsg->msg_namelen = sizeof( *psFrom );
	}
	if ( ( nFlags & MSG_PEEK ) == 0 )
	{
		psEnd->ne_psFirst = psData->nd_psNext;
		if ( psEnd->ne_psFirst == NULL )
		{
			psEnd->ne_psLast = NULL;
		}
		kfree( psData );
	}
	UNLOCK( g_hNetlinkLock );
	return ( nSize );
}

/** The only one to talk to is the kernel, so there is nothing to choose. */
static int netlink_bind( Socket_s *psSocket, const struct sockaddr *psAddress, int nAddressSize )
{
	if ( nAddressSize < sizeof( struct sockaddr_nl ) || psAddress->sa_family != AF_NETLINK )
	{
		return ( -EINVAL );
	}
	return ( 0 );
}

static int netlink_getsockname( Socket_s *psSocket, struct sockaddr *psName, int *pnNameLen )
{
	struct sockaddr_nl *psAddress = ( struct sockaddr_nl * )psName;

	memset( psAddress, 0, sizeof( *psAddress ) );
	psAddress->nl_family = AF_NETLINK;
	psAddress->nl_pid = sys_get_process_id( NULL );
	*pnNameLen = sizeof( *psAddress );
	return ( 0 );
}

static int netlink_add_select( Socket_s *psSocket, SelectRequest_s *psReq )
{
	NetlinkEnd_s *psEnd = psSocket->sk_pData;

	LOCK( g_hNetlinkLock );
	switch ( psReq->sr_nMode )
	{
	case SELECT_READ:
		psReq->sr_psNext = psEnd->ne_psFirstReadSelReq;
		psEnd->ne_psFirstReadSelReq = psReq;
		if ( psEnd->ne_psFirst != NULL )
		{
			psReq->sr_bReady = true;
			UNLOCK( psReq->sr_hSema );
		}
		break;
	case SELECT_WRITE:
		psReq->sr_bReady = true;
		UNLOCK( psReq->sr_hSema );
		break;
	default:
		break;
	}
	UNLOCK( g_hNetlinkLock );
	return ( 0 );
}

static int netlink_rem_select( Socket_s *psSocket, SelectRequest_s *psReq )
{
	NetlinkEnd_s *psEnd = psSocket->sk_pData;
	SelectRequest_s **ppsTmp;

	if ( psReq->sr_nMode != SELECT_READ )
	{
		return ( 0 );
	}
	LOCK( g_hNetlinkLock );
	for ( ppsTmp = &psEnd->ne_psFirstReadSelReq; *ppsTmp != NULL; ppsTmp = &( *ppsTmp )->sr_psNext )
	{
		if ( *ppsTmp == psReq )
		{
			*ppsTmp = psReq->sr_psNext;
			break;
		}
	}
	UNLOCK( g_hNetlinkLock );
	return ( 0 );
}

/** recv() never waits, so there is nothing to remember. */
static int netlink_set_fflags( Socket_s *psSocket, uint32 nFlags )
{
	return ( 0 );
}

static int netlink_close( Socket_s *psSocket )
{
	NetlinkEnd_s *psEnd = psSocket->sk_pData;

	while ( psEnd->ne_psFirst != NULL )
	{
		NetlinkData_s *psData = psEnd->ne_psFirst;

		psEnd->ne_psFirst = psData->nd_psNext;
		kfree( psData );
	}
	kfree( psEnd );
	psSocket->sk_pData = NULL;
	return ( 0 );
}

int netlink_open( Socket_s *psSocket )
{
	if ( psSocket->sk_nType != SOCK_RAW && psSocket->sk_nType != SOCK_DGRAM )
	{
		return ( -ESOCKTNOSUPPORT );
	}
	if ( psSocket->sk_nProto != NETLINK_ROUTE )
	{
		return ( -EPROTONOSUPPORT );
	}
	psSocket->sk_pData = kmalloc( sizeof( NetlinkEnd_s ), MEMF_KERNEL | MEMF_CLEAR );
	if ( psSocket->sk_pData == NULL )
	{
		return ( -ENOMEM );
	}
	psSocket->sk_psOps = &g_sNetlinkOperations;
	return ( 0 );
}

static SocketOps_s g_sNetlinkOperations = {
	netlink_open,
	netlink_close,
	NULL,			// so_shutdown
	netlink_bind,
	NULL,			// so_connect
	netlink_getsockname,
	NULL,			// so_getpeername
	netlink_recvmsg,
	netlink_sendmsg,
	netlink_add_select,
	netlink_rem_select,
	NULL,			// so_listen
	NULL,			// so_accept
	NULL,			// so_setsockopt
	NULL,			// so_getsockopt
	netlink_set_fflags,
	NULL			// so_ioctl
};

int init_netlink( void )
{
	g_hNetlinkLock = create_semaphore( "netlink_lock", 1, 0 );
	if ( g_hNetlinkLock < 0 )
	{
		kerndbg( KERN_FATAL, "Failed to initialise netlink sockets!\n" );
		return ( g_hNetlinkLock );
	}
	return ( 0 );
}
