/*
 * Our own kernel headers (see tty.h).
 *
 * NETLINK_ROUTE: the list of interfaces, the list of their addresses, and
 * the table of routes, which can also be changed. The kernel knows IPv4
 * only. Names that the kernel never sends or takes are marked "not used".
 */
#ifndef _LINUX_RTNETLINK_H
#define _LINUX_RTNETLINK_H

#include <linux/netlink.h>
#include <linux/if_link.h>
#include <linux/if_addr.h>

/* nlmsg_type. The kernel takes RTM_GETLINK, RTM_GETADDR and RTM_GETROUTE
 * with NLM_F_DUMP, RTM_NEWROUTE and RTM_DELROUTE, and answers with
 * RTM_NEWLINK, RTM_NEWADDR and RTM_NEWROUTE.
 */
#define RTM_NEWLINK	16
#define RTM_GETLINK	18
#define RTM_NEWADDR	20
#define RTM_GETADDR	22
#define RTM_NEWROUTE	24
#define RTM_DELROUTE	25
#define RTM_GETROUTE	26

/* An attribute: this header, the value, and padding to four bytes. */
struct rtattr
{
	unsigned short rta_len;		/* with this header, without the padding */
	unsigned short rta_type;
};

#define RTA_ALIGNTO	4U
#define RTA_ALIGN( len )	( ( ( len ) + RTA_ALIGNTO - 1 ) & ~( RTA_ALIGNTO - 1 ) )
#define RTA_OK( rta, len )	( ( len ) >= ( int )sizeof( struct rtattr ) && \
	( rta )->rta_len >= sizeof( struct rtattr ) && \
	( rta )->rta_len <= ( len ) )
#define RTA_NEXT( rta, attrlen )	( ( attrlen ) -= RTA_ALIGN( ( rta )->rta_len ), \
	( struct rtattr * )( ( ( char * )( rta ) ) + RTA_ALIGN( ( rta )->rta_len ) ) )
#define RTA_LENGTH( len )	( RTA_ALIGN( sizeof( struct rtattr ) ) + ( len ) )
#define RTA_SPACE( len )	RTA_ALIGN( RTA_LENGTH( len ) )
#define RTA_DATA( rta )		( ( void * )( ( ( char * )( rta ) ) + RTA_LENGTH( 0 ) ) )
#define RTA_PAYLOAD( rta )	( ( int )( ( rta )->rta_len ) - RTA_LENGTH( 0 ) )

/* The request that lists; only its family is looked at. */
struct rtgenmsg
{
	unsigned char rtgen_family;
};

/* A route: this, then attributes. */
struct rtmsg
{
	unsigned char rtm_family;	/* AF_INET */
	unsigned char rtm_dst_len;	/* bits of the destination that count */
	unsigned char rtm_src_len;
	unsigned char rtm_tos;
	unsigned char rtm_table;
	unsigned char rtm_protocol;	/* who made the route */
	unsigned char rtm_scope;
	unsigned char rtm_type;
	unsigned int rtm_flags;
};

#define RTM_RTA( r )		( ( struct rtattr * )( ( ( char * )( r ) ) + NLMSG_ALIGN( sizeof( struct rtmsg ) ) ) )
#define RTM_PAYLOAD( n )	NLMSG_PAYLOAD( n, sizeof( struct rtmsg ) )

/* rtm_type: only RTN_UNICAST */
#define RTN_UNSPEC	0
#define RTN_UNICAST	1
#define RTN_UNREACHABLE	7	/* not used */

/* rtm_protocol */
#define RTPROT_UNSPEC	0
#define RTPROT_REDIRECT	1	/* not used */
#define RTPROT_KERNEL	2	/* the network of an interface */
#define RTPROT_BOOT	3	/* added by a program */

/* rtm_scope */
#define RT_SCOPE_UNIVERSE	0	/* through a gateway */
#define RT_SCOPE_LINK		253	/* on the network of an interface */
#define RT_SCOPE_HOST		254	/* this machine */

/* rtm_flags */
#define RTM_F_NOTIFY	0x100	/* not used */

/* rtm_table: there is one */
#define RT_TABLE_UNSPEC	0
#define RT_TABLE_MAIN	254

/* attributes of a route */
#define RTA_UNSPEC	0
#define RTA_DST		1	/* 4 bytes; left out for the default route */
#define RTA_OIF		4	/* int: the number of the interface; sent, not taken */
#define RTA_GATEWAY	5	/* 4 bytes */
#define RTA_PRIORITY	6	/* int: the metric */
#define RTA_METRICS	8	/* not used */
#define RTA_CACHEINFO	12	/* not used */

/* inside RTA_METRICS; not used */
#define RTAX_WINDOW	3
#define RTAX_RTT	4
#define RTAX_ADVMSS	8

/* the value of RTA_CACHEINFO; not used */
struct rta_cacheinfo
{
	unsigned int rta_clntref;
	unsigned int rta_lastuse;
	int rta_expires;
	unsigned int rta_error;
	unsigned int rta_used;
	unsigned int rta_id;
	unsigned int rta_ts;
	unsigned int rta_tsage;
};

#endif
