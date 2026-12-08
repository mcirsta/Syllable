/*
 * Our own kernel headers (see tty.h).
 *
 * Netlink: messages between a program and the kernel over a socket of the
 * family AF_NETLINK. The kernel has one protocol, NETLINK_ROUTE
 * (rtnetlink.h). It answers requests; it sends nothing unasked, so there
 * are no groups to join.
 */
#ifndef _LINUX_NETLINK_H
#define _LINUX_NETLINK_H

#define NETLINK_ROUTE	0

struct sockaddr_nl
{
	unsigned short nl_family;	/* AF_NETLINK */
	unsigned short nl_pad;
	unsigned int nl_pid;		/* 0 is the kernel */
	unsigned int nl_groups;
};

struct nlmsghdr
{
	unsigned int nlmsg_len;		/* with this header */
	unsigned short nlmsg_type;
	unsigned short nlmsg_flags;
	unsigned int nlmsg_seq;
	unsigned int nlmsg_pid;
};

/* nlmsg_flags */
#define NLM_F_REQUEST	0x01
#define NLM_F_MULTI	0x02	/* one of several; NLMSG_DONE ends them */
#define NLM_F_ACK	0x04	/* answer with NLMSG_ERROR also on success */

/* of a request that reads */
#define NLM_F_ROOT	0x100
#define NLM_F_MATCH	0x200
#define NLM_F_DUMP	( NLM_F_ROOT | NLM_F_MATCH )

/* of a request that adds; the kernel replaces what is there whatever they say */
#define NLM_F_REPLACE	0x100
#define NLM_F_EXCL	0x200
#define NLM_F_CREATE	0x400

#define NLMSG_ALIGNTO	4U
#define NLMSG_ALIGN( len )	( ( ( len ) + NLMSG_ALIGNTO - 1 ) & ~( NLMSG_ALIGNTO - 1 ) )
#define NLMSG_HDRLEN	( ( int )NLMSG_ALIGN( sizeof( struct nlmsghdr ) ) )
#define NLMSG_LENGTH( len )	( ( len ) + NLMSG_HDRLEN )
#define NLMSG_SPACE( len )	NLMSG_ALIGN( NLMSG_LENGTH( len ) )
#define NLMSG_DATA( nlh )	( ( void * )( ( ( char * )( nlh ) ) + NLMSG_HDRLEN ) )
#define NLMSG_NEXT( nlh, len )	( ( len ) -= NLMSG_ALIGN( ( nlh )->nlmsg_len ), \
	( struct nlmsghdr * )( ( ( char * )( nlh ) ) + NLMSG_ALIGN( ( nlh )->nlmsg_len ) ) )
#define NLMSG_OK( nlh, len )	( ( len ) >= ( int )sizeof( struct nlmsghdr ) && \
	( nlh )->nlmsg_len >= sizeof( struct nlmsghdr ) && \
	( nlh )->nlmsg_len <= ( unsigned int )( len ) )
#define NLMSG_PAYLOAD( nlh, len )	( ( nlh )->nlmsg_len - NLMSG_SPACE( ( len ) ) )

/* nlmsg_type, for every protocol */
#define NLMSG_NOOP	1
#define NLMSG_ERROR	2
#define NLMSG_DONE	3
#define NLMSG_MIN_TYPE	0x10

struct nlmsgerr
{
	int error;		/* a negative error number, or 0 for an acknowledgement */
	struct nlmsghdr msg;	/* the header of the request */
};

#endif
