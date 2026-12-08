/*
 * Our own kernel headers (see tty.h).
 *
 * An interface, as RTM_NEWLINK describes it (rtnetlink.h): this, then
 * attributes.
 */
#ifndef _LINUX_IF_LINK_H
#define _LINUX_IF_LINK_H

struct ifinfomsg
{
	unsigned char ifi_family;	/* AF_UNSPEC */
	unsigned char __ifi_pad;
	unsigned short ifi_type;	/* ARPHRD_ETHER or ARPHRD_LOOPBACK */
	int ifi_index;			/* from 1 */
	unsigned int ifi_flags;		/* IFF_UP and the like */
	unsigned int ifi_change;
};

/* attributes of an interface */
#define IFLA_UNSPEC	0
#define IFLA_ADDRESS	1	/* the hardware address, when the interface is up */
#define IFLA_IFNAME	3	/* text with its end */
#define IFLA_MTU	4	/* unsigned int */

#endif
