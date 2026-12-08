/*
 * Our own kernel headers (see tty.h).
 *
 * The address of an interface, as RTM_NEWADDR describes it (rtnetlink.h):
 * this, then attributes. An interface has one address, or none.
 */
#ifndef _LINUX_IF_ADDR_H
#define _LINUX_IF_ADDR_H

struct ifaddrmsg
{
	unsigned char ifa_family;	/* AF_INET */
	unsigned char ifa_prefixlen;	/* bits of the address that name the network */
	unsigned char ifa_flags;
	unsigned char ifa_scope;	/* RT_SCOPE_HOST for the loopback, else RT_SCOPE_UNIVERSE */
	unsigned int ifa_index;		/* of the interface */
};

/* attributes of an address, 4 bytes each but the label */
#define IFA_UNSPEC	0
#define IFA_ADDRESS	1	/* the other end of a point to point link, else as IFA_LOCAL */
#define IFA_LOCAL	2
#define IFA_LABEL	3	/* the name of the interface */
#define IFA_BROADCAST	4

#endif
